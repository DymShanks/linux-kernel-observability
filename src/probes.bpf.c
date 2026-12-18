// SPDX-License-Identifier: GPL-2.0-only
#include "metrics.h"
#include <bpf/bpf_core_read.h>
#include <bpf/bpf_helpers.h>
#include <linux/bpf.h>

char LICENSE[] SEC("license") = "GPL";
struct task_struct {
    int pid;
} __attribute__((preserve_access_index));

struct {
    __uint(type, BPF_MAP_TYPE_PERCPU_ARRAY);
    __uint(max_entries, 1);
    __type(key, __u32);
    __type(value, struct totals);
} sums SEC(".maps");

struct {
    __uint(type, BPF_MAP_TYPE_RINGBUF);
    __uint(max_entries, 1 << 18);
} events SEC(".maps");

struct starts {
    __uint(type, BPF_MAP_TYPE_HASH);
    __uint(max_entries, 16384);
    __type(key, __u64);
    __type(value, __u64);
};
struct starts ready SEC(".maps"), calls SEC(".maps"), requests SEC(".maps");

static __always_inline void add(int i, __u64 n) {
    __u32 key = 0;
    struct totals *t = bpf_map_lookup_elem(&sums, &key);
    if (t)
        __sync_fetch_and_add(&t->v[i], n);
}

static __always_inline void begin(void *map, __u64 key) {
    __u64 t = bpf_ktime_get_ns();
    if (key && bpf_map_update_elem(map, &key, &t, BPF_ANY))
        add(FULL, 1);
}

static __always_inline void finish(void *map, __u64 key, int slot) {
    __u64 now = bpf_ktime_get_ns();
    __u64 *start = bpf_map_lookup_elem(map, &key);
    if (!start)
        return;
    __u64 then = *start;
    if (!bpf_map_delete_elem(map, &key) && now >= then) {
        __u32 zero = 0;
        struct totals *t = bpf_map_lookup_elem(&sums, &zero);
        if (!t)
            return;
        __sync_fetch_and_add(&t->v[slot], 1);
        __sync_fetch_and_add(&t->v[slot + 1], now - then);
        if (slot == RUN_N) {
            unsigned bucket = wake_bucket(now - then);
            if (bucket <= 32)
                __sync_fetch_and_add(&t->v[WAKE_BUCKETS + bucket], 1);
        }
    }
}

static __always_inline int wake(struct bpf_raw_tracepoint_args *ctx) {
    struct task_struct *p = (void *)ctx->args[0];
    begin(&ready, (__u32)BPF_CORE_READ(p, pid));
    return 0;
}
SEC("raw_tp/sched_wakeup")
int on_wake(struct bpf_raw_tracepoint_args *c) { return wake(c); }
SEC("raw_tp/sched_wakeup_new")
int on_new(struct bpf_raw_tracepoint_args *c) { return wake(c); }
SEC("raw_tp/sched_switch")
int on_switch(struct bpf_raw_tracepoint_args *c) {
    struct task_struct *next = (void *)c->args[2];
    add(SWITCH, 1);
    finish(&ready, (__u32)BPF_CORE_READ(next, pid), RUN_N);
    return 0;
}
SEC("raw_tp/sys_enter")
int enter_call(struct bpf_raw_tracepoint_args *c) {
    begin(&calls, bpf_get_current_pid_tgid());
    return 0;
}
SEC("raw_tp/sys_exit")
int leave_call(struct bpf_raw_tracepoint_args *c) {
    finish(&calls, bpf_get_current_pid_tgid(), SYS_N);
    return 0;
}
// Request identity stays in the kernel. Measure to first completion.
SEC("raw_tp/block_rq_issue")
int issue(struct bpf_raw_tracepoint_args *c) {
    begin(&requests, c->args[0]);
    return 0;
}
SEC("raw_tp/block_rq_complete")
int complete_io(struct bpf_raw_tracepoint_args *c) {
    finish(&requests, c->args[0], IO_N);
    return 0;
}
static __always_inline int lifecycle(__u32 kind) {
    if (bpf_ringbuf_output(&events, &kind, sizeof(kind), BPF_RB_NO_WAKEUP))
        add(LOST, 1);
    return 0;
}
SEC("raw_tp/sched_process_fork")
int on_fork(struct bpf_raw_tracepoint_args *c) { return lifecycle(FORK); }
SEC("raw_tp/sched_process_exec")
int on_exec(struct bpf_raw_tracepoint_args *c) {
    __u64 key = bpf_get_current_pid_tgid();
    // A non-leader exec can change TID. Remove its old syscall key.
    __u64 old = (key & 0xffffffff00000000ULL) | (__u32)c->args[1];
    if (old != key)
        bpf_map_delete_elem(&calls, &old);
    return lifecycle(EXEC);
}
SEC("raw_tp/sched_process_exit")
int on_exit_task(struct bpf_raw_tracepoint_args *c) {
    __u64 key = bpf_get_current_pid_tgid(), tid = (__u32)key;
    bpf_map_delete_elem(&calls, &key);
    bpf_map_delete_elem(&ready, &tid);
    return lifecycle(EXIT);
}
