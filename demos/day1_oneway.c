#include <stdio.h>
#include <stdlib.h>
#include <ucontext.h>

#define STACK_SIZE (64 * 1024)  // 64 KB private stack

static ucontext_t main_ctx;
static ucontext_t worker_ctx;

void worker_func(void) {
    printf("[worker] Hello from worker_func! Running on my own stack.\n");
    printf("[worker] Returning now -> uc_link will take us back to main.\n");
}

int main(void) {
    // 1. Allocate a 64 KB stack for the worker
    char *worker_stack = malloc(STACK_SIZE);
    if (!worker_stack) {
        perror("malloc failed");
        return 1;
    }

    // 2. Initialize worker_ctx with valid defaults
    if (getcontext(&worker_ctx) == -1) {
        perror("getcontext failed");
        free(worker_stack);
        return 1;
    }

    // 3. Give worker_ctx its own stack and tell it to return to main_ctx
    worker_ctx.uc_stack.ss_sp = worker_stack;
    worker_ctx.uc_stack.ss_size = STACK_SIZE;
    worker_ctx.uc_link = &main_ctx;

    // 4. Wire worker_ctx to start running worker_func (0 arguments)
    makecontext(&worker_ctx, worker_func, 0);

    printf("[main] Switching to worker...\n");

    // 5. Save main's state in main_ctx, and jump into worker_ctx
    if (swapcontext(&main_ctx, &worker_ctx) == -1) {
        perror("swapcontext failed");
        free(worker_stack);
        return 1;
    }

    // Execution resumes right here after worker_func returns!
    printf("[main] Back in main! Cleaning up.\n");
    free(worker_stack);
    return 0;
}