#define _GNU_SOURCE
#include "uthread.h"

#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/time.h>
#include <unistd.h>

/* Private scheduler state */
static uthread_tcb_t *current_thread = NULL;
static uthread_queue_t ready_queue = { NULL, NULL };
static int next_tid = 0;
static volatile sig_atomic_t preempt_enabled = 0;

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

/* ---------------- Intrusive O(1) FIFO Queue Helpers ---------------- */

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

/* ---------------- Core Round-Robin Scheduler ---------------- */

/* Must be called with SIGALRM blocked */
static void schedule(void) {
    uthread_tcb_t *prev = current_thread;
    uthread_tcb_t *next = queue_pop(&ready_queue);

    if (next == NULL) {
        if (prev != NULL && prev->state == UTHREAD_RUNNING) {
            return;
        }
        fprintf(stderr, "uthread fatal: no READY threads to run (deadlock)\n");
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

    if (ready_queue.head == NULL) {
        return;
    }

    current_thread->state = UTHREAD_READY;
    queue_push(&ready_queue, current_thread);
    schedule();
}

/* ---------------- Core Threading API (Day 2 + Day 3 Guard Stacks) ---------------- */

int uthread_init(void) {
    if (current_thread != NULL) {
        return 0;
    }

    uthread_tcb_t *main_tcb = calloc(1, sizeof(uthread_tcb_t));
    if (main_tcb == NULL) {
        return -1;
    }

    main_tcb->tid = next_tid++;
    main_tcb->state = UTHREAD_RUNNING;
    main_tcb->stack_base = NULL;
    main_tcb->stack_size = 0;

    ready_queue.head = NULL;
    ready_queue.tail = NULL;
    current_thread = main_tcb;

    return 0;
}

int uthread_self(void) {
    if (current_thread == NULL) {
        return -1;
    }
    return current_thread->tid;
}

static void thread_trampoline(void) {
    /* schedule() jumped here with SIGALRM blocked; unblock it for user code */
    sig_unblock_alarm();

    void *retval = current_thread->entry(current_thread->arg);
    uthread_exit(retval);
}

int uthread_create(uthread_t *thread, uthread_fn_t entry, void *arg) {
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

    /* Allocate stack with 1 PROT_NONE guard page at the bottom (lowest address) */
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

    if (mprotect(raw_stack, (size_t)page_size, PROT_NONE) != 0) {
        munmap(raw_stack, total_size);
        free(tcb);
        return -1;
    }

    sig_block_alarm();

    tcb->tid = next_tid++;
    tcb->state = UTHREAD_READY;
    tcb->stack_base = raw_stack;
    tcb->stack_size = total_size;
    tcb->entry = entry;
    tcb->arg = arg;

    if (getcontext(&tcb->context) == -1) {
        sig_unblock_alarm();
        munmap(raw_stack, total_size);
        free(tcb);
        return -1;
    }

    /* Ensure the new thread starts with SIGALRM unblocked */
    sigdelset(&tcb->context.uc_sigmask, SIGALRM);

    tcb->context.uc_stack.ss_sp = (char *)raw_stack + page_size;
    tcb->context.uc_stack.ss_size = UTHREAD_STACK_SIZE;
    tcb->context.uc_link = NULL;
    makecontext(&tcb->context, thread_trampoline, 0);

    queue_push(&ready_queue, tcb);

    if (thread != NULL) {
        *thread = tcb;
    }

    sig_unblock_alarm();
    return 0;
}

void uthread_yield(void) {
    if (current_thread == NULL) {
        return;
    }

    sig_block_alarm();

    if (ready_queue.head != NULL) {
        current_thread->state = UTHREAD_READY;
        queue_push(&ready_queue, current_thread);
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

    /* Wake up any thread blocked in uthread_join() waiting for us */
    if (current_thread->joiner != NULL) {
        uthread_tcb_t *joiner = current_thread->joiner;
        current_thread->joiner = NULL;
        joiner->state = UTHREAD_READY;
        queue_push(&ready_queue, joiner);
    }

    schedule();

    /* Unreachable */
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

    /* Safe to unmap stack now because we are running on the joiner's stack */
    if (thread->stack_base != NULL) {
        munmap(thread->stack_base, thread->stack_size);
    }
    free(thread);

    sig_unblock_alarm();
    return 0;
}

/* ---------------- Preemptive Timer API (Day 3) ---------------- */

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

/* ---------------- Blocking Mutex API (Day 4) ---------------- */

int uthread_mutex_init(uthread_mutex_t *mutex) {
    if (mutex == NULL) {
        return -1;
    }

    mutex->locked = 0;
    mutex->owner = NULL;
    mutex->wait_queue.head = NULL;
    mutex->wait_queue.tail = NULL;
    return 0;
}

int uthread_mutex_lock(uthread_mutex_t *mutex) {
    if (mutex == NULL || current_thread == NULL) {
        return -1;
    }

    sig_block_alarm();

    while (mutex->locked) {
        current_thread->state = UTHREAD_BLOCKED;
        queue_push(&mutex->wait_queue, current_thread);
        schedule();
    }

    mutex->locked = 1;
    mutex->owner = current_thread;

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

    mutex->locked = 0;
    mutex->owner = NULL;

    uthread_tcb_t *waiter = queue_pop(&mutex->wait_queue);
    if (waiter != NULL) {
        waiter->state = UTHREAD_READY;
        queue_push(&ready_queue, waiter);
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

    uthread_tcb_t *waiter = queue_pop(&sem->wait_queue);
    if (waiter != NULL) {
        waiter->state = UTHREAD_READY;
        queue_push(&ready_queue, waiter);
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