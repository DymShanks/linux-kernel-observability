// SPDX-License-Identifier: GPL-2.0-only
#include "../src/metrics.h"
#include <assert.h>

int main(void) {
    assert(wake_bucket(0) == 0);
    for (unsigned i = 0; i < 32; i++) {
        __u64 edge = 1000ULL << i;
        assert(wake_bucket(edge) == i);
        assert(wake_bucket(edge + 1) == i + 1);
    }

    struct totals d = {0};
    assert(!wake_p95(&d));
    d.v[RUN_N] = 20;
    d.v[WAKE_BUCKETS + 2] = 19;
    assert(!wake_p95(&d)); // partial snapshot
    d.v[WAKE_OVERFLOW] = 1;
    assert(wake_p95(&d) == 4);
    d.v[WAKE_BUCKETS + 2]--;
    d.v[WAKE_OVERFLOW]++;
    assert(!wake_p95(&d)); // percentile exceeds last finite bucket
}
