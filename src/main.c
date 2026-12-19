// SPDX-License-Identifier: GPL-2.0-only
#define _GNU_SOURCE
#include "metrics.h"
#include <errno.h>
#include <math.h>
#include <signal.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>
static int syscall_id = -1, capacity = 65536, no_syscalls;
#ifndef PROC_ONLY
#include <bpf/bpf.h>
#include <bpf/libbpf.h>
static struct bpf_object *obj;
// Bind the verified build artifact to the executable, independent of cwd.
asm(".pushsection .rodata\n.balign 8\nprobes_start:\n"
    ".incbin \"build/probes.bpf.o\"\nprobes_end:\n.popsection");
extern const unsigned char probes_start[], probes_end[];
static struct bpf_link **links;
static int nlinks, ncpu, fd;
static struct totals *percpu;

static void cleanup(void) {
    while (nlinks)
        bpf_link__destroy(links[--nlinks]);
    free(links);
    bpf_object__close(obj);
    free(percpu);
}
static int attach_all(void) {
    atexit(cleanup);
    if (access("/sys/kernel/btf/vmlinux", R_OK)) {
        perror("kernel BTF");
        return -1;
    }
    obj = bpf_object__open_mem(probes_start, (uintptr_t)probes_end - (uintptr_t)probes_start,
                               NULL);
    if (!obj)
        return -1;
    struct options cfg = {.collector = getpid(), .syscall_id = syscall_id};
    struct bpf_map *data = bpf_object__find_map_by_name(obj, ".rodata");
    if (!data || bpf_map__set_initial_value(data, &cfg, sizeof(cfg)))
        return -1;
    const char *maps[] = {"ready", "calls", "requests"};
    for (unsigned i = 0; i < sizeof maps / sizeof *maps; ++i) {
        struct bpf_map *m = bpf_object__find_map_by_name(obj, maps[i]);
        if (!m || bpf_map__set_max_entries(m, capacity))
            return -1;
    }
    struct bpf_program *p;
    int count = 0;
    bpf_object__for_each_program(p, obj) {
        if (no_syscalls && !strncmp(bpf_program__section_name(p), "raw_tp/sys_", 11)) {
            if (bpf_program__set_autoload(p, false))
                return -1;
        } else
            count++;
    }
    if (!count || !(links = calloc(count, sizeof(*links))) || bpf_object__load(obj))
        return -1;
    ncpu = libbpf_num_possible_cpus();
    if (ncpu <= 0 || !(percpu = calloc(ncpu, sizeof(*percpu))))
        return -1;
    fd = bpf_object__find_map_fd_by_name(obj, "sums");
    if (fd < 0)
        return -1;
    bpf_object__for_each_program(p, obj) {
        if (!bpf_program__autoload(p))
            continue;
        struct bpf_link *l = bpf_program__attach(p);
        if (!l)
            return -1;
        links[nlinks++] = l;
    }
    return nlinks == count ? 0 : -1;
}
static int trace_read(struct totals *t) {
    __u32 key = 0;
    if (bpf_map_lookup_elem(fd, &key, percpu))
        return -1;
    for (int i = 0; i < ncpu; i++)
        for (int j = 0; j < METRICS; j++)
            t->v[j] += percpu[i].v[j];
    return 0;
}
#else
static int attach_all(void) { return -1; }
static int trace_read(struct totals *t) {
    (void)t;
    return -1;
}
#endif
typedef unsigned long long counter;
struct sample {
    counter total, busy, ctxt, created, avail;
    double when, psi;
    struct totals trace;
};
static volatile sig_atomic_t stop;
static void interrupt(int s) {
    (void)s;
    stop = 1;
}
static double now(void) {
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return t.tv_sec + t.tv_nsec * 1e-9;
}
static int read_sample(struct sample *s, int trace) {
    *s = (struct sample){.psi = NAN};
    char line[512];
    counter u, n, k, idle, wait, irq, soft, steal;
    FILE *f = fopen("/proc/stat", "r");
    if (!f)
        return -1;
    if (!fgets(line, sizeof line, f) ||
        sscanf(line, "cpu %llu %llu %llu %llu %llu %llu %llu %llu", &u, &n, &k, &idle, &wait,
               &irq, &soft, &steal) != 8) {
        fclose(f);
        return -1;
    }
    s->busy = u + n + k + irq + soft;
    s->total = s->busy + idle + wait + steal;
    int fields = 0;
    while (fgets(line, sizeof line, f)) {
        if (sscanf(line, "ctxt %llu", &s->ctxt) == 1)
            fields |= 1;
        if (sscanf(line, "processes %llu", &s->created) == 1)
            fields |= 2;
    }
    fclose(f);
    f = fopen("/proc/meminfo", "r");
    if (!f)
        return -1;
    while (fgets(line, sizeof line, f))
        if (sscanf(line, "MemAvailable: %llu", &s->avail) == 1)
            fields |= 4;
    fclose(f);
    if (fields != 7)
        return -1;
    f = fopen("/proc/pressure/memory", "r");
    if (f) {
        double value;
        if (fgets(line, sizeof line, f) && sscanf(line, "some avg10=%lf", &value) == 1)
            s->psi = value;
        fclose(f);
    }
    s->when = now();
    return trace ? trace_read(&s->trace) : 0;
}
static const char *names[] = {"elapsed_s",
                              "window_s",
                              "cpu_pct",
                              "ctxt_s",
                              "tasks_created",
                              "available_mib",
                              "psi_some10_pct",
                              "switches",
                              "wake_n",
                              "wake_us",
                              "sys_n",
                              "sys_wall_us",
                              "io_n",
                              "io_us",
                              "fork",
                              "exec",
                              "exit",
                              "map_errors",
                              "wake_p95_upper_us",
                              "requeue_n",
                              "requeue_us",
                              "runq_n",
                              "runq_us",
                              "runq_p95_upper_us",
                              "syscall_id",
                              "sys_wall_p95_upper_us",
                              "ready_errors",
                              "call_errors",
                              "io_errors",
                              "runq_valid",
                              "sys_valid",
                              "io_valid"};
