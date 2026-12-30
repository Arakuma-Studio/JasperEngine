#!/usr/bin/env python3
"""Unit tests of tools/ci/check-editor-start.py (python3 -I tools/ci/test_check_editor_start.py).

The editor is a small program written here that speaks as much of the protocol as the check reads.
"""

from __future__ import annotations

import contextlib
import importlib.util
import io
import os
import sys
import tempfile
import unittest
from pathlib import Path

HERE = Path(__file__).resolve().parent
spec = importlib.util.spec_from_file_location("check_editor_start", HERE / "check-editor-start.py")
check_editor_start = importlib.util.module_from_spec(spec)
sys.modules[spec.name] = check_editor_start
spec.loader.exec_module(check_editor_start)

EDITOR = """#!{python} -I
import json, pathlib, sys
project = pathlib.Path(sys.argv[sys.argv.index("--create") + 1])
{before}
project.mkdir()
(project / "project.yaml").write_text("name: x")
for line in sys.stdin:
    message = json.loads(line)
    if "id" in message:
        print(json.dumps({{"jsonrpc": "2.0", "id": message["id"], "result": {{}}}}), flush=True)
{after}
"""


@unittest.skipIf(os.name == "nt", "the editor here is a script with a #! line")
class CheckEditorStartTest(unittest.TestCase):
    def run_check(self, before: str = "", after: str = "", allow_no_opengl: bool = False) -> str:
        with tempfile.TemporaryDirectory(prefix="check-editor-start-test-") as folder:
            editor = Path(folder) / "editor"
            editor.write_text(EDITOR.format(python=sys.executable, before=before, after=after))
            editor.chmod(0o755)
            scratch = Path(folder) / "scratch"
            scratch.mkdir()
            with contextlib.redirect_stdout(io.StringIO()):
                return check_editor_start.check(editor, scratch, allow_no_opengl)

    def fails(self, reason: str, **run) -> None:
        with self.assertRaisesRegex(check_editor_start.Failure, reason):
            self.run_check(**run)

    def test_an_editor_that_answers_and_closes_passes(self) -> None:
        self.assertIn("exit code 0", self.run_check())

    def test_a_bad_exit_is_a_failure(self) -> None:
        self.fails("exit code 5 after a normal close", after="sys.exit(5)")
        self.fails("exit code 3 before it answered", before="sys.exit(3)")
        # any other reason to stop at start is a failure also where OpenGL may be missing
        self.fails("exit code 3 before it answered", before="sys.exit(3)", allow_no_opengl=True)

    def test_a_missing_driver_passes_only_when_allowed(self) -> None:
        stop = "print('Error: Could not create an OpenGL 4.1 core context.', file=sys.stderr); sys.exit(255)"
        self.assertIn("NOT SHOWN", self.run_check(before=stop, allow_no_opengl=True))
        self.fails("exit code 255 before it answered", before=stop)

    def test_text_on_the_protocol_stream_is_a_failure(self) -> None:
        self.fails("not only the protocol's", before="print('hello', flush=True)")


if __name__ == "__main__":
    unittest.main()
