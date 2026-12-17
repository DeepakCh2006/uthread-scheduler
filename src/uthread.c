#include "uthread.h"
#include <stdio.h>
#include <stdlib.h>

/* Intrusive FIFO queue of Thread Control Blocks */
typedef struct {
    uthread_tcb_t *head;    /* Front of the line (next to be popped) */
    uthread_tcb_t *tail;    /* Back of the line (most recently pushed) */
} tcb_queue_t;

/* Private scheduler state (visible only inside src/uthread.c) */
static uthread_tcb_t *current_thread = NULL;      /* Thread currently running on the CPU */
static tcb_queue_t ready_queue = { NULL, NULL };  /* Queue of READY threads waiting for CPU */
static int next_tid = 0;                          /* Counter to assign unique Thread IDs */

/* Add a thread to the back (tail) of a FIFO queue in O(1) time */
static void queue_push(tcb_queue_t *q, uthread_tcb_t *tcb) {
    tcb->next = NULL;

    if (q->tail == NULL) {
        q->head = tcb;
        q->tail = tcb;
    } else {
        q->tail->next = tcb;
        q->tail = tcb;
    }
}

/* Remove and return the thread at the front (head) of a FIFO queue in O(1) time */
static uthread_tcb_t *queue_pop(tcb_queue_t *q) {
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

/* Initialize the threading library and wrap main() as Thread 0 */
int uthread_init(void) {
    if (current_thread != NULL) {
        return 0;
    }

    uthread_tcb_t *main_tcb = calloc(1, sizeof(uthread_tcb_t));
    if (main_tcb == NULL) {
        return -1;
    }

    main_tcb->tid = next_tid++;        /* Assign tid = 0, then increment next_tid to 1 */
    main_tcb->state = UTHREAD_RUNNING; /* main() is currently executing on the CPU */
    main_tcb->stack_base = NULL;       /* OS owns main's stack; never free it */
    main_tcb->stack_size = 0;

    ready_queue.head = NULL;
    ready_queue.tail = NULL;
    current_thread = main_tcb;

    return 0;
}

/* Return the Thread ID of the currently running thread */
int uthread_self(void) {
    if (current_thread == NULL) {
        return -1;
    }
    return current_thread->tid;
}

/* Trampoline: safely launches every new thread and catches its return value */
static void thread_trampoline(void) {
    void *retval = current_thread->entry(current_thread->arg);
    uthread_exit(retval);
}

/* Create a new user-space thread and place it in the Ready Queue */
int uthread_create(uthread_t *thread, uthread_fn_t entry, void *arg) {
    if (entry == NULL) {
        return -1;
    }

    /* Auto-initialize if the user forgot to call uthread_init() first */
    if (current_thread == NULL) {
        if (uthread_init() != 0) {
            return -1;
        }
    }

    /* 1. Allocate and zero-initialize the new TCB */
    uthread_tcb_t *tcb = calloc(1, sizeof(uthread_tcb_t));
    if (tcb == NULL) {
        return -1;
    }

    /* 2. Allocate a private 64 KB stack for this thread */
    void *stack = malloc(UTHREAD_STACK_SIZE);
    if (stack == NULL) {
        free(tcb);
        return -1;
    }

    /* 3. Fill in the TCB metadata */
    tcb->tid = next_tid++;
    tcb->state = UTHREAD_READY;
    tcb->stack_base = stack;
    tcb->stack_size = UTHREAD_STACK_SIZE;
    tcb->entry = entry;
    tcb->arg = arg;

    /* 4. Initialize the CPU context and wire it to thread_trampoline */
    if (getcontext(&tcb->context) == -1) {
        free(stack);
        free(tcb);
        return -1;
    }

    tcb->context.uc_stack.ss_sp = stack;
    tcb->context.uc_stack.ss_size = UTHREAD_STACK_SIZE;
    tcb->context.uc_link = NULL;
    makecontext(&tcb->context, thread_trampoline, 0);

    /* 5. Enqueue the new thread at the back of the Ready Queue */
    queue_push(&ready_queue, tcb);

    /* 6. Return the thread handle to the caller */
    if (thread != NULL) {
        *thread = tcb;
    }

    return 0;
}

/* Core Round-Robin Scheduler: switch CPU from current_thread to next ready thread */
static void schedule(void) {
    uthread_tcb_t *prev = current_thread;
    uthread_tcb_t *next = queue_pop(&ready_queue);

    /* If nobody is waiting in the Ready Queue */
    if (next == NULL) {
        if (prev != NULL && prev->state == UTHREAD_RUNNING) {
            return; /* Keep running the current thread */
        }
        /* No runnable threads left at all (e.g., deadlock) */
        fprintf(stderr, "[uthread] FATAL: no runnable threads remaining!\n");
        exit(1);
    }

    /* Switch active thread pointer BEFORE calling swapcontext */
    current_thread = next;
    next->state = UTHREAD_RUNNING;

    /* Save prev's CPU registers and jump to next's CPU registers */
    if (swapcontext(&prev->context, &next->context) == -1) {
        perror("[uthread] swapcontext failed");
        exit(1);
    }
}

/* Voluntarily give up the CPU to the next thread in the Ready Queue */
void uthread_yield(void) {
    if (current_thread == NULL) {
        return;
    }

    /* Fast path: if no other thread is ready, just keep running */
    if (ready_queue.head == NULL) {
        return;
    }

    /* Move ourselves to the back of the Ready Queue and call the scheduler */
    current_thread->state = UTHREAD_READY;
    queue_push(&ready_queue, current_thread);
    schedule();
}

/* Terminate the current thread, save its return value, and wake any joiner */
void uthread_exit(void *retval) {
    if (current_thread == NULL) {
        exit(0);
    }

    current_thread->retval = retval;
    current_thread->state = UTHREAD_TERMINATED;

    /* If another thread is blocked waiting to join us, wake it up */
    if (current_thread->joiner != NULL) {
        uthread_tcb_t *joiner = current_thread->joiner;
        current_thread->joiner = NULL;
        joiner->state = UTHREAD_READY;
        queue_push(&ready_queue, joiner);
    }

    /* If no runnable threads remain anywhere, exit the process cleanly */
    if (ready_queue.head == NULL) {
        exit(0);
    }

    /* Switch to the next ready thread; we never return from here */
    schedule();
}

/* Wait for target thread to terminate, collect its return value, and free its memory */
int uthread_join(uthread_t thread, void **retval) {
    if (thread == NULL || current_thread == NULL) {
        return -1;
    }

    /* Prevent a thread from joining itself (instant deadlock) */
    if (thread == current_thread) {
        return -1;
    }

    /* Only one thread is allowed to join a given target thread */
    if (thread->joiner != NULL) {
        return -1;
    }

    /* If the target hasn't finished yet, block until uthread_exit() wakes us */
    if (thread->state != UTHREAD_TERMINATED) {
        thread->joiner = current_thread;
        current_thread->state = UTHREAD_BLOCKED;
        schedule();
    }

    /* Target is now guaranteed to be UTHREAD_TERMINATED and off the CPU */
    if (retval != NULL) {
        *retval = thread->retval;
    }

    /* Safe cleanup: we are running on the joiner's stack, NOT thread's stack */
    if (thread->stack_base != NULL) {
        free(thread->stack_base);
        thread->stack_base = NULL;
    }
    free(thread);

    return 0;
}