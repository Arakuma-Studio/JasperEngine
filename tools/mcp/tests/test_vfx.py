# (c) Eduardo Doria and contributors
# SPDX-License-Identifier: MIT

"""Visual Effects, the agent side (docs/specs/VFX-visual-effects.md R90-R99; AC25, AC27-AC30, AC43): the vfx group's
list_vfx_library, get_vfx, edit_vfx, preview_vfx and bake_vfx, and read_file / write_file on a .vfx.

- the group (AC27): hidden by default, listed once tool_groups enables it;
- the library: counts per kind, an item's ready op, a sheet that renders the same bytes twice (AC29);
- create from a starter, get_vfx's shape and layer_fields;
- refusals (AC27): a misspelled field names the nearest one and leaves the file as it was; a stale expect_rev; a dry
  run writes nothing;
- undo (AC28): one edit_vfx call is one undo step, and undo puts every file it wrote back byte for byte, the .titleart
  a Lettering layer made from text included;
- preview (AC29, AC30): the same request gives the same filmstrip bytes; invisible fails on an empty effect and
  one_shot_end on a layer that outlives the clip; a preview (try and compare included) leaves the scene, the files
  and the undo histories as they were, also with mode scene, a look, and the effect's preview.look (AC23, AC30);
- video_not_exact (AC58) warns for a video Media card on the web, and only there;
- bake (AC25): without output nothing is written; output baked writes the sheet and its index as one undo step that
  undo removes, and an edit of the effect afterwards makes stale_bake warn;
- outside edits (AC43): a .vfx written on disk shows in external_changes and get_vfx reads the new text.

Runs in one new empty project; tests run in order and share the editor.
"""

from __future__ import annotations

import json
import shutil
import time
from pathlib import Path

import harness
from harness import Editor

CI = True
EDITOR = {"create": True, "name": "Visual Effects CI"}
TIMEOUT = 1200

TOOLS = ("list_vfx_library", "get_vfx", "edit_vfx", "preview_vfx", "bake_vfx")
SLASH = "assets/fx/slash.vfx"
STARTER = "slash/moon_arc_cut"

S: dict = {}


async def setup(ed: Editor) -> dict:
    if S.get("ed") is ed:
        return S
    S.clear()
    S["ed"] = ed
    ed.require_tools("tool_groups", *TOOLS)
    await ed.call("tool_groups", enable=["vfx"])
    made = await ed.call("create_scene", name="VfxStage", type="3D", path="scenes/VfxStage")
    S["scene"] = made["scene"]["id"]
    await ed.call("select_scene", scene=S["scene"])
    if not (ed.project / SLASH).exists():
        await ed.call("edit_vfx", path=SLASH, create={"from": STARTER})
    return S


def file_bytes(ed: Editor, rel: str) -> bytes:
    return (ed.project / rel).read_bytes()


def check_of(result: dict, check_id: str) -> dict:
    for check in result["checks"]:
        if check["id"] == check_id:
            return check
    raise harness.TestFailure(f"no check {check_id} in {[c['id'] for c in result['checks']]}")


async def steps(ed: Editor, scope: str = "project") -> int:
    return len((await ed.call("get_undo_history", scope=scope, limit=500))["entries"])


async def first_layer(ed: Editor, rel: str, kind: str) -> dict:
    doc = await ed.call("get_vfx", path=rel)
    for layer in doc["layers"]:
        if layer["type"] == kind:
            return layer
    raise harness.TestFailure(f"{rel} has no {kind} layer: {[l['type'] for l in doc['layers']]}")


async def test_group(ed: Editor):
    """Hidden by default, listed once the vfx group is enabled (AC27)."""
    ed.require_tools("tool_groups", *TOOLS)
    await ed.call("tool_groups", disable=["vfx"])
    default = {t.name for t in await ed.tools(groups=None)}
    ed.check(not default & set(TOOLS), f"hidden by default: {sorted(default & set(TOOLS))}")
    await ed.call("tool_groups", enable=["vfx"])
    listed = {t.name for t in await ed.tools(groups=None)}
    ed.check(set(TOOLS) <= listed, f"listed once enabled: {sorted(set(TOOLS) - listed)}")


