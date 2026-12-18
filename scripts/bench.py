"""Bounded host workload and comparison with procps. Run from the repository root."""
import hashlib
import json
import multiprocessing as mp
import os
import subprocess
import tempfile
import time


def load(kind):
    end = time.monotonic() + 3.5
    if kind == "cpu":
        while time.monotonic() < end:
            hashlib.sha256(bytes(65536)).digest()
    elif kind == "memory":
        data = bytearray(32 << 20)
        while time.monotonic() < end:
            for offset in range(0, len(data), 4096):
                data[offset] ^= 1
            time.sleep(.002)
    elif kind == "disk":
        with tempfile.TemporaryFile(dir="build") as file:
            block = os.urandom(1 << 20)
            for _ in range(32):
                file.seek(0)
                file.write(block)
                file.flush()
                os.fsync(file.fileno())
                time.sleep(.1)
    else:
        raise ValueError(kind)


def compare():
    workers = [mp.Process(target=load, args=(k,)) for k in ("cpu", "memory", "disk")]
    for worker in workers:
        worker.start()
    time.sleep(.15)
    with subprocess.Popen(["vmstat", "-w", "1", "4"], stdout=subprocess.PIPE,
                          text=True, env=dict(os.environ, LC_ALL="C")) as ref:
        start = time.monotonic()
        with subprocess.Popen(["build/lko-proc", "-i", "100", "-g", "10", "-n", "3"],
                              stdout=subprocess.PIPE, text=True) as proc:
            rows = []
            for line in proc.stdout:
                row = json.loads(line)
                mem = subprocess.check_output(["free", "-k"], text=True,
                                              env=dict(os.environ, LC_ALL="C"))
                row["free_available_mib"] = int(mem.splitlines()[1].split()[-1])/1024
                rows.append(row)
            _, status, usage = os.wait4(proc.pid, 0)
            proc.returncode = os.waitstatus_to_exitcode(status)
            elapsed = time.monotonic() - start
            if proc.returncode or len(rows) != 3:
                raise RuntimeError("collector failed")
        lines = ref.communicate()[0].splitlines()
        if ref.returncode or len(lines) < 6:
            raise RuntimeError("vmstat failed")
        for row, line in zip(rows, lines[-3:]):
            fields = dict(zip(lines[1].split(), map(int, line.split())))
            row["vmstat_ctxt_s"] = fields["cs"]
            row["vmstat_cpu_pct"] = fields["us"] + fields["sy"]
    for worker in workers:
        worker.join()
        if worker.exitcode:
            raise RuntimeError("worker failed")
    return dict(rows=rows, wall_s=elapsed, collector_cpu_s=usage.ru_utime+usage.ru_stime,
                peak_rss_kib=usage.ru_maxrss, kernel=os.uname().release)


if __name__ == "__main__":
    print(json.dumps(compare(), indent=2))
