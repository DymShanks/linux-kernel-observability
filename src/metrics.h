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
    LOST,
    FULL,
    WAKE_BUCKETS,
    WAKE_OVERFLOW = WAKE_BUCKETS + 32,
    FORK,
    EXEC,
    EXIT,
    METRICS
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

static inline __u64 wake_p95(const struct totals *d) {
    __u64 n = d->v[RUN_N], seen = 0, bound = 0;
    if (!n)
        return 0;
    for (int i = WAKE_BUCKETS; i <= WAKE_OVERFLOW; i++) {
        seen += d->v[i];
        if (!bound && seen >= n - n / 20 && i != WAKE_OVERFLOW)
            bound = 1ULL << (i - WAKE_BUCKETS);
    }
    // A snapshot can land between the count and histogram increments.
    return seen == n ? bound : 0;
}
