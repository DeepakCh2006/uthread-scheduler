#define _GNU_SOURCE
#include "uthread.h"

#include <signal.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/time.h>
#include <time.h>
#include <unistd.h>

/* Private scheduler state */
static uthread_tcb_t *current_thread = NULL;
static uthread_queue_t ready_queues[UTHREAD_NUM_PRIORITIES];
static uthread_queue_t sleep_queue = { NULL, NULL };
static int next_tid = 0;
static volatile sig_atomic_t preempt_enabled = 0;

/* ---------------- Time & Priority Helpers ---------------- */

static uint64_t monotonic_now_ns(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint64_t)ts.tv_sec * 1000000000ULL + (uint64_t)ts.tv_nsec;
}

static int clamp_prio(int prio) {
    if (prio < UTHREAD_MIN_PRIO) return UTHREAD_MIN_PRIO;
    if (prio > UTHREAD_MAX_PRIO) return UTHREAD_MAX_PRIO;
    return prio;
}

/* ---------------- Signal Masking (Critical Section Guards) ---------------- */

static void sig_block_alarm(void) {
    sigset_t set;
    sigemptyset(&set);
    sigaddset(&set, SIGALRM);
    sigprocmask(SIG_BLOCK, &set, NULL);
}

static void sig_unblock_alarm(void) {
    sigset_t set;
    sigemptyset(&set);
    sigaddset(&set, SIGALRM);
    sigprocmask(SIG_UNBLOCK, &set, NULL);
}

/* ---------------- Intrusive Queue Helpers ---------------- */

static void queue_push(uthread_queue_t *q, uthread_tcb_t *tcb) {
    tcb->next = NULL;

    if (q->tail == NULL) {
        q->head = tcb;
        q->tail = tcb;
    } else {
        q->tail->next = tcb;
        q->tail = tcb;
    }
}

static uthread_tcb_t *queue_pop(uthread_queue_t *q) {
    if (q->head == NULL) {
        return NULL;
    }

    uthread_tcb_t *tcb = q->head;
    q->head = tcb->next;

    if (q->head == NULL) {
        q->tail = NULL;
    }

    tcb->next = NULL;
    return tcb;
}

static int queue_remove(uthread_queue_t *q, uthread_tcb_t *target) {
    uthread_tcb_t *prev = NULL;
    uthread_tcb_t *curr = q->head;

    while (curr != NULL) {
        if (curr == target) {
            if (prev == NULL) {
                q->head = curr->next;
            } else {
                prev->next = curr->next;
            }
            if (q->tail == curr) {
                q->tail = prev;
            }
            curr->next = NULL;
            return 1;
        }
        prev = curr;
        curr = curr->next;
    }
    return 0;
}

/* Pop the highest-priority thread from a wait queue (FIFO on ties) */
static uthread_tcb_t *queue_pop_highest(uthread_queue_t *q) {
    if (q->head == NULL) {
        return NULL;
    }

    uthread_tcb_t *best = q->head;
    uthread_tcb_t *best_prev = NULL;
    uthread_tcb_t *prev = q->head;
    uthread_tcb_t *curr = q->head->next;

    while (curr != NULL) {
        if (curr->effective_priority > best->effective_priority) {
            best = curr;
            best_prev = prev;
        }
        prev = curr;
        curr = curr->next;
    }

    if (best_prev == NULL) {
        q->head = best->next;
    } else {
        best_prev->next = best->next;
    }
    if (q->tail == best) {
        q->tail = best_prev;
    }

    best->next = NULL;
    return best;
}

/* ---------------- Multi-Level Priority Ready Queue Helpers ---------------- */

static void ready_push(uthread_tcb_t *tcb) {
    int p = clamp_prio(tcb->effective_priority);
    tcb->effective_priority = p;
    tcb->state = UTHREAD_READY;
    tcb->in_ready_queue = 1;
    queue_push(&ready_queues[p], tcb);
}

static uthread_tcb_t *ready_pop_highest(void) {
    for (int p = UTHREAD_MAX_PRIO; p >= UTHREAD_MIN_PRIO; p--) {
        if (ready_queues[p].head != NULL) {
            uthread_tcb_t *tcb = queue_pop(&ready_queues[p]);
            tcb->in_ready_queue = 0;
            return tcb;
        }
    }
    return NULL;
}

static int ready_highest_prio(void) {
    for (int p = UTHREAD_MAX_PRIO; p >= UTHREAD_MIN_PRIO; p--) {
        if (ready_queues[p].head != NULL) {
            return p;
        }
    }
    return -1;
}

