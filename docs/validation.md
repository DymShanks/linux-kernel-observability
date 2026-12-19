# Validation record · 20 December 2026

## Concurrent host workload

Run `make build/lko-proc && python3 scripts/bench.py > build/host.json` on Linux with procps installed. Three workers hash 64 KiB buffers, touch pages in 32 MiB of RAM and overwrite a temporary 1 MiB file 32 times with fsync. File operations need not produce one device request each.

The [host run](../evidence/host.json) used Linux 6.18.64 and ten 100 ms samples per window. Discard the since-boot vmstat line and compare the next three one-second samples. Read free -k immediately after each collector report.

| Window | CPU % | vmstat us+sy | Switches/s | vmstat cs | Available MiB | free available MiB |
|---|---:|---:|---:|---:|---:|---:|
| 1 | 13.27 | 13 | 1162.63 | 1166 | 8006.891 | 8006.891 |
| 2 | 11.84 | 12 | 1144.38 | 1139 | 8007.016 | 8007.016 |
| 3 | 10.31 | 10 | 1080.54 | 1081 | 8007.016 | 8007.016 |

The tools share underlying counters. Differences reflect rounding, background activity and unsynchronized reads. wait4 recorded 0.012329 CPU seconds over 3.033487 seconds, about 0.41% of one core including startup. The RSS high-water mark can include pre-exec Python memory.

## Live Debian guest

Run `make vm-driver` using the [guest instructions](../README.md#live-kernel-test). Replay the saved serial capture with `python3 tests/check_trace.py evidence/vm.log`. Replay checks arithmetic only. The separate live CI job boots a fresh kernel.

The recorded guest used Linux 6.12.117+deb13-cloud-amd64, QEMU TCG, two vCPUs, 512 MiB RAM, Clang 19 and libbpf 1.5. The BPF executable runs without an adjacent object file. Six mixed-I/O windows recorded 325 switches, 168 matched wakes, 585 syscall pairs and 15 block pairs.

| Experiment | Observation | Interpretation |
| --- | --- | --- |
| Four busy children on CPU 0, collector on CPU 1 | 4,579.64 ms system-wide versus 4,535.18 ms worker wait | 386 requeue and 83 wake pairs. The regression gate is 0.75–1.35 times summed worker wait. |
| Filter syscall 121 | 400 pairs from four groups of 100 getpgid calls | x86-64 only |
| Filter syscall 230 during idle | Zero collector sleeps reported in three windows | Initial PID namespace |
| One-entry timestamp maps | 578 call-map update failures | Invalid syscall metrics remained absent after the first loss |
| 256 sequential child processes and surrounding activity | 262 fork events and 262 procfs creations | Endpoints can skew by one. This does not reproduce a 20,000-thread stress run. |

The reference sums field two from each child’s /proc/self/schedstat before exit. BPF measures all tasks and includes the enclosing workload. Lost transitions at the boundaries, background activity and scheduling differences limit the comparison.

## Observer cost

The VM alternates off, proc, no-syscalls, full, full, no-syscalls, proc, off. Each workload warms up with 1,000 direct getpid calls and times five batches of 20,000 calls. Median results across ten batches per mode follow.

| Mode | ns/getpid | Change from baseline |
| --- | ---: | ---: |
| Off | 785.65 | baseline |
| Proc | 730.25 | −7.05% |
| Tracing with -S | 763.05 | −2.88% |
| Full | 4,267.55 | +443.19% |

The negative differences are within run variation. Full tracing adds two hooks to every syscall. Filtering by ID still incurs hook costs. The microbenchmark measures a deliberately sensitive path in emulation. Do not extrapolate to application throughput or native board timing.

## Kernel driver

The module registers its own test device. Every 10 ms an hrtimer attempts to queue work on the system workqueue. A spinlock protects the timestamp and counters. Pending work retains its first timestamp and missed periods accumulate separately. Removal stops the timer before synchronously cancelling work, then managed storage can be released.

The driver exposes samples, last_ns, max_ns and missed under /sys/devices/platform/lko-dispatch. Values are independent reads. Dispatch latency includes workqueue scheduling and differs from scheduler run-queue delay. Three load/unload cycles each include unbind/rebind and observable samples on both sides. No physical interrupt or hardware timing is modeled.

Remaining gaps include native performance distributions, ARM64, RISC-V, multi-kernel tracepoint compatibility, sustained memory pressure and the original large thread burst.
