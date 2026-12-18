// SPDX-License-Identifier: GPL-2.0-only
#include <stdio.h>
#include <sys/syscall.h>
#include <time.h>
#include <unistd.h>

static long long ns(void) {
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return t.tv_sec * 1000000000LL + t.tv_nsec;
}

int main(void) {
    for (int i = 0; i < 1000; i++)
        syscall(SYS_getpid);
    for (int run = 0; run < 5; run++) {
        long long start = ns();
        for (int i = 0; i < 20000; i++)
            syscall(SYS_getpid);
        printf(" %.1f", (ns() - start) / 20000.0);
    }
    puts("");
}
