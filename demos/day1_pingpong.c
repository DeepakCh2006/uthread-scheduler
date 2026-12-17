#include <stdio.h>
#include <stdlib.h>
#include <ucontext.h>

#define STACK_SIZE (64 * 1024)
#define ROUNDS 5

static ucontext_t main_ctx;
static ucontext_t ctx_a;
static ucontext_t ctx_b;

void func_a(void) {
    for (int i = 1; i <= ROUNDS; i++) {
        printf("[A] PING (round %d)\n", i);
        // Save A's state into ctx_a, then jump to B (ctx_b)
        swapcontext(&ctx_a, &ctx_b);
    }
    printf("[A] Finished all rounds! Returning to main via uc_link.\n");
}

void func_b(void) {
    for (int i = 1; i <= ROUNDS; i++) {
        printf("[B] PONG (round %d)\n", i);
        // Save B's state into ctx_b, then jump back to A (ctx_a)
        swapcontext(&ctx_b, &ctx_a);
    }
    printf("[B] Finished all rounds! Returning to main via uc_link.\n");
}

int main(void) {
    char *stack_a = malloc(STACK_SIZE);
    char *stack_b = malloc(STACK_SIZE);
    if (!stack_a || !stack_b) {
        perror("malloc failed");
        free(stack_a);
        free(stack_b);
        return 1;
    }

    // Set up context A
    getcontext(&ctx_a);
    ctx_a.uc_stack.ss_sp = stack_a;
    ctx_a.uc_stack.ss_size = STACK_SIZE;
    ctx_a.uc_link = &main_ctx;
    makecontext(&ctx_a, func_a, 0);

    // Set up context B
    getcontext(&ctx_b);
    ctx_b.uc_stack.ss_sp = stack_b;
    ctx_b.uc_stack.ss_size = STACK_SIZE;
    ctx_b.uc_link = &main_ctx;
    makecontext(&ctx_b, func_b, 0);

    printf("[main] Starting ping-pong...\n");
    swapcontext(&main_ctx, &ctx_a);

    printf("[main] Ping-pong complete! Freeing stacks.\n");
    free(stack_a);
    free(stack_b);
    return 0;
}