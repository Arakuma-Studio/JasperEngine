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
import os
import subprocess
import sys
import unittest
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
        self.check("crash", "it was killed by SIGSEGV", "JASPERENGINE CRASH: SIGSEGV (fake) report=crash-reports/fake")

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


if __name__ == "__main__":
    unittest.main()
