#include <stdio.h>
#include <ucontext.h>

int main(void) {
    ucontext_t ctx;
    volatile int count = 0;  // 'volatile' keeps 'count' in memory, not cached in a register

    // Save the current CPU context into 'ctx'
    if (getcontext(&ctx) == -1) {
        perror("getcontext failed");
        return 1;
    }

    count++;
    printf("Checkpoint reached! count = %d\n", count);

    // Jump back to the saved checkpoint until count reaches 3
    if (count < 3) {
        printf("Reloading context...\n");
        setcontext(&ctx);
    }

    printf("Done! Exiting cleanly.\n");
    return 0;
}