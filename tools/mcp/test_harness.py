"""The harness's report of a lost editor connection (#706), against tools/mcp/fake_server.py.

    python3 -I tools/mcp/test_harness.py      (re-runs itself with the harness's packages)

A lost connection used to fail as a bare "JSON-RPC error -32000: Connection closed". Each case
makes the fake editor go away during a call (go_away) and checks that the error names how:
an exit code, a signal (with the crash line when one was printed), an editor that still runs
with its protocol stream closed, a call the editor did not answer in time, and an editor the
harness itself was stopping; with the tails of its stderr and editor.log.
"""

from __future__ import annotations

import asyncio
import io
import os
import shutil
import signal
import subprocess
import sys
import tempfile
import time
import unittest
import unittest.mock
from contextlib import redirect_stdout
from pathlib import Path

HERE = Path(__file__).resolve().parent

try:
    import mcp  # noqa: F401
except ImportError:
    # tools/check-changed runs the owner tests with the system Python: take the harness's packages
    uv = os.environ.get("UV") or "uv"
    sys.exit(subprocess.call([uv, "run", "--quiet", "--no-project", "--with-requirements", str(HERE / "requirements.txt"),
                              "python", str(Path(__file__).resolve()), *sys.argv[1:]]))

sys.path.insert(0, str(HERE))

import harness  # noqa: E402
from harness import Editor, ProtocolError  # noqa: E402


async def lost(how: str, timeout: float | None = None) -> str:
    async with Editor(fake=True, create=True, name="Lost") as ed:
        await ed.call("editor_status")
        try:
            await ed.call("go_away", how=how, timeout=timeout)
        except ProtocolError as error:
            return str(error)
        raise AssertionError(f"go_away {how} answered")


class LostConnection(unittest.TestCase):
    def check(self, how: str, *needles: str, timeout: float | None = None) -> str:
        text = asyncio.run(lost(how, timeout))
        for needle in needles:
            self.assertIn(needle, text, f"{how}: {needle!r} missing from:\n{text}")
        self.assertIn("go_away", text, "names the call in flight")
        self.assertIn("--- editor stderr tail", text)
        self.assertIn(f"going away: {how}", text, "quotes the stderr tail")
        self.assertIn(f"fake editor log: going away ({how})", text, "quotes the editor.log tail")
        self.assertNotIn(os.path.expanduser("~") + "/", text.replace("~/", ""), "no home path")
        return text

    def test_exit_code(self):
        self.check("exit", "Connection closed", "it exited with code 3")

    def test_killed_by_a_signal(self):
        self.check("signal", "it was killed by SIGKILL", "out-of-memory killer")

    def test_crash_line(self):
        self.check("crash", "it was killed by SIGSEGV", "JASPERENGINE CRASH: SIGSEGV (fake) report=")

    def test_stdout_closed_while_running(self):
        self.check("close_stdout", "it is still running (pid", "without the editor exiting")

    def test_no_answer_in_time(self):
        self.check("hang", "did not answer tools/call go_away within 2 s", "it is still running", timeout=2)

    def test_stopped_by_the_harness(self):
        async def run() -> str:
            async with Editor(fake=True, create=True, name="Stopped") as ed:
                call = asyncio.create_task(ed.call("go_away", how="hang"))
                await asyncio.sleep(1.0)
                await ed.close()
                try:
                    await call
                except ProtocolError as error:
                    return str(error)
                raise AssertionError("the hung call answered")
        text = asyncio.run(run())
        self.assertIn("by the harness", text, text)


