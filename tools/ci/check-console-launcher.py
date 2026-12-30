#!/usr/bin/env python3
"""jasperengine-editor-cmd.exe behaves as the editor itself would, were it a console program (Windows):
its exit code, its arguments, its output on a console and in a pipe or a file, Ctrl+C, and that neither
of the two programs outlives the other. No case needs OpenGL.

    python -I tools/ci/check-console-launcher.py <jasperengine-editor-cmd.exe>
"""

from __future__ import annotations

import ctypes
import json
import socket
import subprocess
import sys
import tempfile
import time
from pathlib import Path

NO_WINDOW = 0x08000000
NEW_CONSOLE = 0x00000010
HELP = ("export", "--help")
HELP_TEXT = "Usage"


def processes_of(folder: Path) -> list[int]:
    """The running programs of that folder."""
    # (-like: Windows gives the same folder in another case)
    script = f"Get-CimInstance Win32_Process | Where-Object {{ $_.ExecutablePath -like '{folder}\\*' }} | ForEach-Object {{ $_.ProcessId }}"
    out = subprocess.run(["powershell", "-NoProfile", "-Command", script], capture_output=True, text=True, creationflags=NO_WINDOW)
    return [int(word) for word in out.stdout.split()]


def silent_server() -> tuple[socket.socket, str]:
    """An address that takes a connection and never answers: a `call` to it waits."""
    server = socket.create_server(("127.0.0.1", 0))
    return server, f"http://127.0.0.1:{server.getsockname()[1]}/mcp"


# ---- on a console of its own: this file again, started with one

def screen() -> str:
    from ctypes import wintypes as w

    class Info(ctypes.Structure):
        _fields_ = [("size", w._COORD), ("cursor", w._COORD), ("attributes", w.WORD), ("window", w.SMALL_RECT), ("largest", w._COORD)]

    kernel = ctypes.WinDLL("kernel32")
    kernel.CreateFileW.restype = w.HANDLE
    output = w.HANDLE(kernel.CreateFileW("CONOUT$", 0xC0000000, 3, None, 3, 0, None))
    info = Info()
    kernel.GetConsoleScreenBufferInfo(output, ctypes.byref(info))
    cells = info.size.X * (info.cursor.Y + 1)
    text = ctypes.create_unicode_buffer(cells + 1)
    read = w.DWORD()
    kernel.ReadConsoleOutputCharacterW(output, text, cells, w._COORD(0, 0), ctypes.byref(read))
    return text.value


def on_console(case: str, editor: str, result: Path) -> None:
    kernel = ctypes.WinDLL("kernel32")
    # a service's programs start with Ctrl+C off, and pass that on
    kernel.SetConsoleCtrlHandler(None, False)
    found: dict = {}
    if case == "shown":
        found["code"] = subprocess.run([editor, *HELP]).returncode
        found["screen"] = screen()
    elif case == "redirected":
        with open(result.with_suffix(".txt"), "wb") as file:
            found["code"] = subprocess.run([editor, *HELP], stdout=file).returncode
        found["file"] = result.with_suffix(".txt").read_text(encoding="utf-8")
        found["screen"] = screen()
    elif case == "interrupted":
        keep = ctypes.WINFUNCTYPE(ctypes.c_int, ctypes.c_ulong)(lambda _event: 1)
        server, url = silent_server()
        waiting = subprocess.Popen([editor, "call", "--url", url, "editor_status"])
        kernel.SetConsoleCtrlHandler(keep, True)
        connection = server.accept()  # (held: dropped, the call would end by itself)
        time.sleep(0.5)
        found["waited"] = waiting.poll() is None
        started = time.monotonic()
        kernel.GenerateConsoleCtrlEvent(0, 0)
        try:
            found["code"] = waiting.wait(20) & 0xFFFFFFFF
        except subprocess.TimeoutExpired:
            waiting.kill()
            found["code"] = "still running after 20 s"
        found["seconds"] = time.monotonic() - started
        connection[0].close()
    result.write_text(json.dumps(found), encoding="utf-8")


