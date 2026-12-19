#!/bin/bash
# x86-64 Debian cloud kernel, with virtio PCI built in.
set -euo pipefail
: "$KERNEL" "$VIRTIO_BLK_XZ"
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT
d=$tmp/root
mkdir -p "$d"/{bin,dev,proc,sys,build,lib,lib64}
cp "$(command -v busybox)" "$d/bin/"
ln -s busybox "$d/bin/sh"
cp build/{cost,lko,contention} "$d/build/"
if [[ -n "${DRIVER:-}" ]]; then cp "$DRIVER" "$d/lko_dispatch.ko"; fi
ldd build/lko | awk '/=> \//{print $3} /^[[:space:]]*\//{print $1}' | while read -r path; do
 case "$path" in *ld-linux*) cp -L "$path" "$d/lib64/";; *) cp -L "$path" "$d/lib/";; esac
done
xz -dc "$VIRTIO_BLK_XZ" >"$d/virtio_blk.ko"
cat >"$d/init" <<'INIT'
#!/bin/sh
/bin/busybox --install -s /bin
mount -t devtmpfs devtmpfs /dev
mount -t proc proc /proc
mount -t sysfs sysfs /sys
insmod /virtio_blk.ko || poweroff -f
uname -r
cd /
if [ -f /lko_dispatch.ko ]; then
 dev=/sys/devices/platform/lko-dispatch
 drv=/sys/bus/platform/drivers/lko-dispatch
 for cycle in 1 2 3; do
  insmod /lko_dispatch.ko || poweroff -f
  for pass in 1 2; do
   sleep 0.2
   samples=$(cat "$dev/samples")
   max=$(cat "$dev/max_ns")
   [ "$samples" -gt 0 ] && [ "$max" -gt 0 ] || poweroff -f
   echo "DISPATCH samples=$samples max_ns=$max missed=$(cat "$dev/missed")"
   if [ "$pass" = 1 ]; then
    echo lko-dispatch >"$drv/unbind" || poweroff -f
    [ ! -e "$dev/samples" ] || poweroff -f
    echo lko-dispatch >"$drv/bind" || poweroff -f
   fi
  done
  rmmod lko_dispatch || poweroff -f
  [ ! -e "$dev" ] || poweroff -f
 done
 echo DRIVER_PASS
fi
build/lko -b -i 250 -g 2 -n 6 &
pid=$!
sleep 1
for i in 1 2 3 4 5; do
 dd if=/dev/zero of=/dev/vda bs=64K count=16 conv=fsync 2>/dev/null || poweroff -f
 /bin/busybox true
 sleep 0.15
done
wait "$pid"
echo "LKO_STATUS=$?"
echo 1 >/proc/sys/kernel/sched_schedstats
# Keep the collector off CPU 0 while four runnable children contend there.
build/lko -b -s 230 -i 100 -n 3 >/idle || poweroff -f
sed "s/^/CHECK idle /" /idle
for kind in normal tiny burst; do
 args="-s 121"
 [ "$kind" = burst ] && args="-S"
 [ "$kind" = tiny ] && args="-m 1"
 taskset 2 build/lko -b $args -i 200 -n 600 >/samples &
 pid=$!
 while [ ! -s /samples ]; do
  kill -0 "$pid" || poweroff -f
  sleep 0.05
 done
 if [ "$kind" = burst ]; then
  build/contention burst || poweroff -f
 else
  build/contention >/waits || poweroff -f
 fi
 sleep 0.5
 kill "$pid"
 wait "$pid" || poweroff -f
 [ "$kind" = normal ] && cat /waits
 sed "s/^/CHECK $kind /" /samples
 rm -f /samples
done
for mode in off proc sched trace trace sched proc off; do
 if [ "$mode" != off ]; then
  flags=""
  [ "$mode" = sched ] && flags="-b -S"
  [ "$mode" = trace ] && flags="-b"
  build/lko $flags -i 100 -n 600 >/ready &
  pid=$!
  while [ ! -s /ready ]; do
   kill -0 "$pid" || poweroff -f
   sleep 0.05
  done
 fi
 printf "COST %s" "$mode"
 build/cost
 if [ "$mode" != off ]; then
  kill "$pid"
  wait "$pid" || poweroff -f
  rm -f /ready
 fi
done
poweroff -f
INIT
chmod +x "$d/init"
(cd "$d" && find . | cpio --quiet -o -H newc | gzip >"$tmp/root.gz")
truncate -s 32M "$tmp/disk"
firmware=()
if [[ -n "${QEMU_DATA:-}" ]]; then firmware=(-L "$QEMU_DATA" -bios "$BIOS"); fi
timeout 240 qemu-system-x86_64 -accel tcg -cpu max -m 512 -smp 2 -nodefaults \
 -no-reboot -display none -serial stdio -nic none -kernel "$KERNEL" \
 -initrd "$tmp/root.gz" -append 'console=ttyS0 quiet panic=1 psi=1' \
 -drive "file=$tmp/disk,format=raw,if=virtio" "${firmware[@]}" | tr -d '\r' | tee "$tmp/log"
grep -qx 'LKO_STATUS=0' "$tmp/log"
if [[ -n "${DRIVER:-}" ]]; then grep -qx DRIVER_PASS "$tmp/log"; fi
if grep -Eq 'BUG:|WARNING: CPU:|Oops:|Kernel panic' "$tmp/log"; then exit 1; fi
python3 tests/check_trace.py "$tmp/log"
