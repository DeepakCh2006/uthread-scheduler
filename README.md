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
```

### Thread Lifecycle State Machine
```mermaid
stateDiagram-v2
    [*] --> READY: uthread_create
    READY --> RUNNING: schedule / swapcontext
    RUNNING --> READY: uthread_yield or SIGALRM
    RUNNING --> BLOCKED: mutex_lock / sem_wait / cond_wait / sleep_ms / join
    BLOCKED --> READY: unlock / post / signal / timer expire / target exit
    RUNNING --> TERMINATED: uthread_exit or return via trampoline
    TERMINATED --> [*]: uthread_join frees TCB and munmaps stack
```

## Verified Results (Ubuntu 24.04 ARM64)
| Test / Benchmark | Result |
| :--- | :--- |
| Context-Switch Latency (100,000 switches) | **455.5 ns / switch** (45.55 ms total) |
| 50-Thread Preemptive Mutex Stress Test | **50,000 / 50,000** ops (zero lost updates) |
| Priority Inversion (PI OFF vs PI ON) | **MED → HIGH → LOW** fixed to **HIGH → MED → LOW** |
| Guard-Page Stack Overflow Test | Caught deterministically with **SIGSEGV** |
| Automated Test Suite (`make test`) | **5 / 5 PASS** |

## Limitations & Trade-offs
* **M:1 Single-Core Concurrency:** Built on POSIX `ucontext_t` and `SIGALRM`, all user threads multiplex onto a single OS thread (single CPU core) and cannot achieve multi-core parallelism.
* **Async-Signal Safety:** Timer-driven preemption via `SIGALRM` can interrupt non-reentrant `libc` calls (e.g., `malloc`, `printf`). Scheduler internals and synchronization paths are protected with `sigprocmask(SIG_BLOCK)`, while user-space demos avoid calling non-async-signal-safe functions inside preempted hot loops.
* **Portability:** `ucontext.h` is deprecated in newer POSIX standards in favor of custom assembly context switches, though it remains ideal for demonstrating OS scheduling mechanics cleanly in C.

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
```

## Build & Run (Linux / Ubuntu ARM64)
```bash
make clean && make all
make test
```

Run individual demos:
```bash
./build/day2_cooperative
./build/day3_preemptive
./build/day4_sync
./build/day5_priority_pi
./build/day6_bench_stress
```