async def test_library_counts_item_and_sheet(ed: Editor):
    await setup(ed)
    counts = (await ed.call("list_vfx_library"))["counts"]
    for kind, n in {"starters": 26, "layer_presets": 25, "surface_styles": 10, "color_schemes": 10, "gradients": 12,
                    "looks": 16, "layer_types": 8, "path_templates": 7, "lettering_templates": 6}.items():
        ed.check_eq(counts.get(kind), n, f"{kind}")
    item = await ed.call("list_vfx_library", kind="starters", id=STARTER)
    ed.check_eq(item["use"], {"op": "use", "starter": STARTER}, "a ready use op")
    ed.check_eq(item["create"], {"from": STARTER})
    ed.check(item["values"]["layers"], f"the starter's layers: {item['values']}")
    rows = (await ed.call("list_vfx_library", kind="layer_presets", query="shockwave"))["rows"]
    ed.check_in("shockwave", [r["id"] for r in rows])
    ed.check_eq(next(r for r in rows if r["id"] == "shockwave")["use"], {"op": "add_layer", "preset": "shockwave"})
    err = await ed.check_error("list_vfx_library", kind="starters", id="slash/moon_arc_cutt")
    ed.check_in("moon_arc_cut", err, "the nearest id")

    # a sheet: numbered rows, the same bytes twice (AC29)
    args = {"kind": "starters", "sheet": {"ids": [STARTER, "slash/crimson_flurry"]}}
    first = await ed.call_raw("list_vfx_library", args)
    second = await ed.call_raw("list_vfx_library", args)
    ed.check(not first.is_error and first.images, f"sheet: {first.text[:400]}")
    ed.check_eq([r["n"] for r in first.value["sheet"]], [1, 2])
    ed.check(first.images[0][0] == second.images[0][0], "the same sheet gives the same bytes")


async def test_create_from_starter_and_get(ed: Editor):
    await setup(ed)
    text = (ed.project / SLASH).read_text()
    ed.check('"library"' not in text, "New From Starter drops the library member")
    ed.check_in(STARTER, text, "and records the starter")
    doc = await ed.call("get_vfx", path=SLASH)
    for key in ("rev", "duration", "loop", "seed", "markers", "paths", "gradients", "exposed", "layers", "timing", "problems"):
        ed.check_in(key, doc, "get_vfx")
    ed.check(doc["layers"], "the starter's layers")
    for layer in doc["layers"]:
        for key in ("id", "name", "type", "start", "duration", "enabled"):
            ed.check_in(key, layer, f"layer {layer.get('id')}")
    ed.check_eq(len(doc["timing"]["rows"]), len(doc["layers"]), "a timing row per layer")
    full = await ed.call("get_vfx", path=SLASH, detail="full")
    ed.check("fields" in full["layers"][0], "detail full: every field")

    fields = await ed.call("get_vfx", layer_fields="ribbon")
    by_key = {f["key"]: f for f in fields["layer_fields"]["fields"]}
    ed.check_in("width", by_key, "Ribbon's Width")
    ed.check("default" in by_key["width"] and by_key["width"]["group"], f"width: {by_key['width']}")
    ed.check(fields["layer_fields"]["placement"], "a Ribbon takes a placement")


async def test_misspelled_field_refused(ed: Editor):
    """AC27. Red control: with applyOps accepting an unknown key (VfxOps' unknown_field refusal removed), the call
    succeeds and the file changes, and this test fails at check_error."""
    await setup(ed)
    ribbon = await first_layer(ed, SLASH, "ribbon")
    before = file_bytes(ed, SLASH)
    r = await ed.call_raw("edit_vfx", {"path": SLASH, "ops": [{"op": "set", "layer": ribbon["id"], "values": {"widht": 1.2}}]})
    ed.check(r.is_error, f"a misspelled field is refused: {r.text[:300]}")
    ed.check_eq(((r.structured or {}).get("error") or {}).get("nearest"), "width", f"the nearest field: {r.text[:300]}")
    ed.check_in("widht", r.text, "the error names what was given")
    ed.check(r.text.rstrip().endswith("Nothing was applied."), r.text[:300])
    ed.check(file_bytes(ed, SLASH) == before, "the file is unchanged")


