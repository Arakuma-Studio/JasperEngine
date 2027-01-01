"""Data safety in a running editor (docs/data-safety.md, docs/specs/S03-data-safety.md).

- test_project_lock (AC6): a second `jasperengine-editor mcp --headless -p` on the project another
  editor has open exits with code 3 and project_locked on stderr; with --ignore-lock it starts on
  that same project.
- test_refused_editor_opens_nothing: that refusal exits with 3 without opening the temporary
  project every editor shares, whether another editor holds that project's lock (it used to
  segfault, the Inspector drawing a frame with no scene) or it does not exist (not made).
- test_no_project_open_keeps_drawing: a last project that does not open and a temporary project
  another editor holds: no project, no scene, and an editor that stays up and answers.
- test_crash_recovery (AC11): an edit, the Auto Save backup it makes (JE_AUTOSAVE_INTERVAL_TEST=1:
  every 2 s), kill -9, a new editor: open_scene says a backup is there and keeps it; recovery=restore
  brings the edit back, modified; save_scene deletes the backup. A second crash with
  recovery=discard: the saved state, and no backup left. discard_scene_backup takes the other kinds
  list_scene_backups names.
- test_graphics_reset_keeps_unsaved_work: a graphics reset (JASPER_TEST_GRAPHICS_RESET stands for it) right after an
  edit: the editor closes, the edit is in the scene's backup, and the next start says why and restores it.
- test_every_end_nobody_answered_keeps_unsaved_work: the same reset in Play (the scene as it was edited), SIGTERM and
  the MCP client going away: the edit of a moment ago is in a backup.
- test_mcp_degraded_save (AC16): a scene with an unknown entity type and an unknown key below
  submeshes[0] (dropped.scene): save_scene fails with degraded_document listing both, the file
  untouched; get_load_report gives the same; allow_data_loss=true writes it; save_scene all=true
  saves the clean scenes (unknown data kept) and reports the refused one; no modal ever blocks.
"""

from __future__ import annotations

import asyncio
import fcntl
import hashlib
import json
import os
import shutil
import signal
import subprocess
import tempfile
import time
from pathlib import Path

import harness
from harness import Editor, Scratch, TestFailure

CI = True
TIMEOUT = 900

FIXTURES = harness.REPO / "editor" / "tests" / "fixtures" / "data-safety"


def fail(message: str) -> None:
    raise TestFailure(message)


def check(cond, message: str) -> None:
    if not cond:
        fail(message)


def lock_owner(project: Path) -> dict:
    return json.loads((project / ".jasperengine" / "user" / "editor.lock").read_text())


def backup_of(project: Path, scene: str) -> Path:
    return project / ".jasperengine" / "backup" / "scenes" / scene


def second_instance(project: Path, extra: list[str], stdin: str = "",
                    env_extra: dict[str, str] | None = None) -> tuple[subprocess.CompletedProcess, Path]:
    """`<editor> mcp --headless --project <project>` (not a copy: the same directory)"""
    root = Path(tempfile.mkdtemp(prefix="jasper-lock-"))
    (root / "home").mkdir()
    scratch = Scratch(root=root, project=project, home=root / "home", stderr_log=root / "editor.stderr.log")
    argv, env, cwd = harness.launch_spec(scratch, extra_args=extra, extra_env=env_extra)
    try:
        run = subprocess.run(argv, cwd=str(cwd), env=env, input=stdin, capture_output=True, text=True, timeout=120)
    except subprocess.TimeoutExpired as e:
        err = e.stderr.decode(errors="replace") if isinstance(e.stderr, bytes) else (e.stderr or "")
        fail(f"{' '.join(argv)} did not exit in 120 s; stderr:\n{err[-3000:]}")
    return run, root


