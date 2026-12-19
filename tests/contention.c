// SPDX-License-Identifier: GPL-2.0-only
#define _GNU_SOURCE
#include <sched.h>
#include <stdio.h>
#include <sys/syscall.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

static unsigned long long now(void) {
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return t.tv_sec * 1000000000ULL + t.tv_nsec;
}

int main(int argc, char **argv) {
    (void)argv;
    if (argc == 2) {
        for (int i = 0; i < 256; ++i) {
            pid_t child = fork();
            if (!child)
                _exit(0);
            if (child < 0 || waitpid(child, NULL, 0) != child)
                return 1;
        }
        return 0;
    }
    cpu_set_t cpu;
    CPU_ZERO(&cpu);
    CPU_SET(0, &cpu);
    if (sched_setaffinity(0, sizeof cpu, &cpu))
        return 1;
    for (int i = 0; i < 4; i++) {
        pid_t child = fork();
        if (child < 0)
            return 1;
        if (child)
            continue;
        for (int j = 0; j < 100; j++)
            syscall(SYS_getpgid, 0);
        usleep(100000);
        unsigned long long end = now() + 1500000000ULL;
        while (now() < end) {}
        FILE *f = fopen("/proc/self/schedstat", "r");
        unsigned long long wait_ns;
        if (!f || fscanf(f, "%*s %llu", &wait_ns) != 1 || !wait_ns)
            return 1;
        fclose(f);
        printf("WAIT_NS %llu\n", wait_ns);
        return 0;
    }
    for (int i = 0; i < 4; i++) {
        int status;
        if (wait(&status) < 0 || !WIFEXITED(status) || WEXITSTATUS(status))
            return 1;
    }
    return 0;
}
