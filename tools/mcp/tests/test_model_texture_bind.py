"""A model's images reach its meshes whatever else loads the same file meanwhile (BF15).

The Project window makes a thumbnail of a model file that appears or changes (the file watcher's
event): a preview of the model at 256 px, loaded on the thumbnail strand and drawn and freed on
the main thread, while a scene may be loading the same file. The preview keyed the model's
embedded images as the scene's model does, so it shared the scene's pooled pixels (its own GPU
upload freed them), replaced the generator that makes them again with one bound to the preview's
model (gone with the preview), and its teardown let the GPU texture go. A mesh of the scene
that made its GPU texture after that found no pixels and no way to make them: it drew the
stand-in, white, for good, and nothing bound the image later. test_khronos_models met it in
about 2% of its runs under load: SpecularTest's label plates white, 5.25% of the pixels off the
golden.

JASPER_MESH_LOAD_HOLD_FILE holds the first load of the scene's meshes (of a model loaded in the
background) while that file exists, so the preview comes between the scene's model load and its
meshes' binding every time.

The preview's own GPU objects are queued on the thumbnail strand and committed when its load scope
ends, and a frame may draw the preview before that: the main thread freed the preview (its pixels)
while their uploads still waited, and the next frame's upload read the freed pixels (SIGSEGV in
sg_init_image, nightly 50961662537, test_meshes.py). JASPER_TEST_THUMBNAIL_COMMIT_HOLD_FILE holds
the strand there while that file exists.
"""

from __future__ import annotations

import asyncio
import math
import shutil
import sys
import tempfile
import uuid
from pathlib import Path

import pngdiff
from harness import Editor

sys.path.insert(0, str(Path(__file__).parent))
from test_materials_pbr import (GOLDEN_DIR, GOLDEN_SIZE, all_ready, camera_at, model_meshes,  # noqa: E402
                                framing, model_file, new_scene, shot, studio_sky, sun)
from test_meshes import write_checker_png, write_checker_quad  # noqa: E402

CI = True
HOLD = Path(tempfile.gettempdir()) / f"jasper-mesh-hold-{uuid.uuid4().hex}"
COMMIT_HOLD = Path(tempfile.gettempdir()) / f"jasper-thumbnail-commit-hold-{uuid.uuid4().hex}"
EDITOR = {"create": True, "name": "Model Texture Bind",
          "env": {"JASPER_MESH_LOAD_HOLD_FILE": str(HOLD), "JASPER_TEST_THUMBNAIL_COMMIT_HOLD_FILE": str(COMMIT_HOLD)}}
TIMEOUT = 1800
MODEL = "SpecularTest"
# another model, whose thumbnail runs the thumbnail strand's render queue again: the cleanups a
# preview queued there (the release of the pixels its GPU upload took) run with the next batch
OTHER = "MetalRoughSpheresNoTextures"


def thumbnails(ed: Editor) -> list:
    folder = ed.project / ".jasperengine" / "thumbs"
    return sorted(folder.glob("*.thumb.png")) if folder.is_dir() else []


async def make_thumbnail(ed: Editor, path: str) -> None:
    """The Project window's thumbnail of the model, made now: view_asset makes a missing one and
    answers with it once it is there (each call waits up to 15 s); its preview was loaded, drawn
    and freed (on the main thread, right after its draw) by then"""
    for _ in range(40):
        r = await ed.call_raw("view_asset", {"path": path}, timeout=300)
        if not r.is_error or "was not ready" not in r.text:
            break
    ed.check(not r.is_error and r.images, f"the thumbnail of {path} was made: {r.text[:300]}")