async def test_project_lock():
    async with Editor(create=True, name="Lock Test") as first:
        await first.call("get_project_summary")  # the project is made after initialize
        project = first.project
        owner = lock_owner(project)
        check(owner.get("pid", 0) > 0 and owner.get("editor_version") is not None, f"lock owner info: {owner}")

        run, root = second_instance(project, [])
        try:
            check(run.returncode == 3, f"a second editor on a locked project exits with 3, got {run.returncode}:\n{run.stderr[-2000:]}")
            check("project_locked" in run.stderr, "stderr names project_locked:\n" + run.stderr[-2000:])
            check(f"PID {owner['pid']}" in run.stderr, "the message names the owner's pid:\n" + run.stderr[-2000:])
        finally:
            shutil.rmtree(root, ignore_errors=True)

        # --ignore-lock: it starts on the same project (initialize answered, then stdin closes)
        hello = json.dumps({"jsonrpc": "2.0", "id": 1, "method": "initialize", "params": {
            "protocolVersion": "2025-06-18", "capabilities": {}, "clientInfo": {"name": "lock-test", "version": "1"}}}) + "\n"
        run, root = second_instance(project, ["--ignore-lock"], stdin=hello)
        try:
            check(run.returncode == 0, f"--ignore-lock starts the editor, got {run.returncode}:\n{run.stderr[-2000:]}")
            check('"id":1' in run.stdout.replace(" ", "") and "serverInfo" in run.stdout, "it answered initialize:\n" + run.stdout[:2000])
            check("[mcp] project_locked" not in run.stderr, "no project_locked:\n" + run.stderr[-2000:])
        finally:
            shutil.rmtree(root, ignore_errors=True)

        # the first editor still holds its lock and works
        await first.call("get_project_summary")
        check(lock_owner(project)["pid"] == owner["pid"], "the first editor keeps the lock")


TEMP_PROJECT = "MyJasperEngineProject"  # App::loadStartupProject's fallback, under the temp directory


def hold_temp_project(temp_dir: Path, project_yaml: str):
    """The temporary project as another live editor has it: there, and its lock (flock) held.
    Close the returned file to release it."""
    user = temp_dir / TEMP_PROJECT / ".jasperengine" / "user"
    user.mkdir(parents=True)
    (temp_dir / TEMP_PROJECT / "project.yaml").write_text(project_yaml)
    held = open(user / "editor.lock", "w")
    fcntl.flock(held, fcntl.LOCK_EX | fcntl.LOCK_NB)
    return held


async def test_refused_editor_opens_nothing():
    async with Editor(create=True, name="Lock Test") as first:
        await first.call("get_project_summary")
        project = first.project
        owner = lock_owner(project)
        temp_root = Path(tempfile.mkdtemp(prefix="jasper-lock-tmp-"))
        try:
            # held by another editor (another refused one, under load): the crash
            busy = temp_root / "busy"
            busy.mkdir()
            held = hold_temp_project(busy, (project / "project.yaml").read_text())
            try:
                run, root = second_instance(project, [], env_extra={"TMPDIR": str(busy)})
                shutil.rmtree(root, ignore_errors=True)
            finally:
                held.close()
            check(run.returncode == 3, f"refused, temporary project held: exit 3, got {run.returncode}:\n{run.stderr[-2000:]}")
            check(f"PID {owner['pid']}" in run.stderr, "the message names the owner's pid, not the temporary project's:\n" + run.stderr[-2000:])

            # nothing there: nothing made
            empty = temp_root / "empty"
            empty.mkdir()
            run, root = second_instance(project, [], env_extra={"TMPDIR": str(empty)})
            shutil.rmtree(root, ignore_errors=True)
            check(run.returncode == 3, f"refused, no temporary project: exit 3, got {run.returncode}:\n{run.stderr[-2000:]}")
            check(f"PID {owner['pid']}" in run.stderr, "the message names the owner's pid:\n" + run.stderr[-2000:])
            check(not (empty / TEMP_PROJECT).exists(), "a refused editor makes no temporary project")
        finally:
            shutil.rmtree(temp_root, ignore_errors=True)
        await first.call("get_project_summary")


