#ifndef UTHREAD_H
#define UTHREAD_H

#include <stddef.h>
#include <stdint.h>
#include <ucontext.h>

/* Default usable stack size for each user thread (64 KB) */
#define UTHREAD_STACK_SIZE     (64 * 1024)

/* Priority levels: 0 (lowest) to 7 (highest) */
#define UTHREAD_NUM_PRIORITIES 8
#define UTHREAD_MIN_PRIO       0
#define UTHREAD_MAX_PRIO       (UTHREAD_NUM_PRIORITIES - 1)
#define UTHREAD_DEFAULT_PRIO   3

/* Forward declaration for priority inheritance tracking */
struct uthread_mutex;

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
    int tid;                                  /* Unique thread ID (0 = main thread) */
    uthread_state_t state;                    /* Current lifecycle state */
    ucontext_t context;                       /* Saved CPU context (registers, SP, PC) */

    void *stack_base;                         /* Base address of mmap'd stack (NULL for main) */
    size_t stack_size;                        /* Total mmap size including guard page */

    uthread_fn_t entry;                       /* User function to execute */
    void *arg;                                /* Argument passed to user function */
    void *retval;                             /* Return value for uthread_join */

    struct uthread_tcb *joiner;               /* Thread currently blocked waiting to join us */

    int base_priority;                        /* Assigned priority (0..7) */
    int effective_priority;                   /* Current priority (may be boosted by PI) */
    int in_ready_queue;                       /* 1 if currently linked in a ready queue */

    uint64_t wakeup_ns;                       /* Monotonic wake-up timestamp for sleep */

    struct uthread_mutex *held_mutexes;       /* List of mutexes currently owned */
    struct uthread_mutex *waiting_on_mutex;   /* Mutex this thread is blocked on (if any) */

    struct uthread_tcb *next;                 /* Intrusive linked-list pointer for queues */
} uthread_tcb_t;

/* Public thread handle type */
typedef uthread_tcb_t *uthread_t;

/* Intrusive FIFO queue of TCBs */
typedef struct {
    uthread_tcb_t *head;
    uthread_tcb_t *tail;
} uthread_queue_t;

/* Blocking Mutex (with optional Priority Inheritance) */
typedef struct uthread_mutex {
    int locked;
    int use_pi;                               /* 1 = Priority Inheritance enabled */
    uthread_tcb_t *owner;
    uthread_queue_t wait_queue;
    struct uthread_mutex *next_held;          /* Next mutex in owner's held_mutexes list */
} uthread_mutex_t;

/* Blocking Counting Semaphore */
typedef struct {
    int count;
    uthread_queue_t wait_queue;
} uthread_sem_t;

/* Condition Variable */
typedef struct {
    uthread_queue_t wait_queue;
} uthread_cond_t;

/* Core Threading API (Day 2 + Day 5 Priorities) */
int  uthread_init(void);
int  uthread_create(uthread_t *thread, uthread_fn_t entry, void *arg);
int  uthread_create_prio(uthread_t *thread, uthread_fn_t entry, void *arg, int priority);
void uthread_yield(void);
void uthread_exit(void *retval);
int  uthread_join(uthread_t thread, void **retval);
int  uthread_self(void);
int  uthread_set_priority(int priority);
int  uthread_get_priority(void);

/* Preemptive Timer & Sleep API (Day 3 + Day 6) */
int  uthread_preempt_start(int quantum_ms);
void uthread_preempt_stop(void);
void uthread_sleep_ms(unsigned int ms);

/* Mutex API (Day 4 + Day 5 Priority Inheritance) */
int  uthread_mutex_init(uthread_mutex_t *mutex);
int  uthread_mutex_init_pi(uthread_mutex_t *mutex);
int  uthread_mutex_lock(uthread_mutex_t *mutex);
int  uthread_mutex_unlock(uthread_mutex_t *mutex);
int  uthread_mutex_destroy(uthread_mutex_t *mutex);

/* Semaphore API (Day 4) */
int  uthread_sem_init(uthread_sem_t *sem, int initial_value);
int  uthread_sem_wait(uthread_sem_t *sem);
int  uthread_sem_post(uthread_sem_t *sem);
int  uthread_sem_destroy(uthread_sem_t *sem);

/* Condition Variable API (Day 6) */
int  uthread_cond_init(uthread_cond_t *cond);
int  uthread_cond_wait(uthread_cond_t *cond, uthread_mutex_t *mutex);
int  uthread_cond_signal(uthread_cond_t *cond);
int  uthread_cond_broadcast(uthread_cond_t *cond);
int  uthread_cond_destroy(uthread_cond_t *cond);

#endif /* UTHREAD_H */