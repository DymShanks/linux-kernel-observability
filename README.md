# Linux kernel observability

A C/libbpf collector for Linux 6.12 x86-64, an optional kernel platform driver and a disposable QEMU test environment. The collector measures wake-to-run and runnable switch-out delays separately. The driver measures dispatch from a high-resolution timer callback to a kernel worker.

## Why the distinction matters

In a [recorded guest run](evidence/vm.log), four workers shared one CPU. They spent **4,535 ms** waiting according to their combined schedstat counters. Machine-wide tracing measured **4,580 ms**. Only **39 ms** came from wakeups. The remaining **4,541 ms** followed runnable switch-outs.

The two totals cover different populations. This is a contention regression test, not a general accuracy guarantee. [Results and limitations](docs/validation.md)

![Six windows from the separate mixed-I/O test](evidence/vm.svg)

## Build and use

On Debian 13 install build-essential, clang, linux-libc-dev, libbpf-dev, libelf-dev and python3.

```sh
make all test
build/lko -i 250 -n 4
build/lko -c -n 3 > build/proc.csv
```

Procfs mode needs no privileges. For an authorized guest with BTF and tracing support, run one of these from a trusted build.

```sh
sudo build/lko -b -S -n 10                  # omit syscall probes
sudo build/lko -b -s 39 -n 10               # x86-64 getpid only
sudo build/lko -b -m 65536 -i 250 -g 4 -n 10 > build/trace.jsonl
python3 scripts/plot.py build/trace.jsonl build/trace.svg
```

| Flag | Effect |
| --- | --- |
| -b | Attach the embedded eBPF programs |
| -S | Skip syscall entry/exit hooks, retain scheduling, lifecycle and block I/O |
| -s ID | Select one syscall number at entry. Without this option full tracing pools syscall wall times. |
| -m N | Entries per start map, 1 to 1,048,576. Default 65,536. |
| -i MS, -g N, -n N | Sampling period, samples per report, reports. Defaults 1,000 ms, 1, 10. |
| -c | CSV instead of JSON Lines |

**Schema change.** Use `runq_us` for combined delay. `wake_us` remains wake-only. `sys_us` became `sys_wall_us` and excludes the collector. The lifecycle ring and `ring_lost` were removed. Check the validity fields before interpreting a result. [Field definitions](docs/design.md)

## Live kernel test

Use a matching Debian cloud kernel, module and headers. Install qemu-system-x86, seabios, busybox-static, cpio, gzip, xz-utils, pahole and kmod. CI installs the kernel packages in a Debian container. The host never loads this project's module.

```sh
release=6.12.117+deb13-cloud-amd64
export KERNEL=/boot/vmlinuz-$release
export KDIR=/lib/modules/$release/build
export VIRTIO_BLK_XZ=/lib/modules/$release/kernel/drivers/block/virtio_blk.ko.xz
make vm-driver
```

Use readable extracted kernel files if the installed image requires root. `make vm` skips the driver. Both targets boot a network-disabled guest using TCG, a temporary initramfs and a scratch disk. A 240-second timeout bounds each run.

The [driver](kernel/lko_dispatch.c) registers a synthetic platform device. The VM checks sysfs readings, unbinds and rebinds the driver, and unloads the module. This exercises Linux driver lifecycle and concurrency without a physical board. It does not validate a board support package, GPIO, I²C or hardware IRQs.

[Live CI](.github/workflows/test.yml) · [Collector](src/main.c) · [Probes](src/probes.bpf.c) · [GPL-2.0-only](LICENSE)
