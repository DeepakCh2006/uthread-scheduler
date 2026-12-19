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

## Architecture

### Scheduler & Synchronization Overview
```mermaid
flowchart TB
    subgraph API["Public Threading & Sync API (include/uthread.h)"]
        direction LR
        A1["Thread Lifecycle<br/>create / yield / join / exit"]
        A2["Synchronization<br/>Mutex (PI) / Sem / CondVar"]
        A3["Timing<br/>preempt_start / sleep_ms"]
    end

    subgraph Timer["Preemption Engine"]
        T1["setitimer(ITIMER_REAL)<br/>SIGALRM Handler"]
        T2["sigprocmask(SIG_BLOCK)<br/>Critical Section Guard"]
    end

    subgraph Core["Priority + Round-Robin Scheduler (src/uthread.c)"]
        RQ["8-Level Priority Ready Queues<br/>ready_queues[7] (High) .. ready_queues[0] (Low)<br/>Intrusive O(1) FIFO per level"]
        CPU["current_thread<br/>swapcontext() + Trampoline"]
    end

    subgraph Blocked["Blocking Wait Queues (Zero Busy-Wait)"]
        direction LR
        WQ1["Mutex Wait Queue<br/>+ Priority Inheritance Boost"]
        WQ2["Semaphore & CondVar<br/>Wait Queues"]
        WQ3["Monotonic Sleep Queue<br/>CLOCK_MONOTONIC"]
    end

    subgraph Mem["Per-Thread Memory Layout"]
        M1["TCB (uthread_tcb_t)<br/>ucontext_t, priorities, next*"]
        M2["mmap() 64 KB Stack<br/>+ PROT_NONE Guard Page"]
    end

    API --> Core
    Timer --> Core
    RQ -->|"Pop highest prio"| CPU
    CPU -->|"yield / SIGALRM"| RQ
    CPU -->|"lock / wait / sleep"| Blocked
    Blocked -->|"unlock / post / signal / wake"| RQ
    Core --- Mem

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