def console(case: str, editor: Path, scratch: Path) -> dict:
    result = scratch / f"{case}.json"
    startup = subprocess.STARTUPINFO()
    startup.dwFlags = subprocess.STARTF_USESHOWWINDOW
    startup.wShowWindow = subprocess.SW_HIDE
    subprocess.run([sys.executable, "-I", __file__, "--on-console", case, str(editor), str(result)], cwd=scratch,
                   creationflags=NEW_CONSOLE, startupinfo=startup, timeout=120)
    return json.loads(result.read_text(encoding="utf-8"))


def check(editor: Path, scratch: Path) -> list[str]:
    problems: list[str] = []

    def expect(what: str, good: bool, got: object) -> None:
        print(f"check-console-launcher: {'ok  ' if good else 'FAIL'} {what}")
        if not good:
            problems.append(f"{what}: {str(got)[:600]}")

    def run(*args: str) -> subprocess.CompletedProcess:
        return subprocess.run([str(editor), *args], cwd=scratch, capture_output=True, encoding="utf-8", errors="replace",
                              creationflags=NO_WINDOW, timeout=120)

    name = 'two words, "quoted\\", ñ 关'
    got = run("call", "--dry-run", "create_entity", "--name", name)
    try:
        echoed = json.loads(got.stdout)["arguments"]["name"]
    except (ValueError, KeyError):
        echoed = got.stdout + got.stderr
    expect("arguments arrive as they were given", echoed == name, echoed)
    got = run("call", "--dry-run", "create_entity", "--type", "nope")
    expect("the exit code comes back", got.returncode == 2, got.returncode)
    got = run(*HELP)
    expect("output goes to a pipe", got.returncode == 0 and HELP_TEXT in got.stdout, got)

    found = console("shown", editor, scratch)
    expect("output shows on the console", found["code"] == 0 and HELP_TEXT in found["screen"], found)
    found = console("redirected", editor, scratch)
    expect("output redirected on a console goes to the file", found["code"] == 0 and HELP_TEXT in found["file"]
           and HELP_TEXT not in found["screen"], found)
    found = console("interrupted", editor, scratch)
    expect("Ctrl+C reaches the editor", found["waited"] and isinstance(found["code"], int) and found["code"] != 0 and found["seconds"] < 10, found)

    server, url = silent_server()
    waiting = subprocess.Popen([str(editor), "call", "--url", url, "editor_status"], cwd=scratch, creationflags=NO_WINDOW,
                               stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    connection = server.accept()
    running = processes_of(editor.parent)
    waiting.kill()
    waiting.wait()
    time.sleep(0.5)
    left = processes_of(editor.parent)
    connection[0].close()
    expect("ending it ends the editor", waiting.pid in running and not left, f"running {running} of which {waiting.pid} ended, then {left}")
    return problems


def main() -> int:
    if len(sys.argv) == 5 and sys.argv[1] == "--on-console":
        on_console(sys.argv[2], sys.argv[3], Path(sys.argv[4]))
        return 0
    if len(sys.argv) != 2:
        raise SystemExit(__doc__)
    editor = Path(sys.argv[1]).resolve()
    if not editor.is_file():
        raise SystemExit(f"check-console-launcher: no {editor}")
    with tempfile.TemporaryDirectory(prefix="console launcher ", ignore_cleanup_errors=True) as scratch:
        problems = check(editor, Path(scratch))
    for problem in problems:
        print(f"check-console-launcher: {problem}")
    return 1 if problems else 0


if __name__ == "__main__":
    # Windows writes a pipe in its code page (cp1252), which has no character for much of what the editor prints
    for stream in (sys.stdout, sys.stderr):
        if stream:
            stream.reconfigure(encoding="utf-8", errors="replace")
    sys.exit(main())
