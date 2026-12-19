#include "uthread.h"
#include <stdio.h>

/* ---------------- Part 1 & 2: Mutex Race Condition Test ---------------- */

#define RACE_THREADS   4
#define RACE_ITERS     4000

static volatile int shared_counter = 0;
static uthread_mutex_t counter_mutex;

static void *unsafe_incrementer(void *arg) {
    (void)arg;
    for (int i = 0; i < RACE_ITERS; i++) {
        int tmp = shared_counter;
        /* Tiny delay widens the read-modify-write window so preemption exposes the race */
        for (volatile int d = 0; d < 1500; d++) {
        }
        shared_counter = tmp + 1;
    }
    return NULL;
}

static void *safe_incrementer(void *arg) {
    (void)arg;
    for (int i = 0; i < RACE_ITERS; i++) {
        uthread_mutex_lock(&counter_mutex);
        int tmp = shared_counter;
        for (volatile int d = 0; d < 1500; d++) {
        }
        shared_counter = tmp + 1;
        uthread_mutex_unlock(&counter_mutex);
    }
    return NULL;
}

/* ---------------- Part 3: Producer-Consumer Bounded Buffer ---------------- */

#define BUF_SIZE        4
#define NUM_PRODUCERS   2
#define NUM_CONSUMERS   2
#define ITEMS_PER_PROD  10

static int buffer[BUF_SIZE];
static int buf_in = 0;
static int buf_out = 0;

static uthread_sem_t sem_empty;
static uthread_sem_t sem_full;
static uthread_mutex_t buf_mutex;

static void *producer_fn(void *arg) {
    int prod_id = *(int *)arg;
    long sum = 0;

    for (int i = 1; i <= ITEMS_PER_PROD; i++) {
        int item = prod_id * 100 + i;

        uthread_sem_wait(&sem_empty);
        uthread_mutex_lock(&buf_mutex);

        buffer[buf_in] = item;
        buf_in = (buf_in + 1) % BUF_SIZE;
        sum += item;

        uthread_mutex_unlock(&buf_mutex);
        uthread_sem_post(&sem_full);
    }

    return (void *)(intptr_t)sum;
}

static void *consumer_fn(void *arg) {
    (void)arg;
    long sum = 0;

    for (int i = 0; i < ITEMS_PER_PROD; i++) {
        uthread_sem_wait(&sem_full);
        uthread_mutex_lock(&buf_mutex);

        int item = buffer[buf_out];
        buf_out = (buf_out + 1) % BUF_SIZE;
        sum += item;

        uthread_mutex_unlock(&buf_mutex);
        uthread_sem_post(&sem_empty);
    }

    return (void *)(intptr_t)sum;
}

int main(void) {
    if (uthread_init() != 0) {
        fprintf(stderr, "uthread_init failed\n");
        return 1;
    }

    int expected = RACE_THREADS * RACE_ITERS;

    /* Enable 5 ms preemption for all Day 4 tests */
    uthread_preempt_start(5);

    /* ---- TEST 1: Unprotected counter (shows real data race) ---- */
    printf("=== Day 4 Test 1: Unprotected Shared Counter (No Mutex) ===\n");
    shared_counter = 0;
    uthread_t t_unsafe[RACE_THREADS];
    for (int i = 0; i < RACE_THREADS; i++) {
        uthread_create(&t_unsafe[i], unsafe_incrementer, NULL);
    }
    for (int i = 0; i < RACE_THREADS; i++) {
        uthread_join(t_unsafe[i], NULL);
    }
    printf("Expected = %d | Actual = %d -> %s\n\n",
           expected, shared_counter,
           (shared_counter < expected) ? "DATA RACE EXPOSED (lost updates!)" : "No race observed");

    /* ---- TEST 2: Mutex-protected counter (exact result) ---- */
    printf("=== Day 4 Test 2: Mutex-Protected Shared Counter ===\n");
    uthread_mutex_init(&counter_mutex);
    shared_counter = 0;
    uthread_t t_safe[RACE_THREADS];
    for (int i = 0; i < RACE_THREADS; i++) {
        uthread_create(&t_safe[i], safe_incrementer, NULL);
    }
    for (int i = 0; i < RACE_THREADS; i++) {
        uthread_join(t_safe[i], NULL);
    }
    uthread_mutex_destroy(&counter_mutex);
    printf("Expected = %d | Actual = %d -> %s\n\n",
           expected, shared_counter,
           (shared_counter == expected) ? "PASS (zero lost updates!)" : "FAIL");

    /* ---- TEST 3: Producer-Consumer with Semaphores + Mutex ---- */
    printf("=== Day 4 Test 3: Producer-Consumer Bounded Buffer (Semaphores) ===\n");
    uthread_sem_init(&sem_empty, BUF_SIZE);
    uthread_sem_init(&sem_full, 0);
    uthread_mutex_init(&buf_mutex);

    uthread_t prods[NUM_PRODUCERS];
    uthread_t cons[NUM_CONSUMERS];
    int prod_ids[NUM_PRODUCERS] = { 1, 2 };

    for (int i = 0; i < NUM_PRODUCERS; i++) {
        uthread_create(&prods[i], producer_fn, &prod_ids[i]);
    }
    for (int i = 0; i < NUM_CONSUMERS; i++) {
        uthread_create(&cons[i], consumer_fn, NULL);
    }

    long total_produced = 0;
    long total_consumed = 0;
    for (int i = 0; i < NUM_PRODUCERS; i++) {
        void *ret = NULL;
        uthread_join(prods[i], &ret);
        total_produced += (long)(intptr_t)ret;
    }
    for (int i = 0; i < NUM_CONSUMERS; i++) {
        void *ret = NULL;
        uthread_join(cons[i], &ret);
        total_consumed += (long)(intptr_t)ret;
    }

    uthread_sem_destroy(&sem_empty);
    uthread_sem_destroy(&sem_full);
    uthread_mutex_destroy(&buf_mutex);
    uthread_preempt_stop();

    printf("Total Produced Sum = %ld | Total Consumed Sum = %ld -> %s\n",
           total_produced, total_consumed,
           (total_produced == total_consumed) ? "PASS (every item delivered intact!)" : "FAIL");

    return 0;
}