async def test_no_project_open_keeps_drawing():
    work = Path(tempfile.mkdtemp(prefix="jasper-noscene-"))
    try:
        broken = work / "broken"
        broken.mkdir()
        (broken / "project.yaml").write_text("{ this is not a project: [\n")
        temp_dir = work / "tmp"
        temp_dir.mkdir()
        # a busy temporary project only moves this editor to the next free one (Doriax 41a2ed0d5,
        # one per editor): a file where it goes leaves no temporary project to open
        (temp_dir / TEMP_PROJECT).write_text("not a folder\n")
        # the last project, not --project: an `mcp --project` that does not open exits (project_unavailable)
        async with Editor(project=broken, open_last=True, env={"TMPDIR": str(temp_dir)}) as ed:
            # each answer is after frames with the Inspector and the other windows drawn
            for _ in range(5):
                await ed.call("editor_status")
            refused = await ed.call("wait", frames=2, expect_error=True)
            check("No project is open" in refused, f"no project, no scene: {refused}")
            log = ed.scratch.root / "editor.log"
            # With no project, editor_status remains available while the file sink drains.
            for _ in range(120):
                if log.exists() and "did not load" in log.read_text(errors="replace"):
                    break
                await ed.call("editor_status")
            else:
                fail("editor.log did not say the last project failed to load")
            await ed.call("editor_status")
    finally:
        shutil.rmtree(work, ignore_errors=True)


async def crash(ed: Editor) -> None:
    """kill -9 the editor (its pid from the project lock): no clean-up runs"""
    pid = lock_owner(ed.project)["pid"]
    os.kill(pid, signal.SIGKILL)
    ed.keep = True  # its scratch holds the project the next editor copies
    await ed.close()


async def make_backup(ed: Editor, scene: str, entity: str) -> None:
    await ed.call("open_scene", scene=scene)
    await ed.call("create_entity", name=entity, type="empty")
    backup = backup_of(ed.project, scene)
    metadata = backup.with_name(backup.name + ".json")
    # Auto Save publishes the sidecar atomically once the backup is complete.
    for _ in range(0, 4800, 4):
        if metadata.is_file() and backup.is_file():
            break
        await ed.call("wait", frames=4, console_limit=0)
    else:
        fail(f"no Auto Save backup of {scene}")
    sidecar = json.loads(metadata.read_text())
    check(sidecar["source"] == scene and sidecar["base_sha1"] and sidecar["pid"] == lock_owner(ed.project)["pid"], f"sidecar: {sidecar}")
    check(entity in backup.read_text(), "the backup holds the edit")
    # never the scene file itself
    check(entity not in (ed.project / scene).read_text(), "Auto Save does not write the scene")


async def has_entity(ed: Editor, scene: str, name: str) -> bool:
    found = await ed.call("find_entities", scene=scene, name=name)
    items = found.get("entities", found) if isinstance(found, dict) else found
    return bool(items)


async def discard_every_listed_backup(ed: Editor) -> None:
    """A script's and a prefab's copy, by the source or the backup path the list gives; one another running
    editor still works with stays."""
    folder = ed.project / ".jasperengine" / "backup"

    def leave(kind: str, source: str, name: str, pid: int) -> Path:
        file = ed.project / source
        file.parent.mkdir(parents=True, exist_ok=True)
        file.write_text("saved")
        backup = folder / kind / name
        backup.parent.mkdir(parents=True, exist_ok=True)
        backup.write_text("edited")
        backup.with_name(backup.name + ".json").write_text(json.dumps({
            "source": source, "base_sha1": hashlib.sha1(b"saved").hexdigest(), "pid": pid, "saved_at_epoch": int(time.time())}))
        return backup

    gone = 2147483000
    script = leave("code", "scripts/hero.txt", "scripts/hero.txt.backup", gone)
    other = leave("code", "scripts/other.txt", "scripts/other.txt.backup", os.getpid())
    prefab = leave("prefabs", "Bullet.prefab", "Bullet.prefab", gone)

    listed = {b["source"]: b for b in (await ed.call("list_scene_backups"))["backups"]}
    check(listed["scripts/hero.txt"]["kind"] == "code" and listed["Bullet.prefab"]["kind"] == "prefab", f"listed: {listed}")
    discarded = await ed.call("discard_scene_backup", scene="scripts/hero.txt")
    check(discarded["discarded"] and not script.exists(), f"by its source: {discarded}")
    check((ed.project / "scripts/hero.txt").read_text() == "saved", "the script itself stays")
    discarded = await ed.call("discard_scene_backup", scene=listed["Bullet.prefab"]["backup"])
    check(discarded["discarded"] and not prefab.exists(), f"by its backup path: {discarded}")
    await ed.check_error("discard_scene_backup", scene="scripts/other.txt", contains=f"pid {os.getpid()}")
    check(other.exists(), "another editor's copy stays")
    left = [b["source"] for b in (await ed.call("list_scene_backups"))["backups"]]
    check(left == ["scripts/other.txt"], f"left: {left}")


