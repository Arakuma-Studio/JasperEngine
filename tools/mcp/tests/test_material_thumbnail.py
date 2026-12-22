"""A material's thumbnail is never cached from a stand-in (BF23 F16): one that never finishes loading
gets no thumbnail file after the waits run out, is not asked again until it changes, and gets its
thumbnail once it changes and loads. JASPER_TEST_MATERIAL_THUMBNAIL_STUCK holds the load: a texture
that fails to load is not pending, so a project cannot ask for this state itself.

A material's thumbnail waits for the uploads its preview queued (#1438): with a 1 MB upload budget a
frame makes one of the sphere's two 1024 px maps and leaves the other for the next frames, and the
sphere drawn meanwhile had a stand-in for it; that picture was saved as the thumbnail, and the sphere's
next material could free what the waiting upload reads.
"""

from __future__ import annotations

import pngdiff
from harness import Editor

CI = True

MATERIAL = "assets/materials/Never.material"
FIRST = """name: materials/Never.material
baseColorFactor: [1, 1, 1, 1]
"""
CHANGED = """name: materials/Never.material
baseColorFactor: [1, 0, 0, 1]
"""


async def test_never_loading_material_gets_no_thumbnail():
    async with Editor(create=True, name="Material Thumbnail CI", env={"JASPER_TEST_MATERIAL_THUMBNAIL_STUCK": "stuck.marker"}) as ed:
        thumbs = ed.project / ".jasperengine" / "thumbs"
        marker = ed.project / "stuck.marker"

        def thumb_files() -> set[str]:
            return {p.name for p in thumbs.glob("*")} if thumbs.exists() else set()

        async def give_ups() -> list:
            return (await ed.call("read_console", contains="No thumbnail for material", limit=5))["entries"]

        await ed.call("create_scene", name="Thumbs", type="2D", path="scenes/Thumbs")
        marker.write_text("held\n")
        await ed.call("write_file", path=MATERIAL, content=FIRST)
        baseline = thumb_files()
        first = await ed.call_raw("view_asset", {"path": MATERIAL})
        ed.check(first.is_error, f"no thumbnail while held: {first.text[:200]}")
        # The renderer gives up after 600 draw passes. Let it run even when the
        # view_asset wait ends sooner, and stop at its warning.
        first_frame = (await ed.call("get_render_stats"))["frame"]
        while not thumb_files() - baseline:
            event = await ed.call("wait_for_log", since=0, contains="No thumbnail for material")
            if event.get("entries") or (await ed.call("get_render_stats"))["frame"] - first_frame >= 1200:
                break
        ed.check_eq(sorted(thumb_files() - baseline), [], "the stand-in is not written as the thumbnail")
        ed.check(await give_ups(), "the editor says why there is none")

        # the same file is not asked again
        again = await ed.call_raw("view_asset", {"path": MATERIAL})
        ed.check(again.is_error, f"still none: {again.text[:200]}")
        ed.check_eq(sorted(thumb_files() - baseline), [], "still no thumbnail")
        ed.check_eq(len(await give_ups()), 1, "given up once")

        # a change asks again
        marker.unlink()
        await ed.call("write_file", path=MATERIAL, content=CHANGED)
        fixed = await ed.call_raw("view_asset", {"path": MATERIAL})
        ed.check(not fixed.is_error and fixed.images, f"the changed material's thumbnail: {fixed.text[:200]}")
        ed.check(thumb_files() - baseline, "its file is written")


BOTH = "assets/materials/Both.material"
BOTH_TEXT = """name: materials/Both.material
baseColorFactor: [1, 1, 1, 1]
emissiveFactor: [1, 1, 1]
baseColorTexture:
  textureType: 2D
  source: path
  path: assets/textures/red.png
emissiveTexture:
  textureType: 2D
  source: path
  path: assets/textures/green.png
"""


async def test_a_thumbnail_waits_for_the_uploads_its_preview_queued():
    async with Editor(create=True, name="Material Thumbnail Uploads") as ed:
        size = 1024
        for name, rgb in (("red", (255, 0, 0)), ("green", (0, 255, 0))):
            path = ed.project / "assets" / "textures" / f"{name}.png"
            path.parent.mkdir(parents=True, exist_ok=True)
            path.write_bytes(pngdiff.encode(size, size, bytes(rgb + (255,)) * (size * size)))
        await ed.call("create_scene", name="Thumbs", type="2D", path="scenes/Thumbs")
        await ed.call("set_project_settings", values={"graphics.upload_budget_mb.desktop": 1})
        ed.check_eq((await ed.call("get_device_info"))["upload_budget_mb"], 1.0, "a frame uploads 1 MB, then waits")
        await ed.call("write_file", path=BOTH, content=BOTH_TEXT)
        shot = await ed.call_raw("view_asset", {"path": BOTH}, timeout=120)
        ed.check(not shot.is_error and shot.images, f"the thumbnail: {shot.text[:200]}")
        width, height, rgba = pngdiff.decode(shot.images[0][0])
        # the red map lit, plus the green emission: yellow where both are drawn; one map's stand-in
        # leaves it red, or white with green
        both = sum(1 for i in range(0, len(rgba), 4)
                   if rgba[i] > 120 and rgba[i + 1] > 120 and rgba[i + 2] < 100 and rgba[i + 3] > 0)
        ed.check(both > width * height // 50, f"the thumbnail shows both maps ({both} of {width * height} pixels)")