#define LEN(a) (sizeof(a) / sizeof((a)[0]))
static double mean(struct totals *t, int i) {
    return t->v[i] ? t->v[i + 1] / 1000.0 / t->v[i] : NAN;
}
static int emit(struct sample a, struct sample b, double origin, int csv, int trace) {
    double dt = b.when - a.when;
    if (dt <= 0 || b.ctxt < a.ctxt || b.created < a.created || b.total < a.total ||
        b.busy < a.busy)
        return -1;
    struct totals d;
    for (int i = 0; i < METRICS; i++)
        d.v[i] = b.trace.v[i] - a.trace.v[i];
    // Lost starts can bias later windows. Latch the affected family until restart.
    int sched = !b.trace.v[READY_FAIL], sys = !no_syscalls && !b.trace.v[CALL_FAIL];
    int io = !b.trace.v[IO_FAIL];
    __u64 wake = p95(&d, WAKE_N, WAKE_BUCKETS);
    __u64 run = p95(&d, RUN_N, RUN_BUCKETS);
    __u64 call = p95(&d, SYS_N, SYS_BUCKETS);
    double vals[] = {b.when - origin,
                     dt,
                     b.total > a.total && b.busy - a.busy <= b.total - a.total
                         ? 100.0 * (b.busy - a.busy) / (b.total - a.total)
                         : NAN,
                     (b.ctxt - a.ctxt) / dt,
                     b.created - a.created,
                     b.avail / 1024.0,
                     b.psi,
                     d.v[SWITCH],
                     sched ? d.v[WAKE_N] : NAN,
                     sched ? mean(&d, WAKE_N) : NAN,
                     sys ? d.v[SYS_N] : NAN,
                     sys ? mean(&d, SYS_N) : NAN,
                     io ? d.v[IO_N] : NAN,
                     io ? mean(&d, IO_N) : NAN,
                     d.v[FORK],
                     d.v[EXEC],
                     d.v[EXIT],
                     d.v[READY_FAIL] + d.v[CALL_FAIL] + d.v[IO_FAIL],
                     sched && wake ? wake : NAN,
                     sched ? d.v[REQUEUE_N] : NAN,
                     sched ? mean(&d, REQUEUE_N) : NAN,
                     sched ? d.v[RUN_N] : NAN,
                     sched ? mean(&d, RUN_N) : NAN,
                     sched && run ? run : NAN,
                     syscall_id >= 0 ? (double)syscall_id : NAN,
                     sys && call ? call : NAN,
                     d.v[READY_FAIL],
                     d.v[CALL_FAIL],
                     d.v[IO_FAIL],
                     sched,
                     sys,
                     io};
    _Static_assert(LEN(vals) == LEN(names), "schema mismatch");
    if (!csv)
        putchar('{');
    for (size_t i = 0; i < LEN(vals); i++) {
        if (i)
            putchar(',');
        if (!csv)
            printf("\"%s\":", names[i]);
        if (isfinite(vals[i]) && (trace || i < 7))
            printf("%.6f", vals[i]);
        else if (!csv)
            printf("null");
    }
    puts(csv ? "" : "}");
    return fflush(stdout) || ferror(stdout) ? -1 : 0;
}
static int number(char *s, int max) {
    char *end;
    long x = strtol(s, &end, 10);
    return *end || x < 1 || x > max ? 0 : (int)x;
}
int main(int argc, char **argv) {
    int trace = 0, csv = 0, ms = 1000, count = 10, group = 1, opt;
    while ((opt = getopt(argc, argv, "bcSi:n:g:m:s:h")) != -1) {
        switch (opt) {
        case 'b':
            trace = 1;
            break;
        case 'S':
            no_syscalls = 1;
            break;
        case 'm':
            capacity = number(optarg, 1048576);
            break;
        case 's':
            syscall_id = !strcmp(optarg, "0") ? 0 : number(optarg, 65535);
            if (!syscall_id && strcmp(optarg, "0"))
                return 2;
            break;
        case 'c':
            csv = 1;
            break;
        case 'i':
            ms = number(optarg, 60000);
            break;
        case 'n':
            count = number(optarg, 1000000);
            break;
        case 'g':
            group = number(optarg, 10000);
            break;
        default:
            fprintf(stderr,
                    "lko [-b enable BPF] [-c CSV] [-i interval_ms] [-g samples/window] "
                    "[-n windows] [-m map_entries] [-s syscall_id | -S omit_syscalls]\n");
            return opt == 'h' ? 0 : 2;
        }
    }
    if (optind != argc || ms < 10 || !count || !group || !capacity ||
        (no_syscalls && syscall_id >= 0) ||
        (!trace && (no_syscalls || syscall_id >= 0 || capacity != 65536))) {
        fprintf(stderr, "Invalid arguments. See -h\n");
        return 2;
    }
    signal(SIGINT, interrupt);
    signal(SIGTERM, interrupt);
    signal(SIGPIPE, SIG_IGN);
    if (trace && attach_all()) {
        fprintf(stderr, "Tracing unavailable. Check full build, BTF, permissions and "
                        "tracepoints. Run without -b for proc mode.\n");
        return 3;
    }
    struct sample a, b;
    if (read_sample(&a, trace))
        goto error;
    double origin = a.when;
    if (csv)
        for (size_t i = 0; i < LEN(names); i++)
            printf("%s%s", i ? "," : "", names[i]);
    if (csv)
        puts("");
    for (int i = 0; i < count && !stop; i++) {
        for (int j = 0; j < group; j++) {
            struct timespec delay = {ms / 1000, ms % 1000 * 1000000L};
            while (nanosleep(&delay, &delay) && errno == EINTR && !stop) {
            }
            if (stop)
                return 0;
            if (read_sample(&b, trace))
                goto error;
        }
        if (emit(a, b, origin, csv, trace))
            goto error;
        a = b;
    }
    return 0;
error:
    fprintf(stderr, "Snapshot, counter continuity or output failure\n");
    return 1;
}
