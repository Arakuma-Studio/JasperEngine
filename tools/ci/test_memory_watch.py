"""tools/ci/memory_watch.py: python3 -m unittest tools/ci/test_memory_watch.py"""

import signal
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE))
import memory_watch  # noqa: E402

# a stand-in for a test binary: googletest's lines, and memory it keeps
KEEPS = """
import os, signal, sys, time
kept = []
def test(name, mb, end="OK"):
    print(f"[ RUN      ] {name}", flush=True)
    kept.append(bytearray(os.urandom(1024)) * (mb * 1024))
    time.sleep(0.1)
    print(f"[       {end} ] {name} (1 ms)", flush=True)
"""


def watch(code: str, *options: str) -> subprocess.CompletedProcess:
    return subprocess.run([sys.executable, "-I", str(HERE / "memory_watch.py"), *options, "--",
                           sys.executable, "-c", KEEPS + code], capture_output=True, text=True, timeout=60)


@unittest.skipUnless(sys.platform.startswith("linux"), "/proc")
class Watch(unittest.TestCase):
    def test_output_and_status_are_the_commands(self):
        r = watch("print('out', flush=True); print('err', file=sys.stderr, flush=True); sys.stdout.write('no newline'); sys.exit(3)")
        self.assertEqual(r.returncode, 3)
        self.assertTrue(r.stdout.startswith("out\nerr\nno newline"), r.stdout)

    def test_the_peak_and_the_suites_that_kept_memory(self):
        with tempfile.TemporaryDirectory() as d:
            log = Path(d) / "memory.tsv"
            r = watch("test('Small.One', 1); test('Big.Keeps', 150); test('Small.Two', 1)", "--log", str(log))
            self.assertEqual(r.returncode, 0, r.stdout)
            rows = [line.split("\t") for line in log.read_text().splitlines()]
        self.assertRegex(r.stdout, r"memory_watch: peak 0\.[12]\d GB in (?:Big\.Keeps|Small\.Two), of a machine's [\d.]+ GB")
        grown = r.stdout[r.stdout.index("memory_watch: suites"):].splitlines()
        self.assertRegex(grown[1], r"^  \+0\.1\d GB  Big \(1 test\)$")
        self.assertEqual([row[1] for row in rows[1:]], ["Small.One", "Big.Keeps", "Small.Two"])
        self.assertGreater(int(rows[2][2]) - int(rows[1][2]), 140)

    def test_a_kill_names_the_test_and_its_memory(self):
        r = watch("test('A.One', 1); print('[ RUN      ] B.Dies', flush=True); time.sleep(0.6); os.kill(os.getpid(), signal.SIGKILL)")
        self.assertEqual(r.returncode, 128 + signal.SIGKILL)
        self.assertRegex(r.stdout, r"memory_watch: killed \(SIGKILL\) in B\.Dies at 0\.\d\d GB")

    def test_a_process_left_behind_does_not_hold_the_run(self):
        r = watch("import subprocess; subprocess.Popen(['sleep', '30']); print('done', flush=True)", "--drain", "0.5")
        self.assertEqual(r.returncode, 0)
        self.assertIn("done", r.stdout)


class Verdict(unittest.TestCase):
    def test_the_kernels_count_tells_out_of_memory_from_another_kill(self):
        self.assertEqual(memory_watch.verdict(signal.SIGKILL, 1, "B.Dies", 15.1, 15.6),
                         "out of memory: the kernel killed the test process in B.Dies at 15.10 GB, of a machine's 15.6 GB")
        self.assertEqual(memory_watch.verdict(signal.SIGKILL, 0, "B.Dies", 1.0, 15.6),
                         "killed (SIGKILL) in B.Dies at 1.00 GB, of a machine's 15.6 GB; the kernel counted no out-of-memory kill")
        # any other signal too: the shell that said "Segmentation fault" sees only this script's exit status
        self.assertEqual(memory_watch.verdict(signal.SIGSEGV, 1, "B.Dies", 1.0, 15.6),
                         "ended by SIGSEGV in B.Dies at 1.00 GB, of a machine's 15.6 GB")


if __name__ == "__main__":
    unittest.main()
