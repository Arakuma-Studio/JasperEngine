#!/usr/bin/env python3
"""The editor program starts, opens a project it makes, answers and closes cleanly:
`<editor> mcp --create <empty folder>` over pipes, which is the whole editor with its window.

    python3 -I tools/ci/check-editor-start.py [--allow-no-opengl] <editor binary>

With --allow-no-opengl a start that stops for want of OpenGL 4.1 is no failure: a hosted Windows
runner has no graphics driver. It says so, and what such a run does not show.
"""

from __future__ import annotations

import argparse
import json
import os
import queue
import subprocess
import sys
import tempfile
import threading
import time
from pathlib import Path

# editor/backend/BackendWin.cpp, rendererPlatform().createContext: what a machine without a driver gets
NO_OPENGL = ("No OpenGL pixel format available.", "Could not create an OpenGL context.",
             "Could not activate the OpenGL context.", "Could not create an OpenGL 4.1 core context.")
START_TIMEOUT = 180.0
CLOSE_TIMEOUT = 60.0

REQUESTS = (
    {"jsonrpc": "2.0", "id": 1, "method": "initialize", "params": {
        "protocolVersion": "2025-11-25", "capabilities": {}, "clientInfo": {"name": "check-editor-start", "version": "1"}}},
    {"jsonrpc": "2.0", "method": "notifications/initialized"},
    {"jsonrpc": "2.0", "id": 2, "method": "tools/call", "params": {"name": "editor_status", "arguments": {}}},
)


class Failure(Exception):
    pass


def read_lines(stream, lines: queue.Queue) -> None:
    for line in stream:
        lines.put(line)
    lines.put(None)


def answer(lines: queue.Queue, request_id: int, until: float) -> dict | None:
    """The answer to that request, or None when the editor closed its output instead."""
    while True:
        try:
            line = lines.get(timeout=max(0.0, until - time.monotonic()))
        except queue.Empty:
            raise Failure(f"no answer to request {request_id} in {START_TIMEOUT:.0f} s") from None
        if line is None:
            return None
        try:
            message = json.loads(line)
        except ValueError:
            raise Failure(f"stdout is not only the protocol's: {line[:300]!r}") from None
        if message.get("id") == request_id:
            return message


def check(editor: Path, scratch: Path, allow_no_opengl: bool) -> str:
    """What was shown; Failure otherwise."""
    # the working directory with a settings.yaml is the editor's settings folder: not the user's
    (scratch / "settings.yaml").write_text("", encoding="utf-8")
    project = scratch / "game"
    log = scratch / "stderr.log"
    env = {**os.environ, "JASPER_NO_UPDATE_CHECK": "1"}
    with log.open("wb") as errors:
        process = subprocess.Popen([str(editor), "mcp", "--create", str(project)], cwd=scratch, env=env,
                                   stdin=subprocess.PIPE, stdout=subprocess.PIPE, stderr=errors)
    lines: queue.Queue = queue.Queue()
    threading.Thread(target=read_lines, args=(process.stdout, lines), daemon=True).start()
    until = time.monotonic() + START_TIMEOUT

    def stderr() -> str:
        return log.read_text(encoding="utf-8", errors="replace")

    try:
        try:
            for request in REQUESTS:
                process.stdin.write(json.dumps(request).encode() + b"\n")
            process.stdin.flush()
        except OSError:
            pass  # it is gone already: its exit code and stderr say why, below
        initialized = answer(lines, 1, until)
        status = answer(lines, 2, until) if initialized else None
        if status is None:
            code = process.wait(CLOSE_TIMEOUT)
            missing = next((reason for reason in NO_OPENGL if reason in stderr()), None)
            if missing and allow_no_opengl and not initialized:
                return ("the program loaded, read its settings and made its window, then stopped as it should: "
                        f"\"{missing}\" (exit code {code}).\nNOT SHOWN: this machine has no OpenGL 4.1 driver, so the "
                        "editor's first frame, its project and its clean exit were not run.")
            raise Failure(f"it ended with exit code {code} before it answered")
        if "result" not in status or status["result"].get("isError"):
            raise Failure(f"editor_status failed: {json.dumps(status)[:600]}")
        if not (project / "project.yaml").is_file():
            raise Failure("no project.yaml in the project it made")
        process.stdin.close()  # quits the editor
        code = process.wait(CLOSE_TIMEOUT)
        if code != 0:
            raise Failure(f"exit code {code} after a normal close")
        return "it started, made and opened a project, answered, and closed with exit code 0."
    except subprocess.TimeoutExpired:
        raise Failure(f"still running {CLOSE_TIMEOUT:.0f} s after it should have ended") from None
    finally:
        if process.poll() is None:
            process.kill()
            process.wait()
        tail = stderr()[-3000:]
        if tail:
            print(f"--- the editor's stderr\n{tail}\n---")


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--allow-no-opengl", action="store_true")
    parser.add_argument("editor", type=Path)
    args = parser.parse_args()
    editor = args.editor.resolve()
    if not editor.is_file():
        raise SystemExit(f"check-editor-start: no {editor}")
    # (Windows keeps a file of a program that just ended open for a moment)
    with tempfile.TemporaryDirectory(prefix="editor start ", ignore_cleanup_errors=True) as scratch:
        try:
            shown = check(editor, Path(scratch), args.allow_no_opengl)
        except Failure as failure:
            print(f"check-editor-start: {editor.name}: {failure}")
            return 1
    print(f"check-editor-start: {editor.name}: {shown}")
    return 0


if __name__ == "__main__":
    # Windows writes a pipe in its code page (cp1252), which has no character for much of what the editor prints
    for stream in (sys.stdout, sys.stderr):
        stream.reconfigure(encoding="utf-8", errors="replace")
    sys.exit(main())