class CrashReports(unittest.TestCase):
    """An editor's report folders outlive its scratch dir (JASPER_MCP_CRASH_DIR: CI's shard results)."""

    def setUp(self):
        self.tmp = Path(tempfile.mkdtemp(prefix="jasper-crash-reports-test-"))
        self.addCleanup(shutil.rmtree, self.tmp, True)
        self.reports, self.dest = self.tmp / "reports", self.tmp / "saved"

    def folder(self, name: str, files: dict[str, str]) -> None:
        folder = self.reports / name
        folder.mkdir(parents=True)
        for file, text in files.items():
            (folder / file).write_text(text)

    def saved(self) -> list[str]:
        return sorted(p.name for p in self.dest.iterdir()) if self.dest.exists() else []

    def test_a_crashed_editor_leaves_its_report(self):
        os.environ["JASPER_MCP_CRASH_DIR"] = str(self.dest)
        self.addCleanup(os.environ.pop, "JASPER_MCP_CRASH_DIR", None)
        lost_text = asyncio.run(lost("crash"))
        names = self.saved()
        self.assertEqual(len(names), 1, f"{names}\n{lost_text}")
        self.assertTrue(names[0].startswith("editor-fake-"), names)
        self.assertIn("reason: SIGSEGV (fake)", (self.dest / names[0] / "crash.txt").read_text())

    def test_which_folders(self):
        self.folder("1-real", {"crash.txt": "reason: SIGSEGV\n", "log-tail.txt": "tail\n", "crash.dmp": "dump"})
        self.folder("2-debug-crash", {"crash.txt": "reason: SIGSEGV\ndeliberate: true\n"})
        self.folder("3-hang", {"hang-000.txt": "hang: 0\n"})
        self.assertEqual([p.name for p in harness.save_crash_reports(self.reports, self.dest, "t.py::test_x", False)],
                         ["t.py_test_x-1-real"], "a passing editor: only a crash that was not a debug_crash")
        self.assertEqual(sorted(p.name for p in (self.dest / "t.py_test_x-1-real").iterdir()), ["crash.txt", "log-tail.txt"],
                         "no dump")
        harness.save_crash_reports(self.reports, self.dest, "t.py::test_x", True)
        self.assertEqual(self.saved(), ["t.py_test_x-1-real", "t.py_test_x-2-debug-crash", "t.py_test_x-3-hang"],
                         "a failed editor: every folder")

    def test_bounded(self):
        self.folder("big", {"crash.txt": "x" * (harness.CRASH_REPORT_FILE_BYTES + 100)})
        for i in range(harness.CRASH_REPORT_FOLDERS + 2):
            self.folder(f"f{i:02d}", {"crash.txt": "reason: SIGSEGV\n"})
        harness.save_crash_reports(self.reports, self.dest, "", False)
        self.assertEqual(len(self.saved()), harness.CRASH_REPORT_FOLDERS)
        big = (self.dest / "editor-big" / "crash.txt").read_bytes()
        self.assertLess(len(big), harness.CRASH_REPORT_FILE_BYTES + 100)
        self.assertTrue(big.endswith(b"[harness: cut at %d bytes]\n" % harness.CRASH_REPORT_FILE_BYTES))

    def test_nothing_to_save(self):
        self.assertEqual(harness.save_crash_reports(self.reports, self.dest, "x", True), [])
        self.assertFalse(self.dest.exists())

    def test_a_display_lost_while_closing_is_marked_and_no_crash(self):
        display = "reason: the X display connection was lost (:0)\nproduct: JasperEngine Editor\nversion: x\n"
        self.folder("1-lost-at-close", {"crash.txt": display, "hang-001.txt": "hang: 1\n"})
        self.folder("2-lost-before-close", {"crash.txt": display})
        self.folder("3-segv", {"crash.txt": "reason: SIGSEGV\nsignal: 11\n"})
        self.folder("4-lost-at-close-v837", {"crash.txt": "reason: the X display connection was lost (:0)\n"
                                             "time_utc: 2026-12-07T08:02:01.123Z\nframe: 812\n"
                                             "stack: none (no signal: the editor ends itself when the X display is lost, by design)\n"})
        closing = time.time()
        os.utime(self.reports / "2-lost-before-close" / "crash.txt", (closing - 60, closing - 60))
        harness.save_crash_reports(self.reports, self.dest, "t", False, closing)
        marked = [p.parent.name for p in self.dest.glob("*/harness.txt")]
        self.assertEqual(sorted(marked), ["t-1-lost-at-close", "t-4-lost-at-close-v837"])
        self.assertIn(harness.DISPLAY_LOST_AT_SHUTDOWN, (self.dest / "t-1-lost-at-close" / "harness.txt").read_text())
        self.assertEqual(self.saved(), ["t-1-lost-at-close", "t-2-lost-before-close", "t-3-segv", "t-4-lost-at-close-v837"],
                         "all kept")
        # an editor the harness was not closing: a lost display is a crash like any
        other = self.tmp / "other"
        harness.save_crash_reports(self.reports, other, "t", False, None)
        self.assertEqual(list(other.glob("*/harness.txt")), [])