async def test_crash_recovery():
    os.environ["JE_AUTOSAVE_INTERVAL_TEST"] = "1"
    try:
        async with Editor(create=True, name="Recovery Test") as ed:
            await ed.call("create_scene", name="Level", path="Level.scene")
            await ed.call("save_scene", scene="Level")
            await make_backup(ed, "Level.scene", "Survivor")
            project = ed.project
            await crash(ed)

        async with Editor(project=project) as ed:
            check(backup_of(ed.project, "Level.scene").exists(), "the crash left the backup")
            opened = await ed.call("open_scene", scene="Level.scene")
            rec = opened["recovery"]
            check(rec["available"] and rec["status"] == "usable" and rec["applied"] == "keep", f"keep: {rec}")
            check(rec["autosaved_at"], "autosaved_at")
            check(not await has_entity(ed, "Level", "Survivor"), "kept: the saved file is open")
            check(backup_of(ed.project, "Level.scene").exists(), "kept: the backup stays")
            listed = await ed.call("list_scene_backups")
            check(any(b["source"] == "Level.scene" and b["status"] == "usable" for b in listed["backups"]), f"listed: {listed}")

            opened = await ed.call("open_scene", scene="Level.scene", recovery="restore")
            check(opened["recovery"]["applied"] == "restore", f"restore: {opened['recovery']}")
            check(await has_entity(ed, "Level", "Survivor"), "restored: the edit is back")
            check(opened["scene"]["modified"], "restored: modified")
            check(opened["scene"]["path"] == "Level.scene", "restored: the document keeps its path")

            await ed.call("save_scene", scene="Level")
            check(not backup_of(ed.project, "Level.scene").exists(), "save deletes the backup")
            check("Survivor" in (ed.project / "Level.scene").read_text(), "saved")

            # second crash, discarded this time
            await make_backup(ed, "Level.scene", "Doomed")
            project = ed.project
            await crash(ed)

        async with Editor(project=project) as ed:
            opened = await ed.call("open_scene", scene="Level.scene", recovery="discard")
            check(opened["recovery"]["available"] and opened["recovery"]["applied"] == "discard", f"discard: {opened['recovery']}")
            check(not await has_entity(ed, "Level", "Doomed"), "discarded: the saved state")
            check(await has_entity(ed, "Level", "Survivor"), "discarded: what was saved is there")
            check(not backup_of(ed.project, "Level.scene").exists(), "discarded: no backup")
            check(not opened["scene"]["modified"], "discarded: not modified")
            await discard_every_listed_backup(ed)
    finally:
        os.environ.pop("JE_AUTOSAVE_INTERVAL_TEST", None)