async def test_stale_expect_rev_and_dry_run(ed: Editor):
    await setup(ed)
    ribbon = await first_layer(ed, SLASH, "ribbon")
    rev = (await ed.call("get_vfx", path=SLASH))["rev"]
    before = file_bytes(ed, SLASH)
    err = await ed.check_error("edit_vfx", path=SLASH, expect_rev=rev + 7,
                               ops=[{"op": "retime", "layer": ribbon["id"], "duration": 0.5}])
    ed.check_in("get_vfx", err, "read again")
    ed.check_in("Nothing was applied.", err)
    ed.check(file_bytes(ed, SLASH) == before, "a stale rev writes nothing")
    steps_before = await steps(ed)
    dry = await ed.call("edit_vfx", path=SLASH, expect_rev=rev, dry_run=True,
                        ops=[{"op": "retime", "layer": ribbon["id"], "duration": 0.5}])
    ed.check_eq(dry.get("dry_run"), True)
    ed.check_eq(dry["changed"], True, "the edit would change it")
    ed.check(file_bytes(ed, SLASH) == before, "a dry run writes nothing")
    ed.check_eq(await steps(ed), steps_before, "and makes no undo step")
    ed.check_eq((await ed.call("get_vfx", path=SLASH))["rev"], rev)


async def test_one_step_and_undo_restores_bytes(ed: Editor):
    """AC28: one call, one step; undo restores the .vfx byte for byte and removes the .titleart it made."""
    await setup(ed)
    ribbon = await first_layer(ed, SLASH, "ribbon")
    before = file_bytes(ed, SLASH)
    steps_before = await steps(ed)
    done = await ed.call("edit_vfx", path=SLASH, ops=[
        {"op": "set", "layer": ribbon["id"], "values": {"width": 1.3}},
        {"op": "add_layer", "type": "lettering", "text": "BAM", "template": "sfx/impact"}])
    ed.check_eq(done["changed"], True)
    ed.check_eq(await steps(ed), steps_before + 1, "one undo step")
    titles = done.get("titles") or []
    ed.check_eq(len(titles), 1, f"a title for the Lettering layer: {done}")
    title = titles[0]["path"]
    ed.check((ed.project / title).exists(), f"{title} written in the same step")
    ed.check(file_bytes(ed, SLASH) != before, "the effect changed")
    await ed.call("undo", scope="project")
    ed.check(file_bytes(ed, SLASH) == before, "undo restores the .vfx byte for byte")
    ed.check(not (ed.project / title).exists(), "undo removes the .titleart it created")
    ed.check_eq(await steps(ed), steps_before)


async def test_preview_repeats_and_changes_nothing(ed: Editor):
    """AC29: the same bytes twice. AC30: the scene, the files and the undo histories stay as they were."""
    s = await setup(ed)
    tree = await ed.call("get_scene_tree", scene=s["scene"])
    project_steps, timeline_steps = await steps(ed), await steps(ed, "timeline")
    before = file_bytes(ed, SLASH)
    args = {"path": SLASH, "frames": 3}
    first = await ed.call_raw("preview_vfx", args)
    second = await ed.call_raw("preview_vfx", args)
    ed.check(not first.is_error and first.images, f"preview: {first.text[:400]}")
    ed.check(first.images[0][0] == second.images[0][0], "the same request gives the same filmstrip bytes")
    ed.check_eq(first.value["state_hash"], second.value["state_hash"])
    ed.check_eq(len(first.value["image"]["cells"]) >= 3, True, "a cell per time")
    ed.check("estimate" in first.text, "cost is labelled an estimate (R97)")
    report = await ed.call("preview_vfx", path=SLASH, frames=0)
    ed.check_eq(report["frames"], 0, "frames 0: the report alone")

    tried = await ed.call_raw("preview_vfx", {"path": SLASH, "frames": 2,
                                              "try": [[{"op": "apply_color_scheme", "scheme": "frost"}],
                                                      {"label": "seed 7", "ops": [{"op": "randomize", "seed": 7}]}]})
    ed.check(not tried.is_error and tried.images, f"try: {tried.text[:400]}")
    ed.check_eq([r["label"] for r in tried.value["variants"]], ["now", "try 1", "seed 7"])
    rev = (await ed.call("get_vfx", path=SLASH))["rev"]
    compared = await ed.call_raw("preview_vfx", {"path": SLASH, "frames": 2, "compare": f"rev:{rev}"})
    ed.check(not compared.is_error, f"compare: {compared.text[:400]}")
    ed.check_eq(compared.value["compare"]["against"], f"rev:{rev}")

    ed.check(file_bytes(ed, SLASH) == before, "the effect's file is unchanged")
    ed.check_eq(await steps(ed), project_steps, "the project history is unchanged")
    ed.check_eq(await steps(ed, "timeline"), timeline_steps, "the undo timeline is unchanged")
    ed.check_eq(await ed.call("get_scene_tree", scene=s["scene"]), tree, "the scene is unchanged")