class Shutdown(unittest.TestCase):
    """An editor busy as its client closes is stopped before its display (its process group) goes."""

    def test_the_display_outlives_a_slow_editor(self):
        async def run() -> Path:
            async with Editor(fake=True, create=True, name="Slow", keep=True, env={"FAKE_SLOW_EXIT": "4"}) as ed:
                await ed.call("editor_status")
            return ed.scratch.root
        started = time.monotonic()
        root = asyncio.run(run())
        self.addCleanup(shutil.rmtree, root, True)
        log = (root / "editor.log").read_text() if (root / "editor.log").exists() else ""
        self.assertIn("display alive at exit: True", log, (root / "editor.stderr.log").read_text()[-2000:])
        self.assertIn("SIGTERM: stopping after the draw", (root / "editor.stderr.log").read_text(),
                      "the grace ran out: the editor alone got SIGTERM")
        self.assertLess(time.monotonic() - started, harness.EDITOR_EXIT_SECONDS)


class FailedLogs(unittest.TestCase):
    """A failed test's editor logs outlive its scratch dir (JASPER_MCP_LOG_DIR); a passing one's do not."""

    def setUp(self):
        self.tmp = Path(tempfile.mkdtemp(prefix="jasper-failed-logs-test-"))
        self.addCleanup(shutil.rmtree, self.tmp, True)
        self.dest = self.tmp / "saved"
        os.environ["JASPER_MCP_LOG_DIR"] = str(self.dest)
        self.addCleanup(os.environ.pop, "JASPER_MCP_LOG_DIR", None)
        harness.current_test = "test_x.py::test_y"
        self.addCleanup(setattr, harness, "current_test", "")

    def saved(self) -> list[str]:
        return sorted(p.name for p in self.dest.iterdir()) if self.dest.exists() else []

    def test_the_tails_named_by_the_test(self):
        root = self.tmp / "scratch"
        root.mkdir()
        (root / "editor.log").write_bytes(b"old\n" + b"x" * harness.LOG_TAIL_BYTES + b"\nthe end\n")
        (root / "editor.stderr.log").write_text("stderr\n")
        out = harness.save_failed_logs(root, self.dest, "test_x.py::test_y")
        self.assertEqual(out, self.dest / "test_x.py_test_y")
        self.assertEqual(sorted(p.name for p in out.iterdir()), ["editor-log.txt", "editor-stderr.txt", "test.txt"])
        self.assertEqual((out / "test.txt").read_text(), "test_x.py::test_y\n")
        log = (out / "editor-log.txt").read_bytes()
        self.assertTrue(log.startswith(b"[harness: the last %d of " % harness.LOG_TAIL_BYTES), log[:80])
        self.assertTrue(log.endswith(b"the end\n"))
        self.assertNotIn(b"old", log)
        self.assertEqual(harness.save_failed_logs(root, self.dest, "test_x.py::test_y").name, "test_x.py_test_y-2",
                         "the test's other editor")
        with unittest.mock.patch.object(harness, "SAVED_LOG_BYTES", 1):
            self.assertIsNone(harness.save_failed_logs(root, self.dest, "test_x.py::test_z"), "the cap")
        self.assertEqual(self.saved(), ["test_x.py_test_y", "test_x.py_test_y-2"])

    def test_a_failed_editor_saves_its_logs_once_and_a_passing_one_none(self):
        async def run(fail: bool, runner_saved: bool) -> None:
            async with Editor(fake=True, create=True, name="Logs") as ed:
                await ed.call("editor_status")
                if runner_saved:   # (run_tests.py, for a failed test on the file's editor)
                    ed.save_failed_logs("test_x.py::test_earlier")
                if fail:
                    raise RuntimeError("the test failed")
        asyncio.run(run(False, False))
        self.assertEqual(self.saved(), [])
        with self.assertRaises(RuntimeError):
            asyncio.run(run(True, False))
        self.assertEqual(self.saved(), ["test_x.py_test_y"])
        self.assertIn("editor-stderr.txt", [p.name for p in (self.dest / "test_x.py_test_y").iterdir()])
        with self.assertRaises(RuntimeError):
            asyncio.run(run(True, True))
        self.assertEqual(self.saved(), ["test_x.py_test_earlier", "test_x.py_test_y"], "not again as it closes")


def _glibc() -> tuple[int, ...]:
    try:
        return tuple(int(x) for x in os.confstr("CS_GNU_LIBC_VERSION").split()[1].split(".")[:2])
    except (AttributeError, ValueError, OSError, IndexError):
        return ()