static void ready_reprioritize(uthread_tcb_t *tcb, int new_prio) {
    new_prio = clamp_prio(new_prio);
    if (tcb->effective_priority == new_prio) {
        return;
    }

    int old_prio = clamp_prio(tcb->effective_priority);
    if (tcb->in_ready_queue) {
        queue_remove(&ready_queues[old_prio], tcb);
        tcb->effective_priority = new_prio;
        queue_push(&ready_queues[new_prio], tcb);
    } else {
        tcb->effective_priority = new_prio;
    }
}

/* ---------------- Sleep Queue Helper ---------------- */

static void wake_expired_sleepers(void) {
    if (sleep_queue.head == NULL) {
        return;
    }

    uint64_t now = monotonic_now_ns();
    uthread_tcb_t *prev = NULL;
    uthread_tcb_t *curr = sleep_queue.head;

    while (curr != NULL) {
        uthread_tcb_t *next = curr->next;
        if (now >= curr->wakeup_ns) {
            if (prev == NULL) {
                sleep_queue.head = next;
            } else {
                prev->next = next;
            }
            if (sleep_queue.tail == curr) {
                sleep_queue.tail = prev;
            }
            curr->next = NULL;
            curr->wakeup_ns = 0;
            ready_push(curr);
        } else {
            prev = curr;
        }
        curr = next;
    }
}

/* ---------------- Core Priority + Round-Robin Scheduler ---------------- */

/* Must be called with SIGALRM blocked */
static void schedule(void) {
    uthread_tcb_t *prev = current_thread;

    wake_expired_sleepers();
    uthread_tcb_t *next = ready_pop_highest();

    /* If no thread is READY right now, wait for sleeping threads if any exist */
    while (next == NULL && sleep_queue.head != NULL) {
        uint64_t now = monotonic_now_ns();
        uint64_t earliest = sleep_queue.head->wakeup_ns;
        for (uthread_tcb_t *s = sleep_queue.head->next; s != NULL; s = s->next) {
            if (s->wakeup_ns < earliest) {
                earliest = s->wakeup_ns;
            }
        }
        if (earliest > now) {
            uint64_t diff_ns = earliest - now;
            struct timespec req;
            req.tv_sec = (time_t)(diff_ns / 1000000000ULL);
            req.tv_nsec = (long)(diff_ns % 1000000000ULL);
            nanosleep(&req, NULL);
        }
        wake_expired_sleepers();
        next = ready_pop_highest();
    }

    if (next == NULL) {
        if (prev != NULL && prev->state == UTHREAD_RUNNING) {
            return;
        }
        fprintf(stderr, "uthread fatal: no READY or SLEEPING threads (deadlock)\n");
        exit(1);
    }

    if (next == prev) {
        next->state = UTHREAD_RUNNING;
        return;
    }

    next->state = UTHREAD_RUNNING;
    current_thread = next;

    swapcontext(&prev->context, &next->context);
}

/* Preemptive timer interrupt handler (runs on SIGALRM) */
static void timer_handler(int sig) {
    (void)sig;

    if (!preempt_enabled || current_thread == NULL) {
        return;
    }

    wake_expired_sleepers();

    /* Only preempt if another READY thread has equal or higher priority */
    int top_prio = ready_highest_prio();
    if (top_prio < 0 || top_prio < current_thread->effective_priority) {
        return;
    }

    ready_push(current_thread);
    schedule();
}

/* ---------------- Core Threading API (Day 2, 3, 5) ---------------- */

int uthread_init(void) {
    if (current_thread != NULL) {
        return 0;
    }

    memset(ready_queues, 0, sizeof(ready_queues));
    sleep_queue.head = NULL;
    sleep_queue.tail = NULL;

    uthread_tcb_t *main_tcb = calloc(1, sizeof(uthread_tcb_t));
    if (main_tcb == NULL) {
        return -1;
    }

    main_tcb->tid = next_tid++;
    main_tcb->state = UTHREAD_RUNNING;
    main_tcb->base_priority = UTHREAD_DEFAULT_PRIO;
    main_tcb->effective_priority = UTHREAD_DEFAULT_PRIO;
    current_thread = main_tcb;

    return 0;
}

int uthread_self(void) {
    return (current_thread != NULL) ? current_thread->tid : -1;
}

int uthread_get_priority(void) {
    return (current_thread != NULL) ? current_thread->effective_priority : -1;
}

int uthread_set_priority(int priority) {
    if (current_thread == NULL) {
        return -1;
    }

    sig_block_alarm();
    int p = clamp_prio(priority);
    current_thread->base_priority = p;
    if (current_thread->effective_priority < p || current_thread->held_mutexes == NULL) {
        current_thread->effective_priority = p;
    }
    sig_unblock_alarm();
    return 0;
}