async def test_checks_invisible_and_one_shot_end(ed: Editor):
    """AC29: invisible fails on an empty effect; one_shot_end on a layer that outlives the clip."""
    await setup(ed)
    await ed.call("edit_vfx", path="assets/fx/empty.vfx", create=True)
    empty = await ed.call("preview_vfx", path="assets/fx/empty.vfx", frames=0)
    ed.check_eq(check_of(empty, "invisible")["status"], "FAIL", "an effect with no layer draws nothing")
    ed.check_eq(empty["verdict"], "FAIL")
    failed = await ed.call_raw("preview_vfx", {"path": "assets/fx/empty.vfx", "frames": 0, "fail_on": "fail"})
    ed.check(failed.is_error, "fail_on fail makes a FAIL an error result")

    await ed.call("edit_vfx", path="assets/fx/long.vfx", create=True, ops=[
        {"op": "add_layer", "type": "mesh", "name": "Ring"},
        {"op": "retime", "layer": "Ring", "start": 1.5, "duration": 1.0}])
    long = await ed.call("preview_vfx", path="assets/fx/long.vfx", frames=0)
    row = check_of(long, "one_shot_end")
    ed.check_eq(row["status"], "FAIL", f"the Ring ends at 2.5 s of a 2 s clip: {row}")
    ed.check(any(f["check"] == "one_shot_end" for f in long["fixes"]), f"a ready fix: {long['fixes']}")
    fix = next(f for f in long["fixes"] if f["check"] == "one_shot_end")
    await ed.call("edit_vfx", path="assets/fx/long.vfx", ops=[fix["op"]])
    again = await ed.call("preview_vfx", path="assets/fx/long.vfx", frames=0)
    ed.check_eq(check_of(again, "one_shot_end")["status"], "PASS", "the fix op fixes it")


async def test_bake(ed: Editor):
    """AC25: no output writes nothing; baked is one undo step that undo removes; an edit afterwards makes it stale."""
    await setup(ed)
    folder = ed.project / "assets/fx"
    listing = sorted(p.name for p in folder.iterdir())
    shown = await ed.call_raw("bake_vfx", {"path": SLASH, "frames": 4, "cell": 64})
    ed.check(not shown.is_error and shown.images, f"bake preview: {shown.text[:400]}")
    ed.check_eq(sorted(p.name for p in folder.iterdir()), listing, "without output nothing is written")
    ed.check("size" in shown.value, "sizes against the platform budgets")

    steps_before = await steps(ed)
    baked = await ed.call("bake_vfx", path=SLASH, output="baked", frames=4, cell=64)
    written = baked["written"]
    ed.check_eq(sorted(Path(w).name for w in written), ["slash.vfxbake.json", "slash.vfxbake.png"])
    ed.check_eq(await steps(ed), steps_before + 1, "one undo step")
    for w in written:
        ed.check((ed.project / w).exists(), f"{w} written")
    await ed.call("undo", scope="project")
    for w in written:
        ed.check(not (ed.project / w).exists(), f"undo removes {w}")

    await ed.call("bake_vfx", path=SLASH, output="baked", frames=4, cell=64)
    fresh = await ed.call("preview_vfx", path=SLASH, frames=0)
    ed.check_eq(check_of(fresh, "stale_bake")["status"], "PASS", "a bake as new as its effect")
    time.sleep(0.05)
    await ed.call("edit_vfx", path=SLASH, ops=[{"op": "set", "values": {"seed": 9}}])
    stale = await ed.call("preview_vfx", path=SLASH, frames=0)
    ed.check_eq(check_of(stale, "stale_bake")["status"], "WARN", "editing the effect makes its bake stale")


