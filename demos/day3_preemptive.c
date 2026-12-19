#include "uthread.h"
#include <stdio.h>

#define NUM_WORKERS   3
#define OUTER_ROUNDS  40
#define INNER_BURN    2000000
#define MAX_TRACE     120

static volatile int trace_buf[MAX_TRACE];
static volatile int trace_idx = 0;

typedef struct {
    const char *name;
    long completed_rounds;
} preempt_arg_t;

/* Pure CPU-bound worker: NEVER calls uthread_yield()! */
static void *cpu_worker(void *arg) {
    preempt_arg_t *cfg = (preempt_arg_t *)arg;
    int my_tid = uthread_self();

    for (int r = 0; r < OUTER_ROUNDS; r++) {
        /* Burn CPU cycles */
        for (volatile int k = 0; k < INNER_BURN; k++) {
        }

        /* Record our TID in the execution timeline (async-signal-safe) */
        int idx = trace_idx;
        if (idx < MAX_TRACE) {
            trace_idx = idx + 1;
            trace_buf[idx] = my_tid;
        }
        cfg->completed_rounds++;
    }

    return (void *)(intptr_t)cfg->completed_rounds;
}

int main(void) {
    if (uthread_init() != 0) {
        fprintf(stderr, "uthread_init failed\n");
        return 1;
    }

    printf("=== Day 3: Preemptive Round-Robin Demo (10 ms SIGALRM quantum) ===\n");
    printf("Spawning %d CPU-bound threads with ZERO uthread_yield() calls...\n\n",
           NUM_WORKERS);

    preempt_arg_t args[NUM_WORKERS] = {
        { "CPU-Worker-1", 0 },
        { "CPU-Worker-2", 0 },
        { "CPU-Worker-3", 0 }
    };
    uthread_t threads[NUM_WORKERS];

    for (int i = 0; i < NUM_WORKERS; i++) {
        if (uthread_create(&threads[i], cpu_worker, &args[i]) != 0) {
            fprintf(stderr, "uthread_create failed\n");
            return 1;
        }
    }

    /* Turn on 10 ms preemptive time-slicing */
    if (uthread_preempt_start(10) != 0) {
        fprintf(stderr, "uthread_preempt_start failed\n");
        return 1;
    }

    for (int i = 0; i < NUM_WORKERS; i++) {
        void *ret = NULL;
        uthread_join(threads[i], &ret);
        printf("[main] Joined %s -> completed %ld/%d rounds\n",
               args[i].name, (long)(intptr_t)ret, OUTER_ROUNDS);
    }

    uthread_preempt_stop();

    /* Print execution timeline and count observed thread switches */
    int switches = 0;
    printf("\nExecution timeline (TID order):\n");
    for (int i = 0; i < trace_idx; i++) {
        printf("%d ", trace_buf[i]);
        if (i > 0 && trace_buf[i] != trace_buf[i - 1]) {
            switches++;
        }
        if ((i + 1) % 30 == 0) {
            printf("\n");
        }
    }
    printf("\n\nObserved preemptive switches in trace: %d\n", switches);

    if (switches > NUM_WORKERS - 1) {
        printf("PASS: Threads interleaved preemptively without calling yield()!\n");
    } else {
        printf("NOTE: Increase INNER_BURN if your CPU finished too fast for 10 ms slices.\n");
    }

    return 0;
}