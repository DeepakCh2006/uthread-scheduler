#include "uthread.h"
#include <signal.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <sys/wait.h>
#include <unistd.h>

static int tests_passed = 0;
static int tests_failed = 0;

#define ASSERT_TRUE(name, cond) do { \
    if (cond) { \
        printf("[PASS] %s\n", (name)); \
        tests_passed++; \
    } else { \
        printf("[FAIL] %s (line %d)\n", (name), __LINE__); \
        tests_failed++; \
    } \
} while (0)

/* ---- Test 1: Basic Create / Join / Return Value ---- */
static void *ret_worker(void *arg) {
    long x = (long)(intptr_t)arg;
    uthread_yield();
    return (void *)(intptr_t)(x * 2);
}

static void test_create_join(void) {
    uthread_t t1, t2;
    void *r1 = NULL, *r2 = NULL;
    uthread_create(&t1, ret_worker, (void *)(intptr_t)21);
    uthread_create(&t2, ret_worker, (void *)(intptr_t)50);
    uthread_join(t1, &r1);
    uthread_join(t2, &r2);
    ASSERT_TRUE("Create, yield, join & return values",
                (long)(intptr_t)r1 == 42 && (long)(intptr_t)r2 == 100);
}

/* ---- Test 2: Mutex Mutual Exclusion & Owner Check ---- */
static uthread_mutex_t t_mtx;
static int t_cnt = 0;

static void *mtx_worker(void *arg) {
    (void)arg;
    for (int i = 0; i < 1000; i++) {
        uthread_mutex_lock(&t_mtx);
        t_cnt++;
        uthread_mutex_unlock(&t_mtx);
    }
    return NULL;
}

static void test_mutex(void) {
    uthread_mutex_init(&t_mtx);
    t_cnt = 0;
    int bad_unlock = uthread_mutex_unlock(&t_mtx);

    uthread_preempt_start(5);
    uthread_t th[4];
    for (int i = 0; i < 4; i++) uthread_create(&th[i], mtx_worker, NULL);
    for (int i = 0; i < 4; i++) uthread_join(th[i], NULL);
    uthread_preempt_stop();

    int d_ok = uthread_mutex_destroy(&t_mtx);
    ASSERT_TRUE("Mutex exclusion, bad-unlock guard & destroy",
                bad_unlock == -1 && t_cnt == 4000 && d_ok == 0);
}

/* ---- Test 3: Semaphore Bounded Buffer ---- */
static uthread_sem_t s_empty, s_full;
static uthread_mutex_t s_mtx;
static int s_buf[4], s_in = 0, s_out = 0;

static void *s_prod(void *arg) {
    (void)arg;
    long sum = 0;
    for (int i = 1; i <= 20; i++) {
        uthread_sem_wait(&s_empty);
        uthread_mutex_lock(&s_mtx);
        s_buf[s_in] = i;
        s_in = (s_in + 1) % 4;
        sum += i;
        uthread_mutex_unlock(&s_mtx);
        uthread_sem_post(&s_full);
    }
    return (void *)(intptr_t)sum;
}

static void *s_cons(void *arg) {
    (void)arg;
    long sum = 0;
    for (int i = 0; i < 20; i++) {
        uthread_sem_wait(&s_full);
        uthread_mutex_lock(&s_mtx);
        sum += s_buf[s_out];
        s_out = (s_out + 1) % 4;
        uthread_mutex_unlock(&s_mtx);
        uthread_sem_post(&s_empty);
    }
    return (void *)(intptr_t)sum;
}

static void test_semaphore(void) {
    uthread_sem_init(&s_empty, 4);
    uthread_sem_init(&s_full, 0);
    uthread_mutex_init(&s_mtx);
    uthread_t p, c;
    void *rp = NULL, *rc = NULL;
    uthread_create(&p, s_prod, NULL);
    uthread_create(&c, s_cons, NULL);
    uthread_join(p, &rp);
    uthread_join(c, &rc);
    uthread_sem_destroy(&s_empty);
    uthread_sem_destroy(&s_full);
    uthread_mutex_destroy(&s_mtx);
    ASSERT_TRUE("Semaphore producer-consumer integrity",
                (long)(intptr_t)rp == 210 && (long)(intptr_t)rc == 210);
}

