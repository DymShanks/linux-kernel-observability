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

const volatile struct options opts = {.syscall_id = -1};
// Nanosecond timestamps use the high bit to distinguish runnable switch-outs.
#define REQUEUED (1ULL << 63)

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

static __always_inline void begin(void *map, __u64 key, __u64 reason, int errors) {
    __u64 t = bpf_ktime_get_ns();
    t |= reason;
    if (key && bpf_map_update_elem(map, &key, &t, BPF_ANY))
        add(errors, 1);
}

static __always_inline void finish(void *map, __u64 key, int slot) {
    __u64 now = bpf_ktime_get_ns();
    __u64 *start = bpf_map_lookup_elem(map, &key);
    if (!start)
        return;
    __u64 stamp = *start, then = stamp & ~REQUEUED;
    if (!bpf_map_delete_elem(map, &key) && now >= then) {
        __u32 zero = 0;
        struct totals *t = bpf_map_lookup_elem(&sums, &zero);
        if (!t)
            return;
        __sync_fetch_and_add(&t->v[slot], 1);
        __sync_fetch_and_add(&t->v[slot + 1], now - then);
        if (slot == IO_N)
            return;
        unsigned bucket = wake_bucket(now - then);
        if (bucket > 32)
            return;
        if (slot == SYS_N) {
            __sync_fetch_and_add(&t->v[SYS_BUCKETS + bucket], 1);
            return;
        }
        __sync_fetch_and_add(&t->v[RUN_BUCKETS + bucket], 1);
        if (stamp & REQUEUED) {
            __sync_fetch_and_add(&t->v[REQUEUE_N], 1);
            __sync_fetch_and_add(&t->v[REQUEUE_NS], now - then);
        } else {
            __sync_fetch_and_add(&t->v[WAKE_N], 1);
            __sync_fetch_and_add(&t->v[WAKE_NS], now - then);
            __sync_fetch_and_add(&t->v[WAKE_BUCKETS + bucket], 1);
        }
    }
}

static __always_inline int wake(struct bpf_raw_tracepoint_args *ctx) {
    struct task_struct *p = (void *)ctx->args[0];
    begin(&ready, (__u32)BPF_CORE_READ(p, pid), 0, READY_FAIL);
    return 0;
}
SEC("raw_tp/sched_wakeup")
int on_wake(struct bpf_raw_tracepoint_args *c) { return wake(c); }
SEC("raw_tp/sched_wakeup_new")
int on_new(struct bpf_raw_tracepoint_args *c) { return wake(c); }
SEC("raw_tp/sched_switch")
int on_switch(struct bpf_raw_tracepoint_args *c) {
    struct task_struct *next = (void *)c->args[2];
    // Linux 6.12 raw sched_switch(preempt, prev, next, prev_state).
    // A runnable task may yield or be preempted without a subsequent wakeup.
    if (c->args[0] || (__u32)c->args[3] == 0) {
        struct task_struct *prev = (void *)c->args[1];
        begin(&ready, (__u32)BPF_CORE_READ(prev, pid), REQUEUED, READY_FAIL);
    }
    add(SWITCH, 1);
    finish(&ready, (__u32)BPF_CORE_READ(next, pid), RUN_N);
    return 0;
}
SEC("raw_tp/sys_enter")
int enter_call(struct bpf_raw_tracepoint_args *c) {
    __u64 id = bpf_get_current_pid_tgid();
    if (id >> 32 != opts.collector &&
        (opts.syscall_id < 0 || c->args[1] == (__u32)opts.syscall_id))
        begin(&calls, id, 0, CALL_FAIL);
    return 0;
}
SEC("raw_tp/sys_exit")
int leave_call(struct bpf_raw_tracepoint_args *c) {
    __u64 id = bpf_get_current_pid_tgid();
    if (id >> 32 != opts.collector)
        finish(&calls, id, SYS_N);
    return 0;
}
// Request identity stays in the kernel. Measure to first completion.
SEC("raw_tp/block_rq_issue")
int issue(struct bpf_raw_tracepoint_args *c) {
    begin(&requests, c->args[0], 0, IO_FAIL);
    return 0;
}
SEC("raw_tp/block_rq_complete")
int complete_io(struct bpf_raw_tracepoint_args *c) {
    finish(&requests, c->args[0], IO_N);
    return 0;
}
SEC("raw_tp/sched_process_fork")
int on_fork(struct bpf_raw_tracepoint_args *c) {
    add(FORK, 1);
    return 0;
}
SEC("raw_tp/sched_process_exec")
int on_exec(struct bpf_raw_tracepoint_args *c) {
    __u64 key = bpf_get_current_pid_tgid();
    // A non-leader exec can change TID. Remove its old syscall key.
    __u64 old = (key & 0xffffffff00000000ULL) | (__u32)c->args[1];
    if (old != key)
        bpf_map_delete_elem(&calls, &old);
    add(EXEC, 1);
    return 0;
}
SEC("raw_tp/sched_process_exit")
int on_exit_task(struct bpf_raw_tracepoint_args *c) {
    __u64 key = bpf_get_current_pid_tgid(), tid = (__u32)key;
    bpf_map_delete_elem(&calls, &key);
    bpf_map_delete_elem(&ready, &tid);
    add(EXIT, 1);
    return 0;
}