async def test_graphics_reset_keeps_unsaved_work():
    """The editor cannot draw after its graphics device is reset, so it closes: a scene changed a moment
    ago is in its Auto Save backup, its file is untouched, and the next start says why and restores it."""
    root = Path(tempfile.mkdtemp(prefix="jasper-reset-"))
    trigger = root / "reset"
    env = {"JASPER_TEST_GRAPHICS_RESET": str(trigger), "JASPERENGINE_CRASH_REPORT_DIR": str(root / "crashes")}
    try:
        ed = Editor(create=True, name="Reset Test", env=env, keep=True)
        await ed.__aenter__()
        try:
            await ed.call("create_scene", name="Level", path="Level.scene")
            await ed.call("save_scene", scene="Level")
            await ed.call("create_entity", name="Survivor", type="empty")
            project = ed.project
            saved = (project / "Level.scene").read_bytes()
            check(not backup_of(project, "Level.scene").exists(), "no Auto Save backup yet: its interval has not passed")
            trigger.touch()
            await asyncio.wait_for(ed._process.wait(), 120)
            trigger.unlink()
            check("Unsaved changes were backed up: Level.scene" in ed.stderr_text(), f"it says so: {ed.stderr_text()[-2000:]}")
        finally:
            await ed.close()
        check(backup_of(project, "Level.scene").exists(), "the edit is in the scene's backup")
        check((project / "Level.scene").read_bytes() == saved, "the scene's file is as it was saved")

        async with Editor(project=project, env=env) as ed:
            reports = await ed.call("get_crash_reports")
            check("the graphics device was reset" in (reports.get("notice") or {}).get("text", ""), f"the notice: {reports.get('notice')}")
            opened = await ed.call("open_scene", scene="Level.scene", recovery="restore")
            check(opened["recovery"]["applied"] == "restore", f"restore: {opened['recovery']}")
            check(await has_entity(ed, "Level", "Survivor"), "the edit is back")
    finally:
        shutil.rmtree(root, ignore_errors=True)


async def test_every_end_nobody_answered_keeps_unsaved_work():
    """No question was asked, so nobody chose to lose the edit made a moment before the end. In Play the
    backup is the scene as it was edited, not as the game has it."""
    for end in ("reset in Play", "SIGTERM", "client gone"):
        root = Path(tempfile.mkdtemp(prefix="jasper-end-"))
        trigger = root / "reset"
        ed = Editor(create=True, name="End Test", env={"JASPER_TEST_GRAPHICS_RESET": str(trigger)}, keep=True)
        await ed.__aenter__()
        try:
            # (never saved: Play runs it from memory and leaves it unsaved)
            await ed.call("create_scene", name="Draft")
            await ed.call("create_entity", scene="Draft", name="Survivor", type="empty")
            process, backups = ed._process, ed.project / ".jasperengine" / "backup"
            if end == "reset in Play":
                await ed.call("play", action="start", scene="Draft")
                trigger.touch()
            elif end == "SIGTERM":
                os.kill(process.pid, signal.SIGTERM)
            else:
                await ed.close()
            await asyncio.wait_for(process.wait(), 120)
        finally:
            await ed.close()
        found = [p for p in backups.rglob("*.scene") if "Survivor" in p.read_text()]
        check(len(found) == 1, f"{end}: the unsaved scene is in a backup: {found} {ed.stderr_text()[-1500:]}")
        shutil.rmtree(root, ignore_errors=True)


EDITOR = {"create": True, "name": "Degraded Save"}


