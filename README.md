# uthread-scheduler

A preemptive, priority-based user-space threading library (`uthread`) written in C on ARM64 Linux from scratch — implementing context switching, `SIGALRM` preemption, hardware guard-page stacks, blocking mutexes with Priority Inheritance, counting semaphores, sleep queues, and condition variables.

## Features
* **User-Space Context Switching:** Built on POSIX `ucontext_t` (`getcontext`, `makecontext`, `swapcontext`) with a 64-bit safe trampoline launch pattern.
* **Hardware Guard-Page Stacks:** Each thread stack is allocated via `mmap()` with a `PROT_NONE` guard page at the stack floor to immediately trap stack overflows with `SIGSEGV`.
* **Preemptive Multi-Level Priority Scheduler:** 8 priority levels (`0`–`7`) with Round-Robin scheduling within each priority, driven by `setitimer(ITIMER_REAL)` + `SIGALRM` and signal-masked critical sections.
* **Synchronization Primitives (Zero Busy-Waiting):**
  * Blocking **Mutexes** (`uthread_mutex_t`) with optional **Priority Inheritance Protocol (PIP)** to prevent unbounded priority inversion.
  * Blocking **Counting Semaphores** (`uthread_sem_t`).
  * **Condition Variables** (`uthread_cond_t` — `wait`, `signal`, `broadcast`).
  * Monotonic **Sleep Queue** (`uthread_sleep_ms`).
* **Zero-Allocation Queue Operations:** Intrusive linked lists inside `uthread_tcb_t` avoid `malloc()` during context switches and lock/unlock paths.

## Project Structure
```text
uthread-scheduler/
├── include/uthread.h           # Public API, TCB, and synchronization structs
├── src/uthread.c               # Scheduler, preemption, stacks, sync primitives
├── demos/
│   ├── day1_*.c                # ucontext fundamentals & ping-pong
│   ├── day2_cooperative.c      # Cooperative Round-Robin demo
│   ├── day3_preemptive.c       # SIGALRM preemptive scheduling demo
│   ├── day4_sync.c             # Mutex race fix & Producer-Consumer semaphores
│   ├── day5_priority_pi.c      # Priority scheduling & Priority Inheritance demo
│   └── day6_bench_stress.c     # Latency benchmark, condvar & 50-thread stress test
├── tests/test_suite.c          # Automated unit, integration & guard-page tests
└── Makefile