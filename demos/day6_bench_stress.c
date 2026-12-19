#include "uthread.h"
#include <stdint.h>
#include <stdio.h>
#include <time.h>

static uint64_t now_ns(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint64_t)ts.tv_sec * 1000000000ULL + (uint64_t)ts.tv_nsec;
}

/* ---------------- 1. Context-Switch Latency Benchmark ---------------- */

#define BENCH_SWITCHES 50000

static void *ping_bench_fn(void *arg) {
    (void)arg;
    for (int i = 0; i < BENCH_SWITCHES; i++) {
        uthread_yield();
    }
    return NULL;
}

/* ---------------- 2. Condition Variable Broadcast Demo ---------------- */

#define COND_WAITERS 4
static uthread_mutex_t cond_mtx;
static uthread_cond_t  cond_var;
static int ready_flag = 0;
static int woken_count = 0;

static void *cond_waiter_fn(void *arg) {
    int id = *(int *)arg;
    uthread_mutex_lock(&cond_mtx);
    while (!ready_flag) {
        uthread_cond_wait(&cond_var, &cond_mtx);
    }
    woken_count++;
    printf("  [Waiter %d] woke up from cond_broadcast! (woken=%d)\n", id, woken_count);
    uthread_mutex_unlock(&cond_mtx);
    return NULL;
}

/* ---------------- 3. 50-Thread Preemptive Stress Test ---------------- */

#define STRESS_THREADS 50
#define STRESS_ITERS   1000
static uthread_mutex_t stress_mtx;
static long stress_counter = 0;

static void *stress_worker_fn(void *arg) {
    (void)arg;
    for (int i = 0; i < STRESS_ITERS; i++) {
        uthread_mutex_lock(&stress_mtx);
        stress_counter++;
        uthread_mutex_unlock(&stress_mtx);
        if ((i % 250) == 0) {
            uthread_yield();
        }
    }
    return NULL;
}

int main(void) {
    uthread_init();

    /* 1. Context-Switch Latency Benchmark (cooperative, no timer noise) */
    printf("=== Day 6 Benchmark: User-Space Context-Switch Latency ===\n");
    uthread_t b1, b2;
    uint64_t t0 = now_ns();
    uthread_create(&b1, ping_bench_fn, NULL);
    uthread_create(&b2, ping_bench_fn, NULL);
    uthread_join(b1, NULL);
    uthread_join(b2, NULL);
    uint64_t elapsed_ns = now_ns() - t0;
    double ns_per_switch = (double)elapsed_ns / (double)(BENCH_SWITCHES * 2);
    printf("  Total switches: %d | Elapsed: %.2f ms | Avg: %.1f ns/switch\n\n",
           BENCH_SWITCHES * 2, (double)elapsed_ns / 1e6, ns_per_switch);

    /* 2. Non-Busy-Waiting Sleep Test */
    printf("=== Day 6 Test: uthread_sleep_ms(100) ===\n");
    uint64_t s0 = now_ns();
    uthread_sleep_ms(100);
    double slept_ms = (double)(now_ns() - s0) / 1e6;
    printf("  Requested: 100 ms | Actual: %.2f ms -> %s\n\n",
           slept_ms, (slept_ms >= 95.0 && slept_ms <= 200.0) ? "PASS" : "CHECK");

    /* 3. Condition Variable Broadcast Test */
    printf("=== Day 6 Test: Condition Variable Broadcast ===\n");
    uthread_mutex_init(&cond_mtx);
    uthread_cond_init(&cond_var);
    uthread_t cw[COND_WAITERS];
    int cids[COND_WAITERS] = { 1, 2, 3, 4 };
    for (int i = 0; i < COND_WAITERS; i++) {
        uthread_create(&cw[i], cond_waiter_fn, &cids[i]);
    }
    /* Let all waiters enter cond_wait */
    uthread_sleep_ms(20);

    uthread_mutex_lock(&cond_mtx);
    ready_flag = 1;
    uthread_cond_broadcast(&cond_var);
    uthread_mutex_unlock(&cond_mtx);

    for (int i = 0; i < COND_WAITERS; i++) {
        uthread_join(cw[i], NULL);
    }
    uthread_cond_destroy(&cond_var);
    uthread_mutex_destroy(&cond_mtx);
    printf("  Woken waiters: %d/%d -> %s\n\n",
           woken_count, COND_WAITERS, (woken_count == COND_WAITERS) ? "PASS" : "FAIL");

    /* 4. 50-Thread Preemptive Stress Test */
    printf("=== Day 6 Stress Test: %d Concurrent Threads x %d Mutex Ops ===\n",
           STRESS_THREADS, STRESS_ITERS);
    uthread_mutex_init(&stress_mtx);
    uthread_preempt_start(5);

    uthread_t st[STRESS_THREADS];
    for (int i = 0; i < STRESS_THREADS; i++) {
        uthread_create(&st[i], stress_worker_fn, NULL);
    }
    for (int i = 0; i < STRESS_THREADS; i++) {
        uthread_join(st[i], NULL);
    }

    uthread_preempt_stop();
    uthread_mutex_destroy(&stress_mtx);

    long expected = (long)STRESS_THREADS * STRESS_ITERS;
    printf("  Expected = %ld | Actual = %ld -> %s\n",
           expected, stress_counter, (stress_counter == expected) ? "PASS" : "FAIL");

    return 0;
}