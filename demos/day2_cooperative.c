#include "uthread.h"
#include <stdint.h>
#include <stdio.h>

/* Arguments passed to each worker thread */
typedef struct {
    const char *name;
    int steps;
    intptr_t result_value;
    int use_explicit_exit;
} worker_arg_t;

/* Thread entry function shared by all 3 worker threads */
static void *worker_fn(void *arg) {
    worker_arg_t *cfg = (worker_arg_t *)arg;

    for (int i = 1; i <= cfg->steps; i++) {
        printf("[%s (TID=%d)] step %d/%d -> yielding\n",
               cfg->name, uthread_self(), i, cfg->steps);
        uthread_yield();
    }

    if (cfg->use_explicit_exit) {
        printf("[%s (TID=%d)] Finished! Calling uthread_exit(%ld).\n",
               cfg->name, uthread_self(), (long)cfg->result_value);
        uthread_exit((void *)cfg->result_value);
    }

    printf("[%s (TID=%d)] Finished! Returning %ld.\n",
           cfg->name, uthread_self(), (long)cfg->result_value);
    return (void *)cfg->result_value;
}

int main(void) {
    if (uthread_init() != 0) {
        fprintf(stderr, "Failed to initialize uthread library\n");
        return 1;
    }

    printf("[main (TID=%d)] Starting Day 2 cooperative scheduler demo...\n",
           uthread_self());

    worker_arg_t args[3] = {
        { "Worker-A", 3, 100, 0 },  /* Exits via normal return */
        { "Worker-B", 3, 200, 0 },  /* Exits via normal return */
        { "Worker-C", 3, 300, 1 }   /* Exits via explicit uthread_exit() */
    };

    uthread_t threads[3];

    /* Spawn 3 cooperative threads */
    for (int i = 0; i < 3; i++) {
        if (uthread_create(&threads[i], worker_fn, &args[i]) != 0) {
            fprintf(stderr, "Failed to create thread %d\n", i);
            return 1;
        }
    }

    printf("[main (TID=%d)] Created 3 threads. Joining them now...\n",
           uthread_self());

    /* Join all 3 threads and sum their return values */
    long total = 0;
    for (int i = 0; i < 3; i++) {
        void *retval = NULL;
        if (uthread_join(threads[i], &retval) != 0) {
            fprintf(stderr, "Failed to join thread %d\n", i);
            return 1;
        }
        long val = (long)(intptr_t)retval;
        printf("[main (TID=%d)] Joined %s -> retval = %ld\n",
               uthread_self(), args[i].name, val);
        total += val;
    }

    printf("[main (TID=%d)] All threads finished cleanly! Total sum = %ld\n",
           uthread_self(), total);

    return 0;
}