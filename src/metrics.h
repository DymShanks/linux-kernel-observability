// SPDX-License-Identifier: GPL-2.0-only
#pragma once
#include <linux/types.h>
enum metric {
    SWITCH,
    RUN_N,
    RUN_NS,
    SYS_N,
    SYS_NS,
    IO_N,
    IO_NS,
    READY_FAIL,
    CALL_FAIL,
    IO_FAIL,
    REQUEUE_N,
    REQUEUE_NS,
    WAKE_N,
    WAKE_NS,
    WAKE_BUCKETS,
    WAKE_OVERFLOW = WAKE_BUCKETS + 32,
    RUN_BUCKETS,
    RUN_OVERFLOW = RUN_BUCKETS + 32,
    SYS_BUCKETS,
    SYS_OVERFLOW = SYS_BUCKETS + 32,
    FORK,
    EXEC,
    EXIT,
    METRICS
};
struct options {
    __u32 collector;
    int syscall_id;
};

struct totals {
    __u64 v[METRICS];
};

// Bucket i covers delays up to 2^i us, with a separate overflow slot.
static inline unsigned wake_bucket(__u64 ns) {
    if (!ns)
        return 0;
    __u64 x = (ns - 1) / 1000;
    if (x >= (1ULL << 31))
        return 32;
    unsigned i = 0;
    if (x >= 65536) {
        x >>= 16;
        i += 16;
    }
    if (x >= 256) {
        x >>= 8;
        i += 8;
    }
    if (x >= 16) {
        x >>= 4;
        i += 4;
    }
    if (x >= 4) {
        x >>= 2;
        i += 2;
    }
    if (x >= 2) {
        x >>= 1;
        i++;
    }
    return i + (x != 0);
}

static inline __u64 p95(const struct totals *d, int count, int first) {
    __u64 n = d->v[count], seen = 0, bound = 0;
    if (!n)
        return 0;
    for (int i = first; i <= first + 32; i++) {
        seen += d->v[i];
        if (!bound && seen >= n - n / 20 && i != first + 32)
            bound = 1ULL << (i - first);
    }
    // A snapshot can land between the count and histogram increments.
    return seen == n ? bound : 0;
}