async def test_a_preview_of_the_model_leaves_the_scene_its_images(ed: Editor):
    ed.require_tools("create_scene", "create_entity", "view_asset", "screenshot", "get_material_variant")
    HOLD.unlink(missing_ok=True)
    source = model_file(MODEL)
    position, target = framing(source)
    await new_scene(ed, f"Khronos{MODEL}")
    await ed.console_since("last", limit=1000)  # (moves the cursor past what came before)
    await studio_sky(ed)
    await ed.call("set_properties", entity=await sun(ed), values={"light": {"direction": [-0.35, -0.45, -1], "intensity": 3.0}})

    # the model in the project, and the thumbnail its file event asks for made before the scene
    # loads it (only the preview below comes between the scene's load and its binding)
    shutil.copytree(source.parent, ed.project / "models" / MODEL, dirs_exist_ok=True)
    rel = f"models/{MODEL}/{source.name}"
    other = model_file(OTHER)
    shutil.copytree(other.parent, ed.project / "models" / OTHER, dirs_exist_ok=True)
    other_rel = f"models/{OTHER}/{other.name}"
    await ed.call("sync_files")
    await make_thumbnail(ed, rel)
    await make_thumbnail(ed, other_rel)

    HOLD.write_text("held")
    try:
        made = await ed.call("create_entity", name=MODEL, type="model", model=rel)
        distance = math.dist(position, target)
        await camera_at(ed, position, target, nearClip=distance * 0.01, farClip=distance * 20)
        # The model has loaded, but no part has bound its images yet.
        meshes = await model_meshes(ed, made["entity_id"])
        ed.check(len(meshes) >= 2, f"the model's meshes: {meshes}")
        states = {eid: (await ed.call("get_material_variant", entity=eid, submesh=0))["state"] for eid in meshes}
        ed.check(states and not any(s["loaded"] for s in states.values()),
                 f"the scene's meshes wait for the hold: {list(states.values())[:3]}")

        # a thumbnail of the same file now (the file watcher asks for one when the file changes),
        # then another one, which runs the cleanups the first queued (its upload's pixel release)
        for old in thumbnails(ed):
            old.unlink()
        await make_thumbnail(ed, rel)
        await make_thumbnail(ed, other_rel)
    finally:
        HOLD.unlink(missing_ok=True)

    await all_ready(ed, meshes)
    img = await shot(ed)
    small = pngdiff.downscale(img, *GOLDEN_SIZE)
    golden = GOLDEN_DIR / f"{MODEL}.png"
    ok, fraction, diff = pngdiff.compare(small, pngdiff.load(golden))
    if not ok:
        (ed.scratch.root / f"{MODEL}.actual.png").write_bytes(pngdiff.encode(small))
        (ed.scratch.root / f"{MODEL}.diff.png").write_bytes(diff or b"")
        ed.keep = True
    ed.check(ok, f"{MODEL} after a preview of its file: {fraction * 100:.2f}% of the pixels differ from {golden} "
                 f"(white label plates: the scene's mesh bound a stand-in for its base colour)")
    errors = [line for line in await ed.console_since("last", limit=1000) if line.get("level") == "error"]
    ed.check(not errors, f"errors: {errors[:3]}")


async def test_a_many_node_models_thumbnail_is_drawn_with_no_error(ed: Editor):
    """Off the main thread a model's nodes bake into one mesh, and these models' nodes are over what
    a build without the editor gives one mesh (ModelCapacityGpuTest). The editor's arrays grow: the
    thumbnail shows the model, and the Console has no error of it. With the Game view in front of the
    stopped scene too (a view of its own draws the frames then, which saved no thumbnail)."""
    await new_scene(ed, "ManyNodeThumbnails")
    await shot(ed, frames=2)  # (the Game view in front)
    await ed.console_since("last", limit=1000)  # (moves the cursor past what came before)
    for name in ("AnisotropyRotationTest", "AnisotropyStrengthTest"):
        source = model_file(name)
        shutil.copytree(source.parent, ed.project / "models" / name, dirs_exist_ok=True)
        await ed.call("sync_files")
        rel = f"models/{name}/{source.name}"
        await make_thumbnail(ed, rel)
        r = await ed.call_raw("view_asset", {"path": rel}, timeout=300)
        ed.check(not r.is_error and r.images, f"the thumbnail of {name}: {r.text[:300]}")
        ed.check(not pngdiff.flat(pngdiff.decode(r.images[0][0])), f"the thumbnail of {name} shows the model")
    errors = [line for line in await ed.console_since("last", limit=1000) if line.get("level") == "error"]
    ed.check(not errors, f"errors: {errors[:3]}")


