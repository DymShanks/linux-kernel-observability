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
    assert(!p95(&d, RUN_N, RUN_BUCKETS));
    d.v[RUN_N] = 20;
    d.v[RUN_BUCKETS + 2] = 19;
    assert(!p95(&d, RUN_N, RUN_BUCKETS)); // partial snapshot
    d.v[RUN_OVERFLOW] = 1;
    assert(p95(&d, RUN_N, RUN_BUCKETS) == 4);
    d.v[RUN_BUCKETS + 2]--;
    d.v[RUN_OVERFLOW]++;
    assert(!p95(&d, RUN_N, RUN_BUCKETS)); // percentile exceeds last finite bucket
}