/* ---- Test 4: Priority Inheritance (deterministic handshake) ---- */
static uthread_mutex_t pi_mtx;
static volatile int pi_low_locked = 0;
static volatile int pi_go = 0;
static volatile int pi_boosted_prio = 0;
static int pi_order[3], pi_idx = 0;

static void *pi_low(void *arg) {
    (void)arg;
    uthread_mutex_lock(&pi_mtx);
    pi_low_locked = 1;
    while (!pi_go) {
        uthread_yield();
    }
    pi_boosted_prio = uthread_get_priority();
    for (volatile int k = 0; k < 2000000; k++) {}
    uthread_mutex_unlock(&pi_mtx);
    pi_order[pi_idx++] = 1;
    return NULL;
}

static void *pi_med(void *arg) {
    (void)arg;
    for (volatile int k = 0; k < 2000000; k++) {}
    pi_order[pi_idx++] = 2;
    return NULL;
}

static void *pi_high(void *arg) {
    (void)arg;
    uthread_mutex_lock(&pi_mtx);
    uthread_mutex_unlock(&pi_mtx);
    pi_order[pi_idx++] = 3;
    return NULL;
}

static void test_priority_inheritance(void) {
    uthread_set_priority(7);
    uthread_preempt_start(5);
    uthread_mutex_init_pi(&pi_mtx);
    pi_idx = 0;
    pi_low_locked = 0;
    pi_go = 0;
    pi_boosted_prio = 0;

    uthread_t tl, tm, th;
    uthread_create_prio(&tl, pi_low, NULL, 1);
    while (!pi_low_locked) {
        uthread_sleep_ms(2);
    }
    pi_go = 1;
    uthread_create_prio(&th, pi_high, NULL, 6);
    uthread_create_prio(&tm, pi_med, NULL, 4);

    uthread_join(th, NULL);
    uthread_join(tm, NULL);
    uthread_join(tl, NULL);
    uthread_mutex_destroy(&pi_mtx);
    uthread_preempt_stop();
    uthread_set_priority(UTHREAD_DEFAULT_PRIO);

    ASSERT_TRUE("Priority Inheritance boosts LOW to 6 & finishes HIGH before MED",
                pi_boosted_prio == 6 && pi_order[0] == 3);
}

/* ---- Test 5: Guard-Page Stack Overflow Detection (isolated in fork) ---- */
static void recurse_forever(volatile int depth) {
    volatile char chunk[4096];
    chunk[0] = (char)(depth & 0xFF);
    if (depth >= 0) {
        recurse_forever(depth + 1);
    }
    (void)chunk;
}

static void *overflow_worker(void *arg) {
    (void)arg;
    recurse_forever(1);
    return NULL;
}

static void test_guard_page(void) {
    fflush(stdout);
    pid_t pid = fork();
    if (pid == 0) {
        uthread_t t;
        uthread_create(&t, overflow_worker, NULL);
        uthread_join(t, NULL);
        _exit(0);
    }

    int status = 0;
    waitpid(pid, &status, 0);
    int caught_sigsegv = WIFSIGNALED(status) && (WTERMSIG(status) == SIGSEGV);
    ASSERT_TRUE("PROT_NONE guard page catches stack overflow with SIGSEGV",
                caught_sigsegv);
}

int main(void) {
    uthread_init();
    printf("=== uthread-scheduler Automated Test Suite ===\n");

    test_create_join();
    test_mutex();
    test_semaphore();
    test_priority_inheritance();
    test_guard_page();

    printf("\nSummary: %d passed, %d failed\n", tests_passed, tests_failed);
    return (tests_failed == 0) ? 0 : 1;
}