static void thread_trampoline(void) {
    /* schedule() jumped here with SIGALRM blocked; unblock it for user code */
    sig_unblock_alarm();

    void *retval = current_thread->entry(current_thread->arg);
    uthread_exit(retval);
}

int uthread_create_prio(uthread_t *thread, uthread_fn_t entry, void *arg, int priority) {
    if (entry == NULL) {
        return -1;
    }

    if (current_thread == NULL) {
        if (uthread_init() != 0) {
            return -1;
        }
    }

    uthread_tcb_t *tcb = calloc(1, sizeof(uthread_tcb_t));
    if (tcb == NULL) {
        return -1;
    }

    long page_size = sysconf(_SC_PAGESIZE);
    if (page_size <= 0) {
        page_size = 4096;
    }

    size_t total_size = (size_t)page_size + UTHREAD_STACK_SIZE;
    void *raw_stack = mmap(NULL, total_size, PROT_READ | PROT_WRITE,
                           MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    if (raw_stack == MAP_FAILED) {
        free(tcb);
        return -1;
    }

    /* Hardware guard page at the bottom of the stack catches stack overflows */
    if (mprotect(raw_stack, (size_t)page_size, PROT_NONE) != 0) {
        munmap(raw_stack, total_size);
        free(tcb);
        return -1;
    }

    sig_block_alarm();

    int p = clamp_prio(priority);
    tcb->tid = next_tid++;
    tcb->stack_base = raw_stack;
    tcb->stack_size = total_size;
    tcb->entry = entry;
    tcb->arg = arg;
    tcb->base_priority = p;
    tcb->effective_priority = p;

    if (getcontext(&tcb->context) == -1) {
        sig_unblock_alarm();
        munmap(raw_stack, total_size);
        free(tcb);
        return -1;
    }

    sigdelset(&tcb->context.uc_sigmask, SIGALRM);

    tcb->context.uc_stack.ss_sp = (char *)raw_stack + page_size;
    tcb->context.uc_stack.ss_size = UTHREAD_STACK_SIZE;
    tcb->context.uc_link = NULL;
    makecontext(&tcb->context, thread_trampoline, 0);

    ready_push(tcb);

    if (thread != NULL) {
        *thread = tcb;
    }

    sig_unblock_alarm();
    return 0;
}

int uthread_create(uthread_t *thread, uthread_fn_t entry, void *arg) {
    return uthread_create_prio(thread, entry, arg, UTHREAD_DEFAULT_PRIO);
}

void uthread_yield(void) {
    if (current_thread == NULL) {
        return;
    }

    sig_block_alarm();
    wake_expired_sleepers();

    int top_prio = ready_highest_prio();
    if (top_prio >= current_thread->effective_priority) {
        ready_push(current_thread);
        schedule();
    }

    sig_unblock_alarm();
}

void uthread_exit(void *retval) {
    if (current_thread == NULL) {
        exit(0);
    }

    sig_block_alarm();

    current_thread->retval = retval;
    current_thread->state = UTHREAD_TERMINATED;

    if (current_thread->joiner != NULL) {
        uthread_tcb_t *joiner = current_thread->joiner;
        current_thread->joiner = NULL;
        ready_push(joiner);
    }

    schedule();
    exit(0);
}

int uthread_join(uthread_t thread, void **retval) {
    if (thread == NULL || thread == current_thread) {
        return -1;
    }

    sig_block_alarm();

    while (thread->state != UTHREAD_TERMINATED) {
        thread->joiner = current_thread;
        current_thread->state = UTHREAD_BLOCKED;
        schedule();
    }

    if (retval != NULL) {
        *retval = thread->retval;
    }

    if (thread->stack_base != NULL) {
        munmap(thread->stack_base, thread->stack_size);
    }
    free(thread);

    sig_unblock_alarm();
    return 0;
}

/* ---------------- Preemptive Timer & Sleep API (Day 3 + Day 6) ---------------- */

int uthread_preempt_start(int quantum_ms) {
    if (quantum_ms <= 0) {
        return -1;
    }

    if (current_thread == NULL) {
        if (uthread_init() != 0) {
            return -1;
        }
    }

    struct sigaction sa;
    memset(&sa, 0, sizeof(sa));
    sa.sa_handler = timer_handler;
    sigemptyset(&sa.sa_mask);
    sa.sa_flags = SA_RESTART;

    if (sigaction(SIGALRM, &sa, NULL) != 0) {
        return -1;
    }

    preempt_enabled = 1;

    struct itimerval timer;
    memset(&timer, 0, sizeof(timer));
    timer.it_value.tv_sec = quantum_ms / 1000;
    timer.it_value.tv_usec = (quantum_ms % 1000) * 1000;
    timer.it_interval = timer.it_value;

    if (setitimer(ITIMER_REAL, &timer, NULL) != 0) {
        preempt_enabled = 0;
        return -1;
    }

    return 0;
}

void uthread_preempt_stop(void) {
    sig_block_alarm();

    struct itimerval timer;
    memset(&timer, 0, sizeof(timer));
    setitimer(ITIMER_REAL, &timer, NULL);
    preempt_enabled = 0;

    sig_unblock_alarm();
}

void uthread_sleep_ms(unsigned int ms) {
    if (current_thread == NULL || ms == 0) {
        return;
    }

    sig_block_alarm();

    current_thread->wakeup_ns = monotonic_now_ns() + (uint64_t)ms * 1000000ULL;
    current_thread->state = UTHREAD_BLOCKED;
    queue_push(&sleep_queue, current_thread);
    schedule();

    sig_unblock_alarm();
}

/* ---------------- Priority Inheritance Helpers (Day 5) ---------------- */

static void pi_propagate_boost(uthread_mutex_t *mutex, int prio) {
    int depth = 0;
    while (mutex != NULL && mutex->use_pi && mutex->owner != NULL && depth < 16) {
        uthread_tcb_t *owner = mutex->owner;
        if (owner->effective_priority >= prio) {
            break;
        }
        ready_reprioritize(owner, prio);
        mutex = owner->waiting_on_mutex;
        depth++;
    }
}

static void pi_recompute_priority(uthread_tcb_t *tcb) {
    int best = tcb->base_priority;

    for (uthread_mutex_t *m = tcb->held_mutexes; m != NULL; m = m->next_held) {
        if (!m->use_pi) {
            continue;
        }
        for (uthread_tcb_t *w = m->wait_queue.head; w != NULL; w = w->next) {
            if (w->effective_priority > best) {
                best = w->effective_priority;
            }
        }
    }

    ready_reprioritize(tcb, best);
}

/* ---------------- Blocking Mutex API (Day 4 + Day 5 PI) ---------------- */

int uthread_mutex_init(uthread_mutex_t *mutex) {
    if (mutex == NULL) {
        return -1;
    }
    memset(mutex, 0, sizeof(*mutex));
    return 0;
}

int uthread_mutex_init_pi(uthread_mutex_t *mutex) {
    if (uthread_mutex_init(mutex) != 0) {
        return -1;
    }
    mutex->use_pi = 1;
    return 0;
}

int uthread_mutex_lock(uthread_mutex_t *mutex) {
    if (mutex == NULL || current_thread == NULL) {
        return -1;
    }

    sig_block_alarm();

    while (mutex->locked) {
        if (mutex->use_pi) {
            pi_propagate_boost(mutex, current_thread->effective_priority);
        }
        current_thread->waiting_on_mutex = mutex;
        current_thread->state = UTHREAD_BLOCKED;
        queue_push(&mutex->wait_queue, current_thread);
        schedule();
    }

    current_thread->waiting_on_mutex = NULL;
    mutex->locked = 1;
    mutex->owner = current_thread;
    mutex->next_held = current_thread->held_mutexes;
    current_thread->held_mutexes = mutex;

    sig_unblock_alarm();
    return 0;
}

int uthread_mutex_unlock(uthread_mutex_t *mutex) {
    if (mutex == NULL || current_thread == NULL) {
        return -1;
    }

    sig_block_alarm();

    if (!mutex->locked || mutex->owner != current_thread) {
        sig_unblock_alarm();
        return -1;
    }

    /* Remove mutex from owner's held_mutexes list */
    uthread_mutex_t **pp = &current_thread->held_mutexes;
    while (*pp != NULL) {
        if (*pp == mutex) {
            *pp = mutex->next_held;
            break;
        }
        pp = &(*pp)->next_held;
    }
    mutex->next_held = NULL;

    mutex->locked = 0;
    mutex->owner = NULL;

    /* Wake highest-priority waiter */
    uthread_tcb_t *waiter = queue_pop_highest(&mutex->wait_queue);
    if (waiter != NULL) {
        waiter->waiting_on_mutex = NULL;
        ready_push(waiter);
    }

    /* Restore owner's effective priority if it was boosted */
    if (mutex->use_pi) {
        pi_recompute_priority(current_thread);
    }

    /* Immediately yield to a higher-priority woken thread */
    if (waiter != NULL && waiter->effective_priority > current_thread->effective_priority) {
        ready_push(current_thread);
        schedule();
    }

    sig_unblock_alarm();
    return 0;
}

int uthread_mutex_destroy(uthread_mutex_t *mutex) {
    if (mutex == NULL) {
        return -1;
    }

    sig_block_alarm();
    if (mutex->locked || mutex->wait_queue.head != NULL) {
        sig_unblock_alarm();
        return -1;
    }
    sig_unblock_alarm();
    return 0;
}

/* ---------------- Blocking Semaphore API (Day 4) ---------------- */

int uthread_sem_init(uthread_sem_t *sem, int initial_value) {
    if (sem == NULL || initial_value < 0) {
        return -1;
    }
    sem->count = initial_value;
    sem->wait_queue.head = NULL;
    sem->wait_queue.tail = NULL;
    return 0;
}

int uthread_sem_wait(uthread_sem_t *sem) {
    if (sem == NULL || current_thread == NULL) {
        return -1;
    }

    sig_block_alarm();

    while (sem->count <= 0) {
        current_thread->state = UTHREAD_BLOCKED;
        queue_push(&sem->wait_queue, current_thread);
        schedule();
    }

    sem->count--;

    sig_unblock_alarm();
    return 0;
}

int uthread_sem_post(uthread_sem_t *sem) {
    if (sem == NULL || current_thread == NULL) {
        return -1;
    }

    sig_block_alarm();

    sem->count++;

    uthread_tcb_t *waiter = queue_pop_highest(&sem->wait_queue);
    if (waiter != NULL) {
        ready_push(waiter);
        if (waiter->effective_priority > current_thread->effective_priority) {
            ready_push(current_thread);
            schedule();
        }
    }

    sig_unblock_alarm();
    return 0;
}

int uthread_sem_destroy(uthread_sem_t *sem) {
    if (sem == NULL) {
        return -1;
    }

    sig_block_alarm();
    if (sem->wait_queue.head != NULL) {
        sig_unblock_alarm();
        return -1;
    }
    sig_unblock_alarm();
    return 0;
}

/* ---------------- Condition Variable API (Day 6) ---------------- */

int uthread_cond_init(uthread_cond_t *cond) {
    if (cond == NULL) {
        return -1;
    }
    cond->wait_queue.head = NULL;
    cond->wait_queue.tail = NULL;
    return 0;
}

int uthread_cond_wait(uthread_cond_t *cond, uthread_mutex_t *mutex) {
    if (cond == NULL || mutex == NULL || current_thread == NULL) {
        return -1;
    }

    sig_block_alarm();

    if (!mutex->locked || mutex->owner != current_thread) {
        sig_unblock_alarm();
        return -1;
    }

    /* Atomically release mutex and block on cond->wait_queue */
    uthread_mutex_t **pp = &current_thread->held_mutexes;
    while (*pp != NULL) {
        if (*pp == mutex) {
            *pp = mutex->next_held;
            break;
        }
        pp = &(*pp)->next_held;
    }
    mutex->next_held = NULL;
    mutex->locked = 0;
    mutex->owner = NULL;

    uthread_tcb_t *m_waiter = queue_pop_highest(&mutex->wait_queue);
    if (m_waiter != NULL) {
        m_waiter->waiting_on_mutex = NULL;
        ready_push(m_waiter);
    }
    if (mutex->use_pi) {
        pi_recompute_priority(current_thread);
    }

    current_thread->state = UTHREAD_BLOCKED;
    queue_push(&cond->wait_queue, current_thread);
    schedule();

    sig_unblock_alarm();

    /* Re-acquire mutex before returning to caller */
    return uthread_mutex_lock(mutex);
}

int uthread_cond_signal(uthread_cond_t *cond) {
    if (cond == NULL || current_thread == NULL) {
        return -1;
    }

    sig_block_alarm();

    uthread_tcb_t *waiter = queue_pop_highest(&cond->wait_queue);
    if (waiter != NULL) {
        ready_push(waiter);
    }

    sig_unblock_alarm();
    return 0;
}

int uthread_cond_broadcast(uthread_cond_t *cond) {
    if (cond == NULL || current_thread == NULL) {
        return -1;
    }

    sig_block_alarm();

    uthread_tcb_t *waiter;
    while ((waiter = queue_pop_highest(&cond->wait_queue)) != NULL) {
        ready_push(waiter);
    }

    sig_unblock_alarm();
    return 0;
}

int uthread_cond_destroy(uthread_cond_t *cond) {
    if (cond == NULL) {
        return -1;
    }

    sig_block_alarm();
    if (cond->wait_queue.head != NULL) {
        sig_unblock_alarm();
        return -1;
    }
    sig_unblock_alarm();
    return 0;
}