async def test_outside_edit_and_file_tools(ed: Editor):
    """AC43: an edit on disk shows in external_changes and the document reloads; read_file and write_file take .vfx."""
    await setup(ed)
    read = await ed.call_raw("read_file", {"path": SLASH})
    ed.check(not read.is_error and "jasperengine.vfx" in read.text, f"read_file reads a .vfx: {read.text[:300]}")
    doc = json.loads((ed.project / SLASH).read_text())
    doc["duration"] = 3.25
    time.sleep(0.05)
    (ed.project / SLASH).write_text(json.dumps(doc, indent=2) + "\n")
    r = await ed.call_raw("get_vfx", {"path": SLASH})
    ed.check(not r.is_error, r.text[:300])
    ext = (r.structured or {}).get("external_changes") or {}
    ed.check_in(SLASH, ext.get("changed", []) + ext.get("added", []), f"external_changes: {ext}")
    ed.check_eq(r.value["duration"], 3.25, "get_vfx reads the new text")

    doc["duration"] = 2.5
    await ed.call("write_file", path=SLASH, content=json.dumps(doc, indent=2) + "\n")
    ed.check_eq((await ed.call("get_vfx", path=SLASH))["duration"], 2.5, "write_file's text is what get_vfx reads")


async def test_scene_mode_and_looks_change_no_scene(ed: Editor):
    """AC30: preview_vfx mode scene leaves the scene, its settings and the undo histories as they were. AC23: a Look
    given to preview_vfx, and the effect's preview.look, restyle the preview only: the scene's post-processing stays."""
    s = await setup(ed)
    host = (await ed.call("create_entity", scene=s["scene"], name="FxPreviewHost"))["entity_id"]
    await ed.call("add_component", entity=host, component="visualeffect", values={"visualeffect": {"effect": SLASH}})
    tree = await ed.call("get_scene_tree", scene=s["scene"])
    values = await ed.call("get_entity", entity=host, detail="yaml")
    names = ["post_processing", "post_process"]
    settings = await ed.call("get_scene_settings", scene=s["scene"], names=names)
    project_steps, scene_steps = await steps(ed), await steps(ed, "scene")

    shown = await ed.call_raw("preview_vfx", {"mode": "scene", "scene": s["scene"], "entity": host, "frames": 2})
    ed.check(not shown.is_error and shown.images, f"mode scene: {shown.text[:400]}")
    plain = await ed.call_raw("preview_vfx", {"path": SLASH, "frames": 2})
    looked = await ed.call_raw("preview_vfx", {"path": SLASH, "frames": 2, "look": "look/noir"})
    ed.check(not looked.is_error and looked.images, f"look: {looked.text[:400]}")
    ed.check(looked.images[0][0] != plain.images[0][0], "the Look restyles the filmstrip")
    ed.check(await steps(ed) == project_steps, "previews make no project step")

    await ed.call("edit_vfx", path=SLASH, ops=[{"op": "set_preview", "values": {"look": "look/noir"}}])
    styled = await ed.call_raw("preview_vfx", {"path": SLASH, "frames": 2})
    ed.check(not styled.is_error and styled.images, f"preview.look: {styled.text[:400]}")
    await ed.call("undo", scope="project")

    ed.check_eq(await ed.call("get_scene_tree", scene=s["scene"]), tree, "the scene is unchanged")
    ed.check_eq(await ed.call("get_entity", entity=host, detail="yaml"), values, "the Visual Effect is unchanged")
    ed.check_eq(await ed.call("get_scene_settings", scene=s["scene"], names=names), settings,
                "the scene's post-processing is unchanged")
    ed.check_eq(await steps(ed, "scene"), scene_steps, "the scene history is unchanged")


async def test_video_not_exact_on_the_web(ed: Editor):
    """AC58 (R49): a Media card playing a video warns video_not_exact when the platform is web, and passes elsewhere."""
    await setup(ed)
    clip = "assets/fx/testcard.webm"
    source = harness.REPO / "engine" / "tests" / "htmlui" / "fixtures" / "video" / "testcard-noaudio.webm"
    (ed.project / clip).parent.mkdir(parents=True, exist_ok=True)
    shutil.copyfile(source, ed.project / clip)
    path = "assets/fx/video_card.vfx"
    await ed.call("edit_vfx", path=path, create=True, ops=[
        {"op": "add_layer", "type": "media", "name": "Card", "values": {"source": clip}}])
    web = await ed.call("preview_vfx", path=path, frames=0, platform="web")
    row = check_of(web, "video_not_exact")
    ed.check_eq(row["status"], "WARN", f"a video card on the web: {row}")
    ed.check_in("Card", json.dumps(row), "the row names the layer")
    desktop = await ed.call("preview_vfx", path=path, frames=0, platform="desktop")
    ed.check_eq(check_of(desktop, "video_not_exact")["status"], "PASS", "frame-exact off the web")
