#ifndef UTHREAD_H
#define UTHREAD_H

#include <stddef.h>
#include <stdint.h>
#include <ucontext.h>

/* Default usable stack size for each user thread (64 KB) */
#define UTHREAD_STACK_SIZE (64 * 1024)

/* Thread lifecycle states */
typedef enum {
    UTHREAD_READY = 0,
    UTHREAD_RUNNING,
    UTHREAD_BLOCKED,
    UTHREAD_TERMINATED
} uthread_state_t;

/* Function signature for thread entry points */
typedef void *(*uthread_fn_t)(void *arg);

/* Thread Control Block (TCB) */
typedef struct uthread_tcb {
    int tid;                        /* Unique thread ID (0 = main thread) */
    uthread_state_t state;          /* Current lifecycle state */
    ucontext_t context;             /* Saved CPU context (registers, SP, PC) */

    void *stack_base;               /* Base address of mmap'd stack (NULL for main) */
    size_t stack_size;              /* Total mmap size including guard page */

    uthread_fn_t entry;             /* User function to execute */
    void *arg;                      /* Argument passed to user function */
    void *retval;                   /* Return value for uthread_join */

    struct uthread_tcb *joiner;     /* Thread currently blocked waiting to join us */

    int base_priority;              /* Original assigned priority */
    int effective_priority;         /* Current priority (for priority inheritance) */

    struct uthread_tcb *next;       /* Intrusive linked-list pointer for queues */
} uthread_tcb_t;

/* Public thread handle type */
typedef uthread_tcb_t *uthread_t;

/* Intrusive FIFO queue of TCBs (used for ready queue and wait queues) */
typedef struct {
    uthread_tcb_t *head;
    uthread_tcb_t *tail;
} uthread_queue_t;

/* Blocking Mutex */
typedef struct {
    int locked;
    uthread_tcb_t *owner;
    uthread_queue_t wait_queue;
} uthread_mutex_t;

/* Blocking Counting Semaphore */
typedef struct {
    int count;
    uthread_queue_t wait_queue;
} uthread_sem_t;

/* Core Threading API (Day 2) */
int  uthread_init(void);
int  uthread_create(uthread_t *thread, uthread_fn_t entry, void *arg);
void uthread_yield(void);
void uthread_exit(void *retval);
int  uthread_join(uthread_t thread, void **retval);
int  uthread_self(void);

/* Preemptive Timer API (Day 3) */
int  uthread_preempt_start(int quantum_ms);
void uthread_preempt_stop(void);

/* Mutex API (Day 4) */
int  uthread_mutex_init(uthread_mutex_t *mutex);
int  uthread_mutex_lock(uthread_mutex_t *mutex);
int  uthread_mutex_unlock(uthread_mutex_t *mutex);
int  uthread_mutex_destroy(uthread_mutex_t *mutex);

/* Semaphore API (Day 4) */
int  uthread_sem_init(uthread_sem_t *sem, int initial_value);
int  uthread_sem_wait(uthread_sem_t *sem);
int  uthread_sem_post(uthread_sem_t *sem);
int  uthread_sem_destroy(uthread_sem_t *sem);

#endif /* UTHREAD_H */