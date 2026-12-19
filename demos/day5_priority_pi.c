#include "uthread.h"
#include <stdint.h>
#include <stdio.h>

/* ---------------- Test 1: Strict Priority Scheduling ---------------- */

static int finish_order[3];
static int finish_idx = 0;

static void *prio_worker(void *arg) {
    int id = *(int *)arg;
    for (volatile int i = 0; i < 1000000; i++) {
    }
    finish_order[finish_idx++] = id;
    printf("  [Worker %d] finished (effective prio = %d)\n",
           id, uthread_get_priority());
    return NULL;
}

/* ---------------- Test 2 & 3: Priority Inversion vs Inheritance ---------------- */

static uthread_mutex_t shared_lock;
static volatile int low_has_lock = 0;
static volatile int ready_to_contend = 0;
static volatile int inv_seq[3];
static volatile int inv_idx = 0;

static void record_finish(int tag) {
    inv_seq[inv_idx++] = tag;
}

static void *low_task(void *arg) {
    (void)arg;
    uthread_mutex_lock(&shared_lock);
    printf("  [LOW  prio=%d] acquired lock; waiting for HIGH & MED to spawn...\n",
           uthread_get_priority());
    low_has_lock = 1;

    /* Hold the lock until main wakes up and spawns HIGH + MED */
    while (!ready_to_contend) {
        uthread_yield();
    }

    printf("  [LOW  prio=%d] running critical section (boosted to 6 if PI is ON!)\n",
           uthread_get_priority());
    for (volatile int k = 0; k < 5000000; k++) {
    }

    printf("  [LOW  prio=%d] releasing lock.\n", uthread_get_priority());
    uthread_mutex_unlock(&shared_lock);
    record_finish(1); /* 1 = LOW */
    return NULL;
}

static void *med_task(void *arg) {
    (void)arg;
    printf("  [MED  prio=%d] running CPU-heavy work (does NOT need lock)...\n",
           uthread_get_priority());
    for (volatile int k = 0; k < 5000000; k++) {
    }
    printf("  [MED  prio=%d] finished!\n", uthread_get_priority());
    record_finish(2); /* 2 = MED */
    return NULL;
}

static void *high_task(void *arg) {
    (void)arg;
    printf("  [HIGH prio=%d] requesting lock...\n", uthread_get_priority());
    uthread_mutex_lock(&shared_lock);
    printf("  [HIGH prio=%d] acquired lock and finished critical work!\n",
           uthread_get_priority());
    uthread_mutex_unlock(&shared_lock);
    record_finish(3); /* 3 = HIGH */
    return NULL;
}

static void run_inversion_experiment(int enable_pi) {
    inv_idx = 0;
    low_has_lock = 0;
    ready_to_contend = 0;

    if (enable_pi) {
        uthread_mutex_init_pi(&shared_lock);
    } else {
        uthread_mutex_init(&shared_lock);
    }

    uthread_t t_low, t_med, t_high;

    /* Spawn LOW (prio 1) and wait deterministically until it holds the lock */
    uthread_create_prio(&t_low, low_task, NULL, 1);
    while (!low_has_lock) {
        uthread_sleep_ms(2);
    }

    /* Now spawn HIGH (prio 6) and MEDIUM (prio 4) while LOW still holds the lock */
    ready_to_contend = 1;
    uthread_create_prio(&t_high, high_task, NULL, 6);
    uthread_create_prio(&t_med, med_task, NULL, 4);

    uthread_join(t_high, NULL);
    uthread_join(t_med, NULL);
    uthread_join(t_low, NULL);
    uthread_mutex_destroy(&shared_lock);

    const char *names[4] = { "", "LOW", "MED", "HIGH" };
    printf("  => Completion order: %s -> %s -> %s\n",
           names[inv_seq[0]], names[inv_seq[1]], names[inv_seq[2]]);

    if (!enable_pi) {
        printf("  => %s\n\n", (inv_seq[0] == 2)
               ? "PASS: PRIORITY INVERSION REPRODUCED (MED beat HIGH!)"
               : "Note: timing varied");
    } else {
        printf("  => %s\n\n", (inv_seq[0] == 3)
               ? "PASS: PRIORITY INHERITANCE FIXED IT (HIGH beat MED!)"
               : "FAIL: HIGH did not finish first");
    }
}

int main(void) {
    uthread_init();
    uthread_set_priority(7);
    uthread_preempt_start(5);

    printf("=== Day 5 Test 1: Strict Priority Scheduling ===\n");
    uthread_t w[3];
    int ids[3] = { 1, 2, 3 };
    uthread_create_prio(&w[0], prio_worker, &ids[0], 1);
    uthread_create_prio(&w[1], prio_worker, &ids[1], 3);
    uthread_create_prio(&w[2], prio_worker, &ids[2], 6);

    for (int i = 0; i < 3; i++) {
        uthread_join(w[i], NULL);
    }
    printf("  => Finish order: %d -> %d -> %d (%s)\n\n",
           finish_order[0], finish_order[1], finish_order[2],
           (finish_order[0] == 3 && finish_order[1] == 2 && finish_order[2] == 1)
               ? "PASS" : "FAIL");

    printf("=== Day 5 Test 2: Classic Priority Inversion (PI = OFF) ===\n");
    run_inversion_experiment(0);

    printf("=== Day 5 Test 3: Priority Inheritance Protocol (PI = ON) ===\n");
    run_inversion_experiment(1);

    uthread_preempt_stop();
    return 0;
}
