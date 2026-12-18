# Validation record · 18 December 2026

## Concurrent host workload

Run `make build/lko-proc && python3 scripts/bench.py > build/host.json` on Linux with procps installed. Three workers hash 64 KiB buffers, touch pages in 32 MiB of RAM and overwrite a temporary 1 MiB file 32 times with fsync. File operations need not produce one device request each.

The [host run](../evidence/host.json) used Linux 6.18.64 and ten 100 ms samples per window. Discard the since-boot vmstat line and compare the next three one-second samples. Read free -k immediately after each collector report.

| Window | CPU % | vmstat us+sy | Switches/s | vmstat cs | Available MiB | free available MiB |
|---|---:|---:|---:|---:|---:|---:|
| 1 | 13.27 | 13 | 1162.63 | 1166 | 8006.891 | 8006.891 |
| 2 | 11.84 | 12 | 1144.38 | 1139 | 8007.016 | 8007.016 |
| 3 | 10.31 | 10 | 1080.54 | 1081 | 8007.016 | 8007.016 |

The tools share underlying counters. Differences reflect rounding, background activity and unsynchronized reads. wait4 recorded 0.012329 CPU seconds over 3.033487 seconds, about 0.41% of one core including startup. The RSS high-water mark can include pre-exec Python memory.

## Guest experiment

Run the [VM harness](../README.md#repeat-the-privileged-test-without-host-root) for fresh data. Replay the saved log with `python3 tests/check_trace.py evidence/vm.log`. The guest used Debian 6.12.117+deb13-cloud-amd64, QEMU 10.0.13 TCG, two vCPUs and 512 MiB RAM. Build tools were Clang 19.1.7 and libbpf 1.5.0.

All ten probes attached. Five synchronized 1 MiB writes to a temporary virtio disk ran alongside exec and sleep operations. Six windows of two 250 ms intervals captured 353 switches, 185 wakeup pairs, 807 syscall pairs, 15 request pairs, 15 forks, 10 execs and 16 exits. Events can cross capture boundaries. The first two switch counts differed by one from rounded procfs deltas in opposite directions. The totals agreed. No ring drops or timestamp insertion failures were reported.

### Observer cost

The harness alternates off, proc, trace, trace, proc, off. Each invocation warms up with 1,000 direct getpid syscalls, then times five batches of 20,000. Monitoring starts before each measured workload. The [serial log](../evidence/vm.log) includes all batches.

| Mode | Median ns/call across ten batches | Change |
|---|---:|---:|
| Off | 891.2 | baseline |
| Proc at 100 ms | 849.7 | −4.66% |
| Full at 100 ms | 4,546.7 | +410.18% |

Off batches ranged from 654.9 to 1,212.3 ns. The small negative proc delta is within that spread. Full tracing exercises two hooks per syscall. Software emulation magnifies this cost. Repeat on native hardware with representative traffic before drawing deployment conclusions.

## Failure modes and coverage

- Missing BTF on the host triggered exit code 3. An isolated guest with BTF and virtio support allowed live testing without changing host policy.
- An initial QEMU boot could not find bios-256k.bin in the extracted package layout. The optional QEMU_DATA and BIOS variables select explicit firmware paths.
- The C test covers all 32 histogram edges, rank selection, overflow and inconsistent snapshots. Eight Python tests passed locally including missing BTF. That case skips on BTF-equipped runners. CI replays the archived capture. Live tracing requires a separate VM run.
- Host PSI was unavailable. Guest PSI was zero. Sustained memory pressure, forced map exhaustion, ring saturation, independent latency calibration and ARM64 remain untested. Snapshot consistency and tracepoint portability limits are described in the [design notes](design.md).
