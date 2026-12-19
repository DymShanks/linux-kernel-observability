# Measurement contract

The collector reads cumulative per-CPU counters twice and subtracts the endpoints. An event belongs to the window in which its pair finishes. Starts are shared across CPUs because tasks migrate. No process names, syscall arguments, addresses or data buffers are exported.

## Scheduler

```mermaid
flowchart TD
    W[Wake or new task] --> A[Save timestamp by TID]
    S[Context switch] --> P{Outgoing task remains runnable?}
    P -->|Yes| B[Save timestamp tagged as requeue]
    S --> N[Look up incoming TID]
    A --> N
    B --> N
    N --> D{Own matching start?}
    D -->|Yes| H[Update combined histogram]
    H --> T{Start reason}
    T -->|Wake| V[Wake histogram and totals]
    T -->|Runnable switch-out| R[Requeue totals]
```

Linux 6.12 supplies preempt, previous task, next task and previous state to the raw switch hook. A preemption or zero previous state starts a runnable interval. This includes voluntary yields. PID zero is excluded. Bit 63 of the nanosecond timestamp carries the reason. The latest observed start wins. A successful delete claims completion. This lookup/delete sequence is not an atomic transaction with replacement.

| Fields | Interpretation |
| --- | --- |
| wake_n, wake_us | Completed wake-to-run samples and mean in microseconds |
| requeue_n, requeue_us | Runnable switch-out to next dispatch |
| runq_n, runq_us | Both sources combined |
| switches, fork, exec, exit | Kernel event counts, including threads, accumulated directly per CPU |
| sys_n, sys_wall_us, syscall_id | Matched entry to exit, including sleep and preemption. Null ID pools all syscall types. The collector TGID is excluded in the initial PID namespace. |
| io_n, io_us | Latest issue to first matching completion by request identity. Requeues, merging and partial completions affect this measurement. |
| wake_p95_upper_us, runq_p95_upper_us, sys_wall_p95_upper_us | Nearest-rank histogram upper bounds |
| ready_errors, call_errors, io_errors, map_errors | Window start-map update failures by family and their sum |
| runq_valid, sys_valid, io_valid | 1 for an enabled family with no observed insertion failure since attachment, 0 otherwise |

The three start maps each default to 65,536 entries. Size them before load with `-m`. A dropped start can invalidate a later completion. The first insertion failure therefore suppresses the affected counts, means and percentiles for the rest of the run. Increase capacity or narrow the syscall filter and restart. This is deliberately conservative. Larger maps use more kernel memory. Unmatched ends can also occur at attachment boundaries. Unfinished requests can retain slots until overwritten or detached.

Syscalls use TGID/TID pairs. Exit removes stale state, and non-leader exec removes the former TID. Filtering by syscall ID happens on entry. The exit probe still runs for all syscalls unless `-S` omits both syscall programs. Use syscall numbers for the workload ABI. Mixed ABIs can assign different meanings to one number.

Each histogram has 32 inclusive power-of-two microsecond boundaries starting at one, plus overflow. The report omits a bound on empty, overflow or inconsistent snapshots. Counters and histograms update separately, and CPU snapshots are not synchronized. Aggregate means with count weights. Percentiles cannot be combined without the original histograms.

## Procfs and portability

The first seven fields report elapsed time, window duration, CPU busy percentage, context switches per second, new tasks, available MiB and memory PSI some avg10. CPU busy excludes idle, iowait and steal. Available memory and pressure are endpoint readings. Disabled or missing values are JSON null or empty CSV cells.

The ELF object is embedded at build time. Raw tracepoint argument positions are specific to the tested ABI. CO-RE relocates the task PID field only. Run in an authorized, isolated guest in the initial PID namespace. The collector does not pin maps.