GLIBC = _glibc()


class HeapCheck(unittest.TestCase):
    """JASPER_MCP_HEAP_CHECK=1 (the nightly): the editors' environment turns glibc's heap checks on, and
    this glibc acts on it: a one-byte overrun past an allocation aborts at its free."""

    # (C: Python's ctypes reaches glibc's own malloc, not the preloaded checking one)
    OVERRUN = '#include <stdio.h>\n#include <stdlib.h>\n' \
              'int main(void) { char *p = malloc(13); p[13] = 0x42; free(p); puts("survived"); return 0; }\n'

    def editor_env(self, on: bool) -> dict[str, str]:
        scratch = harness.Scratch.make(create=True)
        self.addCleanup(shutil.rmtree, scratch.root, True)
        with unittest.mock.patch.dict(os.environ, {"JASPER_MCP_HEAP_CHECK": "1" if on else "", "GLIBC_TUNABLES": "glibc.rtld.x=1"}):
            return harness.launch_spec(scratch, create=True, command=["jasperengine-editor"])[1]

    def test_the_editors_get_it_only_when_asked(self):
        env = self.editor_env(True)
        self.assertEqual(env["GLIBC_TUNABLES"], "glibc.rtld.x=1:" + harness.HEAP_CHECK_TUNABLES, "kept what was there")
        self.assertTrue(env["LD_PRELOAD"].startswith(harness.HEAP_CHECK_PRELOAD))
        env = self.editor_env(False)
        self.assertEqual(env["GLIBC_TUNABLES"], "glibc.rtld.x=1")
        self.assertNotIn(harness.HEAP_CHECK_PRELOAD, env.get("LD_PRELOAD", ""))

    @unittest.skipUnless(GLIBC >= (2, 34) and shutil.which("cc"), "a C compiler and glibc 2.34's libc_malloc_debug.so "
                         "(the Linux image has both)")
    def test_glibc_aborts_at_an_overrun(self):
        tmp = Path(tempfile.mkdtemp(prefix="jasper-heap-check-"))
        self.addCleanup(shutil.rmtree, tmp, True)
        (tmp / "overrun.c").write_text(self.OVERRUN)
        subprocess.run(["cc", "-O0", "-o", str(tmp / "overrun"), str(tmp / "overrun.c")], check=True, timeout=120)

        def run(on: bool) -> subprocess.CompletedProcess:
            return subprocess.run([str(tmp / "overrun")], env=self.editor_env(on), capture_output=True, text=True, timeout=60)
        off = run(False)
        self.assertEqual((off.returncode, off.stdout.strip()), (0, "survived"), off.stderr)
        on = run(True)
        self.assertEqual(on.returncode, -signal.SIGABRT, f"{on.stdout}\n{on.stderr}")
        self.assertIn("free(): invalid pointer", on.stderr)


class GraphicsRecord(unittest.TestCase):
    """What the editors render with (JASPER_MCP_GRAPHICS_RECORD): lines tools/ci/report.py shows."""

    def test_every_line_is_one_the_report_shows(self):
        sys.path.insert(0, str(HERE.parent / "ci"))
        import report
        with unittest.mock.patch.dict(os.environ, {"JASPER_MCP_HEAP_CHECK": "1"}):
            lines = harness.graphics_record()
        keys = [line.partition(": ")[0] for line in lines]
        self.assertLessEqual(set(keys), set(report.GRAPHICS_KEYS), lines)
        for key in ("mesa", "renderer", "LP_NUM_THREADS", "cpus", "heap check"):
            self.assertIn(key, keys, lines)

    def test_one_record_a_run(self):
        import run_tests
        tmp = Path(tempfile.mkdtemp(prefix="jasper-graphics-record-"))
        self.addCleanup(shutil.rmtree, tmp, True)
        record = tmp / "mcp-build-ids.txt"
        with unittest.mock.patch.dict(os.environ, {"JASPER_MCP_GRAPHICS_RECORD": str(record)}), redirect_stdout(io.StringIO()):
            run_tests.write_graphics_record(True)
            # (a runner a test of the run starts: test_runner_filter.py)
            run_tests.write_graphics_record(True)
        self.assertEqual([line.startswith("mesa: ") for line in record.read_text().splitlines()].count(True), 1)


if __name__ == "__main__":
    unittest.main()
