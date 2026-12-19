import csv
import json
from pathlib import Path
import subprocess as sp
import unittest
from xml.etree import ElementTree
from scripts.plot import render


def run(*args, binary="build/lko-proc", check=True):
    return sp.run([binary, *args], capture_output=True, text=True, check=check, timeout=5)


class Collector(unittest.TestCase):
    def test_schema(self):
        data = run("-n", "2", "-i", "50", "-g", "2").stdout.splitlines()
        rows = list(map(json.loads, data))
        self.assertEqual(len(rows), 2)
        self.assertGreater(rows[1]["elapsed_s"], rows[0]["elapsed_s"])
        for row in rows:
            self.assertGreaterEqual(row["window_s"], .099)
            self.assertGreater(row["available_mib"], 0)
            self.assertGreaterEqual(row["ctxt_s"], 0)
            self.assertIsNone(row["sys_n"])
            self.assertIsNone(row["io_us"])

    def test_csv(self):
        rows = list(csv.DictReader(run("-n", "1", "-i", "20", "-c").stdout.splitlines()))
        self.assertEqual(len(rows), 1)
        self.assertEqual(rows[0]["switches"], "")
        self.assertEqual(len(rows[0]), 32)

    def test_bad_options(self):
        for args in (["-i", "9"], ["-g", "0"], ["-n", "-1"], ["-n", "1x"], ["extra"], ["-b","-s","-1"], ["-m","0"], ["-b","-S","-s","39"]):
            with self.subTest(args=args):
                self.assertEqual(run(*args, check=False).returncode, 2)

    def test_unsupported(self):
        result = run("-b", check=False)
        self.assertEqual(result.returncode, 3)
        self.assertFalse(result.stdout)
        self.assertIn("unavailable", result.stderr)

    @unittest.skipUnless(Path("build/lko").exists() and
                         not Path("/sys/kernel/btf/vmlinux").exists(), "requires missing BTF")
    def test_no_btf(self):
        result = run("-b", binary="build/lko", check=False)
        self.assertEqual(result.returncode, 3)
        self.assertIn("BTF", result.stderr)

    def test_interrupt(self):
        with sp.Popen(["build/lko-proc", "-i", "50"], stdout=sp.PIPE) as proc:
            self.assertTrue(proc.stdout.readline())
            proc.terminate()
            self.assertEqual(proc.wait(timeout=2), 0)

    def test_plot(self):
        with self.assertRaises(ValueError):
            render([])
        sample = json.loads(run("-i", "50", "-n", "1").stdout)
        svg = render([sample])
        ElementTree.fromstring(svg)
        self.assertIn("unavailable", svg)

    def test_vm_fixture(self):
        sp.run(["python3", "tests/check_trace.py", "evidence/vm.log"], check=True)