async def test_a_thumbnail_frees_its_preview_after_the_uploads_it_queued(ed: Editor):
    """A model with a texture, its thumbnail's strand held with the preview's GPU objects queued and not
    committed, over frames that may draw the preview: the model's thumbnail is not written (its preview,
    which the uploads read, is not freed). Released: the thumbnail comes, and the frames after it make
    the uploads, on pixels that are still there."""
    ed.require_tools("view_asset", "wait")
    rel = "models/held/textured.gltf"
    write_checker_png(ed.project / "models" / "held" / "checker.png")
    write_checker_quad(ed.project / rel, albedo="checker.png")
    await ed.console_since("last", limit=1000)  # (moves the cursor past what came before)
    armed = Path(f"{COMMIT_HOLD}.armed")
    COMMIT_HOLD.write_text("held")
    armed.write_text("armed")
    asked = None
    try:
        # answers with the model's own thumbnail once it is written, else "not ready" after 15 s
        asked = asyncio.create_task(ed.call_raw("view_asset", {"path": rel}, timeout=300))
        for _ in range(600):
            if not armed.exists():
                break
            await ed.call("wait", frames=1)
        ed.check(not armed.exists(), "the thumbnail strand reached the end of the preview's load scope")
        # held until view_asset answers: with the thumbnail if the main thread freed the preview
        # meanwhile, else "not ready" once its 15 s wait ends (the frame cap only guards a hang)
        for _ in range(3000):
            if asked.done():
                break
            await ed.call("wait", frames=1)
        ed.check(asked.done(), "view_asset answered while the strand was held")
        early = asked.result()
    finally:
        COMMIT_HOLD.unlink(missing_ok=True)
        armed.unlink(missing_ok=True)
        if asked:
            await asked
    # (released: the frames that make the uploads come before the verdict on the hold, so a read of
    # freed pixels shows as itself, under AddressSanitizer or a heap check)
    await make_thumbnail(ed, rel)
    await ed.call("wait", frames=10)
    ed.check(early.is_error and "was not ready" in early.text,
             f"no thumbnail of {rel} while its preview's uploads waited uncommitted (its scene would have been freed): "
             f"{early.text[:300]}")
    errors = [line for line in await ed.console_since("last", limit=1000) if line.get("level") == "error"]
    ed.check(not errors, f"errors: {errors[:3]}")


async def test_a_project_switch_runs_the_queue_a_thumbnail_commit_waits_for(ed: Editor):
    """#1437: a model thumbnail's strand held in its load scope until a project switch cancels the
    thumbnail work, then committing twice (as a step whose warmup committed a batch first): the second
    commit waits for the main thread to run the first, while the switch waited for the strand without
    running the render queue, and neither moved. The switch runs the queue while it waits, and ends.
    (Last in the file: the editor is in another project after it.)"""
    ed.require_tools("view_asset", "create_project", "wait")
    rel = "models/switch/textured.gltf"
    write_checker_png(ed.project / "models" / "switch" / "checker.png")
    write_checker_quad(ed.project / rel, albedo="checker.png")
    armed = Path(f"{COMMIT_HOLD}.armed")
    until_cancel = Path(f"{COMMIT_HOLD}.cancel")
    COMMIT_HOLD.write_text("held")
    armed.write_text("armed")
    until_cancel.write_text("cancel")
    try:
        asked = asyncio.create_task(ed.call_raw("view_asset", {"path": rel}, timeout=300))
        for _ in range(600):
            if not armed.exists():
                break
            await ed.call("wait", frames=1)
        ed.check(not armed.exists(), "the thumbnail strand reached the end of the preview's load scope")
        other = ed.scratch.root / "switched-project"
        # (bounded: without the fix the editor never answers, and the call times out)
        switched = await ed.call_raw("create_project", {"path": str(other), "unsaved": "discard", "timeout_seconds": 60},
                                     timeout=120)
    finally:
        COMMIT_HOLD.unlink(missing_ok=True)
        armed.unlink(missing_ok=True)
        until_cancel.unlink(missing_ok=True)
    ed.check(not switched.is_error, f"the project switch ended: {switched.text[:300]}")
    await asked
    await ed.call("wait", frames=5)
