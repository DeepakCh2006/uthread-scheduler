#ifndef UTHREAD_H
#define UTHREAD_H

#include <stddef.h>
#include <stdint.h>
#include <ucontext.h>

/* Default stack size for each user thread (64 KB) */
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

    void *stack_base;               /* Base address of malloc'd stack (NULL for main) */
    size_t stack_size;              /* Usable stack size in bytes */

    uthread_fn_t entry;             /* User function to execute */
    void *arg;                      /* Argument passed to user function */
    void *retval;                   /* Return value for uthread_join */

    struct uthread_tcb *joiner;     /* Thread currently blocked waiting to join us */

    int base_priority;              /* Original assigned priority */
    int effective_priority;         /* Current priority (for priority inheritance) */

    struct uthread_tcb *next;       /* Intrusive linked-list pointer for queues */
} uthread_tcb_t;

/* Public thread handle type (pointer to a TCB) */
typedef uthread_tcb_t *uthread_t;

/* Core Cooperative Threading API */
int  uthread_init(void);
int  uthread_create(uthread_t *thread, uthread_fn_t entry, void *arg);
void uthread_yield(void);
void uthread_exit(void *retval);
int  uthread_join(uthread_t thread, void **retval);
int  uthread_self(void);

#endif /* UTHREAD_H */