# Linux kernel observability

Measure how long runnable tasks wait for CPU time, how long system calls take and how quickly block requests reach their first completion. A C collector combines Linux counters with optional eBPF tracing. Reports contain aggregate measurements only.

**Two ways to run it**

- **Procfs** works without root. Start here for CPU utilization, context switches, task creation, available memory and pressure.
- **eBPF** adds wakeup delay, its p95 upper bound, syscall and block latency, and task lifecycle counts. Use a dedicated Linux guest for machine-wide tracing.

## Example capture

![Six consecutive half-second windows from a Debian Linux guest](evidence/vm.svg)

In this [QEMU capture](evidence/vm.log), the first three windows contain all 15 block completions. In the remaining windows the syscall mean increases while block activity disappears. A sleeping syscall can produce that pattern. The aggregate data alone cannot identify its cause.

| Six-window check | Observed |
|---|---:|
| Context switches from sched_switch and procfs | 353 each |
| Wake-to-run pairs | 185 |
| Completed syscall pairs | 807 |
| Ring drops and map update errors | 0 each |

Tracing increased median getpid time from 891 to 4,547 ns in an emulated stress test. [See the benchmark design and limitations](docs/validation.md).

## Run without privileges

From the repository root on Linux with GCC, Make, Python 3 and Linux UAPI headers installed, run

```sh
make build/lko-proc
build/lko-proc -i 100 -g 10 -n 10 > build/report.jsonl
build/lko-proc -c -n 3 > build/report.csv
python3 scripts/plot.py build/report.jsonl build/report.svg
make test
```

Each JSON line is a standalone object. Missing fields use JSON null or empty CSV cells. The chart reads JSON Lines and serial logs. Proc mode reports CPU, context switch rate, task creation, available memory and memory pressure when available.

| Option | Meaning | Default |
|---|---|---|
| -i | Sleep between snapshots, 10–60,000 ms | 1,000 |
| -g | Snapshots per report, 1–10,000 | 1 |
| -n | Complete reports, 1–1,000,000 | 10 |
| -c | Emit CSV with header | JSON Lines |
| -b | Require all kernel probes | Off |

The elapsed window includes read and scheduling delays. Smaller intervals drain the ring more often. Grouping uses endpoint differences of cumulative counters. Memory and pressure are end-of-window readings. Probe frequency is independent of these flags.

## Full build and tracing

Debian 13 reference packages

```sh
sudo apt-get install build-essential linux-libc-dev clang libbpf-dev libelf-dev python3 procps
make all build/cost
make test
```

Use Clang with the BPF backend and libbpf 1.x. For an authorized disposable guest with a trusted checkout, run from the project root

```sh
sudo ./build/lko -b -i 250 -g 4 -n 10 > build/trace.jsonl
python3 scripts/plot.py build/trace.jsonl build/trace.svg
```

The collector opens build/probes.bpf.o relative to its working directory. Never run it with privileges from a writable shared checkout. Root inside the test guest was used. Kernel policy, capabilities such as CAP_BPF and CAP_PERFMON, security modules and container restrictions can affect attachment. No host privilege changes are required for the emulated test below.

Target Linux 6.12 x86-64 with BPF syscall, BPF events, tracing, syscall tracepoints, block layer, ring buffers and readable /sys/kernel/btf/vmlinux. PSI is optional. CO-RE relocates task_struct.pid. Raw tracepoint argument positions remain kernel-dependent. Check them on other kernels. Missing BTF or any required attachment fails the full run with status 3. Status 2 indicates invalid arguments and 1 indicates a collection or output error. SIGINT and SIGTERM stop collection and discard incomplete windows.

## Repeat the privileged test without host root

Use an x86-64 Debian cloud kernel with built-in virtio PCI and its matching virtio_blk.ko.xz. Install qemu-system-x86, busybox-static, cpio, xz-utils and gzip. Supply readable kernel files. The example assumes extracted Debian packages under /opt/guest.

```sh
release=6.12.117+deb13-cloud-amd64
export KERNEL="/opt/guest/boot/vmlinuz-$release"
export VIRTIO_BLK_XZ="/opt/guest/usr/lib/modules/$release/kernel/drivers/block/virtio_blk.ko.xz"
make vm
```

The harness builds a temporary initramfs, disables guest networking and writes only to a temporary 32 MiB virtual disk. Run the harness as an ordinary user. Its embedded init script belongs exclusively inside that disposable VM. For nonstandard QEMU installations set QEMU_DATA and BIOS to the firmware directory and SeaBIOS image. The timeout is 120 s. The automated workflow builds and tests captured data. Live VM testing is separate.

## Implementation

| Component | Responsibility |
|---|---|
| [Kernel probes](src/probes.bpf.c) | Pair events across CPU migrations and aggregate data in bounded maps |
| [Collector](src/main.c) | Attach probes, drain lifecycle events and emit interval reports |
| [Architecture and field definitions](docs/design.md) | Timing diagrams, p95 interpretation, missing data and privacy |
| [Validation](docs/validation.md) | Reproduce comparisons, replay evidence and interpret overhead |

Licensed under [GPL-2.0-only](LICENSE).