async def test_mcp_degraded_save(ed: Editor):
    await ed.call("get_project_summary")  # the project is made after initialize
    for name in ("dropped.scene", "future.scene"):
        shutil.copy(FIXTURES / name, ed.project / name)
    shutil.copy(FIXTURES / "dropped.scene", ed.project / "dropped2.scene")

    opened = await ed.call("open_scene", scene="dropped.scene")
    # Resolve imports the copied scene now if the file watcher has not reached it yet.
    await ed.call("resolve_asset", asset="dropped.scene")
    await ed.written_guid(ed.project / "dropped.scene")
    original = (ed.project / "dropped.scene").read_bytes()
    lines = original.decode().splitlines(True)
    check(lines[0].startswith("guid: ") and "".join(lines[1:]).encode() == (FIXTURES / "dropped.scene").read_bytes(),
          f"the scene has its S04 identity and is otherwise the copied file: {lines[:3]}")
    report = opened["load_report"]
    check(report["dropped"] == 2 and not report["newer_format"], f"load_report: {report}")
    check(opened["scene"]["degraded"]["dropped"] == 2, f"degraded: {opened['scene']['degraded']}")

    refused = await ed.call_raw("save_scene", {"scene": "dropped.scene"})
    check(refused.is_error, "save_scene refuses a degraded scene")
    data = refused.structured or {}
    check(data.get("code") == "degraded_document", f"code: {data}")
    check(len(data.get("dropped", [])) == 2, f"two dropped issues: {data}")
    kinds = sorted(i["kind"] for i in data["dropped"])
    check(kinds == ["unknown_entity_type", "unknown_field"], f"kinds: {kinds}")
    check("allow_data_loss=true" in data.get("hint", ""), "the hint")
    check((ed.project / "dropped.scene").read_bytes() == original, "nothing written")

    full = await ed.call("get_load_report", scene="dropped.scene")
    check(full["dropped"] == 2, f"get_load_report: {full}")
    nested = [i for i in full["issues"] if i["kind"] == "unknown_field"]
    check(nested and nested[0]["field"] == "submeshes[0].glint" and nested[0]["component"] == "mesh" and nested[0]["line"] > 0,
          f"the nested key: {nested}")
    check(any(i["kind"] == "unknown_entity_type" and i.get("value") == "Hologram" for i in full["issues"]), "the entity type")

    saved = await ed.call("save_scene", scene="dropped.scene", allow_data_loss=True)
    check(saved["degraded"]["dropped"] == 0, f"after Save Anyway: {saved['degraded']}")
    text = (ed.project / "dropped.scene").read_text()
    check("Hologram" not in text and "glint" not in text and text.startswith("formatVersion: 14"), "written without them")

    # Save All: the clean scenes are written (unknown data kept), the degraded one refused
    await ed.call("open_scene", scene="future.scene")
    await ed.call("create_entity", scene="future.scene", name="Added", type="empty")
    await ed.call("open_scene", scene="dropped2.scene")
    await ed.call("create_entity", scene="dropped2.scene", name="Added", type="empty")
    all_saved = await ed.call_raw("save_scene", {"all": True})
    check(all_saved.is_error, "all=true fails when one is refused")
    result = all_saved.structured or {}
    check(result.get("code") == "degraded_document", f"all: {result}")
    check([r["document"] for r in result["refused"]] == ["dropped2.scene"], f"refused: {result['refused']}")
    check(any(s["name"] == "Future" for s in result["saved"]), f"saved: {result['saved']}")
    future = (ed.project / "future.scene").read_text()
    for kept in ("jumpable:", "areaSize:", "type: spots", "position: [a, b]", "stance: crouched", "lighting2:", "Added"):
        check(kept in future, f"future.scene keeps {kept!r}:\n{future[:3000]}")

    # save_project's allow_data_loss accepts every loss at once: its refusal for dropped2.scene also names what
    # another program changed in the files it did not get to
    await ed.call("create_scene", name="Later", path="Later.scene")
    await ed.call("create_entity", scene="Later.scene", name="Added", type="empty")
    theirs = {}
    for name in ("Later.scene", "project.yaml"):
        theirs[name] = (ed.project / name).read_text() + "# theirs\n"
        (ed.project / name).write_text(theirs[name])
    refused = await ed.call_raw("save_project", {})
    check(refused.is_error and (refused.structured or {}).get("document") == "dropped2.scene", f"refused: {refused.text[:400]}")
    for name, text in theirs.items():
        check(f"{name} was not written: another program changed" in refused.text, f"{name} is named: {refused.text}")
        check((ed.project / name).read_text() == text, f"{name} is as the other program left it")

    # no modal is waiting: the editor answers at once
    await ed.call("get_project_summary")
