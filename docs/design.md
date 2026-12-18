# How the collector works

```mermaid
flowchart TD
    W["Wake and switch"] --> H["Start maps"]
    S["Syscall boundaries"] --> H
    B["Request boundaries"] --> H
    H --> A["Per-CPU totals"]
    L["Fork, exec, exit"] --> R["Ring buffer"]
    A --> C["C window collector"]
    R --> C
    P["procfs and PSI"] --> C
    C --> J["JSON Lines"]
    C --> V["CSV"]
    J --> G["Python SVG report"]
```

## Timing model

```mermaid
sequenceDiagram
    participant W as Waker
    participant Q as Run queue
    participant T as Target
    W->>Q: sched_wakeup
    Note over Q: Save monotonic time by TID
    Q->>T: sched_switch to target
    Note over T: Accumulate delay and remove key
    T->>T: sys_enter
    Note over T: May sleep or migrate
    T->>T: sys_exit
    Note over T: Accumulate elapsed syscall time
```

| Raw tracepoint | Correlation and meaning |
|---|---|
| sched_wakeup, sched_wakeup_new | Read the target task PID via CO-RE. The most recent wake wins. |
| sched_switch | Count every switch. Match the incoming task at argument 2. Preemption without a wake adds no delay sample. |
| sys_enter, sys_exit | Match by combined TGID and TID. Include blocking and scheduler delay. No arguments, IDs of syscall types or return values are exported. |
| block_rq_issue, block_rq_complete | Use request identity at argument 0. Measure latest issue to first matching completion. Partial completion, requeue and merging limit interpretation. |
| sched_process_fork, sched_process_exec, sched_process_exit | Send only a four-byte event kind. Fork and exit count tasks, including threads. A non-leader exec can change TID. Remove stale syscall state on exit or ID change. |

The three shared start maps allow a task to finish on another CPU. Each holds 16,384 entries. Full inserts increase map_errors, which includes other update failures. Unpaired end events are ignored. Starts before attachment or completions after shutdown can be absent. Unfinished requests can retain slots until overwritten or detached. Count and nanosecond sum are separate atomic updates in a per-CPU array. This reduces contention but leaves a small snapshot race across fields and CPUs. Avoid interpreting tiny windows as exact distributions.

The 256 KiB ring suppresses notifications. Userspace drains it on each snapshot and counts events by consumption time. A full ring increments ring_lost. No record includes arguments, process names, paths, payloads, credentials or kernel addresses. Task IDs and request identities exist only in kernel maps during capture. This is machine-wide observation including the tool itself. Use a private authorized test guest. Nothing is pinned.

## Report contract

| Fields | Unit and interpretation |
|---|---|
| elapsed_s, window_s | Monotonic seconds from baseline and since prior endpoint |
| cpu_pct | 100 × delta(user + nice + system + irq + softirq) divided by delta of the first eight aggregate CPU counters. Excludes idle, iowait and steal from busy time. Guest time is already accounted for. |
| ctxt_s, tasks_created | Delta ctxt divided by seconds and delta processes from /proc/stat |
| available_mib, psi_some10_pct | MemAvailable in MiB and memory PSI some avg10 as a percentage. PSI reflects a rolling kernel history. |
| switches, fork, exec, exit | Window counts from the probes |
| wake_n, sys_n, io_n | Number of completed pairs in that window |
| wake_us, sys_us, io_us | Sum of elapsed ns divided by pair count and 1,000. Missing when count is zero. |
| wake_p95_upper_us | Upper edge of the wakeup histogram bucket containing the nearest-rank 95th percentile |
| ring_lost, map_errors | Lifecycle delivery and timestamp insertion failures |

Combine windows with sum(mean × count) / sum(count), excluding empty windows. Do not average the displayed means without weights. Other percentiles cannot be reconstructed from these sums. Scheduler, syscall and I/O time can overlap and must not be added to obtain total application time.

## Reading the wakeup tail

Each CPU accumulates wakeup delays in 32 buckets with inclusive upper edges of 1, 2, 4, …, 2³¹ microseconds and one overflow slot. Userspace merges bucket counts across CPUs and subtracts the previous snapshot. It finds the first cumulative count reaching ceil(0.95 × n). A reading of 2,048 places the observed percentile above 1,024 and at most 2,048 µs. Small samples are sensitive to individual delays.

An empty window, a percentile in the overflow slot or disagreement between the bucket sum and sample count produces null. A concurrent update can straddle two snapshots. Matching counts do not entirely rule out skew. Combining percentiles requires merging histograms. The current report exports only the window bound.
