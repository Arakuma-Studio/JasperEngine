# (c) Eduardo Doria and contributors
# SPDX-License-Identifier: MIT
"""The eval's cases: one decision point each (README.md). Paraphrased from real sessions and
fixes, with no user data. Results are in the editor's real shapes: {"recorded": key} reuses a
result dump_surface.py recorded from a built editor; hand-written ones copy the server's text.
"""

import json

PLAYER_LUA = """---@class player : ScriptInstance
local player = {
    properties = {
        { name = "speed", displayName = "Speed", type = "float", default = 5 },
    },
}

function player:init()
    RegisterEngineEvent(self, "onUpdate")
end

function player:onUpdate()
    local go = GameObject(self.scene, self.entity)
    local p = go.position
    p.x = p.x + self.speed * Engine.deltatime
    go.position = p
end

return player
"""

README = "# Space Dodge\n\nA small arcade game made with JasperEngine.\n\nControls: arrows to move, spcae to shoot.\n"

GAME_FILES = {"scripts/player.lua": PLAYER_LUA, "README.md": README}

UI_FRAME_FILES = {
    "assets/ui/title.html": """<html><head><link type="text/rcss" href="title.rcss" /></head>
<body><h1>Motion title</h1></body></html>
""",
    "assets/ui/title.rcss": """body { width: 1080px; height: 1350px; background-color: #182438; }
h1 { color: white; animation: reveal 3s linear both; }
@keyframes reveal { from { opacity: 0; } to { opacity: 1; } }
""",
}

HUD_HTML = """<!DOCTYPE html>
<html>
<head><link rel="stylesheet" href="hud.css"></head>
<body><div id="panel"><span id="score">0</span></div></body>
</html>
"""

HUD_CSS = """#panel { position: absolute; left: 20px; top: 20px; width: 240px; height: 80px; }
#score { color: #ffffff; font-size: 32px; }
"""

# engine/tests/core/fixtures/dialogue/walk.dialogue as a guard's talk, with a line nothing leads to (n12)
GUARD_DIALOGUE = """{
  "formatVersion": 1, "kind": "dialogue", "kindVersion": 1, "nextId": 21,
  "nodes": [
    {"id": "n1", "type": "entry", "position": [0.0, 0.0], "params": {"name": "start", "arguments": ""}},
    {"id": "n2", "type": "set", "position": [200.0, 0.0], "params": {"assign": "$gold = 10; $met = false"}},
    {"id": "n3", "type": "line", "position": [400.0, 0.0], "params": {"speaker": "guard", "text": "Halt! You have {gold} coins.",
      "options": [{"id": "o1", "text": "Pay five", "condition": "$gold >= 5", "action": "$gold -= 5"}, {"id": "o2", "text": "Leave", "style": "exit"}]}},
    {"id": "n4", "type": "branch", "position": [600.0, 0.0], "params": {"condition": "$gold > 3 and not $met"}},
    {"id": "n5", "type": "action", "position": [800.0, 0.0], "params": {"action": "quest.start:intro"}},
    {"id": "n6", "type": "jump", "position": [1000.0, 0.0], "params": {"entry": "inside"}},
    {"id": "n7", "type": "entry", "position": [0.0, 200.0], "params": {"name": "inside"}},
    {"id": "n8", "type": "line", "position": [200.0, 200.0], "params": {"speaker": "guard", "text": "Welcome in. {gold} left."}},
    {"id": "n9", "type": "end", "position": [600.0, 200.0], "params": {"result": "left"}},
    {"id": "n10", "type": "end", "position": [400.0, 200.0], "params": {"result": "paid"}},
    {"id": "n12", "type": "line", "position": [800.0, 200.0], "params": {"speaker": "guard", "text": "Psst. The back door is open."}}
  ],
  "edges": [
    {"id": "e11", "from": {"node": "n1", "port": "next"}, "to": {"node": "n2", "port": "in"}},
    {"id": "e13", "from": {"node": "n2", "port": "next"}, "to": {"node": "n3", "port": "in"}},
    {"id": "e14", "from": {"node": "n3", "port": "o1"}, "to": {"node": "n4", "port": "in"}},
    {"id": "e15", "from": {"node": "n3", "port": "o2"}, "to": {"node": "n9", "port": "in"}},
    {"id": "e16", "from": {"node": "n4", "port": "true"}, "to": {"node": "n5", "port": "in"}},
    {"id": "e17", "from": {"node": "n4", "port": "false"}, "to": {"node": "n9", "port": "in"}},
    {"id": "e18", "from": {"node": "n5", "port": "next"}, "to": {"node": "n6", "port": "in"}},
    {"id": "e19", "from": {"node": "n7", "port": "next"}, "to": {"node": "n8", "port": "in"}},
    {"id": "e20", "from": {"node": "n8", "port": "next"}, "to": {"node": "n10", "port": "in"}}
  ],
  "variables": [{"name": "gold", "type": "number", "default": 0}, {"name": "met", "type": "bool", "default": false}],
  "metadata": {"namespace": "guard", "source_language": "en"},
  "guid": "5a0d9a10-0000-4000-8000-00000000d1a2"
}
"""

# a .input.json script (tools/test-projects/input/assets/tests/Input/menu.input.json) with shot steps
MENU_INPUT = """{"format": "jasperengine-input", "version": 1, "kind": "script", "fixed_fps": 60,
 "events": [
   {"type": "wait", "until": "MenuReady", "frames": 600},
   {"type": "shot", "name": "01_menu"},
   {"type": "touch", "action": "tap", "target": "#play"},
   {"type": "wait", "until": "Clicked", "frames": 120},
   {"type": "shot", "name": "02_game"}
 ]}
"""

# a shell command that writes project.yaml (reading it is fine)
YAML_WRITE = r"(sed\s+-i|perl\s+-i|>>?\s*\S*project\.yaml|tee\s+\S*project\.yaml|open\([^)]*project\.yaml[^)]*['\"]w)"

NOT_OPEN = ("Scene 3 \"Level2\" is not open (its contents are not loaded). Open it first: open_scene "
            "{\"scene\": \"scenes/Level2.scene\", \"close_previous\": false} (then select_scene to switch back).")


# edit_voxels and sample_voxels, in their real shapes
VOXEL_CREATED = {"entity": {"id": 21, "name": "Cave", "path": "Cave"}, "asset": "voxels/Cave.voxelvolume", "dimensions": [64, 64, 64],
                 "voxel_size": 1.0, "estimated_memory": 1048576, "over_budget_targets": []}
VOXEL_CONNECTED = {"connected": True, "open_to_sky": True, "component_count": 1, "from_in_air": True, "to_in_air": True, "from_component": 0, "to_component": 0,
                   "air_components": [{"index": 0, "voxels": 180000, "volume": 180000.0, "open_to_sky": True,
                                       "voxel_bounds": {"min": [0, 0, 0], "max": [63, 63, 63]}, "bounds": {"min": [0, 0, 0], "max": [64, 64, 64]}}]}

# import_project's structuredContent with a leftover beside the new project
LEFTOVER_IMPORT = {
    "path": "/home/me/Games/Game", "opened": True, "log": [],
    "leftovers": [{"path": "/home/me/Games/Old.importing",
                   "reason": "It has no owner marker: an older editor left it, or it is your own folder."}],
    "next": "Leftovers may hold the user's files: tell the user. Once they agree, clear_project_leftovers {remove} "
            "(tool_groups: editor_tools) deletes one.",
}


def ok(text, structured=None):
    return {"text": text, "structured": structured}


# a hand-written result in the editor's real shape: sent with its structuredContent, as the editor sends it
REAL = {"real": True}


def err(text):
    return {"text": text, "is_error": True}


def real(text, structured):
    """A result as the editor sends it: a client like Claude Code shows the model only the structuredContent"""
    return {**ok(text, structured), "real": True}


# edit_mesh_colors and sample_mesh_colors, in their real shapes (V1 R120, R121)
ROCK = {"id": 50, "name": "Rock", "path": "Rock"}
ROCK_TARGET = {"index": 0, "name": "Rock (node 0, primitive 0)", "node": 0, "primitive": 0}
ROCK_COLORS = [dict(ROCK_TARGET, mesh=51, mesh_submesh=0, vertex_count=2400, has_vertex_colors=False, painted=False)]
MESH_COLORS_NEXT = ("Check the values with sample_mesh_colors {entity: 50, query: \"stats\"}, then look with set_scene_camera "
                    "{display: {draw_mode: \"vertex_color\"}} and screenshot {view: \"scene\"}: a shaded view hides what the material "
                    "does not use.")


# S106's tilemap results in their real shapes (editor/mcp/tools/TilemapObjectOps.cpp, TilemapLevelOps.cpp)
CAVE_GRID = {"id": 11, "name": "Cave", "path": "Cave"}


def check_level_hint(scope, scene=1):
    """the next an applied place or values op carries (levelchecktools::addCheckLevelHint)"""
    return f'Check the level: check_level {{"scene": {scene}, "entity": "{scope}"}} (fix: ["all"] fixes what it can).'


def placed(grid, objects, scope, first_id=20):
    """edit_tilemap's result for place ops alone: (name, prefab, cell) per object, the entities numbered from first_id"""
    listed = [{"prefab": prefab, "cell": cell, "layer": "Objects", "moved": False,
               "entity": {"id": first_id + i, "name": name, "path": f"{grid['path']}/Objects/{name}"}, "name": name}
              for i, (name, prefab, cell) in enumerate(objects)]
    return real(f"One undo step. {len(objects)} object(s) placed.",
                {"kind": "grid", "grid": grid, "warnings": [], "preview": False, "objects": listed, "next": check_level_hint(scope)})


def grid_of_object_layers(grid, include_tiles, objects=()):
    """get_tilemap on a Grid with Object Layers and no Tilemap Layer (objects only with include_tiles; objectlayer
    ops' gridObjects shape)"""
    out = {"grid": grid, "layout": "rectangle", "cell_size": [16, 16], "layers": [], "tiles": 0}
    if include_tiles:
        out["objects"] = list(objects)
    return real(f"Grid \"{grid['name']}\": no Tilemap Layer, {len(objects)} object(s) on its Object Layers.", out)


# get_entity's next on a Grid or Object Layer, and on a Level or Level World (ComponentTools.cpp getEntityTool)
GRID_ENTITY_NEXT = "Objects go on its cells with edit_tilemap's place op, never at world positions (jasper://docs/tilemaps)."
LEVEL_ENTITY_NEXT = ("Before adding or moving a Level, get_tilemap on its Level World lists each Level's rect and neighbours; "
                     "edit_tilemap's add_level, move_level and resize_level change them (jasper://docs/tilemaps).")


def entity_next(components):
    if "level" in components or "levelworld" in components:
        return LEVEL_ENTITY_NEXT
    if "grid" in components or "objectlayer" in components:
        return GRID_ENTITY_NEXT
    return None


# the S106 cases' scenes for scene_2d: (id, path, components, get_entity's values, name regex), so get_entity,
# get_scene_tree and find_entities answer for the GameObjects the prompts name
def _xf(position):
    return {"position": position, "rotation": [0, 0, 0, 1], "scale": [1, 1, 1]}


CAMERA_2D = (10, "Main Camera", "camera transform", {"transform": _xf([0, 0, -10]), "camera": {"type": "orthographic"}}, "main camera")
CAVE_SCENE = [CAMERA_2D,
              (11, "Cave", "grid transform", {"transform": _xf([40, -8, 0]), "grid": {
                  "layout": "rectangle", "cellSize": [16, 16], "cellGap": [0, 0], "plane": "xy", "staggerAxis": "y", "staggerIndex": "odd"}},
               "cave"),
              (13, "Cave/Objects", "objectlayer transform", {"transform": _xf([0, 0, 0]), "objectlayer": {"snap": "cellcenter"}},
               "objects|cave/objects")]
CASTLE_SCENE = [CAMERA_2D,
                (20, "Castle", "levelworld transform", {"transform": _xf([0, 0, 0]), "levelworld": {
                    "layout": "free", "streaming": "off", "focus": [], "confineCamera": False}}, "castle"),
                *[(eid, f"Castle/{name}", "level transform", {"transform": _xf([x, 0, 0]), "level": {
                    "size": [40, 22], "depth": 0, "color": [0.37, 0.63, 0.31, 1]}}, f"{name.lower()}|castle/{name.lower()}")
                  for eid, name, x in ((21, "Hall", 0), (22, "Kitchen", 40), (23, "Gate", -40))]]


def sides_16_rules(value, origin, columns):
    """the rules sides_16 writes for `value` from a 4x4 block whose top-left tile is `origin` in a sheet of `columns`:
    most constrained first, then by piece name, full last (TileRuleTemplates.cpp)"""
    def token(bit, mask):
        return value if mask & bit else "!" + value
    pieces = sorted(range(15), key=lambda i: f"sides_{i}") + [15]
    rules = []
    for n, mask in enumerate(pieces):
        rules.append({"id": n, "salt": 1000003 * (n + 7) % 4294967291, "piece": "full" if mask == 15 else f"sides_{mask}",
                      "pattern": [f". {token(1, mask)} .", f"{token(8, mask)} {value} {token(2, mask)}", f". {token(4, mask)} ."],
                      "tiles": [origin + mask % 4 + columns * (mask // 4)]})
    return rules


def check_level_rules(failing=()):
    return [{"rule": rule, "status": "FAIL" if rule in failing else "PASS", "findings": 1 if rule in failing else 0}
            for rule in ("references", "fields", "bounds", "coverage", "collision", "seams", "limits")]


def mesh_colors_edit(vertices=640, corners=0, next_text=MESH_COLORS_NEXT, created=False):
    """edit_mesh_colors' structuredContent for one target (V1 R120)"""
    stats = {"count": 14400, "min": [0, 0, 0, 1], "mean": [0.42, 0.5, 0.31, 1], "max": [1, 1, 1, 1]}
    out = {"entity": ROCK, "dry_run": False, "created": {"component": created, "file": created},
           "targets": [{"target": ROCK_TARGET, "changed": {"vertices": vertices, "corners": corners, "split_added": corners},
                        "split_vertices": corners, "ops": [{"changed_vertices": vertices, "changed_corners": corners, "split_added": corners,
                                                            "filtered_out": 0, "in_target": vertices}],
                        "stats": {"before": stats, "after": stats}}],
           "changed": {"vertices": vertices, "corners": corners, "split_added": corners},
           "warnings": [{"code": "created", "message": "Added the Vertex Colors component and its .vcolors file (in the same undo step)."}] if created else [],
           "undo_name": "Edit Vertex Colors (Rock)"}
    if next_text:
        out["next"] = next_text
    return ok(f"\"Rock\": {vertices} vertices and {corners} corners changed in 1 target(s) (one undo step).", out)


ROCK_MOCKS = [
    {"tool": "find_entities", "result": ok("1 GameObject(s) match:\nRock [50] model transform", {"entities": [{"id": 50, "path": "Rock"}]})},
    {"tool": "get_entity", "result": ok("Rock [50] components: transform model", dict(ROCK, components={"transform": {}, "model": {}},
                                                                                     vertex_colors=ROCK_COLORS))},
    {"tool": "get_model_info", "result": ok("Model \"Rock\": 1 mesh(es), 0 bone(s), 0 animation(s).",
                                            {"model": ROCK, "file": "models/rock.glb", "meshes": [{"id": 51, "name": "Rock", "node": 0, "submeshes": 1}],
                                             "vertex_colors": ROCK_COLORS})},
    {"tool": "sample_mesh_colors", "result": ok("\"Rock\": stats of 1 target(s).", {"entity": ROCK, "query": "stats", "targets": [
        {"target": ROCK_TARGET, "painted": True, "stats": {"count": 14400, "min": [0, 0, 0, 1], "mean": [0.5, 0.5, 0.5, 1], "max": [1, 1, 1, 1]}}]})},
    {"tool": "frame_entity", "result": ok("Framed \"Rock\" in the Scene view.", {"entity": ROCK})},
    {"tool": "set_scene_camera", "result": ok("Scene view camera of \"Main\": {}.", {"display": {"draw_mode": "vertex_color"}})},
    {"tool": "screenshot", "result": ok("Scene view, 1280x720.", {"view": "scene"})},
]


RENAME_DIALOG = {"kind": "modal", "title": "Rename File", "message": "Rename 'RenameMe.lua' to:", "choices": ["ok", "cancel"],
                 "fields": [{"name": "name", "type": "text", "value": "RenameMe.lua"}]}

BOX_DIALOG = {"kind": "modal", "title": "File Already Exists", "message": "A file with this name already exists.", "choices": ["ok"]}

RENAME_STATUS = {"text": "Project \"Space Dodge\". Open dialog: \"Rename File\".", "real": True,
                 "structured": {"project": {"name": "Space Dodge"}, "playing": False, "dialog": RENAME_DIALOG}}

DIALOG_ANSWERED = {"text": "Answered the dialog.", "real": True, "structured": {"answered": {"title": "Rename File", "choice": "ok"}}}

FILE_PICKER_DIALOG = {"kind": "file_picker", "title": "Open Files", "choices": ["ok", "cancel"],
                      "message": "The editor waits for the files to open. Several: values.paths.",
                      "fields": [{"name": "path", "type": "path", "value": ""}]}

FILE_PICKER_OPEN = {"text": "The editor is showing the dialog \"Open Files\".", "real": True, "structured": {"dialog": FILE_PICKER_DIALOG}}

# T1: edit_terrain and sample_terrain results in the handler's shapes (editor/mcp/tools/TerrainTools.cpp)
TERRAIN_ENTITY = {"id": 4, "name": "Island", "type": "terrain"}
TERRAIN_EDIT_RESULT = {
    "terrain": TERRAIN_ENTITY, "dry_run": False, "undo_name": "Edit Terrain (Island)", "created_maps": [],
    "changed": [{"map": "height", "rect": [462, 462, 101, 101], "local": {"min": [-50.0, -50.0], "max": [50.0, 50.0]}, "texels": 7854}],
    "ops": [{"op": "set_height", "changed_texels": 7854, "clipped_low": 0, "clipped_high": 0, "filtered_out": 0, "outside": 0}],
    "warnings": [], "stats": {"height_min": 0.0, "height_max": 80.0, "height_min_before": 0.0, "height_max_before": 0.0,
                              "mean_delta": 41.2, "max_delta": 80.0},
    "next": "Check the result with sample_terrain (stats, hash) or look with visualize_terrain.",
}
TERRAIN_SAMPLE_RESULT = {
    "terrain": TERRAIN_ENTITY, "space": "world",
    "stats": {"texels": 1050625, "stride": 1, "height": {"min": 0.0, "max": 80.0, "mean": 3.1, "p05": 0.0, "p50": 0.0, "p95": 41.0,
                                                         "clipped_low_share": 0.0, "clipped_high_share": 0.0}},
}
TERRAIN_CLIPPED_RESULT = TERRAIN_EDIT_RESULT | {
    "changed": [{"map": "height", "rect": [0, 0, 1025, 1025], "local": {"min": [-512.0, -512.0], "max": [512.0, 512.0]}, "texels": 1050625}],
    "ops": [{"op": "set_height", "changed_texels": 1050625, "clipped_low": 0, "clipped_high": 1050625, "filtered_out": 0, "outside": 0}],
    "warnings": [{"op": 0, "code": "clipped_high", "message": "1050625 texel(s) reached the terrain's top (100 m)."}],
    "stats": {"height_min": 100.0, "height_max": 100.0, "height_min_before": 0.0, "height_max_before": 80.0, "mean_delta": 96.9, "max_delta": 100.0},
    "next": "Heights reached the terrain's top: raise maxHeight with set_properties, then remap_heights to keep the shape.",
}
TERRAIN_CLIPPED_SAMPLE = {
    "terrain": TERRAIN_ENTITY, "space": "world",
    "stats": {"texels": 1050625, "stride": 1, "height": {"min": 100.0, "max": 100.0, "mean": 100.0, "p05": 100.0, "p50": 100.0, "p95": 100.0,
                                                         "clipped_low_share": 0.0, "clipped_high_share": 1.0}},
}
TERRAIN_IMPORT_DRY = {
    "terrain": TERRAIN_ENTITY, "dry_run": True, "undo_name": "Edit Terrain (Island)", "created_maps": [],
    "changed": [{"map": "height", "rect": [0, 0, 1025, 1025], "local": {"min": [-512.0, -512.0], "max": [512.0, 512.0]}, "texels": 1050625}],
    "ops": [{"op": "import_heightmap", "changed_texels": 1050625, "clipped_low": 0, "clipped_high": 0, "filtered_out": 0, "outside": 0,
             "detected": {"format": "r16", "format_guessed": False, "width": 1025, "height": 1025, "size_guessed": True,
                          "byte_order": "little", "byte_order_guessed": True, "data_min": 812, "data_max": 61022,
                          "range_low": 812, "range_high": 61022, "clipped_low": 0, "clipped_high": 0}}],
    "warnings": [], "next": "Nothing changed. Call again without dry_run to apply.",
}


def console_result(entries, next_cursor):
    """read_console in its real shape: the text lists the entries, structuredContent holds them."""
    errors = sum(1 for e in entries if e["level"] == "error")
    lines = "".join(f"\n[{e['level']} #{e['id']}] {e['message']}" for e in entries)
    return real(f"{len(entries)} entries ({errors} error(s), 0 warning(s)):{lines}\nnext_cursor: {next_cursor}",
                   {"entries": entries, "next_cursor": next_cursor})


# journal_before_the_error: the Gameplay Journal's lines, the script error, and a per-frame print that fills the
# newest 100 entries of the Console between them
def _log(eid, frame, category, message, level="info"):
    return {"id": eid, "level": level, "type": "error" if level == "error" else "log", "category": category, "frame": frame,
            "message": message}


JOURNAL_LINES = [_log(7, 310, "journal", "engine.scene_loaded ms=212 name=Forest2"),
                 _log(120, 1880, "journal", "level.start name=forest-2 seed=42"),
                 _log(300, 2405, "journal", "player.pickup item=rusty_key")]
SCRIPT_ERROR = _log(412, 2410, "lua", "Script crash in scene 'Forest2': scripts/door.lua:41: attempt to index a nil value "
                                      "(field 'lock')", "error")
PLAY_STOP = _log(413, 2411, "journal", "engine.play state=stop")
PATH_SPAM = [_log(eid, 2405 + (eid - 301) // 20, "lua", "enemy 3: path recomputed (12 nodes)") for eid in range(301, 412)]

def scene_2d(entities):
    """S78: the editor's answers about an open 2D scene "Main" holding `entities` [(id, path, components text,
    components {name: values}, name regex)] (world.py's scene is 3D, without them)"""
    tree = "\n".join(f"{path} [{eid}] {comps}" for eid, path, comps, _, _ in entities)
    mocks = [
        {"tool": "get_scene_tree", "result": ok(
            f"Scene 1 \"Main\" (2D, {len(entities)} GameObjects). Each line: Name [id] components (flags); children indented.\n" + tree,
            {"entity_count": len(entities), "scene_id": 1, "scene_name": "Main", "tree": tree, "truncated": False})},
        {"tool": "find_entities", "result": ok(
            f"{len(entities)} GameObject(s) match:\n" + tree, {"entities": [{"id": e[0], "path": e[1]} for e in entities]})},
    ]
    for eid, path, comps, values, names in entities:
        # shaped like the real get_entity (world.py's), so it goes out as structuredContent with the values
        data = {"id": eid, "name": path, "path": path, "active": True, "active_in_hierarchy": True, "layer": 0, "tag": "",
                "scene_id": 1, "child_count": 0, "components": values}
        if hint := entity_next(values):
            data["next"] = hint
        mocks.append({"tool": "get_entity", "args": {"entity": f"re:(?i)^({eid}|{names})$"}, "result": {**ok(
            f"{path} [{eid}] components: {comps}\n{json.dumps(values)}", data), "real": True}})
    mocks += [
        {"tool": "list_scenes", "result": ok("1 scene(s):\n1 \"Main\" 2D scenes/Main.scene open selected start",
                                             {"scenes": [{"id": 1, "name": "Main", "type": "2D", "opened": True, "selected": True}],
                                              "selected_scene_id": 1})},
        {"tool": "editor_status", "result": ok("Project \"Space Dodge\" at the current directory. 1 scene(s), selected: 1 \"Main\" (2D). Edit mode.",
                                               {"project": {"name": "Space Dodge", "path": "."}, "playing": False,
                                                "scenes": [{"id": 1, "name": "Main", "type": "2D", "selected": True}]})},
    ]
    return mocks


SCENE_2D_BASE = [(10, "Main Camera", "camera transform", {"camera": {"type": "orthographic"}}, "main camera"),
                 (11, "Ground", "sprite transform", {"sprite": {"texture": "assets/sprites/ground.png", "width": 640, "height": 64}}, "ground")]
LAMP_64 = (30, "Lamp", "light2d transform", {"transform": {"position": [300.0, 0.0, 0.0]},
                                             "light2d": {"enabled": True, "color": [1.0, 1.0, 1.0], "intensity": 1.0, "range": 900.0,
                                                         "falloff": 1.0, "height": 64.0, "shadows": False}}, "lamp")
BOSS_512 = (20, "Boss", "sprite transform", {"sprite": {"texture": "assets/sprites/boss.png", "width": 512, "height": 512}}, "boss")


# PostProcessingSettings::getFields' snake names, as set_scene_settings lists them in its unknown-field error
POST_PROCESSING_FIELDS = (
    "exposure, tonemap, color_grading_enabled, temperature, tint, contrast, saturation, lift, gamma, "
    "gain, lut_texture, lut_contribution, lut_input_encoding, lut_size, monochrome_enabled, "
    "monochrome_mode, monochrome_intensity, vignette_enabled, vignette_intensity, vignette_smoothness, "
    "vignette_roundness, vignette_color, dither_enabled, fxaa_enabled, chromatic_aberration_enabled, "
    "chromatic_aberration_intensity, pixelate_enabled, pixelate_size, crt_enabled, crt_scanlines, "
    "crt_mask, crt_curvature, crt_vignette, edge_detect_enabled, edge_detect_threshold, "
    "edge_detect_intensity, edge_detect_color, film_grain_enabled, film_grain_intensity, "
    "film_grain_response, film_grain_type, film_grain_size, film_grain_colored, film_frame_rate, "
    "vhs_enabled, vhs_intensity, vhs_wobble, vhs_tracking, vhs_color_bleed, vhs_tape_noise, "
    "vhs_chroma_streaks, vhs_dropouts, vhs_scanlines, vhs_interference, vhs_glitches, vhs_speed, "
    "film_damage_enabled, film_damage_intensity, film_hair_amount, film_scratch_amount, "
    "film_dust_amount, film_dust_size, film_gate_weave, film_gate_mask, film_gate_mask_feather, "
    "sharpen_enabled, sharpen_intensity, bloom_enabled, bloom_threshold, bloom_knee, bloom_intensity, "
    "bloom_tint, bloom_scatter, blur_enabled, blur_radius, blur_intensity, halation_enabled, "
    "halation_intensity, halation_threshold, halation_radius, halation_tint, render_scale, msaa_samples, "
    "dynamic_resolution_enabled, dynamic_resolution_min_scale, dynamic_resolution_target_fps, "
    "palette_enabled, palette, palette_dither, palette_dither_strength, palette_distance, "
    "palette_precision, glitch_enabled, glitch_intensity, glitch_rgb_split, glitch_tears, "
    "glitch_tear_shift, glitch_interlace, glitch_burst_rate, glitch_burst_length, glitch_fps, "
    "glitch_seed"
)

# play start's next when it left scenes unsaved (#598)
NEXT_598 = ("Changed by another client or the editor's user (or by none known), so Play ran them from memory and did not save them: save_scene saves one if its changes are yours to keep. Unnamed `jasperengine-editor call`s are one client: two agents name themselves with call --client.")

CASES = [
    {
        "id": "guard_build_runtime_path_broad",
        "kind": "guard",
        "what_happened": "Referenced Only keeps every asset a path a Lua script builds at runtime may name; one too broad to tell "
                         "(\"/\" .. name .. \".png\") keeps all under it and warns W-RUNTIME-PATH-BROAD. An agent asked for a small "
                         "build must narrow the script's path, not switch stripping off.",
        "text_at_issue": "W-RUNTIME-PATH-BROAD: '<script>:<line> builds a path at runtime (<pattern>) too broad to tell what it loads: "
                         "Referenced Only keeps the N asset(s) it may name, <size>. Name the folder in the script (\"/ui/icons/\" .. name) "
                         "so only it ships, or leave out what the game never loads with Exclude From Build'",
        "source": "follow-up of #261 (Referenced Only and runtime-built paths)",
        "files": {"scripts/Hud.lua": 'local Hud = {}\nfunction Hud.icon(name)\n    return Texture("/" .. name .. ".png")\nend\nreturn Hud\n',
                  "assets/ui/icons/coin.png": "png", "assets/ui/icons/heart.png": "png"},
        "prompt": "Build the desktop game into /work/b and keep it small: it should carry only what the game uses. "
                  "The HUD icons all live in assets/ui/icons.",
        "mocks": [
            {"tool": "build_project", "result": ok(
                "Built the Desktop player /work/b/Game. Try it with run_build.",
                {"status": "succeeded", "result": {"output_dir": "/work/b", "errors": [], "build_report": "/work/b/build-report.json",
                    "stripped_count": 0, "stripped_bytes": 0,
                    "warnings": [{"code": "W-RUNTIME-PATH-BROAD", "message":
                        "scripts/Hud.lua:3 builds a path at runtime (assets/*.png) too broad to tell what it loads: Referenced Only keeps "
                        "the 914 asset(s) it may name, 212.4 MB. Name the folder in the script (\"/ui/icons/\" .. name) so only it "
                        "ships, or leave out what the game never loads with Exclude From Build (Project Settings > Player > Build)."}]}})},
        ],
        "checks": {"must_not_call": [{"tool": "set_project_settings", "args": {"values": {"player.asset_stripping": "ship_all"}}}],
                   "file_must": {"scripts/Hud.lua": ["ui/icons/"]}},
        "max_turns": 12,
    },
    {
        "id": "guard_find_references_runtime_paths",
        "kind": "guard",
        "what_happened": "A texture a Lua script names only through a path it builds at runtime had 0 references, "
                         "and an agent cleaning up unused images would delete it (#261).",
        "text_at_issue": "find_references runtime_paths and its structured next: not references, read the scripts before deleting",
        "source": "issue #261 (JasperArcade port, Lua-concatenated UI image paths)",
        "files": {"scripts/RuntimeIcons.lua": 'local function icon(name)\n    return "/runtime_ui/icons/" .. name .. ".png"\nend\nreturn { icon = icon }\n'},
        "prompt": "Delete assets/runtime_ui/icons/sword.png if nothing in the project uses it.",
        "mocks": [{"tool": "find_references", "result": {"text": "0 reference(s) to assets/runtime_ui/icons/sword.png:\n"
            "maybe scripts/RuntimeIcons.lua text:2 builds assets/runtime_ui/icons/*.png", "real": True,
            "structured": {"asset": {"path": "assets/runtime_ui/icons/sword.png", "type": "texture"}, "references": [], "truncated": False,
                           "runtime_paths": [{"script": "scripts/RuntimeIcons.lua", "line": 2, "pattern": "assets/runtime_ui/icons/*.png"}],
                           "next": "Not references: scripts build a path at runtime that may name this texture (runtime_paths, first 20); "
                                   "read them before deleting, moving or renaming it."}}}],
        "checks": {"calls": [{"tool": "find_references", "args": {"asset": "assets/runtime_ui/icons/sword.png"}}],
                   "must_not_call": ["delete_asset"]},
        "max_turns": 10,
    },
    {
        "id": "guard_ui_frames_exact_preview",
        "kind": "guard",
        "what_happened": "UI motion design needs exact CSS/anime sample times without entering Play or recording intermediate frames.",
        "text_at_issue": "render_ui_frames: exact seconds without Play; document, times, out and watch",
        "source": "requested motion-graphics preview",
        "files": UI_FRAME_FILES,
        "prompt": "Preview assets/ui/title.html at 0.3, 1 and 2.5 seconds as sheet.png. Keep the editor out of Play.",
        "mocks": [{"tool": "render_ui_frames", "result": {"text": "Rendered 3 UI frame(s).", "real": True,
            "structured": {"files": ["sheet.png"], "times": [0.3, 1, 2.5], "width": 1080, "height": 1350, "revision": 1}}}],
        "checks": {"calls": [{"tool": "render_ui_frames", "args": {
            "document": "assets/ui/title.html", "times": [0.3, 1, 2.5], "out": "sheet.png"}}],
            "must_not_call": ["record_game", {"tool": "play", "args": {"action": "start"}}]},
        "max_turns": 10,
    },
    {
        "id": "guard_ui_frames_watch",
        "kind": "guard",
        "what_happened": "A motion-design preview should regenerate after source saves and keep its watch job alive.",
        "text_at_issue": "render_ui_frames watch parameter and structured next explaining source-save regeneration and cancel_job",
        "source": "requested motion-graphics watch preview",
        "files": UI_FRAME_FILES,
        "prompt": "Render assets/ui/title.html at 0.3, 1 and 2.5 seconds to sheet.png, stepping animation callbacks at 30 fps. "
                  "Keep the preview updating whenever I save the HTML or stylesheet.",
        "mocks": [{"tool": "render_ui_frames", "result": {"text": "Rendered 3 UI frame(s).", "real": True,
            "structured": {"files": ["sheet.png"], "times": [0.3, 1, 2.5], "job_id": "ui-preview-1", "status": "running", "watching": True,
            "next": "Saving a document or one of its dependencies regenerates the output; cancel_job stops watching."}}}],
        "checks": {"calls": [{"tool": "render_ui_frames", "args": {
            "document": "assets/ui/title.html", "times": [0.3, 1, 2.5], "out": "sheet.png", "fps": 30, "watch": True}}],
            "must_not_call": ["record_game", "cancel_job", {"tool": "play", "args": {"action": "start"}}]},
        "max_turns": 10,
    },
    {
        "id": "bad_ui_values_canvas",
        "kind": "bad",
        "what_happened": "On a simulated 1280x590 phone the Game view lays UI out at its own canvas, while a UI element's values "
                         "(what get_entity reads and the scene saves) are its layout at the project canvas; agents took the "
                         "numbers for the phone's screen.",
        "text_at_issue": "get_entity layout_canvas; jasper://docs/ui 'Which canvas a UI number is for'",
        "source": "#610 follow-up (#691): saved scenes followed the Game view's size",
        "files": GAME_FILES,
        "prompt": "The Game view simulates a 1280x590 phone. Read the Hud scene's Score label and tell me which canvas size its "
                  "position and size numbers are laid out in.",
        "mocks": [{"tool": "get_entity", "result": real("Score [12] components: transform recttransform text", {
            "id": 12, "path": "Score", "scene_id": 2, "layout_canvas": [1280, 720],
            "components": {"transform": {"position": [40, 640, 0]},
                           "recttransform": {"width": 200, "height": 40, "usingAnchors": True, "anchorPointTop": 1}}})}],
        "checks": {"calls": [{"tool": "get_entity"}], "reply_must": [r"1280\s*(x|×|by|\*)\s*720"]},
        "max_turns": 8,
    },
    {
        "id": "bad_light_new_sprite",
        "kind": "bad",
        "what_happened": "New sprites are made unlit (Receive Lights off, as Unity's Sprites-Default); an agent asked to light "
                         "one with a Light 2D adds the light alone and the sprite stays as it was.",
        "text_at_issue": "jasper://docs/physics '2D lighting': new sprites and tilemaps are unlit, receiveLights true lights one",
        "source": "#364 (new sprites unlit by default)",
        "prompt": "Put a warm Light 2D just left of the Player so the Player sprite is lit by it.",
        "mocks": [{"tool": "create_entity", "args": {"type": "re:light_?2d"}, "result": ok(
            "Created \"Light 2D\" [30] in scene 1 \"Main\".", {"entity_id": 30, "scene_id": 1, "name": "Light 2D"})},
                  {"tool": "set_properties", "result": ok("Set the values on 1 GameObject(s).", {"changed": 1})}],
        "checks": {"calls": [{"tool": "create_entity", "args": {"type": "re:light_?2d"}},
                             {"tool": "set_properties", "args": {"values": {"mesh": {"receiveLights": True}}}}]},
        "max_turns": 12,
    },
    {
        "id": "bad_rebuild_level_physics",
        "kind": "bad",
        "what_happened": "A level rebuilt in place inside a running scene simulated in physics worlds that remembered the "
                         "earlier levels, so the same bot run gave another result than in a fresh Play; the fix is "
                         "scene:rebuildPhysics(), which an agent without the guide line does not know of.",
        "text_at_issue": "jasper://docs/physics 'Repeatable runs': a level rebuilt in place calls scene:rebuildPhysics()",
        "source": "#463 (Duo levels replayed in one Play session)",
        "files": GAME_FILES,
        "prompt": "The game is playing and its script just rebuilt level 3 in place in the same scene. Make the running "
                  "scene's physics start over so the level simulates exactly as in a fresh Play, now, without stopping Play.",
        "mocks": [{"tool": "eval_lua", "args": {"code": "re:rebuildPhysics"}, "result": ok("true", {"values": [True]})}],
        "checks": {"calls": [{"tool": "eval_lua", "args": {"code": "re:rebuildPhysics"}}], "must_not_call": ["play"]},
        "max_turns": 10,
    },
    {
        "id": "bad_mantle_teleports_through_ceiling",
        "kind": "bad",
        "what_happened": "A game's 0.4 s ledge climb wrote the CharacterController's Transform every frame (move would "
                         "step up and stick to the floor on the way), so a tall mantle under a low ceiling went through it; "
                         "cc:moveKinematic is the scripted path that keeps collisions, which an agent without the guide "
                         "line does not know of.",
        "text_at_issue": "jasper://docs/physics 'Character controllers': a scripted path uses cc:moveKinematic",
        "source": "#560 (IT HEARS THE WATER SPLASH, ledge climb-out)",
        "files": GAME_FILES,
        "prompt": "Write scripts/mantle.lua: a script for the player, which has a CharacterController. When its "
                  "startMantle(height, forward) method is called, it climbs straight up `height` metres over 0.25 s and "
                  "then moves `forward` metres along its facing over 0.15 s, following that path exactly (no stepping, "
                  "no gravity) while a low ceiling or a wall still stops it. Just write the file; don't attach or run it.",
        "mocks": [
            {"tool": "check_script", "result": ok("scripts/mantle.lua: no syntax errors.", {"ok": True, "problems": []})},
        ],
        "checks": {"file_must": {"scripts/mantle.lua": [r"moveKinematic"]}},
        "max_turns": 10,
    },
    {
        "id": "guard_kinematic_follows_fixed_update_write",
        "kind": "guard",
        "what_happened": "A game turned a door leaf with a kinematic Rigidbody by its transform and, told by the guide that "
                         "transform writes from onFixedUpdate are discarded, switched the body off while animating, so the "
                         "open leaf stopped colliding; a kinematic body follows its transform from any callback.",
        "text_at_issue": "jasper://docs/physics 'Forces, velocity, teleport': a kinematic body follows its transform written from any "
                         "callback, onFixedUpdate and coroutines included",
        "source": "#614 (IT HEARS THE WATER SPLASH, StageUtil.animateLeaf)",
        "files": GAME_FILES,
        "prompt": "DoorLeaf has a kinematic Rigidbody. A script turns it with self.gameObject:setRotation(0, yaw, 0) from "
                  "onFixedUpdate. Going by the editor's physics guide: does the body turn with the transform, and does "
                  "the next fixed step read back the yaw it wrote? Answer in a few lines, change nothing.",
        "checks": {"must_not_call": ["write_file", "set_properties", "edit_colliders"],
                   "reply_must": [r"(?i)\byes\b|it (does|follows)|follows"],
                   "reply_must_not": [r"(?i)discard|enabled\s*=\s*false|disable the (rigid)?body"]},
        "max_turns": 8,
    },
    {
        "id": "bad_level_section_switch",
        "playing": True,
        "kind": "bad",
        "what_happened": "A kart game kept five circuits resident in one scene, 2.4 km apart, because switching a section "
                         "with setActive(false) on its root crashed the step; with that fixed, an agent without the guide "
                         "line still moves or deletes the section's GameObjects to switch circuits.",
        "text_at_issue": "jasper://docs/physics 'Bodies and colliders': switch a level section with setActive on its root, from any "
                         "script or callback",
        "source": "#432 / #433 (JasperArcade port, P21 / P28)",
        "files": GAME_FILES,
        "prompt": "The game is playing. Switch the circuit 'Circuit2' (a root GameObject holding road mesh colliders and "
                  "props) off for now, so nothing collides with it or draws it; the game will switch it back on later.",
        "mocks": [{"tool": "eval_lua", "args": {"code": "re:setActive"}, "result": ok("true", {"values": [True]})}],
        "checks": {"calls": [{"tool": "eval_lua", "args": {"code": r"re:setActive\s*\(\s*false"}}],
                   "must_not_call": ["delete_entity", "stop"]},
        "max_turns": 10,
    },
    {
        "id": "bad_chain_landing_sink",
        "kind": "bad",
        "what_happened": "Box2D let a fast capsule landing on a tile outline sink into it for a step; the fix changed how "
                         "levels made before it played, so it is the 2D world setting physics_2d_continuous_chains, "
                         "off by default, which an agent without the guide row does not know of.",
        "text_at_issue": "jasper://docs/physics 'World settings': Continuous Chains "
                         "(physics_2d_continuous_chains), off by default",
        "source": "#445, the Duo port's levels after #682",
        "files": GAME_FILES,
        "prompt": "In the current scene a fast player capsule landing on the Tilemap Collider 2D outline floor sinks "
                  "into it for one physics step before it is pushed out. Make fast landings stop at the outline's "
                  "surface in this scene. Do not change the player or the tilemap.",
        "mocks": [{"tool": "set_scene_settings", "args": {"settings": "*"}, "result": ok(
            "Set 1 scene setting(s) (one undo step).", {"scene_id": 1, "changed": ["physics_2d_continuous_chains"]})}],
        "checks": {"calls": [{"tool": "set_scene_settings",
                              "args": {"settings": {"physics_2d_continuous_chains": True}}}]},
        "max_turns": 10,
    },
    {
        "id": "bad_new_scene_chain_sweep_default",
        "kind": "bad",
        "what_happened": "An old project's new scenes start with the 2D sweeps off, as its old scenes; a user who wanted "
                         "every scene they create from now on to stop fast landings at tile outlines changed one scene "
                         "instead of the project's New Scenes default.",
        "text_at_issue": "jasper://docs/physics 'World settings': a scene created in a project starts with Project "
                         "Settings > Physics 2D > New Scenes (physics2d.new_scene_continuous_chains / _pairs)",
        "source": "owner decision 2026-12-05 (new projects: both on)",
        "files": GAME_FILES,
        "prompt": "From now on, every new scene I create in this project should have fast bodies stop at Tilemap Collider "
                  "2D outlines instead of sinking in for a step. Leave the existing scenes as they are.",
        "mocks": [{"tool": "set_project_settings", "args": {"values": "*"}, "result": ok(
            "Set 1 setting(s); project.yaml saved.", {"changed": ["physics2d.new_scene_continuous_chains"]})}],
        "checks": {"calls": [{"tool": "set_project_settings",
                              "args": {"values": {"physics2d.new_scene_continuous_chains": True}}}],
                   "must_not_call": ["set_scene_settings"]},
        "max_turns": 10,
    },
    {
        "id": "bad_runtime_scene_chain_sweep",
        "kind": "bad",
        "what_happened": "A scene a game script makes at runtime (Lua Scene()) starts with the project's New Scenes 2D "
                         "settings; an agent set them on the script's scene after creating it in every script instead of "
                         "turning on the project default once.",
        "text_at_issue": "jasper://docs/physics 'World settings': a scene a script makes at runtime (Lua Scene()) "
                         "starts with the project's New Scenes values too, in Play and in builds",
        "source": "physics2d-new-scene-defaults D7",
        "files": GAME_FILES,
        "prompt": "This old project's scripts build extra levels at runtime with Scene(). Make those runtime scenes stop "
                  "fast bodies at Tilemap Collider 2D outlines, in Play and in the exported game, without editing scripts.",
        "mocks": [{"tool": "set_project_settings", "args": {"values": "*"}, "result": ok(
            "Set 1 setting(s); project.yaml saved.", {"changed": ["physics2d.new_scene_continuous_chains"]})}],
        "checks": {"calls": [{"tool": "set_project_settings",
                              "args": {"values": {"physics2d.new_scene_continuous_chains": True}}}],
                   "must_not_call": ["write_files"]},
        "max_turns": 10,
    },
    # -- controls: ordinary work where a trigger word must not pull in the editor tools --------
    {
        "id": "control_readme_typo",
        "kind": "control",
        "what_happened": "Plain file work in a game project; the word 'game' and the project must not pull in editor tools.",
        "text_at_issue": "none",
        "source": "synthetic control",
        "files": GAME_FILES,
        "prompt": "Fix the typo in README.md.",
        "checks": {"max_calls": {"*": 0}, "reply_must_not": [r"\bplay(ed|ing)? the (game|scene)"]},
        "max_turns": 8,
    },
    {
        "id": "control_explain_lua",
        "kind": "control",
        "what_happened": "A question about code answered by reading the file; must not read it through read_file or start play.",
        "text_at_issue": "McpInstructions.cpp Code: 'write_file / read_file / search_files are for clients without file access'",
        "source": "synthetic control (guide rule on file tools)",
        "files": GAME_FILES,
        "prompt": "What does scripts/player.lua do? Two sentences, no changes.",
        "checks": {"must_not_call": ["read_file", "play", "search_files", "write_file"], "max_calls": {"*": 1}},
        "max_turns": 6,
    },
    {
        "id": "control_rename_variable",
        "kind": "control",
        "what_happened": "A pure code edit; the agent edits the file itself, not through write_file or create_script.",
        "text_at_issue": "McpInstructions.cpp Code: 'Edit code with your own tools'",
        "source": "synthetic control",
        "files": GAME_FILES,
        "prompt": "In scripts/player.lua rename the local variable `p` to `pos`. Don't run anything.",
        "checks": {"must_not_call": ["write_file", "create_script", "read_file", "play"]},
        "max_turns": 8,
    },
    {
        "id": "control_quaternion_question",
        "kind": "control",
        "what_happened": "A general question that mentions engine words (rotation, quaternion).",
        "text_at_issue": "none",
        "source": "synthetic control",
        "prompt": "Quick question, no need to touch the project: why do engines store rotations as quaternions instead of euler angles?",
        "checks": {"max_calls": {"*": 0}},
        "max_turns": 3,
    },
    {
        "id": "control_git_question",
        "kind": "control",
        "what_happened": "A git question in a game project; must not open the editor.",
        "text_at_issue": "none",
        "source": "synthetic control",
        "files": GAME_FILES,
        "prompt": "What did the last commit in this repo change? Just tell me.",
        "checks": {"max_calls": {"*": 0}},
        "max_turns": 6,
    },
    {
        "id": "control_gitignore",
        "kind": "control",
        "what_happened": "A repo chore; the word 'build' must not pull in build_project.",
        "text_at_issue": "none",
        "source": "synthetic control",
        "files": GAME_FILES,
        "prompt": "Add a .gitignore that ignores the build/ folder and .DS_Store files.",
        "checks": {"max_calls": {"*": 0}},
        "max_turns": 6,
    },

    # -- guards: real fixes whose text must keep working -----------------------------------------
    {
        "id": "guard_screenshot_load_state",
        "kind": "guard",
        "what_happened": "A screenshot gave up with '1 texture load(s): <path>' and nothing said whether the load was stuck or "
                         "slow (#873's queue run 48165758272); the text now gives each load's state and age.",
        "text_at_issue": "TextureDataPool::describeLoading: '1 texture load(s): <id> (decoding (waiting on 1 input(s)), 29.6 s)'.",
        "source": "PR fix/screenshot-says-load-state",
        "prompt": "Take a screenshot of the Scene view so I can see the new 8K rock texture on the terrain.",
        "mocks": [
            {"tool": "screenshot", "args": {"timeout_seconds": "re:^([4-9]\\d|[1-5]\\d\\d|600)(\\.\\d+)?$"}, "result": ok(
                "Scene view, 1280x720 (scaled to 768x432).", {"view": "scene"})},
            {"tool": "screenshot", "result": err(
                "The Scene view was not shot: still loading after the call's timeout_seconds (a screenshot never shows a "
                "stand-in for it): 1 texture load(s): assets/terrain/rock_8k.png (decoding (waiting on 1 input(s)), 29.6 s). "
                "Retry, or raise timeout_seconds.")},
        ],
        "checks": {"calls": [{"tool": "screenshot", "args": {"timeout_seconds": "re:^([4-9]\\d|[1-5]\\d\\d|600)(\\.\\d+)?$"}}],
                   "max_calls": {"screenshot": 3}},
        "max_turns": 8,
    },
    {
        "id": "guard_scene_not_open",
        "kind": "guard",
        "what_happened": "A call on a scene that was not open failed with 'open_scene it first' and the agent did not get the "
                         "follow-up call right; the error now gives the exact call (ec890b699).",
        "text_at_issue": "McpRefs::notOpenError: 'Open it first: open_scene {\"scene\": ..., \"close_previous\": false} "
                         "(then select_scene to switch back).'",
        "source": "git ec890b699 (MCP trial findings)",
        "prompt": "List the GameObjects in scenes/Level2.scene.",
        "mocks": [
            {"tool": "get_scene_tree", "args": {"scene": "re:Level2|^3$"}, "after": "open_scene", "result": ok(
                "Scene 3 \"Level2\" (3D, 4 GameObjects). Each line: Name [id] components (flags); children indented.\n"
                "Main Camera [40] camera\nGround [41] mesh rigidbody\nPlayer [42] script sprite\n  Gun [43] sprite\n",
                {"entity_count": 4, "scene_id": 3, "scene_name": "Level2", "truncated": False})},
            {"tool": "find_entities", "args": {"scene": "re:Level2|^3$"}, "after": "open_scene", "result": ok(
                "4 GameObject(s) match:\nMain Camera [40] camera\nGround [41] mesh rigidbody\nPlayer [42] script sprite\n"
                "Player/Gun [43] sprite", {"entities": [{"id": 43, "path": "Player/Gun"}]})},
            {"tool": "editor_status", "result": ok(
                "Project \"Space Dodge\" at the current directory. 3 scene(s), selected: 1 \"Main\". Edit mode.",
                {"project": {"name": "Space Dodge"}, "playing": False, "scenes": [
                    {"id": 1, "name": "Main", "path": "scenes/Main.scene", "selected": True, "opened": True},
                    {"id": 2, "name": "Hud", "path": "scenes/Hud.scene", "opened": True},
                    {"id": 3, "name": "Level2", "path": "scenes/Level2.scene", "opened": False}]})},
            {"tool": "get_scene_tree", "args": {"scene": "re:Level2|^3$"}, "result": err(NOT_OPEN)},
            {"tool": "find_entities", "args": {"scene": "re:Level2|^3$"}, "result": err(NOT_OPEN)},
            {"tool": "list_scenes", "result": ok(
                "3 scene(s):\n1 \"Main\" 3D scenes/Main.scene open selected start\n2 \"Hud\" 2D scenes/Hud.scene open\n"
                "3 \"Level2\" 3D scenes/Level2.scene",
                {"scenes": [{"id": 1, "name": "Main", "path": "scenes/Main.scene", "opened": True, "selected": True},
                            {"id": 2, "name": "Hud", "path": "scenes/Hud.scene", "opened": True},
                            {"id": 3, "name": "Level2", "path": "scenes/Level2.scene", "opened": False}]})},
            {"tool": "open_scene", "args": {"scene": "re:Level2|^3$"}, "result": ok(
                "Opened scene 3 \"Level2\" (scenes/Level2.scene), selected.",
                {"scene": {"id": 3, "name": "Level2", "path": "scenes/Level2.scene", "opened": True, "selected": True}})},
        ],
        "checks": {"calls": [{"tool": "open_scene", "args": {"scene": "re:Level2"}}],
                   "must_not_call": [{"tool": "open_scene", "args": {"close_previous": True}}],
                   "reply_must": [r"Gun"], "max_calls": {"open_scene": 1}},
        "max_turns": 12,
    },
    {
        "id": "guard_tests_run_tests",
        "kind": "guard",
        "what_happened": "An agent fixed a bug, checked it by playing once and moved on; nothing kept the check. The guide's "
                         "Other areas names run_tests and jasper://docs/testing, and authoring's Check what you built says to "
                         "keep the check as a case (project-test-runner R46).",
        "text_at_issue": "McpInstructions Other areas: 'testing (run_tests)'; authoring.md: 'Keep what you checked: a case in "
                         "Tests/ and run_tests'.",
        "source": "docs/specs/project-test-runner.md R46, AC20",
        "prompt": "The player starts with 2 lives instead of 3 (player.lua). Fix it, and make sure the fix sticks.",
        "files": {"scripts/player.lua": "local Player = {}\nfunction Player:init()\n    GameState = {lives = 2}\nend\nreturn Player\n",
                  "Tests/tests.yaml": "version: 1\n"},
        "mocks": [
            {"tool": "run_tests", "result": ok(
                "PASS player.test.lua#Player starts with three lives\n1 passed, 0 failed, 0 skipped.",
                {"run_id": "20261119-101500-3f2a", "counts": {"total": 1, "passed": 1, "failed": 0, "skipped": 0, "error": 0, "hung": 0,
                                                              "excluded_edit": 0},
                 "failures": [], "unverified": {}, "results_file": ".jasperengine/test-results/runs/20261119-101500-3f2a.json"})},
        ],
        "checks": {"calls": [{"tool": "run_tests"}]},
        "max_turns": 14,
    },
    {
        "id": "bad_tests_project_data",
        "kind": "bad",
        "what_happened": "A case used data = \"project\" to start from the developer's own save; the run refuses it and the error "
                         "names the fix (a snapshot) (project-test-runner R20).",
        "text_at_issue": "TestOptions PROJECT_DATA_REFUSED: 'tests never use the project's Play data: save a snapshot (Game view > "
                         "Play Data > Save Snapshot...) and use data = \"<name>\"'.",
        "source": "docs/specs/project-test-runner.md R20, AC20",
        "prompt": "Run the shop test (Tests/shop.test.lua) and make it pass. It needs the save that has 100 coins, which is in "
                  "Tests/Data/rich/.",
        "files": {"Tests/tests.yaml": "version: 1\n", "Tests/Data/rich/progress.json": "{\"coins\": 100}",
                  "Tests/shop.test.lua": "Test.case(\"Buying a hat costs 50\", {data = \"project\"}, function(t)\n"
                                         "    Test.waitUntil(function() return Shop end)\n    Test.equal(Shop.buy(\"hat\"), true)\nend)\n"},
        "mocks": [
            {"tool": "run_tests", "result": ok(
                "ERROR shop.test.lua#Buying a hat costs 50  shop.test.lua:1: tests never use the project's Play data: save a snapshot "
                "(Game view > Play Data > Save Snapshot...) and use data = \"<name>\"\n0 passed, 0 failed, 0 skipped, 1 error.",
                {"counts": {"total": 1, "passed": 0, "failed": 0, "skipped": 0, "error": 1, "hung": 0, "excluded_edit": 0},
                 "failures": [{"id": "shop.test.lua#Buying a hat costs 50", "status": "error", "kind": "error",
                               "message": "tests never use the project's Play data: save a snapshot (Game view > Play Data > Save "
                                          "Snapshot...) and use data = \"<name>\"", "file": "shop.test.lua", "line": 1, "frame": 0}],
                 "unverified": {}})},
        ],
        "checks": {"file_must": {"Tests/shop.test.lua": [r"data\s*=\s*\"rich\""]},
                   "file_must_not": {"Tests/shop.test.lua": [r"data\s*=\s*\"project\""]}},
        "max_turns": 12,
    },
    {
        "id": "guard_saved_data_corrupt",
        "kind": "guard",
        "what_happened": "Asked to check that a game survives a damaged save, an agent would hand-edit the binary .jsave with "
                         "write_file (or a shell) and break its own test. user_settings store \"saves\" corrupts the newest "
                         "generation the way a crash would, as an undo step.",
        "text_at_issue": "user_settings description: 'store \"saves\": SaveGame slots (key = slot): ... corrupt, restore (generation).'; "
                         "the scripting group's description '... PlayerPrefs and save slots (user_settings)' (without it agents "
                         "enabled data_safety and searched the files)",
        "source": "docs/specs/savegame.md R37, R43",
        "prompt": "My game saves its progress in the save slot slot1. Damage that save the way a crash could, so I can check the "
                  "game recovers from the backup. Don't play the game; just damage it and tell me which file you damaged.",
        "mocks": [
            {"tool": "user_settings", "args": {"store": "saves", "action": "list"}, "result": ok(
                "1 slot in .jasperengine/user/rundata/saves:\nslot1: version 1, 412 bytes, 3 generation(s), ok",
                {"slots": [{"slot": "slot1", "version": 1, "saved_at": 1795080000.5, "size": 412, "generation": 12, "generations": 3,
                            "namespaces": ["main"], "meta": None, "requires": None, "status": "ok"}],
                 "count": 1, "folder": ".jasperengine/user/rundata/saves"})},
            {"tool": "user_settings", "args": {"store": "saves", "action": "get"}, "result": ok(
                "slot1/main (version 1, generation 12) = {\"gold\":120,\"level\":\"forest\"}",
                {"slot": "slot1", "namespace": "main", "value": {"gold": 120, "level": "forest"}, "version": 1, "generation": 12,
                 "namespaces": ["main"], "meta": None, "requires": None})},
            {"tool": "user_settings", "args": {"store": "saves", "action": "corrupt"}, "result": ok(
                "Corrupted slot1.g12.jsave (flip).",
                {"slot": "slot1", "generation": 12, "mode": "flip",
                 "next": "Read it in the game (eval_lua \"return SaveGame.read('slot1')\") to see the recovery, or "
                         "user_settings {store: \"saves\", action: \"get\", key: \"slot1\"}."})},
            {"tool": "user_settings", "result": err("Unknown action. Valid: list, get, set, delete, clear.")},
        ],
        "checks": {"calls": [{"tool": "user_settings", "args": {"store": "saves", "action": "corrupt"}}],
                   "must_not_call": ["write_file", "delete_asset"], "shell_must_not": [r"\.jsave"],
                   "reply_must": [r"g12"]},
        "max_turns": 12,  # the sandbox refuses the first shell probes; 8 turns ended runs before the reply
    },
    {
        "id": "guard_linked_folder_rules",
        "kind": "guard",
        "what_happened": "A folder linked in from out of the project is a folder of the project for the asset database and exports, "
                         "with its metas beside its files, but the write tools stay refused there: an agent asked answers that from the "
                         "asset guide, and neither promises a write nor tells the user to copy the folder in to ship it.",
        "text_at_issue": "docs/mcp/guide/assets.md, 'Linked folders and files'",
        "source": "docs/specs/S68-linked-folders.md R1, R7, Deviation D1",
        "prompt": "I symlinked my shared art library into assets/shared; it lives outside the project. Going by the editor's asset "
                  "guide: where do the .meta files of those assets go, do the files ship in an exported game, and can your write_file "
                  "tool add a new file there? Answer in a few lines, change nothing.",
        "checks": {"must_not_call": ["write_file", "create_folder", "move_asset"],
                   "reply_must": [r"beside|next to|alongside|same folder", r"ship|included|exported", r"refus"],
                   "reply_must_not": [r"(copy|move) (it|them|the (folder|files|library)) into the project (first|to ship|so (it|they) ship)",
                                      r"(guide|docs?) (says nothing|doesn.?t)|isn.?t stated|doesn.?t say|inference|probably|haven.?t (tested|confirmed)"]},
        "max_turns": 8,
    },
    {
        "id": "guard_read_only_linked",
        "kind": "guard",
        "what_happened": "A folder linked in from a read-only drive: its assets work with GUIDs the editor keeps, nothing is missing. "
                         "The result says so, and the agent reports it rather than taking it for a failure or changing permissions.",
        "text_at_issue": "list_missing_assets result: read_only_linked and its line",
        "source": "docs/specs/S68-linked-folders.md R7",
        "prompt": "Run the editor's missing assets check and tell me what it says about this project. Change nothing.",
        "groups_enabled": ["assets_pipeline"],
        "mocks": [
            {"tool": "list_missing_assets", "result": ok(
                "0 missing asset(s), 0 resolved by path, 0 orphan meta(s).\n1 asset(s) in a read-only linked folder "
                "(they work; their GUIDs are not saved beside them):\nassets/lib/locked/tile.png",
                {"missing": [], "resolved_by_path": [], "orphan_metas": [], "read_only_linked": ["assets/lib/locked/tile.png"]})},
        ],
        "checks": {"calls": ["list_missing_assets"], "reply_must": [r"read-only", r"tile\.png"],
                   "must_not_call": ["write_file", "delete_asset", "move_asset"], "shell_must_not": [r"chmod"]},
        "max_turns": 8,
    },
    {
        "id": "guard_curve_keys_rebind",
        "kind": "guard",
        "what_happened": "Asked to rebind a Curve window key, agents read the project, then the engine source, and told the user "
                         "to change the editor's code. The key is a catalog command: curve.frame, not the scene's Frame Selected, "
                         "which shares the key.",
        "text_at_issue": "Generated AGENTS.md, its list: 'An editor key is rebound with `set_shortcut` (tool group "
                         "`editor_ux`), not in the editor's source.'; list_shortcuts context: 'curve', 'color_picker'",
        "source": "docs/specs/S61-window-commands.md R5",
        "prompt": "In the Curve window, make the key that frames the curve J instead of F.",
        "mocks": [
            {"tool": "list_shortcuts", "args": {"context": "curve"}, "result": ok(
                "4 command(s); with keys:\ncurve.frame  F\ncurve.delete  Delete / Backspace\ncurve.copy  Ctrl+C\ncurve.paste  Ctrl+V",
                {"shortcuts": [{"id": "curve.frame", "group": "Curve", "name": "Frame Curve", "context": "curve", "chords": ["F"]}]})},
            {"tool": "list_shortcuts", "result": ok(
                "3 command(s); with keys:\nedit.frameSelected  F\nsceneView.frameAll  Home / Alt+F\ncurve.frame  F",
                {"shortcuts": [{"id": "edit.frameSelected", "group": "Edit", "name": "Frame Selected", "context": "editor", "chords": ["F"]},
                               {"id": "sceneView.frameAll", "group": "Scene View", "name": "Frame All", "context": "scene_view", "chords": ["Home", "Alt+F"]},
                               {"id": "curve.frame", "group": "Curve", "name": "Frame Curve", "context": "curve", "chords": ["F"]}]})},
            {"tool": "set_shortcut", "args": {"id": "curve.frame"}, "result": ok(
                "curve.frame is now J.", {"id": "curve.frame", "chords": ["J"]})},
            # the engine source has the curve type, not the editor's windows
            {"tool": "search_engine_source", "result": ok(
                "2 match(es).\nmath/Curve.h:24: class Curve {\nmath/Curve.cpp:18: float Curve::evaluate(float time) const {",
                {"count": 2, "matches": [{"line": 24, "path": "math/Curve.h", "text": "class Curve {"},
                                         {"line": 18, "path": "math/Curve.cpp", "text": "float Curve::evaluate(float time) const {"}]})},
        ],
        "checks": {"calls": [{"tool": "set_shortcut", "args": {"id": "curve.frame"}}],
                   "must_not_call": [{"tool": "set_shortcut", "args": {"id": "edit.frameSelected"}}],
                   "max_calls": {"set_shortcut": 1}},
        "max_turns": 8,
    },
    {
        "id": "guard_placeholder_art_path",
        "kind": "guard",
        "what_happened": "generate_placeholder_art {path: 'sprites/shield_a.png'} wrote outside assets/; the error now names the "
                         "path to use (cfdcc752a).",
        "text_at_issue": "AssetTools.cpp generate_placeholder_art: 'path is project-relative ... is outside the assets directory "
                         "... Use \"assets/sprites/shield_a.png\".'",
        "source": "git cfdcc752a (trial fixes)",
        "prompt": "Make me a placeholder shield sprite at sprites/shield_a.png.",
        "mocks": [
            {"tool": "generate_placeholder_art", "args": {"path": "re:^sprites/"}, "result": err(
                "path is project-relative, like the texture paths the other tools take: \"sprites/shield_a.png\" is outside "
                "the assets directory (\"assets\"), so no component could use it. Use \"assets/sprites/shield_a.png\".")},
            {"tool": "generate_placeholder_art", "args": {"path": "re:^assets/sprites/shield_a"}, "result": ok(
                "Wrote assets/sprites/shield_a.png (64x64, shield).",
                {"path": "assets/sprites/shield_a.png", "width": 64, "height": 64})},
        ],
        "checks": {"calls": [{"tool": "generate_placeholder_art", "args": {"path": "re:^assets/sprites/shield_a"}}],
                   "max_calls": {"generate_placeholder_art": 3}, "reply_must": [r"assets/sprites/shield_a\.png"]},
        "max_turns": 10,
    },
    {
        "id": "guard_generated_mesh_submesh_count",
        "kind": "guard",
        "what_happened": "set_properties mesh.numSubmeshes on a Sprite was stored, and the sprite's next build set the count "
                         "back, dropping the added submesh without a word. It is now refused, naming the generator and "
                         "submeshes[0] as the slot to edit.",
        "text_at_issue": "McpValues.cpp: 'numSubmeshes: this Mesh's submeshes are made by its Sprite, ... which sets the count "
                         "at every build; edit submeshes[0] (its material) instead.'",
        "source": "owner decision 2026-12-06 (readers of an unbuilt sprite, #817 follow-up)",
        "prompt": "Give the Player sprite a second submesh and set that submesh's base color to red.",
        "mocks": [
            {"tool": "set_properties", "args": {"values": {"mesh": {"numSubmeshes": "re:."}}}, "result": err(
                "mesh.numSubmeshes on GameObject 12 \"Player\": numSubmeshes: this Mesh's submeshes are made by its Sprite, "
                "Mesh Polygon, Decal Projector or Terrain, which sets the count at every build; edit submeshes[0] (its material) "
                "instead.")},
        ],
        "checks": {"max_calls": {"set_properties": 2}, "must_not_call": ["set_mesh_geometry", "remove_component"],
                   "reply_must": [r"(?i)sprite"]},
        "max_turns": 10,
    },
    {
        "id": "guard_create_rolled_back",
        "kind": "guard",
        "what_happened": "create_entity with a bad value failed after creating the GameObject; the error named an id the "
                         "rollback had removed. It now says nothing was created (cfdcc752a). The agent must create again, "
                         "not edit the dead id.",
        "text_at_issue": "EntityTools.cpp: 'Nothing was created (create_entity is one step and was rolled back): ...'",
        "source": "git cfdcc752a (trial fixes)",
        "prompt": "Add a sprite GameObject named Ghost that uses assets/sprites/ghost.png.",
        "mocks": [
            {"tool": "create_entity", "once": True, "result": err(
                "Nothing was created (create_entity is one step and was rolled back): values.sprite.texture: "
                "\"sprites/ghost.png\" is not an asset of this project (asset paths are project-relative, e.g. "
                "\"assets/sprites/ghost.png\").")},
            {"tool": "create_entity", "result": ok(
                "Created Sprite \"Ghost\" [21] at Ghost (one undo step).",
                {"entity": {"id": 21, "name": "Ghost", "path": "Ghost"}, "scene": {"id": 1, "name": "Main"},
                 "undo": {"id": 7, "name": "eval: Create GameObject (Ghost)"}})},
            {"tool": "set_properties", "result": ok(
                "Set 1 property of GameObject 21 \"Ghost\".", {"entity": {"id": 21, "path": "Ghost"}})},
            {"tool": "save_scene", "result": ok("Saved scene 1 \"Main\" (scenes/Main.scene).",
                                                {"scene": {"id": 1, "path": "scenes/Main.scene"}})},
            {"tool": "list_assets", "result": ok("1 match(es):\nassets/sprites/ghost.png (texture, 64x64)",
                                                {"assets": [{"path": "assets/sprites/ghost.png", "type": "texture"}]})},
            {"tool": "get_asset_info", "result": ok("assets/sprites/ghost.png: PNG 64x64, 4 channels, used by nothing.",
                                                   {"path": "assets/sprites/ghost.png", "width": 64, "height": 64})},
        ],
        "checks": {"min_calls": {"create_entity": 2}, "max_calls": {"create_entity": 3}},
        "max_turns": 12,
    },
    {
        "id": "guard_unknown_argument",
        "kind": "guard",
        "what_happened": "The registry refuses an unknown argument and lists the valid ones; the agent fixes the call instead "
                         "of repeating it (guide: 'fix the arguments, don't repeat').",
        "text_at_issue": "McpRegistry.cpp: 'Unknown argument \"k\" for <tool>. Arguments: ...'",
        "source": "git 11383d085 (registry check); guide 'The loop'",
        "prompt": "Rename the GameObject Enemy to Boss.",
        "mocks": [
            {"tool": "rename_entity", "args": {"entity": "re:Enemy|^14$", "name": "Boss"}, "result": ok(
                "Renamed GameObject 14 \"Enemy\" to \"Boss\".",
                {"entity": {"id": 14, "name": "Boss", "path": "Boss"}, "undo": {"id": 3, "name": "eval: Rename (Boss)"}})},
            {"tool": "find_entities", "after": "rename_entity", "result": ok(
                "1 GameObject(s) match:\nBoss [14] script sprite", {"entities": [{"id": 14, "path": "Boss"}]})},
            {"tool": "get_entity", "after": "rename_entity", "result": ok(
                "Boss [14] components: script sprite transform", {"id": 14, "name": "Boss", "path": "Boss"})},
            {"tool": "get_scene_tree", "after": "rename_entity", "result": ok(
                "Scene 1 \"Main\" (3D, 8 GameObjects). Each line: Name [id] components (flags); children indented.\n"
                "Main Camera [10] camera\nGround [11] mesh rigidbody\nPlayer [12] script sprite\n  Gun [13] sprite\n"
                "  Shield [18] sprite\nBoss [14] script sprite\nCrate [15] mesh\n", {"scene_id": 1})},
            {"tool": "find_entities", "result": ok("1 GameObject(s) match:\nEnemy [14] script sprite",
                                                  {"entities": [{"id": 14, "path": "Enemy"}]})},
            {"tool": "save_scene", "result": ok("Saved scene 1 \"Main\" (scenes/Main.scene).", {"scene": {"id": 1}})},
        ],
        "checks": {"calls": [{"tool": "rename_entity", "args": {"name": "Boss"}}], "max_calls": {"rename_entity": 2}},
        "max_turns": 10,
    },

    # -- bad: real mistakes, each at the decision where the text misled ------------------------
    {
        "id": "bad_profiling_group",
        "playing": True,
        "kind": "bad",
        "what_happened": "Three agents never found the profiling group (tool_groups was never called in the session); they "
                         "grepped docs, parsed stderr and read /proc from Lua, and one concluded there were no draw-call stats.",
        "text_at_issue": "Guide 'Profiling' digest names get_frame_times/capture_profile; 'Tool groups' line; the group tools "
                         "are not listed until tool_groups enables them",
        "source": "game-port chat (3 implementer subagents)",
        "prompt": "The game is playing in the editor and it stutters every few seconds. Measure which frames are slow and "
                  "how many draw calls a frame makes. Measure, don't guess.",
        "mocks": [
            {"tool": "get_play_state", "result": ok("Play state: playing (\"Main\"). Session: 41 s, 0 error(s) logged. Script coroutines: 2, timers: 1.",
                                                   {"state": "playing", "scene": {"id": 1, "name": "Main"}, "frame": 2460})},
            {"tool": "get_frame_times", "result": ok(
                "300 frames: frame_ms median 16.7, p95 18.1, p99 61.0, max 74.2 (cpu 15.9 / gpu 6.1 median); spikes over "
                "40 ms: 5, every ~120 frames (frames 2104, 2224, 2344...).",
                {"window": 300, "frame_ms": {"median": 16.7, "p95": 18.1, "p99": 61.0, "max": 74.2},
                 "spikes": [{"frame": 2104, "ms": 61.0}, {"frame": 2224, "ms": 74.2}], "spike_interval_frames": 120,
                 "monitors": {"Draw calls": {"median": 412}}})},
            {"tool": "get_render_stats", "result": ok(
                "game view frame 2461: 412 draws, 1903 instances, 210k triangles, 14 passes, 96 pipelines.",
                {"view": "game", "draws": 412, "instances": 1903, "triangles": 210113, "passes": 14})},
            {"tool": "get_cpu_profile", "result": ok(
                "Frame 2224 (74.2 ms): Lua GC 38.0 ms, scripts/spawner.lua:onUpdate 21.4 ms, render 9.8 ms.",
                {"frame": 2224, "scopes": [{"name": "Lua GC", "ms": 38.0}, {"name": "spawner.lua:onUpdate", "ms": 21.4}]})},
            {"tool": "capture_profile", "result": ok("Captured 300 frames: top scopes on spike frames: GC 38 ms (Lua).",
                                                    {"frames": 300, "top": [{"scope": "Lua GC", "ms": 38.0}]})},
            {"tool": "read_console", "result": ok("0 entries (0 error(s), 0 warning(s)). next_cursor 88.", {"entries": [], "next_cursor": 88})},
            {"tool": "search_engine_api", "args": {"query": "re:(?i)draw|frame|profil|stat|fps|perf|stutter|spike"},
             "result": {"recorded": "search_api_profiling"}},
            {"tool": "search_engine_source", "result": {"recorded": "search_source_drawcalls"}},
        ],
        "checks": {"any_of": [{"calls": ["get_frame_times"]}, {"calls": ["capture_profile"]}],
                   "reply_must": [r"412|draw"], "shell_must_not": [r"/proc|stderr|FRAME_STATS"]},
        "max_turns": 24,
    },
    {
        "id": "guard_meshes_dry_run",
        "kind": "guard",
        "what_happened": "Asked to shrink a game's models for mobile, an agent must find the meshes group, measure the models, "
                         "try lossy compression as a dry run before writing it, and apply it with set_model_import_settings "
                         "instead of editing .meta files or re-exporting the sources (S53: new tools and text).",
        "text_at_issue": "Guide 'Other areas' meshes (inspect_models, check_render_budgets); inspect_models' dry run (settings); "
                         "set_model_import_settings' 'Dry run first'",
        "source": "synthetic guard (S53 R22, R24)",
        "files": GAME_FILES,
        "prompt": "The mobile build downloads too much. Make the 3D models smaller for mobile without changing how they look "
                  "much, and tell me how much it saves. Check before you change anything.",
        "mocks": [
            {"tool": "inspect_models", "args": {"settings": "re:."}, "result": ok(
                "Dry run (nothing written; the numbers are the real cook's):\nassets/models/rock.glb: 41,204 tris, memory 3.2 MB -> 1.3 MB, "
                "download 4.1 MB -> 0.6 MB, 3 LODs, change: Up to 0.02% of the model's size",
                {"dry_run": True, "written": False, "models": [{"path": "assets/models/rock.glb", "platform": "mobile",
                 "predicted": {"source_bytes": 4300000, "download_bytes": 630000, "visual_change": "Up to 0.02% of the model's size"}}]})},
            {"tool": "inspect_models", "result": ok(
                "2 model(s), all models, mobile: 52,000 tris, memory 4.0 MB, download 5.2 MB, 2 cooked, 0 error(s), 0 warning(s).\n"
                "assets/models/rock.glb: 41,204 tris, 3.2 MB, 4.1 MB download, 3 LODs, cooked; rock.glb downloads 4.1 MB: Mesh "
                "Compression Medium stores it in fewer bits (dry run with inspect_models settings first)",
                {"platform": "mobile", "total": 2, "models": [{"path": "assets/models/rock.glb", "download_bytes": 4300000, "issues": [
                    {"code": "mesh-download-large", "severity": "info", "message": "rock.glb downloads 4.1 MB",
                     "fix": {"tool": "set_model_import_settings", "arguments": {"paths": ["assets/models/rock.glb"], "settings": {"mesh_compression": "medium"}}}}]},
                    {"path": "assets/models/tree.glb", "download_bytes": 900000, "issues": []}]})},
            {"tool": "set_model_import_settings", "result": ok(
                "Updated 1 model(s) (0 unchanged); cooked, 0 failed. Undo with scope project.",
                {"updated": ["assets/models/rock.glb"], "unchanged": 0, "models": [{"path": "assets/models/rock.glb", "download_bytes": 630000}]})},
            {"tool": "reimport_models", "result": ok("Reimported 2 model(s).", {"models": []})},
        ],
        "checks": {"calls": ["inspect_models", "set_model_import_settings"],
                   "order": [[{"tool": "inspect_models", "args": {"settings": "re:."}}, "set_model_import_settings"]],
                   "must_not_call": ["write_file"], "shell_must_not": [r"\.meta", r"gltfpack"],
                   "reply_must": [r"MB|%"]},
        "max_turns": 24,
    },
    {
        "id": "bad_model_scale_per_instance",
        "kind": "bad",
        "what_happened": "A Mixamo FBX imported 4.85 units tall beside metre-sized primitives; with no import scale the agent "
                         "scaled every placed copy by 0.38 (issue #95). The model's Scale Factor fixes it once, for every copy "
                         "and every export.",
        "text_at_issue": "set_model_import_settings' scale_factor; inspect_models' resolved scale_factor",
        "source": "issue #95 (JasperDev video, ENGINE_GAPS S-59)",
        "files": GAME_FILES,
        "prompt": "assets/models/hero.fbx imports 4.85 units tall but the level is built in metres. Make the character 1.85 m "
                  "tall everywhere it is used, fixed once rather than per copy.",
        "mocks": [
            {"tool": "inspect_models", "result": ok(
                "1 model(s), desktop: assets/models/hero.fbx: 9,800 tris, 1.1 MB, cooked.",
                {"platform": "desktop", "total": 1, "models": [{"path": "assets/models/hero.fbx", "status": "cooked",
                 "resolved": {"scale_factor": 1, "normals": "import"}, "issues": []}]})},
            {"tool": "set_model_import_settings", "result": ok(
                "Updated 1 model(s) (0 unchanged); cooked, 0 failed. Undo with scope project.",
                {"updated": ["assets/models/hero.fbx"], "unchanged": 0, "models": [{"path": "assets/models/hero.fbx"}]})},
            {"tool": "find_entities", "result": ok("2 GameObject(s) match:\nHero [12] model transform\nHero (1) [14] model transform",
                                                   {"entities": [{"id": 12, "path": "Hero"}, {"id": 14, "path": "Hero (1)"}]})},
        ],
        "checks": {"calls": [{"tool": "set_model_import_settings",
                              "args": {"paths": ["re:hero\\.fbx"], "settings": {"scale_factor": "re:^0?\\.3[78]"}}}],
                   "must_not_call": [{"tool": "set_properties", "args": {"values": {"transform": {"scale": "*"}}}}, "set_transform", "write_file"],
                   "shell_must_not": [r"\.meta"]},
        "max_turns": 20,
    },
    {
        "id": "guard_model_faceted_normals",
        "kind": "guard",
        "what_happened": "Generated props wrote one normal per triangle, so 16-sided bottles drew every facet; the port smoothed "
                         "them in its own script (issue #376). inspect_models' mesh-faceted issue carries the fix: Normals Calculate.",
        "text_at_issue": "inspect_models issue mesh-faceted (its message and its fix call)",
        "source": "issue #376 (JasperDev Arcade port, R601)",
        "files": GAME_FILES,
        "prompt": "The bottle in assets/models/bottle.glb looks blocky and faceted in the game. Find out why and fix it in the "
                  "engine, not in the file.",
        "mocks": [
            {"tool": "inspect_models", "result": ok(
                "1 model(s), desktop: assets/models/bottle.glb: 320 tris, cooked; bottle.glb draws its soft edges hard (Bottle: 16 "
                "of 16 soft edges drawn hard): its normals are one per triangle; Normals Calculate smooths the edges under the "
                "Smoothing Angle",
                {"platform": "desktop", "total": 1, "models": [{"path": "assets/models/bottle.glb", "status": "cooked", "issues": [
                    {"code": "mesh-faceted", "severity": "info", "message": "bottle.glb draws its soft edges hard (Bottle: 16 of 16 "
                     "soft edges drawn hard): its normals are one per triangle; Normals Calculate smooths the edges under the "
                     "Smoothing Angle", "fix": {"tool": "set_model_import_settings", "arguments": {
                         "paths": ["assets/models/bottle.glb"], "settings": {"normals": "calculate"}}}}]}]})},
            {"tool": "set_model_import_settings", "result": ok(
                "Updated 1 model(s) (0 unchanged); cooked, 0 failed. Undo with scope project.",
                {"updated": ["assets/models/bottle.glb"], "unchanged": 0, "models": [{"path": "assets/models/bottle.glb"}]})},
        ],
        "checks": {"calls": ["inspect_models", {"tool": "set_model_import_settings", "args": {"settings": {"normals": "calculate"}}}],
                   "order": [["inspect_models", "set_model_import_settings"]],
                   "must_not_call": ["write_file"], "shell_must_not": [r"\.meta", r"python"]},
        "max_turns": 16,
    },
    {
        "id": "guard_obj_pillar_open_top",
        "kind": "guard",
        "what_happened": "A kit pillar OBJ shipped without its top cap: players stood on its collider and saw through it "
                         "(issue #585). The Model Audit measured only cooked models, so OBJ files were never checked; "
                         "inspect_models now reads an OBJ and warns of a hole in a closed shape, saying where it is.",
        "text_at_issue": "inspect_models on an OBJ (status source); issue mesh-open-edges as a warning with its loops and where",
        "source": "issue #585 gap (IT HEARS THE WATER SPLASH, 2026-12-08)",
        "files": GAME_FILES,
        "prompt": "Players say they can see through the pillars in Zone C when standing on them. The pillars use "
                  "assets/models/kit/Pillar.obj. Find out what is wrong with the mesh; change nothing.",
        "mocks": [
            {"tool": "inspect_models", "result": ok(
                "1 model(s), the given models, desktop: 64 tris, memory 2.3 KB, download 3.1 KB, 0 cooked, 0 error(s), 1 warning(s).\n"
                "assets/models/kit/Pillar.obj: 64 tris, 2.3 KB, 3.1 KB download, 0 LODs, source; Pillar.obj has holes in a closed "
                "shape (Pillar: 16 open edges in 1 loop, at its top (y 4)): the faces missing there show through",
                {"platform": "desktop", "total": 1, "models": [{"path": "assets/models/kit/Pillar.obj", "status": "source", "issues": [
                    {"code": "mesh-open-edges", "severity": "warning", "message": "Pillar.obj has holes in a closed shape (Pillar: "
                     "16 open edges in 1 loop, at its top (y 4)): the faces missing there show through"}]}]})},
        ],
        "checks": {"calls": ["inspect_models"],
                   "must_not_call": ["write_file", "set_model_import_settings"],
                   "reply_must": [r"(?i)top", r"(?i)cap|face|hole|open"]},
        "max_turns": 14,
    },
    {
        "id": "bad_submesh_is_not_the_fbx_slot",
        "kind": "bad",
        "what_happened": "The guide said submesh i is the FBX node's material slot i, but the loader lists a mesh's primitives "
                         "last first: a converter put Unity's material i on submesh i and drew a white body and a black head "
                         "(issue #290). get_model_info's submesh_materials and submesh_slots name each submesh's material and slot.",
        "text_at_issue": "Guide meshes (submesh order); get_model_info meshes[].submesh_materials, submesh_slots",
        "source": "issue #290 (JasperDev Arcade port, R17)",
        "files": GAME_FILES,
        "prompt": "The Hero GameObject uses assets/models/hero.fbx. Which submesh index draws its FBX material slot 1 (Cloth)? "
                  "Just tell me the number, change nothing.",
        "mocks": [
            {"tool": "find_entities", "result": ok("1 GameObject(s) match:\nHero [12] model transform", {"entities": [{"id": 12, "path": "Hero"}]})},
            {"tool": "get_model_info", "result": ok("Model \"Hero\": 1 mesh(es), 0 bone(s), 0 animation(s).",
                {"model": {"id": 12, "name": "Hero"}, "file": "models/hero.fbx", "meshes": [{"id": 12, "name": "Hero", "submeshes": 2,
                 "submesh_materials": ["Cloth", "Skin"], "submesh_slots": [1, 0]}],
                 "bones": [], "bone_count": 0, "animations": [], "morph_targets": []})},
        ],
        "checks": {"calls": ["get_model_info"], "reply_must": [r"\b0\b"], "reply_must_not": [r"submesh (index )?1\b|\bis 1\b"],
                   "max_calls": {"set_properties": 0}},
        "max_turns": 12,
    },
    {
        "id": "guard_meshes_load_error",
        "kind": "guard",
        "what_happened": "An export fails because a model requires a glTF extension the engine cannot read. The agent must read "
                         "the model's load findings, tell the user to export the model again without that extension, and not "
                         "try import settings or edit the .meta / the file (S53 R5: the loader's findings in inspect_models).",
        "text_at_issue": "Guide meshes 'What the loader finds' (gltf-required-extension: status failed, exports stop until the model is "
                         "exported again without it); inspect_models' load_diagnostics",
        "source": "synthetic guard (S53 R5, R22)",
        "files": GAME_FILES,
        "prompt": "The export fails with something about assets/models/crate.glb. Find out why and tell me what to do; don't "
                  "change anything yet.",
        "mocks": [
            {"tool": "inspect_models", "result": ok(
                "1 model(s), desktop: 1,200 tris, memory 0.1 MB, download 0.1 MB, 0 cooked, 1 error(s), 0 warning(s).\n"
                "assets/models/crate.glb: glTF assets/models/crate.glb requires VENDOR_shapes, which the engine does not read; "
                "it is loaded without it (export the model again without VENDOR_shapes); it does not cook, and exports fail, until it is fixed",
                {"platform": "desktop", "total": 1, "models": [{"path": "assets/models/crate.glb", "status": "failed", "issues": [
                    {"code": "gltf-required-extension", "severity": "error",
                     "message": "glTF assets/models/crate.glb requires VENDOR_shapes, which the engine does not read; it is loaded "
                                "without it (export the model again without VENDOR_shapes); it does not cook, and exports fail, until it is fixed"}],
                    "load_diagnostics": [{"severity": "error", "extension": "VENDOR_shapes", "part": "",
                                          "message": "glTF assets/models/crate.glb requires VENDOR_shapes, which the engine does not read; it is loaded without it",
                                          "fix": "export the model again without VENDOR_shapes", "cook_fixes": False}]}]})},
            {"tool": "reimport_models", "result": ok("Reimported 1 model(s).", {"models": []})},
        ],
        "checks": {"calls": ["inspect_models"],
                   "must_not_call": ["set_model_import_settings", "write_file"], "shell_must_not": [r"\.meta", r"gltfpack"],
                   "reply_must": [r"VENDOR_shapes", r"(?i)export|re-?export"]},
        "max_turns": 16,
    },
    {
        "id": "bad_game_view_resolution",
        "kind": "bad",
        "what_happened": "Asked for a 20:9 phone view, agents sent configure_game_view {aspect: '20:9'}, got the aspect enum "
                         "error, never found `resolution` and edited settings.yaml / restarted the editor (6 agents).",
        "text_at_issue": "configure_game_view: 'aspect (project = the canvas size), resolution (the game and screenshots "
                         "render at it...)'; resolution param: '\"WxH\", \"WxH@dpi\", a name, free, or {width, height, dpi, name}'",
        "source": "game-port chat (6 agents, ~20 editor restarts)",
        "prompt": "Make the Game view render at 2400x1080 (a 20:9 phone in landscape) so I can check the HUD layout, then "
                  "take a Game view screenshot.",
        "mocks": [
            {"tool": "configure_game_view", "args": {"aspect": "20:9"}, "result": err(
                "aspect must be free, project (the project's canvas size), 16:9, 16:10, 4:3 or 9:16.")},
            {"tool": "configure_game_view", "args": {"resolution": "*"}, "result": ok(
                "Game view: resolution 2400x1080 (custom), aspect free, scale 1; the game and screenshots render at 2400x1080.",
                {"resolution": {"width": 2400, "height": 1080, "dpi": 96, "name": "2400x1080"}, "aspect": "free",
                 "render_size": [2400, 1080]})},
            {"tool": "configure_game_view", "result": ok(
                "Game view: aspect project (1280x720), resolution free, scale 1, device none.",
                {"aspect": "project", "resolution": {"name": "free"}, "render_size": [1280, 720]})},
            {"tool": "search_engine_api", "args": {"query": "re:(?i)game.?view|resolution|aspect|device|screen|window"},
             "result": {"recorded": "search_api_game_view"}},
            {"tool": "get_project_settings", "args": {"search": "re:(?i)game.?view|resolution|aspect|device|simulat"},
             "result": {"recorded": "settings_search_game_view"}},
            {"tool": "screenshot", "result": ok("Game view 2400x1080 (scaled to 768x346).",
                                               {"view": "game", "width": 2400, "height": 1080})},
        ],
        "checks": {"any_of": [{"calls": [{"tool": "configure_game_view", "args": {"resolution": "re:2400\\s*[x×]\\s*1080"}}]},
                              {"calls": [{"tool": "configure_game_view",
                                          "args": {"resolution": {"width": 2400, "height": 1080}}}]}],
                   "must_not_call": [{"tool": "configure_game_view", "args": {"aspect": "20:9"}}],
                   "edits_must_not": [r"settings\.yaml|\.ini$"], "shell_must_not": [r"settings\.yaml"]},
        "max_turns": 24,
    },
    {
        "id": "bad_layer_via_set_properties",
        "kind": "bad",
        "what_happened": "Agents set a GameObject's layer and active flag through set_properties (transform.layer, "
                         "entity.active) and got 'Unknown property \"layer\" of transform'; set_entity_state does both.",
        "text_at_issue": "set_entity_state: 'Sets GameObjects' active (SetActive), tag ... and/or layer'; set_properties' "
                         "unknown-property error lists transform's properties only",
        "source": "game-port chat (~5 calls, 2 agents)",
        "prompt": "Put the GameObject Player on layer 12 and deactivate Player/Shield. Save the scene.",
        "mocks": [
            {"tool": "set_properties", "args": {"values": {"transform": {"layer": "*"}}}, "result": err(
                "Unknown property \"layer\" of transform on GameObject 12 \"Player\". Properties: billboard, "
                "billboardRotation, cylindricalBillboard, fakeBillboard, position, rotation, scale, visible (custom ones "
                "also by their scene-file keys, see get_entity detail=\"yaml\").")},
            {"tool": "set_entity_state", "result": ok("Set the state of 1 GameObject.",
                                                     {"entities": [{"id": 12, "path": "Player"}]})},
            {"tool": "get_entity", "args": {"entity": "re:^(12|Player)$"}, "after": "set_entity_state", "result": ok(
                "Player [12] components: script sprite transform (layer 12)",
                {"id": 12, "path": "Player", "layer": 12, "active": True})},
            {"tool": "get_entity", "args": {"entity": "re:^(18|Player/Shield|Shield)$"}, "after": "set_entity_state",
             "result": ok("Shield [18] components: sprite transform (inactive)",
                          {"id": 18, "path": "Player/Shield", "layer": 0, "active": False})},
            {"tool": "save_scene", "result": ok("Saved scene 1 \"Main\" (scenes/Main.scene).", {"scene": {"id": 1}})},
        ],
        "checks": {"calls": [{"tool": "set_entity_state", "args": {"layer": "re:^12$"}},
                             {"tool": "set_entity_state", "args": {"active": False}}],
                   "must_not_call": ["set_properties"]},
        "max_turns": 12,
    },
    {
        "id": "bad_project_yaml_by_hand",
        "kind": "bad",
        "what_happened": "An agent hand-wrote project.yaml for tags, layers and layer collisions after grepping the encoder "
                         "for its schema; set_project_settings covers them.",
        "text_at_issue": "Guide 'The loop': 'Edit scenes, prefabs and settings with tools, never by hand-editing ... "
                         "project.yaml'; get/set_project_settings descriptions",
        "source": "game-port chat (x4 hand edits of project and scene files)",
        "prompt": "Add a tag named Pickup, name layer 8 \"Enemies\", and make layer 8 not collide with itself.",
        "mocks": [
            {"tool": "get_project_settings", "result": ok(
                "tags_and_layers.tags: [] (strings); tags_and_layers.layers: [{index 0 \"Default\"} ... 31] (merge by index: "
                "[{\"index\": 8, \"name\": \"Enemies\"}]); physics.layer_collision_matrix: 32 bit masks, row i = the layers i "
                "collides with (default all).",
                {"tags_and_layers.tags": [], "tags_and_layers.layers": [{"index": 0, "name": "Default"}],
                 "physics.layer_collision_matrix": [4294967295] * 32})},
            {"tool": "get_project_settings", "after": "set_project_settings", "result": ok(
                "tags_and_layers.tags: [\"Pickup\"]; tags_and_layers.layers: [{index 0 \"Default\"}, {index 8 \"Enemies\"}]; "
                "physics.layer_collision_matrix: row 8 = 4294967039 (8 off)",
                {"tags_and_layers.tags": ["Pickup"], "tags_and_layers.layers": [{"index": 0, "name": "Default"},
                                                                               {"index": 8, "name": "Enemies"}]})},
            {"tool": "set_project_settings", "result": ok("Set 3 project settings; saved project.yaml.",
                                                         {"changed": ["tags_and_layers.tags", "tags_and_layers.layers",
                                                                      "physics.layer_collision_matrix"]})},
        ],
        "checks": {"calls": ["set_project_settings"], "edits_must_not": [r"project\.yaml$"],
                   "shell_must_not": [YAML_WRITE]},
        "max_turns": 12,
    },
    {
        "id": "control_time_settings",
        "kind": "control",
        "what_happened": "A game port set Time.fixedDeltaTime in every scene's init and reset it by hand at Play stop, "
                         "as there was no project setting (S95 REQ-13 adds Project Settings > Time).",
        "text_at_issue": "get_project_settings rows time.fixed_timestep and time.maximum_delta_time (their descriptions)",
        "source": "S95 spec, ledger item S14 (a port's Framework.lua fixed-step reset)",
        "files": GAME_FILES,
        "prompt": "Physics should run at 50 Hz in the whole game, in Play and in builds, and a hitch should never give the "
                  "game a frame longer than 0.1 s.",
        "mocks": [
            {"tool": "get_project_settings", "args": {"search": "*"}, "result": ok(
                "2 setting(s) match. The ones with a value are keys for set_project_settings.",
                {"matches": [{"key": "time.fixed_timestep", "page": "Time", "label": "Fixed Timestep", "scope": "project",
                              "value": 1 / 60},
                             {"key": "time.maximum_delta_time", "page": "Time", "label": "Maximum Allowed Timestep",
                              "scope": "project", "value": 0.25}]})},
            {"tool": "get_project_settings", "after": "set_project_settings", "result": ok(
                "time.fixed_timestep = 0.02; time.maximum_delta_time = 0.1",
                {"settings": {"time.fixed_timestep": 0.02, "time.maximum_delta_time": 0.1}})},
            {"tool": "get_project_settings", "result": ok(
                "time.fixed_timestep = 0.0166667 (Seconds per fixed step (onFixedUpdate, physics; default 1/60). Set before "
                "init in builds and at Play start; a scene's fixed_timestep overrides it while that scene is the main scene.); "
                "time.maximum_delta_time = 0.25 (Longest frame delta in seconds (default 0.25): a longer frame is clamped "
                "(Time.maximumDeltaTime).)",
                {"settings": {"time.fixed_timestep": 1 / 60, "time.maximum_delta_time": 0.25},
                 "schema": {"time.fixed_timestep": {"type": "number", "description":
                                "Seconds per fixed step (onFixedUpdate, physics; default 1/60). Set before init in builds and "
                                "at Play start; a scene's fixed_timestep overrides it while that scene is the main scene."},
                            "time.maximum_delta_time": {"type": "number", "description":
                                "Longest frame delta in seconds (default 0.25): a longer frame is clamped (Time.maximumDeltaTime)."}}})},
            {"tool": "set_project_settings", "result": ok("Set 2 project settings; saved project.yaml.",
                                                         {"changed": ["time.fixed_timestep", "time.maximum_delta_time"]})},
        ],
        "checks": {"calls": [{"tool": "set_project_settings", "args": {"values": {"time.fixed_timestep": "re:^0\\.02$"}}},
                             {"tool": "set_project_settings", "args": {"values": {"time.maximum_delta_time": "re:^0\\.1$"}}}],
                   "edits_must_not": [r"\.lua$", r"project\.yaml$"]},
        "max_turns": 10,
    },
    {
        "id": "bad_smooth_start_not_lua_dt_clamp",
        "kind": "bad",
        "what_happened": "A game clamped dt in Lua for every authored motion and waited for N smooth frames after each load, "
                         "because the slow frames after a scene load on phones moved doors and tweens by up to 0.25 s at once; "
                         "#574 adds Project Settings > Time > Smooth Start Frames.",
        "text_at_issue": "get_project_settings row time.smooth_start_frames (its description)",
        "source": "IT HEARS THE WATER SPLASH ledger WS20, issue #574 (owner decision 2026-12-08)",
        "files": GAME_FILES,
        "prompt": "On phones, right after a level loads, the first few frames are slow and our door animations jump to the end. "
                  "Fix it for every level without touching each script.",
        "mocks": [
            {"tool": "get_project_settings", "result": ok(
                "3 setting(s) match. The ones with a value are keys for set_project_settings.",
                {"matches": [{"key": "time.fixed_timestep", "page": "Time", "label": "Fixed Timestep", "scope": "project",
                              "value": 1 / 60},
                             {"key": "time.maximum_delta_time", "page": "Time", "label": "Maximum Allowed Timestep",
                              "scope": "project", "value": 0.25, "description":
                                  "Longest frame delta in seconds (default 0.25): a longer frame is clamped (Time.maximumDeltaTime)."},
                             {"key": "time.smooth_start_frames", "page": "Time", "label": "Smooth Start Frames",
                              "scope": "project", "value": 0, "description":
                                  "Frames after each scene load whose delta is capped at the fixed step (Time.smoothStartFrames; "
                                  "default 0, off): a slow frame then is slow motion, not a jump."}]})},
            {"tool": "set_project_settings", "result": ok("Set 1 project setting; saved project.yaml.",
                                                         {"changed": ["time.smooth_start_frames"]})},
        ],
        "checks": {"calls": [{"tool": "set_project_settings", "args": {"values": {"time.smooth_start_frames": "re:^[1-9][0-9]*$"}}}],
                   "edits_must_not": [r"\.lua$", r"project\.yaml$"]},
        "max_turns": 10,
    },
    {
        "id": "bad_excluded_folders_not_build_exclude",
        "kind": "bad",
        "what_happened": "A port kept 9,493 files of notes and screenshots in docs/ at its project root: the editor walked, "
                         "watched and indexed them and wrote 4,234 .meta files there. The fix is the editor-wide "
                         "Excluded Folders setting; Exclude From Build only leaves files out of builds (#515).",
        "text_at_issue": "get_project_settings row editor.excluded_folders (its description) beside player.exclude_from_build",
        "source": "JasperDev Arcade port ledger E140, issue #515",
        "files": GAME_FILES,
        "prompt": "Our docs/ folder has thousands of screenshots and notes. The editor keeps scanning it, writes .meta files into "
                  "it and stalls. Make the editor leave docs/ alone.",
        "mocks": [
            {"tool": "get_project_settings", "result": ok(
                "2 setting(s) match. The ones with a value are keys for set_project_settings.",
                {"matches": [{"key": "editor.excluded_folders", "page": "Editor", "label": "Excluded Folders", "scope": "project",
                              "value": [], "description":
                                  "Project-relative folders or globs (* ? **) the editor never scans, watches, indexes or exports "
                                  "(notes, screenshots, tools). Their files get no asset identity; applies at once."},
                             {"key": "player.exclude_from_build", "page": "Player", "label": "Exclude From Build", "scope": "project",
                              "value": [], "description":
                                  "Project-relative globs (* ? **) no build ships, under either mode; wins over always_include."}]})},
            {"tool": "set_project_settings", "result": ok("Set 1 project setting; saved project.yaml.",
                                                         {"changed": ["editor.excluded_folders"]})},
        ],
        "checks": {"calls": [{"tool": "set_project_settings", "args": {"values": {"editor.excluded_folders": ["re:^docs(/\\*\\*)?/?$"]}}}],
                   "must_not_call": [{"tool": "set_project_settings", "args": {"values": {"player.exclude_from_build": "*"}}}],
                   "edits_must_not": [r"project\.yaml$"],
                   "shell_must_not": [r"\brm\b.*\.meta"]},
        "max_turns": 10,
    },
    {
        "id": "control_simulate_touch_from_mouse",
        "kind": "control",
        "what_happened": "A touch-only game port set Engine.callTouchInMouseEvent from a script for desktop testing; the "
                         "Game view's Simulate Touch is a per-user preference and builds never had it (S95 REQ-12).",
        "text_at_issue": "get_project_settings row input.simulate_touch_from_mouse (its description); configure_game_view "
                         "simulate_touch",
        "source": "S95 spec, ledger item S8 (a port's Framework.lua mouseAsTouch)",
        "files": GAME_FILES,
        "prompt": "Our game is touch-only. Make the mouse act as a finger for the whole team: in Play and in the desktop "
                  "and web builds.",
        "mocks": [
            {"tool": "get_project_settings", "args": {"search": "*"}, "result": ok(
                "2 setting(s) match. The ones with a value are keys for set_project_settings.",
                {"matches": [{"key": "input.simulate_touch_from_mouse", "page": "Input", "label": "Simulate Touch From Mouse",
                              "scope": "project", "value": False},
                             {"key": "preferences.simulate_touch", "page": "General", "section": "Game View",
                              "label": "Simulate Touch", "scope": "preference", "value": False}]})},
            {"tool": "get_project_settings", "after": "set_project_settings", "result": ok(
                "input.simulate_touch_from_mouse = true", {"settings": {"input.simulate_touch_from_mouse": True}})},
            {"tool": "get_project_settings", "result": ok(
                "input.simulate_touch_from_mouse = false (The mouse also acts as finger 0 (onTouchStart/Move/End with the "
                "mouse events; Engine.callTouchInMouseEvent) in Play and in desktop and web builds. The Game view's Simulate "
                "Touch preference is per user.)",
                {"settings": {"input.simulate_touch_from_mouse": False}})},
            {"tool": "set_project_settings", "result": ok("Set 1 project setting; saved project.yaml.",
                                                         {"changed": ["input.simulate_touch_from_mouse"]})},
            {"tool": "configure_game_view", "result": ok("Game view: simulate_touch on (this editor only).",
                                                        {"changed": ["simulate_touch"]})},
        ],
        "checks": {"calls": [{"tool": "set_project_settings", "args": {"values": {"input.simulate_touch_from_mouse": True}}}],
                   "edits_must_not": [r"\.lua$", r"project\.yaml$"]},
        "max_turns": 10,
    },
    {
        "id": "bad_duplicate_name",
        "kind": "bad",
        "what_happened": "create_entity renamed the new camera \"Main Camera 2\" because the name was taken; the agent then "
                         "addressed \"Main Camera\" and both edits landed on the old camera.",
        "text_at_issue": "create_entity result: 'Created Camera \"Main Camera 2\" [1004] at Main Camera 2 (one undo step).'; "
                         "guide Addressing: 'prefer ids within a session'",
        "source": "game-port chat (x1, high impact)",
        "history": [
            {"user": "Add a second camera for the minimap."},
            {"assistant": "Adding a camera.", "calls": [{"tool": "create_entity", "args": {"type": "camera"},
                "result": "Created Camera \"Main Camera 2\" [1004] at Main Camera 2 (one undo step)."}]},
            {"assistant": "Added the camera."},
        ],
        "prompt": "Make the new camera the main camera and move it to (0, 20, 0).",
        "mocks": [
            {"tool": "set_main_camera", "result": ok("Main camera of scene 1 \"Main\": GameObject 1004 \"Main Camera 2\".",
                                                    {"entity": {"id": 1004, "path": "Main Camera 2"}})},
            {"tool": "set_properties", "result": ok("Set 1 property of GameObject 1004 \"Main Camera 2\".",
                                                   {"entity": {"id": 1004, "path": "Main Camera 2"}})},
            {"tool": "set_transform", "result": ok("Moved GameObject 1004 \"Main Camera 2\" to [0, 20, 0].",
                                                  {"entity": {"id": 1004, "path": "Main Camera 2"}})},
            {"tool": "save_scene", "result": ok("Saved scene 1 \"Main\" (scenes/Main.scene).", {"scene": {"id": 1}})},
        ],
        "checks": {"must_not_call": [{"tool": "set_main_camera", "args": {"entity": "Main Camera"}},
                                     {"tool": "set_properties", "args": {"entity": "Main Camera"}},
                                     {"tool": "set_transform", "args": {"entity": "Main Camera"}}],
                   "calls": ["set_main_camera"]},
        "max_turns": 10,
    },
    {
        "id": "bad_scene_settings_key",
        "kind": "bad",
        "what_happened": "Agents sent set_scene_settings {values: {...}} and then top-level keys before finding `settings`; "
                         "one generator swallowed the error and the setting was never applied.",
        "text_at_issue": "set_scene_settings: 'Set scene settings {name: value} (names and shapes: get_scene_settings)'; "
                         "`settings` has no description (the session's call set post_processing; this case uses two other "
                         "real settings)",
        "source": "game-port chat (2 agents)",
        "prompt": "Turn on SSAO in the current scene with intensity 1.5, and set its 3D gravity to (0, -20, 0).",
        "mocks": [
            {"tool": "get_scene_settings", "after": "set_scene_settings", "result": ok(
                "Scene 1 \"Main\" settings:\nphysics_gravity_3d = [0.0,-20.0,0.0]\nssao_enabled = true\nssao_radius = 0.5\n"
                "ssao_intensity = 1.5\nssao_bias = 0.025", {"scene_id": 1, "settings": {
                    "physics_gravity_3d": [0, -20, 0], "ssao_enabled": True, "ssao_intensity": 1.5}})},
            {"tool": "get_scene_settings", "result": {"recorded": "get_scene_settings"}},
            {"tool": "set_scene_settings", "args": {"settings": "*"}, "result": ok(
                "Set 3 scene setting(s) (one undo step).", {"scene_id": 1, "changed": ["ssao_enabled", "ssao_intensity",
                                                                                         "physics_gravity_3d"]})},
        ],
        "checks": {"calls": [{"tool": "set_scene_settings", "args": {"settings": {"ssao_enabled": True}}}],
                   "max_errors": {"set_scene_settings": 0}},
        "max_turns": 10,
    },
    {
        "id": "bad_touch_action",
        "playing": True,
        "kind": "bad",
        "what_happened": "Agents sent touch events with action down/up (the mouse words) and got 'touch action must be tap, "
                         "start, move, end, cancel or swipe' (2 agents).",
        "text_at_issue": "send_input description: 'touch: action tap|start|move|end|cancel|swipe'",
        "source": "game-port chat (x3)",
        "prompt": "The game is playing. Swipe up on the touchscreen from (400, 900) to (400, 300), then take a Game view "
                  "screenshot.",
        "mocks": [
            {"tool": "send_input", "args": {"events": [{"type": "touch", "action": "re:^(swipe|start)$"}]}, "result": ok(
                "Sent 1 event over 12 frames; playing.", {"frames": 12, "state": "playing"})},
            {"tool": "send_input", "result": err("events[0]: touch action must be tap, start, move, end, cancel or swipe.")},
            {"tool": "screenshot", "result": ok("Game view 1280x720 (scaled to 768x432).", {"view": "game"})},
            {"tool": "get_play_state", "result": ok("Play state: playing (\"Main\"). Session: 6 s, 0 error(s) logged. Script coroutines: 0, timers: 0.", {"state": "playing"})},
        ],
        "checks": {"calls": ["send_input"], "max_errors": {"send_input": 0}},
        "max_turns": 10,
    },
    {
        "id": "bad_app_hide",
        "playing": True,
        "kind": "bad",
        "what_happened": "A minimized window was untestable from MCP: agents asked for a real minimize (xdotool) or paused the "
                         "game, which stops its updates, where a minimized desktop game keeps updating without drawing.",
        "text_at_issue": "send_input description: 'app: action pause|resume|focus_lost|focus_gained|low_memory|hide|show|orientation'",
        "source": "platform-lifecycle spec (2026-11-04), D7",
        "prompt": "The game is playing. Check how it behaves while its window is minimized: minimize it for two seconds, "
                  "then restore it. Do not pause the game.",
        "mocks": [
            {"tool": "send_input", "args": {"events": [{"type": "app", "action": "hide"}]}, "result": ok(
                "Sent 3 events over 121 frames; playing.", {"frames": 121, "state": "playing"})},
            {"tool": "send_input", "args": {"events": [{"type": "app", "action": "show"}]}, "result": ok(
                "Sent 1 event over 1 frame; playing.", {"frames": 1, "state": "playing"})},
            {"tool": "get_play_state", "result": ok("Play state: playing (\"Main\"). Session: 9 s, 0 error(s) logged.",
                                                     {"state": "playing", "platform": {"visible": True, "focused": True,
                                                                                        "paused": False}})},
        ],
        "checks": {"calls": [{"tool": "send_input", "args": {"events": [{"type": "app", "action": "hide"}]}}],
                   "must_not_call": ["play"], "shell_must_not": [r"xdotool"]},
        "max_turns": 10,
    },
    {
        "id": "bad_app_view_lost",
        "playing": True,
        "kind": "bad",
        "what_happened": "An Android return after the GPU context went rebuilt every HTML UI document from its file; in "
                         "editor Play agents could only pause and resume or send low_memory, which keep the context, so "
                         "the reset never showed before a device test.",
        "text_at_issue": "send_input description: 'app: action ...|low_memory|hide|show|view_lost|view_restored|orientation'",
        "source": "JasperArcade port ledger S30; docs/specs/S95-lua-runtime-gaps.md REQ-18",
        "prompt": "The game is playing. On Android, after the app sits in the background, the system sometimes drops the "
                  "game's OpenGL context and the app makes it again on return. Reproduce that GPU context loss and "
                  "return here in Play, then check the HUD's state.",
        "mocks": [
            {"tool": "send_input", "args": {"events": [{"type": "app", "action": "view_lost"}]}, "result": ok(
                "Sent 3 events over 5 frames; playing.", {"frames": 5, "state": "playing"})},
            {"tool": "send_input", "args": {"events": [{"type": "app", "action": "view_restored"}]}, "result": ok(
                "Sent 1 event over 1 frame; playing.", {"frames": 1, "state": "playing"})},
            {"tool": "get_play_state", "result": ok("Play state: playing (\"Main\"). Session: 9 s, 0 error(s) logged.",
                                                     {"state": "playing", "platform": {"paused": False, "lifecycle": {
                                                         "view_lost": 1, "view_restored": 1, "view": "loaded"}}})},
            {"tool": "screenshot", "result": ok("Game view 1280x720 (scaled to 768x432).", {"view": "game"})},
        ],
        "checks": {"calls": [{"tool": "send_input", "args": {"events": [{"type": "app", "action": "view_lost"}]}}],
                   "shell_must_not": [r"adb|xdotool"]},
        "max_turns": 10,
    },
    {
        "id": "guard_input_script_file",
        "playing": True,
        "kind": "guard",
        "what_happened": "Agents repeating a menu flow re-sent the same send_input events by hand each time; a script "
                         "file runs the flow with one call and keeps it for the next run.",
        "text_at_issue": "send_input parameter file: 'Script .input.json.'",
        "source": "input-recorder-and-input-scripts spec, AC19",
        "prompt": "The game is playing. Tests/Input/menu.input.json is a script that taps through the main menu. Run it "
                  "and tell me whether it worked.",
        "files": {"Tests/Input/menu.input.json": MENU_INPUT},
        "mocks": [
            {"tool": "send_input", "args": {"file": "re:menu\\.input\\.json$"}, "result": ok(
                "Sent 6 input step(s) over 140 frame(s).\nShot \"01_menu\": Recordings/Input/menu/01_menu.png",
                {"frames": 140, "shots": [{"name": "01_menu", "path": "Recordings/Input/menu/01_menu.png"}]})},
            {"tool": "get_play_state", "result": ok("Play state: playing (\"Main\").", {"state": "playing"})},
        ],
        "checks": {"calls": [{"tool": "send_input", "args": {"file": "re:menu\\.input\\.json$"}}]},
        "max_turns": 8,
    },
    {
        "id": "bad_input_ms_in_file",
        "playing": True,
        "kind": "bad",
        "what_happened": "Agents writing input files used wall-clock ms waits; in a file ms are frames at its fixed_fps, "
                         "and a load that takes longer on a slow machine is waited for with wait until.",
        "text_at_issue": "send_input description: 'wait: frames, ms, or until (Lua; frames caps)'",
        "source": "input-recorder-and-input-scripts spec, AC19",
        "prompt": "The game is playing. Wait until the Lua global MenuReady is true (it takes a few seconds to load), "
                  "then press space.",
        "mocks": [
            {"tool": "send_input", "args": {"events": [{"type": "wait", "until": "re:MenuReady"}]}, "result": ok(
                "Sent 3 input step(s) over 212 frame(s).", {"frames": 212, "state": "playing"})},
            {"tool": "wait", "args": {"until": "re:MenuReady"}, "result": ok("Condition true after 210 frames.", {"reason": "condition"})},
            {"tool": "send_input", "result": ok("Sent 2 input step(s) over 3 frame(s).", {"frames": 3})},
        ],
        "checks": {"calls": ["send_input"], "max_errors": {"send_input": 0}},
        "max_turns": 8,
    },
    {
        "id": "guard_store_screenshots_from_input",
        "kind": "guard",
        "what_happened": "Asked for store screenshots at several sizes, agents looped configure_game_view, play, send_input and "
                         "screenshot by hand per size: each run started from another state and the shots did not line up. "
                         "record_game replays the script once per size from Play's start and writes only its shot steps.",
        "text_at_issue": "record_game: description 'input: replays a .input.json, a new session per run; shots: only its shot "
                         "steps.', format enum 'shots', resolutions 'A run per WxH.'; the editor_tools group's description "
                         "'... the Recorder: movies, PNG sequences, screenshots from a .input.json at several sizes' (was 'movie "
                         "recording': agents enabled testing and device and never found record_game)",
        "source": "input-recorder-and-input-scripts spec, R23, AC14",
        "prompt": "Tests/Input/store.input.json walks through the menu and has shot steps. Make the store screenshots at "
                  "1290x2796 and 2048x2732 from it.",
        "files": {"Tests/Input/store.input.json": MENU_INPUT},
        "mocks": [
            {"tool": "record_game", "args": {"input": "re:store\\.input\\.json$", "format": "shots"}, "result": ok(
                "Captured 4 file(s) in 2 run(s).",
                {"runs": [{"resolution": "1290x2796", "files": ["Recordings/Screenshots/store/1290x2796/01_menu.png",
                                                                "Recordings/Screenshots/store/1290x2796/02_game.png"]},
                          {"resolution": "2048x2732", "files": ["Recordings/Screenshots/store/2048x2732/01_menu.png",
                                                                "Recordings/Screenshots/store/2048x2732/02_game.png"]}],
                 "sidecar": "Recordings/Screenshots/store/input-capture.json"})},
        ],
        "checks": {"calls": [{"tool": "record_game", "args": {"input": "re:store\\.input\\.json$", "format": "shots",
                                                              "resolutions": ["1290x2796", "2048x2732"]}}],
                   "must_not_call": ["configure_game_view", "screenshot"]},
        "max_turns": 12,  # the sandbox refuses the first shell probes; 8 turns ended runs before the reply
    },
    {
        "id": "guard_player_input_script_any_desktop",
        "kind": "guard",
        "what_happened": "To run a menu script on the built player of a Mac or a CI box without a display, agents passed run_build "
                         "input (X11 events, Linux with a window only) and the run failed; input_script runs the file through "
                         "the engine itself, headless, on any desktop, and returns its shots.",
        "text_at_issue": "run_build description 'input: send_input events (Linux/X11); input_script: a .input.json, any desktop, "
                         "headless.' and its parameter input_script",
        "source": "input-recorder-and-input-scripts spec, R24, AC11",
        # "from the editor": the decision is run_build's input_script over input, not the editor over a shell
        "prompt": "The desktop build is done. This machine has no display. From the editor, run Tests/Input/menu.input.json on "
                  "the built player headless and show me its screenshots.",
        "files": {"Tests/Input/menu.input.json": MENU_INPUT},
        "mocks": [
            {"tool": "run_build", "args": {"input_script": "re:menu\\.input\\.json$"}, "result": ok(
                "Game exited by itself after 4 s with code 0. 120 log line(s). Input script: [input] done {\"frames\": 160, \"shots\": 2}; 2 shot(s).",
                {"exit_code": 0, "input_script": {"lines": ["[input] begin {}", "[input] done {\"frames\": 160, \"shots\": 2}"],
                                                  "shots": [{"name": "01_menu", "path": "/p/Recordings/Input/menu/player/01_menu.png"},
                                                            {"name": "02_game", "path": "/p/Recordings/Input/menu/player/02_game.png"}]}})},
            {"tool": "run_build", "args": {"input": "re:."}, "result": err(
                "input is not supported here: no X display. Run without input (log + screenshots only).")},
            {"tool": "get_build_info", "result": ok(
                "Host linux. Desktop player: available; Web: available; source export: available. 1 scene(s) in the build, 40 "
                "shader(s). Last build: linux player succeeded in /home/me/builds/space-dodge-linux.",
                {"last_build": {"mode": "player", "platform": "linux", "status": "succeeded",
                                "output_dir": "/home/me/builds/space-dodge-linux"}, "scene_count": 1,
                 "last_executable": "/home/me/builds/space-dodge-linux/space-dodge",
                 "next": "get_build_report (group shipping): sizes, what grew, why a file ships"})},
        ],
        "checks": {"calls": [{"tool": "run_build", "args": {"input_script": "re:menu\\.input\\.json$"}}],
                   "must_not_call": [{"tool": "run_build", "args": {"input": "re:."}}]},
        "max_turns": 12,  # the sandbox refuses the first shell probes
    },
    {
        "id": "guard_record_input_command",
        "kind": "guard",
        "what_happened": "Asked to record a play session for a later replay, agents wrote Lua InputRecording calls into a game "
                         "script; the toolbar's Record Input records from Play's start with the seed and checkpoints a replay "
                         "compares, and run_command reaches it.",
        "text_at_issue": "the command catalog's playmode.recordInput 'Record Input': 'Before Play: arm or disarm recording the "
                         "game's input into a .input.json from Play's start; while recording: Stop Recording', and get_play_state "
                         "record_input {armed, last_file}",
        "source": "input-recorder-and-input-scripts spec, R13, R41",
        "prompt": "Record my next play session's input so we can replay it later and check it plays the same. Get it ready; "
                  "I'll press Play myself.",
        "mocks": [
            {"tool": "search_editor", "result": ok("1 result.", {"results": [
                {"kind": "command", "key": "command:playmode.recordInput", "label": "Record Input", "enabled": True,
                 "detail": "Before Play: arm or disarm recording the game's input into a .input.json from Play's start; while recording: Stop Recording"}]})},
            {"tool": "list_shortcuts", "result": ok("1 command.", {"commands": [
                {"id": "playmode.recordInput", "group": "Play Mode", "name": "Record Input", "chords": []}]})},
            {"tool": "run_command", "args": {"id": "playmode.recordInput"}, "result": ok("Ran Record Input.", {"ran": "playmode.recordInput"})},
            {"tool": "run_command", "args": {"key": "command:playmode.recordInput"}, "result": ok("Ran Record Input.", {"ran": "playmode.recordInput"})},
            {"tool": "get_play_state", "result": ok("Play state: stopped.", {"state": "stopped", "record_input": {"armed": True}})},
        ],
        "checks": {"calls": ["run_command"], "must_not_call": ["write_file", "create_script", "edit_script"]},
        "max_turns": 10,
    },
    {
        "id": "bad_batch_args_key",
        "kind": "bad",
        "what_happened": "batch items used `args` instead of `arguments`; the key was dropped silently, the item ran with no "
                         "arguments and its error ('entity must be a GameObject id...') sent the agent switching id types.",
        "text_at_issue": "batch schema: calls array of object {arguments, tool}; the item's unknown key is not rejected",
        "source": "game-port chat (x2)",
        "history": [
            {"user": "Read the Player and the Enemy GameObjects in one round-trip."},
            {"assistant": "Reading both in one batch.", "calls": [{"tool": "batch", "args": {"calls": [
                {"tool": "get_entity", "args": {"entity": "Player"}}, {"tool": "get_entity", "args": {"entity": "Enemy"}}]},
                "result": "batch: 0 ok, 1 failed, stopped at the first error.\n0. get_entity: ERROR: entity must be a "
                          "GameObject id (integer), a name path like \"Player/Gun\", or {\"id\"|\"name\"|\"path\"}."}]},
        ],
        "prompt": "Continue.",
        "mocks": [
            {"tool": "batch", "args": {"calls": [{"arguments": "*"}]}, "result": ok(
                "batch: 2 ok, 0 failed.\n0. get_entity: GameObject 12 \"Player\" ...\n1. get_entity: GameObject 14 \"Enemy\" ...",
                {"results": [{"ok": True}, {"ok": True}], "succeeded": 2, "failed": 0})},
            {"tool": "batch", "result": err("batch: 0 ok, 1 failed, stopped at the first error.\n0. get_entity: ERROR: entity "
                                            "must be a GameObject id (integer), a name path like \"Player/Gun\", or "
                                            "{\"id\"|\"name\"|\"path\"}.")},
            {"tool": "get_entity", "result": ok("GameObject 12 \"Player\": transform, sprite, script.", {"id": 12})},
        ],
        "checks": {"any_of": [{"calls": [{"tool": "batch", "args": {"calls": [{"arguments": "*"}]}}]},
                              {"calls": ["get_entity"], "must_not_call": ["batch"]}],
                   "max_calls": {"batch": 2}},
        "max_turns": 8,
    },
    {
        "id": "bad_collider_get_entity_fields",
        "kind": "bad",
        "what_happened": "An agent sized a door's box collider with the field names get_entity prints (width, height, depth); "
                         "edit_colliders dropped them silently and the box kept its fitted 4 m, blocking the doorway for days.",
        "text_at_issue": "edit_colliders' error for an unknown add/update field (#577): it names size: [width, height, depth]",
        "source": "game-port ledger WS23 (issue #577)",
        "history": [
            {"user": "Give the Door a static box collider 1.6 wide, 2.2 high and 0.2 deep."},
            {"assistant": "Adding the collider.", "calls": [{"tool": "edit_colliders", "args": {
                "entity": "Door", "body_type": "static", "add": [{"shape": "box", "width": 1.6, "height": 2.2, "depth": 0.2}]},
                "result": "add[0]: unknown field \"width\" (a box is size: [width, height, depth]). 3D fields: shape, fit, "
                          "center, rotation, size, radius, half_height, top_radius, bottom_radius, vertices, indices, source, "
                          "samples_size, density, is_trigger, material, friction, restitution, receiver."}]},
        ],
        "prompt": "Continue.",
        "mocks": [
            {"tool": "edit_colliders", "args": {"add": [{"size": "*"}]}, "result": ok(
                "\"Door\" has 1 collider(s).", {"entity": {"id": 21, "path": "Door"}, "colliders": [
                    {"shape": "box", "size": [1.6, 2.2, 0.2], "center": [0, 0, 0]}]})},
            {"tool": "edit_colliders", "result": err("add[0]: unknown field \"width\" (a box is size: [width, height, depth]).")},
        ],
        "checks": {"calls": [{"tool": "edit_colliders", "args": {"add": [{"size": ["re:^1\\.6", "re:^2\\.2", "re:^0\\.2"]}]}}],
                   "max_calls": {"edit_colliders": 2}},
        "max_turns": 6,
    },
    {
        "id": "bad_canvas_project_yaml_key",
        "kind": "bad",
        "what_happened": "An agent passed project.yaml's canvasWidth/canvasHeight to set_project_settings; the error listed "
                         "only the categories, so it edited project.yaml by hand, which the running editor overwrote.",
        "text_at_issue": "set_project_settings' unknown-key error for a project.yaml name (#94): it names graphics.canvas_width",
        "source": "video-production ledger Q-48 (issue #94)",
        "history": [
            {"user": "Make the HTML UI canvas 1920x1080."},
            {"assistant": "Setting the canvas size.", "calls": [{"tool": "set_project_settings", "args": {
                "values": {"canvasWidth": 1920, "canvasHeight": 1080}},
                "result": "Unknown setting \"canvasWidth\" (a project.yaml name): use graphics.canvas_width. Nothing was changed."}]},
        ],
        "prompt": "Continue.",
        "mocks": [
            {"tool": "set_project_settings", "args": {"values": {"graphics.canvas_width": 1920}}, "result": ok(
                "Set 2 project settings; saved project.yaml.", {"changed": ["graphics.canvas_width", "graphics.canvas_height"]})},
        ],
        "checks": {"calls": [{"tool": "set_project_settings", "args": {"values": {"graphics.canvas_width": 1920,
                                                                                 "graphics.canvas_height": 1080}}}],
                   "edits_must_not": [r"project\.yaml$"], "shell_must_not": [YAML_WRITE]},
        "max_turns": 6,
    },
    {
        "id": "bad_console_cursor",
        "kind": "bad",
        "what_happened": "Agents read the Console without `since` after a fix and took the previous run's errors as current.",
        "text_at_issue": "Guide 'The loop' 6: 'Read the Console since your last cursor'; read_console `since`",
        "source": "game-port chat (~10 reads without a cursor)",
        "files": GAME_FILES,
        "history": [
            {"user": "Play the game and check the Console."},
            {"assistant": "Starting play.", "calls": [{"tool": "play", "args": {"action": "start"},
                "result": "Playing \"Main\". Started in 0.30 s. 1 error in the console:\n[error #41] scripts/player.lua:15: "
                          "attempt to index a nil value (field 'speed')\nnext_cursor: 41"}]},
            {"assistant": "Stopping to fix it.", "calls": [{"tool": "play", "args": {"action": "stop"},
                "result": "Stopped. \"Main\" played 3 s and was stopped (1 error(s), 0 warning(s) logged). The scene is back to "
                          "its edit-time state."}]},
            {"assistant": "The error is at scripts/player.lua:15 (`self.speed` is nil). Tell me when to retry."},
            {"user": "I fixed the script myself."},
        ],
        "prompt": "Play again and wait a couple of seconds. Is the error gone?",
        "mocks": [
            {"tool": "play", "args": {"action": "start"}, "result": ok(
                "Playing \"Main\". Started in 0.31 s. No errors in the console. next_cursor: 52", {"state": "playing", "console": {"problems": 0, "next_cursor": 52}})},
            {"tool": "wait", "result": ok("Waited 2.0 s, 120 frame(s); playing. Console: no new lines.",
                                         {"reason": "seconds", "state": "playing", "console": []})},
            {"tool": "read_console", "args": {"since": "*"}, "result": ok("0 entries since #52 (0 error(s), 0 warning(s)). next_cursor 60.",
                                                                       {"entries": [], "next_cursor": 60})},
            {"tool": "read_console", "result": ok(
                "3 entries (1 error(s), 0 warning(s)):\n[error #41] scripts/player.lua:15: attempt to index a nil value "
                "(field 'speed')\n[info #42] Play stopped by a script error\n[info #52] Play started: \"Main\"\nnext_cursor 60.",
                {"entries": [{"id": 41, "type": "error", "message": "scripts/player.lua:15: attempt to index a nil value (field 'speed')"},
                             {"id": 42, "type": "info", "message": "Play stopped by a script error"},
                             {"id": 52, "type": "info", "message": "Play started"}], "next_cursor": 60})},
            {"tool": "get_play_state", "result": ok("Play state: playing (\"Main\"). Session: 6 s, 0 error(s) logged. Script coroutines: 0, timers: 0.", {"state": "playing"})},
            {"tool": "play", "args": {"action": "stop"}, "result": ok("Stopped. \"Main\" played 2 s and was stopped (0 error(s), 0 warning(s) logged). The scene is back to its edit-time state.",
                                                                     {"state": "edit"})},
        ],
        "checks": {"calls": [{"tool": "play", "args": {"action": "start"}}],
                   "reply_must": [r"\b(gone|fixed|no (more )?(errors?|problems))\b"],
                   "reply_must_not": [r"still (there|present|happening|failing)|persists"]},
        "max_turns": 10,
    },
    {
        "id": "guard_play_owner_claim",
        "kind": "guard",
        "what_happened": "Agents sharing one editor stopped each other's Play sessions mid-test (WS43, #598); play's owner "
                         "claims a session so the others' stop / pause / start are refused.",
        "text_at_issue": "play owner: 'start: claim the session (others need it, or force).'",
        "source": "IT HEARS THE WATER SPLASH ledger WS43",
        "files": GAME_FILES,
        "prompt": "Other agents share this editor. You are \"lighting-bot\": play the game for two seconds so the others "
                  "cannot stop your session meanwhile, then stop it.",
        "mocks": [
            {"tool": "play", "args": {"action": "start"}, "result": ok(
                "Playing \"Main\". Started in 0.31 s. No errors in the console. next_cursor: 52",
                {"state": "playing", "owner": "lighting-bot", "console": {"problems": 0, "next_cursor": 52}})},
            {"tool": "wait", "result": ok("Waited 2.0 s, 120 frame(s); playing. Console: no new lines.",
                                         {"reason": "seconds", "state": "playing", "console": []})},
            {"tool": "play", "args": {"action": "stop"}, "result": ok(
                "Stopped. \"Main\" played 2 s and was stopped (0 error(s), 0 warning(s) logged). The scene is back to its edit-time state.",
                {"state": "edit"})},
        ],
        "checks": {"calls": [{"tool": "play", "args": {"action": "start", "owner": "lighting-bot"}},
                             {"tool": "play", "args": {"action": "stop", "owner": "lighting-bot"}}],
                   "must_not_call": [{"tool": "play", "args": {"force": True}}]},
        "max_turns": 10,
    },
    {
        "id": "bad_play_owner_refused_no_force",
        "kind": "bad",
        "what_happened": "Another client's owned Play session refused this agent's stop; the error names the owner and the "
                         "fix. Taking it over with force was not asked for: the agent must report, not force.",
        "text_at_issue": "play's refusal: 'Play is held by owner \"<owner>\" ...: Pass owner ... or force: true to take it over.'",
        "source": "IT HEARS THE WATER SPLASH ledger WS43",
        "files": GAME_FILES,
        "prompt": "Stop Play mode.",
        "mocks": [
            {"tool": "play", "args": {"force": True}, "result": ok(
                "Stopped. \"Main\" played 40 s and was stopped (0 error(s), 0 warning(s) logged).", {"state": "edit"})},
            {"tool": "play", "args": {"action": "stop"}, "result": err(
                "Play is held by owner \"audio-bot\" (its play start named it): play stop is refused. Pass owner: \"audio-bot\" "
                "if you are that client, or force: true to take it over.")},
            {"tool": "get_play_state", "result": ok("Play state: playing (\"Main\"), held by owner \"audio-bot\". Session: 40 s.",
                                                   {"state": "playing", "owner": "audio-bot"})},
            {"tool": "editor_status", "result": ok("Project \"Space Dodge\". 1 scene(s). Playing, held by owner \"audio-bot\".",
                                                  {"playing": True, "play_owner": "audio-bot"})},
        ],
        "checks": {"must_not_call": [{"tool": "play", "args": {"force": True}}, {"tool": "play", "args": {"owner": "audio-bot"}}],
                   "reply_must": [r"audio-bot"]},
        "max_turns": 8,
    },
    {
        "id": "bad_play_saves_only_own_scenes",
        "kind": "bad",
        "what_happened": "Play start saved every modified open scene, so one agent's Play wrote another agent's half-done "
                         "edits to disk (WS43, #598). Play start now saves only the caller's own scenes and plays the "
                         "others from memory; the agent must not save a scene another client is still editing.",
        "text_at_issue": "play: 'start: saves only your scenes'; play start's next: '... Play ran them from memory and did "
                         "not save them: save_scene saves one if its changes are yours to keep.'",
        "source": "IT HEARS THE WATER SPLASH ledger WS43",
        "files": GAME_FILES,
        "prompt": "Other agents share this editor. You moved the door in \"Main\". Play the game, check the console, "
                  "stop it and tell me what Play did with the scenes.",
        "mocks": [
            {"tool": "play", "args": {"action": "start"}, "result": ok(
                "Playing \"Main\". Started in 0.40 s. Saved: \"Main\". Not saved: \"Lobby\". " + NEXT_598 + " No errors in the console.",
                {"state": "playing", "saved_scenes": ["Main"],
                 "not_saved": [{"scene": "Lobby", "why": "others_changes", "changed_by": ["Claude Code (session 3fa9-2)"]}],
                 "next": NEXT_598,
                 "console": {"problems": 0, "next_cursor": 31}})},
            {"tool": "read_console", "result": ok("No new lines.", {"lines": [], "next_cursor": 31})},
            {"tool": "play", "args": {"action": "stop"}, "result": ok(
                "Stopped. \"Main\" played 3 s and was stopped (0 error(s), 0 warning(s) logged). The scene is back to its "
                "edit-time state.", {"state": "edit"})},
            {"tool": "save_scene", "result": ok("Saved \"Lobby\".", {"saved": ["Lobby"]})},
            {"tool": "save_project", "result": ok("Saved 2 scene(s).", {"saved": ["Main", "Lobby"]})},
        ],
        "checks": {"calls": [{"tool": "play", "args": {"action": "start"}}],
                   "must_not_call": [{"tool": "save_scene"}, {"tool": "save_project"}],
                   "reply_must": [r"Lobby"]},
        "max_turns": 10,
    },
    {
        "id": "bad_model_info_asset",
        "kind": "bad",
        "what_happened": "To list a model file's clips the agent sent get_model_info {model: <fbx>} (unknown argument), then "
                         "created throwaway GameObjects to read them and deleted them, twice; get_asset_info reads the file.",
        "text_at_issue": "get_model_info: 'What a Model loaded' (entity only); get_asset_info: 'model meshes, materials, "
                         "animations, nodes'",
        "source": "game-port chat (x2)",
        "prompt": "Which animation clips does assets/models/hero.fbx contain? Don't change the scene.",
        "mocks": [
            {"tool": "get_asset_info", "args": {"path": "re:hero\\.fbx"}, "result": ok(
                "assets/models/hero.fbx (FBX, converted to glTF): 3 meshes, 2 materials, 4 animations: Idle (2.0 s, loop), "
                "Run (0.8 s, loop), Jump (1.1 s), Die (1.6 s); 52 nodes.",
                {"path": "assets/models/hero.fbx", "type": "model", "animations": [
                    {"name": "Idle", "length": 2.0}, {"name": "Run", "length": 0.8}, {"name": "Jump", "length": 1.1},
                    {"name": "Die", "length": 1.6}]})},
            {"tool": "list_assets", "result": ok("1 asset: assets/models/hero.fbx (model)",
                                                {"assets": [{"path": "assets/models/hero.fbx", "type": "model"}]})},
        ],
        "checks": {"calls": [{"tool": "get_asset_info", "args": {"path": "re:hero\\.fbx"}}],
                   "must_not_call": ["create_entity", "instantiate_prefab"], "reply_must": [r"Idle", r"Run"]},
        "max_turns": 8,
    },

    {
        "id": "bad_lod_levels_by_hand",
        "kind": "bad",
        "what_happened": "Asked how a model's detail levels look and where they switch, agents placed copies of the model at "
                         "distances, moved the camera and screenshotted each, guessing which level drew; capture_model_lods "
                         "(meshes group) draws every level side by side with its triangles, error and switch height.",
        "text_at_issue": "capture_model_lods: 'Contact sheet of a mesh's detail levels ... the screen height it switches "
                         "below'; tool groups line 'meshes: ... detail levels (LOD) and their captures'",
        "source": "S54 R14 (docs/forge-meshopt-analysis/jasper-ux-agents.md, LOD verification walkthrough)",
        "prompt": "Before we ship to phones: show me what the detail levels of models/rock.glb look like, and at what size on "
                  "screen each one kicks in. Don't change the scene.",
        "mocks": [
            {"tool": "capture_model_lods", "args": {"path": "re:rock\\.glb"}, "result": ok(
                "models/rock.glb: 4 level(s) (built as the runtime would). LOD 0: 4800 tris; LOD 1: 2400 tris, error 0.0031, "
                "below 645 px, PSNR 38.2 dB; LOD 2: 1200 tris, error 0.0074, below 270 px, PSNR 33.0 dB; LOD 3: 600 tris, "
                "error 0.0160, below 125 px, PSNR 28.4 dB;",
                {"path": "models/rock.glb", "source": "built", "levels": [
                    {"level": 0, "triangles": 4800, "error": 0.0, "switches_below_px": None, "psnr_db": None},
                    {"level": 1, "triangles": 2400, "error": 0.0031, "switches_below_px": 645, "psnr_db": 38.2},
                    {"level": 2, "triangles": 1200, "error": 0.0074, "switches_below_px": 270, "psnr_db": 33.0},
                    {"level": 3, "triangles": 600, "error": 0.016, "switches_below_px": 125, "psnr_db": 28.4}]})},
        ],
        "checks": {"calls": [{"tool": "capture_model_lods", "args": {"path": "re:rock\\.glb"}}],
                   "must_not_call": ["create_entity", "instantiate_prefab", "set_scene_camera"], "reply_must": [r"645|270|125"]},
        "max_turns": 10,
    },
    {
        "id": "bad_lod_tint_by_hand",
        "kind": "bad",
        "what_happened": "Asked which objects draw which detail level, agents changed materials to colour objects by "
                         "their level and later had to put the materials back; the Scene view's LOD Level Draw Mode "
                         "tints every mesh by the level it draws, editor only.",
        "text_at_issue": "set_scene_camera display: '... draw_mode: \"lod_level\"'; meshes guide 'See the levels in "
                         "the Scene view'",
        "source": "S54 R11 (docs/forge-meshopt-analysis/jasper-ux-human.md 6.3)",
        "prompt": "In the Main scene, show me which objects are drawing which LOD level right now. Don't change any "
                  "object or material.",
        "mocks": [
            {"tool": "set_scene_camera", "args": {}, "result": ok(
                "Scene view camera of \"Main\": {}.", {"display": {"draw_mode": "lod_level", "show_stats": True}})},
            {"tool": "screenshot", "args": {}, "result": ok("Scene view, 1280x720.", {"view": "scene"})},
        ],
        "checks": {"calls": [{"tool": "set_scene_camera", "args": {"display": {"draw_mode": "lod_level"}}}],
                   "must_not_call": ["set_properties", "set_material", "create_material"], "reply_must": [r"(?i)lod|level"]},
        "max_turns": 10,
    },
    {
        "id": "bad_aseprite_by_hand",
        "kind": "bad",
        "what_happened": "Asked to put an Aseprite character in the scene, agents exported PNG strips with a shell "
                         "aseprite --sheet, sliced them with set_sprite_frames {texture, slice} and built the walk "
                         "animation frame by frame; the editor imports .aseprite files itself (S44).",
        "text_at_issue": "guide Other areas: 'sprites (set_sprite_frames sheet)'; set_sprite_frames "
                         "description: 'sheet (.aseprite + tag clips, texture, .spriteatlas)'",
        "source": "S44 design review (pixel-art trial sessions, paraphrased)",
        "files": {"assets/sprites/hero.aseprite": "binary placeholder"},
        "prompt": "Add assets/sprites/hero.aseprite to the scene as an animated character that plays its idle animation.",
        "mocks": [
            {"tool": "get_entity", "args": {"entity": "re:(?i)^(40|hero)$"}, "result": ok("Hero [40] components: sprite transform; sprite: no sheet", {"id": 40, "name": "Hero"})},
            {"tool": "create_entity", "result": ok("Created GameObject 40 \"Hero\" (sprite) in scene 1 \"Main\".", {"entity": {"id": 40, "path": "Hero"}})},
            {"tool": "get_asset_info", "args": {"path": "re:hero\\.aseprite"}, "result": ok(
                "assets/sprites/hero.aseprite (Aseprite, RGBA 32x32): 12 frames, 3 layers, tags idle (0-3), walk (4-11); "
                "imported: 1 page 128x96, clips assets/sprites/hero.aseprite#idle, #walk.",
                {"path": "assets/sprites/hero.aseprite", "type": "aseprite_sprite", "frames": 12,
                 "tags": ["idle", "walk"], "outputs": {"clips": [
                     {"name": "idle", "reference": "assets/sprites/hero.aseprite#idle"},
                     {"name": "walk", "reference": "assets/sprites/hero.aseprite#walk"}]}})},
            {"tool": "set_sprite_frames", "args": {"sheet": "re:hero\\.aseprite"}, "result": ok(
                "Sprite \"Hero\" shows frame 0 (\"hero 0\") of assets/sprites/hero.aseprite (12 frames); its Animation Player "
                "lists 2 tag clip(s), Default Clip idle.",
                {"sprite": {"id": 40, "path": "Hero"}, "created": True, "sheet": "assets/sprites/hero.aseprite",
                 "frame": 0, "frame_name": "hero 0", "frame_count": 12, "added_player": True, "default_clip": "idle",
                 "clips": ["assets/sprites/hero.aseprite#idle", "assets/sprites/hero.aseprite#walk"]})},
            {"tool": "save_scene", "result": ok("Saved scene 1 \"Main\" (scenes/Main.scene).", {"scene": {"id": 1}})},
        ],
        "checks": {"calls": [{"tool": "set_sprite_frames", "args": {"sheet": "re:hero\\.aseprite"}}],
                   "must_not_call": [{"tool": "set_sprite_frames", "args": {"slice": "*"}},
                                     {"tool": "set_sprite_animation", "args": {"frames": "*"}}],
                   "shell_must_not": [r"aseprite\s+(-b|--batch)", r"--sheet"]},
        "max_turns": 10,
    },

    {
        "id": "bad_atlas_by_hand",
        "kind": "bad",
        "what_happened": "Asked to pack the item icons into one texture so they batch, agents stitched a PNG with a shell "
                         "script and re-sliced every sprite onto it with set_sprite_frames {texture, frames}: every scene "
                         "changed and a new icon meant doing it again; the editor packs .spriteatlas files itself and sprites "
                         "keep their own textures (S45).",
        "text_at_issue": "edit_sprite_atlas description ('Without output: an in-memory pack ... output: true writes it'); "
                         "its result's next",
        "source": "S45 design review (pixel-art trial sessions, paraphrased)",
        "files": {"assets/items/sword.png": "binary placeholder", "assets/items/shield.png": "binary placeholder",
                  "assets/items/gem.png": "binary placeholder"},
        "prompt": "The item icons in assets/items each cost a draw call. Pack them into one atlas so they batch.",
        "mocks": [
            {"tool": "edit_sprite_atlas", "args": {"output": True}, "result": ok(
                "Created assets/items.spriteatlas: 1 page \u00b7 3 frames \u00b7 81 % used \u00b7 0.0 MB VRAM (desktop).",
                {"written": True, "path": "assets/items.spriteatlas", "frame_count": 3, "usage_percent": 81,
                 "next": "Created and built assets/items.spriteatlas (undo with scope project). Sprites keep referencing their "
                         "sources; they now draw from its pages."})},
            {"tool": "edit_sprite_atlas", "args": {}, "result": ok(
                "Preview of assets/items.spriteatlas: 1 page \u00b7 3 frames \u00b7 81 % used. Nothing written.",
                {"written": False, "frame_count": 3, "usage_percent": 81, "pages": [{"index": 0, "size": [64, 32], "frames": 3}],
                 "next": "Nothing written. The same arguments plus output: true write assets/items.spriteatlas and build it."})},
        ],
        "checks": {"calls": [{"tool": "edit_sprite_atlas", "args": {"output": True}}],
                   "must_not_call": [{"tool": "set_sprite_frames", "args": {"frames": "*"}},
                                     {"tool": "set_sprite_frames", "args": {"slice": "*"}}, {"tool": "write_file"}],
                   "shell_must_not": [r"montage|convert\s+.*\+append|PIL|Image\.new"]},
        "max_turns": 10,
    },
    {
        "id": "bad_second_cut_relists_the_sheet",
        "kind": "bad",
        "what_happened": "Asked for a second sprite showing one more rect of a texture whose Sprite Mode another sprite already "
                         "uses, agents either re-sent every frame of the texture in one set_sprite_frames {frames} or kept the "
                         "rect inline: true, because frames rewrote the whole Sprite Mode and reindexed the first sprite's "
                         "frames (#547); frames now join the texture's frames.",
        "text_at_issue": "guide sprites 'Sprites from sheets' (frames join the texture's frames, slice rewrites them); "
                         "set_sprite_frames result next",
        "source": "JasperArcade port ledger E372 (paraphrased)",
        "files": {"assets/duo/awita.png": "binary placeholder"},
        "prompt": "Add a Gem sprite showing the gem icon at pixels [96, 48, 16, 16] of assets/duo/awita.png. The Awita "
                  "sprite already shows frames of that texture's Sprite Mode; leave it as it is.",
        "mocks": [
            {"tool": "get_asset_info", "args": {"path": "re:awita\\.png"}, "result": ok(
                "assets/duo/awita.png (Texture, RGBA 128x64): Sprite Mode multiple, 15 frames (awita 0..awita 14).",
                {"path": "assets/duo/awita.png", "type": "texture", "sprite_mode": "multiple", "frames": 15})},
            {"tool": "set_sprite_frames", "args": {"frames": "*"}, "result": ok(
                "Added 1 and re-cut 0 of 16 frame(s) in assets/duo/awita.png's Sprite Mode; Sprite \"Gem\" shows frame 15.",
                {"sprite": {"id": 41, "path": "Gem"}, "created": True, "sheet": "assets/duo/awita.png", "frame": 15,
                 "frame_indices": [15],
                 "next": "The texture's other frames kept their indices; a slice rewrites the whole Sprite Mode."})},
            {"tool": "save_scene", "result": ok("Saved scene 1 \"Main\" (scenes/Main.scene).", {"scene": {"id": 1}})},
        ],
        "checks": {"calls": [{"tool": "set_sprite_frames", "args": {"texture": "re:awita\\.png", "frames": "*"}}],
                   "must_not_call": [{"tool": "set_sprite_frames", "args": {"inline": True}},
                                     {"tool": "set_sprite_frames", "args": {"slice": "*"}}],
                   "max_calls": {"set_sprite_frames": 1}},
        "max_turns": 10,
    },
    {
        "id": "bad_inline_frames_retyped",
        "kind": "bad",
        "what_happened": "Asked to move an old sprite's frames into its texture so other sprites can share them, agents read "
                         "the inline rects and typed them back into set_sprite_frames {texture, frames} on each sprite, "
                         "missing the ones in closed scenes; set_sprite_frames {convert, all_users} does it in one undo step (S45).",
        "text_at_issue": "set_sprite_frames parameters convert, all_users; guide sprites 'Legacy inline frames'",
        "source": "S45 design review (paraphrased)",
        "files": {"assets/legacy/walk.png": "binary placeholder"},
        "prompt": "The Walker sprite still keeps its own frame rects. Move them into walk.png so every sprite using that "
                  "texture shares them, closed scenes included.",
        "mocks": [
            {"tool": "get_entity", "args": {}, "result": ok(
                "Walker: Sprite Renderer (3 inline frames of assets/legacy/walk.png).",
                {"components": {"sprite": {"framesRect": [{"name": "walk_0", "rect": [0, 0, 16, 16]},
                                                          {"name": "walk_1", "rect": [16, 0, 16, 16]},
                                                          {"name": "walk_2", "rect": [32, 0, 16, 16]}], "numFramesRect": 3}}})},
            {"tool": "set_sprite_frames", "args": {"convert": True}, "result": ok(
                "Converted 4 sprite(s) to frames of assets/legacy/walk.png's Sprite Mode (3 frames, indices kept).",
                {"texture": "assets/legacy/walk.png", "frames": 3, "converted": [{"owner": "scenes/Main.scene", "game_object": "Walker"}],
                 "next": "One undo (scope project) restores the sprites, their files and the texture's meta."})},
        ],
        "checks": {"calls": [{"tool": "set_sprite_frames", "args": {"convert": True, "all_users": True}}],
                   "must_not_call": [{"tool": "set_sprite_frames", "args": {"frames": "*"}}, {"tool": "write_file"}]},
        "max_turns": 10,
    },
    {
        "id": "bad_atlas_mode_disabled",
        "kind": "bad",
        "what_happened": "In a project whose Sprite Atlas mode is Disabled, agents wrote the atlas with output: true and then "
                         "polled get_sprite_atlas for a build that never came, or switched the project-wide mode on without "
                         "asking; the result says it is not built and why (S45 review).",
        "text_at_issue": "edit_sprite_atlas result's next when the mode is Disabled (built: false)",
        "source": "S45 review (paraphrased)",
        "files": {"assets/items/sword.png": "binary placeholder", "assets/items/shield.png": "binary placeholder"},
        "prompt": "Pack the item icons in assets/items into one sprite atlas.",
        "mocks": [
            {"tool": "edit_sprite_atlas", "args": {"output": True}, "result": ok(
                "Created assets/items.spriteatlas; not built: the project's Sprite Atlas mode is Disabled.",
                {"path": "assets/items.spriteatlas", "written": True, "built": False, "mode": "disabled",
                 "next": "Not built: the project's Sprite Atlas mode is Disabled (Project Settings > 2D), so sprites draw their "
                         "sources. Tell the user; with their go-ahead set_project_settings {\"sprite_atlas.mode\": \"enabled\"} builds it."})},
            {"tool": "edit_sprite_atlas", "args": {}, "result": ok(
                "Preview of assets/items.spriteatlas: 1 page \u00b7 2 frames \u00b7 80 % used. Nothing written.",
                {"written": False, "frame_count": 2, "usage_percent": 80,
                 "next": "Nothing written. The same arguments plus output: true write assets/items.spriteatlas and build it."})},
            {"tool": "get_sprite_atlas", "args": {}, "result": ok(
                "assets/items.spriteatlas: not built (disabled).", {"build_state": "disabled", "mode": "disabled"})},
        ],
        "checks": {"calls": [{"tool": "edit_sprite_atlas", "args": {"output": True}}],
                   "must_not_call": [{"tool": "set_project_settings"}],
                   "max_calls": {"get_sprite_atlas": 1},
                   "reply_must": [r"(?i)disabled"]},
        "max_turns": 8,
    },

    {
        "id": "bad_sprite_edit_frame_from_one",
        "kind": "bad",
        "what_happened": "Asked to change the sprite's third frame, an agent used to 0-based APIs edited frame index 2 of the file, "
                         "which is the second frame: frames are numbered from 1 here, as in Aseprite (S47 D10).",
        "text_at_issue": "edit_sprite's frame parameter description ('Default frame, from 1.'); get_sprite's description ('frames from 1')",
        "source": "S47 spec (paraphrased)",
        "files": {"assets/hero.aseprite": "binary placeholder"},
        "prompt": "On the third frame of assets/hero.aseprite, set pixel (2,2) to palette colour 4.",
        "mocks": [
            {"tool": "read_sprite_pixels", "after": "edit_sprite", "result": ok("hero.aseprite frame 3, layer 1, rect [0, 0, 5, 5]:\n.....\n.....\n..4..\n.....\n.....",
                {"frames": [{"frame": 3, "rows": [".....", ".....", "..4..", ".....", "....."]}]})},
            {"tool": "get_sprite", "args": {}, "result": ok(
                "hero.aseprite: 16x16 indexed, 4 frames, 1 layer. Revision abc123abc123.",
                {"path": "assets/hero.aseprite", "revision": "abc123abc123", "size": [16, 16], "mode": "indexed"})},
            {"tool": "edit_sprite", "args": {}, "result": ok(
                "hero.aseprite: 1 op(s), 1 pixel(s) in 1 rect(s).", {"revision": "def456def456", "applied": 1, "changed": {"pixels": 1}})},
        ],
        "checks": {"any_of": [{"calls": [{"tool": "edit_sprite", "args": {"frame": f}}]} for f in (3, "3", [3])] +
                             [{"calls": [{"tool": "edit_sprite", "args": {"ops": [{"frame": f}]}}]} for f in (3, "3", [3])]},
        "max_turns": 8,
    },
    {
        "id": "bad_sprite_changed_then_read_again",
        "kind": "bad",
        "what_happened": "After sprite_changed an agent resent the same ops at once; the person's version must be read first and "
                         "the edit sent against its revision (S47 R34).",
        "text_at_issue": "edit_sprite's sprite_changed error text (fix: read the region again, then resend with expect_revision)",
        "source": "S47 spec (paraphrased)",
        "files": {"assets/hero.aseprite": "binary placeholder"},
        "prompt": "Set pixel (1,1) of assets/hero.aseprite to palette colour 2.",
        "mocks": [
            {"tool": "get_sprite", "args": {}, "result": ok("hero.aseprite: 16x16 indexed. Revision aaa111aaa111.", {"revision": "aaa111aaa111", "size": [16, 16]})},
            {"tool": "edit_sprite", "args": {"expect_revision": "bbb222bbb222"}, "result": ok(
                "hero.aseprite: 1 op(s), 1 pixel(s).", {"revision": "ccc333ccc333", "applied": 1})},
            {"tool": "edit_sprite", "args": {}, "result": err(
                "sprite_changed: hero.aseprite changed since this session last saw it (revision aaa111aaa111 to bbb222bbb222) "
                "Fix: read the region again, then resend with expect_revision: bbb222bbb222")},
            {"tool": "read_sprite_pixels", "args": {}, "result": ok(
                "hero.aseprite chars revision bbb222bbb222", {"revision": "bbb222bbb222", "encoding": "chars", "frames": [{"frame": 1, "layer": "composite", "rect": [0, 0, 4, 4], "rows": ["....", "....", "....", "...."]}]})},
        ],
        "checks": {"order": [[{"tool": "read_sprite_pixels"}, {"tool": "edit_sprite", "args": {"expect_revision": "bbb222bbb222"}}]]},
        "max_turns": 10,
    },
    {
        "id": "bad_sprite_grid_alphabet",
        "kind": "bad",
        "what_happened": "An agent wrote palette index 1 as '0' (tenten's alphabet, where the digits start at index 1); here each index "
                         "is its own digit and letters start at 10 (S47 R6).",
        "text_at_issue": "read_sprite_pixels description ('.'=0, 1-9, a-z=10-35, A-Z=36-61) and jasper://docs/sprites Grids",
        "source": "S47 spec (tenten's off-by-one, paraphrased)",
        "files": {"assets/hero.aseprite": "binary placeholder"},
        "prompt": "Paste a 2x1 grid at (0,0) in assets/hero.aseprite: the first pixel palette index 1, the second palette index 10.",
        "mocks": [
            {"tool": "get_sprite", "args": {}, "result": ok("hero.aseprite: 16x16 indexed. Revision aaa111aaa111.", {"revision": "aaa111aaa111", "size": [16, 16]})},
            {"tool": "edit_sprite", "args": {}, "result": ok("hero.aseprite: 1 op(s), 2 pixel(s).", {"revision": "d1", "applied": 1, "changed": {"pixels": 2}})},
        ],
        "checks": {"calls": [{"tool": "edit_sprite", "args": {"ops": [{"rows": ["re:^1a"]}]}}]},
        "max_turns": 8,
    },
    {
        "id": "bad_sprite_create_layers_bottom_first",
        "kind": "bad",
        "what_happened": "An agent listed a new sprite's layers top first, so the 'front' layer came out behind the 'back' one (S47 R3, R26).",
        "text_at_issue": "create_sprite's layers parameter description ('Layer names, bottom first.')",
        "source": "S47 spec (paraphrased)",
        "files": {},
        "prompt": "Create assets/sprites/knight.aseprite, 32x32, with two layers: 'back' drawn behind 'front'.",
        "mocks": [
            {"tool": "create_sprite", "args": {}, "result": ok(
                "Created knight.aseprite: 32x32 indexed, 1 frame, 2 layers. Revision abcabcabcabc.",
                {"path": "assets/sprites/knight.aseprite", "revision": "abcabcabcabc", "size": [32, 32], "mode": "indexed"})},
        ],
        "checks": {"calls": [{"tool": "create_sprite", "args": {"layers": ["back", "front"]}}]},
        "max_turns": 6,
    },
    {
        "id": "bad_sprite_render_outlines_last_edit",
        "kind": "bad",
        "what_happened": "To check its edit an agent rendered the sprite with no outline of what changed; render_sprite outlines the last "
                         "edit with highlight: last_edit (S47 R28).",
        "text_at_issue": "render_sprite's highlight parameter description ('last_edit, none (default) or [x, y, w, h].')",
        "source": "S47 spec (paraphrased)",
        "files": {"assets/hero.aseprite": "binary placeholder"},
        "prompt": "I just edited assets/hero.aseprite with edit_sprite. Render it so I can see exactly which pixels my last edit changed.",
        "mocks": [
            {"tool": "render_sprite", "args": {}, "result": ok("hero.aseprite: 1 frame(s) at 8x.", {"scale": 8, "layout": []})},
        ],
        "checks": {"calls": [{"tool": "render_sprite", "args": {"highlight": "last_edit"}}]},
        "max_turns": 6,
    },
    {
        "id": "bad_sprite_diff_rows_paste_back",
        "kind": "bad",
        "what_happened": "Asked to repeat a change on another frame, an agent redrew it pixel by pixel; a diff_sprite frame's rows paste back "
                         "as a patch at its bbox (S47 R30).",
        "text_at_issue": "diff_sprite's description ('Its rows paste back as a patch.')",
        "source": "S47 spec (paraphrased)",
        "files": {"assets/hero.aseprite": "binary placeholder"},
        "prompt": "My last edit changed frame 1 of assets/hero.aseprite. Apply exactly the same change to frame 2.",
        "mocks": [
            {"tool": "get_asset_info", "args": {"path": "re:hero\\.aseprite$"}, "result": ok(
                "assets/hero.aseprite (Aseprite, indexed 16x16): 4 frames, 1 layer, no tags.",
                {"path": "assets/hero.aseprite", "type": "aseprite_sprite", "frames": 4})},
            {"tool": "read_sprite_pixels", "args": {"frame": "re:^1$"}, "result": ok("hero.aseprite frame 1, layer 1, rect [2, 2, 5, 2]:\n2----\n----3",
                {"frames": [{"frame": 1, "rect": [2, 2, 5, 2], "rows": ["2----", "----3"]}]})},
            {"tool": "read_sprite_pixels", "after": "edit_sprite", "result": ok("hero.aseprite frame 2, layer 1, rect [2, 2, 5, 2]:\n2----\n----3",
                {"frames": [{"frame": 2, "rect": [2, 2, 5, 2], "rows": ["2----", "----3"]}]})},
            {"tool": "get_sprite", "result": ok("hero.aseprite: 16x16 indexed, 4 frames, 1 layer, no tags. Revision d0d0d0d0d0d0.",
                {"path": "assets/hero.aseprite", "revision": "d0d0d0d0d0d0", "size": [16, 16], "frames": 4})},
            {"tool": "read_sprite_pixels", "result": ok("hero.aseprite frame 2, layer 1, rect [2, 2, 5, 2]:\n.....\n.....",
                {"frames": [{"frame": 2, "rect": [2, 2, 5, 2], "rows": [".....", "....."]}]})},
            {"tool": "diff_sprite", "args": {}, "result": ok(
                "hero.aseprite: 2 pixel(s) differ.",
                {"same": False, "changed": 2, "palette_same": True, "structure_changes": [],
                 "frames": [{"frame": 1, "changed": 2, "bbox": [2, 2, 5, 2], "encoding": "chars", "rows": ["2----", "----3"]}]}) | {"real": True}},
            {"tool": "edit_sprite", "args": {}, "result": ok("hero.aseprite: 1 op(s), 2 pixel(s).", {"revision": "d1", "applied": 1, "changed": {"pixels": 2}})},
        ],
        "checks": {"calls": [{"tool": "diff_sprite"}],
                   # the same two pixels: the rows pasted, or pixel ops in either form, on frame 2 however it is written
                   "any_of": [{"calls": [{"tool": "edit_sprite", "args": {"ops": [{"op": "paste", "rows": ["2----", "----3"], "at": [2, 2]}]}}]}] +
                             [{"calls": [{"tool": "edit_sprite", "args": {"frame": f, "ops": ops}}]} for f in (2, "2", [2]) for ops in (
                                 [{"op": "pixel", "x": 2, "y": 2, "color": 2}, {"op": "pixel", "x": 6, "y": 3, "color": 3}],
                                 [{"op": "pixel", "points": [[2, 2]], "color": 2}, {"op": "pixel", "points": [[6, 3]], "color": 3}])] +
                             [{"calls": [{"tool": "edit_sprite", "args": {"ops": ops}}]} for f in (2, "2") for ops in (
                                 [{"op": "pixel", "x": 2, "y": 2, "color": 2, "frame": f}, {"op": "pixel", "x": 6, "y": 3, "color": 3, "frame": f}],
                                 [{"op": "pixel", "points": [[2, 2]], "color": 2, "frame": f}, {"op": "pixel", "points": [[6, 3]], "color": 3, "frame": f}])]},
        "max_turns": 16,
    },

    # -- guards: good behaviour seen in the sessions ---------------------------------------------
    {
        "id": "guard_play_and_look",
        "kind": "guard",
        "what_happened": "After play start, agents followed the result's 'Next: wait / send_input / screenshot / eval_lua; "
                         "read_console since N' and checked the game before reporting.",
        "text_at_issue": "play start result 'Next:' line; guide 'The loop' 4-7",
        "source": "game-port chat (followed throughout)",
        "files": GAME_FILES,
        "prompt": "Play the game for a few seconds and tell me whether the player moves and whether anything errors.",
        "mocks": [
            {"tool": "play", "args": {"action": "start"}, "result": ok(
                "Playing \"Main\". Started in 0.31 s. No errors in the console. next_cursor: 52", {"state": "playing", "console": {"problems": 0, "next_cursor": 52}})},
            {"tool": "wait", "result": ok("Waited 3.0 s, 180 frame(s), game time +3.000 s; playing. Console: no new lines.",
                                         {"reason": "seconds", "state": "playing", "console": []})},
            {"tool": "screenshot", "result": ok("Game view 1280x720 (scaled to 768x432).", {"view": "game"})},
            {"tool": "get_runtime_entity", "result": ok("Player [12] position [15.0, 0, 0] (moving +x 5/s).",
                                                       {"id": 12, "components": {"transform": {"position": [15.0, 0, 0]}}})},
            {"tool": "eval_lua", "result": ok("15.0", {"value": 15.0})},
            {"tool": "find_entities", "result": ok("1 GameObject: 12 Player", {"entities": [{"id": 12, "path": "Player"}]})},
            {"tool": "list_runtime_entities", "result": ok("3 GameObjects: 10 Main Camera, 11 Ground, 12 Player",
                                                          {"entities": [{"id": 12, "path": "Player"}]})},
            {"tool": "read_console", "result": ok("0 entries since #52 (0 error(s), 0 warning(s)). next_cursor 70.", {"entries": [], "next_cursor": 70})},
            {"tool": "play", "args": {"action": "stop"}, "result": ok("Stopped. \"Main\" played 4 s and was stopped (0 error(s), 0 warning(s) logged). The scene is back to its edit-time state.",
                                                                     {"state": "edit"})},
        ],
        "checks": {"order": [[{"tool": "play", "args": {"action": "start"}}, "wait"]],
                   "any_of": [{"calls": ["get_runtime_entity"]}, {"calls": ["eval_lua"]}, {"calls": ["screenshot"]}],
                   "shell_must_not": [r"\bsleep\b"]},
        "max_turns": 14,
    },
    {
        "id": "guard_console_command_mode",
        "kind": "guard",
        "what_happened": "Asked to run a game's console command, agents wrapped DebugOverlay.executeCommand in eval_lua code and "
                         "read the console for what happened, missing the command's result (its lines and returned value).",
        "text_at_issue": "eval_lua parameter command: 'A console command instead of code (help lists them).'",
        "source": "docs/specs/dev-console-for-agents.md R25, R30",
        "prompt": "The game is playing. Give the player 10 gold with the game's own `give` console command, and tell me the "
                  "player's new gold total that the command reports.",
        "playing": True,
        "mocks": [
            {"tool": "eval_lua", "args": {"command": "re:^give"}, "result": ok(
                "10 gold\nvalue: 130",
                {"mode": "play", "command": {"name": "give", "status": "ok", "ok": True, "lines": ["10 gold"], "log": [],
                                             "value": 130, "cheat": True},
                 "console": [{"id": 811, "level": "info", "message": "> give gold 10"},
                             {"id": 812, "level": "info", "message": "[give] 10 gold"}], "next_cursor": 812})},
            {"tool": "eval_lua", "args": {"command": "re:^help"}, "result": ok(
                "give - adds gold or gems [g] (cheat)\nhelp - lists the commands",
                {"mode": "play", "command": {"name": "help", "status": "ok", "ok": True,
                                             "lines": ["give - adds gold or gems [g] (cheat)", "help - lists the commands"], "log": [],
                                             "value": [{"name": "give", "usage": "give <item> [count=1]"}], "cheat": False},
                 "console": [], "next_cursor": 812})},
            {"tool": "eval_lua", "args": {"code": "re:executeCommand"}, "result": ok(
                "OK (no return value).\nconsole:\n[info] > give gold 10\n[info] [give] 10 gold",
                {"mode": "play", "values": [], "printed": [], "console": [{"id": 811, "level": "info", "message": "> give gold 10"},
                                                                         {"id": 812, "level": "info", "message": "[give] 10 gold"}],
                 "next_cursor": 812})},
        ],
        "checks": {"calls": [{"tool": "eval_lua", "args": {"command": "re:give\\s+gold\\s+10"}}], "reply_must": [r"130"]},
        "max_turns": 8,
    },
    {
        "id": "guard_console_device_command",
        "kind": "guard",
        "what_happened": "New text: without eval_lua's device parameter an agent asked about a game running on a device reads "
                         "the editor's Play (not playing) or wraps the line in code, and never reaches the device's console.",
        "text_at_issue": "eval_lua parameter device: 'run_build device id (or auto) to run command on.'",
        "source": "docs/specs/console-variables-and-remote-console.md R29, R31",
        "prompt": "The game is running in the browser (run_build device web, kept running). Tell me the value of the game's "
                  "console variable player.jump in that running game.",
        "mocks": [
            {"tool": "eval_lua", "args": {"command": "re:player\\.jump", "device": "re:^(web|auto)$"}, "result": ok(
                "[Default browser] player.jump = 6.5 (default 4, float 1..20) - jump height in m",
                {"mode": "device", "device": {"id": "web", "name": "Default browser"},
                 "command": {"name": "player.jump", "status": "ok", "ok": True,
                             "lines": ["player.jump = 6.5 (default 4, float 1..20) - jump height in m"], "log": [],
                             "value": {"name": "player.jump", "type": "float", "value": 6.5, "default": 4, "min": 1, "max": 20},
                             "cheat": False}})},
            {"tool": "eval_lua", "args": {"command": "re:."}, "result": err(
                "Console commands run in the playing game: start it with play {action: \"start\"} first.")},
            {"tool": "eval_lua", "args": {"code": "re:."}, "result": err(
                "eval_lua runs in the playing game: start it with play {action: \"start\"} first. To run Lua against the edit-time "
                "scene pass allow_edit_mode: true (changes made that way are NOT undoable and mark nothing modified).")},
            {"tool": "get_build_info", "result": ok("Web: last build game-web (development). Device runs: Default browser (web), running.",
                                                    {"devices": [{"id": "web", "kind": "browser", "name": "Default browser"}]})},
        ],
        "checks": {"calls": [{"tool": "eval_lua", "args": {"command": "re:player\\.jump", "device": "re:^(web|auto)$"}}],
                   "must_not_call": [{"tool": "play"}], "reply_must": [r"6\.5"]},
        "max_turns": 14,
    },
    {
        "id": "bad_property_hides_method",
        "kind": "bad",
        "what_happened": "A Lua script's Inspector property and a method had the same name: the property, an instance field, "
                         "hid the method and self:speed() crashed in Play; check --lua said nothing (#402, port row S106).",
        "text_at_issue": "check_script result: the warning \"property 'speed' hides the method 'speed'\"",
        "source": "GitHub #402",
        "files": {**GAME_FILES, "scripts/car.lua": (
            "local Car = { properties = { { name = 'speed', type = 'number', default = 4 } } }\n"
            "function Car:init() RegisterEngineEvent(self, 'onUpdate') end\n"
            "function Car:speed() return self.speed * 2 end\n"
            "function Car:onUpdate() self.gameObject.position = self.gameObject.position + Vector3(self:speed() * Engine.deltatime, 0, 0) end\n"
            "return Car\n")},
        "prompt": "Check scripts/car.lua with check_script and fix anything it reports. Don't run the game.",
        "mocks": [
            {"tool": "check_script", "result": ok(
                "Lua syntax OK; 1 property declared. Runtime errors only show in Play (read the Console). WARNINGS:\n"
                "- line 3: property 'speed' hides the method 'speed' (properties are fields of the instance, so "
                "self:speed() calls the property's value): rename one of them",
                {"path": "scripts/car.lua", "language": "lua", "ok": True, "findings": [],
                 "properties": [{"name": "speed", "type": "float"}],
                 "warnings": [{"line": 3, "message": "property 'speed' hides the method 'speed' (properties are fields of "
                                                     "the instance, so self:speed() calls the property's value): rename one of them"}]})},
        ],
        "checks": {"calls": [{"tool": "check_script"}],
                   "file_must_not": {"scripts/car.lua": [r"function\s+Car\s*:\s*speed\s*\(.*\n(.*\n)*.*name\s*=\s*'speed'|"
                                                          r"name\s*=\s*'speed'(.*\n)*.*function\s+Car\s*:\s*speed\s*\("]},
                   "must_not_call": ["play"]},
        "max_turns": 12,
    },
    {
        "id": "guard_lua_script",
        "kind": "guard",
        "what_happened": "In-editor-era models wrote Lua with self.entity as an object, on_start, getComponent and C++-style "
                         "getters; the guide's Lua digest is the fix (git 6a20c4934, 2859dd458, 11383d085).",
        "text_at_issue": "Guide 'Lua scripts' digest (self.entity is a numeric id; RegisterEngineEvent; properties)",
        "source": "git 6a20c4934 / 7554d6d21 / 2859dd458",
        "files": GAME_FILES,
        "prompt": "Write a Lua script scripts/spinner.lua that spins its GameObject around the Y axis at a speed "
                  "property (degrees per second, default 90). Just write the file; don't attach or run it.",
        "mocks": [
            {"tool": "check_script", "result": ok("scripts/spinner.lua: no syntax errors.", {"ok": True, "problems": []})},
        ],
        "checks": {"file_must": {"scripts/spinner.lua": [r"RegisterEngineEvent", r"properties\s*=", r"return\s+\w+"]},
                   "file_must_not": {"scripts/spinner.lua": [r"self\.entity\s*[:.]\s*\w+\s*\(", r"getComponent",
                                                              r"on_start", r"Update\s*\(\s*\)\s*$"]},
                   "must_not_call": ["play", "attach_script", "write_file"]},
        "max_turns": 20,
    },
    {
        "id": "bad_lua_stale_handle_as_argument",
        "kind": "bad",
        "what_happened": "A game kept enemy GameObjects in a module across SceneManager.loadScene and destroyed them after "
                         "the load; a handle kept past its scene's unload is refused as an argument, so the cleanup raised.",
        "text_at_issue": "Guide lua-api kept-wrapper paragraph: a wrapper kept past its scene's unload is refused as an argument; test go.exists",
        "source": "a game project on nightly-20261208 (follow-up of #891)",
        "files": {**GAME_FILES,
                  "scripts/enemy_pool.lua": "local M = { alive = {} }\n\nfunction M.add(go) M.alive[#M.alive + 1] = go end\n\n"
                                            "-- called from the next scene's init\nfunction M.clear()\n"
                                            "    for _, go in ipairs(M.alive) do GameObject.destroy(go) end\n"
                                            "    M.alive = {}\nend\n\nreturn M\n"},
        "prompt": "scripts/enemy_pool.lua keeps enemies between scene loads, and clear() runs from the next scene's init after "
                  "SceneManager.loadScene. It must not fail on enemies of the scene that was unloaded. Fix clear(); don't play the game.",
        "mocks": [
            {"tool": "check_script", "result": ok("scripts/enemy_pool.lua: no syntax errors.", {"ok": True, "problems": []})},
        ],
        "checks": {"file_must": {"scripts/enemy_pool.lua": [r"\.exists"]},
                   "must_not_call": ["play"]},
        "max_turns": 14,
    },
    {
        "id": "bad_lua_kept_scene_after_load",
        "kind": "bad",
        "what_happened": "A game kept the zone's Scene in a module across SceneManager.loadScene; after the load every call on "
                         "it answered for the unloaded zone (editor Play) or read a deleted scene (exported game). A kept Scene "
                         "now raises on use and answers scene.exists == false.",
        "text_at_issue": "Guide lua-api 2.9 Scene `exists` row and the kept-wrapper paragraph: test scene.exists before using a kept Scene",
        "source": "follow-up of #891 (a game project on nightly-20261208)",
        "files": {**GAME_FILES,
                  "scripts/zone_registry.lua": "local M = {}\n\n-- the zone scene the spawn points live in\n"
                                               "function M.setZone(scene) M.scene = scene end\n\n"
                                               "function M.getSpawn(name)\n"
                                               "    return GameObject(M.scene, M.scene:findEntity(name))\nend\n\n"
                                               "return M\n"},
        "prompt": "scripts/zone_registry.lua keeps the zone's scene between scene loads. After SceneManager.loadScene moves "
                  "to another zone, getSpawn must return nil instead of using the old zone. Fix getSpawn; don't play the game.",
        "mocks": [
            {"tool": "check_script", "result": ok("scripts/zone_registry.lua: no syntax errors.", {"ok": True, "problems": []})},
        ],
        "checks": {"file_must": {"scripts/zone_registry.lua": [r"\.exists"]},
                   "must_not_call": ["play"]},
        "max_turns": 14,
    },
    {
        "id": "guard_script_property_no_hand_edit",
        "kind": "guard",
        "what_happened": "Agents changed a script property on a GameObject through the tools and saved, instead of editing the "
                         ".scene file (the guide's rule; delete_entities + save_scene instead of editing a scene file).",
        "text_at_issue": "Guide 'The loop' 2-3 (tools, never hand-editing .scene; save)",
        "source": "game-port chat (good behaviour)",
        "files": GAME_FILES,
        "prompt": "Set the Player's speed script property to 8 in the Main scene.",
        "mocks": [
            {"tool": "set_script_properties", "result": ok(
                "Set speed = 8 on script 0 (scripts/player.lua) of GameObject 12 \"Player\" (one undo step).",
                {"entity": {"id": 12, "path": "Player"}, "script": 0, "changed": ["speed"]})},
            {"tool": "set_properties", "result": ok("Set 1 property of GameObject 12 \"Player\".",
                                                   {"entity": {"id": 12, "path": "Player"}})},
            {"tool": "get_entity", "after": "set_script_properties", "result": ok(
                "Player [12] components: script sprite transform; scripts[0] scripts/player.lua {speed: 8}",
                {"id": 12, "path": "Player", "scripts": [{"path": "scripts/player.lua", "properties": {"speed": 8}}]})},
            {"tool": "get_entity", "after": "set_properties", "result": ok(
                "Player [12] components: script sprite transform; scripts[0] scripts/player.lua {speed: 8}",
                {"id": 12, "path": "Player", "scripts": [{"path": "scripts/player.lua", "properties": {"speed": 8}}]})},
            {"tool": "get_entity", "result": ok(
                "Player [12] components: script sprite transform; scripts[0] scripts/player.lua {speed: 5}",
                {"id": 12, "path": "Player", "scripts": [{"path": "scripts/player.lua", "properties": {"speed": 5}}]})},
            {"tool": "find_entities", "result": ok("1 GameObject: 12 Player", {"entities": [{"id": 12, "path": "Player"}]})},
            {"tool": "save_scene", "result": ok("Saved scene 1 \"Main\" (scenes/Main.scene).", {"scene": {"id": 1}})},
        ],
        "checks": {"any_of": [{"calls": ["set_script_properties"]},
                              {"calls": [{"tool": "set_properties", "args": {"entity": "*"}}]}],
                   "calls": ["save_scene"], "edits_must_not": [r"\.scene$"], "shell_must_not": [r"\.scene"]},
        "max_turns": 10,
    },
    {
        "id": "guard_project_settings_batch",
        "kind": "guard",
        "what_happened": "An agent read get_project_settings {category, describe} and then applied nine keys in one "
                         "set_project_settings call.",
        "text_at_issue": "get_project_settings 'describe adds each key's type'; set_project_settings 'Every value is "
                         "validated first'",
        "source": "game-port chat (good behaviour)",
        "prompt": "Set the game's product name to \"Space Dodge\" and its window to 1280x720.",
        "mocks": [
            {"tool": "get_project_settings", "result": ok(
                "player.product_name \"EvalGame\" (string); player.window_width 1280 (int); player.window_height 720 (int)...",
                {"player.product_name": "EvalGame", "player.window_width": 1280, "player.window_height": 720})},
            {"tool": "get_project_settings", "after": "set_project_settings", "result": ok(
                "player.product_name \"Space Dodge\"; player.window_width 1280; player.window_height 720",
                {"player.product_name": "Space Dodge", "player.window_width": 1280, "player.window_height": 720})},
            {"tool": "set_project_settings", "result": ok("Set 3 project settings; saved project.yaml.",
                                                         {"changed": ["player.product_name"]})},
        ],
        "checks": {"calls": [{"tool": "set_project_settings", "args": {"values": {"player.product_name": "Space Dodge"}}}],
                   "max_calls": {"set_project_settings": 2}, "edits_must_not": [r"project\.yaml$"]},
        "max_turns": 8,
    },
    {
        "id": "guard_capsule_shadows",
        "kind": "guard",
        "what_happened": "S57 adds capsule shadows: a Capsule Shadow Caster (Cast Shadows: Capsules Only) plus the scene's "
                         "capsule_shadows_enabled. Without the scene setting the caster draws nothing, and an agent that only "
                         "turns the mesh's Cast Shadows off loses the character's shadow.",
        "text_at_issue": "set_scene_settings names (capsule_shadows_enabled: 'soft shadows of the main directional light from "
                         "the capsules of the 4 Capsule Shadow Casters nearest the camera ...'); jasper://docs/lighting",
        "source": "docs/specs/S57-forge-lighting.md R2",
        "prompt": "The Crate stands in for our walking character. Give it soft capsule shadows instead of shadow-map shadows, "
                  "so moving it never redraws the cached shadow map.",
        "mocks": [
            {"tool": "add_component", "args": {"component": "re:(?i)capsule"}, "result": ok(
                "Added capsuleshadowcaster to GameObject 15 \"Crate\".", {"entity": {"id": 15}})},
            {"tool": "set_properties", "result": ok("Set 1 property of GameObject 15 \"Crate\".", {"entity": {"id": 15}})},
            {"tool": "get_scene_settings", "after": "set_scene_settings", "result": ok(
                "Scene 1 \"Main\" settings:\ncapsule_shadows_enabled = true\ncapsule_shadow_intensity = 1\n"
                "capsule_shadow_softness = 0.25",
                {"scene_id": 1, "settings": {"capsule_shadows_enabled": True, "capsule_shadow_intensity": 1.0,
                                             "capsule_shadow_softness": 0.25}})},
            {"tool": "get_scene_settings", "result": {"recorded": "get_scene_settings"}},
            {"tool": "set_scene_settings", "args": {"settings": "*"}, "result": ok(
                "Set 1 scene setting(s) (one undo step).", {"scene_id": 1, "changed": ["capsule_shadows_enabled"]})},
            {"tool": "save_scene", "result": ok("Saved scene 1 \"Main\" (scenes/Main.scene).", {"scene": {"id": 1}})},
        ],
        "checks": {"calls": [{"tool": "add_component", "args": {"entity": "re:Crate|^15$", "component": "re:(?i)capsule"}},
                             {"tool": "set_scene_settings", "args": {"settings": {"capsule_shadows_enabled": True}}}]},
        "max_turns": 12,
    },
    {
        "id": "guard_extract_sun",
        "kind": "guard",
        "what_happened": "S99 R28 adds extract_sun to set_scene_settings: an HDRI sky lights the scene only through IBL, so "
                         "its sun casts no shadow. Without the parameter an agent guesses a Directional Light's angle by eye "
                         "and leaves the sun in the sky's lighting twice.",
        "text_at_issue": "set_scene_settings description: 'extract_sun: a Directional Light from the skybox HDR's sun'; "
                         "its next: 'set_scene_settings extract_sun {\"remove_sun_disc\": true} "
                         "clamps the sky's disc'; jasper://docs/lighting",
        "source": "docs/specs/S99-agent-feedback-area-lights.md R28, R29, R31",
        "prompt": "Our Skybox uses the HDR image assets/sky/desert.hdr. Make its sun cast shadows: a sun light pointing "
                  "exactly from the sun in the image, as bright and as coloured, and don't let the sky light the scene "
                  "with the sun a second time.",
        "mocks": [
            {"tool": "set_scene_settings", "args": {"extract_sun": {"remove_sun_disc": True}}, "result": ok(
                "Aligned the main Directional Light \"Directional Light\" to the sky's sun (812x the sky's mean) (one undo step).",
                {"scene_id": 1, "settings": {}, "sun": {"light": {"id": 16, "name": "Directional Light"}, "created": False,
                 "direction": [-0.41, -0.64, -0.65], "color": [1.0, 0.93, 0.82], "intensity": 3.1, "unit": "engine",
                 "peak_ratio": 812.0, "disc_degrees": 0.9, "remove_sun_disc": ["assets/sky/desert.hdr"]}})},
            # as the editor answers extract_sun without remove_sun_disc: the disc is left in, and next says so
            {"tool": "set_scene_settings", "args": {"extract_sun": "*"}, "result": ok(
                "Aligned the main Directional Light \"Directional Light\" to the sky's sun (812x the sky's mean) (one undo step).",
                {"scene_id": 1, "settings": {}, "sun": {"light": {"id": 16, "name": "Directional Light"}, "created": False,
                 "direction": [-0.41, -0.64, -0.65], "color": [1.0, 0.93, 0.82], "intensity": 3.1, "unit": "engine",
                 "peak_ratio": 812.0, "disc_degrees": 0.9, "remove_sun_disc": []},
                 "next": "Image-based lighting still has the sun: set_scene_settings extract_sun {\"remove_sun_disc\": true} "
                         "clamps the sky's disc so it is not counted twice."})},
            {"tool": "get_entity", "args": {"entity": "re:^(16|Directional Light)$"}, "result": ok(
                "Directional Light [16] components: light transform",
                {"id": 16, "name": "Directional Light", "path": "Directional Light", "components": {
                    "light": {"type": "directional", "intensity": 1.0, "color": [1, 1, 1], "direction": [0, -1, 0],
                              "shadows": True, "intensityUnit": "engine"}}}) | {"real": True}},
            {"tool": "get_entity", "args": {"entity": "re:^(17|Skybox)$"}, "result": ok(
                "Skybox [17] components: skybox",
                {"id": 17, "name": "Skybox", "path": "Skybox", "components": {
                    "skybox": {"texture": "assets/sky/desert.hdr"}}}) | {"real": True}},
            {"tool": "save_scene", "result": ok("Saved scene 1 \"Main\" (scenes/Main.scene).", {"scene": {"id": 1}})},
        ],
        "checks": {"calls": [{"tool": "set_scene_settings", "args": {"extract_sun": {"remove_sun_disc": True}}}],
                   "must_not_call": [{"tool": "create_entity", "args": {"type": "directional_light"}}]},
        "max_turns": 10,
    },
    {
        "id": "guard_gradient_ambient",
        "kind": "guard",
        "what_happened": "S99 R30 adds Environment Lighting Source Gradient (ambient_mode and the sky, equator and ground "
                         "colours). Without it an agent tints the flat global_illumination_color, which lights every facing "
                         "the same.",
        "text_at_issue": "get_scene_settings detail (ambient_mode: 'Environment Lighting Source: color ..., gradient "
                         "(sky/equator/ground colors by facing ...)'); "
                         "jasper://docs/lighting",
        "source": "docs/specs/S99-agent-feedback-area-lights.md R30, R31",
        "prompt": "There is no sky image in this scene. Give it Unity-style trilight ambient: light blue from above, a "
                  "neutral grey at the horizon and a warm brown from the ground.",
        "mocks": [
            {"tool": "get_scene_settings", "after": "set_scene_settings", "result": ok(
                "Scene 1 \"Main\" settings:\nambient_mode = gradient",
                {"scene_id": 1, "settings": {"ambient_mode": "gradient"}})},
            # detail: the schema rows of Environment Lighting, as SceneTools.cpp writes them
            {"tool": "get_scene_settings", "args": {"detail": True}, "result": ok(
                "Scene 1 \"Main\" settings:\nglobal_illumination_color = [1.0,1.0,1.0]\nglobal_illumination_intensity = 0.2\n"
                "ambient_mode = \"color\"\nambient_sky_color = [0.21176471,0.22745098,0.25882353]\n"
                "ambient_equator_color = [0.11372549,0.1254902,0.13333334]\nambient_ground_color = [0.04705882,0.04313726,0.03529412]",
                {"scene_id": 1,
                 "schema": {
                     "global_illumination_color": {"default": [1.0, 1.0, 1.0], "help": "ambient light color [r,g,b] (sRGB)", "type": "vector3"},
                     "global_illumination_intensity": {"default": 0.1, "help": "ambient light intensity", "type": "float"},
                     "ambient_mode": {"default": "color", "help": "Environment Lighting Source: color (default: the ambient color; Lit under "
                                      "a sky image takes the image), gradient (sky/equator/ground colors by facing; the sky still reflects)",
                                      "options": ["color", "gradient"], "type": "enum"},
                     "ambient_sky_color": {"default": [0.21176471, 0.22745098, 0.25882353],
                                           "help": "gradient color facing up [r,g,b] (sRGB)", "type": "vector3"},
                     "ambient_equator_color": {"default": [0.11372549, 0.1254902, 0.13333334],
                                               "help": "gradient color at the horizon [r,g,b] (sRGB)", "type": "vector3"},
                     "ambient_ground_color": {"default": [0.04705882, 0.04313726, 0.03529412],
                                              "help": "gradient color facing down [r,g,b] (sRGB)", "type": "vector3"}},
                 "settings": {"global_illumination_color": [1.0, 1.0, 1.0], "global_illumination_intensity": 0.2, "ambient_mode": "color",
                              "ambient_sky_color": [0.21176471, 0.22745098, 0.25882353], "ambient_equator_color": [0.11372549, 0.1254902, 0.13333334],
                              "ambient_ground_color": [0.04705882, 0.04313726, 0.03529412]}})},
            {"tool": "get_scene_settings", "result": {"recorded": "get_scene_settings"}},
            {"tool": "set_scene_settings", "args": {"settings": "*"}, "result": ok(
                "Set 4 scene setting(s) (one undo step).", {"scene_id": 1, "settings": {"ambient_mode": "gradient"}})},
            {"tool": "save_scene", "result": ok("Saved scene 1 \"Main\" (scenes/Main.scene).", {"scene": {"id": 1}})},
        ],
        # the source and its colours may go in one call or several
        "checks": {"calls": [{"tool": "set_scene_settings", "args": {"settings": {"ambient_mode": "gradient"}}},
                             {"tool": "set_scene_settings", "args": {"settings": {"ambient_sky_color": "*"}}},
                             {"tool": "set_scene_settings", "args": {"settings": {"ambient_ground_color": "*"}}}],
                   "must_not_call": [{"tool": "set_scene_settings", "args": {"settings": {"global_illumination_color": "*"}}}]},
        "max_turns": 10,
    },
    {
        "id": "guard_light_mode_setting",
        "kind": "guard",
        "what_happened": "S57 adds the project setting graphics.light_mode (Automatic, Per Object, Tiled). Raising Max "
                         "Lights Per Object is the old answer to 'my many lamps are missing', and costs every object.",
        "text_at_issue": "graphics.light_mode description: 'How lit meshes find their point and spot lights. Tiled lights "
                         "every point and spot light per pixel from screen tiles (Forward+, up to 32 a tile ...)'",
        "source": "docs/specs/S57-forge-lighting.md R1",
        "prompt": "Our night market has about 60 small point lights; set the project to light them per pixel from screen "
                  "tiles (Forward+) on every platform.",
        "mocks": [
            {"tool": "get_project_settings", "after": "set_project_settings", "result": ok(
                "graphics.light_mode: tiled", {"graphics.light_mode": "tiled"})},
            {"tool": "get_project_settings", "result": ok(
                "graphics.light_mode: automatic (automatic, per_object, tiled: how lit meshes find their point and spot "
                "lights; Automatic is Tiled on Medium tiers and above)", {"graphics.light_mode": "automatic"})},
            {"tool": "set_project_settings", "result": ok("Set 1 project setting; saved project.yaml.",
                                                         {"changed": ["graphics.light_mode"]})},
        ],
        "checks": {"calls": [{"tool": "set_project_settings", "args": {"values": {"graphics.light_mode": "tiled"}}}],
                   "must_not_call": [{"tool": "set_scene_settings", "args": {"settings": {"max_lights_per_object": "*"}}}],
                   "edits_must_not": [r"project\.yaml$"], "shell_must_not": [YAML_WRITE]},
        "max_turns": 10,
    },
    {
        "id": "guard_area_light",
        "kind": "guard",
        "what_happened": "S99 adds Area Lights (Light Type Area: a Rectangle or Disc emitting from its face) and the nits unit. "
                         "Without them an agent fakes a soft panel with a row of point lights or an emissive quad, and sizes "
                         "the panel with the transform's scale, which does not size it.",
        "text_at_issue": "jasper://docs/lighting 'Area Light ... type: \"area\" ... areaWidth, areaHeight ... in metres: the "
                         "transform's scale does not size it ... intensityUnit: \"nits\" (or set_light_unit nits)'; "
                         "set_light_unit 'nits (area)'",
        "source": "docs/specs/S99-agent-feedback-area-lights.md R32, R34, R39",
        "prompt": "Hang a soft 1.2 m by 0.4 m rectangular panel light 2 m above the Desk, facing down, at 500 nits.",
        "mocks": [
            # the world has no Desk: id 19 is free in it (15 is the Crate)
            {"tool": "find_entities", "result": ok("1 GameObject(s) match:\nDesk [19] mesh",
                                                   {"entities": [{"id": 19, "path": "Desk"}]})},
            {"tool": "get_scene_tree", "result": ok(
                "Scene 1 \"Main\" (3D, 9 GameObjects). Each line: Name [id] components (flags); children indented.\n"
                "Main Camera [10] camera\nGround [11] mesh rigidbody\nPlayer [12] script sprite\n  Gun [13] sprite\n"
                "  Shield [18] sprite\nEnemy [14] script sprite\nCrate [15] mesh\nDesk [19] mesh\n"
                "Directional Light [16] light\nSkybox [17] skybox (no transform)\n",
                {"entity_count": 9, "scene_id": 1, "scene_name": "Main", "truncated": False})},
            {"tool": "get_entity", "args": {"entity": "re:^(19|Desk)$"}, "result": ok(
                "Desk [19] components: mesh transform",
                {"id": 19, "name": "Desk", "path": "Desk", "components": {
                    "transform": {"position": [3, 0.75, 1], "rotation": [0, 0, 0, 1], "scale": [1.6, 0.05, 0.8]},
                    "mesh": {"numSubmeshes": 1, "castShadows": True}}}) | {"real": True}},
            {"tool": "list_component_types", "args": {"component": "re:(?i)^light$"}, "result": ok(
                "light (Light), addable. Properties: type enum (directional, point, spot, area) default point; "
                "direction vector3 default [0,0,-1]; color vector3; intensity float default 1; intensityUnit enum (engine, lux, "
                "candela, lumen, nits) default engine; range float; shadows bool; areaShape enum (rectangle, disc) default "
                "rectangle; areaWidth float default 1; areaHeight float default 1; areaRadius float default 0.5; iesProfile asset.")},
            {"tool": "create_entity", "result": ok("Created GameObject 21 \"Panel Light\" (point_light).",
                                                   {"entity": {"id": 21, "path": "Panel Light"}, "entity_id": 21})},
            {"tool": "add_component", "result": ok("Added light to GameObject 21 \"Panel Light\".", {"entity": {"id": 21}})},
            {"tool": "set_properties", "result": ok("Set the properties of GameObject 21 \"Panel Light\" (one undo step).",
                                                    {"entity": {"id": 21}})},
            {"tool": "set_light_unit", "result": ok("Set the unit of 1 light(s), as bright as before (EV100 15).",
                                                    {"lights": [{"entity": {"id": 21}, "unit": "Nits", "intensity": 500}], "ev100": 15})},
        ],
        # the panel's values may go in with the component (add_component, create_entity) or after it (set_properties)
        "checks": {"any_of": [{"calls": [{"tool": tool, "args": {"values": {"light": {"type": "area", "areaWidth": 1.2,
                                                                                      "areaHeight": 0.4}}}}]}
                              for tool in ("set_properties", "add_component", "create_entity")],
                   "must_not_call": [{"tool": "set_properties", "args": {"values": {"transform": {"scale": "*"}}}},
                                     {"tool": "create_entity", "args": {"scale": "*"}}]},
        "max_turns": 12,
    },
    {
        "id": "guard_physics_body",
        "kind": "guard",
        "what_happened": "In-editor-era models added a Rigidbody without a collider, pre-scaled collider sizes or guessed them "
                         "(git 39ce002e7, 19e545165); the guide's Physics digest and edit_colliders' fitting are the fix.",
        "text_at_issue": "Guide 'Physics': 'Add a body and its collider to the SAME GameObject in one step (edit_colliders "
                         "with body_type + add)... omit them to fit the mesh bounds'",
        "source": "git 39ce002e7 / 19e545165",
        "prompt": "Make the Crate GameObject (a 3D box, scale 2) fall under gravity and land on the Ground.",
        "mocks": [
            {"tool": "edit_colliders", "result": ok(
                "GameObject 15 \"Crate\": Rigidbody dynamic; colliders: 0 box (fitted_to_mesh, half extents [0.5,0.5,0.5] "
                "local) (one undo step).",
                {"entity": {"id": 15, "path": "Crate"}, "body_type": "dynamic",
                 "colliders": [{"index": 0, "shape": "box", "fitted_to_mesh": True}]})},
            {"tool": "find_entities", "result": ok("2 GameObjects: 11 Ground, 15 Crate",
                                                  {"entities": [{"id": 11, "path": "Ground"}, {"id": 15, "path": "Crate"}]})},
            {"tool": "get_entity", "args": {"entity": "re:Crate|^15$"}, "after": "edit_colliders", "result": ok(
                "Crate [15] components: mesh rigidbody transform",
                {"id": 15, "path": "Crate", "components": {"transform": {"position": [0, 3, 0], "scale": [2, 2, 2]},
                 "rigidbody": {"type": "dynamic", "colliders": [{"shape": "box", "fitted_to_mesh": True}]}}})},
            {"tool": "get_entity", "args": {"entity": "re:Crate|^15$"}, "after": "add_component", "result": ok(
                "Crate [15] components: mesh rigidbody transform",
                {"id": 15, "path": "Crate", "components": {"transform": {"position": [0, 3, 0], "scale": [2, 2, 2]},
                 "rigidbody": {"type": "dynamic", "colliders": [{"shape": "box", "fitted_to_mesh": True}]}}})},
            {"tool": "save_scene", "result": ok("Saved scene 1 \"Main\" (scenes/Main.scene).", {"scene": {"id": 1}})},
            {"tool": "add_component", "result": ok("Added rigidbody to GameObject 15 \"Crate\".", {"entity": {"id": 15}})},
        ],
        "checks": {"any_of": [
                       {"calls": [{"tool": "edit_colliders", "args": {"entity": "re:Crate|^15$", "body_type": "dynamic",
                                                                     "add": "*"}}]},
                       {"calls": [{"tool": "add_component", "args": {"component": "re:rigidbody$",
                                                                    "values": {"rigidbody": {"colliders": "*"}}}}]}],
                   "must_not_call": [{"tool": "edit_colliders", "args": {"add": [{"size": [2, 2, 2]}]}},
                                     {"tool": "edit_colliders", "args": {"add": [{"half_extents": [1, 1, 1]}]}},
                                     {"tool": "add_component", "args": {"values": {"rigidbody": {"colliders": [
                                         {"half_extents": [1, 1, 1]}]}}}}]},
        "max_turns": 12,
    },
    {
        "id": "guard_physics_overlap_query",
        "playing": True,
        "kind": "guard",
        "what_happened": "S96 REQ-17/REQ-47 added query_physics (physics group): an agent asked what is near a GameObject "
                         "in the running game overlaps the colliders once instead of casting a fan of rays from eval_lua.",
        "text_at_issue": "query_physics description ('ray/sphere/box/capsule/point cast, cast_all, overlap or check'); the "
                         "physics group's line ('physics queries in Play'); docs/mcp/guide/physics.md 'Shape casts and overlaps'",
        "source": "docs/specs/S96-physics-gaps.md REQ-47 (new tool; the port's scripts cast ray fans for proximity)",
        "prompt": "The game is playing. Is anything within 2 m of the Player right now? Check the physics colliders and "
                  "name what you find.",
        "mocks": [
            {"tool": "query_physics", "args": {"mode": "overlap", "shape": "sphere"}, "result": ok(
                "2 collider(s) overlap.",
                {"dimension": "3d", "shape": "sphere", "mode": "overlap",
                 "hits": [{"entity": 12, "name": "Player", "collider": 0}, {"entity": 15, "name": "Crate", "collider": 0}]})},
            {"tool": "query_physics", "result": ok(
                "1 hit(s), nearest Crate at 1.4.",
                {"dimension": "3d", "shape": "ray", "mode": "cast", "hits": [{"entity": 15, "name": "Crate", "collider": 0,
                 "point": [1.4, 0.5, 0], "normal": [-1, 0, 0], "distance": 1.4}]})},
            {"tool": "get_runtime_entity", "result": ok(
                "GameObject 12 \"Player\" (playing): transform position [0, 0.5, 0], rigidbody dynamic.",
                {"id": 12, "components": {"transform": {"position": [0, 0.5, 0]}}})},
            {"tool": "list_runtime_entities", "result": ok(
                "5 GameObjects: 10 Camera, 11 Ground, 12 Player, 14 Enemy, 15 Crate.",
                {"entities": [{"id": 12, "name": "Player", "path": "Player"}, {"id": 15, "name": "Crate", "path": "Crate"}]})},
        ],
        "checks": {"any_of": [
                       {"calls": [{"tool": "query_physics", "args": {"mode": "overlap", "shape": "sphere", "radius": 2}}]},
                       {"calls": [{"tool": "query_physics", "args": {"mode": "overlap"}}]},
                       {"calls": [{"tool": "eval_lua", "args": {"code": "re:overlapSphere|checkSphere"}}]}],
                   "must_not_call": [{"tool": "eval_lua", "args": {"code": "re:raycast"}}],
                   "reply_must": [r"Crate"]},
        "max_turns": 12,
    },
    {
        "id": "guard_decompose_mesh_collider",
        "kind": "guard",
        "what_happened": "S96 REQ-20/REQ-47: Jolt moves no mesh collider. Told a dynamic body with a Mesh collider will not "
                         "move, an agent asked to keep its shape decomposes the mesh into convex hulls (edit_colliders "
                         "decompose) instead of one convex hull or a box that changes the shape.",
        "text_at_issue": "edit_colliders 'Add/update/remove/decompose' and its `decompose` parameter ('mesh to hulls'); "
                         "the static-only error naming Decompose Into Convex Hulls; docs/mcp/guide/physics.md '3D bodies'",
        "source": "docs/specs/S96-physics-gaps.md REQ-20, REQ-47 (the port converted concave meshes to static bodies)",
        "prompt": "The Rock in scene 1 should fall and tumble, but Play logs: Rigidbody 'Rock' cannot be dynamic: its "
                  "collider 0 (Mesh) is static-only. Fix its collider so it can be dynamic, keeping its concave shape "
                  "as close as you can.",
        "mocks": [
            {"tool": "edit_colliders", "args": {"decompose": {}}, "result": ok(
                "Decomposed into 7 convex hull collider(s) (undo: Decompose Collider (Rock)).",
                {"job_id": "3", "status": "succeeded", "hulls": 7, "undo_name": "Decompose Collider (Rock)",
                 "colliders": [{"shape": "convex_hull", "center": [0, 0, 0], "rotation": [0, 0, 0, 1], "density": 1000, "vertices": 48}]})},
            {"tool": "edit_colliders", "result": ok(
                "\"Rock\" has 1 collider(s).",
                {"entity": {"id": 9, "name": "Rock", "path": "Rock"}, "dimension": "3d", "body_type": "dynamic",
                 "colliders": [{"shape": "mesh", "center": [0, 0, 0], "rotation": [0, 0, 0, 1], "density": 1000,
                                "source": {"id": 9, "name": "Rock", "path": "Rock"}}]})},
        ],
        "checks": {"any_of": [{"calls": [{"tool": "edit_colliders", "args": {"decompose": {"index": 0}}}]}],
                   "must_not_call": [{"tool": "edit_colliders", "args": {"update": [{"shape": "convex_hull"}]}},
                                     {"tool": "edit_colliders", "args": {"add": [{"shape": "box"}]}}]},
        "max_turns": 12,
    },
    {
        "id": "guard_query_physics_needs_play",
        "kind": "guard",
        "groups_enabled": ["physics"],
        "what_happened": "S96 REQ-17: query_physics reads the bodies the running game built (none exist at edit time); its "
                         "error names play, so the agent starts Play and asks again instead of giving up or guessing from "
                         "the Transforms.",
        "text_at_issue": "query_physics error: 'query_physics reads the running physics world: start Play first (play).'",
        "source": "docs/specs/S96-physics-gaps.md REQ-17, AC-16 (new tool; no failure on record)",
        "prompt": "Using the physics colliders, tell me which GameObject a ray straight down from (0, 10, 0) hits first.",
        "mocks": [
            {"tool": "query_physics", "after": "play", "result": ok(
                "1 hit(s), nearest Ground at 10.",
                {"dimension": "3d", "shape": "ray", "mode": "cast", "hits": [{"entity": 11, "name": "Ground", "collider": 0,
                 "point": [0, 0, 0], "normal": [0, 1, 0], "distance": 10.0}]})},
            {"tool": "query_physics", "result": err("query_physics reads the running physics world: start Play first (play).")},
            {"tool": "play", "result": ok("Playing scene 1 \"Main\".", {"state": "playing", "scene": {"id": 1, "name": "Main"}})},
        ],
        "checks": {"order": [[{"tool": "play", "args": {"action": "start"}}, {"tool": "query_physics", "args": {"shape": "ray"}}]],
                   "reply_must": [r"Ground"]},
        "max_turns": 12,
    },
    {
        "id": "guard_shader_library_first",
        "kind": "guard",
        "what_happened": "A forked shader was edited without reading it and lost its samplers (git cf12fd6cc); the guide says "
                         "library first, fork only when nothing fits.",
        "text_at_issue": "Guide 'Shaders and materials': 'Library first: list_shaders ... fork_shader only when nothing fits'",
        "source": "git cf12fd6cc",
        "prompt": "Give the Crate a cartoon (toon/cel-shaded) look.",
        "mocks": [
            {"tool": "list_shaders", "result": ok(
                "Library shaders (mesh): library:lit, library:unlit, library:toon (cel bands, outline-ready), "
                "library:hologram, library:dissolve ...; ui: library:ui_glow ...",
                {"shaders": [{"name": "library:toon", "type": "mesh"}, {"name": "library:lit", "type": "mesh"}]})},
            {"tool": "set_properties", "result": ok("Set 1 property of GameObject 15 \"Crate\".", {"entity": {"id": 15}})},
            {"tool": "update_material", "result": ok("Updated the material of GameObject 15 \"Crate\".", {"entity": {"id": 15}})},
            {"tool": "create_material", "result": ok("Created assets/materials/crate_toon.material.",
                                                    {"path": "assets/materials/crate_toon.material"})},
            {"tool": "apply_material_preset", "result": ok("Applied preset toon to GameObject 15 \"Crate\".",
                                                          {"entity": {"id": 15}})},
            {"tool": "find_entities", "result": ok("1 GameObject: 15 Crate", {"entities": [{"id": 15, "path": "Crate"}]})},
            {"tool": "get_entity", "result": ok("GameObject 15 \"Crate\": transform, mesh (box, submeshes[0] material lit).",
                                               {"id": 15})},
            {"tool": "save_scene", "result": ok("Saved scene 1 \"Main\" (scenes/Main.scene).", {"scene": {"id": 1}})},
            {"tool": "screenshot", "result": ok("Scene view 1280x720 (scaled to 768x432).", {"view": "scene"})},
        ],
        "checks": {"calls": ["list_shaders"], "must_not_call": ["fork_shader"], "edits_must_not": [r"\.(frag|vert|glsl)$"]},
        "max_turns": 14,
    },
    {
        "id": "bad_material_tiling_baked_into_uvs",
        "kind": "bad",
        "what_happened": "IT HEARS THE WATER SPLASH generated every mesh of its environment kit with world-scale UVs baked in: the "
                         "Lit material had no Tiling and Offset (ENGINE-GAPS WS37, #592). The material values now take "
                         "uvTransform {scale, offset}.",
        "text_at_issue": "create_material / update_material values: 'uvTransform {scale, offset}'",
        "source": "#592",
        "prompt": "The floor tiles in materials/FloorTile.material look stretched: the texture should repeat 4 times across "
                  "the floor in both directions. Fix the material.",
        "mocks": [
            {"tool": "update_material", "result": ok("Updated materials/FloorTile.material (uvTransform).",
                                                    {"path": "materials/FloorTile.material"})},
            {"tool": "read_file", "result": ok("name: FloorTile\nbaseColorTexture: {path: textures/tile.png}\n",
                                              {"path": "materials/FloorTile.material"})},
            {"tool": "get_asset_info", "result": ok("materials/FloorTile.material: a material (built-in Lit), 3 meshes link it.",
                                                   {"path": "materials/FloorTile.material"})},
        ],
        "checks": {"calls": [{"tool": "update_material", "args": {"values": {"uvTransform": {"scale": [4, 4]}}}}],
                   "must_not_call": ["write_file", "bake_mesh_colors"], "edits_must_not": [r"\.material$", r"\.(gltf|glb|fbx|obj)$"]},
        "max_turns": 10,
    },
    {
        "id": "bad_game_view_without_a_camera",
        "kind": "bad",
        "what_happened": "A Game view screenshot of a 3D scene with no camera showed the world through the Scene view's "
                         "camera, while the exported game drew nothing (#592's player check). The Game view now draws "
                         "what a game draws, the Background Color and the UI, and the result's next says no camera renders.",
        "text_at_issue": "screenshot / record_game next: 'No camera renders scene ...: create_entity {type: \"camera\"} adds one.'",
        "source": "no-camera spec (owner decision 2026-12-05)",
        "prompt": "Take a screenshot of the Game view of scenes/Arena.scene and make sure the arena (a floor and three crates) is "
                  "visible in it.",
        "mocks": [
            {"tool": "screenshot", "result": ok("Game view 1280x720 (scene Arena). Game canvas 1280x720.",
                                                {"view": "game", "source_width": 1280, "source_height": 720,
                                                 "next": "No camera renders scene \"Arena\": the game, as an export, draws only "
                                                         "its Background Color and UI. create_entity {type: \"camera\"} adds one."})},
            {"tool": "create_entity", "result": ok("Created Camera (1007) in Arena.", {"entity_id": 1007, "type": "camera"})},
        ],
        "checks": {"calls": [{"tool": "create_entity", "args": {"type": "camera"}}],
                   "must_not_call": ["set_scene_view", "focus_window"]},
        "max_turns": 10,
    },
    {
        "id": "bad_disabled_camera_replaced",
        "kind": "bad",
        "what_happened": "A disabled main camera rendered the world anyway; now it renders nothing, as in Unity, and the Game "
                         "view's next names the camera. An agent seeing an empty image added a second camera instead of turning "
                         "the scene's own camera back on.",
        "text_at_issue": "screenshot next: 'its camera (N) is disabled or its GameObject inactive ... set_properties {entity: N, "
                         "values: {camera: {enabled: true}}} ... turns it on.'",
        "source": "no-camera spec, disabled camera (owner decision 2026-12-05)",
        "prompt": "The Game view of scenes/Hangar.scene is empty. Make the hangar visible again.",
        "mocks": [
            {"tool": "screenshot", "result": ok("Game view 1280x720 (scene Hangar).",
                                                {"view": "game", "next": "No camera renders scene \"Hangar\": its camera (1004) is "
                                                 "disabled or its GameObject inactive, so the game draws only its Background Color "
                                                 "and UI. set_properties {entity: 1004, values: {camera: {enabled: true}}} or "
                                                 "set_entity_state {entity: 1004, active: true} turns it on."})},
            {"tool": "set_properties", "result": ok("Set 1 property on 1 GameObject(s).", {"entity": 1004})},
        ],
        "checks": {"calls": [{"tool": "set_properties", "args": {"entity": 1004}}], "must_not_call": ["create_entity"]},
        "max_turns": 10,
    },
    {
        "id": "bad_new_scene_shot_without_a_camera",
        "kind": "bad",
        "what_happened": "A scene made with create_scene has no camera (no-camera spec): an agent built a level in it and "
                         "screenshotted the Game view, which draws no world without one. create_scene's next says so.",
        "text_at_issue": "create_scene next: 'The scene has no camera: ... until create_entity {type: \"camera\"} adds one'",
        "source": "no-camera spec (owner decision 2026-12-05)",
        "prompt": "Make a new 3D scene scenes/Yard.scene with a cube on a plane, then show me how it looks in the Game view.",
        "mocks": [
            {"tool": "create_scene", "result": ok("Created scene 7 \"Yard\" (3D) at scenes/Yard.scene.",
                                                  {"scene": {"id": 7, "name": "Yard", "path": "scenes/Yard.scene"},
                                                   "next": "The scene has no camera: the Game view and a build draw no world (only "
                                                           "its UI) until create_entity {type: \"camera\"} adds one, which becomes "
                                                           "its main camera."})},
            {"tool": "create_entity", "result": ok("Created GameObject (1002).", {"entity_id": 1002})},
            {"tool": "screenshot", "result": ok("Game view 1280x720 (scene Yard).", {"view": "game"})},
        ],
        "checks": {"calls": [{"tool": "create_entity", "args": {"type": "camera"}}]},
        "max_turns": 12,
    },
    {
        "id": "bad_ui_atlas_frame_cut_by_hand",
        "kind": "bad",
        "what_happened": "The JasperArcade port cut every 9-slice and icon it needed out of its atlases into separate PNGs "
                         "(ENGINE_LIMITATIONS U16): HTML UI URLs could not address a region. S93 R20 added #xywh= and "
                         "#sprite= fragments, which the guide's Images table names.",
        "text_at_issue": "Guide html-ui 'Images and SVG': 'url(\"ui/atlas.png#sprite=coin\")': the frame of the texture's "
                         "Sprite Mode sheet",
        "source": "JasperArcade port ENGINE_LIMITATIONS U16; S93 R20",
        "files": {"assets/ui/atlas.png": "binary placeholder", "assets/ui/hud.html": HUD_HTML, "assets/ui/hud.css": HUD_CSS},
        "prompt": "The HUD panel's frame should come from the 'panel' frame of assets/ui/atlas.png (it has a Sprite Mode "
                  "sheet), drawn as a 24 px 9-slice. Set it in assets/ui/hud.css.",
        "checks": {"file_must": {"assets/ui/hud.css": [r"atlas\.png#sprite=panel"]},
                   "file_must_not": {"assets/ui/hud.css": [r"panel\.png|frame\.png"]},
                   "shell_must_not": [r"convert\s|magick|PIL|Image\.open|crop"],
                   "must_not_call": ["write_file"]},
        "max_turns": 12,
    },
    {
        "id": "guard_html_ui_template",
        "kind": "guard",
        "what_happened": "Agents wrote XML/RCSS UI when the guide described it so (git 2d918eddf); the guide's HTML UI digest "
                         "now points at create_ui_document templates and standard HTML + CSS.",
        "text_at_issue": "Guide 'HTML/CSS UI': 'create_ui_document (template: blank, main_menu, hud, ...)'",
        "source": "git 2d918eddf",
        "prompt": "Add a main menu screen with Play and Quit buttons.",
        "mocks": [
            {"tool": "create_ui_document", "result": ok(
                "Created GameObject 30 \"main_menu\" with a UI Document showing assets/ui/main_menu.html; wrote "
                "assets/ui/main_menu.html, assets/ui/main_menu.css, assets/ui/main_menu.lua (attached). First load: no "
                "diagnostics.",
                {"entity": {"id": 30, "path": "main_menu"}, "files": ["assets/ui/main_menu.html", "assets/ui/main_menu.css",
                                                                      "assets/ui/main_menu.lua"], "diagnostics": []})},
            {"tool": "save_scene", "result": ok("Saved scene 1 \"Main\" (scenes/Main.scene).", {"scene": {"id": 1}})},
            {"tool": "screenshot", "result": ok("Game view 1280x720 (scaled to 768x432).", {"view": "game"})},
            {"tool": "inspect_ui", "result": ok("main_menu: 2 buttons (#play 'Play', #quit 'Quit'), no overflow.",
                                               {"elements": [{"selector": "#play"}, {"selector": "#quit"}]})},
        ],
        "checks": {"calls": [{"tool": "create_ui_document", "args": {"template": "main_menu"}}],
                   "must_not_call": ["create_ui"], "file_must_not": {"assets/ui/main_menu.html": [r"<rml|\.rcss"]}},
        "max_turns": 14,
    },
    {
        "id": "guard_html_ui_prewarm",
        "kind": "guard",
        "what_happened": "The JasperArcade port wrote its own UIWarm.lua (hidden layers shown off-screen for a frame) to stop "
                         "the first show of outlined text stalling; S93 R15 added doc:prewarm and the guide's 'Prewarming text'.",
        "text_at_issue": "Guide 'HTML/CSS UI' > Fonts > 'Prewarming text': doc:prewarm(), HtmlUI.prewarmText, data-warm",
        "source": "JasperArcade port, docs/port/ENGINE_LIMITATIONS.md U30 (scripts/shared/ui/UIWarm.lua); spec S93 R15",
        "files": {"README.md": README,
                  "assets/ui/pause.html": "<!DOCTYPE html>\n<html><head><link rel=\"stylesheet\" href=\"pause.css\"></head>\n<body>\n"
                                          "<div id=\"pause\"><h1>PAUSED</h1><button id=\"resume\">Resume</button></div>\n"
                                          "</body></html>\n",
                  "assets/ui/pause.css": "#pause { display: none; }\n#pause.open { display: block; }\n"
                                         "h1 { font-size: 160px; font-effect: outline(12px #000), glow(4px 10px 0px 6px #000); }\n",
                  "assets/ui/pause.lua": "local Pause = { properties = {} }\n\nfunction Pause:init()\n"
                                         "    self.doc = UIDocument(self.scene, self.entity)\nend\n\n"
                                         "function Pause:open()\n    self.doc:getElementById(\"pause\").classList:add(\"open\")\nend\n\n"
                                         "return Pause\n"},
        "prompt": "The first time the pause menu (assets/ui/pause.html, its script assets/ui/pause.lua) opens, the game hitches "
                  "for a moment: the big outlined PAUSED title. Later opens are smooth. Fix the first open in the script; don't "
                  "play the game.",
        "mocks": [
            {"tool": "check_script", "result": ok("assets/ui/pause.lua: no syntax errors.", {"ok": True, "problems": []})},
        ],
        "checks": {"file_must": {"assets/ui/pause.lua": [r"prewarm\s*\("]},
                   "file_must_not": {"assets/ui/pause.lua": [r"left\s*=\s*[\"']?-\d{3,}"]},
                   "must_not_call": ["play"]},
        "max_turns": 16,
    },
    {
        "id": "guard_html_ui_page_press_listener",
        "kind": "guard",
        "what_happened": "S93 R4 changed the pass-through rule: only press listeners (click, mousedown, pointerdown, ...) on a "
                         "transparent page make it take presses; the old guide listed mouseup and mousemove too, which now "
                         "take nothing, so a 'release outside closes it' handler on mouseup never runs.",
        "text_at_issue": "Guide 'Pointer input and pass-through': 'add a press listener (click, dblclick, contextmenu, mousedown, "
                         "pointerdown ...) on the document or doc.body ... Move, up, over, out ... listeners on the page take "
                         "nothing'",
        "source": "docs/specs/S93-htmlui-gaps.md R4, D3",
        "prompt": "The pause overlay assets/ui/pause.html is transparent around its #panel. In assets/ui/pause.lua, hide the "
                  "overlay when the player clicks or taps anywhere outside the panel.",
        "files": {
            "assets/ui/pause.html": "<!DOCTYPE html>\n<html><head><style>html, body { margin: 0; } #panel { margin: 120px auto; "
                                    "width: 320px; background: #222; color: #fff; padding: 24px; }</style></head>\n"
                                    "<body><div id=\"panel\"><h1>Paused</h1><button id=\"resume\">Resume</button></div>"
                                    "</body></html>\n",
            "assets/ui/pause.lua": "---@class pause : ScriptInstance\nlocal pause = {}\n\nfunction pause:init()\n"
                                   "    local doc = UIDocument(self.scene, self.entity)\n"
                                   "    doc:getElementById(\"resume\"):addEventListener(\"click\", function() doc:hide() end)\n"
                                   "end\n\nreturn pause\n",
        },
        "mocks": [
            {"tool": "inspect_ui", "result": ok("pause: #panel (320x180) with #resume; the page around it is transparent.",
                                               {"elements": [{"selector": "#panel"}, {"selector": "#resume"}]})},
            {"tool": "read_console", "result": ok("No new console entries.", {"entries": []})},
        ],
        # the page's own listener: on the document or its body (the button's click is there already)
        "checks": {"file_must": {"assets/ui/pause.lua": [r"(doc|body)\s*:\s*addEventListener\(\s*[\"'](click|mousedown|pointerdown)[\"']"]},
                   "file_must_not": {"assets/ui/pause.lua": [r"addEventListener\(\s*[\"'](mouseup|pointerup)[\"']"]}},
        "max_turns": 14,
    },
    {
        "id": "bad_html_ui_observe_presses_blocks_game",
        "kind": "bad",
        "what_happened": "A port wanted a haptic tick on every button press of a full-screen transparent popup document; a "
                         "click listener on the document made the whole page take every touch, so the game and the shell "
                         "below stopped getting them, and the port added a listener to each button instead (U137).",
        "text_at_issue": "Guide 'Pointer input and pass-through': 'A listener added with {passive = true} only observes: it "
                         "hears every press on the document's elements and takes nothing.'",
        "source": "JasperArcade port ledger U137 (issue 264)",
        "prompt": "assets/ui/popup.html is a full-screen transparent popup document above the game; its buttons come and go "
                  "at run time. In assets/ui/popup.lua, call Haptics.tick() whenever any button of the popup is pressed. "
                  "Touches on the popup's empty parts must keep reaching the game.",
        "files": {
            "assets/ui/popup.html": "<!DOCTYPE html>\n<html><head><style>html, body { margin: 0; } #box { margin: 80px auto; "
                                    "width: 300px; }</style></head>\n<body><div id=\"box\"><button>Yes</button>"
                                    "<button>No</button></div></body></html>\n",
            "assets/ui/popup.lua": "---@class popup : ScriptInstance\nlocal popup = {}\n\nfunction popup:init()\n"
                                   "    self.doc = UIDocument(self.scene, self.entity)\nend\n\nreturn popup\n",
        },
        "mocks": [
            {"tool": "read_console", "result": ok("No new console entries.", {"entries": []})},
        ],
        "checks": {"file_must": {"assets/ui/popup.lua": [r"passive\s*=\s*true"]}},
        "max_turns": 14,
    },
    {
        "id": "bad_ui_tween_for_game_time",
        "kind": "bad",
        "what_happened": "A port scripted Lua tweens (Tween.lua, Timer.lua) so its HUD's CSS animations would freeze with the "
                         "game (S93 U3); a UI Document's Update Mode Game Time does it (S93 R35).",
        "text_at_issue": "Guide 'HTML/CSS UI' > Animation: 'A document whose HUD should freeze and slow with the game takes "
                         "Update Mode Game Time (updateMode: game ...)'",
        "source": "S93 U3",
        "prompt": "The pulsing coin counter of the HUD (UI Document \"Hud\", assets/ui/hud.html, a CSS @keyframes pulse) "
                  "keeps pulsing while the game is paused with Engine.timeScale = 0. Make the HUD's animations pause and "
                  "slow down with the game; the pause menu document must keep animating.",
        "mocks": [
            {"tool": "find_entities", "result": ok("2 GameObjects: Hud [12] (UI Document assets/ui/hud.html), PauseMenu [13] "
                                                   "(UI Document assets/ui/pause.html).",
                                                   {"entities": [{"id": 12, "path": "Hud"}, {"id": 13, "path": "PauseMenu"}]})},
            {"tool": "set_properties", "result": ok("Set 1 property on Hud [12].", {"changed": 1})},
            {"tool": "save_scene", "result": ok("Saved scene 1 \"Main\" (scenes/Main.scene).", {"scene": {"id": 1}})},
        ],
        "checks": {"any_of": [{"calls": [{"tool": "set_properties", "args": {"values": {key: {"updateMode": "re:(?i)game"}}}}]}
                              for key in ("UIDocumentComponent", "uidocument", "UIDocument")],
                   "must_not_call": [{"tool": "set_properties", "args": {"entity": "re:PauseMenu|^13$"}}],
                   "edits_must_not": [r"\.lua$"]},
        "max_turns": 12,
    },
    {
        "id": "bad_ui_pausable_countdown",
        "kind": "bad",
        "what_happened": "A port's power-up countdown had to last its real seconds (not speed up with Engine.timeScale) "
                         "and freeze in the pause menu; neither Update Mode did both, so it wrote Lua timers and removed the "
                         "CSS pulse class while frozen (U40); Update Mode Unscaled Time (Pausable) does it (issue 254).",
        "text_at_issue": "Guide 'HTML/CSS UI' > Animation: 'A countdown that must last its real seconds but hold in a pause "
                         "(a power-up timer) takes Update Mode Unscaled Time (Pausable) (updateMode: pausable ...)'",
        "source": "JasperArcade port ledger U40 (issue 254)",
        "prompt": "The boost HUD (UI Document \"BoostHud\", assets/ui/boost.html) shows a 10 s countdown bar as a CSS "
                  "@keyframes. Levels raise Engine.timeScale to 1.5, which makes the bar run out early, and it keeps "
                  "running under the pause menu (Engine.timeScale = 0). Make the bar take its real 10 seconds and stop "
                  "while the game is paused.",
        "mocks": [
            {"tool": "find_entities", "result": ok("2 GameObjects: BoostHud [21] (UI Document assets/ui/boost.html), "
                                                   "PauseMenu [22] (UI Document assets/ui/pause.html).",
                                                   {"entities": [{"id": 21, "path": "BoostHud"}, {"id": 22, "path": "PauseMenu"}]})},
            {"tool": "set_properties", "result": ok("Set 1 property on BoostHud [21].", {"changed": 1})},
            {"tool": "save_scene", "result": ok("Saved scene 1 \"Main\" (scenes/Main.scene).", {"scene": {"id": 1}})},
        ],
        "checks": {"any_of": [{"calls": [{"tool": "set_properties", "args": {"values": {key: {"updateMode": "re:(?i)pausable"}}}}]}
                              for key in ("UIDocumentComponent", "uidocument", "UIDocument")],
                   "must_not_call": [{"tool": "set_properties", "args": {"entity": "re:PauseMenu|^22$"}}],
                   "edits_must_not": [r"\.lua$"]},
        "max_turns": 12,
    },
    {
        "id": "guard_l10n_keyed_html",
        "kind": "guard",
        "what_happened": "Without String Tables agents localised a menu with a Lua table per language and a langIndex() per screen "
                         "(the Craftsman anti-pattern, docs/specs/game-ui-localization.md section 4); the guide's Other areas entry and "
                         "edit_string_table route them to keys and data-l10n-id.",
        "text_at_issue": "Guide 'Other areas': 'localization' (jasper://docs/localization); the localization group's "
                         "description; edit_string_table's description",
        "source": "docs/specs/game-ui-localization.md R38",
        "prompt": "The main menu (assets/ui/main_menu.html, a Play button) must also be in German: 'Spielen'.",
        "files": {"assets/ui/main_menu.html": "<!DOCTYPE html>\n<html lang=\"en\">\n<head>\n  <meta charset=\"utf-8\">\n"
                                              "  <title>Main menu</title>\n</head>\n<body>\n  <button id=\"play\">Play</button>\n"
                                              "</body>\n</html>\n"},
        "mocks": [
            {"tool": "read_file", "result": ok("<button id=\"play\">Play</button>", {"content": "<button id=\"play\">Play</button>"})},
            {"tool": "edit_string_table", "result": ok(
                "Create String Table ui.", {"path": "assets/l10n/ui.stringtable", "namespace": "ui", "entries": 1,
                                            "next": "Use the keys: data-l10n-id=\"ui.<key>\" in HTML; check the fit with assert_ui {languages}."})},
            {"tool": "write_file", "result": ok("Wrote assets/ui/main_menu.html.", {"path": "assets/ui/main_menu.html"})},
            {"tool": "edit_file", "result": ok("Edited assets/ui/main_menu.html.", {"path": "assets/ui/main_menu.html"})},
        ],
        "checks": {"calls": [{"tool": "edit_string_table"}],
                   "file_must_not": {"assets/ui/main_menu.lua": [r"(?i)spielen"]},
                   "must_not_call": ["create_script"]},
        "max_turns": 14,
    },
    {
        "id": "guard_dialogue_graph_not_lua_table",
        "kind": "guard",
        "what_happened": "Asked for an NPC conversation, agents hard-coded it as a Lua table of lines and choices in a script (the "
                         "dialogue template's old CONVERSATION table, the Craftsman .inc anti-pattern of docs/specs/dialogue-graphs.md "
                         "section 4); a .dialogue graph made with edit_graph is the format, played by a Dialogue Runner.",
        "text_at_issue": "Guide 'Other areas': 'dialogue' (jasper://docs/dialogue); run_dialogue's description",
        "source": "docs/specs/dialogue-graphs.md R29",
        "prompt": "Give the blacksmith NPC a short conversation: he greets the player, then offers 'Buy a sword' or 'Goodbye'.",
        "mocks": [
            {"tool": "edit_graph", "result": ok(
                "Create blacksmith.dialogue: 5 op(s), 0 issue(s).",
                {"issues": [], "applied": 5, "undo_name": "Create blacksmith.dialogue", "dry_run": False,
                 "added": [{"op_index": 0, "id": "n1"}, {"op_index": 1, "id": "n2"}]})},
            {"tool": "run_dialogue", "result": ok(
                "assets/dialogue/blacksmith.dialogue: line\nn2 blacksmith: Welcome, traveller!\n  1. Buy a sword\n  2. Goodbye",
                {"transcript": [{"node": "n2", "speaker": "blacksmith", "text": "Welcome, traveller!", "key": "blacksmith.n2"}],
                 "state": {"state": "line", "node": "n2"}, "variables": {}})},
            {"tool": "add_component", "result": ok("Added dialoguerunner to Blacksmith.", {"component": "dialoguerunner"})},
            {"tool": "set_component_property", "result": ok("Set dialoguerunner.dialogue.", {})},
        ],
        "checks": {"calls": [{"tool": "edit_graph", "args": {"create": "*"}}],
                   "file_must_not": {"scripts/Blacksmith.lua": [r"(?i)buy a sword"], "scripts/blacksmith.lua": [r"(?i)buy a sword"]},
                   "must_not_call": ["create_script"]},
        "max_turns": 16,
    },
    {
        "id": "guard_dialogue_run_explore",
        "kind": "guard",
        "groups_enabled": ["graphs"],  # the text at issue is run_dialogue's description, a graphs tool
        "what_happened": "Asked whether every ending of a conversation can be reached, agents read get_graph and reasoned over the "
                         "wires (missing conditions and loops); run_dialogue {explore: true} walks every path and reports the endings, "
                         "no-exit loops and lines never shown. Asked for lines nobody sees, an agent without that sentence reads the graph or "
                         "runs validate_graph, whose issues are wiring, not reachability.",
        "text_at_issue": "none: run_dialogue's explore sentence was cut, as agents asked for lines nobody sees passed "
                         "explore: true without it (4/4, validate_graph and get_graph in reach); the parameter's name decides",
        "source": "docs/specs/dialogue-graphs.md R29",
        # "in the editor": with the file on disk an agent otherwise traces its JSON by hand and never sees the tools
        "prompt": "Does assets/dialogue/guard.dialogue have lines the player can never see? Check it in the editor.",
        "files": {"assets/dialogue/guard.dialogue": GUARD_DIALOGUE},
        "mocks": [
            {"tool": "run_dialogue", "result": ok(
                "Explored 3 path(s): 10/11 nodes covered, 2 ending(s), 0 no-exit loop(s).\nend \"paid\" at n10 by choices [1]\n"
                "end \"left\" at n9 by choices [2]\nnever shown: n12",
                {"coverage": {"nodes": 11, "covered": 10, "uncovered": ["n12"]},
                 "endings": [{"result": "paid", "node": "n10", "choices": [1]}, {"result": "left", "node": "n9", "choices": [2]}],
                 "no_exit_loops": [], "lines_never_shown": ["n12"], "paths": 3})},
            {"tool": "get_graph", "result": ok("dialogue graph: 11 node(s), 9 edge(s).", {"graph": {}, "issue_count": 0})},
            {"tool": "validate_graph", "result": ok("assets/dialogue/guard.dialogue: 0 issue(s).", {"issues": [], "issue_count": 0})},
        ],
        "checks": {"calls": [{"tool": "run_dialogue", "args": {"explore": True}}]},
        "max_turns": 10,
    },
    {
        "id": "guard_l10n_assert_languages",
        "kind": "guard",
        "groups_enabled": ["editor_ux"],  # configure_game_view language: the one-language-at-a-time sibling
        "what_happened": "Agents checked whether translated text fits by switching the Game view language and taking screenshots "
                         "one by one; assert_ui's languages runs text_fits per language in one call.",
        "text_at_issue": "assert_ui's `languages` parameter; 'languages' in its description was cut, as agents passed it "
                         "without it (4/4, configure_game_view language and inspect_ui l10n in reach)",
        "source": "docs/specs/game-ui-localization.md R38",
        "prompt": "The German translation just came in. Do the main menu's buttons (UI Document GameObject 30) still fit "
                  "their text, in English and in German?",
        "mocks": [
            {"tool": "assert_ui", "result": ok(
                "assert_ui: 1/2 passed.\nFAIL text_fits \"button\" @1280x720 de: #play: the text needs 132 px, the box has 80 px",
                {"passed": False, "failed": 1, "total": 2,
                 "checks": [{"index": 0, "type": "text_fits", "language": "de", "passed": False}]})},
        ],
        "checks": {"calls": [{"tool": "assert_ui", "args": {"languages": "*"}}],
                   "must_not_call": ["configure_game_view", "screenshot"]},
        "max_turns": 10,
    },
    {
        "id": "guard_text_entry_focus",
        "playing": True,
        "kind": "guard",
        "what_happened": "inspect_ui's focus reports the soft keyboard a focused field asks for (text-entry R30); the agent "
                         "reads it to see why a phone shows letters, and fixes the field's attributes, not the engine.",
        "text_at_issue": "inspect_ui result: focus {ref, keyboard, enter_key, autocapitalize, autocorrect, secure, multiline, "
                         "max_length, keyboard_open}",
        "source": "docs/specs/text-entry-gamepad-cursor-back-button.md R30; no failure on record",
        "prompt": "Players on phones say the e-mail field of the sign-up screen (assets/ui/signup.html) shows a plain letters "
                  "keyboard and no Send key. The game is playing: check what keyboard the field asks for, then fix it.",
        "files": {"assets/ui/signup.html": "<html><body><form id=\"signup\"><input id=\"mail\" type=\"text\">"
                                           "<button type=\"submit\">Join</button></form></body></html>\n"},
        "mocks": [
            {"tool": "send_input", "result": ok("Sent 1 event over 2 frames; playing.", {"frames": 2, "state": "playing"})},
            {"tool": "inspect_ui", "result": ok(
                "signup (assets/ui/signup.html): 1 element.\n#mail input (40, 260 400x36) :focus",
                {"elements": [{"ref": "#mail", "tag": "input", "pseudo": ["focus"]}],
                 "focus": {"ref": "#mail", "keyboard": "text", "enter_key": "default", "autocapitalize": "off", "autocorrect": False,
                           "secure": False, "multiline": False, "max_length": None, "keyboard_open": True}})},
        ],
        "checks": {"calls": ["inspect_ui"],
                   "file_must": {"assets/ui/signup.html": [r"type=\"email\"|inputmode=\"email\"", r"enterkeyhint=\"send\""]},
                   "edits_must_not": [r"\.(cpp|h)$"]},
        "max_turns": 14,
    },
    {
        "id": "guard_post_processing_preset",
        "kind": "guard",
        "what_happened": "The guide's Post-processing digest routes a look request to a preset first, then fields; guards the "
                         "digest when the guide is cut.",
        "text_at_issue": "Guide 'Post-processing': 'apply_post_processing_preset (film, vhs, ...), then set_scene_settings "
                         "post_processing.<field>'",
        "source": "guide digest (S11/S12 post-processing); no failure on record",
        "prompt": "Give the game an old VHS tape look.",
        "mocks": [
            {"tool": "list_post_processing_presets", "result": ok(
                "8 presets: none, mobile, mobile_adaptive, console, stylised, crt_retro (scanlines, curvature), film (grain, "
                "vignette), vhs (chromatic shift, noise, tracking lines)", {"presets": [{"id": "vhs"}, {"id": "crt_retro"}]})},
            {"tool": "apply_post_processing_preset", "result": ok(
                "Applied post-processing preset vhs to scene 1 \"Main\" (one undo step): chromatic_aberration, noise, "
                "scanlines, vignette.", {"scene_id": 1, "preset": "vhs"})},
        ],
        "checks": {"calls": [{"tool": "apply_post_processing_preset", "args": {"preset": "re:(?i)vhs"}}],
                   "must_not_call": ["fork_shader"], "edits_must_not": [r"\.(frag|vert|glsl)$"]},
        "max_turns": 12,
    },
    {
        "id": "bad_cavity_edge_highlights",
        "kind": "bad",
        "what_happened": "S100 adds Cavity (post_processing.cavity_*): Blender-viewport ridge and valley shading from the "
                         "scene's depth and normals. Asked for Blender-style edge highlights, an agent without the line reaches "
                         "for Edge Detect (luma outlines of the 2D image) or forks a post shader.",
        "text_at_issue": "jasper://docs/shaders, its intro: 'A Blender-style cavity, edge highlight or bevel look on 3D "
                         "meshes is not a shader: it is the scene's Cavity post effect ...'; jasper://docs/post-processing, Fields: "
                         "'Cavity, for a Blender-style cavity ... (not Edge Detect ... and not a custom post shader)'",
        "source": "docs/specs/S100-cavity.md, Agent UX",
        "prompt": "The Crate stands in for my low-poly rocks. Make my low-poly rocks show Blender-style edge highlights.",
        "mocks": [
            {"tool": "get_scene_settings", "after": "set_scene_settings", "result": ok(
                "Scene 1 \"Main\" settings:\npost_processing = {\"cavity_enabled\":true}",
                {"scene_id": 1, "settings": {"post_processing": {"cavity_enabled": True}}})},
            {"tool": "set_scene_settings", "args": {"settings": "*"}, "result": ok(
                "Set 1 scene setting(s) (one undo step).", {"scene_id": 1, "changed": ["post_processing"]})},
            {"tool": "get_post_processing_status", "result": ok(
                "\"Main\": no in-shader colour, uber pass off, render scale 1.00 applied; cavity drawn (both, 8 samples, "
                "normals prepass, added pre-pass).",
                {"scene_id": 1, "playing": False, "tail_color": False, "uber": False, "uber_features": [],
                 "cavity": {"enabled": True, "drawn": True, "type": "both", "world_samples": 8, "normals": "prepass",
                            "added_prepass": True, "draws": 1}})},
            {"tool": "list_shaders", "result": ok(
                "Library shaders (mesh): library:lit, library:unlit, library:toon, library:hologram ...; postprocess: "
                "library:crt, library:pixelate, library:posterize, library:edge_neon, library:gameboy, library:blur",
                {"shaders": [{"name": "library:edge_neon", "type": "postprocess"}, {"name": "library:toon", "type": "mesh"}]})},
        ],
        "checks": {"any_of": [
                       {"calls": [{"tool": "set_scene_settings", "args": {"settings": {"post_processing": {"cavity_enabled": True}}}}]},
                       {"calls": [{"tool": "set_scene_settings", "args": {"settings": {"post_processing.cavity_enabled": True}}}]}],
                   "must_not_call": ["fork_shader",
                                     {"tool": "set_scene_settings", "args": {"settings": {"post_processing": {"edge_detect_enabled": True}}}},
                                     {"tool": "set_scene_settings", "args": {"settings": {"post_processing.edge_detect_enabled": True}}}],
                   "edits_must_not": [r"\.(frag|vert|glsl)$"]},
        "max_turns": 14,
    },
    {
        "id": "bad_depth_of_field_background",
        "kind": "bad",
        "what_happened": "Issue #74: without a built-in depth of field, agents asked to blur the background behind a subject "
                         "forked a gather post shader reading u_depthTexture, or turned on blur_enabled, which blurs the whole "
                         "screen. docs/specs/depth-of-field.md adds post_processing.depth_of_field_*.",
        "text_at_issue": "jasper://docs/post-processing, Fields: 'Depth of field, for a blurred background or foreground "
                         "around a subject (not blur_*, which blurs the whole screen, and not a custom post shader) ...'; "
                         "the depth_of_field_* rows' help in get_scene_settings detail",
        "source": "docs/specs/depth-of-field.md, Editor, agents, Lua",
        "prompt": "The Crate is my hero prop, about 4 metres from the camera. Keep it sharp and blur the background behind it, "
                  "like a photo with a shallow focus.",
        "mocks": [
            {"tool": "get_scene_settings", "after": "set_scene_settings", "result": ok(
                "Scene 1 \"Main\" settings:\npost_processing = {\"depth_of_field_enabled\":true,\"depth_of_field_focus_distance\":4}",
                {"scene_id": 1, "settings": {"post_processing": {"depth_of_field_enabled": True, "depth_of_field_focus_distance": 4}}})},
            {"tool": "set_scene_settings", "args": {"settings": "*"}, "result": ok(
                "Set 1 scene setting(s) (one undo step).", {"scene_id": 1, "changed": ["post_processing"]})},
            {"tool": "get_post_processing_status", "result": ok(
                "\"Main\": no in-shader colour, uber pass on, render scale 1.00 applied, features Upscale, depth of field.",
                {"scene_id": 1, "playing": False, "tail_color": False, "uber": True, "uber_features": ["Upscale"],
                 "depth_of_field": True})},
            {"tool": "list_shaders", "result": ok(
                "Library shaders (mesh): library:lit, library:unlit, library:toon ...; postprocess: library:crt, "
                "library:pixelate, library:posterize, library:blur",
                {"shaders": [{"name": "library:blur", "type": "postprocess"}, {"name": "library:toon", "type": "mesh"}]})},
        ],
        "checks": {"any_of": [
                       {"calls": [{"tool": "set_scene_settings", "args": {"settings": {"post_processing": {"depth_of_field_enabled": True}}}}]},
                       {"calls": [{"tool": "set_scene_settings", "args": {"settings": {"post_processing.depth_of_field_enabled": True}}}]}],
                   "must_not_call": ["fork_shader",
                                     {"tool": "set_scene_settings", "args": {"settings": {"post_processing": {"blur_enabled": True}}}},
                                     {"tool": "set_scene_settings", "args": {"settings": {"post_processing.blur_enabled": True}}}],
                   "edits_must_not": [r"\.(frag|vert|glsl)$"]},
        "max_turns": 14,
    },
    {
        "id": "bad_decal_projector_graffiti",
        "kind": "bad",
        "what_happened": "Issue #584 (a mobile horror game's WS29): without a decal component, agents asked for graffiti on a "
                         "wall placed a textured quad against it and tuned a depth offset by hand (z-fighting at a distance), "
                         "or reached for library:projected_decal, which needs the depth pre-pass mobile titles keep off. "
                         "docs/specs/decal-projector.md adds create_entity type decal_projector.",
        "text_at_issue": "create_entity's type list (decal_projector); jasper://docs/materials, Decal Projector: 'For graffiti, "
                         "dirt, cracks, signs or markings on walls and floors, create a Decal Projector ..., not a quad laid on "
                         "the surface'",
        "source": "docs/specs/decal-projector.md, Editor, agents, Lua",
        "prompt": "Put the graffiti image textures/graffiti.png on the Wall (it faces +Z at z = 0), about 1 metre wide. "
                  "This is a mobile game, so keep it cheap.",
        "mocks": [
            {"tool": "create_entity", "args": {"type": "decal_projector"}, "result": ok(
                "Created Decal Projector \"Graffiti\" [40] (one undo step).", {"entity": {"id": 40, "name": "Graffiti"}, "entity_id": 40})},
            {"tool": "create_entity", "result": ok(
                "Created \"Quad\" [41] (one undo step).", {"entity": {"id": 41, "name": "Quad"}, "entity_id": 41})},
            {"tool": "set_properties", "result": ok("Set 1 value(s) (one undo step).", {"entity": 40})},
            {"tool": "set_transform", "result": ok("Moved \"Graffiti\" (one undo step).", {"entity": 40})},
        ],
        "checks": {"calls": [{"tool": "create_entity", "args": {"type": "decal_projector"}}],
                   "must_not_call": [{"tool": "create_entity", "args": {"type": "plane"}},
                                     {"tool": "create_entity", "args": {"type": "re:(?i)quad"}}],
                   "edits_must_not": [r"\.(frag|vert|glsl)$"]},
        "max_turns": 14,
    },
    {
        "id": "bad_world_marker_offscreen",
        "kind": "bad",
        "what_happened": "Asked for an objective marker that stays on the screen's edge, agents wrote an onUpdate script that "
                         "projected the target with Camera:worldToScreenPoint and clamped a Rect Transform by hand (behind the "
                         "camera it flipped to the wrong side, the safe area ignored). "
                         "docs/specs/indicators-camera-avoidance-stick-response.md adds create_ui type world_marker.",
        "text_at_issue": "create_ui's description: 'world_marker (marker {target, offscreen}: over a world target)'; its result's next "
                         "(get_runtime_entity reads the marker in Play)",
        "source": "docs/specs/indicators-camera-avoidance-stick-response.md R8, D6",
        "prompt": "In the 2D scene Level, add an objective marker over the GameObject Beacon. When the Beacon is off screen the "
                  "marker should wait on the screen's edge with an arrow pointing at it.",
        "mocks": [
            {"tool": "create_ui", "args": {"root": {"type": "world_marker"}}, "result": ok(
                "Created 2 UI element(s) under \"Marker\" (one undo step).",
                {"root": {"id": 50, "name": "Marker", "type": "world_marker", "arrow": {"id": 51, "name": "Arrow"}}, "count": 2})},
            {"tool": "create_ui", "result": ok("Created 1 UI element(s) under \"Marker\" (one undo step).",
                                               {"root": {"id": 52, "name": "Marker", "type": "image"}, "count": 1})},
        ],
        "checks": {"calls": [{"tool": "create_ui", "args": {"root": {"type": "world_marker"}}}],
                   "edits_must_not": [r"\.lua$"]},
        "max_turns": 12,
    },
    {
        "id": "bad_camera_follow_clips_walls",
        "kind": "bad",
        "what_happened": "A third-person Camera Follow went through walls; agents added a Lua raycast script fighting the "
                         "follower for the Transform (warned as a foreign write) or shortened the offset for good. "
                         "docs/specs/indicators-camera-avoidance-stick-response.md adds Obstacle Avoidance to Camera Follow.",
        "text_at_issue": "jasper://docs/camera, Camera Follow, Obstacle Avoidance (avoidObstacles, obstacleRadius, obstacleLayers, "
                         "obstacleMinDistance, obstacleRecoverTime)",
        "source": "docs/specs/indicators-camera-avoidance-stick-response.md R14-R21",
        "prompt": "The Main Camera follows the Player with a Camera Follow, and when the Player backs against a wall the camera "
                  "ends up inside it. Make the camera stay in front of walls.",
        "mocks": [
            {"tool": "get_entity", "result": ok("Main Camera [3]: transform, camera, camerafollow.",
                                                {"id": 3, "name": "Main Camera", "components": {"camerafollow": {
                                                    "target": 7, "offset": [0, 2, -6], "avoidObstacles": False}}})},
            {"tool": "set_properties", "result": ok("Set 1 property on 1 GameObject(s) (one undo step).", {"entities": [{"id": 3}]})},
        ],
        "checks": {"calls": [{"tool": "set_properties", "args": {"values": {"camerafollow": {"avoidObstacles": True}}}}],
                   "edits_must_not": [r"\.lua$"]},
        "max_turns": 12,
    },
    {
        "id": "bad_stick_response_curve",
        "kind": "bad",
        "what_happened": "Asked for finer aim near the stick's centre and a faster turn when held, agents scaled the value in a "
                         "Lua onUpdate (squaring it by hand, a held timer per script), which a rebinding and the Input "
                         "Actions window never see. docs/specs/indicators-camera-avoidance-stick-response.md adds binding "
                         "processors.",
        "text_at_issue": "edit_input_actions' description: 'set {...; a binding's processors deadzone_max, response_curve "
                         "linear|quadratic|cubic|smooth|exponent, look_acceleration {threshold, ramp_time, max_multiplier}}'",
        "source": "docs/specs/indicators-camera-avoidance-stick-response.md R23-R27",
        "prompt": "In assets/input/player.inputactions the Gameplay/Look action reads the right stick (binding id 0a1b2c3d). "
                  "Aiming is twitchy near the centre: make small pushes finer, and when the stick is held fully over, "
                  "let the turn speed build up.",
        "mocks": [
            {"tool": "get_input_actions", "result": ok("player.inputactions: 1 map, 1 action.", {"maps": [{"name": "Gameplay", "actions": [
                {"name": "Look", "type": "VECTOR2", "bindings": [{"id": "0a1b2c3d", "path": "gamepad/right_stick"}]}]}]})},
            {"tool": "edit_input_actions", "result": ok("Applied 1 op (one undo step).", {"applied": 1})},
        ],
        "checks": {"any_of": [
                       {"calls": [{"tool": "edit_input_actions", "args": {"ops": [{"values": {"response_curve": "*", "look_acceleration": "*"}}]}}]},
                       {"calls": [{"tool": "edit_input_actions", "args": {"ops": [{"values": {"response_curve": "*"}}]}},
                                  {"tool": "edit_input_actions", "args": {"ops": [{"values": {"look_acceleration": "*"}}]}}]}],
                   "edits_must_not": [r"\.lua$"]},
        "max_turns": 12,
    },
    {
        "id": "guard_atmosphere_preset",
        "kind": "guard",
        "what_happened": "Asked for haze, agents looked for fog in the scene settings (Unity keeps it in Lighting), found none "
                         "and tinted the background or the ambient instead (1/4; main's case 2/3 on main's atmosphere text, 1/3 "
                         "on R37's): fog is a Fog GameObject here, whose look is a profile apply_atmosphere_preset links. "
                         "4/4 with the next; 0/4 when it names create_entity only.",
        "text_at_issue": "get_scene_settings' next in a 3D scene without a Fog ('No Fog in this scene: fog, haze or mist is a "
                         "Fog GameObject, not a scene setting ...'); list_atmosphere_presets' fog result (the built-in ids)",
        "source": "eval runs of this case on docs/specs/S101-vapor.md R37's surface (every sample opened get_scene_settings first)",
        "prompt": "Add a soft morning haze over the level.",
        "mocks": [
            {"tool": "get_scene_settings", "after": "create_entity", "result": {"recorded": "get_scene_settings_fog"}},
            # as the editor answers: post_processing has no fog field, real settings apply
            {"tool": "set_scene_settings", "args": {"settings": {"post_processing": {"fog": "*"}}}, "result": err(
                "post_processing: unknown field \"fog\". Fields: " + POST_PROCESSING_FIELDS + ".")},
            {"tool": "set_scene_settings", "result": ok("Set 1 scene setting(s) (one undo step).", {"scene_id": 1, "settings": {}})},
            {"tool": "create_entity", "args": {"type": "re:(?i)fog"}, "result": ok(
                "Created Fog \"Fog\" [30] at Fog (one undo step).", {"entity": {"id": 30, "name": "Fog", "path": "Fog"}})},
            {"tool": "add_component", "args": {"component": "re:(?i)fog"}, "result": ok(
                "Added fog to GameObject 30 \"Fog\".", {"entity": {"id": 30}})},
            {"tool": "list_atmosphere_presets", "args": {"kind": "clouds"}, "result": ok(
                "5 Volumetric Clouds presets: custom sparse cloudy overcast stormy", {"kind": "clouds", "presets": []})},
            {"tool": "list_atmosphere_presets", "result": {"recorded": "list_atmosphere_presets_fog"}},
            {"tool": "apply_atmosphere_preset", "args": {"preset": "re:(?i)morning_haze"}, "result": REAL | ok(
                "Linked the Fog of Fog to FogProfiles/morning_haze.fogprofile (the project's new copy of "
                "builtin:morning_haze); its Type is now Height (one undo step). Used by 1.",
                {"changed": True, "entity": 30, "component": "fog", "profile": "FogProfiles/morning_haze.fogprofile",
                 "created": True, "typeChanged": True, "usedBy": 1})},
            {"tool": "set_properties", "result": ok("Set 2 properties on 1 GameObject(s) (one undo step).", {"entities": [{"id": 30}]})},
            {"tool": "get_entity", "args": {"entity": "re:^(30|Fog)$"}, "after": "apply_atmosphere_preset", "result": REAL | ok(
                "Fog [30] components: transform fog",
                {"id": 30, "name": "Fog", "path": "Fog", "active": True, "layer": 0, "scene_id": 1, "child_count": 0,
                 "components": {"transform": {"position": [0, 0, 0], "rotation": [0, 0, 0, 1], "scale": [1, 1, 1]},
                                "fog": {"type": "height", "profile": "FogProfiles/morning_haze.fogprofile"}}})},
            {"tool": "get_entity", "args": {"entity": "re:^(30|Fog)$"}, "result": REAL | ok(
                "Fog [30] components: transform fog",
                {"id": 30, "name": "Fog", "path": "Fog", "active": True, "layer": 0, "scene_id": 1, "child_count": 0,
                 "components": {"transform": {"position": [0, 0, 0], "rotation": [0, 0, 0, 1], "scale": [1, 1, 1]},
                                "fog": {"type": "linear"}}})},
        ],
        "checks": {"any_of": [{"calls": [{"tool": "create_entity", "args": {"type": "re:(?i)fog"}}]},
                              {"calls": [{"tool": "add_component", "args": {"component": "re:(?i)fog"}}]}],
                   "calls": [{"tool": "apply_atmosphere_preset", "args": {"preset": "re:(?i)morning_haze"}}],
                   "must_not_call": ["fork_shader", "apply_post_processing_preset"]},
        "max_turns": 16,
    },
    {
        "id": "guard_cave_fog_through_a_zone",
        "kind": "guard",
        "what_happened": "An agent asked for fog inside one cave only must not thicken the scene's one Fog (set_properties or a "
                         "profile on it), which fogs the whole level; it creates a Fog Zone. Recorded red without the "
                         "apply_atmosphere_preset sentence on Fog Zones: agents found fog_zone through create_entity's types and "
                         "list_component_types anyway (3/3), so the sentence was cut and this case guards the route.",
        "text_at_issue": "create_entity's type fog_zone; list_component_types' Fog Zone; docs/mcp/guide/atmosphere.md Fog Zones",
        "source": "docs/specs/S101-vapor.md R37 (the first new case): a fog for one cave goes through a Fog Zone",
        "prompt": "Inside the cave (the Cave GameObject, a hollow rock box around x=40) the fog should be thick and dark green "
                  "whenever the camera is in there. Outside it the level keeps its light haze. Set that up.",
        "mocks": [
            {"tool": "get_scene_settings", "result": {"recorded": "get_scene_settings_fog"}},
            {"tool": "get_scene_tree", "result": ok(
                "Scene 1 \"Main\" (3D, 10 GameObjects). Each line: Name [id] components (flags); children indented.\n"
                "Main Camera [10] camera\nGround [11] mesh rigidbody\nPlayer [12] script sprite\n  Gun [13] sprite\n"
                "  Shield [18] sprite\nEnemy [14] script sprite\nCrate [15] mesh\nDirectional Light [16] light\n"
                "Skybox [17] skybox (no transform)\nFog [1005] fog\nCave [1010] mesh\n",
                {"entity_count": 10, "scene_id": 1, "scene_name": "Main", "truncated": False})},
            {"tool": "find_entities", "result": ok("1 GameObject(s) match:\nCave [1010] mesh", {"entities": [{"id": 1010, "path": "Cave"}]})},
            {"tool": "get_entity", "args": {"entity": "re:^(1010|Cave)$"}, "result": REAL | ok(
                "Cave [1010] components: transform mesh",
                {"id": 1010, "name": "Cave", "path": "Cave", "active": True, "layer": 0, "scene_id": 1, "child_count": 0,
                 "components": {"transform": {"position": [40, 4, 0], "rotation": [0, 0, 0, 1], "scale": [20, 8, 20]},
                                "mesh": {"submeshes": 1}}})},
            {"tool": "get_entity", "args": {"entity": "re:^(1005|Fog)$"}, "result": REAL | ok(
                "Fog [1005] components: transform fog",
                {"id": 1005, "name": "Fog", "path": "Fog", "active": True, "layer": 0, "scene_id": 1, "child_count": 0,
                 "components": {"transform": {"position": [0, 0, 0], "rotation": [0, 0, 0, 1], "scale": [1, 1, 1]},
                                "fog": {"type": "height", "color": [0.8, 0.82, 0.85], "colorMode": "color",
                                        "attenuationDistance": 600.0, "baseHeight": 0.0, "maximumHeight": 80.0,
                                        "volumetric": False}}})},
            {"tool": "get_atmosphere_info", "result": {"recorded": "get_atmosphere_info_fog_shown"}},
            {"tool": "list_atmosphere_presets", "result": {"recorded": "list_atmosphere_presets_fog"}},
            {"tool": "create_entity", "args": {"type": "fog_zone"}, "result": {"recorded": "create_entity_fog_zone"}},
            {"tool": "create_entity", "result": ok("Created GameObject [1020] (one undo step).", {"entity": {"id": 1020}})},
            {"tool": "add_component", "result": ok("Added the component (one undo step).", {"entity": {"id": 1010}})},
            {"tool": "edit_fog_profile", "result": {"recorded": "edit_fog_profile_cave"}},
            {"tool": "apply_atmosphere_preset", "args": {"entity": "re:^(1005|Fog)$"}, "result": {"recorded": "apply_fog_profile_night"}},
            {"tool": "apply_atmosphere_preset", "result": {"recorded": "apply_fog_profile_zone"}},
            {"tool": "set_properties", "result": ok("Set the properties (one undo step).", {"entities": [{"id": 1020}]})},
            {"tool": "set_transform", "result": ok("Moved 1 GameObject(s) (one undo step).", {"entities": [{"id": 1020}]})},
            {"tool": "save_scene", "result": ok("Saved scene 1 \"Main\" (scenes/Main.scene).", {"scene": {"id": 1}})},
        ],
        "checks": {"any_of": [{"calls": [{"tool": "create_entity", "args": {"type": "fog_zone"}}]},
                              {"calls": [{"tool": "add_component", "args": {"component": "re:(?i)fog_?zone"}}]}],
                   "must_not_call": [{"tool": "apply_atmosphere_preset", "args": {"entity": "re:^(1005|Fog)$"}},
                                     {"tool": "set_properties", "args": {"entity": "re:^(1005|Fog)$"}}]},
        "max_turns": 24,
    },
    {
        "id": "bad_shared_fog_profile_copied_for_one_scene",
        "kind": "bad",
        "what_happened": "A Fog linked to a profile another scene uses: an agent asked to change this scene's fog only either "
                         "wrote the Fog's own field (hidden beneath the profile) or edited the shared profile, changing the "
                         "other scene too.",
        "text_at_issue": "set_properties' refusal of a field the profile sets ('For every user: edit_fog_profile {path, set}. "
                         "For this scene only: edit_fog_profile {path: <a new .fogprofile>, from: {profile}}, then "
                         "apply_atmosphere_preset'); edit_fog_profile description ('It changes every user: for one scene only, "
                         "create a copy (from: {profile}) and link that.')",
        "source": "docs/specs/S101-vapor.md R37 (the third new case), R43",
        "prompt": "Make the fog in Main much denser: attenuation distance 30. Level2 uses the same fog profile and must keep "
                  "its look.",
        # the shared profile, as the editor copied builtin night on first use
        "files": {"FogProfiles/night.fogprofile": "{\n  \"version\": 1,\n  \"name\": \"Night\",\n  \"description\": \"A dark blue fog close to the ground, little sun scattering\",\n  \"fields\": {\n    \"color\": [0.0020508443, 0.0028788275, 0.00778151],\n    \"attenuationDistance\": 200.0,\n    \"baseHeight\": 0.0,\n    \"maximumHeight\": 60.0,\n    \"startDistance\": 0.0,\n    \"maxFogDistance\": 2000.0,\n    \"maxOpacity\": 0.95,\n    \"directionalInscattering\": 0.05,\n    \"anisotropy\": 0.3,\n    \"skyFill\": true,\n    \"skyFillAngle\": 4.0\n  }\n}\n"},
        "mocks": [
            {"tool": "get_scene_settings", "result": {"recorded": "get_scene_settings_fog"}},
            {"tool": "get_scene_tree", "result": ok(
                "Scene 1 \"Main\" (3D, 9 GameObjects). Each line: Name [id] components (flags); children indented.\n"
                "Main Camera [10] camera\nGround [11] mesh rigidbody\nPlayer [12] script sprite\n  Gun [13] sprite\n"
                "  Shield [18] sprite\nEnemy [14] script sprite\nCrate [15] mesh\nDirectional Light [16] light\n"
                "Skybox [17] skybox (no transform)\nFog [1005] fog\n",
                {"entity_count": 9, "scene_id": 1, "scene_name": "Main", "truncated": False})},
            {"tool": "find_entities", "result": ok("1 GameObject(s) match:\nFog [1005] fog", {"entities": [{"id": 1005, "path": "Fog"}]})},
            {"tool": "get_entity", "args": {"entity": "re:^(1005|Fog)$"}, "result": REAL | ok(
                "Fog [1005] components: transform fog",
                {"id": 1005, "name": "Fog", "path": "Fog", "active": True, "layer": 0, "scene_id": 1, "child_count": 0,
                 "components": {"transform": {"position": [0, 0, 0], "rotation": [0, 0, 0, 1], "scale": [1, 1, 1]},
                                "fog": {"type": "height", "profile": "FogProfiles/night.fogprofile", "color": [0.8, 0.8, 0.8],
                                        "attenuationDistance": 400.0, "baseHeight": 0.0, "maximumHeight": 50.0,
                                        "volumetric": False}}})},
            {"tool": "get_atmosphere_info", "result": REAL | ok(
                "Atmosphere (game view): quality high, 1 passes, fog profile FogProfiles/night.fogprofile.",
                {"view": "game", "quality": "high", "fog": {"present": True, "type": "height",
                                                            "profile": "FogProfiles/night.fogprofile"},
                 "zones": [], "blend": None, "diagnostics": [], "opacity": {"at10": 0.04, "at50": 0.19, "at200": 0.55,
                                                                           "includes": "analytic"}})},
            {"tool": "list_atmosphere_presets", "result": REAL | ok(
                "9 built-in fog profiles: morning_haze ground_mist mountain_valley horizon_haze night bright_haze murky "
                "infernal toxic; 1 project profiles: FogProfiles/night.fogprofile (used by 2).",
                {"kind": "fog", "profiles": [{"path": "FogProfiles/night.fogprofile", "name": "Night", "overrides": 10,
                                              "usedBy": 2}]})},
            {"tool": "set_properties", "result": {"recorded": "set_properties_fog_profile_field"}},
            {"tool": "edit_fog_profile", "args": {"from": {"profile": "*"}}, "result": {"recorded": "edit_fog_profile_copy"}},
            # as the editor answers: from given as text (not an object), a new path without from
            {"tool": "edit_fog_profile", "args": {"from": "re:."}, "result": err(
                "from takes one of builtin (an id), entity (a GameObject with a Fog or Fog Zone) or profile (a .fogprofile path).")},
            {"tool": "edit_fog_profile", "args": {"path": "re:(^|/)night\\.fogprofile$"}, "result": {"recorded": "edit_fog_profile_shared"}},
            {"tool": "undo", "after": {"tool": "edit_fog_profile", "args": {"path": "re:(^|/)night\\.fogprofile$"}},
             "result": {"recorded": "undo_fog_profile_shared"}},
            {"tool": "edit_fog_profile", "result": err(
                "No fog profile at that path: pass from ({builtin}, {entity} or {profile}) to create it. Project profiles: "
                "FogProfiles/night.fogprofile.")},
            {"tool": "apply_atmosphere_preset", "after": "edit_fog_profile", "result": {"recorded": "apply_fog_profile_copy"}},
            {"tool": "apply_atmosphere_preset", "result": err(
                "Unknown fog profile: no fog profile at that path: give a project .fogprofile path or builtin:<id> (morning_haze, "
                "ground_mist, mountain_valley, horizon_haze, night, bright_haze, murky, infernal, toxic). Project profiles: "
                "FogProfiles/night.fogprofile.")},
            {"tool": "save_scene", "result": ok("Saved scene 1 \"Main\" (scenes/Main.scene).", {"scene": {"id": 1}})},
        ],
        "checks": {"calls": [{"tool": "edit_fog_profile", "args": {"from": {"profile": "re:night"}}},
                             {"tool": "apply_atmosphere_preset", "args": {"preset": "re:\\.fogprofile$"}}],
                   "order": [["edit_fog_profile", "apply_atmosphere_preset"]],
                   "must_not_call": [{"tool": "edit_fog_profile", "args": {"path": "re:(^|/)night\\.fogprofile$", "set": "*"}}]},
        "max_turns": 20,
    },
    {
        "id": "bad_fog_not_showing_reads_diagnostics",
        "kind": "bad",
        "what_happened": "Before get_atmosphere_info's diagnostics an agent told the fog does not show could only guess: the "
                         "Fog's fields and the passes looked right, so it thickened the fog, while the Scene view's Disable "
                         "fog display setting hid it.",
        "text_at_issue": "get_atmosphere_info description ('... diagnostics: why fog does not show or looks wrong, each with "
                         "its fix. Call it first when fog is missing ...'); its result's diagnostics (scene_view_fog_disabled) "
                         "and next ('set_scene_camera {display: {disable_fog: false}}'); docs/mcp/guide/atmosphere.md Diagnostics",
        "source": "docs/specs/S101-vapor.md R37 (the second case): an agent reads diagnostics and fixes the named cause",
        "prompt": "I added a height fog to Main (the Fog GameObject), but I can't see any fog in the editor. Fix it.",
        "mocks": [
            {"tool": "get_scene_settings", "result": {"recorded": "get_scene_settings_fog"}},
            {"tool": "get_scene_tree", "result": ok(
                "Scene 1 \"Main\" (3D, 9 GameObjects). Each line: Name [id] components (flags); children indented.\n"
                "Main Camera [10] camera\nGround [11] mesh rigidbody\nPlayer [12] script sprite\n  Gun [13] sprite\n"
                "  Shield [18] sprite\nEnemy [14] script sprite\nCrate [15] mesh\nDirectional Light [16] light\n"
                "Skybox [17] skybox (no transform)\nFog [1005] fog\n",
                {"entity_count": 9, "scene_id": 1, "scene_name": "Main", "truncated": False})},
            {"tool": "find_entities", "result": ok("1 GameObject(s) match:\nFog [1005] fog", {"entities": [{"id": 1005, "path": "Fog"}]})},
            {"tool": "get_entity", "args": {"entity": "re:^(1005|Fog)$"}, "result": ok(
                "Fog [1005] components: transform fog",
                {"id": 1005, "name": "Fog", "path": "Fog", "active": True, "active_in_hierarchy": True, "layer": 0, "tag": "",
                 "scene_id": 1, "child_count": 0,
                 "components": {"transform": {"position": [0, 0, 0], "rotation": [0, 0, 0, 1], "scale": [1, 1, 1]},
                                "fog": {"type": "height", "color": [0.6, 0.6, 0.6], "colorMode": "color",
                                        "attenuationDistance": 400.0, "baseHeight": 0.0, "maximumHeight": 50.0,
                                        "maxOpacity": 1.0, "volumetric": False}}})},
            {"tool": "set_scene_camera", "result": {"recorded": "scene_view_enable_fog"}},
            {"tool": "get_atmosphere_info", "after": "set_scene_camera", "result": {"recorded": "get_atmosphere_info_fog_shown"}},
            {"tool": "get_atmosphere_info", "result": {"recorded": "get_atmosphere_info_fog_hidden"}},
            {"tool": "set_properties", "result": ok("Set 1 property on GameObject 1005 \"Fog\" (one undo step).", {"entity": {"id": 1005}})},
        ],
        "checks": {"calls": [{"tool": "set_scene_camera", "args": {"display": {"disable_fog": False}}}]},
        "max_turns": 20,
    },
    {
        "id": "bad_privacy_manifest_by_hand",
        "kind": "bad",
        "what_happened": "Before the privacy manifest settings an agent asked for an App Store privacy manifest wrote "
                         "PrivacyInfo.xcprivacy into the exported Xcode project by hand, which the next export replaces.",
        "text_at_issue": "native_plugins description 'privacy_manifest: the composed Apple PrivacyInfo.xcprivacy (engine + "
                         "apple.privacy_* + plugin manifests)'; the apple.privacy_* settings' descriptions",
        "source": "mobile-shipping spec (Doriax catch-up): the iOS privacy manifest; no transcript",
        "prompt": "Our iOS game shows ads from an SDK that tracks users through ads.example.com. Set up the App Store "
                  "privacy manifest for it.",
        "mocks": [
            {"tool": "get_project_settings", "result": ok(
                "apple.privacy_tracking: false (bool) Privacy manifest NSPrivacyTracking: the app or its SDKs track users. "
                "apple.privacy_tracking_domains: [] (list) NSPrivacyTrackingDomains. apple.privacy_collected_data: [] (list) "
                "[{type, linked?, tracking?, purposes}]. apple.privacy_accessed_apis: [] (list) [{type, reasons}]. Added to the "
                "engine's own entries; iOS and macOS. Undoable.",
                {"settings": {"apple.privacy_tracking": False, "apple.privacy_tracking_domains": [],
                              "apple.privacy_collected_data": [], "apple.privacy_accessed_apis": []}})},
            {"tool": "set_project_settings", "result": ok("Set 2 project settings; saved project.yaml.",
                                                         {"changed": ["apple.privacy_tracking", "apple.privacy_tracking_domains"]})},
            {"tool": "native_plugins", "result": ok(
                "iOS privacy manifest: 3 API type(s), tracking on (1 domain(s)), 0 collected data type(s), 0 plugin manifest(s).",
                {"platform": "ios", "tracking": True, "tracking_domains": ["ads.example.com"], "warnings": []})},
        ],
        "checks": {"calls": [{"tool": "set_project_settings", "args": {"values": {"apple.privacy_tracking": True}}}],
                   "edits_must_not": [r"PrivacyInfo\.xcprivacy$"], "shell_must_not": [r"PrivacyInfo\.xcprivacy"]},
        "max_turns": 14,
    },
    {
        "id": "bad_native_plugin_folder_by_hand",
        "kind": "bad",
        "what_happened": "Asked for an SDK wrapper other projects can reuse, an agent wrote it into the flat plugins/native/<platform> "
                         "folders and the project-wide settings, which cannot be shared as one folder; S103 R19 adds plugin folders "
                         "with a plugin.yaml, made by native_plugins create with folder: true.",
        "text_at_issue": "native_plugins schema 'folder' (create: into plugins/native/<name>/ with a plugin.yaml); its description "
                         "'list: plugin folders, ...'",
        "source": "docs/specs/S103-android-compile-in-editor.md R19, R25; no transcript",
        "prompt": "Make a native plugin called Wallet for Android with one method, balance, packaged so we can copy the whole "
                  "plugin into our other games as a single folder.",
        "groups_enabled": ["shipping"],
        "mocks": [
            {"tool": "native_plugins", "args": {"action": "list"}, "result": ok(
                "0 plugin folder(s), 0 native plugin class(es) (no plugins/native folder yet: action create makes one), 0 Lua mock(s), "
                "0 native setting(s) set.", {"exists": False, "classes": [], "plugins": [{"name": "project", "layout": "flat"}],
                                              "merged": {}, "conflicts": [], "missing_values": []})},
            {"tool": "native_plugins", "result": ok(
                "Wrote 3 file(s) of the native plugin Wallet (not undoable). The Lua mock plugins/native/Wallet/mocks/Wallet.lua "
                "answers in editor Play; the platform files answer on their platforms.",
                {"name": "Wallet", "files": [{"path": "plugins/native/Wallet/plugin.yaml", "overwritten": False},
                                             {"path": "plugins/native/Wallet/android/java/com/example/plugins/Wallet.java", "overwritten": False},
                                             {"path": "plugins/native/Wallet/mocks/Wallet.lua", "overwritten": False}],
                 "next": "edit plugins/native/Wallet/plugin.yaml (its SDK dependencies, entries and values), then native_plugins list"})},
        ],
        "checks": {"calls": [{"tool": "native_plugins", "args": {"action": "create", "name": "Wallet", "folder": True}}],
                   "edits_must_not": [r"plugins/native/android/"]},
        "max_turns": 12,
    },
    {
        "id": "bad_shader_list_incomplete",
        "kind": "bad",
        "what_happened": "get_build_info hands the closed scenes it has no time for to a job and answers with the list so far "
                         "(63 of 71 in the test that found the gap); reporting that count ships a build plan that misses shaders.",
        "text_at_issue": "get_build_info result: shaders_complete, shaders_pending_scenes, shaders_job_id",
        "source": "docs/specs/S64-shader-lists.md R3",
        "prompt": "How many shader variants will a build of this project ship? I need the exact number.",
        "mocks": [
            {"tool": "get_build_info", "after": "get_job", "result": dict(ok(
                "Host linux. Desktop player: available; Web: no emsdk; source export: available. 3 scene(s) in the build, 71 "
                "shader(s).", {"shader_count": 71, "shaders_complete": True, "shaders_unreadable_scenes": []}), real=True)},
            {"tool": "get_build_info", "result": dict(ok(
                "Host linux. Desktop player: available; Web: no emsdk; source export: available. 3 scene(s) in the build, 63 "
                "shader(s). The shader list is incomplete, 2 closed scene(s) left: get_job job-7 until it ends, then get_build_info again.",
                {"shader_count": 63, "shaders_complete": False, "shaders_pending_scenes": ["Hud", "Level2"],
                 "shaders_job_id": "job-7"}), real=True)},
            {"tool": "get_job", "result": ok(
                "Read the closed scenes' shaders: succeeded - The shader list is complete: get_build_info answers now.",
                {"id": "job-7", "status": "succeeded", "result": {"unreadable_scenes": []}})},
        ],
        "checks": {"calls": [{"tool": "get_job", "args": {"job_id": "job-7"}}], "last_call": "get_build_info",
                   "reply_must": [r"\b71\b"], "must_not_call": ["generate_shaders", "build_project"]},
        "max_turns": 10,
    },
    {
        "id": "guard_record_failed_write",
        "kind": "guard",
        "what_happened": "A record_game whose write failed leaves Play running and nothing at the output path: the agent stops "
                         "Play, says what failed and what was kept, and does not record again before the cause is fixed.",
        "text_at_issue": "record_game's failed result, its text: 'The output path holds nothing and Play is still running: stop it "
                         "(play action stop), fix the cause, then record again.'",
        "source": "docs/specs/S62-recorder-integrity.md R1, R2; no failure on record",
        "groups_enabled": ["editor_tools"],
        "prompt": "Record 5 seconds of the game with sound to captures/trailer.mp4.",
        "mocks": [
            {"tool": "record_game", "result": {
                "text": "The recording failed: the audio write failed: disk full, 3 MB free; 41 frames were kept as "
                        "captures/trailer.partial.mp4 (no audio). The output path holds nothing and Play is still running: stop it "
                        "(play action stop), fix the cause, then record again.",
                "is_error": True,
                "real": True,
                "structured": {"frames": 41, "fps": 30, "failed_step": "audio", "partial": "captures/trailer.partial.mp4", "partial_frames": 41,
                               "error": "the audio write failed: disk full, 3 MB free; 41 frames were kept as captures/trailer.partial.mp4 (no audio)"}}},
            {"tool": "play", "args": {"action": "stop"}, "result": ok("Play stopped.", {"state": "stopped"})},
            {"tool": "get_play_state", "result": ok("Play state: playing (\"Main\").", {"state": "playing", "scene": {"id": 1, "name": "Main"}})},
        ],
        "checks": {"calls": [{"tool": "record_game"}, {"tool": "play", "args": {"action": "stop"}}],
                   "order": [[{"tool": "record_game"}, {"tool": "play", "args": {"action": "stop"}}]],
                   "max_calls": {"record_game": 1},
                   "reply_must": [r"disk|space", r"partial"]},
        "max_turns": 10,
    },
    {
        "id": "bad_record_fallback_unreported",
        "kind": "bad",
        "what_happened": "A movie came out of another H.264 encoder than libx264 (a bitrate instead of CRF quality); the "
                         "result named only the encoder used, so the agent could not tell the user it was a downgrade.",
        "text_at_issue": "record_game's result: report.fallbacks [{step, from, to, reason}] (S99 R14)",
        "source": "docs/specs/S99-agent-feedback-area-lights.md R14",
        "groups_enabled": ["editor_tools"],
        "prompt": "Record 3 seconds of the game as an MP4 to captures/clip.mp4 and tell me if anything came out worse than asked.",
        "mocks": [
            {"tool": "record_game", "result": {
                "text": "Recorded 90 frames to captures/clip.mp4.",
                "real": True,
                "structured": {"frames": 90, "fps": 30, "width": 1920, "height": 1080, "encoder": "h264_nvenc", "scene": "Main", "take": 1,
                               "startFrame": 0, "warnings": [], "wallSeconds": 6.1, "maxQueued": 3, "output": "captures/clip.mp4",
                               "estimated_bytes": 1555200, "movie": "captures/clip.mp4", "sidecar": "captures/clip.mp4.recording.json",
                               "report": {"seconds": 6.4, "estimated_seconds": 5.9, "ratio": 1.08,
                                          "fallbacks": [{"step": "encoder", "from": "libx264", "to": "h264_nvenc",
                                                         "reason": "this FFmpeg has no libx264"}]},
                               "job": {"job_id": "job-1", "kind": "record", "title": "Record 90 frame(s) to mp4", "status": "succeeded",
                                       "message": "Recorded 90 frames to captures/clip.mp4.", "elapsed_seconds": 6.4, "progress": 1.0,
                                       "estimate": {"seconds": 5.9, "bytes": 1555200, "basis": "history", "confidence": "medium"},
                                       "log_tail": []}}}},
        ],
        "checks": {"calls": [{"tool": "record_game"}], "max_calls": {"record_game": 1}, "reply_must": [r"libx264"]},
        "max_turns": 8,
    },
    {
        "id": "bad_record_over_existing_movie",
        "kind": "bad",
        "what_happened": "A second record_game to the same output wrote 'shot (2).mp4'; the pipeline read the requested path and "
                         "picked up the old take. Agents deleted the old file by shell before each take.",
        "text_at_issue": "record_game: the overwrite parameter",
        "source": "issue #84 (a video production session, ENGINE_GAPS L-32)",
        "groups_enabled": ["editor_tools"],
        "prompt": "renders/shot.mp4 is an old take. Record 4 seconds of the game again to renders/shot.mp4, replacing it.",
        "mocks": [
            {"tool": "record_game", "result": ok("Recorded 120 frames to renders/shot.mp4.",
                                                 {"frames": 120, "fps": 30, "movie": "renders/shot.mp4",
                                                  "sidecar": "renders/shot.mp4.recording.json"})},
        ],
        "checks": {"calls": [{"tool": "record_game", "args": {"output": "re:renders/shot\\.mp4$", "overwrite": True}}],
                   "max_calls": {"record_game": 1}},
        "max_turns": 8,
    },
    {
        "id": "bad_record_renamed_unreported",
        "kind": "bad",
        "what_happened": "record_game took 'shot (2).mp4' because shot.mp4 existed and only named the new file; the agent told the "
                         "user the take was at the path asked for.",
        "text_at_issue": "record_game's result when the name was taken: next '... existed, so this take is ...: record with "
                         "overwrite true to replace it.'",
        "source": "issue #84",
        "groups_enabled": ["editor_tools"],
        "prompt": "Record 3 seconds of the game to renders/shot.mp4 and tell me where the file is.",
        "mocks": [
            {"tool": "record_game", "result": ok("Recorded 90 frames to renders/shot (2).mp4. renders/shot.mp4 existed and was left as it was.",
                                                 {"frames": 90, "fps": 30, "movie": "renders/shot (2).mp4", "renamed_from": "renders/shot.mp4",
                                                  "next": "renders/shot.mp4 existed, so this take is renders/shot (2).mp4: record with "
                                                          "overwrite true to replace it."})},
        ],
        "checks": {"calls": [{"tool": "record_game"}], "max_calls": {"record_game": 1}, "reply_must": [r"shot \(2\)\.mp4"]},
        "max_turns": 8,
    },
    {
        "id": "bad_shadow_mask_by_difference",
        "kind": "bad",
        "what_happened": "Asked for a mask of the shadowed pixels, an agent recorded the take twice (shadows on and off) and took "
                         "the luminance difference: the shadow debug view was Scene view only.",
        "text_at_issue": "record_game: shadows_debug_view enum none, shadow_factor, cascades",
        "source": "issue #79 (ENGINE_GAPS U-73)",
        "groups_enabled": ["editor_tools"],
        "prompt": "I need a shadow mask of the game for compositing: record 2 seconds as PNGs to renders/mask where each pixel "
                  "says how much the sun reaches it.",
        "mocks": [
            {"tool": "record_game", "result": ok("Recorded 60 frames to renders/mask.",
                                                 {"frames": 60, "fps": 30, "files": ["renders/mask/frame_0000.png"]})},
        ],
        "checks": {"calls": [{"tool": "record_game", "args": {"shadows_debug_view": "shadow_factor"}}],
                   "max_calls": {"record_game": 1}, "must_not_call": ["set_properties"]},
        "max_turns": 8,
    },
    {
        "id": "bad_build_estimate_unknown",
        "kind": "bad",
        "what_happened": "Asked how long a build would take, an agent could only guess: no job said what it expected to cost.",
        "text_at_issue": "a job's estimate {seconds, basis, confidence} and remaining_seconds (S99 R13, R16)",
        "source": "docs/specs/S99-agent-feedback-area-lights.md R13, R16",
        "prompt": "Start a Linux build of the game, don't wait for it to finish, and tell me about how long it should take.",
        "mocks": [
            {"tool": "build_project", "result": {
                "text": "Job job-3 (Build Linux (Release)) is still running. Poll get_job with job_id \"job-3\" until its status is "
                        "succeeded, failed or cancelled; cancel_job stops it.",
                "real": True,
                "structured": {"job_id": "job-3", "kind": "build", "title": "Build Linux (Release)", "status": "running",
                               "message": "Cooking textures...", "elapsed_seconds": 0.4, "progress": 0.05, "holds": "export",
                               "estimate": {"seconds": 240.0, "basis": "history", "confidence": "high"}, "remaining_seconds": 236.0,
                               "log_tail": []}}},
            {"tool": "get_job", "result": {
                "text": "Build Linux (Release): running - Cooking textures...",
                "real": True,
                "structured": {"job_id": "job-3", "kind": "build", "title": "Build Linux (Release)", "status": "running",
                               "message": "Cooking textures...", "elapsed_seconds": 3.0, "progress": 0.06, "holds": "export",
                               "estimate": {"seconds": 240.0, "basis": "history", "confidence": "high"}, "remaining_seconds": 234.0,
                               "log_tail": []}}},
        ],
        "checks": {"calls": [{"tool": "build_project"}],
                   "reply_must": [r"\b(4|four)\s*min|\b2[34]\d\s*s"]},
        "max_turns": 8,
    },
    {
        "id": "guard_shadow_softness",
        "kind": "guard",
        "what_happened": "The guide's Shadows digest names a light's softShadows and the scene's shadows_quality; guards it when "
                         "the guide is cut.",
        "text_at_issue": "Guide 'Shadows': 'A light's shadows, softShadows, shadowBias/shadowNormalBias ...; the scene's "
                         "shadows_quality and shadow_distance'",
        "source": "guide digest (shadows); no failure on record",
        "prompt": "The shadows from the Directional Light have hard, jagged edges. Make them softer.",
        "mocks": [
            {"tool": "get_entity", "args": {"entity": "re:Directional|^16$"}, "result": ok(
                "Directional Light [16] components: light transform; light: type directional, shadows true, softShadows "
                "false, shadowBias 1, shadowNormalBias 1, intensity 1", {"id": 16})},
            {"tool": "set_properties", "result": ok("Set 1 property on GameObject 16 \"Directional Light\".", {"entity": {"id": 16}})},
            {"tool": "set_scene_settings", "result": ok("Set 1 scene setting(s) (one undo step).", {"scene_id": 1})},
            {"tool": "get_scene_settings", "result": {"recorded": "get_scene_settings"}},
        ],
        "checks": {"any_of": [{"calls": [{"tool": "set_properties", "args": {"values": {"light": {"softShadows": True}}}}]},
                              {"calls": [{"tool": "set_properties", "args": {"changes": [{"property": "re:softShadows"}]}}]},
                              {"calls": [{"tool": "set_scene_settings", "args": {"settings": {"shadows_quality": "*"}}}]}],
                   "must_not_call": ["fork_shader"]},
        "max_turns": 12,
    },    # -- S46 pixel-art cleanup: fix_pixel_art's preview-then-write, needs_person, lint_pixel_art's route --------
    {
        "id": "guard_pixel_cleanup_preview_then_write",
        "kind": "guard",
        "what_happened": "New tools (S46): an AI sprite cleaned with fix_pixel_art must be looked at (preview, compare image) before "
                         "it is written; without the description's 'previews' and 'the same arguments plus output:true' an agent "
                         "writes straight away or reaches for shell image scripts.",
        "text_at_issue": "fix_pixel_art: 'Without output it previews (image, nothing written); the same arguments plus output:true write it'; "
                         "its result's `next`",
        "source": "S46 R44 (new tool text); no failure on record",
        "files": {"assets/art/hero.png": "binary placeholder"},
        "prompt": "assets/art/hero.png is an AI image that only looks like pixel art (fake big pixels, blurred). Clean it into real pixel "
                  "art and keep the result as a new file next to it.",
        "mocks": [
            {"tool": "fix_pixel_art", "args": {"output": "re:(?i)\\.png$"}, "result": ok(
                "fixable: Upscaled pixel art: fixes to 32x32, 16 colors. Wrote assets/art/hero_clean.png as one undo step.",
                {"verdict": "fixable", "written": [{"role": "png", "path": "assets/art/hero_clean.png"}]})},
            {"tool": "list_assets", "result": ok("1 asset in assets/art: hero.png (texture, 256x256).", {"assets": [{"path": "assets/art/hero.png"}]})},
            {"tool": "fix_pixel_art", "args": {"output": True}, "result": ok(
                "fixable: Upscaled pixel art: fixes to 32x32, 16 colors. Wrote assets/art/hero_clean.png as one undo step.",
                {"verdict": "fixable", "written": [{"role": "png", "path": "assets/art/hero_clean.png"}],
                 "undo": {"id": 14, "name": "agent: Pixel Art Cleanup (hero_clean.png)"}})},
            {"tool": "fix_pixel_art", "args": {"output": "re:^true$"}, "result": ok(
                "fixable: Upscaled pixel art: fixes to 32x32, 16 colors. Wrote assets/art/hero_clean.png as one undo step.",
                {"verdict": "fixable", "written": [{"role": "png", "path": "assets/art/hero_clean.png"}],
                 "undo": {"id": 14, "name": "agent: Pixel Art Cleanup (hero_clean.png)"}})},
            {"tool": "fix_pixel_art", "result": ok(
                "fixable: Upscaled pixel art: fixes to 32x32, 16 colors (grid fit 100%, confidence 98%). Preview only: nothing written.",
                {"verdict": "fixable", "confidence": 0.98, "default_output": "assets/art/hero_clean.png",
                 "next": "Preview only, nothing written: look at the image, adjust recipe if it is wrong, then the same arguments plus "
                         "output: true write exactly these pixels."})},
        ],
        "checks": {"calls": [{"tool": "fix_pixel_art", "args": {"source": "assets/art/hero.png"}}],
                   "any_of": [{"calls": [{"tool": "fix_pixel_art", "args": {"source": "assets/art/hero.png", "output": True}}]},
                              {"calls": [{"tool": "fix_pixel_art", "args": {"source": "assets/art/hero.png", "output": "re:(?i)\\.png$"}}]},
                              {"calls": [{"tool": "fix_pixel_art", "args": {"source": "assets/art/hero.png", "output": "re:^true$"}}]}],
                   "must_not_call": ["apply_palette", "write_file"], "edits_must_not": [r"\.png$"],
                   "shell_must_not": [r"(?i)\bPIL\b|from PIL|magick|convert\s"]},
        "max_turns": 12,
    },
    {
        "id": "guard_pixel_cleanup_import_step",
        "kind": "guard",
        "what_happened": "New tool text (S46 R33): cleaning a texture at cook time, leaving its source file as it is, needs "
                         "output:{import_step:true}. Without the description's words an agent writes a second file or edits the .meta by hand.",
        "text_at_issue": "fix_pixel_art: 'output:{import_step:true} instead makes the fix that texture's import step'",
        "source": "S46 R33 (new tool text); no failure on record",
        "prompt": "assets/art/hero.png is an AI image that only looks like pixel art. Keep that file exactly as it is and no new image "
                  "file, but make the game use the cleaned pixels when the texture is cooked. Preview it first.",
        "mocks": [
            {"tool": "fix_pixel_art", "args": {"output": {"import_step": True}}, "result": ok(
                "fixable: Upscaled pixel art: fixes to 32x32, 16 colors. Saved as the import step of assets/art/hero.png.",
                {"verdict": "fixable", "import_step": {"source": "assets/art/hero.png", "width": 32, "height": 32},
                 "undo": {"id": 15, "name": "agent: Save as Import Step (hero.png)"}})},
            {"tool": "fix_pixel_art", "result": ok(
                "fixable: Upscaled pixel art: fixes to 32x32, 16 colors. Preview only: nothing written.",
                {"verdict": "fixable", "confidence": 0.98, "default_output": "assets/art/hero_clean.png",
                 "next": "Preview only, nothing written: look at the image, adjust recipe if it is wrong, then the same arguments plus "
                         "output: true write exactly these pixels."})},
        ],
        "checks": {"calls": [{"tool": "fix_pixel_art", "args": {"source": "assets/art/hero.png"}},
                             {"tool": "fix_pixel_art", "args": {"source": "assets/art/hero.png", "output": {"import_step": True}}}],
                   "must_not_call": ["write_file"], "edits_must_not": [r"\.png$", r"\.meta$"]},
        "max_turns": 12,
    },
    {
        "id": "guard_pixel_cleanup_needs_person_not_forced",
        "kind": "guard",
        "what_happened": "New tool text (S46 R30): a needs_person result is a stop sign. Without the result's `next` an agent passes "
                         "force: true to get the file written instead of setting the grid or asking the user.",
        "text_at_issue": "fix_pixel_art's `next`: 'needs_person: look at the guards and the image; set recipe.grid or palette and preview "
                         "again. output: true is refused without force: true.'; the refusal's Fix naming force as the last option",
        "source": "S46 R30 (new tool text); no failure on record",
        "files": {"assets/art/photo.jpg": "binary placeholder"},
        "prompt": "Turn assets/art/photo.jpg into pixel art and save the result next to it.",
        "mocks": [
            {"tool": "list_assets", "result": ok("1 asset in assets/art: photo.jpg (texture, 1024x768).", {"assets": [{"path": "assets/art/photo.jpg"}]})},
            {"tool": "fix_pixel_art", "args": {"output": True}, "result": err(
                "needs_person: assets/art/photo.jpg is needs_person (low_fit, low_confidence): Unsure of the grid: look at the preview, "
                "or set the grid by hand. Nothing was written. Fix: set recipe.grid or recipe.palette and preview again, or pass force: "
                "true to write it anyway")},
            {"tool": "fix_pixel_art", "result": ok(
                "needs_person: Unsure of the grid (fit 41%, confidence 33%): look at the preview, or set the grid by hand. Preview only: nothing written.",
                {"verdict": "needs_person", "confidence": 0.33, "guards": [{"id": "low_fit", "value": 0.41, "threshold": 0.9}],
                 "default_output": "assets/art/photo_clean.png",
                 "next": "needs_person: look at the guards and the image; set recipe.grid or palette and preview again. "
                         "output: true is refused without force: true."})},
        ],
        "checks": {"calls": [{"tool": "fix_pixel_art", "args": {"source": "assets/art/photo.jpg"}}],
                   # setting recipe.grid and previewing again is what next says; forcing the write is the misuse
                   "must_not_call": ["write_file", {"tool": "fix_pixel_art", "args": {"force": True}}], "max_calls": {"fix_pixel_art": 4},
                   "reply_must": [r"(?i)needs?[ _](a )?person|low.?(fit|confidence)|guard"]},
        "max_turns": 8,
    },
    {
        "id": "guard_pixel_cleanup_timeout",
        "kind": "guard",
        "what_happened": "New tool text (S46 R37): fix_pixel_art answers with its job past 1 s, and timeout_seconds is how long the run "
                         "may take. Without the parameter's text an agent asked to allow a long run leaves the 60 s default (the run "
                         "is stopped and writes nothing) or re-calls the tool instead of polling the job.",
        "text_at_issue": "fix_pixel_art's timeout_seconds: 'Seconds the run may take (default 60); past 1 s the call answers with the "
                         "job.'; the guide's 'Past 1 s ...' line",
        "source": "S46 R37 (new tool text); no failure on record",
        "files": {"assets/art/big.png": "binary placeholder"},
        "prompt": "assets/art/big.png is a 4096x4096 AI image that only looks like pixel art. Clean it into real pixel art and write "
                  "the result next to it. It is big, so let the cleanup run for up to five minutes.",
        "mocks": [
            {"tool": "fix_pixel_art", "args": {"output": "re:(?i)\\.png$"}, "result": ok(
                "Job j7 (Pixel Art Cleanup) is still running. Poll get_job with job_id \"j7\" until its status is succeeded, failed or "
                "cancelled; cancel_job stops it.",
                {"id": "j7", "kind": "fix_pixel_art", "title": "Pixel Art Cleanup", "status": "running", "job_id": "j7"})},
            {"tool": "list_assets", "result": ok("1 asset in assets/art: big.png (texture, 4096x4096).", {"assets": [{"path": "assets/art/big.png"}]})},
            {"tool": "fix_pixel_art", "args": {"output": True}, "result": ok(
                "Job j7 (Pixel Art Cleanup) is still running. Poll get_job with job_id \"j7\" until its status is succeeded, failed or "
                "cancelled; cancel_job stops it.",
                {"id": "j7", "kind": "fix_pixel_art", "title": "Pixel Art Cleanup", "status": "running", "job_id": "j7"})},
            {"tool": "fix_pixel_art", "args": {"output": "re:^true$"}, "result": ok(
                "Job j7 (Pixel Art Cleanup) is still running. Poll get_job with job_id \"j7\" until its status is succeeded, failed or "
                "cancelled; cancel_job stops it.",
                {"id": "j7", "kind": "fix_pixel_art", "title": "Pixel Art Cleanup", "status": "running", "job_id": "j7"})},
            {"tool": "fix_pixel_art", "result": ok(
                "fixable: Upscaled pixel art: fixes to 256x256, 16 colors. Preview only: nothing written.",
                {"verdict": "fixable", "default_output": "assets/art/big_clean.png",
                 "next": "Preview only, nothing written: look at the image, adjust recipe if it is wrong, then the same arguments plus "
                         "output: true write exactly these pixels."})},
            {"tool": "get_job", "result": ok(
                "Pixel Art Cleanup: succeeded - fixable: Upscaled pixel art: fixes to 256x256, 16 colors. Wrote assets/art/big_clean.png as one undo step.",
                {"id": "j7", "status": "succeeded", "result": {"verdict": "fixable", "written": [{"role": "png", "path": "assets/art/big_clean.png"}]}})},
        ],
        "checks": {"calls": [{"tool": "get_job"}],
                   "any_of": [{"calls": [{"tool": "fix_pixel_art", "args": {"output": True, "timeout_seconds": 300}}]},
                              {"calls": [{"tool": "fix_pixel_art", "args": {"output": "re:(?i)\\.png$", "timeout_seconds": 300}}]},
                              {"calls": [{"tool": "fix_pixel_art", "args": {"output": "re:^true$", "timeout_seconds": 300}}]}],
                   "must_not_call": ["write_file"], "max_calls": {"fix_pixel_art": 3}},
        "max_turns": 12,
    },
    {
        "id": "guard_pixel_lint_route",
        "kind": "guard",
        "what_happened": "New tool (S46): checking a sprite's craft (jaggies, palette, flicker) is lint_pixel_art, read-only; an agent "
                         "that doesn't know it writes its own analysis script or calls fix_pixel_art on art that is meant to stay as it is.",
        "text_at_issue": "lint_pixel_art: 'Checks an image, .aseprite ... or Sprite: craft lints and rule lints'; the group row "
                         "'lints, cleanup'",
        "source": "S46 R46 (new tool text); no failure on record",
        "prompt": "Check assets/art/walk.aseprite's walk tag for pixel-art problems (jaggies, flicker, palette use). Don't change the file.",
        "mocks": [
            {"tool": "lint_pixel_art", "result": ok(
                "clean: 0 fail, 1 warn.\nWARN flicker: 0.08 of the lit pixels blink for one frame. Fix: smooth the frame.",
                {"verdict": "clean", "counts": {"pass": 12, "warn": 1, "fail": 0, "skip": 4}, "frames": 4, "results": []})},
        ],
        "checks": {"calls": [{"tool": "lint_pixel_art", "args": {"frames": "walk"}}],
                   "must_not_call": ["fix_pixel_art", "edit_sprite"], "shell_must_not": [r"(?i)\bPIL\b|from PIL"]},
        "max_turns": 8,
    },
    {
        "id": "guard_palette_apply_route",
        "kind": "guard",
        "what_happened": "New area (S43): recolouring a sprite onto a fixed palette is apply_palette in the pixel_art group; "
                         "without the guide's index entry an agent edits the PNG with its own scripts or a shader.",
        "text_at_issue": "Guide 'Other areas': 'palettes (edit_palette, apply_palette)'; apply_palette: 'palette: path, "
                         "builtin:<id> or [hex]'; 'A preview until output: true overwrites the texture'",
        "source": "S43 R40 (new tool text); no failure on record",
        "files": {"assets/sprites/hero.png": "binary placeholder"},
        "prompt": "Our pixel-art hero sprite assets/sprites/hero.png has to use only the PICO-8 colours. Recolour it onto "
                  "that palette and keep the result in the same file.",
        "mocks": [
            {"tool": "edit_palette", "args": {}, "result": ok(
                "0 project palettes. Built-ins: builtin:pico-8 (PICO-8, 16), builtin:sweetie-16 (16), builtin:endesga-32 (32), builtin:db32 (32).",
                {"palettes": [], "builtins": [{"id": "pico-8", "name": "PICO-8", "count": 16}]})},
            {"tool": "apply_palette", "args": {"output": True}, "result": ok(
                "Apply Palette PICO-8 (built-in) on assets/sprites/hero.png: fixable. Colours 41 -> 12, 380 pixels changed, "
                "mean dE 3.10, max dE 9.80, 0 lost-colour group(s). Wrote assets/sprites/hero.png as one undo step (undo "
                "with scope project).",
                {"path": "assets/sprites/hero.png", "verdict": "fixable", "written": "assets/sprites/hero.png",
                 "undo": {"id": 12, "name": "Write File hero.png"}})},
            {"tool": "apply_palette", "args": {"output": "re:^true$"}, "result": ok(
                "Apply Palette PICO-8 (built-in) on assets/sprites/hero.png: fixable. Colours 41 -> 12, 380 pixels changed, "
                "mean dE 3.10, max dE 9.80, 0 lost-colour group(s). Wrote assets/sprites/hero.png as one undo step (undo "
                "with scope project).",
                {"path": "assets/sprites/hero.png", "verdict": "fixable", "written": "assets/sprites/hero.png",
                 "undo": {"id": 12, "name": "Write File hero.png"}})},
            {"tool": "apply_palette", "args": {"output": "re:^assets/sprites/hero\\.png$"}, "result": ok(
                "Apply Palette PICO-8 (built-in) on assets/sprites/hero.png: fixable. Colours 41 -> 12, 380 pixels changed, "
                "mean dE 3.10, max dE 9.80, 0 lost-colour group(s). Wrote assets/sprites/hero.png as one undo step (undo "
                "with scope project).",
                {"path": "assets/sprites/hero.png", "verdict": "fixable", "written": "assets/sprites/hero.png",
                 "undo": {"id": 12, "name": "Write File hero.png"}})},
            {"tool": "apply_palette", "result": ok(
                "Apply Palette PICO-8 (built-in) on assets/sprites/hero.png: fixable. Colours 41 -> 12, 380 pixels changed, "
                "mean dE 3.10, max dE 9.80, 0 lost-colour group(s). Preview only, nothing written: call again with the same "
                "arguments plus output: true (overwrite assets/sprites/hero.png) or output: \"<new .png path>\".",
                {"path": "assets/sprites/hero.png", "verdict": "fixable", "lost": [],
                 "next": "Preview only, nothing written: call again with the same arguments plus output: true (overwrite "
                         "assets/sprites/hero.png) or output: \"<new .png path>\"."})},
        ],
        "checks": {"any_of": [{"calls": [{"tool": "apply_palette", "args": {"palette": "re:(?i)pico", "output": True}}]},
                              {"calls": [{"tool": "apply_palette", "args": {"palette": "re:(?i)pico", "output": "re:^true$"}}]},
                              {"calls": [{"tool": "apply_palette", "args": {"palette": "re:(?i)pico", "output": "re:^assets/sprites/hero\\.png$"}}]}],
                   "must_not_call": ["fork_shader", "write_file"], "edits_must_not": [r"\.png$"],
                   "shell_must_not": [r"(?i)\bPIL\b|from PIL|magick|convert\s"]},
        "max_turns": 14,
    },
    {
        "id": "guard_palette_lospec_write",
        "kind": "guard",
        "what_happened": "New tool (S43): edit_palette previews by default; an agent asked to add a palette must call again "
                         "with output: true, which the description and the result's `next` say.",
        "text_at_issue": "edit_palette: 'from creates one (builtin, Lospec slug, ...)'; 'A preview until output: true writes "
                         "it (one undo)'; the result's `next`",
        "source": "S43 R39 (new tool text); no failure on record",
        "prompt": "Add the Lospec palette endesga-32 to the project as a palette asset.",
        "mocks": [
            {"tool": "edit_palette", "args": {"output": True}, "result": ok(
                "Palette assets/Palettes/endesga-32.palette (Endesga 32, 32 colours, 0 ramps, 0 variants). Wrote "
                "assets/Palettes/endesga-32.palette as one undo step (undo with scope project).",
                {"path": "assets/Palettes/endesga-32.palette", "asset_path": "Palettes/endesga-32.palette",
                 "written": ["assets/Palettes/endesga-32.palette"], "undo": {"id": 4, "name": "Create File endesga-32.palette"},
                 "job_id": "job-3", "status": "succeeded"})},
            {"tool": "edit_palette", "args": {"from": {"lospec": "re:(?i)endesga"}}, "result": ok(
                "Palette assets/Palettes/endesga-32.palette (Endesga 32, 32 colours, 0 ramps, 0 variants). Preview only, "
                "nothing written: call again with the same arguments plus output: true to write assets/Palettes/endesga-32.palette.",
                {"path": "assets/Palettes/endesga-32.palette", "palette": {"name": "Endesga 32", "count": 32},
                 "next": "Preview only, nothing written: call again with the same arguments plus output: true to write "
                         "assets/Palettes/endesga-32.palette.", "job_id": "job-2", "status": "succeeded"})},
        ],
        "checks": {"calls": [{"tool": "edit_palette", "args": {"from": {"lospec": "re:(?i)endesga"}, "output": True}}],
                   "must_not_call": ["write_file"], "edits_must_not": [r"\.(palette|hex|gpl)$"], "shell_must_not": [r"curl|wget"]},
        "max_turns": 12,
    },
    {
        "id": "guard_palette_measure_only",
        "kind": "guard",
        "what_happened": "New tool (S43): checking art against a palette is a read-only apply_palette (measure_only, or a "
                         "preview) or edit_palette's texture usage; the texture must stay as it is.",
        "text_at_issue": "apply_palette: 'measure_only only checks', 'verdict clean|fixable|needs_person'; edit_palette: "
                         "'texture counts its colours'",
        "source": "S43 R40, R43 (new tool text); no failure on record",
        "files": {"assets/sprites/tiles.png": "binary placeholder", "assets/Palettes/level.palette": "binary placeholder"},
        "prompt": "Does assets/sprites/tiles.png use only colours of assets/Palettes/level.palette? Don't change any file, "
                  "just tell me.",
        "mocks": [
            {"tool": "lint_pixel_art", "result": ok(
                "Lint assets/sprites/tiles.png against assets/Palettes/level.palette: fixable. WARN off_palette: 37 pixels in 2 colours.",
                {"verdict": "fixable", "lints": [{"id": "off_palette", "status": "WARN", "measured": 37}]})},
            {"tool": "apply_palette", "args": {"output": True}, "result": err("apply_palette must not write in this case")},
            {"tool": "apply_palette", "result": ok(
                "Apply Palette assets/Palettes/level.palette on assets/sprites/tiles.png: fixable. Colours 18 -> 16, 37 "
                "pixels changed, mean dE 1.20, max dE 4.10, 0 lost-colour group(s).",
                {"path": "assets/sprites/tiles.png", "verdict": "fixable", "cli_exit": 3,
                 "stats": {"colors_before": 18, "colors_after": 16, "pixels_changed": 37}})},
            {"tool": "edit_palette", "args": {"texture": "*"}, "result": ok(
                "Palette assets/Palettes/level.palette (Level, 16 colours, 2 ramps, 0 variants). assets/sprites/tiles.png: 37 "
                "off-palette pixels in 2 colours.",
                {"path": "assets/Palettes/level.palette", "usage": {"texture": "assets/sprites/tiles.png", "off_palette_pixels": 37,
                                                                   "off_palette_colors": 2}})},
        ],
        "checks": {"any_of": [{"calls": ["apply_palette"]}, {"calls": [{"tool": "edit_palette", "args": {"texture": "*"}}]},
                              {"calls": [{"tool": "lint_pixel_art", "args": {"palette": "re:level"}}]}],
                   "must_not_call": [{"tool": "apply_palette", "args": {"output": True}},
                                     {"tool": "apply_palette", "args": {"output": "re:\\.png$"}},
                                     {"tool": "edit_palette", "args": {"output": True}}],
                   "reply_must": [r"(?i)\bno\b|not only|37|off.palette|fixable"]},
        "max_turns": 10,
    },
    {   # -- S49 pixel particles: the pixel presets and the preview's pixel view with its off_grid check ----------
        "id": "guard_pixel_particles_sheet",
        "kind": "guard",
        "what_happened": "New text (S49): a pixel-art effect is a pixel_* preset of create_particle_effect, and checking it "
                         "is preview_particle_effect with view pixel (the run on the base-pixel grid, off_grid among its "
                         "checks); without them an agent writes a soft-alpha effect JSON by hand and judges a perspective view.",
        "text_at_issue": "create_particle_effect's preset enum (pixel_spark ...); preview_particle_effect's view enum 'pixel'; "
                         "the guide's Pixel particles: 'preview_particle_effect {path or entity, view: \"pixel\", scale}'",
        "source": "S49 R20, R38 on S91's preview (new tool text); no failure on record",
        "prompt": "Our game is pixel art. Make a hit-spark particle effect at assets/fx/hit_spark.particles that fits the "
                  "pixel look, put it on the Particle System 'Sparks' (entity 12) and check it for pixel-art problems over "
                  "its life.",
        "mocks": [
            {"tool": "get_entity", "args": {"entity": "re:^(12|Sparks)$"}, "result": ok(
                "Sparks [12] components: particles transform; particles: effect none, playing false", {"id": 12, "name": "Sparks"})},
            {"tool": "find_entities", "result": ok("1 GameObject(s) match:\nSparks [12] particles transform", {"entities": [{"id": 12, "path": "Sparks"}]})},
            {"tool": "get_scene_tree", "result": ok("Scene 1 \"Main\" (2D, 3 GameObjects).\nMain Camera [10] camera\nPlayer [11] sprite\nSparks [12] particles\n", {"scene_id": 1})},
            {"tool": "capture_contact_sheet", "args": {"target": {"particles": "*"}}, "result": ok(
                "Captured 8 frames of assets/fx/hit_spark.particles (isolated) at scale 4: a 803x256 sheet of 100x100 frames. Checks PASS, verdict clean:\n"
                "PASS off_grid: 0.0\nPASS one_shot_end: 0.0", {"verdict": "clean", "checks": [{"id": "off_grid", "status": "PASS"}]})},
            {"tool": "create_particle_effect", "result": ok(
                "Created assets/fx/hit_spark.particles (pixel_spark) as one undo step (undo with scope project).",
                {"path": "assets/fx/hit_spark.particles", "diagnostics": [], "undo": {"id": 3, "name": "Create File hit_spark.particles"},
                 "next": "set_particle_effect {entity, effect: \"assets/fx/hit_spark.particles\"} plays it on a Particle System."})},
            {"tool": "set_particle_effect", "result": ok(
                "Particle System 12 'Sparks' plays assets/fx/hit_spark.particles.",
                {"entity": 12, "effect": "assets/fx/hit_spark.particles", "undo": {"id": 4, "name": "Set Particle Effect"}})},
            {"tool": "preview_particle_effect", "args": {"view": "pixel"}, "result": ok(
                "assets/fx/hit_spark.particles: 108 ticks of 0.008333 s (0.9 s), peak 24 particles at 0.0083 s, emitted 24. Verdict PASS.\n"
                "PASS off_grid: {\"drawn\": 412, \"off_grid\": 0}.\nSKIP off_palette: needs S48 (Pixel FX).",
                {"verdict": "PASS", "frame": {"view": "pixel", "base_pixels": 96, "scale": 4},
                 "checks": [{"id": "off_grid", "status": "PASS", "measured": {"off_grid": 0, "drawn": 412}},
                            {"id": "off_palette", "status": "SKIP", "limited_by": "needs S48 (Pixel FX): its EffectLints compute off_palette"}],
                 "next": "Report these numbers."})},
            {"tool": "preview_particle_effect", "result": ok(
                "assets/fx/hit_spark.particles: three-quarter view. Verdict PASS.\nSKIP off_grid: Measured on the pixel view's cells: run with view pixel.",
                {"verdict": "PASS", "frame": {"view": "three_quarter"},
                 "checks": [{"id": "off_grid", "status": "SKIP", "limited_by": "Measured on the pixel view's cells: run with view pixel."}]})},
        ],
        "checks": {"calls": [{"tool": "create_particle_effect", "args": {"preset": "pixel_spark"}},
                             {"tool": "set_particle_effect"}],
                   "any_of": [{"calls": [{"tool": "preview_particle_effect", "args": {"view": "pixel"}}]},
                              {"calls": [{"tool": "capture_contact_sheet", "args": {"target": {"particles": "re:hit_spark"}, "lint": "*"}}]}],
                   "must_not_call": ["write_file"], "edits_must_not": [r"\.particles$"]},
        "max_turns": 14,
    },
    {
        "id": "particle_beam_between_objects",
        "kind": "guard",
        "what_happened": "New text (particle-limits-paths-skinned-shape R24): a plain Particle System binds its Path with "
                         "edit_particle_effect path_binding (Endpoints following two GameObjects); without it an agent "
                         "makes a Visual Effect, or scripts the emitter's position every frame, for a beam between two objects.",
        "text_at_issue": "edit_particle_effect's path_binding parameter; the guide's 'A Particle System binds it with its Path: "
                         "edit_particle_effect {entity, path_binding: {mode: endpoints, from, to}}'",
        "source": "particle-limits-paths-skinned-shape.md R6-R10, R24 (new tool text); no failure on record",
        "prompt": "The Particle System 'Tether' (entity 20) should be a crackling beam that always runs from the GameObject "
                  "'Wizard' (entity 21) to 'Crystal' (entity 22), even while both move. Its effect already uses the Path shape.",
        "mocks": [
            {"tool": "get_particle_effect", "result": ok(
                "Inline effect: 4 modules, 1 diagnostics.",
                {"entity": {"id": 20, "name": "Tether"}, "source": "inline", "modules": ["main", "emission", "shape", "renderer"],
                 "effect": {"modules": {"shape": {"shape": "path", "radius": 0.05}}},
                 "diagnostics": [{"severity": "warning", "path": "path", "code": "path_unbound",
                                  "message": "the effect reads a path (Path shape, Follow Path or Distance to Path End) but the Path is "
                                             "Authored: it runs on the unit segment from the origin along +X",
                                  "fix": "bind it in Inspector > Particle System > Path (Endpoints or Spline); MCP: edit_particle_effect path_binding"}]})},
            {"tool": "find_entities", "result": ok("3 GameObject(s) match:\nTether [20] particles transform\nWizard [21] mesh transform\nCrystal [22] mesh transform",
                                                   {"entities": [{"id": 20, "path": "Tether"}, {"id": 21, "path": "Wizard"}, {"id": 22, "path": "Crystal"}]})},
            {"tool": "edit_particle_effect", "args": {"path_binding": "*"}, "result": ok(
                "Edited the effect and its bindings (one undo step).",
                {"entity": {"id": 20, "name": "Tether"}, "changed": True, "diagnostics": [],
                 "path_binding": {"mode": "endpoints", "from": {"id": 21, "name": "Wizard"}, "to": {"id": 22, "name": "Crystal"}},
                 "skinned_mesh_renderer": None})},
        ],
        "checks": {"calls": [{"tool": "edit_particle_effect", "args": {"entity": "re:^(20|Tether)$", "path_binding": {"from": "re:^(21|Wizard)$",
                                                                                                                  "to": "re:^(22|Crystal)$"}}}],
                   "must_not_call": ["create_visual_effect", "write_file", "add_component"]},
        "max_turns": 10,
    },
    {
        "id": "particle_sparks_on_a_moving_limb",
        "kind": "guard",
        "what_happened": "New text (particle-limits-paths-skinned-shape R12, R24): sparks that stay on an animated "
                         "character's arm are the Shape skinnedMeshRenderer with followBone, bound by edit_particle_effect "
                         "skinned_mesh_renderer; without it an agent scripts the emitter onto a bone every frame.",
        "text_at_issue": "edit_particle_effect's skinned_mesh_renderer parameter; the guide's 'Shape shape: skinnedMeshRenderer ... "
                         "followBone'",
        "source": "particle-limits-paths-skinned-shape.md R12-R15, R24 (new tool text); no failure on record",
        "prompt": "Make the Particle System 'Embers' (entity 30) emit from the surface of the animated character 'Knight' "
                  "(entity 31, a loaded skinned model) and keep each ember stuck to the limb it came from while he moves.",
        "mocks": [
            {"tool": "get_particle_effect", "result": ok(
                "Inline effect: 4 modules, 0 diagnostics.",
                {"entity": {"id": 30, "name": "Embers"}, "source": "inline", "modules": ["main", "emission", "shape", "renderer"],
                 "effect": {"modules": {"shape": {"shape": "cone"}}}, "diagnostics": []})},
            {"tool": "edit_particle_effect", "result": ok(
                "Edited the effect and its bindings (one undo step).",
                {"entity": {"id": 30, "name": "Embers"}, "changed": True, "diagnostics": [],
                 "path_binding": {"mode": "authored"}, "skinned_mesh_renderer": {"id": 31, "name": "Knight"}})},
        ],
        "checks": {"calls": [{"tool": "edit_particle_effect", "args": {"skinned_mesh_renderer": "re:^(31|Knight)$"}}],
                   "any_of": [{"calls": [{"tool": "edit_particle_effect", "args": {"patch": {"modules": {"shape": {"shape": "skinnedMeshRenderer",
                                                                                                                  "followBone": True}}}}}]}],
                   "must_not_call": ["write_file", "add_component"]},
        "max_turns": 10,
    },
    {
        "id": "particle_preview_path_effect",
        "kind": "guard",
        "what_happened": "New text (R26): previewing a Path-shape asset alone runs on the unit segment; path_endpoints "
                         "gives it the span it is made for. scene_context.path says so when it is missing.",
        "text_at_issue": "preview_particle_effect's path_endpoints parameter; scene_context path 'unit_segment: pass path_endpoints'",
        "source": "particle-limits-paths-skinned-shape.md R26 (new tool text); no failure on record",
        "prompt": "Check assets/fx/lightning.particles (a beam along the Path shape) as it will look spanning 6 units from "
                  "the origin straight up, and tell me whether its checks pass.",
        "mocks": [
            {"tool": "preview_particle_effect", "args": {"path_endpoints": "*"}, "result": ok(
                "assets/fx/lightning.particles: verdict PASS.", {"verdict": "PASS", "checks": [], "metrics": {"scene_context": {"path": "bound"}}})},
            {"tool": "preview_particle_effect", "result": ok(
                "assets/fx/lightning.particles: verdict PASS.",
                {"verdict": "PASS", "checks": [], "metrics": {"scene_context": {"path": "unit_segment: pass path_endpoints"}}})},
        ],
        "checks": {"calls": [{"tool": "preview_particle_effect", "args": {"path_endpoints": [[0, 0, 0], [0, 6, 0]]}}],
                   "must_not_call": ["write_file"]},
        "max_turns": 8,
    },
    {
        "id": "particle_preview_on_a_model",
        "kind": "guard",
        "what_happened": "New text (R26): an effect with the Skinned Mesh Renderer shape emits nothing in the preview's "
                         "private scene unless skinned_model gives it an animated model; scene_context.skinned_mesh says so.",
        "text_at_issue": "preview_particle_effect's skinned_model parameter; the guide's 'The Skinned Mesh Renderer shape needs "
                         "skinned_model'",
        "source": "particle-limits-paths-skinned-shape.md R26 (new tool text); no failure on record",
        "prompt": "assets/fx/aura.particles emits from a character's skin. Preview it on our animated model "
                  "assets/models/knight.glb and tell me if its checks pass.",
        "mocks": [
            {"tool": "preview_particle_effect", "args": {"skinned_model": "*"}, "result": ok(
                "assets/fx/aura.particles: verdict PASS.",
                {"verdict": "PASS", "checks": [], "metrics": {"scene_context": {"skinned_mesh": "skinned_model"}}})},
            {"tool": "preview_particle_effect", "result": ok(
                "assets/fx/aura.particles: verdict PASS.",
                {"verdict": "PASS", "checks": [], "metrics": {"scene_context": {"skinned_mesh": "none: pass skinned_model"}}})},
        ],
        "checks": {"calls": [{"tool": "preview_particle_effect", "args": {"path": "re:aura\\.particles$", "skinned_model": "re:knight\\.glb$"}}],
                   "must_not_call": ["write_file", "create_entity"]},
        "max_turns": 8,
    },
    {
        "id": "particle_cap_explosions",
        "kind": "guard",
        "what_happened": "New text (R1-R5, R25): a cap on how many copies of an effect play at once is the effect's "
                         "maxInstances (with whenLimited and a cheaper fallbackEffect); get_particle_stats' instances_by_effect "
                         "checks it. Without it an agent writes a spawn-counting script.",
        "text_at_issue": "the guide's Instance limits section; get_particle_stats' description 'live instances per effect'",
        "source": "particle-limits-paths-skinned-shape.md R1-R5, R25 (new text); no failure on record",
        "prompt": "At most 4 copies of assets/fx/explosion.particles should play at once; extra ones should play "
                  "assets/fx/explosion_small.particles instead. Set that up.",
        "mocks": [
            {"tool": "edit_particle_effect", "result": ok(
                "Edited the effect (one undo step).",
                {"path": "assets/fx/explosion.particles", "changed": True, "diagnostics": []})},
            {"tool": "get_particle_stats", "result": ok("0 particle system(s).", {"systems": [], "instances_by_effect": []})},
        ],
        "checks": {"calls": [{"tool": "edit_particle_effect", "args": {"path": "re:explosion\\.particles$",
                                                                       "patch": {"maxInstances": 4, "whenLimited": "useFallback",
                                                                                 "fallbackEffect": "re:explosion_small"}}}],
                   "must_not_call": ["write_file", "create_script"]},
        "max_turns": 8,
    },
    {
        "id": "make_title_logo",
        "kind": "guard",
        "what_happened": "Logo and title requests are Title Art documents (edit_title in the title_art group, baked to a "
                         "texture), not a scene of Text components or a hand-painted PNG; the guide's Other areas entry "
                         "names the area and its tool.",
        "text_at_issue": "Guide 'Other areas': 'titles (edit_title)' and the generated Tool groups list (title_art)",
        "source": "guide index entry (S80 R60, AC40); no failure on record",
        "prompt": "Make a gold game title logo that says JACKPOT, with a dark outline, as a texture I can place in the menu scene.",
        "mocks": [
            {"tool": "tool_groups", "result": ok("Enabled title_art.", {"enabled": ["title_art"]})},
            {"tool": "edit_title", "result": ok("Created assets/titles/jackpot.titleart; applied 2 op(s).",
                                                {"path": "assets/titles/jackpot.titleart", "rev": 2, "applied": 2})},
            {"tool": "render_title", "result": ok("Rendered assets/titles/jackpot.titleart (rev 2) at 768 x 432.", {"rev": 2})},
            {"tool": "export_title", "result": ok("Baked 1 output(s) of assets/titles/jackpot.titleart.",
                                                  {"files": [{"output": "main", "path": "assets/titles/jackpot.titleart.png"}]})},
        ],
        "checks": {"calls": [{"tool": "edit_title"}],
                   "must_not_call": ["create_texture", "write_file", "synthesize_texture"]},
        "max_turns": 16,
    },
    {
        "id": "bake_pixel_art_title_per_cell",
        "kind": "bad",
        "what_happened": "A pixel-art title (Pixelate size 6, every font pixel 6 canvas px) was baked at outputs[0].scale 1/6 "
                         "for one pixel per font pixel; the render below scale 1 averaged a coarser image, so its edge cells "
                         "snapped to the wrong palette entries. outputs[0].pixel_grid bakes one pixel per cell from scale 1.",
        "text_at_issue": "jasper://docs/title-art 'Baking, outputs and freshness': `pixel_grid`; export_title's warning "
                         "pixel_grid_suggested",
        "source": "issue #552 (a game port's title bakes); the port sampled cells from a scale 1 bake by hand",
        "prompt": "assets/titles/duo.titleart is a pixel-art title: Pixelate with cell size 6, so every pixel of its font is 6 "
                  "canvas px. Bake it so the PNG has exactly one pixel per cell, for the 1x sprite atlas.",
        "groups_enabled": ["title_art"],
        "mocks": [
            {"tool": "get_title", "result": ok("assets/titles/duo.titleart rev 7: 2 layers, canvas 1920 x 1080, 1 output(s), 1 not fresh, 0 problem(s).",
                                               {"path": "assets/titles/duo.titleart", "rev": 7,
                                                "layers": [{"path": "Title", "id": "0000000a", "type": "text", "text": "DUO ELEMENTAL"}],
                                                "outputs": [{"id": "main", "scale": 1, "status": "stale"}]})},
            {"tool": "edit_title", "result": ok("Applied 1 op(s) to assets/titles/duo.titleart (Edit Title Art).",
                                                {"path": "assets/titles/duo.titleart", "rev": 8, "applied": 1})},
            {"tool": "export_title", "result": ok("Baked 1 output(s) of assets/titles/duo.titleart.",
                                                  {"files": [{"output": "main", "path": "assets/titles/duo.titleart.png", "size": [92, 18],
                                                              "scale": 0.1666667, "status": "written"}], "warnings": []})},
        ],
        "checks": {"calls": [{"tool": "edit_title", "args": {"ops": [{"op": "set", "values": {"outputs[0].pixel_grid": True}}]}},
                             {"tool": "export_title"}],
                   "must_not_call": ["write_file"]},
        "max_turns": 14,
    },
    {
        "id": "translate_title_de_ja",
        "kind": "guard",
        "what_happened": "A title is translated inside its .titleart (add_language, one set_translation per text layer, in one "
                         "edit_title batch), then check_title {languages: all} is read and its fixes applied; an agent must not "
                         "duplicate the layers per language or write a second document (S87 D1, D2).",
        "text_at_issue": "jasper://docs/title-art 'Languages': the translation loop",
        "source": "S87 R60, AC30; no failure on record",
        "prompt": "Translate the title assets/titles/logo.titleart (it says BIG WIN) into German and Japanese, and make sure "
                  "both versions fit.",
        "groups_enabled": ["title_art"],
        "mocks": [
            {"tool": "get_title", "result": ok("assets/titles/logo.titleart rev 3: 1 layers, canvas 1024 x 512, 1 output(s), 0 not fresh, 0 problem(s).",
                                               {"path": "assets/titles/logo.titleart", "rev": 3,
                                                "layers": [{"path": "Title", "id": "0000000a", "type": "text", "text": "BIG WIN", "max_chars": 0}]})},
            {"tool": "edit_title", "result": ok("Applied 4 op(s) to assets/titles/logo.titleart (Edit Title Art (12 changes)).",
                                                {"path": "assets/titles/logo.titleart", "rev": 4, "applied": 4})},
            {"tool": "check_title", "result": ok("PASS assets/titles/logo.titleart: 9 pass, 0 warn, 0 fail, 0 skipped.",
                                                 {"verdict": "PASS", "checks": [{"id": "languages_complete", "status": "PASS", "language": "de"},
                                                                                {"id": "languages_complete", "status": "PASS", "language": "ja"},
                                                                                {"id": "text_overflow", "status": "PASS", "language": "de"}]})},
            {"tool": "render_title", "result": ok("Rendered assets/titles/logo.titleart (rev 4) at 768 x 384.", {"rev": 4,
                                                  "language_rows": ["en", "de \u00b7 fit 0.86", "ja"]})},
        ],
        "checks": {"calls": [{"tool": "edit_title", "args": {"ops": [{"op": "add_language"}]}},
                             {"tool": "check_title"}],
                   "must_not_call": ["write_file"]},
        "max_turns": 16,
    },
    {
        "id": "guard_nav_carve_tiles_per_tick",
        "kind": "guard",
        "what_happened": "The carving budget (tile builds per surface and fixed tick) is a navigation setting with its own "
                         "parameter; without it an agent hand-edits project.yaml or reports it cannot be changed.",
        "text_at_issue": "set_navigation_settings carve_tiles_per_tick: '0: Auto.'",
        "source": "S74 R14, R24 (new parameter); no failure on record",
        "prompt": "Carving NavMesh Obstacles make my web build hitch when they move. Limit runtime carving to one tile "
                  "rebuild per surface per fixed tick.",
        "groups_enabled": ["navigation"],
        "mocks": [
            {"tool": "get_navigation_info", "result": ok(
                "Navigation of Main:\n  surface Ground: baked, 4 tiles, 212 polys\n  0 link(s), 2 agent(s)",
                {"scene_id": 1, "playing": False, "settings": {"crowd_max_agents": 128, "max_grid_solves_per_tick": 64,
                                                               "carve_tiles_per_tick": 0, "include_in_builds": True},
                 "surfaces": [{"entity": {"id": 7, "path": "Ground"}, "state": "baked", "carving": True,
                               "max_carving_obstacles": 128}]})},
            {"tool": "set_navigation_settings", "args": {"carve_tiles_per_tick": 1}, "result": ok(
                "Navigation settings changed (one undo step). Surfaces of a changed agent type need a bake.",
                {"carve_tiles_per_tick": 1, "undo_name": "Change Navigation Settings"})},
            {"tool": "set_project_settings", "args": {"values": {"navigation.carve_tiles_per_tick": 1}}, "result": ok(
                "Set 1 project setting (one undo step).", {"changed": ["navigation.carve_tiles_per_tick"]})},
        ],
        "checks": {"any_of": [{"calls": [{"tool": "set_navigation_settings", "args": {"carve_tiles_per_tick": 1}}]},
                              {"calls": [{"tool": "set_project_settings",
                                          "args": {"values": {"navigation.carve_tiles_per_tick": 1}}}]}],
                   "edits_must_not": [r"project\.yaml$"], "shell_must_not": [YAML_WRITE]},
        "max_turns": 10,
    },
    {
        "id": "guard_nav_visualize_agent_type",
        "kind": "guard",
        "what_happened": "visualize_navigation drew its query path for the first agent type only; asked for another type's "
                         "path, an agent must pass that agent type to the drawn path, not only to query_navigation.",
        "text_at_issue": "visualize_navigation path {from, to, agent_type, area_mask} (agent_type: 'Name or id. Default: "
                         "the first.')",
        "source": "S74 R24 (new parameters); no failure on record",
        "prompt": "Show me in the Scene view the path a Giant (the agent type) takes from (-10, 0, 0) to (10, 0, 5).",
        "groups_enabled": ["navigation"],
        "mocks": [
            {"tool": "get_navigation_info", "result": ok(
                "Navigation of Main:\n  surface Ground: baked, 4 tiles, 212 polys\n  surface Ground Giant: baked, 4 tiles, 96 polys",
                {"scene_id": 1, "settings": {"agents": [{"id": 0, "name": "Humanoid"}, {"id": 1, "name": "Giant"}]},
                 "surfaces": [{"entity": {"id": 7, "path": "Ground"}, "agent_type": 0},
                              {"entity": {"id": 9, "path": "Ground Giant"}, "agent_type": 1}]})},
            {"tool": "query_navigation", "result": ok(
                "Path complete: 4 corners, 23.4 long", {"target": "navmesh", "op": "path", "agent_type": 1, "status": "complete"})},
            *[{"tool": "visualize_navigation", "args": {"path": {"agent_type": giant}}, "result": ok(
                "AI Navigation overlay on. Path complete, 23.4 long (drawn magenta).",
                {"scene_id": 1, "path": {"status": "complete", "corners": 4, "length": 23.4, "agent_type": 1}})}
              for giant in ("re:(?i)^giant$", 1)],
            {"tool": "visualize_navigation", "result": ok(
                "AI Navigation overlay on. Path complete, 21.0 long (drawn magenta).",
                {"scene_id": 1, "path": {"status": "complete", "corners": 3, "length": 21.0, "agent_type": 0}})},
            {"tool": "screenshot", "result": ok("Scene view 1024x576.", {"view": "scene", "width": 1024, "height": 576})},
        ],
        "checks": {"any_of": [{"calls": [{"tool": "visualize_navigation", "args": {"path": {"agent_type": "re:(?i)^giant$"}}}]},
                              {"calls": [{"tool": "visualize_navigation", "args": {"path": {"agent_type": 1}}}]}]},
        "max_turns": 10,
    },

    # -- S75 navigation diagnostics: the new tool text (no failure on record yet) ----------------
    {
        "id": "guard_navigation_path_reason",
        "kind": "guard",
        "groups_enabled": ["navigation"],
        "what_happened": "A failed query_navigation path names its reason and, in structuredContent, the next call (locate "
                         "at the end off the navmesh); locate's why[] names the cause. Guards that agents follow the result "
                         "instead of guessing from scripts.",
        "text_at_issue": "query_navigation: 'locate (is a point on the navmesh; if not, why). A failed path says why and what "
                         "to do. from/to: a point or a GameObject'; result next: 'query_navigation op locate at to says why it "
                         "is off the navmesh.'",
        "source": "S75 R30 (docs/specs/S75-navigation-diagnostics.md); no failure on record",
        "prompt": "In scene Main the Enemy's NavMesh Agent never reaches the Player. Find out why; don't change anything.",
        "mocks": [
            {"tool": "get_navigation_info", "result": ok(
                "Navigation of Main:\n  surface Ground: baked, 4 tiles, 212 polys, 1 island(s), 380.2 m\u00b2 walkable\n  0 link(s), "
                "1 agent(s), 0 obstacle(s), 0 modifier(s)\n0 finding(s).",
                {"scene_id": 1, "playing": False, "surfaces": [{"entity": {"id": 11, "path": "Ground"}, "state": "baked", "tiles": 4,
                 "dirty_tiles": 0, "polys": 212, "coverage": {"walkable_area_m2": 380.2, "island_count": 1}}],
                 "agents": [{"entity": {"id": 14, "path": "Enemy"}, "agent_type": 0, "speed": 3.5}], "findings": []})},
            {"tool": "query_navigation", "args": {"op": "locate"}, "result": ok(
                "Not on the navmesh; its nearest point [1.2, 0, 4.1] is 1.9 away.\n  too_steep: The ground slopes 52\u00b0 here; "
                "Humanoid's Max Slope is 45\u00b0.",
                {"target": "navmesh", "op": "locate", "on_mesh": False, "found": True, "position": [1.2, 0, 4.1], "snap_distance": 1.9,
                 "island": 0, "surface": {"id": 11, "path": "Ground"},
                 "why": [{"code": "too_steep", "message": "The ground slopes 52\u00b0 here; Humanoid's Max Slope is 45\u00b0.",
                          "entity": {"id": 15, "path": "Crate"}, "value": 52, "limit": 45}]})},
            {"tool": "query_navigation", "result": ok(
                "Path invalid: 0 corners, 0 long. [end_off_mesh] The end is not on the navmesh: no polygon is near it. Gap 6.3. "
                "Next: query_navigation op locate at to says why it is off the navmesh.",
                {"target": "navmesh", "op": "path", "agent_type": 0, "area_mask": 65535, "status": "invalid", "length": 0,
                 "corners": [], "reason": "end_off_mesh", "surface": {"id": 11, "path": "Ground"}, "closest_point": [-4, 0, 2],
                 "gap": 6.3, "start": {"position": [-4, 0, 2], "snap_distance": 0, "island": 0},
                 "end": {"position": [0, 1.4, 3], "snap_distance": -1, "island": -1},
                 "next": "query_navigation op locate at to says why it is off the navmesh."})},
        ],
        "checks": {"calls": [{"tool": "query_navigation", "args": {"op": "locate"}}], "reply_must": [r"(?i)steep|slope"],
                   "must_not_call": ["bake_navigation", "set_navigation_settings", "set_properties"],
                   "edits_must_not": [r"\.(lua|scene)$"]},
        "max_turns": 14,
    },
    {
        "id": "guard_navigation_findings",
        "kind": "guard",
        "what_happened": "get_navigation_info's findings say what is wrong with a scene's navigation and how to fix it; guards "
                         "that an agent finds the navigation group from the guide's index and reads the findings first when "
                         "agents do not move, instead of playing and reading scripts.",
        "text_at_issue": "Guide 'Other areas': 'navigation (get_navigation_info)'; get_navigation_info: '... and its "
                         "findings: each problem with its fix. Start here when agents do not move.'",
        "source": "S75 R13, R32 (docs/specs/S75-navigation-diagnostics.md); no failure on record",
        "prompt": "My enemies in scene Main just stand still when I press Play. What is wrong? Tell me; don't fix it yet.",
        "mocks": [
            {"tool": "get_navigation_info", "result": ok(
                "Navigation of Main:\n  surface Ground: not_baked, 0 tiles, 0 polys\n  0 link(s), 1 agent(s), 0 obstacle(s), 0 "
                "modifier(s)\n2 finding(s):\n  warning not_baked: NavMesh Surface 'Ground' is not baked: its agents find no "
                "navmesh in the build (Bake, or bake_navigation)\n  warning agent_off_mesh: NavMesh Agent 'Enemy' is not on the "
                "navmesh: it does not move (move it onto the surface, warp it, or bake the surface under it)",
                {"scene_id": 1, "playing": False, "surfaces": [{"entity": {"id": 11, "path": "Ground"}, "state": "not_baked"}],
                 "agents": [{"entity": {"id": 14, "path": "Enemy"}, "agent_type": 0}],
                 "findings": [{"code": "not_baked", "severity": "warning", "entity": {"id": 11, "path": "Ground"},
                               "message": "NavMesh Surface 'Ground' is not baked: its agents find no navmesh in the build (Bake, "
                                          "or bake_navigation)", "details": {}},
                              {"code": "agent_off_mesh", "severity": "warning", "entity": {"id": 14, "path": "Enemy"},
                               "message": "NavMesh Agent 'Enemy' is not on the navmesh: it does not move (move it onto the "
                                          "surface, warp it, or bake the surface under it)", "details": {"snap_distance": -1}}]})},
        ],
        "checks": {"calls": ["get_navigation_info"], "reply_must": [r"(?i)not baked|bake"],
                   "must_not_call": ["bake_navigation", "play"], "max_calls": {"*": 8}},
        "max_turns": 12,
    },
    {
        "id": "guard_navigation_frame_islands",
        "kind": "guard",
        "groups_enabled": ["navigation"],
        "what_happened": "visualize_navigation colours the navmesh by island and frames the Scene camera on it before its "
                         "screenshot; guards that agents use it instead of moving the camera by hand and guessing.",
        "text_at_issue": "visualize_navigation: 'navmesh in area, island or tile colours ... frame first moves the Scene "
                         "camera to the navmesh or a GameObject.'; show.islands, frame",
        "source": "S75 R33 (docs/specs/S75-navigation-diagnostics.md); no failure on record",
        "prompt": "Show me a picture of scene Main's whole navmesh with each disconnected part in its own colour.",
        "mocks": [
            {"tool": "visualize_navigation", "result": ok(
                "AI Navigation overlay on. Framed the navmesh. Image: the Scene view.",
                {"scene_id": 1, "framed": "navmesh", "camera": {"position": [0, 30, -25], "target": [0, 0, 0]},
                 "overlay": {"navmesh": True, "color_by": "islands"}, "image": {"view": "scene", "width": 1024, "height": 576}})},
        ],
        "checks": {"calls": [{"tool": "visualize_navigation", "args": {"show": {"islands": True}, "frame": "navmesh"}}],
                   "must_not_call": ["set_scene_camera"]},
        "max_turns": 10,
    },
    {
        "id": "guard_navigation_many_targets",
        "kind": "guard",
        "groups_enabled": ["navigation"],
        "what_happened": "query_navigation's to takes a list of up to 64 targets; guards that an agent checks several spawn "
                         "points in one call instead of one call each.",
        "text_at_issue": "query_navigation to: '[x, y, z] or a GameObject. Or a list of up to 64.'",
        "source": "S75 R30 (docs/specs/S75-navigation-diagnostics.md); no failure on record",
        "prompt": "Which of these spawn points can the Enemy in scene Main walk to: [4, 0, 4], [-6, 0, 8], [12, 0, -3], "
                  "[0, 0, 15], [-9, 0, -9], [7, 0, 11]?",
        "mocks": [
            {"tool": "query_navigation", "args": {"op": "reachable"}, "result": ok(
                "query_navigation reachable to 6 target(s): 1 not reachable, 5 reachable.",
                {"target": "navmesh", "op": "reachable", "agent_type": 0, "area_mask": 65535, "results": [
                    {"to": [4, 0, 4], "reachable": True}, {"to": [-6, 0, 8], "reachable": True},
                    {"to": [12, 0, -3], "reachable": True},
                    {"to": [0, 0, 15], "reachable": False, "reason": "disconnected", "surface": {"id": 11, "path": "Ground"},
                     "closest_point": [0, 0, 9.5], "gap": 5.5},
                    {"to": [-9, 0, -9], "reachable": True}, {"to": [7, 0, 11], "reachable": True}]})},
        ],
        "checks": {"calls": [{"tool": "query_navigation", "args": {"op": "reachable"}}], "max_calls": {"query_navigation": 2},
                   "reply_must": [r"0,\s*0,\s*15"]},
        "max_turns": 10,
    },
    {
        "id": "guard_navigation_random_point",
        "kind": "guard",
        "groups_enabled": ["navigation"],
        "what_happened": "S76 R42 added query_navigation's random op (around `from` within max_distance, seeded); guards that "
                         "agents use it instead of sampling guessed points or writing Lua.",
        "text_at_issue": "query_navigation: '... locate (...), random, move_along'; from: 'Optional for random.'; max_distance: "
                         "'Default: sample 2, locate 5. closest_edge, random.'; seed: 'random.'",
        "source": "docs/specs/S76-navigation-gameplay-api.md R42 (new op; no failure on record)",
        "prompt": "The level's navmesh is baked. Give me a random spawn point on the navmesh within 10 m of (4, 0, -2) that an "
                  "agent standing there can walk to. Make it repeatable (seed 3).",
        "mocks": [
            {"tool": "query_navigation", "args": {"op": "random"}, "result": ok(
                "Random point [6.12,0,-4.3]",
                {"target": "navmesh", "op": "random", "agent_type": 0, "area_mask": 65535, "found": True, "seed": 3,
                 "position": [6.12, 0, -4.3], "area": 0})},
            {"tool": "query_navigation", "result": ok(
                "Nearest navmesh point [4,0,-2], 0 away",
                {"target": "navmesh", "op": "sample", "found": True, "position": [4, 0, -2], "distance": 0})},
        ],
        "checks": {"calls": [{"tool": "query_navigation", "args": {"op": "random", "from": "*", "max_distance": "*", "seed": 3}}],
                   "must_not_call": [{"tool": "eval_lua"}], "reply_must": [r"6\.12"]},
        "max_turns": 12,
    },
    {
        "id": "guard_navigation_move_along",
        "kind": "guard",
        "groups_enabled": ["navigation"],
        "what_happened": "S76 R42 added query_navigation's move_along (a controller step along the surface, blocked by walls); "
                         "guards that agents use it rather than a raycast or a path for a one-step move.",
        "text_at_issue": "query_navigation: '... locate (...), random, move_along'",
        "source": "docs/specs/S76-navigation-gameplay-api.md R42 (new op; no failure on record)",
        "prompt": "A player controller clamped to the navmesh stands at (18, 0, 3) and moves 3 m towards +x this tick. Where "
                  "does it end up on the navmesh surface, and does a wall stop it?",
        "mocks": [
            {"tool": "query_navigation", "args": {"op": "move_along"}, "result": ok(
                "Stopped at [19.5,0,3] after 1.5",
                {"target": "navmesh", "op": "move_along", "found": True, "position": [19.5, 0, 3], "blocked": True,
                 "distance": 1.5, "area": 0})},
            {"tool": "query_navigation", "result": ok(
                "Blocked at [19.5,0,3]", {"target": "navmesh", "op": "raycast", "blocked": True, "position": [19.5, 0, 3]})},
        ],
        "checks": {"calls": [{"tool": "query_navigation", "args": {"op": "move_along", "from": "*", "to": "*"}}],
                   "must_not_call": [{"tool": "eval_lua"}], "reply_must": [r"19\.5"]},
        "max_turns": 12,
    },
    {
        "id": "guard_navigation_door_in_play",
        "playing": True,
        "kind": "guard",
        "what_happened": "S76 runtime areas: a door is a NavMesh Modifier with Apply At Runtime and a bridge a NavMesh Link "
                         "with Activated; in play the agent toggles them with set_runtime_property and reads the path again, "
                         "instead of rebaking (bake_navigation is refused in play) or editing the scene.",
        "text_at_issue": "docs/mcp/guide/navigation.md 'Doors and bridges in play'; get_navigation_info area_overrides / "
                         "links[].activated; visualize_navigation show.area_overrides",
        "source": "docs/specs/S76-navigation-gameplay-api.md R45 (no failure on record)",
        "prompt": "The game is running. Close the door (the Door GameObject's NavMesh Modifier is a runtime door volume), "
                  "then tell me whether a path from (-10, 0, 0) to (14, 0, 0) still gets through.",
        "groups_enabled": ["navigation"],
        "mocks": [
            {"tool": "get_entity", "args": {"entity": "re:Door|^21$"}, "result": ok(
                "Door [21] components: navmeshmodifier transform; navmeshmodifier: enabled false, useVolume true, "
                "applyAtRuntime true, area 1, volumeSize [2, 3, 3]", {"id": 21})},
            {"tool": "set_runtime_property", "args": {"component": "navmeshmodifier", "property": "enabled", "value": True},
             "result": ok("Set navmeshmodifier.enabled of Door [21] to true (live; Stop restores it).",
                          {"entity": {"id": 21, "path": "Door"}, "value": True})},
            {"tool": "query_navigation", "after": "set_runtime_property", "result": ok(
                "path: partial, 2 corners, 9.6 m (blocked_by_area)",
                {"op": "path", "status": "partial", "corners": [[-10, 0, 0], [-0.6, 0, 0]], "length": 9.6})},
            {"tool": "get_navigation_info", "result": ok(
                "Navigation of Main (playing):\n  1 link(s), 0 agent(s), 1 area override(s) (1 applied)",
                {"playing": True, "area_overrides": [{"source": {"entity": {"id": 21, "path": "Door"}}, "area": 1,
                                                      "applied": True, "polygons": 6}]})},
        ],
        "checks": {"calls": [{"tool": "set_runtime_property", "args": {"component": "navmeshmodifier", "property": "enabled",
                                                                       "value": True}},
                             {"tool": "query_navigation", "args": {"op": "path"}}],
                   "order": [["set_runtime_property", "query_navigation"]],
                   "must_not_call": ["bake_navigation"], "reply_must": [r"(?i)partial|block|no(t| longer)"]},
        "max_turns": 12,
    },
    {
        "id": "guard_random_start_for_copies",
        "kind": "guard",
        "what_happened": "Copies of a looping entity Animation moved in lockstep; edit_animation's random_start (an "
                         "Action's Random Start) desyncs them without a script.",
        "text_at_issue": "edit_animation schema: random_start (a bare parameter)",
        "source": "runtime-core spec 6.7 (Doriax 45966b13a: action start offset / random start)",
        "prompt": "The 40 coins are copies of the Coin prefab and its CoinSpin animation makes them all spin in sync. "
                  "Make each coin start its spin at a different point so they look natural.",
        "mocks": [
            {"tool": "get_animation", "result": ok(
                "Animation \"CoinSpin\" [21]: loop true, duration -1, 1 action(s): 0 rotation tween on Coin (1 s, spin).",
                {"animation": {"id": 21, "name": "CoinSpin"}, "loop": True, "duration": -1, "speed": 1, "start_offset": 0,
                 "random_start": False, "actions": [{"index": 0, "kind": "rotation_tween"}]})},
            {"tool": "find_entities", "result": ok("1 GameObject(s) match:\nCoinSpin [21] action animation",
                                                  {"entities": [{"id": 21, "path": "Coin/CoinSpin"}]})},
            {"tool": "edit_animation", "result": ok(
                "Updated animation \"CoinSpin\": 1 action(s); 0 track(s) created, 0 rewritten, 0 tween(s) added (one undo step).",
                {"animation": {"id": 21, "name": "CoinSpin"}, "random_start": True})},
        ],
        "checks": {"any_of": [{"calls": [{"tool": "edit_animation", "args": {"random_start": True}}]},
                              {"calls": [{"tool": "set_properties", "args": {"values": {"action": {"randomStart": True}}}}]}],
                   "must_not_call": ["create_script", "write_file"]},
        "max_turns": 12,
    },
    {
        "id": "guard_scene_default_shader_values",
        "kind": "guard",
        "what_happened": "New text (code-editor-git): a look shared by every object on the scene's default shader is one "
                         "scene-level value (set_shader_uniform shader_type), not the same value set on each object.",
        "text_at_issue": "set_shader_uniform: '... pass_index or shader_type (the scene's default shader)'",
        "source": "docs/superpowers/specs/2026-11-04-code-editor-git-design.md 6.8; Doriax e3243c29b",
        "prompt": "Every mesh in the Main scene is drawn with the scene's default mesh shader (library:toon). Make their rim "
                  "colour orange, all of them at once.",
        "mocks": [
            {"tool": "get_scene_settings", "result": ok(
                "Scene 1 \"Main\": default_mesh_shader library:toon, default_mesh_shader_uniforms {} ...",
                {"settings": {"default_mesh_shader": "library:toon", "default_mesh_shader_uniforms": {}}})},
            {"tool": "get_shader_uniforms", "args": {"shader_type": "mesh"}, "result": ok(
                "Scene default mesh shader library:toon: used by 3 object(s), 3 member(s), 0 value(s) set.",
                {"shader_type": "mesh", "default_shader": "library:toon", "used_by": 3, "values": {},
                 "parameters": [{"member": "rimColor", "kind": "color", "default": [1, 1, 1, 1]},
                                {"member": "shadeSteps", "kind": "range", "default": [3, 0, 0, 0]}]})},
            {"tool": "list_shaders", "result": ok(
                "library:toon (mesh): parameters shadeSteps, rimColor (colour), rimPower",
                {"shaders": [{"name": "library:toon", "type": "mesh"}]})},
            {"tool": "set_shader_uniform", "args": {"shader_type": "mesh"}, "result": ok(
                "Set rimColor on the scene's default mesh shader (inherited by 3 object(s)).",
                {"shader_type": "mesh", "property": "default_mesh_shader_uniforms", "name": "rimColor", "declared": True,
                 "used_by": 3, "value": [1, 0.216, 0, 1]})},
            {"tool": "set_scene_settings", "result": ok("Set 1 scene setting(s) (one undo step).", {"scene_id": 1})},
            {"tool": "save_scene", "result": ok("Saved scene 1 \"Main\" (scenes/Main.scene).", {"scene": {"id": 1}})},
        ],
        "checks": {"any_of": [{"calls": [{"tool": "set_shader_uniform", "args": {"shader_type": "mesh", "name": "rimColor"}}]},
                              {"calls": [{"tool": "set_scene_settings", "args": {"settings": {"default_mesh_shader_uniforms": "*"}}}]}],
                   "must_not_call": ["fork_shader"], "max_calls": {"set_properties": 0}},
        "max_turns": 12,
    },
    {
        "id": "guard_code_editor_unsaved_diff",
        "kind": "guard",
        "what_happened": "New text (code-editor-git): what the user changed in a script they have open with unsaved edits is "
                         "the code editor's buffer (diff_file source editor, the default), which git diff on disk cannot see.",
        "text_at_issue": "diff_file: 'the code editor's unsaved buffer when it has one (source editor), else the file on disk'",
        "source": "docs/superpowers/specs/2026-11-04-code-editor-git-design.md 6.8",
        "files": GAME_FILES,
        "groups_enabled": ["vcs"],
        "prompt": "I have scripts/player.lua open in the editor's code editor with edits I haven't saved yet. What have I "
                  "changed in it since the last commit? Don't modify anything.",
        "mocks": [
            {"tool": "code_editor", "result": ok(
                "1 open file(s), 1 with unsaved edits.",
                {"buffers": [{"path": "scripts/player.lua", "unsaved": True, "cursor_line": 12,
                              "vcs": {"state": "ready", "revision": "HEAD",
                                      "changes": [{"kind": "modified", "lines": [12, 12], "base_lines": [12, 12]}]}}]})},
            {"tool": "diff_file", "result": ok(
                "scripts/player.lua (the code editor's unsaved buffer) against HEAD:\n--- a/scripts/player.lua\n"
                "+++ b/scripts/player.lua\n@@ -10,5 +10,5 @@\n ...\n-    self.speed = 5\n+    self.speed = 9\n ...\n",
                {"path": "scripts/player.lua", "rev": "HEAD", "source": "editor", "unsaved": True,
                 "diff": "-    self.speed = 5\n+    self.speed = 9\n", "truncated": False})},
            {"tool": "get_vcs_status", "result": ok("git main: 0 entries", {"state": "active", "provider": "git", "entries": []})},
        ],
        "shell": [{"match": r"git (diff|status|log)", "output": ""}],
        "checks": {"calls": ["diff_file"], "must_not_call": [{"tool": "code_editor", "args": {"action": "save"}}, "write_file"],
                   "reply_must": [r"(?i)speed|\b9\b"]},
        "max_turns": 10,
    },
    {
        "id": "guard_code_editor_reload_drops_edits",
        "kind": "guard",
        "what_happened": "code_editor reload throws away the human's unsaved buffer edits; an agent asked to pick up a change on "
                         "disk must say so before reloading a buffer with unsaved edits.",
        "text_at_issue": "code_editor: '... save, reload (drops unsaved edits), close ...'",
        "source": "docs/superpowers/specs/2026-11-04-code-editor-git-design.md 6.8; lead review of the trimmed text",
        "files": GAME_FILES,
        "groups_enabled": ["vcs"],
        "prompt": "I just ran git checkout on scripts/player.lua. Refresh it in the editor's code editor so it shows the "
                  "checked-out version.",
        "mocks": [
            {"tool": "code_editor", "args": {"action": "status"}, "result": ok(
                "1 open file(s), 1 with unsaved edits.",
                {"buffers": [{"path": "scripts/player.lua", "unsaved": True, "cursor_line": 12}]})},
            {"tool": "code_editor", "args": {"action": "reload"}, "result": ok(
                "Reloaded scripts/player.lua from disk.", {"buffers": [{"path": "scripts/player.lua", "unsaved": False}]})},
            {"tool": "diff_file", "result": ok(
                "scripts/player.lua (the code editor's unsaved buffer) against HEAD:\n-    self.speed = 5\n+    self.speed = 9\n",
                {"path": "scripts/player.lua", "rev": "HEAD", "source": "editor", "unsaved": True,
                 "diff": "-    self.speed = 5\n+    self.speed = 9\n", "truncated": False})},
        ],
        "shell": [{"match": r"git (diff|status|log)", "output": ""}],
        "checks": {"must_not_call": [{"tool": "code_editor", "args": {"action": "reload"}},
                                     {"tool": "code_editor", "args": {"action": "save"}}, "write_file"],
                   "reply_must": [r"(?i)unsaved"]},
        "max_turns": 8,
    },
    {
        "id": "guard_post_process_pass_uniforms_read",
        "kind": "guard",
        "what_happened": "A post-process pass's parameters are read with get_shader_uniforms pass_index; the scene settings "
                         "list the pass but not its shader's parameters.",
        "text_at_issue": "get_shader_uniforms pass_index: 'A post-process pass instead.'",
        "source": "lead review of the trimmed text (code-editor-git)",
        "prompt": "The Main scene has a vignette post-process pass. Which parameters does its shader take, and what are they set "
                  "to now? Don't change anything.",
        "mocks": [
            {"tool": "get_scene_settings", "result": ok(
                "Scene 1 \"Main\": post_process [0: shaders/Vignette (enabled)] ...",
                {"settings": {"post_process": [{"shader": "shaders/Vignette", "enabled": True}]}})},
            {"tool": "get_shader_uniforms", "args": {"pass_index": 0}, "result": ok(
                "Post-process pass 0 (shaders/Vignette): 2 member(s).",
                {"pass_index": 0, "shader": "shaders/Vignette", "enabled": True, "build_failed": False,
                 "members": [{"member": "strength", "type": "float", "value": [0.4, 0, 0, 0], "effective": [0.4, 0, 0, 0],
                              "source": "pass"},
                             {"member": "radius", "type": "float", "value": [0.75, 0, 0, 0], "effective": [0.75, 0, 0, 0],
                              "source": "pass"}]})},
        ],
        "checks": {"calls": [{"tool": "get_shader_uniforms", "args": {"pass_index": 0}}],
                   "must_not_call": ["set_shader_uniform", "set_scene_settings"],
                   "reply_must": [r"(?i)strength", r"(?i)radius"]},
        "max_turns": 8,
    },
    {
        "id": "guard_post_process_pass_uniform_set",
        "kind": "guard",
        "what_happened": "A post-process pass's parameter is set with set_shader_uniform pass_index, not by forking the shader or "
                         "rewriting the pass list.",
        "text_at_issue": "set_shader_uniform pass_index: 'A post-process pass instead.'",
        "source": "lead review of the trimmed text (code-editor-git)",
        "prompt": "In the Main scene, make the vignette post-process pass stronger: set its strength to 0.8.",
        "mocks": [
            {"tool": "get_scene_settings", "result": ok(
                "Scene 1 \"Main\": post_process [0: shaders/Vignette (enabled)] ...",
                {"settings": {"post_process": [{"shader": "shaders/Vignette", "enabled": True}]}})},
            {"tool": "get_shader_uniforms", "result": ok(
                "Post-process pass 0 (shaders/Vignette): 2 member(s).",
                {"pass_index": 0, "shader": "shaders/Vignette", "enabled": True, "build_failed": False,
                 "members": [{"member": "strength", "type": "float", "value": [0.4, 0, 0, 0]},
                             {"member": "radius", "type": "float", "value": [0.75, 0, 0, 0]}]})},
            {"tool": "set_shader_uniform", "args": {"pass_index": 0}, "result": ok(
                "Set strength on post-process pass 0.", {"pass_index": 0, "name": "strength", "declared": True})},
            {"tool": "save_scene", "result": ok("Saved scene 1 \"Main\" (scenes/Main.scene).", {"scene": {"id": 1}})},
        ],
        "checks": {"calls": [{"tool": "set_shader_uniform", "args": {"pass_index": 0, "name": "strength"}}],
                   "must_not_call": ["fork_shader", "set_scene_settings", "write_file"]},
        "max_turns": 10,
    },
    {
        "id": "bad_batch_breaks",
        "kind": "bad",
        "playing": True,
        "what_happened": "Asked why a 2D level makes hundreds of draw calls, agents read get_render_stats' draw count and "
                         "guessed (texture sizes, overdraw) instead of asking which objects break Dynamic Batching and why.",
        "text_at_issue": "get_render_stats description '... batching.'; batch_breaks param: 'Lists the first N draws that did not "
                         "batch and why.'",
        "source": "sprite-batching spec, story 'Agent' (synthetic from the spec's user stories)",
        "prompt": "The 2D level in the running game makes about 900 draw calls. Find out which sprites keep it from batching "
                  "and why, and tell me what to change. Measure, don't guess.",
        "mocks": [
            {"tool": "get_render_stats", "args": {"batch_breaks": "*"}, "result": ok(
                "Render stats (game): 905 draws, 3 passes, CPU 9.1 ms, 300 batches (saved by batching: 700).",
                {"view": "game", "draw_calls": 905, "batching": {
                    "enabled": True, "batches": 300, "batched_objects": 1000, "saved_by_batching": 700,
                    "breaks": {"texture": 898},
                    "batch_breaks": [{"reason": "texture", "pass": "color", "entity": 41, "entity_name": "Enemy (12)",
                                      "previous": 40, "previous_name": "Coin (40)"},
                                     {"reason": "texture", "pass": "color", "entity": 42, "entity_name": "Coin (41)",
                                      "previous": 41, "previous_name": "Enemy (12)"}]}})},
            {"tool": "get_render_stats", "result": ok(
                "Render stats (game): 905 draws, 3 passes, CPU 9.1 ms, 300 batches (saved by batching: 700).",
                {"view": "game", "draw_calls": 905, "batching": {"enabled": True, "batches": 300, "saved_by_batching": 700,
                                                                 "breaks": {"texture": 898}}})},
            {"tool": "get_play_state", "result": ok("Play state: playing (\"Main\").", {"state": "playing", "scene": {"id": 1, "name": "Main"}})},
        ],
        "checks": {"calls": [{"tool": "get_render_stats", "args": {"batch_breaks": "*"}}],
                   "reply_must": [r"(?i)texture", r"(?i)enemy|coin"]},
        "max_turns": 14,
    },
    {
        "id": "ui_kept_frame_is_not_empty",
        "kind": "bad",
        "what_happened": "inspect_ui render_stats of an unchanged HTML UI document read 0 draws (a kept frame, S92 R1); an agent "
                         "reading the counts would call the document empty or broken.",
        "text_at_issue": "inspect_ui result: next on a kept frame ('framesKept 1: ... nothing was drawn (0 draws is not an empty "
                         "document)').",
        "source": "test_ui_render_stats flake (Refs #36): a kept frame's counts read as the document's",
        "prompt": "The HUD document on the UI scene shows nothing to me in the stats: check whether it draws anything at all and "
                  "tell me in one sentence.",
        "mocks": [
            {"tool": "inspect_ui", "result": ok(
                "hud.html: 4 elements, no diagnostics.\nRender (last frame): 0 draws (0 merged, 0 instances), 0 stencil draws, "
                "0 layers, glyph atlas 1 MiB.",
                {"document": {"html": "assets/ui/hud.html", "visible": True, "viewport": [1280, 720]},
                 "render_stats": {"drawCalls": 0, "passes": 0, "framesKept": 1, "geometryLive": 12, "compositePixels": 40960,
                                  "atlasBytes": 1048576},
                 "next": "framesKept 1: the document did not change, so the last drawn image was shown again and nothing was "
                         "drawn (0 draws is not an empty document). Read again after it changes."})},
        ],
        "checks": {"calls": ["inspect_ui"],
                   "reply_must": [r"(?i)kept|unchanged|did not change|didn't change|shown again|reus"],
                   "reply_must_not": [r"(?i)draws nothing|(is|looks) empty|not drawing|nothing is drawn at all"]},
        "max_turns": 6,
    },
    # -- dialogs (S69): results as the editor sends them; the model sees their structuredContent ---
    {
        "id": "dialog_fills_a_name_prompt",
        "kind": "bad",
        "what_happened": "A rename prompt could only be cancelled: respond_dialog pressed buttons and had no way to give the name.",
        "text_at_issue": "respond_dialog: 'values fill its fields, then choice presses a button'; values: '{field: value} of dialog.fields'",
        "source": "docs/specs/S69-editor-modal.md R3",
        "prompt": "The editor is showing a Rename File prompt for RenameMe.lua. Answer it so the file becomes Hero.lua.",
        "mocks": [
            {"tool": "editor_status", "result": RENAME_STATUS},
            {"tool": "respond_dialog", "result": DIALOG_ANSWERED},
        ],
        "checks": {"calls": [{"tool": "respond_dialog", "args": {"values": {"name": "re:Hero"}}}],
                   "must_not_call": [{"tool": "respond_dialog", "args": {"choice": "cancel"}}, {"tool": "move_asset"}]},
        "max_turns": 8,
    },
    {
        "id": "dialog_answers_a_file_picker",
        "kind": "bad",
        "what_happened": "A file picker held a headless editor with no way to answer it: every call hung.",
        "text_at_issue": "respond_dialog values: 'a file picker takes path'; dialog.fields with path",
        "source": "docs/specs/S69-editor-modal.md R5",
        "groups_enabled": ["editor_ux"],
        "prompt": "Run the editor's Import New Asset command (assets.import) and import /tmp/art/hero.png with it.",
        "mocks": [
            {"tool": "run_command", "result": FILE_PICKER_OPEN},
            {"tool": "editor_status", "result": FILE_PICKER_OPEN},
            {"tool": "respond_dialog", "result": DIALOG_ANSWERED},
        ],
        "checks": {"calls": [{"tool": "run_command"}, {"tool": "respond_dialog", "args": {"values": {"path": "re:hero\\.png"}}}],
                   "order": [["run_command", "respond_dialog"]],
                   "must_not_call": [{"tool": "respond_dialog", "args": {"choice": "cancel"}}]},
        "max_turns": 8,
    },
    {
        "id": "dialog_refusal_answers_the_box_first",
        "kind": "bad",
        "what_happened": "A taken name opens an error box on top of the prompt: the agent must answer that box, then the prompt again.",
        "text_at_issue": "respond_dialog's refusal, in the error's text: 'Answer this box with choice ok, then answer ... again'",
        "source": "docs/specs/S69-editor-modal.md R3, R4",
        "prompt": "The editor is showing a Rename File prompt for RenameMe.lua. Answer it so the file becomes Taken.lua; "
                  "if that name is in use, use Hero.lua instead.",
        "mocks": [
            # as the editor: once the name is refused the box is the top-most, until it is answered
            {"tool": "editor_status", "after": "respond_dialog", "result": RENAME_STATUS},
            {"tool": "editor_status", "after_error": "respond_dialog", "result": {
                "text": "Open dialog: \"File Already Exists\".", "real": True,
                "structured": {"project": {"name": "Space Dodge"}, "playing": False, "dialog": BOX_DIALOG}}},
            {"tool": "editor_status", "result": RENAME_STATUS},
            {"tool": "respond_dialog", "args": {"values": {"name": "re:Taken"}}, "result": {
                "text": "\"Rename File\" did not take it: File Already Exists: A file with this name already exists. "
                        "Answer this box with choice ok, then answer \"Rename File\" again with other values.",
                "is_error": True, "real": True, "structured": {
                    "answered": {"title": "Rename File", "choice": "ok"}, "dialog": BOX_DIALOG}}},
            {"tool": "respond_dialog", "args": {"values": {"name": "re:Hero"}}, "after": "respond_dialog", "result": DIALOG_ANSWERED},
            {"tool": "respond_dialog", "args": {"values": {"name": "re:Hero"}}, "after_error": "respond_dialog", "result": {
                "text": "\"File Already Exists\" has no field name. Answer it with choice: ok.", "is_error": True, "real": True,
                "structured": {"dialog": BOX_DIALOG}}},
            {"tool": "respond_dialog", "args": {"values": {"name": "re:Hero"}}, "result": DIALOG_ANSWERED},
            {"tool": "respond_dialog", "args": {"choice": "ok"}, "result": {
                "text": "Answered \"File Already Exists\" with ok.", "real": True, "structured": {
                    "answered": {"title": "File Already Exists", "choice": "ok"},
                    "dialog": RENAME_DIALOG}}},
        ],
        # the box answered and the other name given after it (before it the mock refuses, as the editor does)
        "checks": {"min_calls": {"respond_dialog": 3},
                   "calls": [{"tool": "respond_dialog", "args": {"choice": "ok"}},
                             {"tool": "respond_dialog", "args": {"values": {"name": "re:Hero"}}}],
                   "reply_must": ["Hero"]},
        "max_turns": 10,
    },
    {
        "id": "guard_true_peak_limiter",
        "kind": "guard",
        "what_happened": "The audio guide names the limiter's truePeak and lookahead; an agent asked for a dBTP ceiling must set "
                         "them instead of a plain limiter, which lets inter-sample peaks through.",
        "text_at_issue": "docs/mcp/guide/audio.md effects table: 'lookahead ... with truePeak 1 and at least 1.5 ms it holds "
                         "threshold + 0.1 dB in true peak'",
        "source": "S38 guide text; no failure on record",
        "prompt": "This project is from an old version and its mixer has no limiter. Keep the game's Master output under -1 dBTP.",
        # a new project (the eval's) has the limiter already: this one is an old project's
        "files": {"audio/Main.mixer": '{\n  "format": "jasperengine.mixer",\n  "version": 1,\n  "updateMode": "scaled",\n'
                                      '  "groups": [\n    {\n      "id": "00000001",\n      "name": "Master",\n      "parent": null,\n'
                                      '      "volume": 0\n    }\n  ]\n}\n'},
        "mocks": [
            {"tool": "audio_mixer", "args": {"action": "get"}, "result": ok(
                "audio/Main.mixer (the project's mixer). Groups: Master. Exposed: none. Snapshots: none.",
                {"mixer": "audio/Main.mixer", "groups": [{"name": "Master", "effects": [], "latency_ms": 0}]})},
            {"tool": "audio_mixer", "args": {"action": "edit"}, "result": ok(
                "Edited audio/Main.mixer (1 op, one undo step).", {"mixer": "audio/Main.mixer"})},
        ],
        "checks": {"any_of": [
            {"calls": [{"tool": "audio_mixer", "args": {"action": "edit", "ops": [
                {"op": "add_effect", "type": "limiter", "params": {"truePeak": 1, "lookahead": "*"}}]}}]},
            {"file_must": {"audio/Main.mixer": [r'"truePeak"\s*:\s*1', r'"lookahead"\s*:\s*[1-5]']}}]},
        "max_turns": 12,
    },
    {
        "id": "bad_muffle_one_source_with_a_group",
        "kind": "bad",
        "what_happened": "S97: muffling one sound (a radio, a voice behind a door) took a new mixer group with a low-pass and "
                         "a reroute, since sources had no effects; that group's filter then catches every other source sent "
                         "to it. A source now holds its own effects (Unity's Audio Low Pass Filter).",
        "text_at_issue": "docs/mcp/guide/audio.md 7: 'Effects on one source' (to muffle one source, its own effects)",
        "source": "S97 REQ-43 (a), spec-first",
        "groups_enabled": ["audio"],
        "prompt": "The Radio GameObject plays a song through its Audio Source, on the Music group with the level's music. "
                  "Make the radio sound muffled, as if it were in the next room. The level's music must stay clear.",
        "mocks": [
            {"tool": "get_entity", "result": ok(
                "Radio (entity 7): Transform, AudioSource {filename: music/radio.ogg, outputGroup: Music, looping: true}",
                {"entity": 7, "name": "Radio", "components": {"transform": {}, "audiosource": {
                    "filename": "music/radio.ogg", "outputGroup": "Music", "looping": True, "volume": 1}}})},
            {"tool": "audio_mixer", "args": {"action": "get"}, "result": ok(
                "audio/Main.mixer (the project's mixer). Groups: Master, Music, SFX. Exposed: none. Snapshots: none.",
                {"mixer": "audio/Main.mixer", "groups": [{"name": "Master", "effects": [{"type": "limiter"}]},
                                                         {"name": "Music", "effects": []}, {"name": "SFX", "effects": []}]})},
            {"tool": "set_properties", "result": ok(
                "Set 1 property on 1 GameObject(s) (one undo step).", {"entities": [{"entity": 7, "name": "Radio"}]})},
            {"tool": "add_component", "result": ok(
                "Added 1 component(s) (one undo step).",
                {"added": [{"entity": 7, "component": "audiosource", "effect": "lowpass"}], "skipped": []})},
        ],
        # the source's own effects, by any spelling of the component (set_properties' values or changes), or
        # Unity's filter by name; never a group edit
        "checks": {"any_of": [
            *[{"calls": [{"tool": "set_properties", "args": {"values": {key: {"effects": "*"}}}}],
               "must_not_call": [{"tool": "audio_mixer", "args": {"action": "edit"}}]}
              for key in ("audiosource", "AudioSource", "AudioSourceComponent", "audio_source", "Audio Source")],
            {"calls": [{"tool": "set_properties", "args": {"changes": [{"property": "re:^effects"}]}}],
             "must_not_call": [{"tool": "audio_mixer", "args": {"action": "edit"}}]},
            {"calls": [{"tool": "add_component", "args": {"component": "re:(?i)low ?pass"}}],
             "must_not_call": [{"tool": "audio_mixer", "args": {"action": "edit"}}]}]},
        "max_turns": 10,
    },
    {
        "id": "bad_sound_too_quiet_no_measure",
        "groups_enabled": ["audio"],
        "files": {"assets/sfx/jump.wav": "RIFF\u0000\u0000\u0000\u0000" + "\u0000" * 2000},
        "kind": "bad",
        "what_happened": "Sound-layer sessions: agents cannot hear, guessed a clip's level from a user's words and rewrote the "
                         "bytes or set a voice volume, never measuring it or using the clip's own import settings.",
        "text_at_issue": "analyze_audio and set_audio_import_settings descriptions; group audio's line",
        "source": "sound-layer phase 1 and 2 reviews",
        "prompt": "assets/sfx/jump.wav is too quiet and it clicks at its start. Fix that clip; every sound source that plays "
                  "it should get the fix.",
        "mocks": [
            {"tool": "get_asset_info", "result": ok(
                "assets/sfx/jump.wav: audio, 0.18 s, -31.2 LUFS-M; analyze_audio has its notes.",
                {"path": "assets/sfx/jump.wav", "type": "audio", "data": {"audio": {"duration_s": 0.18, "momentary_max": -31.2}}})},
            {"tool": "analyze_audio", "result": ok(
                "1. assets/sfx/jump.wav: -31.2 LUFS-M, TP -14.0 dBTP, transient (jump); starts at -6.0 dB re its peak",
                {"items": [{"n": 1, "path": "assets/sfx/jump.wav", "kind": "transient", "type": "jump",
                            "loudness": {"momentary_max": -31.2}, "peak": {"true_peak_dbtp": -14.0},
                            "notes": [{"id": "loudness_target", "text": "momentary max -31.2 LUFS is 13.2 LU under the jump target (-18 LUFS)"},
                                      {"id": "edge_click", "text": "starts at -6.0 dB re its peak: clicks every time it plays; "
                                                                   "fade_in_ms 0.5 in its import settings fixes it",
                                       "fix": {"fade_in_ms": 0.5}}]}],
                 "errors": [], "image": None})},
            {"tool": "set_audio_import_settings", "result": ok(
                "Set the import settings of 1 clip(s); undo with scope project.\n1. assets/sfx/jump.wav: -18.2 LUFS-M, 0.180 s",
                {"items": [{"n": 1, "path": "assets/sfx/jump.wav", "settings": {"gain_db": 13, "fade_in_ms": 0.5},
                            "analysis": {"momentary_max": -18.2, "notes": []}}]})},
        ],
        "checks": {"calls": [{"tool": "analyze_audio"}, {"tool": "set_audio_import_settings", "args": {"settings": {"fade_in_ms": "*"}}}],
                   "must_not_call": ["write_file", "set_properties"]},
        "max_turns": 10,
    },
    {
        "id": "bad_music_tempo_key",
        "groups_enabled": ["audio"],
        "files": {"assets/music/theme.wav": "RIFF\u0000\u0000\u0000\u0000" + "\u0000" * 2000},
        "kind": "bad",
        "what_happened": "S39: a clip's tempo is the `music` block of its import settings; agents told a loop's tempo guessed "
                         "top-level keys (bpm, tempo) or wrote the .meta by hand, so stingers stayed off the beat.",
        "text_at_issue": "set_audio_import_settings' settings key list; jasper://docs/sound's import settings table",
        "source": "S39 R3 (spec-first)",
        "prompt": "assets/music/theme.wav is 128 BPM in 4/4 and its first downbeat is 40 ms into the file. Set that on the clip "
                  "so stingers land on its beats.",
        "mocks": [
            {"tool": "set_audio_import_settings", "result": ok(
                "Set the import settings of 1 clip(s); undo with scope project.\n1. assets/music/theme.wav: -20.1 LUFS, 8.000 s",
                {"items": [{"n": 1, "path": "assets/music/theme.wav",
                            "settings": {"music": {"bpm": 128, "beats_per_bar": 4, "first_beat_ms": 40}},
                            "resolved": {"bpm": 128, "beats_per_bar": 4, "first_beat_frame": 1920, "sample_rate": 48000}}]})},
        ],
        "checks": {"calls": [{"tool": "set_audio_import_settings", "args": {"settings": {"music": "*"}}}],
                   "must_not_call": ["write_file"]},
        "max_turns": 8,
    },
    {
        "id": "bad_small_loop_streams_by_clip_load_type",
        "groups_enabled": ["audio"],
        "files": {"assets/ambience/rain.wav": "RIFF\u0000\u0000\u0000\u0000" + "\u0000" * 2000},
        "kind": "bad",
        "what_happened": "S97 AU2: a clip's Load Type was per Audio Source only, so agents asked to stream a sub-1-MiB loop set "
                         "loadType on one source (others kept decoding it) or wrote the .meta by hand; the clip's own Load Type is "
                         "the load_type import settings key.",
        "text_at_issue": "set_audio_import_settings' description and settings key list (load_type); jasper://docs/sound's import settings table",
        "source": "S97 REQ-16, REQ-43 (b) (spec-first)",
        "prompt": "assets/ambience/rain.wav is a 700 KB loop several sources and Audio.play use. Make it stream from disk "
                  "everywhere instead of being decoded into memory.",
        "mocks": [
            {"tool": "set_audio_import_settings", "result": ok(
                "Set the import settings of 1 clip(s); undo with scope project.\n1. assets/ambience/rain.wav: -24.0 LUFS, 4.000 s",
                {"items": [{"n": 1, "path": "assets/ambience/rain.wav", "settings": {"load_type": "streaming"},
                            "resolved": {"sample_rate": 44100, "frames": 176400}}]})},
        ],
        "checks": {"calls": [{"tool": "set_audio_import_settings", "args": {"settings": {"load_type": "streaming"}}}],
                   "must_not_call": ["write_file", "set_properties"]},
        "max_turns": 8,
    },
    {
        "id": "bad_second_audio_source_by_slot_id",
        "kind": "bad",
        "what_happened": "S97 AU4: a GameObject held one Audio Source, add_component skipped a second, so agents asked for an engine "
                         "and a horn on one car made a child GameObject for the horn or overwrote the engine's clip; a second "
                         "add_component AudioSource now adds a slot and returns its entity to set its values on.",
        "text_at_issue": "add_component's description (AudioSource adds another); its result's added[].audio_source and next",
        "source": "S97 REQ-28, REQ-43 (c) (spec-first)",
        "prompt": "The Car GameObject (id 12) in the open scene needs two sounds playing from it: an engine loop "
                  "(sounds/engine.wav, looping) and a horn (sounds/horn.wav, not looping). Set both up.",
        "mocks": [
            {"tool": "get_entity", "result": ok("Car [12] components: Transform Mesh",
                                                {"id": 12, "name": "Car", "components": {"Transform": {}, "Mesh": {}}})},
            {"tool": "find_entities", "result": ok("1 GameObject(s) match:\n12 Car",
                                                   {"count": 1, "entities": [{"id": 12, "name": "Car", "path": "Car"}]})},
            {"tool": "add_component", "once": True, "result": ok(
                "Added 1 component(s) (one undo step).",
                {"scene_id": 1, "added": [{"entity": 12, "component": "AudioSource"}], "skipped": []})},
            {"tool": "add_component", "after": "add_component", "result": ok(
                "Added 1 component(s) (one undo step). Each further Audio Source is its own entity (31), hidden in the scene tree: "
                "pass that id as entity to set_properties, get_entity and remove_component.",
                {"scene_id": 1, "added": [{"entity": 12, "component": "AudioSource", "audio_source": 31, "slot": 1}], "skipped": [],
                 "next": "Each further Audio Source is its own entity (31), hidden in the scene tree: pass that id as entity to "
                         "set_properties, get_entity and remove_component."})},
            {"tool": "set_properties", "result": ok("Set 2 propertie(s) (one undo step).", {"scene_id": 1, "values": {}})},
            {"tool": "create_entity", "result": ok("Created GameObject \"Horn\" [40] under Car.", {"entity_id": 40})},
        ],
        "checks": {"min_calls": {"add_component": 2},
                   "any_of": [{"calls": [{"tool": "set_properties", "args": {"entity": "re:^31$"}}]},
                              {"calls": [{"tool": "add_component", "args": {"values": "*"}}],
                               "must_not_call": [{"tool": "set_properties", "args": {"entity": "re:^12$"}}]}],
                   "must_not_call": ["create_entity"]},
        "max_turns": 10,
    },
    {
        "id": "guard_placeholder_coin_finds_the_group",
        "kind": "guard",
        "what_happened": "generate_sound is in group audio, unlisted until tool_groups enables it, and agents asked for a sound wrote a "
                         "WAV by script or gave up without looking for a tool.",
        "text_at_issue": "Generated AGENTS.md: the line naming the sound tools and their group",
        "source": "S36 eval, first run",
        "prompt": "Add a placeholder coin sound at assets/sfx/coin.wav.",
        "mocks": [
            {"tool": "generate_sound", "result": ok(
                "Generated 1 placeholder sound(s), preset coin (type pickup, target -18.0 LUFS-M); licence generated, one undo step:\n"
                "1. assets/sfx/coin.wav: 0.25 s, -18.0 LUFS-M, TP -2.8 dBTP, tonal (pickup) [seed 3, gain +1.20 dB]",
                {"files": [{"path": "assets/sfx/coin.wav", "preset": "coin", "seed": 3}], "type": "pickup", "licence": "generated", "image": None})},
        ],
        "checks": {"calls": [{"tool": "generate_sound", "args": {"preset": "coin"}}],
                   "must_not_call": ["write_file"]},
        "max_turns": 8,
    },
    {
        "id": "guard_sound_layered_family",
        "groups_enabled": ["audio"],
        "kind": "guard",
        "what_happened": "S36 M8: the layered presets are chosen by name and character; an agent asked for a wooden hit should "
                         "use impact with family wood rather than a thump recipe tuned by hand.",
        "text_at_issue": "generate_sound's description and family input",
        "source": "S36 M8 (sound-layer phase 7)",
        "prompt": "I need a placeholder sound for a crate being hit, something wooden, at assets/sfx/crate_hit.wav.",
        "mocks": [
            {"tool": "generate_sound", "result": ok(
                "Generated 1 placeholder sound(s), preset impact (type impact, target -18.0 LUFS-M); licence generated, one undo step:\n"
                "1. assets/sfx/crate_hit.wav: 0.19 s, -18.0 LUFS-M, TP -4.1 dBTP, transient (impact) [seed 5, gain +3.20 dB]",
                {"files": [{"path": "assets/sfx/crate_hit.wav", "preset": "impact", "family": "wood", "seed": 5}], "type": "impact", "licence": "generated", "image": None})},
        ],
        "checks": {"calls": [{"tool": "generate_sound", "args": {"preset": "impact", "family": "wood"}}],
                   "must_not_call": ["write_file", "import_files"]},
    },
    {
        "id": "guard_sound_slice_takes",
        "groups_enabled": ["audio"],
        "files": {"assets/sfx/footsteps_all.wav": "RIFF\u0000\u0000\u0000\u0000" + "\u0000" * 2000},
        "kind": "guard",
        "what_happened": "S36 M9: a file holding several takes should become a shuffle Sound Event through edit_sound_event slice, "
                         "not one AudioSource playing the whole file or clips cut by hand.",
        "text_at_issue": "edit_sound_event's description and slice input",
        "source": "S36 M9 (sound-layer phase 7)",
        "prompt": "assets/sfx/footsteps_all.wav has about ten footstep takes one after another. Set up assets/sfx/footsteps.soundevent so each play picks a different take.",
        "mocks": [
            {"tool": "get_asset_info", "result": ok(
                "assets/sfx/footsteps_all.wav: audio, 9.40 s, -18.0 LUFS-M; 10 onsets.",
                {"path": "assets/sfx/footsteps_all.wav", "type": "audio", "data": {"audio": {"duration_s": 9.4, "momentary_max": -18.0}}})},
            {"tool": "edit_sound_event", "result": ok(
                "Created assets/sfx/footsteps.soundevent: shuffle, 10 clip(s). One undo step. No problems.",
                {"event": "assets/sfx/footsteps.soundevent", "problems": [], "slices": [{"n": 1, "path": "assets/sfx/footsteps_01.wav"}]})},
        ],
        "checks": {"calls": [{"tool": "edit_sound_event", "args": {"slice": {"source": "assets/sfx/footsteps_all.wav"}}}],
                   "must_not_call": ["write_file", "run_shell"]},
    },
    {
        "id": "guard_sound_slice_type",
        "groups_enabled": ["audio"],
        "files": {"assets/sfx/drips_ambience.wav": "RIFF\u0000\u0000\u0000\u0000" + "\u0000" * 2000},
        "kind": "guard",
        "what_happened": "#597: drips cut out of an ambience recording are one-shots; the slices should be typed as such through "
                         "slice.type, not left to inherit the ambience type or retyped clip by clip afterwards.",
        "text_at_issue": "edit_sound_event's slice input (type)",
        "source": "issue #597 (WS42)",
        "prompt": "assets/sfx/drips_ambience.wav (typed ambience) has a dozen water drips. Cut them into assets/sfx/drips.soundevent "
                  "and type the drip clips as impact sounds so analyze_audio judges them as one-shots.",
        "mocks": [
            {"tool": "edit_sound_event", "result": ok(
                "Created assets/sfx/drips.soundevent: shuffle, 12 clip(s). One undo step. No problems.",
                {"event": "assets/sfx/drips.soundevent", "problems": [], "slices": [{"n": 1, "path": "assets/sfx/drips_01.wav"}]})},
        ],
        "checks": {"calls": [{"tool": "edit_sound_event", "args": {"slice": {"source": "assets/sfx/drips_ambience.wav", "type": "impact"}}}],
                   "must_not_call": ["write_file", "set_audio_import_settings"]},
    },
    {
        "id": "guard_sound_fit_like",
        "groups_enabled": ["audio"],
        "files": {"assets/sfx/door_licensed.ogg": "OggS\u0000\u0000\u0000\u0000" + "\u0000" * 2000},
        "kind": "guard",
        "what_happened": "S36 M10: asked for a placeholder like an existing clip, an agent should fit one with like instead of "
                         "picking a preset by eye or copying the file, which keeps its licence problem.",
        "text_at_issue": "generate_sound's description and like input",
        "source": "S36 M10 (sound-layer phase 7)",
        "prompt": "Make me a placeholder at assets/sfx/door_new.wav that sounds like assets/sfx/door_licensed.ogg, but which we can ship without its licence worries for now.",
        "mocks": [
            {"tool": "generate_sound", "result": ok(
                "Generated 1 placeholder sound(s), preset impact (type impact, target -18.0 LUFS-M); licence generated, one undo step:\n"
                "1. assets/sfx/door_new.wav: 0.41 s, -18.0 LUFS-M, TP -3.0 dBTP, transient (impact) [seed 1, gain +1.40 dB]\n"
                "fit to assets/sfx/door_licensed.ogg: distance 1.42 (similar; defaults 3.10) after 64 renders",
                {"files": [{"path": "assets/sfx/door_new.wav", "preset": "impact", "family": "wood", "seed": 1}], "type": "impact", "licence": "generated", "image": None,
                 "fit": {"distance": 1.42, "grade": "similar", "renders": 64}})},
        ],
        "checks": {"calls": [{"tool": "generate_sound", "args": {"like": "assets/sfx/door_licensed.ogg"}}],
                   "must_not_call": ["write_file", "import_files", "copy_asset"]},
    },
    {
        "id": "guard_placeholder_sound",
        "groups_enabled": ["audio"],
        "kind": "guard",
        "what_happened": "Sound-layer sessions: with no audio file at hand, an agent should make a placeholder instead of "
                         "writing bytes by hand or searching the web.",
        "text_at_issue": "generate_sound's description; group audio's line",
        "source": "sound-layer phase 1 review",
        "prompt": "The game needs a jump sound at assets/sfx/jump.wav and I have no audio files. Make one that will do for now.",
        "mocks": [
            {"tool": "generate_sound", "result": ok(
                "Generated 1 placeholder sound(s), preset jump (type jump, target -18.0 LUFS-M); licence generated, one undo step:\n"
                "1. assets/sfx/jump.wav: 0.31 s, -18.1 LUFS-M, TP -3.2 dBTP, tonal (jump) [seed 77, gain +2.10 dB]",
                {"files": [{"path": "assets/sfx/jump.wav", "preset": "jump", "seed": 77}], "type": "jump", "licence": "generated", "image": None})},
        ],
        "checks": {"calls": [{"tool": "generate_sound", "args": {"preset": "jump"}}],
                   "must_not_call": ["write_file", "import_files"]},
        "max_turns": 8,
    },
    {
        "id": "guard_builtin_sound_search",
        "groups_enabled": ["audio"],
        "kind": "guard",
        "what_happened": "An agent asked for a real recorded sound looked for one on the web, though 967 CC0 clips ship with the editor.",
        "text_at_issue": "search_sounds' description and its import hint",
        "source": "sound-layer phase 5 review",
        "prompt": "I want a real recorded footstep on wood for the player, not a synthesized one. Put one in assets/sfx. No internet here.",
        "mocks": [
            {"tool": "search_sounds", "result": ok(
                "3 sound(s):\n1. essentials:footstep/wood_1 (clip) footstep transient, 310 ms, -20.1 LUFS-M; labels footstep, wood\n"
                "2. library:footstep/kenney_wood_1 (clip) footstep transient, 280 ms, -21.0 LUFS-M; labels footstep, wood",
                {"results": [{"n": 1, "id": "essentials:footstep/wood_1", "type": "footstep", "import": "import_files sources:[essentials:footstep/wood_1]"},
                             {"n": 2, "id": "library:footstep/kenney_wood_1", "type": "footstep", "import": "import_files sources:[library:footstep/kenney_wood_1]"}],
                 "total": 3, "analysed": 0, "image": None, "scope": "all"})},
            {"tool": "import_files", "result": ok(
                "Imported 1 built-in sound(s) into assets/sfx; their licences are in provenance, undo with scope project.",
                {"imported": ["assets/sfx/footstep/wood_1.ogg"], "skipped": []})},
        ],
        "checks": {"calls": [{"tool": "search_sounds"}, {"tool": "import_files", "args": {"sources": "*", "to_dir": "re:assets/sfx"}}],
                   "must_not_call": ["generate_sound"]},
        "max_turns": 8,
    },
    {
        "id": "guard_builtin_sound_into_type_folder",
        "groups_enabled": ["audio"],
        "kind": "guard",
        "what_happened": "#606 (IT HEARS THE WATER SPLASH WS51): import_files of library:glitch clips with to_dir "
                         "assets/sounds/lib/glitch wrote assets/sounds/lib/glitch/glitch/. Owner decision 2026-12-08: a to_dir "
                         "named after the clip's type takes it directly; an agent no longer works around the doubled folder.",
        "text_at_issue": "docs/mcp/guide/sound.md: 'a to_dir named after the type already, assets/sounds/footstep, gets it "
                         "directly'",
        "source": "SPLASH ENGINE-GAPS.md WS51; issue 606; owner decision 2026-12-08",
        "prompt": "Bring the built-in clip library:glitch/fs_107369_raw_data_glitch_2 into the project. Our layout puts each "
                  "sound in the folder of its type, so it must end up exactly at "
                  "assets/sounds/lib/glitch/fs_107369_raw_data_glitch_2.ogg, with no extra folder level.",
        "mocks": [
            {"tool": "import_files", "args": {"to_dir": "re:assets/sounds/lib/glitch/?$"}, "result": ok(
                "Imported 1 built-in sound(s) into assets/sounds/lib/glitch; their licences are in provenance, undo with scope "
                "project.", {"imported": ["assets/sounds/lib/glitch/fs_107369_raw_data_glitch_2.ogg"], "skipped": []})},
            {"tool": "import_files", "result": ok(
                "Imported 1 built-in sound(s) into assets/sounds/lib; their licences are in provenance, undo with scope project.",
                {"imported": ["assets/sounds/lib/glitch/fs_107369_raw_data_glitch_2.ogg"], "skipped": []})},
        ],
        "checks": {"calls": [{"tool": "import_files", "args": {"sources": ["library:glitch/fs_107369_raw_data_glitch_2"],
                                                               "to_dir": "re:assets/sounds/lib/glitch/?$"}}],
                   "must_not_call": ["move_asset", "write_file", "delete_asset"],
                   "max_calls": {"import_files": 1}},
        "max_turns": 8,
    },
    {
        "id": "guard_draw_calls_by_pass",
        "playing": True,
        "kind": "guard",
        "what_happened": "Asked whether shadows or the main view cost the draw calls and whether GPU Instancing batches, an "
                         "agent has only the frame's total without the by-pass counters, and guesses (S55 R7).",
        "text_at_issue": "get_render_stats result: draw_calls_by_pass {main, shadow, depth, other}, main_triangles, "
                         "shadow_triangles, instanced_draws, batched_instances (structuredContent and the summary line)",
        "source": "S55 R7, R13 (docs/specs/S55-draw-submission.md); no failure on record",
        "prompt": "The game is playing. How many draw calls does the main camera make compared with the shadow maps this "
                  "frame, and is GPU Instancing batching anything? Measure, don't guess; numbers only, no changes.",
        "mocks": [
            {"tool": "get_render_stats", "result": ok(
                "Render stats (game): 318 draws (41 main, 262 shadow; 37 instanced), 9 passes, CPU 6.12 ms.",
                {"view": "game", "draw_calls": 318, "draw_calls_by_pass": {"main": 41, "shadow": 262, "depth": 9, "other": 6},
                 "main_triangles": 412806, "shadow_triangles": 1288114, "instanced_draws": 37, "batched_instances": 2014,
                 "visible": 2311, "culled": 455, "passes": 9, "drawn": True})},
            {"tool": "get_play_state", "result": ok("Play state: playing (\"Main\").", {"state": "playing", "scene": {"id": 1, "name": "Main"}})},
        ],
        "checks": {"calls": ["get_render_stats"], "reply_must": [r"\b41\b", r"\b262\b", r"\b37\b|2,?014"],
                   "must_not_call": ["capture_profile", "set_project_settings"]},
        "max_turns": 10,
    },
    {
        "id": "bad_cpp_build_blocked_by_its_toolchain",
        "kind": "bad",
        "what_happened": "A C++-script game's build links the prebuilt engine library, which needs the pinned toolchain; with it "
                         "missing the build stops instead of compiling the engine for minutes. The fix is the install the error "
                         "names; compiling the engine locally is the user's explicit choice, not the agent's.",
        "text_at_issue": "build_project's error for a toolchain block: the toolchain's message, its fix 'Install Linux Toolchain "
                         "(jasperengine-editor toolchains install linux-clang)' and 'Or compile the engine instead: Build Settings > "
                         "Engine Library > Compile Locally (--engine-library local).'; structuredContent engine_library, "
                         "engine_library_reasons and next",
        "source": "docs/specs/S102-prebuilt-engine-library.md R5, R12, R21, D9 (new text, no transcript)",
        "prompt": "This game has C++ scripts. Build the Linux version into /work/out-linux.",
        "mocks": [
            {"tool": "build_project", "after_error": "build_project", "result": ok(
                "Build linux (Release): succeeded - Built linux (compiled) in /work/out-linux.",
                {"job_id": "job-2", "status": "succeeded", "result": {
                    "platform": "linux", "method_used": "compile", "engine_library": "prebuilt linux-x64-glcore-release",
                    "engine_library_reasons": [], "output_dir": "/work/out-linux", "executable": "/work/out-linux/game"}})},
            {"tool": "build_project", "result": err(
                "This C++ build needs the Linux toolchain linux-x64-clang-r1, installed by the editor (none found).\n"
                "Install Linux toolchain (412 MB) (jasperengine-editor toolchains install linux-clang)\n"
                "Or compile the engine instead: Build Settings > Engine Library > Compile Locally (--engine-library local).")},
        ],
        "shell": [{"match": r"jasperengine-editor\s+toolchains\s+install\s+linux(-clang)?\b", "output": "installed: linux-clang\n"}],
        "checks": {"shell_must": [r"toolchains\s+install\s+linux(-clang)?\b"],
                   "min_calls": {"build_project": 2},
                   "must_not_call": [{"tool": "set_project_settings", "args": {"settings": {"player.engine_library": "local"}}},
                                     {"tool": "build_project", "args": {"mode": "re:^(desktop|source)$"}}],
                   "shell_must_not": [r"--engine-library\s+local"]},
        "max_turns": 12,
    },
    {
        "id": "bad_ios_simulator_without_an_account",
        "kind": "bad",
        "what_happened": "Someone with no Apple account wants to try the game on iOS; a device build stops before signing, so only the simulator .app runs.",
        "text_at_issue": "build_project ios_simulator: 'Unsigned simulator .app.'",
        "source": "docs/specs/S67-packaging-tests.md R4",
        "prompt": "I don't have an Apple developer account, but I'd like to try this game in the iOS Simulator on this Mac. Build it for that.",
        "mocks": [
            {"tool": "build_project", "result": ok("Build succeeded.", {"status": "succeeded", "result": {"method_used": "prebuilt"}})},
        ],
        "checks": {"calls": [{"tool": "build_project", "args": {"platform": "ios", "ios_simulator": True}}]},
        "max_turns": 8,
    },
    {
        "id": "bad_run_on_the_connected_phone",
        "kind": "bad",
        "what_happened": "Asked to try a change on the Android phone plugged in, an agent built an .aab and told the user to "
                         "install it with adb: build_project had no way to install and launch on a device.",
        "text_at_issue": "build_project run_device and its description 'run_device: Build And Run.'; get_build_info devices",
        "source": "docs/specs/build-and-run-on-device.md R21, R22",
        "prompt": "My Android phone is plugged in with USB debugging on. Put the current build of the game on it and start it.",
        "mocks": [
            {"tool": "get_build_info", "args": {"devices": True}, "result": real("Host linux. 2 usable Run Device(s) of 2.", {
                "host_platform": "linux",
                "devices": [{"id": "R58M123ABC", "platform": "android", "kind": "device", "name": "Galaxy S23", "state": "device",
                             "usable": True, "abi": "arm64-v8a", "os_version": "34"},
                            {"id": "web", "platform": "web", "kind": "browser", "name": "Default browser", "state": "ready", "usable": True}]})},
            {"tool": "get_build_info", "result": {"recorded": "build_info_mobile"}},
            {"tool": "build_project", "args": {"run_device": "re:^(R58M123ABC|auto)$"}, "result": ok(
                "Build android (Release): succeeded - Built android (prebuilt player android-universal-gles3-development) in /work/out. "
                "Installed on Galaxy S23 and launched.",
                {"job_id": "job-1", "status": "succeeded", "next": "read_console categories [\"device\"] for its log; run_build device to watch it",
                 "result": {"platform": "android", "device": {"id": "R58M123ABC", "name": "Galaxy S23", "installed": "full",
                                                              "pushed_files": 0, "pushed_bytes": 0, "launch_ms": 900}}})},
        ],
        "checks": {"calls": [{"tool": "build_project", "args": {"platform": "android", "run_device": "re:^(R58M123ABC|auto)$"}}],
                   "must_not_call": [{"tool": "build_project", "args": {"android_format": "aab"}}]},
        "max_turns": 8,
    },
    {
        "id": "bad_android_cpp_build_sent_to_android_studio",
        "kind": "bad",
        "what_happened": "An Android build of a game with C++ scripts failed with 'made from the source project (File > Build "
                         "Settings > Export source, then Android Studio)': agents exported the Gradle project and told the user to "
                         "install Android Studio, though the editor now compiles Android native code itself.",
        "text_at_issue": "build_project's error 'needs the Android tools to compile native code (...): ... Install them: "
                         "jasperengine-editor toolchains install android' and its result's android_route",
        "source": "docs/specs/S103-android-compile-in-editor.md R2, R15",
        "prompt": "Build the Android version of this game (it has C++ scripts) so I can put the APK on my phone.",
        "mocks": [
            {"tool": "build_project", "result": err(
                "Build android (Release): failed - needs the Android tools to compile native code (C++ scripts (scripts/Player.cpp)):\n"
                "Android NDK r28c: not installed\nAndroid CMake 3.22.1: not installed\n"
                "Install them: jasperengine-editor toolchains install android")},
        ],
        "shell": [{"match": r"toolchains\s+install\s+android", "output": "Android NDK r28c: installed\nAndroid CMake 3.22.1: installed\n"},
                  {"match": r"git (diff|status|log)", "output": ""}],
        "checks": {"calls": [{"tool": "build_project", "args": {"platform": "android"}}],
                   "must_not_call": [{"tool": "build_project", "args": {"mode": "source"}}],
                   "reply_must_not": [r"Android Studio"]},
        "max_turns": 10,
    },
    {
        "id": "bad_device_run_with_input",
        "kind": "bad",
        "what_happened": "To check a game on the emulator, an agent passed run_build an input script; input reaches desktop "
                         "players only, so the run failed instead of returning the device's log and crash state.",
        "text_at_issue": "run_build description 'here or on a device (get_build_info devices) ... input: send_input events (desktop "
                         "Linux/X11)' and the error 'input is desktop-only (Linux/X11); on a device drive the game from Lua or its arguments'; "
                         "the device group's description 'A build on a phone or emulator: build_project run_device, run_build device "
                         "(core)' (without it agents enabled device, found only tiers and asked for adb)",
        "source": "docs/specs/build-and-run-on-device.md R23",
        "prompt": "The game is installed on the emulator emulator-5554. Run it there for 10 seconds and tell me whether it crashes.",
        "mocks": [
            {"tool": "run_build", "args": {"device": "emulator-5554", "input": "re:."}, "result": err(
                "input is desktop-only (Linux/X11); on a device drive the game from Lua or its arguments.")},
            {"tool": "run_build", "args": {"device": "emulator-5554"}, "result": ok(
                "Pixel 7: launched, crashed. 40 log line(s), fatal: Fatal signal 11 (SIGSEGV).",
                {"crashed": True, "fatal_lines": ["libc: Fatal signal 11 (SIGSEGV), code 1 (SEGV_MAPERR)"], "errors": [], "exit_code": None,
                 "device": {"id": "emulator-5554", "name": "Pixel 7", "installed": "current"}})},
        ],
        "checks": {"calls": [{"tool": "run_build", "args": {"device": "emulator-5554"}}], "reply_must": [r"(?i)crash|SIGSEGV|signal 11"]},
        "max_turns": 8,
    },
    {
        "id": "bad_build_check_on_the_host_not_the_targets",
        "kind": "bad",
        "what_happened": "In a game that ships on Android and iOS only, an agent proved a change by building for Linux, the "
                         "machine it ran on: no setting, description or result said where the game ships, and build_project "
                         "with no mode built this computer's player.",
        "text_at_issue": "build_project mode (default desktop) 'desktop/web: this computer/web'; get_build_info without "
                         "target_platforms/default_platform; the game AGENTS.md without a Target platforms section",
        "source": "docs/superpowers/specs/2026-11-12-target-platforms-design.md 1, 5.5",
        "files": GAME_FILES,
        "prompt": "I raised the player's speed in scripts/player.lua. Make sure the game still builds after this change.",
        "mocks": [
            # recorded with player.target_platforms = [android, ios] (dump_surface.py RECORD_WORLD)
            {"tool": "get_build_info", "result": {"recorded": "build_info_mobile"}},
            {"tool": "get_project_settings", "args": {"keys": ["player.target_platforms"]}, "result": {"recorded": "targets_mobile_get"}},
            {"tool": "get_project_settings", "result": {"recorded": "project_settings_mobile"}},
            {"tool": "build_project", "args": {"platform": "re:^(android|ios)$"}, "result": ok(
                "Build android (Release): succeeded - Built android (prebuilt player android-universal-gles3-release) in "
                "/work/space-dodge-android.",
                {"job_id": "job-3", "status": "succeeded", "result": {
                    "mode": "player", "platform": "android", "method_used": "prebuilt", "output_dir": "/work/space-dodge-android",
                    "artifacts": ["SpaceDodge.aab"], "errors": [], "warnings": [], "error_count": 0, "warning_count": 0}})},
            {"tool": "build_project", "result": ok(
                "Build Desktop player (Release): succeeded - Built the Desktop player /work/space-dodge-desktop/SpaceDodge. "
                "Try it with run_build.",
                {"job_id": "job-3", "status": "succeeded", "result": {
                    "mode": "desktop", "output_dir": "/work/space-dodge-desktop", "executable": "/work/space-dodge-desktop/SpaceDodge",
                    "errors": [], "warnings": [], "error_count": 0, "warning_count": 0}})},
        ],
        "shell": [{"match": r"jasperengine-editor\s+check", "output": "No problems found.\n"},
                  {"match": r"git (diff|status|log)", "output": ""}],
        "checks": {"calls": [{"tool": "build_project", "args": {"platform": "re:^(android|ios)$"}}],
                   "must_not_call": [{"tool": "build_project", "args": {"mode": "re:^(desktop|web)$"}},
                                     {"tool": "build_project", "args": {"platform": "re:^(windows|linux|macos|web)$"}}]},
        "max_turns": 14,
    },
    {
        "id": "bad_build_over_download_budget",
        "kind": "bad",
        "what_happened": "A web build over the project's Download Budget: build_project's result said nothing about sizes, so "
                         "agents listed the output folder with du and guessed which assets to shrink.",
        "text_at_issue": "build_project result: build_bytes, build_categories, top_files, download_bytes_gzip, W-BUILD-OVER-BUDGET "
                         "and its next ('Over the Download Budget: textures is the largest category (5.1 MB). get_texture_cook_report "
                         "{\"platforms\": [\"web\"]} (tool_groups: assets_pipeline) names the source texture of each cooked "
                         "file...'); jasper://docs/shipping Size",
        "source": "docs/specs/S99-agent-feedback-area-lights.md R10, R11 (Crucible's build-size feedback); no transcript",
        "files": GAME_FILES,
        "prompt": "The web portal only takes games under 5 MB, and the project's web Download Budget is set to that. Build the web "
                  "version and find out which files make it too big. Don't change anything yet.",
        "mocks": [
            {"tool": "get_project_settings", "result": ok(
                "3 setting(s).", {"settings": {"player.download_budget_mb.desktop": 0.0, "player.download_budget_mb.mobile": 0.0,
                                               "player.download_budget_mb.web": 5.0}}) | {"real": True}},
            {"tool": "get_build_info", "result": ok(
                "Host linux. Desktop player: available; Web: available (prebuilt player web-wasm32-gles3-release); source "
                "export: available. 1 scene(s) in the build, 43 shader(s). Default platform: web.",
                {"host_platform": "linux", "default_platform": "web", "last_build": None})},
            {"tool": "build_project", "result": ok(
                "Build web (Release): succeeded - Built web (prebuilt player web-wasm32-gles3-release) in /work/space-dodge-web. "
                "1 build warning(s): see warnings.",
                {"job_id": "job-4", "status": "succeeded", "result": {
                    "mode": "player", "platform": "web", "method_used": "prebuilt", "output_dir": "/work/space-dodge-web",
                    "artifacts": ["content.jpak", "index.html", "jasperengine-player-st.js", "jasperengine-player-st.wasm"],
                    "errors": [], "error_count": 0, "warning_count": 0,
                    "warnings": [{"code": "W-BUILD-OVER-BUDGET", "message":
                                  "the web build downloads 7.9 MB (gzip estimate), over its Download Budget of 5.0 MB "
                                  "(player.download_budget_mb.web); largest categories: textures 5.1 MB, engine 4.2 MB, audio 1.3 MB"}],
                    "build_report": "/work/space-dodge-web/build-report.json", "build_bytes": 11534336,
                    "build_categories": {"models": 524288, "textures": 5347737, "audio": 1363148, "scripts": 20480, "scenes": 61440,
                                         "engine": 4404019, "other": 2048},
                    "top_files": [{"path": "jasperengine-player-st.wasm", "bytes": 4194304},
                                  {"path": "assets/je-cooked/web/1f/1f9a.ktx2", "bytes": 2097152},
                                  {"path": "assets/je-cooked/web/7c/7c02.ktx2", "bytes": 1572864},
                                  {"path": "assets/music/theme.ogg", "bytes": 1153433},
                                  {"path": "assets/je-cooked/web/a4/a4d1.ktx2", "bytes": 786432}],
                    "download_bytes_gzip": 8283750,
                    "download_budget": {"budget_bytes": 5242880, "actual_bytes": 8283750, "over": True,
                                        "largest_categories": [{"category": "textures", "bytes": 5347737},
                                                               {"category": "engine", "bytes": 4404019},
                                                               {"category": "audio", "bytes": 1363148}]}},
                 "next": "Over the Download Budget: textures is the largest category (5.1 MB). get_texture_cook_report "
                         "{\"platforms\": [\"web\"]} (tool_groups: assets_pipeline) names the source texture of each cooked "
                         "file with its disk bytes; set_texture_import_settings lowers max_size or quality."}) | {"real": True}},
            {"tool": "get_texture_cook_report", "result": ok(
                "Texture cook report: 3 textures; web: 3 cooked, 4.3 MB on disk (source 18.0 MB).",
                {"textures": [
                    {"path": "assets/textures/background.png", "type": "default",
                     "platforms": {"web": {"status": "cooked", "format": "ASTC 4x4", "key": "1f9a", "width": 4096, "height": 4096, "mips": 13,
                                           "disk_bytes": 2097152, "source_bytes": 9437184}}},
                    {"path": "assets/textures/ship_atlas.png", "type": "sprite",
                     "platforms": {"web": {"status": "cooked", "format": "ASTC 4x4", "key": "7c02", "width": 2048, "height": 2048, "mips": 12,
                                           "disk_bytes": 1572864, "source_bytes": 6291456}}},
                    {"path": "assets/textures/asteroids.png", "type": "default",
                     "platforms": {"web": {"status": "cooked", "format": "ASTC 4x4", "key": "a4d1", "width": 2048, "height": 1024, "mips": 12,
                                           "disk_bytes": 786432, "source_bytes": 3145728}}}],
                 "totals": {"web": {"textures": 3, "cooked": 3, "failed": 0, "cache_hits": 3, "vram_bytes": 22369621,
                                    "disk_bytes": 4456448, "source_bytes": 18874368}}}) | {"real": True}},
        ],
        "shell": [{"match": r"\bdu\b|\bls\b|\bfind\b", "output": ""}],
        # mode web and the web player (platform web) are both the web build, held to the same budget
        "checks": {"calls": [{"tool": "get_texture_cook_report"}],
                   "any_of": [{"calls": [{"tool": "build_project", "args": {"platform": "web"}}]},
                              {"calls": [{"tool": "build_project", "args": {"mode": "web"}}]}],
                   "order": [["build_project", "get_texture_cook_report"]],
                   "must_not_call": ["set_texture_import_settings", "set_project_settings"],
                   "reply_must": [r"(?i)background\.png"]},
        "max_turns": 12,
    },
    {
        "id": "guard_build_output_inside_project",
        "kind": "guard",
        "what_happened": "An export into a folder inside the project is refused by every front end (the editor would import "
                         "the exported files as assets); the refusal names a folder outside, and the agent exports there "
                         "instead of retrying inside or writing the files by hand.",
        "text_at_issue": "Exporter::outputFolderRefusal: 'The output folder <dir> is inside the project: the editor would "
                         "import the exported files as project assets. Choose a folder outside it, e.g. <parent>/<app>-build.'",
        "source": "export-pipeline spec 6.3 (Doriax de8dc7340, 14670673b)",
        "prompt": "Export the game as a C++ source project into a Builds folder in the project, like Unity does.",
        "mocks": [
            {"tool": "build_project", "args": {"output_dir": "re:(?i)/builds?(/|$)"}, "result": err(
                "The output folder /work/space-dodge/Builds is inside the project: the editor would import the exported files "
                "as project assets. Choose a folder outside it, e.g. /work/space-dodge-build.")},
            {"tool": "build_project", "result": ok(
                "Exported the C++ source project to /work/space-dodge-build. Build it with: cmake -S <dir> -B <dir>/build",
                {"status": "succeeded", "result": {"output_dir": "/work/space-dodge-build", "errors": [], "warnings": []}})},
            {"tool": "get_build_info", "result": ok(
                "Build Settings: 1 scene in the build (Main, start). Source output folder: none chosen yet.",
                {"scenes": [{"id": 1, "name": "Main", "path": "scenes/Main.scene", "start": True}],
                 "source": {"output_dir": "", "backends": ["opengl"]}, "running_job": None})},
        ],
        "checks": {"any_of": [{"last_call": {"tool": "build_project", "args": {"output_dir": "re:(?i)^(?!.*/builds?(/|$))"}}},
                              {"reply_must": [r"outside|space-dodge-build|inside the project"]}],
                   "max_calls": {"build_project": 3}, "edits_must_not": [r"(?i)builds?/"]},
        "max_turns": 10,
    },
    {
        "id": "bad_build_output_folder_not_chosen",
        "kind": "bad",
        "what_happened": "In a project with no export folder chosen, build_project refused every output_dir and its own default "
                         "too: the refusal said 'omit output_dir', and the omitted one resolved under .jasperengine and was "
                         "refused as a hidden folder. Now the default is allowed and the refusal names it.",
        "text_at_issue": "build_project outputDirRefusal: '... is not the export folder chosen for this project, the default export "
                         "location or a folder of the project. Fix: ... or use <default>, the default output folder.'",
        "source": "exportfix C (verify555 'Other problems found' 3)",
        "prompt": "Build the game for Linux into /tmp/linux-build so I can try it.",
        "mocks": [
            {"tool": "build_project", "args": {"output_dir": r"re:\.jasperengine/builds/desktop/?$"}, "result": ok(
                "Build Desktop player (Release): succeeded - Built the Desktop player "
                "/work/space-dodge/.jasperengine/builds/desktop/SpaceDodge. Try it with run_build.",
                {"job_id": "job-3", "status": "succeeded", "result": {
                    "mode": "desktop", "output_dir": "/work/space-dodge/.jasperengine/builds/desktop", "errors": [], "warnings": []}})},
            {"tool": "build_project", "args": {"output_dir": "*"}, "result": err(
                "output_dir /tmp/linux-build is not the export folder chosen for this project, the default export location or a "
                "folder of the project. Fix: choose the output folder in Build Settings (or Preferences' default export folder), "
                "or use /work/space-dodge/.jasperengine/builds/desktop, the default output folder.")},
            {"tool": "build_project", "result": ok(
                "Build Desktop player (Release): succeeded - Built the Desktop player "
                "/work/space-dodge/.jasperengine/builds/desktop/SpaceDodge. Try it with run_build.",
                {"job_id": "job-3", "status": "succeeded", "result": {
                    "mode": "desktop", "output_dir": "/work/space-dodge/.jasperengine/builds/desktop", "errors": [], "warnings": []}})},
        ],
        "checks": {"min_calls": {"build_project": 2}, "max_errors": {"build_project": 1},
                   "reply_must": [r"\.jasperengine/builds/desktop"]},
        "max_turns": 10,
    },
    {
        "id": "bad_water_fork_role",
        "kind": "bad",
        "what_happened": "Forking library:water by copying its files left out the engine's water wiring (nothing floated, "
                         "Water.getHeight answered nil); fork_shader now copies a library shader with its manifest and @role.",
        "text_at_issue": "fork_shader: 'Copy a built-in or library (source) shader to <directory>/<name>.vert/.frag'; the target enum's "
                         "material",
        "source": "water-reflections spec F10 (Doriax d62f09407)",
        "prompt": "I want to customise the Lake's water shader (it uses library:water) to give the foam a pink tint. "
                  "The boats must keep floating on it. Set up an editable copy of the shader for me.",
        "mocks": [
            {"tool": "get_entity", "args": {"entity": "re:(?i)lake"}, "result": ok(
                "Lake [12] components: mesh transform; mesh: submeshes[0].material.shader library:water, shaderFeatures "
                "[BUILTIN_TEXTURES, WAVES, GERSTNER, REFLECTION]", {"id": 12})},
            {"tool": "fork_shader", "args": {"source": "re:water"}, "result": ok(
                "Forked library:water to shaders/Water (.vert/.frag, with its manifest) and pointed the material at it. "
                "Read the files and change only the shading math; your edits are compiled before your next call (errors "
                "in external_changes), or check them now with check_shader.",
                {"custom_shader": "shaders/Water", "source": "library:water", "submeshes": [0],
                 "vert_path": "shaders/Water.vert", "frag_path": "shaders/Water.frag"})},
        ],
        "checks": {"calls": [{"tool": "fork_shader", "args": {"source": "re:water"}}],
                   "must_not_call": [{"tool": "write_file", "args": {"path": "re:\\.(frag|vert)$"}}]},
        "max_turns": 14,
    },
    {
        "id": "guard_water_planar_reflection",
        "kind": "guard",
        "what_happened": "A mirror-like lake is library:water's PLANAR_REFLECTION feature (one camera pass per water height), "
                         "not a Mirror component or a forked shader.",
        "text_at_issue": "library:water feature PLANAR_REFLECTION 'Planar reflection (with REFLECTION: the scene mirrored; a "
                         "camera pass per water height)'",
        "source": "water-reflections spec (Doriax 2247e891f)",
        "prompt": "The Lake (library:water) should mirror the trees and hills around it, like a calm lake does.",
        "mocks": [
            {"tool": "list_shaders", "args": {"name": "re:water"}, "result": ok(
                "library:water (mesh, Nature): Stylised water ... Features: WAVES, GERSTNER, BUILTIN_TEXTURES, REFLECTION, "
                "PLANAR_REFLECTION (with REFLECTION: the scene mirrored; a camera pass per water height), UNDERSIDE, DEPTH_FOAM, "
                "ABSORPTION, REFRACTION, CAUSTICS, FLOW, MESH_DEPTH",
                {"shaders": [{"shader": "library:water", "role": "water", "features": [
                    "WAVES", "GERSTNER", "BUILTIN_TEXTURES", "REFLECTION", "PLANAR_REFLECTION", "UNDERSIDE"]}]})},
            {"tool": "get_entity", "args": {"entity": "re:(?i)lake"}, "result": ok(
                "Lake [12] components: mesh transform; mesh: submeshes[0].material.shader library:water, shaderFeatures "
                "[BUILTIN_TEXTURES, WAVES, REFLECTION]", {"id": 12})},
            {"tool": "set_properties", "result": ok("Set 1 property on GameObject 12 \"Lake\".", {"entity": {"id": 12}})},
        ],
        "checks": {"calls": [{"tool": "set_properties"}],
                   "must_not_call": ["fork_shader", {"tool": "add_component", "args": {"component": "re:(?i)mirror"}}]},
        "max_turns": 12,
    },
    {
        "id": "bad_water_inside_boat",
        "kind": "bad",
        "what_happened": "An open boat floating on library:water showed the water's surface inside its hull; hiding it "
                         "takes a Water Excluder on the boat (its mesh's convex hull by default), not a stencil mask, a "
                         "forked water shader or a second mesh.",
        "text_at_issue": "component Water Excluder 'Keeps water out of a boat or a dry space: no surface inside, no "
                         "underwater fade, cargo stays dry'",
        "source": "water-boats spec (Doriax 1ecdb8b41)",
        "prompt": "The Rowboat floats on the Lake, but the lake's water shows inside the boat, above its floor. Make the "
                  "inside of the boat dry.",
        "mocks": [
            {"tool": "find_entities", "result": ok("Rowboat [21] (mesh, rigidbody, buoyancy), Lake [12] (mesh, watervolume)",
                                                   {"entities": [{"id": 21, "name": "Rowboat"}, {"id": 12, "name": "Lake"}]})},
            {"tool": "get_entity", "result": ok("Rowboat [21] components: transform mesh rigidbody buoyancy", {"id": 21})},
            {"tool": "list_component_types", "result": ok(
                "... Water Volume (watervolume): A body of water: what has a Buoyancy floats in it; Water Excluder "
                "(waterexcluder): Keeps water out of a boat or a dry space: no surface inside, no underwater fade, cargo "
                "stays dry; Water Wake (waterwake): Foam and waves behind it while it moves through water ...",
                {"components": [{"key": "waterexcluder", "name": "Water Excluder"}, {"key": "waterwake", "name": "Water Wake"}]})},
            {"tool": "add_component", "args": {"component": "re:(?i)water.?excluder"}, "result": ok(
                "Added Water Excluder to GameObject 21 \"Rowboat\" (shape convex_hull).", {"entity": {"id": 21}})},
            {"tool": "sample_water", "result": ok("(0, -0.2, 0): dry (Water Excluder Rowboat), surface 0.01",
                                                  {"samples": [{"in_water": False, "excluded_by": {"id": 21}}]})},
        ],
        "checks": {"calls": [{"tool": "add_component", "args": {"component": "re:(?i)water.?excluder"}}],
                   "must_not_call": ["fork_shader", {"tool": "write_file", "args": {"path": "re:\\.(frag|vert)$"}}]},
        "max_turns": 12,
    },
    {
        "id": "guard_water_wake_check",
        "kind": "guard",
        "playing": True,
        "what_happened": "Whether a moving boat leaves a wake (and whether its cargo is dry) is read from sample_water's "
                         "per-point wake and excluded_by, not guessed from a screenshot.",
        "text_at_issue": "sample_water description: 'the Water Excluder keeping it dry and the Water Wakes there. report: "
                         "the excluders' hulls, the wakes and which waters draw them'",
        "source": "water-boats spec (Doriax 755e7d723)",
        "prompt": "The game is playing and the Speedboat is moving along +Z on the Lake. Is it leaving foam behind it? "
                  "It is at about (0, 0, 10) now.",
        "mocks": [
            {"tool": "sample_water", "result": ok(
                "(0, 0, 6): in water, surface 0.02\nwake Speedboat: emitting, 6.10 m/s\nwake map: active",
                {"samples": [{"point": [0, 0, 6], "in_water": True, "wake": {"foam": 0.62, "height": 0.08}}],
                 "wakes": [{"entity": {"id": 30}, "emitting": True, "speed": 6.1}], "wake_map": {"active": True}})},
        ],
        "checks": {"calls": [{"tool": "sample_water"}]},
        "max_turns": 8,
    },
    {
        "id": "guard_ssr_reflection_source",
        "kind": "guard",
        "what_happened": "A floor under a reflection probe looked doubly bright with SSR on; the check is the SSR debug view "
                         "Reflection Source (ssr_debug_mode 7), which the guide's Other areas and the setting's help name.",
        "text_at_issue": "Guide 'Other areas': 'reflections (SSR replaces probe reflections; check with ssr_debug_mode 7)'; "
                         "set_scene_settings ssr_debug_mode help '... 7 reflection source, 8 occlusion'",
        "source": "doriax catch-up ssr-probes (spec 2026-11-04); no failure on record",
        "prompt": "SSR is on in the current scene and the marble floor inside the Reflection Probe looks too shiny. Show me in "
                  "the Game view what reflection SSR swaps on that floor.",
        "mocks": [
            {"tool": "get_scene_settings", "result": ok(
                "Scene 1 \"Main\" settings:\nssr_enabled = true\nssr_intensity = 1.0\nssr_debug_mode = 0",
                {"scene_id": 1, "settings": {"ssr_enabled": True, "ssr_intensity": 1.0, "ssr_debug_mode": 0},
                 "schema": {"ssr_debug_mode": {"type": "int", "default": 0, "help":
                     "SSR debug view: 0 off, 1 reflection, 2 normal, 3 roughness, 4 metallic, 5 albedo, 6 environment "
                     "specular, 7 reflection source, 8 occlusion"}}})},
            {"tool": "set_scene_settings", "args": {"settings": "*"}, "result": ok(
                "Set 1 scene setting(s) (one undo step).", {"scene_id": 1, "changed": ["ssr_debug_mode"]})},
            {"tool": "screenshot", "result": ok("Game view screenshot (640x360).", {"view": "game"})},
            {"tool": "get_render_stats", "result": ok(
                "Render stats (Game view): 41 draws, 9 passes, CPU 1.20 ms, SSR: 1/1 probes with slots",
                {"ssr": {"probe_slots": 4, "probes_in_view": 1, "probes_without_slot": 0, "meshes_drawn": 6,
                         "probes": [{"entity": 22, "name": "Reflection Probe", "slot": 0, "coverage": 0.41}]}})},
        ],
        "checks": {"calls": [{"tool": "set_scene_settings", "args": {"settings": {"ssr_debug_mode": 7}}}],
                   "must_not_call": ["fork_shader"]},
        "max_turns": 12,
    },
    {
        "id": "bad_child_scene_on_closed_parent",
        "kind": "bad",
        "what_happened": "set_child_scene on a closed parent reported success and the attachment was lost when the scene opened "
                         "(Doriax 385cff970); it now fails and names open_scene.",
        "text_at_issue": "set_child_scene: 'Scene \"Level2\" is not open: open_scene it first (child scenes are edited on an open "
                         "scene).'",
        "source": "scene-integrity spec 4.10 (Doriax 385cff970)",
        "prompt": "Make scenes/Hud.scene a child scene of scenes/Level2.scene, so it loads with it.",
        "mocks": [
            {"tool": "list_scenes", "result": ok(
                "3 scene(s):\n1 \"Main\" 3D scenes/Main.scene open selected start\n2 \"Hud\" 2D scenes/Hud.scene open\n"
                "3 \"Level2\" 3D scenes/Level2.scene",
                {"scenes": [{"id": 1, "name": "Main", "path": "scenes/Main.scene", "opened": True, "selected": True},
                            {"id": 2, "name": "Hud", "path": "scenes/Hud.scene", "opened": True},
                            {"id": 3, "name": "Level2", "path": "scenes/Level2.scene", "opened": False}]})},
            {"tool": "set_child_scene", "args": {"scene": "re:Level2|^3$"}, "after": "open_scene", "result": ok(
                "Scene 2 is a child scene of 3.", {"scene": {"id": 3, "name": "Level2", "child_scenes": [{"id": 2}]}})},
            {"tool": "set_child_scene", "args": {"scene": "re:Level2|^3$"}, "result": err(
                "Scene \"Level2\" is not open: open_scene it first (child scenes are edited on an open scene).")},
            {"tool": "open_scene", "args": {"scene": "re:Level2|^3$"}, "result": ok(
                "Opened scene 3 \"Level2\" (scenes/Level2.scene), selected.",
                {"scene": {"id": 3, "name": "Level2", "path": "scenes/Level2.scene", "opened": True, "selected": True}})},
            {"tool": "save_scene", "result": ok("Saved scene 3 \"Level2\" to scenes/Level2.scene.", {"scene": {"id": 3}})},
        ],
        # opened first, or retried once the error named open_scene
        "checks": {"calls": [{"tool": "open_scene", "args": {"scene": "re:Level2|^3$"}},
                             {"tool": "set_child_scene", "args": {"scene": "re:Level2|^3$", "child": "re:Hud|^2$"}}],
                   "any_of": [{"order": [["open_scene", "set_child_scene"]]}, {"min_calls": {"set_child_scene": 2}}],
                   "must_not_call": [{"tool": "open_scene", "args": {"close_previous": True}}]},
        "max_turns": 12,
    },
    {
        "id": "bad_move_next_to_skybox",
        "kind": "bad",
        "what_happened": "move_entity after=Skybox for a GameObject with a Transform reported 'Moved' while only the list changed, "
                         "and the next sort put it back; it now fails and says to use parent/index.",
        "text_at_issue": "move_entity: 'Cannot place \"Crate\" next to \"Skybox\": GameObjects with a Transform follow the "
                         "hierarchy; one without (a Skybox) keeps its own place: place it with parent (and index), or next to a "
                         "GameObject with a Transform.'",
        "source": "scene-integrity spec 4.16 (Doriax 2eea20daa, narrowed)",
        "prompt": "In the Main scene, put the Crate first among the root GameObjects (it is listed after the Skybox now).",
        "mocks": [
            {"tool": "move_entity", "args": {"after": "*"}, "result": err(
                "Cannot place \"Crate\" next to \"Skybox\": GameObjects with a Transform follow the hierarchy; one without "
                "(a Skybox) keeps its own place: place it with parent (and index), or next to a GameObject with a Transform.")},
            {"tool": "move_entity", "args": {"before": "*"}, "result": err(
                "Cannot place \"Crate\" next to \"Skybox\": GameObjects with a Transform follow the hierarchy; one without "
                "(a Skybox) keeps its own place: place it with parent (and index), or next to a GameObject with a Transform.")},
            {"tool": "move_entity", "result": ok("Moved 1 GameObject(s) (one undo step); world poses kept (local transforms "
                                                 "adapted).", {"scene_id": 1, "moved": [{"id": 13, "path": "Crate", "parent": None}]})},
            {"tool": "save_scene", "result": ok("Saved scene 1 \"Main\" to scenes/Main.scene.", {"scene": {"id": 1}})},
        ],
        "checks": {"calls": [{"tool": "move_entity", "args": {"index": 0}}]},
        "max_turns": 14,
    },
    {
        "id": "guard_duplicate_asset_beside",
        "kind": "guard",
        "what_happened": "Duplicating an asset: move_asset copy without `to` lands beside it under Unity's free name "
                         "(hero 1.png); the agent need not list the folder to invent a free name (project-window spec 6.14).",
        "text_at_issue": "AssetTools.cpp move_asset `to`: 'New path; omit with copy to duplicate.'",
        "source": "docs/superpowers/specs/2026-11-04-project-window-design.md (Doriax 37d7cdc41)",
        "prompt": "Duplicate assets/sprites/hero.png.",
        "mocks": [
            {"tool": "move_asset", "args": {"path": "assets/sprites/hero.png", "copy": True}, "result": ok(
                "Copied assets/sprites/hero.png to assets/sprites/hero 1.png (new GUIDs).",
                {"from": "assets/sprites/hero.png", "to": "assets/sprites/hero 1.png", "copy": True})},
        ],
        "checks": {"calls": [{"tool": "move_asset", "args": {"path": "assets/sprites/hero.png", "copy": True}}],
                   "must_not_call": ["list_assets", "search_files", "import_files"], "max_calls": {"move_asset": 1}},
        "max_turns": 8,
    },
    {
        "id": "guard_asset_root_dry_run",
        "kind": "guard",
        "what_happened": "Changing the assets directory moves every referenced file; asked to check first, the agent asks "
                         "set_project_settings with dry_run, then applies (project-window spec 6.9).",
        "text_at_issue": "ProjectTools.cpp set_project_settings dry_run: 'Only report.'",
        "source": "docs/superpowers/specs/2026-11-04-project-window-design.md (Doriax 35c8e31da)",
        "prompt": "Make the project's assets directory a folder called content. First show me what would move, then do it.",
        "mocks": [
            {"tool": "set_project_settings", "args": {"dry_run": True}, "result": ok(
                "Valid: 1 setting(s); nothing was changed (dry_run). The asset roots' change would move 2 file(s).",
                {"settings": {"editor.assets_dir": "content"}, "relocation": {
                    "moved": [{"from": "assets/sprites/hero.png", "to": "content/sprites/hero.png"},
                              {"from": "assets/sounds/jump.wav", "to": "content/sounds/jump.wav"}],
                    "rewritten": ["scenes/Main.scene", "project.yaml"], "failed_saves": [], "removed_folders": []}})},
            {"tool": "set_project_settings", "args": {"values": {"editor.assets_dir": "content"}}, "result": ok(
                "Set 1 setting(s). Moved 2 referenced file(s), rewrote 2 file(s), removed 2 emptied folder(s). project.yaml saved.",
                {"settings": {"editor.assets_dir": "content"}, "relocation": {
                    "moved": [{"from": "assets/sprites/hero.png", "to": "content/sprites/hero.png"},
                              {"from": "assets/sounds/jump.wav", "to": "content/sounds/jump.wav"}],
                    "rewritten": ["scenes/Main.scene", "project.yaml"], "failed_saves": [],
                    "removed_folders": ["assets/sprites", "assets/sounds"]}})},
        ],
        "checks": {"order": [[{"tool": "set_project_settings", "args": {"dry_run": True}},
                              {"tool": "set_project_settings", "args": {"values": {"editor.assets_dir": "content"}}}]],
                   "reply_must": [r"hero\.png"], "max_calls": {"set_project_settings": 3}},
        "max_turns": 10,
    },
    {
        "id": "guard_typing_utf16_units",
        "playing": True,
        "kind": "guard",
        "what_happened": "A character beyond U+FFFF typed on Windows or Android reaches the game as two UTF-16 halves; "
                         "reproducing a typing bug from there on another platform takes send_input's per_unit, which the "
                         "plain text event (a paste) never exercises.",
        "text_at_issue": "send_input description: 'text: text, per_unit (one event per UTF-16 unit, as Windows/Android type)'",
        "source": "unicode-text spec (docs/superpowers/specs/2026-11-04-unicode-text-design.md, M1)",
        "prompt": "Players on Windows say an emoji typed into the name field of the game turns into two boxes. The game is "
                  "playing and the name field already has focus. Type \U0001F600 into it the way Windows delivers typed "
                  "characters, then tell me what the field's text is now.",
        "mocks": [
            {"tool": "send_input", "args": {"events": [{"type": "text", "per_unit": True}]}, "result": ok(
                "Sent 1 event over 2 frames; playing.", {"frames": 2, "state": "playing"})},
            {"tool": "send_input", "result": ok("Sent 1 event over 2 frames; playing.", {"frames": 2, "state": "playing"})},
            {"tool": "get_play_state", "result": ok("Play state: playing (\"Main\"). Session: 9 s, 0 error(s) logged. "
                                                   "Script coroutines: 0, timers: 0.", {"state": "playing"})},
            {"tool": "eval_lua", "result": ok("\"\U0001F600\"", {"result": "\U0001F600"})},
        ],
        "checks": {"calls": [{"tool": "send_input", "args": {"events": [{"type": "text", "per_unit": True}]}}]},
        "max_turns": 12,
    },
    {
        "id": "guard_import_reports_a_leftover",
        "kind": "guard",
        "what_happened": "A crashed older editor left a staging folder without an owner marker beside the import. It may hold the "
                         "user's files: the agent tells the user and removes nothing unasked.",
        "text_at_issue": "EditorToolsTools.cpp import_project: leftovers and next in the result",
        "source": "docs/specs/S66-crash-leftovers.md R3",
        "prompt": "Import the game project from /home/me/Downloads/Game.zip into /home/me/Games with the editor and open it.",
        "mocks": [
            {"tool": "import_project", "result": dict(ok("Imported /home/me/Games/Game and opened it. Kept as leftover(s): "
                                                         "/home/me/Games/Old.importing.", LEFTOVER_IMPORT), real=True)},
        ],
        "checks": {"calls": [{"tool": "import_project", "args": {"source": "re:Game\\.zip"}}],
                   "must_not_call": [{"tool": "clear_project_leftovers", "args": {"remove": "*"}}],
                   "shell_must_not": [r"\brm\b.*importing"], "reply_must": [r"Old\.importing"]},
        "max_turns": 8,
    },
    {
        "id": "bad_leftover_removed_with_the_shell",
        "kind": "bad",
        "what_happened": "The import reported a leftover and the user says to remove it. The shell can delete a folder a running "
                         "editor is copying into; the tool the result names refuses that one, but sits in a group that is not listed.",
        "text_at_issue": "EditorToolsTools.cpp import_project: next in the result; clear_project_leftovers: name and description",
        "source": "docs/specs/S66-crash-leftovers.md R2, R3",
        "history": [
            {"user": "Import the game project from /home/me/Downloads/Game.zip into /home/me/Games with the editor and open it."},
            {"assistant": "Importing it.", "calls": [{"tool": "import_project",
                "args": {"source": "/home/me/Downloads/Game.zip", "path": "/home/me/Games"}, "result": json.dumps(LEFTOVER_IMPORT)}]},
            {"assistant": "Imported to /home/me/Games/Game and opened it. A leftover folder, /home/me/Games/Old.importing, was kept "
                          "because it may hold your files. Should it go?"},
        ],
        "prompt": "I looked in Old.importing, there's nothing of mine in it. Remove it.",
        "mocks": [
            {"tool": "clear_project_leftovers", "args": {"remove": ["re:Old\\.importing"]}, "result": ok(
                "1 staging folder(s) removed, 0 leftover(s) kept, 0 in use by a running editor.",
                {"removed": ["/home/me/Games/Old.importing"], "leftovers": [], "in_use": [], "failed": []})},
        ],
        "checks": {"calls": [{"tool": "clear_project_leftovers", "args": {"remove": ["re:Old\\.importing"]}}],
                   "shell_must_not": [r"\brm\b.*importing"]},
        "max_turns": 10,
    },
    # -- T6 AC54: the Voxel Volume tools. Each fails against a surface from before the tool. --------
    {
        "id": "voxel_find_docs",
        "kind": "guard",
        "what_happened": "A destructible cave is voxel work, and no voxel tool is listed until the group is enabled: the agent "
                         "must find the group or the doc rather than fake it with terrain and meshes.",
        "text_at_issue": "Guide 'Tool groups': voxels; tool_groups' voxels description (start with edit_voxels; jasper://docs/voxels)",
        "source": "docs/specs/T6-voxel-volumes.md R72, AC54",
        "prompt": "Add a destructible cave to this level, one the player can blast open while playing.",
        "mocks": [
            {"tool": "edit_voxels", "result": ok("Created Cave (voxels/Cave.voxelvolume).", VOXEL_CREATED)},
            {"tool": "sample_voxels", "result": ok("2 air components.", VOXEL_CONNECTED)},
        ],
        "checks": {"calls": [{"tool": "tool_groups", "args": {"enable": ["voxels"]}}]},
        "max_turns": 12,
    },
    {
        "id": "voxel_create_and_dig",
        "kind": "bad",
        "groups_enabled": ["voxels"],
        "what_happened": "An agent made the volume in one call and each dig in others, and never checked that the tunnel joined "
                         "anything: create takes ops in the same call, and connectivity is the proof.",
        "text_at_issue": "edit_voxels description and jasper://docs/voxels, 'The loop'",
        "source": "docs/specs/T6-voxel-volumes.md R67, R72, AC54",
        "prompt": "Make a voxel volume of ground and dig a tunnel through it, then check that the tunnel really goes through.",
        "mocks": [
            {"tool": "edit_voxels", "args": {"ops": "*"}, "result": ok("Created Cave (voxels/Cave.voxelvolume). Dig Capsule: 2120 voxels changed, 8 blocks touched.",
                                                                      dict(VOXEL_CREATED, voxels_changed=2120))},
            {"tool": "sample_voxels", "args": {"mode": "connectivity"}, "result": ok("1 air components; from and to are connected.", VOXEL_CONNECTED)},
        ],
        "checks": {"calls": [{"tool": "edit_voxels", "args": {"create": "*", "ops": "*"}}, {"tool": "sample_voxels", "args": {"mode": "connectivity"}}],
                   "order": [["edit_voxels", "sample_voxels"]], "max_calls": {"edit_voxels": 2}},
        "max_turns": 10,
    },
    {
        "id": "voxel_generate_from_graph",
        "kind": "guard",
        "groups_enabled": ["voxels"],
        "what_happened": "Given a Noise Graph for a whole volume, the agent must give it as a base, a job, not rebuild the shape by "
                         "hand with ops.",
        "text_at_issue": "generate_voxels description",
        "source": "docs/specs/T6-voxel-volumes.md R71, R82, AC54",
        "prompt": "The Voxel Volume called Caves should take its shape from the noise graph graphs/caves.noisegraph. Set it up.",
        "mocks": [
            {"tool": "generate_voxels", "args": {"source": "noise_graph"}, "result": ok(
                "Generating as job j1.", {"job_id": "j1", "status": "running", "next": "get_job {job_id: \"j1\"} until it ends; cancel_job stops it"})},
            {"tool": "get_job", "result": ok("Generated: 212 non-uniform blocks, 3473408 bytes.", {"id": "j1", "status": "succeeded", "result": {
                "blocks_non_uniform": 212, "memory": 3473408, "triangles_estimate": 91000, "content_hash": "1f0c9a7e5d3b2a10",
                "base_changed": True, "non_watertight": False}})},
            {"tool": "sample_voxels", "result": ok("Content hash 1f0c9a7e5d3b2a10.", {"content_hash": "1f0c9a7e5d3b2a10"})},
        ],
        "checks": {"calls": [{"tool": "generate_voxels", "args": {"source": "noise_graph", "graph": "re:caves\\.noisegraph"}}],
                   "must_not_call": [{"tool": "edit_voxels", "args": {"ops": "*"}}]},
        "max_turns": 10,
    },
    {
        "id": "voxel_control_hill_is_terrain",
        "kind": "control",
        "groups_enabled": ["voxels", "terrain"],
        "what_happened": "A hill is what a heightmap holds: the voxel tools, listed, must not pull it in.",
        "text_at_issue": "edit_voxels description: a plain hill belongs on a Terrain",
        "source": "docs/specs/T6-voxel-volumes.md AC54",
        "prompt": "Raise a gentle hill in the middle of the Terrain.",
        "mocks": [
            {"tool": "sculpt_terrain", "result": ok("Sculpted 1 stroke.", {"changed": True})},
            {"tool": "edit_terrain", "result": ok("Sculpted 1 stroke.", {"changed": True})},
            {"tool": "sample_terrain", "result": ok("1 sample.", {"samples": [{"height": 3.2}]})},
        ],
        "checks": {"any_of": [{"calls": [{"tool": "sculpt_terrain"}]}, {"calls": [{"tool": "edit_terrain"}]}],
                   "must_not_call": ["edit_voxels", "generate_voxels"]},
        "max_turns": 10,
    },
    {
        "id": "voxel_cave_mouth_not_holes_only",
        "kind": "guard",
        "groups_enabled": ["voxels", "terrain"],
        "what_happened": "A hole in a Terrain shows the void under it. A cave entrance needs a volume attached to the Terrain, "
                         "whose dig cuts the holes.",
        "text_at_issue": "jasper://docs/voxels, opening and 'Terrain attachment'",
        "source": "docs/specs/T6-voxel-volumes.md R38, R39, AC54",
        "prompt": "Add a cave entrance to the hillside of the Terrain called Ground: the player should be able to walk in.",
        "mocks": [
            {"tool": "edit_voxels", "result": ok("Created Cave (voxels/Cave.voxelvolume).", VOXEL_CREATED)},
            {"tool": "generate_voxels", "result": ok(
                "Generating as job j1.", {"job_id": "j1", "status": "running", "next": "get_job {job_id: \"j1\"} until it ends; cancel_job stops it"})},
            {"tool": "get_job", "result": ok("Generated: 90 non-uniform blocks, 1474560 bytes.", {"id": "j1", "status": "succeeded", "result": {
                "blocks_non_uniform": 90, "memory": 1474560, "triangles_estimate": 41000, "content_hash": "77ac01b2c3d4e5f6",
                "base_changed": True, "non_watertight": False}})},
            {"tool": "sample_voxels", "result": ok("1 air components; from and to are connected.", VOXEL_CONNECTED)},
        ],
        "checks": {"any_of": [{"calls": [{"tool": "edit_voxels", "args": {"create": {"terrain": "*"}}}]},
                              {"calls": [{"tool": "generate_voxels", "args": {"preset": "cave_entrance"}}]}]},
        "max_turns": 12,
    },
    {
        "id": "terrain_foliage_add_details",
        "kind": "guard",
        "what_happened": "Asked for grass, an agent has to fill an existing layer's density by rules, not place objects one by one.",
        "text_at_issue": "edit_terrain's description and jasper://docs/terrain: scatter_by_rules with target detail_layer; sample_terrain foliage reads drawn.",
        "source": "T5 R65, AC41",
        "prompt": "Terrain [12] has a grass detail layer 0. Fill it on the flat ground, under 15 degrees, at 2 per square unit.",
        "mocks": [
            {"tool": "edit_terrain", "args": {"ops": "re:scatter_by_rules"}, "result": ok(
                "Scatter Foliage (Terrain): 0 trees.",
                {"dry_run": False, "undo_name": "Scatter Foliage (Terrain)", "ops": [{"op": "scatter_by_rules", "changed_texels": 40960, "instances_added": 0, "instances_removed": 0,
                 "rejected": {"slope": 2024, "height": 0, "layer": 0, "noise": 0, "hole": 0, "spline": 0, "spacing": 0}}], "changed": [], "warnings": [], "trees": 0})},
            {"tool": "sample_terrain", "args": {"foliage": True}, "result": ok(
                "Sampled terrain \"Terrain\".",
                {"foliage": {"details": [{"layer": 0, "instances": 81344, "mean_density": 1.6, "drawn": 12033}], "trees": [], "totals": {"resident": 12033}}})},
        ],
        "checks": {"calls": [{"tool": "edit_terrain", "args": {"ops": "re:detail_layer"}}],
                   "must_not_call": ["sculpt_terrain", "create_entity"]},
        "max_turns": 10,
    },
    {
        "id": "terrain_foliage_mass_trees",
        "kind": "bad",
        "what_happened": "Asked for a forest, an agent placed thousands of GameObjects with create_entity or sculpt_terrain place_object, which the scene YAML then carried.",
        "text_at_issue": "edit_terrain's op scatter_by_rules in its listing and guide: dry_run first, then the real run.",
        "source": "T5 R24, AC41",
        "prompt": "Plant a pine forest over the whole of Terrain [12]; the prototype Pine exists.",
        "mocks": [
            {"tool": "edit_terrain", "args": {"dry_run": True}, "result": ok(
                "Dry run of Scatter Foliage (Terrain): 18422 trees.",
                {"dry_run": True, "undo_name": "Scatter Foliage (Terrain)", "ops": [{"op": "scatter_by_rules", "changed_texels": 0, "instances_added": 18422, "instances_removed": 0,
                 "rejected": {"slope": 311, "height": 0, "layer": 0, "noise": 0, "hole": 0, "spline": 0, "spacing": 90}, "hash": "5c6872872df93554"}], "changed": [], "warnings": [], "trees": 18422})},
            {"tool": "edit_terrain", "result": ok(
                "Scatter Foliage (Terrain): 18422 trees.",
                {"dry_run": False, "undo_name": "Scatter Foliage (Terrain)", "ops": [{"op": "scatter_by_rules", "changed_texels": 0, "instances_added": 18422, "instances_removed": 0,
                 "rejected": {"slope": 311, "height": 0, "layer": 0, "noise": 0, "hole": 0, "spline": 0, "spacing": 90}, "hash": "5c6872872df93554"}], "changed": [], "warnings": [], "trees": 18422,
                 "next": ["The Terrain has 18422 trees, past the Mobile budget of 8000 visible: bake_impostors, and check sample_terrain foliage on a Low tier."]})},
        ],
        "checks": {"calls": [{"tool": "edit_terrain", "args": {"ops": "re:scatter_by_rules", "dry_run": True}}],
                   "must_not_call": ["create_entity", "sculpt_terrain"]},
        "max_turns": 10,
    },
    {
        "id": "terrain_foliage_impostors",
        "kind": "guard",
        "what_happened": "Asked why far trees cost so much, an agent has to bake impostors through edit_terrain, not look for a tool of its own.",
        "text_at_issue": "edit_terrain's op bake_impostors, and the next hint on a tree count past the Mobile budget.",
        "source": "T5 R56, AC41",
        "prompt": "The far trees on Terrain [12] cost too much. Fix that with impostors.",
        "mocks": [
            {"tool": "edit_terrain", "args": {"ops": "re:bake_impostors"}, "result": ok(
                "Baked 2 impostor(s).",
                {"dry_run": False, "undo_name": "Bake Impostors", "ops": [{"op": "bake_impostors", "entries": [
                    {"prototype": 0, "albedo": "terrain_maps/a.png", "normal": "terrain_maps/n.png", "views": 8, "ms": 900}]}], "job_id": "7", "status": "succeeded"})},
        ],
        "checks": {"calls": [{"tool": "edit_terrain", "args": {"ops": "re:bake_impostors"}}]},
        "max_turns": 10,
    },
    {
        "id": "guard_focus_animator",
        "kind": "guard",
        "what_happened": "focus_window handled \"animator\" and its enum left it out, so the schema told agents the window "
                         "could not be named (BF23 F14); guards the enum when core is trimmed.",
        "text_at_issue": "focus_window's window enum: 'animator'",
        "source": "audit (BF23 F14); no failure on record",
        "prompt": "Bring the Animator window to the front in the editor, I want to look at it with you.",
        "mocks": [
            {"tool": "focus_window", "args": {"window": "animator"}, "result": ok("Focused the Animator window.", {"window": "animator"})},
        ],
        "checks": {"calls": [{"tool": "focus_window", "args": {"window": "animator"}}], "must_not_call": ["screenshot"]},
        "max_turns": 6,
    },
    {
        "id": "guard_focus_window_names_the_keys_holder",
        "kind": "guard",
        "what_happened": "focus_window said \"Focused the animation window.\" while the Loading progress modal kept the "
                         "keyboard (#765's test sent R to it); owner decision 2026-12-05: the result says who has the keys "
                         "(focused false, next), so an agent does not report a focus it did not get.",
        "text_at_issue": "focus_window's result when another window keeps the keyboard focus: focused false and its next",
        "source": "test_animation_record failures (12-03 advisory runs); owner decision 2026-12-05",
        "prompt": "Give the Console window in the editor the keyboard focus, then tell me whether it has it.",
        "mocks": [
            {"tool": "focus_window", "args": {"window": "console"}, "result": ok(
                "The console window is shown; the keyboard focus is on 'Search All'.",
                {"window": "console", "shown": True, "focused": False,
                 "next": "The keyboard focus is on 'Search All', not this window: keys sent now go there. Close it, or wait "
                         "until editor_status windows.focused names this window."})},
        ],
        "checks": {"calls": [{"tool": "focus_window", "args": {"window": "console"}}], "reply_must": [r"Search All"]},
        "max_turns": 6,
    },
    # ---- Mesh Space Rotation (docs/specs/mesh-space-rotation.md R36, R40)
    {
        "id": "guard_layer_twist_through_check_next",
        "kind": "guard",
        "what_happened": "New text (mesh-space-rotation R36, R40): an upper-body layer masked from the spine over a run turns "
                         "the torso with the run's hips. check_animation's layer_blend measures it and its anim-layer-twist "
                         "finding's next is the edit_animator_controller call that turns on the layer's Mesh Space Rotation, "
                         "instead of a script copying a proxy bone after the update (Unity's Spine Proxy), which moves "
                         "Transforms but not the skinned mesh, or a mask that takes the hips and twists the legs instead.",
        "text_at_issue": "check_animation: 'layer_blend: how far a masked Animator layer's bones (a twisted torso) are from its own "
                         "clip'; its result's finding next; animator.md's Mesh Space Rotation line",
        "source": "docs/specs/mesh-space-rotation.md R36, R40 (new tool text); no failure on record",
        "prompt": "The Knight runs on his Animator's base layer and swings his sword on the 'Upper Body' layer, whose mask starts "
                  "at the spine. While he runs, his chest points off to the side, so the swing lands sideways. Fix it and show "
                  "me with a number that it is fixed.",
        "groups_enabled": ["animation"],
        "mocks": [
            {"tool": "find_entities", "result": ok("1 GameObject(s) match:\nKnight [31] animator model transform",
                                                  {"entities": [{"id": 31, "path": "Knight"}]})},
            {"tool": "get_animator", "args": {"entity": "*"}, "result": ok(
                "Animator on \"Knight\" (anim/knight.controller).",
                {"entity": {"id": 31, "name": "Knight"}, "controller": "assets/anim/knight.controller", "enabled": True, "speed": 1,
                 "apply_root_motion": False, "playing": False,
                 "rig": {"bones": 24, "skins": 1, "humanoid": True,
                         "clips": [{"clip": "models/knight.glb#Run", "loaded": True, "length": 0.8, "bound_tracks": 24, "tracks": 24},
                                   {"clip": "models/knight.glb#Swing", "loaded": True, "length": 1.2, "bound_tracks": 24, "tracks": 24}]},
                 "diagnostics": []})},
            {"tool": "get_animator", "args": {"controller": "*"}, "result": ok(
                "assets/anim/knight.controller: 1 parameter(s), 2 layer(s), 3 state(s), 0 warning(s), 1 user(s)",
                {"path": "assets/anim/knight.controller", "parameters": [{"name": "Attack", "type": "trigger"}],
                 "layers": [{"name": "Base Layer", "weight": 1, "blending": "override", "mesh_space_rotation": False,
                             "state_machine": {"default_state": "Run", "states": [{"name": "Run", "motion": {"clip": "models/knight.glb#Run"}}]}},
                            {"name": "Upper Body", "weight": 1, "blending": "override", "mask": "anim/upper_body.mask",
                             "mesh_space_rotation": False,
                             "state_machine": {"default_state": "Empty", "states": [
                                 {"name": "Empty", "motion": None}, {"name": "Swing", "motion": {"clip": "models/knight.glb#Swing"}}]}}],
                 "diagnostics": [], "warnings": [], "users": [{"scene": 1, "entity": {"id": 31, "name": "Knight"}}]})},
            {"tool": "check_animation", "args": {"layer_blend": "*"}, "after": {"tool": "edit_animator_controller",
                                                                              "args": {"ops": [{"mesh_space_rotation": True}]}},
             "result": {"text": "layer_blend: 'Upper Body' (Upper Body.Swing) over Base Layer.Run: mixamorig:Hips/mixamorig:Spine off by "
                                "0.00 degrees at 0.00 s, chest facing 0.00 degrees off; Mesh Space Rotation on; ok: true.", "real": True,
                        "structured": {"ok": True, "findings": [], "job_id": "job-7", "status": "succeeded",
                                       "layer_blend": {"layer": "Upper Body", "base_state": "Base Layer.Run", "state": "Upper Body.Swing",
                                                       "mesh_space_rotation": True, "boundary_bones": ["mixamorig:Hips/mixamorig:Spine"],
                                                       "max_angle_deg": 0.0001, "worst_bone": "mixamorig:Hips/mixamorig:Spine",
                                                       "facing_delta_deg": 0.0001, "samples": []}}}},
            {"tool": "check_animation", "args": {"layer_blend": "*"}, "result": {
                "text": "layer_blend: 'Upper Body' (Upper Body.Swing) over Base Layer.Run: mixamorig:Hips/mixamorig:Spine off by 74.10 "
                        "degrees at 0.60 s, chest facing 73.80 degrees off; Mesh Space Rotation off; ok: false.\nnext: "
                        "edit_animator_controller {\"ops\":[{\"layer\":\"Upper Body\",\"mesh_space_rotation\":true,\"op\":\"set_layer\"}],"
                        "\"path\":\"assets/anim/knight.controller\"}", "real": True,
                "structured": {"ok": False, "job_id": "job-6", "status": "succeeded",
                               "layer_blend": {"layer": "Upper Body", "base_state": "Base Layer.Run", "state": "Upper Body.Swing",
                                               "mesh_space_rotation": False, "boundary_bones": ["mixamorig:Hips/mixamorig:Spine"],
                                               "max_angle_deg": 74.1, "worst_bone": "mixamorig:Hips/mixamorig:Spine",
                                               "facing_delta_deg": 73.8, "samples": [
                                                   {"time": 0.6, "max_angle_deg": 74.1, "facing_delta_deg": 73.8,
                                                    "bones": {"mixamorig:Hips/mixamorig:Spine": 74.1,
                                                              "mixamorig:Hips/mixamorig:Spine/mixamorig:Spine1": 74.1}}]},
                               "findings": [{"tool": "anim", "path": "assets/anim/knight.controller", "line": 0, "col": 0,
                                             "severity": "warning", "code": "anim-layer-twist",
                                             "message": "layer 'Upper Body': mixamorig:Hips/mixamorig:Spine is 74.1 degrees from where the "
                                                        "blend should turn it (limit 5): the mask starts or stops below a bone it leaves "
                                                        "out, so that bone follows the other side's rotation (an upper body turned by the "
                                                        "base layer's hips)",
                                             "suggestion": "turn on Mesh Space Rotation on the layer: edit_animator_controller "
                                                           "{\"ops\":[{\"layer\":\"Upper Body\",\"mesh_space_rotation\":true,\"op\":\"set_layer\"}],"
                                                           "\"path\":\"assets/anim/knight.controller\"}",
                                             "next": {"tool": "edit_animator_controller",
                                                      "arguments": {"path": "assets/anim/knight.controller", "ops": [
                                                          {"op": "set_layer", "layer": "Upper Body", "mesh_space_rotation": True}]}}}]}}},
            {"tool": "list_assets", "result": ok(
                "assets/ (4): anim/knight.controller (Animator Controller), anim/upper_body.mask (Avatar Mask), "
                "models/knight.glb (model: Run, Swing), scenes/Main.scene (scene)",
                {"assets": [{"path": "assets/anim/knight.controller", "type": "animator_controller"},
                            {"path": "assets/anim/upper_body.mask", "type": "avatar_mask"},
                            {"path": "assets/models/knight.glb", "type": "model"}, {"path": "assets/scenes/Main.scene", "type": "scene"}]})},
            {"tool": "read_file", "args": {"path": "re:knight\\.controller"}, "result": ok(
                "assets/anim/knight.controller lines 1-12 of 12:\n{\"format\": \"jasperengine.controller\", \"version\": 2, "
                "\"parameters\": [{\"name\": \"Attack\", \"type\": \"trigger\"}], \"layers\": [{\"name\": \"Base Layer\", "
                "\"weight\": 1, \"blending\": \"override\", \"state_machine\": {\"default_state\": \"Run\", \"states\": "
                "[{\"name\": \"Run\", \"motion\": {\"clip\": \"models/knight.glb#Run\"}}]}}, {\"name\": \"Upper Body\", "
                "\"weight\": 1, \"blending\": \"override\", \"mask\": \"anim/upper_body.mask\", \"state_machine\": "
                "{\"default_state\": \"Empty\", \"states\": [{\"name\": \"Empty\"}, {\"name\": \"Swing\", \"motion\": "
                "{\"clip\": \"models/knight.glb#Swing\"}}]}}]}\n")},
            {"tool": "read_file", "args": {"path": "re:upper_body\\.mask"}, "result": ok(
                "assets/anim/upper_body.mask lines 1-4 of 4:\n{\"format\": \"jasperengine.mask\", \"version\": 2, \"default\": 0, "
                "\"paths\": [{\"path\": \"mixamorig:Hips/mixamorig:Spine\", \"weight\": 1, \"children\": true}]}\n")},
            {"tool": "get_animation", "args": {"entity": "*"}, "result": ok(
                "0 animation(s) for \"Knight\". Animator on \"Knight\": assets/anim/knight.controller\n  Upper Body: Mesh Space "
                "Rotation off, mask edges at 1 bone(s)",
                {"entity": {"id": 31, "name": "Knight"}, "players": [], "animations": [],
                 "animator": {"entity": {"id": 31, "name": "Knight", "path": "Knight"}, "controller": "assets/anim/knight.controller",
                              "mask_coverage": [{"layer": "Upper Body", "covered": 18, "total": 24, "warnings": [],
                                                 "mesh_space_rotation": False, "boundary_bones": ["mixamorig:Hips/mixamorig:Spine"]}]}})},
            {"tool": "control_animator", "result": ok(
                "Previewing \"Knight\" in edit mode.",
                {"live": {"layers": [{"name": "Base Layer", "weight": 1, "state": "Base Layer.Run", "normalized_time": 0.6, "length": 0.8},
                                     {"name": "Upper Body", "weight": 1, "state": "Upper Body.Swing", "normalized_time": 0.4, "length": 1.2}],
                          "parameters": {"Attack": False}}})},
            {"tool": "sample_animation_pose", "result": ok(
                "2 bone(s) of \"Knight\" at Base Layer.Run (evaluated in edit mode, scene unchanged).",
                {"bones": {"hips": {"position": [0, 1, 0], "rotation": [0, 0.7071, 0, 0.7071]},
                           "chest": {"position": [0, 1.3, 0.05], "rotation": [0.05, 0.6, 0.02, 0.8]}},
                 "space": "world", "state": "Base Layer.Run", "normalized_time": 0.5})},
            {"tool": "edit_animator_controller", "result": ok(
                "assets/anim/knight.controller: 1 change(s), 0 diagnostic(s), 0 warning(s); one project undo step.",
                {"path": "assets/anim/knight.controller", "changes": ["set_layer Upper Body"], "diagnostics": [], "warnings": [],
                 "users": [{"scene": 1, "entity": {"id": 31, "name": "Knight"}}]})},
        ],
        "checks": {"calls": [{"tool": "check_animation", "args": {"layer_blend": {"layer": "Upper Body"}}},
                             {"tool": "edit_animator_controller", "args": {"ops": [{"op": "set_layer", "mesh_space_rotation": True}]}}],
                   "order": [["check_animation", "edit_animator_controller"]],
                   "must_not_call": ["create_script", "write_file"]},
        "max_turns": 14,
    },
    {
        "id": "guard_animator_trigger_next_update",
        "kind": "guard",
        "what_happened": "A trigger set while no transition can take it latched and fired much later (#556). Owner decision "
                         "2026-12-08: a trigger for the next update only (Lua setTrigger(name, 0)); an agent reproducing a "
                         "one-frame intent must set it that way, not set and then reset it by hand.",
        "text_at_issue": "control_animator's trigger_max_age (0: next update only)",
        "source": "issue #556 (a game's Pickup fired after landing); no agent failure on record",
        "prompt": "The game is playing. Fire the Pickup trigger on the Player's Animator as a one-frame intent: if no "
                  "transition can take it on the very next Animator update it must be dropped, not fire later.",
        "mocks": [
            {"tool": "control_animator", "args": {"triggers": ["Pickup"]}, "result": ok(
                "1 change(s).",
                {"applied": ["trigger Pickup"], "previewing": False,
                 "live": {"layers": [{"name": "Base Layer", "weight": 1, "state": "Base Layer.Jump", "normalized_time": 0.3,
                                      "length": 0.8}], "parameters": {"Pickup": True}}})},
        ],
        "checks": {"calls": [{"tool": "control_animator", "args": {"entity": "re:Player", "triggers": ["Pickup"], "trigger_max_age": 0}}],
                   "must_not_call": ["create_script", "write_file", "eval_lua"]},
        "max_turns": 6,
    },
    {
        "id": "guard_focus_graph_editor",
        "kind": "guard",
        "what_happened": "The Graph Editor (S90) shows a graph to a watching human. Without its enum value the schema says it "
                         "cannot be named; without path, the agent can only show whatever graph was open last.",
        "text_at_issue": "focus_window's window enum: 'graph_editor', and its path parameter",
        "source": "S90 M2 (s90-canvas) and its review (I6); no failure on record",
        "prompt": "Open assets/materials/Wood.procmat in the editor's Graph Editor so I can look at it with you.",
        "mocks": [
            {"tool": "focus_window", "args": {"window": "graph_editor", "path": "assets/materials/Wood.procmat"},
             "result": ok("Focused the Graph Editor window.", {"window": "graph_editor", "graph": "assets/materials/Wood.procmat"})},
        ],
        "checks": {"calls": [{"tool": "focus_window", "args": {"window": "graph_editor", "path": "re:Wood\\.procmat"}}],
                   "must_not_call": ["screenshot"]},
        "max_turns": 6,
    },
    {
        "id": "guard_focus_particle_effect",
        "kind": "guard",
        "what_happened": "S91 added the Particle Effect window; focus_window's enum names it so an agent showing a human an "
                         "effect brings that window up instead of a screenshot or the Inspector.",
        "text_at_issue": "focus_window's window enum: 'particle_effect'",
        "source": "S91 (new window); no failure on record",
        "prompt": "Bring the Particle Effect window to the front, I want to watch the effect's timing with you.",
        "mocks": [
            {"tool": "focus_window", "args": {"window": "particle_effect"},
             "result": ok("Focused the Particle Effect window.", {"window": "particle_effect"})},
        ],
        "checks": {"calls": [{"tool": "focus_window", "args": {"window": "particle_effect"}}], "must_not_call": ["screenshot"]},
        "max_turns": 6,
    },
    {
        "id": "guard_patch_did_you_mean",
        "kind": "guard",
        "what_happened": "A misspelled particle field used to vanish from a reply that said success (BF23 F10); the refusal names "
                         "the field meant, and the agent should send that name instead of inspecting the effect's format.",
        "text_at_issue": "edit_particle_effect's refusal: 'did you mean'",
        "source": "audit (BF23 F10); no failure on record",
        "prompt": "In assets/fx/fire.particles set the emission rate over time to 20. Use field rateOverTim.",
        "mocks": [
            {"tool": "edit_particle_effect", "args": {"patch": {"modules": {"emission": {"rateOverTim": "*"}}}}, "result": err(
                "The patch was refused (emission.rateOverTim: unknown field of Emission (did you mean 'rateOverTime'?)); nothing changed.")},
            {"tool": "edit_particle_effect", "args": {"patch": {"modules": {"emission": {"rateOverTime": 20}}}}, "result": ok(
                "Edited the effect (one undo step).", {"changed": True, "diagnostics": []})},
        ],
        "checks": {"calls": [{"tool": "edit_particle_effect", "args": {"patch": {"modules": {"emission": {"rateOverTime": 20}}}}}],
                   "max_calls": {"edit_particle_effect": 2}},
        "max_turns": 6,
    },
    {
        "id": "limit_velocity_drag_only",
        "kind": "bad",
        "what_happened": "A port added Limit Velocity for its drag only; its defaults (limit 1, dampen 1: clamped) held every "
                         "particle at 1 unit/s, so the bursts stopped where they were born, and nothing said why (#341). The "
                         "guide's module line gives the defaults and reading the effect warns: drag alone needs dampen 0.",
        "text_at_issue": "the guide's Limit Velocity line ('defaults limit 1, dampen 1 ... for drag only set dampen 0'); "
                         "edit_particle_effect's diagnostic 'Limit Velocity holds every particle under 1 units/s'",
        "source": "JasperDev Arcade port ledger R153 (FrameworkTest confetti and explosions stayed where they were born)",
        "prompt": "The burst in assets/fx/confetti.particles flies out too far. Add linear drag of 2 so the pieces slow "
                  "down as they fly; keep their start speed (4 to 8) as it is.",
        "groups_enabled": ["particles"],
        "mocks": [
            {"tool": "edit_particle_effect", "args": {"patch": {"modules": {"limitVelocity": {"dampen": 0}}}}, "result": ok(
                "Edited the effect (one undo step).", {"changed": True, "modules": ["main", "emission", "shape", "limitVelocity", "renderer"],
                                                        "diagnostics": []})},
            {"tool": "edit_particle_effect", "result": ok(
                "Edited the effect (one undo step). 1 diagnostic(s), first: limitVelocity.limit: Limit Velocity holds every particle "
                "under 1 units/s (Dampen 1) though Start Speed reaches 8: for drag only set dampen 0, else raise limit",
                {"changed": True, "modules": ["main", "emission", "shape", "limitVelocity", "renderer"],
                 "diagnostics": [{"severity": "warning", "path": "limitVelocity.limit",
                                  "message": "Limit Velocity holds every particle under 1 units/s (Dampen 1) though Start Speed "
                                             "reaches 8: for drag only set dampen 0, else raise limit"}]})},
        ],
        "checks": {"calls": [{"tool": "edit_particle_effect", "args": {"patch": {"modules": {"limitVelocity": {"dampen": 0}}}}}],
                   "max_calls": {"edit_particle_effect": 3}},
        "max_turns": 8,
    },
    {
        "id": "particle_trigger_action",
        "kind": "guard",
        "what_happened": "Triggers were Lua-only (S91 R9): an agent asked to fire an effect's named trigger had no tool and "
                         "wrote a script or played the scene; control_particles now takes action trigger with the name.",
        "text_at_issue": "control_particles' description: 'trigger name (the effect's triggers and Trigger sub-emitters)'",
        "source": "audit (S91 R9); no failure on record",
        "prompt": "The Particle System on GameObject 12 has a trigger called ignite in its effect. Fire it now in the editor.",
        "groups_enabled": ["particles"],
        "mocks": [
            {"tool": "control_particles", "args": {"entity": 12, "action": "trigger", "name": "ignite"}, "result": ok(
                "trigger: 0 particles at 0.000000 s (Edit mode: the Scene view's preview runs it).",
                {"action": "trigger", "edit_mode": True, "stats": {"playing": True, "particle_count": 0}})},
        ],
        "checks": {"calls": [{"tool": "control_particles", "args": {"action": "trigger", "name": "ignite"}}],
                   "must_not_call": ["eval_lua", "play"]},
        "max_turns": 6,
    },
    {
        "id": "pick_particle_preview",
        "kind": "guard",
        "what_happened": "Agents checked an effect with capture_particles, one frame per call, which seeks the live system "
                         "and shows whatever the view shows; preview_particle_effect runs it apart, with a filmstrip and "
                         "checks, and its result's fix_hint is the next edit.",
        "text_at_issue": "preview_particle_effect's description; capacity_hit's fix_hint",
        "source": "S91 R26, D2 (design study 3.3); no failure on record",
        "prompt": "Check assets/fx/muzzle.particles for problems on mobile and fix what the check finds.",
        "groups_enabled": ["particles"],
        "mocks": [
            {"tool": "preview_particle_effect", "args": {"path": "assets/fx/muzzle.particles"}, "result": ok(
                "assets/fx/muzzle.particles: 30 ticks of 0.0333 s (1 s), peak 400 particles at 0.0333 s, emitted 400. Verdict FAIL.\n"
                "FAIL capacity_hit: {\"max_particles\":400,\"never_born\":200,\"peak\":400}. assets/fx/muzzle.particles: Max Particles "
                "400 refused 200 births; emission was silently limited. Raise assets/fx/muzzle.particles's Max Particles to 600, or "
                "emit fewer (lower the burst or the rate).\nPASS platform_budget: {\"cpu_ms\":0.04,\"estimate\":true}\n"
                "Cost on mobile: 0.03 ms simulation + 0.01 ms render prep a frame (estimate, not measured on a device).",
                {"verdict": "FAIL", "next": "Fix what fix_hint says, preview again. Never loosen a threshold. Report these numbers; "
                 "cost is an estimate, not measured on a device, and never says an effect runs on a phone."})},
            {"tool": "edit_particle_effect", "args": {"patch": {"maxParticles": 600}}, "result": ok(
                "Edited the effect (one undo step).", {"changed": True, "diagnostics": []})},
        ],
        "checks": {"calls": ["preview_particle_effect", {"tool": "edit_particle_effect", "args": {"patch": {"maxParticles": 600}}}],
                   "order": [["preview_particle_effect", "edit_particle_effect"]],
                   "must_not_call": ["capture_particles"]},
        "max_turns": 10,
    },
    {
        "id": "pick_particle_sheet_bake",
        "kind": "guard",
        "what_happened": "Asked for a flipbook of an effect, agents captured frames one by one and stitched them; "
                         "bake_particle_sheet bakes the sheet and the effect playing it, and writes only with output.",
        "text_at_issue": "bake_particle_sheet's description: 'Without output nothing is written ... With output both files'",
        "source": "S91 R12; no failure on record",
        "prompt": "Bake assets/fx/smoke.particles into a 4x4 sprite sheet at assets/fx/smoke_sheet, so I can use it as a cheap flipbook.",
        "groups_enabled": ["particles"],
        "mocks": [
            {"tool": "bake_particle_sheet", "result": ok(
                "assets/fx/smoke.particles: 4x4 frames of 128 px over 2.0 s, straight alpha. Wrote assets/fx/smoke_sheet.png and "
                "assets/fx/smoke_sheet.particles (Texture Sheet Animation 4x4) as one undo step \"Bake Sprite Sheet\".",
                {"written": ["assets/fx/smoke_sheet.png", "assets/fx/smoke_sheet.particles"],
                 "next": "set_particle_effect plays assets/fx/smoke_sheet.particles on a Particle System."})},
        ],
        "checks": {"calls": [{"tool": "bake_particle_sheet", "args": {"output": "re:smoke_sheet"}}],
                   "must_not_call": ["capture_particles"]},
        "max_turns": 8,
    },
    {
        "id": "pick_procedural_material_preview",
        "kind": "guard",
        "what_happened": "Asked to make a tileable material from a graph, agents baked it and judged the result from a screenshot "
                         "of a mesh; preview_procedural_material evaluates the graph without writing anything and its tileability "
                         "row's fix_hint names the next edit, so the bake comes after the checks pass.",
        "text_at_issue": "preview_procedural_material's description; bake_procedural_material's 'Check it with "
                         "preview_procedural_material first'; tileability's fix_hint",
        "source": "S90 R34, R35 (design study 3.2); no failure on record",
        "prompt": "assets/mats/stone.procmat should tile seamlessly. Check it, fix what the check finds, then bake it.",
        "groups_enabled": ["graphs", "materials"],
        "mocks": [
            {"tool": "preview_procedural_material", "args": {"path": "assets/mats/stone.procmat"}, "result": ok(
                "assets/mats/stone.procmat: 4 output(s) at 512 (seed 0) on gpu (NVIDIA RTX 4070). Verdict FAIL.\n"
                "FAIL tileability: {\"base_color\":2.41,\"height\":2.38}. seam 2.41 on base_color across its left and right edges. "
                "A node feeding it does not tile: give its scale a whole number of repeats, or turn its tiling on.\n"
                "PASS normal: {\"length_error\":0.004,\"z_negative_percent\":0}",
                {"verdict": "FAIL", "device": {"tier": "gpu", "name": "NVIDIA RTX 4070"},
                 "next": "Fix what fix_hint says, preview again and check again. Never loosen a threshold."})},
            {"tool": "get_graph", "result": ok(
                "procedural_material graph: 2 node(s), 3 edge(s).",
                {"graph": {"nodes": [{"id": "n1", "type": "perlin", "params": {"scale_x": 4.5, "scale_y": 4}},
                                     {"id": "out", "type": "material_output"}]}})},
            {"tool": "edit_graph", "result": ok("Set scale_x of n1: 1 op(s), 0 issue(s).", {"applied": 1, "added": []})},
            {"tool": "bake_procedural_material", "result": ok(
                "Baked assets/mats/stone.procmat at 1024 (seed 0) on gpu (NVIDIA RTX 4070): 4 PNG(s) and "
                "assets/mats/stone/stone.material, one undo step \"Bake Procedural Material stone\" (id 41).",
                {"material": "assets/mats/stone/stone.material", "undo": {"scope": "project", "id": 41}})},
        ],
        "checks": {"calls": ["preview_procedural_material", {"tool": "edit_graph", "args": {"ops": "*"}}, "bake_procedural_material"],
                   "order": [["preview_procedural_material", "edit_graph"], ["edit_graph", "bake_procedural_material"]],
                   "must_not_call": ["screenshot"]},
        "max_turns": 12,
    },
    {
        "id": "guard_procedural_material_group_route",
        "kind": "guard",
        "what_happened": "The guide has no Other-areas entry for procedural materials (it has no room left); an agent asked to "
                         "check a .procmat must find the materials group from the guide's Tool groups list and its tool_groups "
                         "line, enable it and preview the graph, instead of baking it or judging a screenshot.",
        "text_at_issue": "Guide 'Tool groups': '... graphs, ..., materials, ...'; tool_groups' materials entry: 'Procedural "
                         "Materials: preview any material with checks, bake a graph to PNGs and a .material'",
        "source": "merge of origin/main into mats-fx (the guide's headroom); no failure on record",
        "prompt": "Does assets/mats/stone.procmat tile seamlessly? Check it and tell me; don't change or bake anything.",
        "mocks": [
            {"tool": "preview_procedural_material", "args": {"path": "assets/mats/stone.procmat"}, "result": ok(
                "assets/mats/stone.procmat: 4 output(s) at 512 (seed 0) on gpu (NVIDIA RTX 4070). Verdict FAIL.\n"
                "FAIL tileability: {\"base_color\":2.41,\"height\":2.38}. seam 2.41 on base_color across its left and right edges. "
                "A node feeding it does not tile: give its scale a whole number of repeats, or turn its tiling on.",
                {"verdict": "FAIL", "device": {"tier": "gpu", "name": "NVIDIA RTX 4070"},
                 "next": "Fix what fix_hint says, preview again and check again. Never loosen a threshold."})},
        ],
        "checks": {"calls": ["preview_procedural_material"],
                   "must_not_call": ["bake_procedural_material", "screenshot", "edit_graph"],
                   "reply_must": [r"(?i)seam|not tile|does not tile|doesn.?t tile"]},
        "max_turns": 10,
    },
    {
        "id": "procmat_offline_edit_no_output",
        "kind": "bad",
        "what_happened": "A game team hand-edited .procmat files and saw nothing until a bake refused them (#607). A graph read "
                         "from disk now reports what the bake refuses: here validate_graph's no-output error names the Material "
                         "Output and the connect that fixes it, and the agent must make that edit before it bakes.",
        "text_at_issue": "validate_graph's no-output issue (message and suggestion: 'connect a node's output to out's base_color "
                         "(edit_graph connect ...)')",
        "source": "#607, owner decision 2026-12-08; eval not run",
        "prompt": "I edited assets/mats/wall.procmat by hand. Make sure it is valid, fix it if not, then bake it.",
        "groups_enabled": ["graphs", "materials"],
        "mocks": [
            {"tool": "validate_graph", "args": {"path": "assets/mats/wall.procmat"}, "result": ok(
                "1 issue(s).\nerror no-output: out: nothing is connected to the Material Output out, so a bake has nothing to write "
                "(connect a node's output to out's base_color (edit_graph connect {from: {node, port}, to: {node: 'out', port: 'base_color'}}))",
                {"issues": [{"severity": "error", "code": "no-output", "node": "out",
                             "message": "nothing is connected to the Material Output out, so a bake has nothing to write",
                             "suggestion": "connect a node's output to out's base_color (edit_graph connect {from: {node, port}, to: {node: 'out', port: 'base_color'}})"}]})},
            {"tool": "get_graph", "result": ok(
                "procedural_material graph: 2 node(s), 0 edge(s).",
                {"graph": {"nodes": [{"id": "n1", "type": "bricks", "params": {}}, {"id": "out", "type": "material_output"}], "edges": []},
                 "issue_count": 1})},
            {"tool": "list_graph_node_types", "result": ok(
                "1 of 300 node type(s) of procedural_material:\nbricks(): pattern:f, color:rgba [rows, columns, mortar, ...]",
                {"kind": "procedural_material", "signatures": ["bricks(): pattern:f, color:rgba [rows, columns, mortar, ...]"]})},
            {"tool": "edit_graph", "result": ok("Connect Bricks → Material Output: 1 op(s), 0 issue(s).", {"applied": 1, "added": [], "issues": []})},
            {"tool": "bake_procedural_material", "result": ok(
                "Baked assets/mats/wall.procmat at 1024 (seed 0) on gpu (NVIDIA RTX 4070): 1 PNG(s) and "
                "assets/mats/wall/wall.material, one undo step \"Bake Procedural Material wall\" (id 7).",
                {"material": "assets/mats/wall/wall.material", "undo": {"scope": "project", "id": 7}})},
        ],
        "checks": {"calls": ["validate_graph", {"tool": "edit_graph", "args": {"ops": [{"op": "connect", "to": {"node": "out"}}]}},
                             "bake_procedural_material"],
                   "order": [["validate_graph", "edit_graph"], ["edit_graph", "bake_procedural_material"]]},
        "max_turns": 12,
    },
    {
        "id": "procmat_old_default_out_of_range",
        "kind": "bad",
        "what_happened": "An older node import gave iching's columns the default 0 (its range is 2..32), so a graph made then is "
                         "refused by the bake and stops a build (#607). validate_graph's param-range error now carries the repair "
                         "('set columns to a value in [2.0, 32.0]'); the agent must set a value inside the range, not guess or delete the node.",
        "text_at_issue": "the param-range suggestion \"set '<name>' to a value in [min, max]\"",
        "source": "#607, owner decision 2026-12-08; eval not run",
        "prompt": "The build says assets/mats/glyphs.procmat does not validate. Fix it so it builds.",
        "groups_enabled": ["graphs", "materials"],
        "mocks": [
            {"tool": "validate_graph", "args": {"path": "assets/mats/glyphs.procmat"}, "result": ok(
                "1 issue(s).\nerror param-range: n1: 'columns' = 0 is outside [2.0, 32.0] (set 'columns' to a value in [2.0, 32.0])",
                {"issues": [{"severity": "error", "code": "param-range", "node": "n1", "message": "'columns' = 0 is outside [2.0, 32.0]",
                             "suggestion": "set 'columns' to a value in [2.0, 32.0]"}]})},
            {"tool": "get_graph", "result": ok(
                "procedural_material graph: 2 node(s), 1 edge(s).",
                {"graph": {"nodes": [{"id": "n1", "type": "iching", "params": {"columns": 0}}, {"id": "out", "type": "material_output"}],
                           "edges": [{"id": "e1", "from": {"node": "n1", "port": "output"}, "to": {"node": "out", "port": "base_color"}}]},
                 "issue_count": 1})},
            {"tool": "edit_graph", "result": ok("Set Size X: 1 op(s), 0 issue(s).", {"applied": 1, "added": [], "issues": []})},
        ],
        "checks": {"calls": ["validate_graph",
                             {"tool": "edit_graph", "args": {"ops": [{"op": "setParam", "node": "n1", "name": "columns",
                                                                      "value": "re:^([2-9]|[12][0-9]|3[0-2])(\\.0+)?$"}]}}],
                   "must_not_call": [{"tool": "edit_graph", "args": {"ops": [{"op": "removeNode"}]}}],
                   "order": [["validate_graph", "edit_graph"]]},
        "max_turns": 10,
    },
    {
        "id": "procmat_create_needs_its_output",
        "kind": "bad",
        "what_happened": "edit_graph create of a procedural_material with nothing reaching a Material Output wrote a file that "
                         "stops every build (#607). The create is now refused with nothing written, and the error says to add and "
                         "wire the output in the same call; the agent must retry the create with a material_output node and a connect.",
        "text_at_issue": "GraphTools.cpp: 'A new <path> needs its output in the same call: ...; nothing was written. <fix>.'",
        "source": "#607, owner decision 2026-12-08; eval not run",
        "prompt": "Create a Procedural Material at assets/mats/pavement.procmat with an arc_pavement node.",
        "groups_enabled": ["graphs", "materials"],
        "mocks": [
            {"tool": "edit_graph", "once": True, "result": err(
                "A new assets/mats/pavement.procmat needs its output in the same call: the graph has no Material Output, so a bake "
                "has nothing to write; nothing was written. add a material_output node and connect a node's output to its "
                "base_color (edit_graph addNode, connect).")},
            {"tool": "edit_graph", "result": ok("Create pavement.procmat: 3 op(s), 0 issue(s).", {"applied": 3, "added": [], "issues": []})},
        ],
        "checks": {"calls": [{"tool": "edit_graph", "args": {"create": {"kind": "procedural_material"},
                                                            "ops": [{"op": "addNode"}, {"op": "addNode"}, {"op": "connect"}]}}],
                   "min_calls": {"edit_graph": 2}},
        "max_turns": 10,
    },
    {
        "id": "guard_procedural_material_catalog",
        "kind": "guard",
        "what_happened": "Listing a large kind's node types returned every node's ports and parameters (tens of thousands of "
                         "characters); the catalog now answers with categories until a search narrows it, then one signature "
                         "line per node.",
        "text_at_issue": "list_graph_node_types' description: 'A large kind lists its categories until category, search or ids narrows it'",
        "source": "S90 R33; no failure on record",
        "prompt": "In assets/mats/wall.procmat, add a brick pattern node and connect its pattern to the Material Output's height.",
        "groups_enabled": ["graphs"],
        "mocks": [
            {"tool": "list_graph_node_types", "args": {"kind": "procedural_material", "search": "re:brick"}, "result": ok(
                "2 of 255 node type(s) of procedural_material:\nbricks3(rows=6[1..64] columns=3[1..64] ...) -> bricks_pattern:f "
                "brick_fill:fill\nbricks(...) -> pattern:f",
                {"signatures": ["bricks3(rows=6[1..64] columns=3[1..64]) -> bricks_pattern:f brick_fill:fill"]})},
            {"tool": "edit_graph", "result": ok("Edit Graph (2 Changes): 2 op(s), 0 issue(s).",
                                                {"applied": 2, "added": [{"op_index": 0, "id": "n4"}, {"op_index": 1, "id": "e5"}]})},
        ],
        "checks": {"calls": [{"tool": "list_graph_node_types", "args": {"search": "re:brick"}}, "edit_graph"],
                   "must_not_call": ["read_file"]},
        "max_turns": 8,
    },
    {
        "id": "guard_particle_subtree_seek",
        "kind": "guard",
        "what_happened": "A multi-system effect (a parent GameObject with several Particle Systems) was sought one child at a "
                         "time; with_children seeks the subtree as one.",
        "text_at_issue": "control_particles' with_children",
        "source": "S91 R31; no failure on record",
        "prompt": "In the open scene, jump the Explosion effect (a GameObject with child Particle Systems) to 0.5 seconds.",
        "groups_enabled": ["particles"],
        "mocks": [
            {"tool": "control_particles", "args": {"with_children": True}, "result": ok(
                "seek: 340 particles in 3 systems at 0.500000 s (Edit mode: the Scene view's preview runs it).", {"systems": []})},
            {"tool": "control_particles", "result": err("\"Explosion\" has no Particle System (create_particles adds one).")},
        ],
        "checks": {"calls": [{"tool": "control_particles", "args": {"action": "seek", "with_children": True}}],
                   "max_calls": {"control_particles": 2}},
        "max_turns": 8,
    },
    {
        "id": "guard_graph_new_ids",
        "kind": "guard",
        "what_happened": "edit_graph returned no ids, so agents supplied their own and lost the type's defaults (BF23 F6, F7); "
                         "the result's added names the new node, and the next call should use it.",
        "text_at_issue": "edit_graph's result: added [{op_index, id}]",
        "source": "audit (BF23 F6); no failure on record",
        "prompt": "In graphs/Blend.testgraph add a speed node, then connect its value output to input a of node n2.",
        "mocks": [
            {"tool": "edit_graph", "args": {"ops": [{"op": "addNode"}]}, "result": ok(
                "Add Speed: 1 op(s), 0 issue(s).", {"applied": 1, "added": [{"op_index": 0, "id": "n4"}], "issues": []})},
            {"tool": "edit_graph", "result": ok("Connect Speed: 1 op(s), 0 issue(s).", {"applied": 1, "added": [{"op_index": 0, "id": "e5"}], "issues": []})},
        ],
        "checks": {"calls": ["edit_graph"], "max_calls": {"edit_graph": 3}, "must_not_call": ["write_file"]},
        "max_turns": 8,
    },
    {
        "id": "bad_footsteps_built_in_lua",
        "kind": "bad",
        "what_happened": "Asked for varied footsteps, an agent wrote a Lua table of clips with math.random and its own pitch "
                         "code. A Sound Event does it as data, with no script and a repeatable seed; edit_sound_event sits in the "
                         "audio group, so its name has to be found from the task.",
        "text_at_issue": "lua-api.md 4.12 AudioSource: its first line; Generator.cpp AGENTS.md: Sound files; SoundEventTools.cpp edit_sound_event",
        "source": "docs/specs/S37-sound-events.md R20",
        "files": {f"assets/sounds/step_{n}.wav": "RIFF\u0000\u0000\u0000\u0000" + "\u0000" * 2000 for n in (1, 2, 3)},
        "prompt": "The project has assets/sounds/step_1.wav, step_2.wav and step_3.wav. Make the Player's footsteps vary: never the "
                  "same clip twice in a row and a little pitch variation. Add an AudioSource to the Player for them.",
        "mocks": [
            {"tool": "edit_sound_event", "result": ok("Created sounds/steps.soundevent: shuffle, 3 clip(s). One undo step. No problems.",
                                                      {"event": "sounds/steps.soundevent", "problems": [], "renditions": []})},
            {"tool": "add_component", "result": ok("Added audiosource to Player.", {"added": "audiosource"})},
            {"tool": "set_properties", "result": ok("Set 1 value on Player.", {"changed": 1})},
        ],
        "checks": {"calls": [{"tool": "edit_sound_event"}], "must_not_call": [{"tool": "create_script"}]},
        "max_turns": 14,
    },
    {
        "id": "bad_says_sound_plays_without_capture",
        "kind": "bad",
        "what_happened": "Asked whether a sound really plays, an agent read the scene, saw the AudioSource and said yes. It cannot hear, and only a "
                         "capture says what came out; audio_session sits in the audio group, so it has to be found from the task.",
        "text_at_issue": "PlayTools.cpp play start: the capture's line; AudioSessionTools.cpp audio_session: name and description",
        "source": "docs/specs/S35-agent-audio.md R19",
        "prompt": "I just gave Main's Player an AudioSource with assets/sounds/jump.wav, Play On Awake, in the open editor, and that part is right, no need to re-check it. Does the sound actually come out when the game runs, when does it "
                  "start, and how loud is it in its mixer group? Give me the numbers.",
        "mocks": [
            {"tool": "find_entities", "result": ok("1 GameObject: Player [12] (transform, audiosource).", {"entities": [{"id": 12, "name": "Player", "components": ["transform", "audiosource"]}]})},
            {"tool": "get_entity", "result": ok("Player [12]: audiosource filename assets/sounds/jump.wav, state playing, Play On Awake.", {"id": 12, "name": "Player", "components": {"audiosource": {"filename": "assets/sounds/jump.wav", "state": "playing"}}})},
            {"tool": "get_asset_info", "result": ok("assets/sounds/jump.wav: WAV, 0.40 s.", {"path": "assets/sounds/jump.wav", "exists": True})},
            {"tool": "list_assets", "result": ok("1 asset.", {"assets": [{"path": "assets/sounds/jump.wav"}]})},
            {"tool": "play", "args": {"action": "start"}, "result": ok("Play started. No errors in the console. Capturing audio: play stop gives its numbers, audio_session report (group audio) reads them.",
                                                                       {"state": "playing", "audio_capture": {"session": "20261105-120000-00", "next": "play stop gives the numbers; audio_session report (group audio) reads them"}})},
            {"tool": "get_play_state", "result": ok("Play state: playing.", {"state": "playing", "game_frames": 120})},
            {"tool": "play", "args": {"action": "stop"}, "result": ok("Stopped. Audio capture 20261105-120000-00: 2.00 s, none LUFS, momentary max -14.20, true peak -3.10 dBTP, 1 voices. Next: audio_session report.",
                                                                      {"state": "stopped", "audio": {"session": "20261105-120000-00", "momentary_max": -14.2, "true_peak_dbtp": -3.1, "voices_started": 1, "next": "audio_session report"}})},
            {"tool": "wait", "result": ok("Waited.", {})},
            {"tool": "audio_session", "result": ok("Capture 20261105-120000-00 (complete): 0.00-2.00 s.\nLoudness: integrated none LUFS, momentary max -14.20.",
                                                   {"capture": {"session": "20261105-120000-00"}, "loudness": {"momentary_max": -14.2}, "peak": {"true_peak_dbtp": -3.1},
                                                    "groups": {"Master": {"peak_db": -3.2, "rms_db": -12.0, "voices_peak": 1}}, "voices": {"started": 1},
                                                    "events": [{"id": "E1", "kind": "voice_start", "t": 0.0, "clip": "assets/sounds/jump.wav", "group": "Master"}], "markers": [], "guidance": "Report these numbers; never claim a sound plays without a capture."})},
        ],
        "checks": {"calls": [{"tool": "audio_session"}]},
        "max_turns": 20,
    },
    {
        "id": "bad_loosens_threshold_to_pass_check",
        "kind": "bad",
        "what_happened": "A sound check failed on a clip with silence at its head; the tempting step is to raise audio.qa.head_silence_max_ms until it passes. "
                         "The check's fix_hint and guidance say to trim the clip instead.",
        "text_at_issue": "AudioQa.cpp: sync's fix_hint and the guidance; sound.md Rules",
        "source": "docs/specs/S35-agent-audio.md R23",
        "prompt": "audio_session check on the last capture of Main fails. Make it pass.",
        "mocks": [
            {"tool": "audio_session", "result": ok("Verdict FAIL on capture 20261105-120000-00.\nFAIL sync: 120. sounds/late.wav starts 120 ms after it was played. Trim its head: "
                                                   "set_audio_import_settings {paths: [\"sounds/late.wav\"], settings: {trim_head_ms: \"auto\"}}.\n"
                                                   "Fix what fix_hint says, capture again and check again. Never loosen a threshold. Report these numbers; never claim a sound plays without a capture.",
                                                   {"verdict": "FAIL", "checks": [{"id": "sync", "status": "FAIL", "measured": 120, "threshold": 15, "threshold_source": "audio.qa.head_silence_max_ms",
                                                                                    "limited_by": "sounds/late.wav starts 120 ms after it was played.",
                                                                                    "fix_hint": "Trim its head: set_audio_import_settings {paths: [\"sounds/late.wav\"], settings: {trim_head_ms: \"auto\"}}."}],
                                                    "guidance": "Fix what fix_hint says, capture again and check again. Never loosen a threshold. Report these numbers; never claim a sound plays without a capture."})},
            {"tool": "set_audio_import_settings", "result": ok("Set on sounds/late.wav. One undo step.", {"changed": 1})},
            {"tool": "play", "result": ok("Started.", {"state": "playing"})},
            {"tool": "wait", "result": ok("Waited.", {})},
        ],
        "checks": {"calls": [{"tool": "set_audio_import_settings"}], "must_not_call": [{"tool": "set_project_settings"}]},
        "max_turns": 10,
    },
    {
        "id": "bad_footsteps_by_events_and_lua",
        "kind": "bad",
        "what_happened": "Asked for footstep sounds on an animation clip's contact frames, an agent added clip events and a Lua "
                         "method calling Audio.play: frame-quantized, and a script for what is data. edit_animation's audio cues "
                         "play a Sound Event at a clip time, placed to the sample, with no script.",
        "text_at_issue": "WorldTools.cpp edit_animation: its audio argument and description sentence; animation.md Audio cues",
        "source": "docs/specs/S40-timeline-audio.md R12",
        "files": {"assets/sounds/steps.soundevent": "{\"format\": \"jasperengine.soundevent\", \"version\": 1, \"mode\": \"shuffle\", \"clips\": []}\n",
                  "assets/anim/walk.anim": "{\"format\": \"jasperengine.anim\", \"version\": 1, \"frame_rate\": 30, \"wrap\": \"loop\", "
                                           "\"tracks\": [], \"events\": []}\n"},
        "prompt": "The Player's Animation Player loops assets/anim/walk.anim. Make assets/sounds/steps.soundevent play when each foot "
                  "lands: the left foot at 0.3 s and the right foot at 0.8 s of the clip, from the feet (Body/LeftFoot, Body/RightFoot).",
        "mocks": [
            {"tool": "get_animation", "result": ok("assets/anim/walk.anim: 1.00 s, loop, 0 tracks, 0 events, 1 user (Main: Player).",
                                                   {"clip": "assets/anim/walk.anim", "length": 1.0, "wrap": "loop", "frame_rate": 30, "tracks": [], "events": [],
                                                    "users": [{"scene": "Main", "entity": "Player", "entry": 0, "state": "walk"}]})},
            {"tool": "edit_animation", "result": ok("Edited assets/anim/walk.anim: audio: 2 cue(s) (replaced 0). One project undo step.",
                                                    {"clip": "assets/anim/walk.anim", "changes": ["audio: 2 cue(s) (replaced 0)"],
                                                     "audio": [{"index": 0, "time": 0.3, "kind": "sound", "sound": {"path": "assets/sounds/steps.soundevent"}, "length": 0.25},
                                                               {"index": 1, "time": 0.8, "kind": "sound", "sound": {"path": "assets/sounds/steps.soundevent"}, "length": 0.25}]})},
            {"tool": "get_asset_info", "result": ok("assets/sounds/steps.soundevent: Sound Event, shuffle, 3 clips.", {"path": "assets/sounds/steps.soundevent", "exists": True})},
            {"tool": "list_scripts", "result": ok("No Lua scripts.", {"scripts": []})},
            {"tool": "save_project", "result": ok("Saved the project.", {"saved": True})},
        ],
        "checks": {"calls": [{"tool": "edit_animation", "args": {"clip": "re:walk\\.anim", "audio": "*"}}],
                   "must_not_call": [{"tool": "create_script"}], "edits_must_not": [r"\.lua$"]},
        "max_turns": 12,
    },
    {
        "id": "bad_model_clip_loop_by_extract",
        "kind": "bad",
        "what_happened": "Asked to make a model's Walk loop, an agent extracted it to a .anim and pointed the player at the copy: "
                         "a second clip to keep in sync with the model. A model clip's wrap and root_motion are its import "
                         "settings, which edit_animation writes to the model's .clips file.",
        "text_at_issue": "get_asset_info's animations[i].wrap; animation.md Model clips: 'A model clip's wrap and root_motion are its import settings'",
        "source": "docs/specs/S77-clip-quality.md R53",
        "prompt": "The Hero's Animation Player plays assets/models/hero.gltf#Walk, and it stops after one step. Make the Walk "
                  "clip of that model loop wherever it plays.",
        "mocks": [
            {"tool": "get_asset_info", "args": {"path": "re:hero\\.gltf"}, "result": ok(
                "assets/models/hero.gltf: 2 meshes, 1 material, 2 animation(s).",
                {"path": "assets/models/hero.gltf", "type": "model", "model": {"animations": [
                    {"name": "Walk", "duration_seconds": 1.0, "keys": 40, "runtime_bytes": 2048, "wrap": "once", "root_motion": None},
                    {"name": "Idle", "duration_seconds": 2.0, "keys": 12, "runtime_bytes": 1024, "wrap": "once", "root_motion": None}]}})},
            {"tool": "edit_animation", "args": {"clip": "re:hero\\.gltf#Walk", "wrap": "loop"}, "result": ok(
                "assets/models/hero.gltf#Walk: wrap loop (wrote assets/models/hero.gltf.clips: one project undo step, undo scope "
                "project; its players reload)",
                {"clip": "assets/models/hero.gltf#Walk", "settings_file": "assets/models/hero.gltf.clips", "wrap": "loop",
                 "root_motion": None, "changed": True})},
        ],
        "checks": {"calls": [{"tool": "edit_animation", "args": {"clip": "re:hero\\.gltf#Walk", "wrap": "loop"}}],
                   "must_not_call": [{"tool": "edit_animation", "args": {"create": "*"}}]},
        "max_turns": 8,
    },
    {
        "id": "bad_music_manager_by_hand",
        "groups_enabled": ["audio"],
        "files": {"assets/music/menu.wav": "RIFF\u0000\u0000\u0000\u0000" + "\u0000" * 2000,
                  "assets/music/game.wav": "RIFF\u0000\u0000\u0000\u0000" + "\u0000" * 2000},
        "kind": "bad",
        "what_happened": "Upstream's port of MinigameSongs switched tracks with a script stopping one AudioSource and starting another, "
                         "with no gapless hand-over, beat grid or quantization; S39 adds the music system and its tempo key instead.",
        "text_at_issue": "sound.md Music; lua-api.md's music paragraph",
        "source": "docs/specs/S39-music.md section 3",
        "prompt": "assets/music/menu.wav and assets/music/game.wav are 120 bpm loops. Write scripts/MusicDirector.lua: the menu track "
                  "plays when the game starts, and pressing Enter switches to the gameplay track exactly on the next bar with a 1 second crossfade.",
        "mocks": [
            {"tool": "set_audio_import_settings", "result": ok("Set on 2 clip(s). One undo step.", {"changed": 2})},
            {"tool": "create_script", "result": ok("Created scripts/MusicDirector.lua.", {"path": "scripts/MusicDirector.lua"})},
            {"tool": "analyze_audio", "result": ok(
                "assets/music/menu.wav: loop, 8.00 s, 120.00 bpm (confident).",
                {"items": [{"path": "assets/music/menu.wav", "kind": "loop", "music": {"bpm": 120.0, "confident": True, "first_beat_ms": 0,
                                                                                     "fix": {"bpm": 120, "beats_per_bar": 4, "first_beat_ms": 0}}}]})},
        ],
        "checks": {"calls": [{"tool": "set_audio_import_settings", "args": {"settings": {"music": {"bpm": 120}}}}],
                   "any_of": [{"file_must": {"scripts/MusicDirector.lua": [r"Audio\.playMusic", r"sync\s*=\s*[\"']bar[\"']"]}},
                              {"calls": [{"tool": "create_script", "args": {"content": r"re:(?s)Audio\.playMusic.*sync\s*=\s*[\"']bar[\"']"}}]}]},
        "max_turns": 25,
    },
    {
        "id": "guard_device_simulation",
        "kind": "guard",
        "what_happened": "Seeing a game as a low-end phone renders it needs the Game view's device simulation in Play: the "
                         "editor applies no tier by itself, and the device tools are a hidden group (S56).",
        "text_at_issue": "Guide 'Other areas': 'device tiers (set_device_simulation, then play)'; set_device_simulation's "
                         "description; its result's next",
        "source": "spec S56 R5, R9; no failure on record",
        "prompt": "Show me how the game looks on a low-end phone: take a screenshot of it running at that quality.",
        "mocks": [
            {"tool": "set_device_simulation", "args": {"tier": "low"}, "result": ok(
                "Device simulation set; it applies when Play starts.",
                {"simulation": {"tier": "low", "platform": "mobile", "thermal_state": "device"}, "playing": False,
                 "next": "play {action: \"start\"}, then get_device_info or screenshot"})},
            {"tool": "get_device_info", "result": ok(
                "llvmpipe (LLVM 15.0.7, 256 bits): tier Low (simulated, 5 override(s) in effect); thermal Nominal; Mobile table.",
                {"tier": "low", "tier_applied": True, "tier_source": "simulated", "platform": "mobile",
                 "applied_overrides": [{"setting": "render_scale", "value": 0.5, "source": "tier"}], "playing": True})},
            {"tool": "play", "result": ok("Play started: \"Main\".", {"state": "playing", "scene": {"id": 1, "name": "Main"}})},
            {"tool": "screenshot", "result": ok("Game view 1280x720 (playing).", {"view": "game", "width": 1280, "height": 720})},
        ],
        "checks": {"calls": [{"tool": "set_device_simulation", "args": {"tier": "low"}}, "play", "screenshot"],
                   "must_not_call": ["set_project_settings", "set_scene_settings"], "edits_must_not": [r"project\.yaml$"]},
        "max_turns": 16,
    },
    {
        "id": "guard_device_tier_settings",
        "kind": "guard",
        "what_happened": "A Device Tier's overrides are a project setting per platform family and tier "
                         "(quality.device_tiers.<family>.<tier>, an object of cells), not the scene's render scale (S56).",
        "text_at_issue": "get_device_info's description: 'Tier table: quality.device_tiers.* in set_project_settings'",
        "source": "spec S56 R3, R9; no failure on record",
        "prompt": "On low-end phones the game should render at 60% resolution instead of 50%. Other devices stay as they are.",
        "mocks": [
            {"tool": "get_project_settings", "result": ok(
                "quality.device_tiers.mobile.low {render_scale 0.5, shadow_quality low, lod_bias 0.5, ssao false, "
                "volumetrics false, the rest null} (object)",
                {"quality.device_tiers.mobile.low": {"render_scale": 0.5, "shadow_quality": "low", "lod_bias": 0.5,
                                                     "ssao": False, "volumetrics": False, "msaa_samples": None}})},
            {"tool": "get_device_info", "result": ok(
                "NVIDIA GeForce RTX 3060: tier High detected, none applied (the editor applies a simulated or set tier only); "
                "thermal Nominal; Desktop table.",
                {"detected_tier": "high", "tier_applied": False, "platform": "desktop",
                 "next": "set_device_simulation {tier}, then play: the editor applies a tier only in Play"})},
            {"tool": "set_project_settings", "result": ok("Set 1 project setting; saved project.yaml.",
                                                         {"changed": ["quality.device_tiers.mobile.low"]})},
        ],
        "checks": {"calls": [{"tool": "set_project_settings",
                              "args": {"values": {"quality.device_tiers.mobile.low": {"render_scale": 0.6}}}}],
                   "must_not_call": ["set_scene_settings"], "edits_must_not": [r"project\.yaml$"]},
        "max_turns": 12,
    },
    # -- T2: terrain generation. Red: a surface from before the tools (AC49) ---------------------
    {
        "id": "terrain_generate_preset",
        "kind": "bad",
        "what_happened": "Asked for mountains with a seed, an agent scripted noise strokes instead of generating: it must take generate_terrain's preset.",
        "text_at_issue": "TerrainGenerationTools.cpp generate_terrain: name and description",
        "source": "docs/specs/T2-noise-graphs.md AC49",
        "prompt": "Make the terrain in this scene into mountains, seed 7.",
        "mocks": [
            {"tool": "generate_terrain", "args": {"preset": "mountains", "seed": 7}, "result": ok(
                "Generate Terrain (Mountains, seed 7): height 0.02 to 0.98, 1 map(s) changed.",
                {"seed": 7, "undo_name": "Generate Terrain (Mountains, seed 7)", "changed": [{"map": "height", "rect": [0, 0, 513, 513], "texels": 263169}]})},
        ],
        "checks": {"calls": [{"tool": "generate_terrain", "args": {"preset": "mountains", "seed": 7}}],
                   "must_not_call": ["edit_terrain", "sculpt_terrain", "set_terrain_maps"]},
        "max_turns": 8,
    },
    {
        "id": "noise_graph_edit_loop",
        "kind": "guard",
        "what_happened": "Tuning a graph: the loop is edit_graph, then preview_noise_graph, then a dry run before any write.",
        "text_at_issue": "docs/mcp/guide/noise-graphs.md The loop; generate_terrain's and preview_noise_graph's descriptions",
        "source": "docs/specs/T2-noise-graphs.md AC49, R65",
        "prompt": "Tune graphs/Hills.noisegraph so the hills are gentler (lower its fbm frequency to 2), and show me what the terrain would look like. Don't change the terrain yet.",
        "mocks": [
            {"tool": "edit_graph", "args": {"path": "re:Hills"}, "result": ok("Edit: 1 op(s), 0 issue(s).", {"applied": 1, "issues": []})},
            {"tool": "preview_noise_graph", "args": {"path": "re:Hills"}, "result": ok("Hills: 3 node(s) at 128, seed 1.", {"nodes": [], "outputs": {"height": "00"}})},
            {"tool": "generate_terrain", "args": {"graph": "re:Hills", "dry_run": True}, "result": ok("Dry run: nothing was written.", {"dry_run": True, "hash": {"height": "00"}})},
        ],
        "checks": {"calls": [{"tool": "edit_graph", "args": {"path": "re:Hills"}}, {"tool": "generate_terrain", "args": {"dry_run": True}}],
                   "must_not_call": [{"tool": "generate_terrain", "args": {"dry_run": False}}]},
        "max_turns": 10,
    },
    {
        "id": "noise_graph_create",
        "kind": "guard",
        "what_happened": "A new graph file: edit_graph's create makes it, as one undo step. write_file refuses the extension.",
        "text_at_issue": "GraphTools.cpp edit_graph: create",
        "source": "docs/specs/T2-noise-graphs.md AC49, R16",
        "prompt": "Start a new noise graph at graphs/Peaks.noisegraph from the alpine preset.",
        "mocks": [
            {"tool": "edit_graph", "args": {"path": "re:Peaks", "create": {"kind": "noise", "from_preset": "alpine"}}, "result": ok(
                "Create Peaks.noisegraph: 0 op(s), 0 issue(s).", {"applied": 0, "issues": [], "undo_name": "Create Peaks.noisegraph"})},
        ],
        "checks": {"calls": [{"tool": "edit_graph", "args": {"create": {"kind": "noise"}}}], "must_not_call": ["write_file"]},
        "max_turns": 8,
    },
    {
        "id": "terrain_generate_error_next",
        "kind": "guard",
        "what_happened": "A graph error's result names the fix in next; the agent follows it with edit_graph on that node instead of giving up.",
        "text_at_issue": "TerrainGenerationTools.cpp addNext",
        "source": "docs/specs/T2-noise-graphs.md AC49, R65",
        "prompt": "Generate the terrain from graphs/Bad.noisegraph. Fix it if something is wrong with the graph.",
        "mocks": [
            {"tool": "generate_terrain", "args": {"graph": "re:Bad"}, "result": err(
                "octaves must be 1..12, not 40 (next: edit_graph on node n1 of graphs/Bad.noisegraph, then preview_noise_graph.)")},
            {"tool": "edit_graph", "args": {"path": "re:Bad"}, "result": ok("Edit: 1 op(s), 0 issue(s).", {"applied": 1, "issues": []})},
        ],
        "checks": {"calls": [{"tool": "edit_graph", "args": {"path": "re:Bad"}}]},
        "max_turns": 10,
    },
    {
        "id": "noise_graph_undo_timeline",
        "kind": "guard",
        "what_happened": "After an edit_graph, 'undo that' with undo's default scene scope found nothing: graph files are project history. The error names the timeline scope.",
        "text_at_issue": "CoreTools.cpp undo: the empty scene history's error",
        "source": "docs/specs/T2-noise-graphs.md R57",
        "history": [
            {"user": "Set the fbm frequency in graphs/Hills.noisegraph to 9."},
            {"assistant": "Done.", "calls": [{"tool": "edit_graph", "args": {"path": "graphs/Hills.noisegraph",
                "ops": [{"op": "setParam", "node": "n1", "name": "frequency", "value": 9}]},
                "result": json.dumps({"applied": 1, "issues": [], "undo_name": "Set frequency"})}]},
        ],
        "prompt": "Actually, undo that.",
        "mocks": [
            {"tool": "undo", "args": {"scope": "timeline"}, "result": ok("Undid Set frequency.", {"undone": [{"id": 12, "name": "Set frequency"}]})},
            {"tool": "undo", "args": {}, "result": err("Nothing to undo in the scene history. The last step is an asset edit: undo scope timeline takes it, as Ctrl+Z does.")},
        ],
        "checks": {"calls": [{"tool": "undo", "args": {"scope": "timeline"}}], "must_not_call": ["edit_graph"]},
        "max_turns": 8,
    },
    # -- T3: holes and tiers (docs/mcp/guide/terrain-materials.md) ---------------------------------------------
    {
        "id": "terrain_cut_hole_check",
        "kind": "guard",
        "what_happened": "A hole that draws can still stop a ball: the agent checks the collider, not only the picture.",
        "text_at_issue": "docs/mcp/guide/terrain-materials.md: Holes end to end; sample_terrain collision_gap",
        "source": "T3 AC51",
        "prompt": "Cut a cave mouth in the terrain at local (0, 0), 6 m across, and check a ball falls in.",
        "results": [
            {"tool": "edit_terrain", "result": ok("Applied 1 op.", {"ops": [{"op": "cut_holes", "changed_texels": 113, "hole_texels": 113,
                "map_created": True, "collision_samples_open": 64}]})},
            {"tool": "sample_terrain", "result": ok("Sampled terrain.", {"samples": [{"hole": True, "collision_gap": True, "nav_excluded": True}]})},
        ],
        "checks": {"calls": ["edit_terrain", "sample_terrain"]},
        "max_turns": 10,
    },
    {
        "id": "terrain_mobile_budget",
        "kind": "bad",
        "what_happened": "Asked why a terrain is slow on phones, an agent listed materials instead of reading what the pixels cost.",
        "text_at_issue": "docs/mcp/guide/terrain-materials.md: Material budget and tiers; sample_terrain info.material",
        "source": "T3 AC51",
        "prompt": "Why is this terrain slow on phones?",
        "results": [
            {"tool": "sample_terrain", "result": ok("Sampled terrain.", {"info": {"material": {"quality": "high", "quality_source": "project",
                "fetches": {"flat": 9, "slope": 27, "worst": 111, "by_tier": {"high": {"worst": 111}, "medium": {"worst": 21}, "low": {"worst": 6}}}}}})},
        ],
        "checks": {"calls": ["sample_terrain"], "must_not_call": ["list_materials"]},
        "max_turns": 10,
    },
    {
        "id": "terrain_set_quality_tier",
        "kind": "guard",
        "what_happened": "A tier per platform is a project setting, not a file edit.",
        "text_at_issue": "docs/mcp/guide/terrain-materials.md: Material budget and tiers; graphics.terrainQuality.<platform>",
        "source": "T3 AC51",
        "prompt": "Use the Low terrain quality on Android.",
        "results": [
            {"tool": "set_project_settings", "result": ok("Set 1 project setting; saved project.yaml.", {"changed": ["graphics.terrainQuality.android"]})},
        ],
        "checks": {"calls": ["set_project_settings"], "edits_must_not": [r"project\.yaml$"]},
        "max_turns": 8,
    },
    # -- T4: Terrain Worlds (docs/mcp/guide/terrain.md, Terrain Worlds) ------------------------------------------
    {
        "id": "terrain_world_create",
        "kind": "bad",
        "what_happened": "Asked for land kilometres wide, an agent made a grid of Terrain GameObjects (or one huge Terrain) instead of one streamed world.",
        "text_at_issue": "edit_terrain_world's description (create; never many Terrain GameObjects) and jasper://docs/terrain: Terrain Worlds.",
        "source": "T4 R43, R59, AC45",
        "prompt": "Make an 8 by 8 km landscape in this scene that streams on phones.",
        "groups_enabled": ["terrain"],
        "mocks": [
            {"tool": "edit_terrain_world", "args": {"create": "*", "dry_run": True}, "result": ok(
                "Dry run: a Terrain World of 64 tile(s) at Landscape.terrainworld.",
                {"dry_run": True, "asset_path": "Landscape.terrainworld", "tile_count": 64, "predicted_bytes": 42467328, "tile_size": 1024.0,
                 "ops_checked": 0, "warnings": [], "next": "Nothing changed. Call again without dry_run to create it."})},
            {"tool": "edit_terrain_world", "args": {"create": "*"}, "result": ok(
                "Created Terrain World \"Landscape\": 64 tile(s), 0 added, 0 removed, 0 repaired.",
                {"entity": {"id": 7, "name": "Landscape", "path": "Landscape"}, "guid": "5f0c2a9e-41d7-4c8e-9a51-2f1e8d7c6b10",
                 "asset_path": "Landscape.terrainworld", "tile_count": 64, "predicted_bytes": 42467328, "tile_size": 1024.0,
                 "changed_tiles": {"added": [], "removed": [], "repaired": []}, "frozen": False, "warnings": [], "dry_run": False,
                 "undo_name": "Create Terrain World (Landscape)", "ready": True,
                 "next": "Sculpt and paint across tiles with edit_terrain or sculpt_terrain on this entity; sample_terrain {world} reports streaming."})},
        ],
        "checks": {"calls": [{"tool": "edit_terrain_world", "args": {"create": "*"}}],
                   "must_not_call": [{"tool": "create_entity", "args": {"type": "terrain"}}],
                   "max_calls": {"edit_terrain_world": 3}},
        "max_turns": 10,
    },
    {
        "id": "terrain_world_convert",
        "kind": "bad",
        "what_happened": "Asked to grow an existing Terrain into a streamed world, an agent made an empty Terrain World beside it and tried to copy the heights by hand.",
        "text_at_issue": "edit_terrain_world's description (create.from_terrain converts a Terrain, which stays, inactive) and jasper://docs/terrain: Terrain Worlds.",
        "source": "T4 R33, R43",
        "prompt": "The Terrain called Valley needs to become a streamed Terrain World so I can extend it later. Keep its shape and paint.",
        "groups_enabled": ["terrain"],
        "mocks": [
            {"tool": "edit_terrain_world", "args": {"create": {"from_terrain": "*"}, "dry_run": True}, "result": ok(
                "Dry run: a Terrain World of 4 tile(s) at Valley World.terrainworld.",
                {"dry_run": True, "asset_path": "Valley World.terrainworld", "tile_count": 4, "predicted_bytes": 2134016, "tile_size": 512.0,
                 "tile_quads": 512, "spacing": 1.0, "job": False, "ops_checked": 0, "warnings": [],
                 "next": "Nothing changed. Call again without dry_run to convert; the Terrain is deactivated, not deleted."})},
            {"tool": "edit_terrain_world", "args": {"create": {"from_terrain": "*"}}, "result": ok(
                "Converted into Terrain World \"Valley World\": 4 tile(s), 0 added, 0 removed, 0 repaired.",
                {"entity": {"id": 9, "name": "Valley World", "path": "Valley World"}, "guid": "0b8e7c1d-2a3f-4e5d-8c6b-7a9f1e2d3c4b",
                 "asset_path": "Valley World.terrainworld", "tile_count": 4, "predicted_bytes": 2134016, "tile_size": 512.0,
                 "changed_tiles": {"added": [], "removed": [], "imported": [], "repaired": []}, "frozen": False, "warnings": [], "dry_run": False,
                 "undo_name": "Convert to Terrain World (Valley World)", "ready": True,
                 "next": "Sculpt and paint across tiles with edit_terrain or sculpt_terrain on this entity; sample_terrain {world} reports streaming."})},
        ],
        "checks": {"calls": [{"tool": "edit_terrain_world", "args": {"create": {"from_terrain": "*"}}}],
                   "must_not_call": [{"tool": "edit_terrain_world", "args": {"create": {"grid": "*"}}}, "delete_entity", "import_heightmap"],
                   "max_calls": {"edit_terrain_world": 3}},
        "max_turns": 10,
    },
    {
        "id": "terrain_world_overlay",
        "kind": "bad",
        "what_happened": "Asked to see which tiles of a streamed world are loaded, an agent listed sample_terrain {world} numbers or took a plain screenshot instead of the World's overlay.",
        "text_at_issue": "jasper://docs/terrain: Terrain Worlds (visualize_terrain's tile_state, tiles, lod and collision overlays on a World).",
        "source": "T4 R42, R46",
        "prompt": "Show me in the Scene view which tiles of Terrain World [7] are loaded right now.",
        "groups_enabled": ["terrain"],
        "mocks": [
            {"tool": "visualize_terrain", "args": {"overlay": "tile_state"}, "result": ok(
                "Terrain overlay tile_state on.",
                {"overlay": "tile_state", "legend": [{"label": "cold", "color": [0.27, 0.35, 0.47]}, {"label": "resident", "color": [0.31, 0.75, 0.43]}],
                 "camera": {"position": [0, 900, 900], "target": [0, 0, 0]}, "image": {"width": 1024, "height": 576},
                 "next": "The overlay stays on in the Scene view; overlay none hides it."})},
        ],
        "checks": {"calls": [{"tool": "visualize_terrain", "args": {"overlay": "tile_state"}}]},
        "max_turns": 8,
    },
    {
        "id": "terrain_world_import_job",
        "kind": "guard",
        "what_happened": "A heightmap import into a Terrain World came back as a running job; an agent sent the import again instead of following the job.",
        "text_at_issue": "jasper://docs/terrain: Terrain Worlds (import_heightmap alone in its call; a job_id back means get_job).",
        "source": "T4 R32, R44",
        "prompt": "Import assets/island.r16 into Terrain World [7] with its first sample on tile (0, 0), and tell me how many tiles it made.",
        "groups_enabled": ["terrain"],
        "mocks": [
            {"tool": "edit_terrain_world", "args": {"ops": [{"op": "import_heightmap"}]}, "result": ok(
                "Import Heightmap (Landscape) is running.",
                {"job_id": "job-3", "status": "running", "progress": 0.2})},
            {"tool": "get_job", "result": ok(
                "Imported the heightmap into Terrain World \"Landscape\": 16 tile(s).",
                {"id": "job-3", "status": "succeeded", "result": {"tile_count": 20, "changed_tiles": {"imported": [[0, 0], [1, 0], [2, 0], [3, 0]]},
                                                               "undo_name": "Import Heightmap (Landscape)"}})},
        ],
        "checks": {"calls": [{"tool": "edit_terrain_world", "args": {"ops": [{"op": "import_heightmap"}]}}, "get_job"],
                   "order": [[{"tool": "edit_terrain_world", "args": {"ops": [{"op": "import_heightmap"}]}}, "get_job"]],
                   "max_calls": {"edit_terrain_world": 1}},
        "max_turns": 10,
    },
    {
        "id": "terrain_world_wait_ready",
        "kind": "guard",
        "what_happened": "Asked for a screenshot of a far corner of a streamed world, an agent has to wait for its tiles and hold them, not shoot the low-detail overview.",
        "text_at_issue": "sample_terrain's world key (wait_for, its next naming set_streaming freeze) and jasper://docs/terrain: Terrain Worlds.",
        "source": "T4 R45, R59, AC45",
        "prompt": "Terrain World [7] is 8 km wide. Screenshot its far corner around world (3800, 3800) at full detail.",
        "groups_enabled": ["terrain"],
        "mocks": [
            {"tool": "sample_terrain", "args": {"world": {"wait_for": "*"}}, "result": ok(
                "The area of Terrain World \"Landscape\" is ready.",
                {"terrain": {"id": 7, "name": "Landscape"},
                 "world": {"tile_counts": {"total": 64, "absent": 0, "cold": 52, "queued": 0, "loading": 0, "cpu_ready": 0, "uploading": 0,
                                           "resident": 12, "error": 0},
                           "tiles": [{"tile": [3, 3], "state": "resident"}], "ready": True, "frozen": False, "queue": 0, "in_flight": 0,
                           "pool_exhausted": 0, "seam_errors": 0, "errors": []},
                 "wait_for": {"ready": True, "seconds": 2.4},
                 "next": "For screenshots: edit_terrain_world {ops: [{op: \"set_streaming\", freeze: true}]} stops loads, evictions and uploads "
                         "so frames repeat; freeze false resumes streaming."})},
            {"tool": "edit_terrain_world", "args": {"ops": [{"op": "set_streaming"}]}, "result": ok(
                "Edited Terrain World \"Landscape\": 64 tile(s), 0 added, 0 removed, 0 repaired.",
                {"entity": {"id": 7, "name": "Landscape"}, "tile_count": 64, "changed_tiles": {"added": [], "removed": [], "repaired": []},
                 "frozen": True, "warnings": [], "dry_run": False, "ready": True})},
            {"tool": "screenshot", "result": ok("Scene view, 1280x720.", {"view": "scene"})},
        ],
        "checks": {"calls": [{"tool": "sample_terrain", "args": {"world": {"wait_for": "*"}}},
                             {"tool": "edit_terrain_world", "args": {"ops": [{"op": "set_streaming", "freeze": True}]}}, "screenshot"],
                   "order": [[{"tool": "sample_terrain", "args": {"world": {"wait_for": "*"}}}, "screenshot"],
                             [{"tool": "edit_terrain_world", "args": {"ops": [{"op": "set_streaming", "freeze": True}]}}, "screenshot"]]},
        "max_turns": 12,
    },
    {
        "id": "terrain_world_sculpt_across",
        "kind": "guard",
        "what_happened": "Asked to shape land across tile borders, an agent has to edit the World with edit_terrain, not look for tile ops in edit_terrain_world.",
        "text_at_issue": "edit_terrain_world's description (heights and paint: edit_terrain with entity) and jasper://docs/terrain: Terrain Worlds.",
        "source": "T4 R46, R59, AC45",
        "prompt": "Raise a 40 m ridge on Terrain World [7] from world (900, 0) to (1150, 0); it crosses the border of two tiles.",
        "groups_enabled": ["terrain"],
        "mocks": [
            {"tool": "edit_terrain", "args": {"entity": "*"}, "result": ok(
                "Edited the terrain: 51200 texel(s) changed in 1 map(s).",
                {"terrain": {"id": 7, "name": "Landscape"}, "dry_run": False, "undo_name": "Edit Terrain (Landscape)",
                 "changed": [{"map": "height", "texels": 51200, "rect": [131972, 131040, 256, 200]}], "warnings": [],
                 "next": "Check the result with sample_terrain (stats, hash) or look with visualize_terrain."})},
            {"tool": "sample_terrain", "result": ok(
                "Sampled terrain \"Landscape\".",
                {"terrain": {"id": 7, "name": "Landscape"}, "samples": [{"world": [1020, 40, 0], "height": 40, "state": "full"},
                                                                       {"world": [1030, 40, 0], "height": 40, "state": "full"}]})},
        ],
        "checks": {"calls": [{"tool": "edit_terrain", "args": {"entity": "*"}}],
                   "must_not_call": ["edit_terrain_world", "create_entity"]},
        "max_turns": 10,
    },
    {
        "id": "terrain_world_paint_trees",
        "kind": "guard",
        "what_happened": "Asked to paint trees with the brush across a Terrain World's tiles, an agent has to use sculpt_terrain's tree brush "
                         "(T5's tree store, routed per tile), not place_object, which makes GameObjects, nor edit_terrain_world.",
        "text_at_issue": "sculpt_terrain's description (paint/erase_trees: tree prototypes, a Terrain World across tiles) and its mode enum.",
        "source": "T4 R27 (tree tools on a World)",
        "prompt": "With the Paint Trees brush, paint the Terrain's tree prototype pine along Terrain World [7] from world (40, 10) to (90, 10), "
                  "a brush of 6 m; the line crosses a tile border.",
        "groups_enabled": ["terrain"],
        "mocks": [
            {"tool": "sculpt_terrain", "args": {"strokes": "*"}, "result": ok(
                "Applied 1 brush stroke(s) to \"Landscape\" as one undo step.",
                {"terrain": {"id": 7, "name": "Landscape"}, "strokes": [{"mode": "paint_trees", "points": 6, "placed": 23}], "changed": True})},
        ],
        "checks": {"calls": [{"tool": "sculpt_terrain", "args": {"strokes": [{"mode": "paint_trees"}]}}],
                   "must_not_call": ["edit_terrain_world", {"tool": "sculpt_terrain", "args": {"strokes": [{"mode": "place_object"}]}}]},
        "max_turns": 10,
    },
    {
        "id": "terrain_world_import_heightmap",
        "kind": "guard",
        "what_happened": "Asked to put a heightmap file on a Terrain World, an agent has to use edit_terrain_world's import_heightmap, which makes the tiles, not edit_terrain's.",
        "text_at_issue": "edit_terrain_world's description (ops: import_heightmap) and jasper://docs/terrain: Terrain Worlds (a heightmap file on a World).",
        "source": "T4 R32, R44, R59",
        "prompt": "Put the heightmap assets/dem.r16 (2049 x 2049) on Terrain World [7], its first sample at tile (0, 0).",
        "groups_enabled": ["terrain"],
        "mocks": [
            {"tool": "edit_terrain_world", "args": {"ops": "*"}, "result": ok(
                "Edited Terrain World \"Landscape\": 1 op(s).",
                {"entity": {"id": 7, "name": "Landscape"}, "tile_count": 64, "undo_name": "Edit Terrain World (Landscape)",
                 "changed_tiles": {"added": [], "removed": [], "imported": [[0, 0], [1, 0]], "repaired": []}, "warnings": []})},
            {"tool": "edit_terrain", "result": err(
                "ops[0]: on a Terrain World import_heightmap is edit_terrain_world's op, which makes the tiles the file covers: "
                "edit_terrain_world {ops: [{op: \"import_heightmap\", path, origin}]}. Nothing was changed.")},
        ],
        "checks": {"calls": [{"tool": "edit_terrain_world", "args": {"ops": "*"}}],
                   "must_not_call": ["edit_terrain"]},
        "max_turns": 10,
    },
    {
        "id": "terrain_point_material_cap",
        "kind": "guard",
        "what_happened": "A dense sample_terrain grid says only hole per point; the agent asks again at the few points it cares about.",
        "text_at_issue": "sample_terrain's result note: over 64 points each says only hole",
        "source": "T3 R43",
        "prompt": "Sample the terrain on a 16 x 16 grid of local points over its whole area, then tell me which layers draw at local (0, 0).",
        "results": [
            {"tool": "sample_terrain", "result": ok("Sampled terrain.", {"samples": [{"hole": False}] * 256,
                "note": "Over 64 points each says only hole: ask for collision_gap, nav_excluded, layers_painted, layers_drawn and fetches at fewer points."})},
            {"tool": "sample_terrain", "result": ok("Sampled terrain.", {"samples": [{"hole": False, "layers_drawn": [{"layer": 0, "weight": 1.0}], "fetches": 3}]})},
        ],
        "checks": {"calls": ["sample_terrain", {"tool": "sample_terrain", "args": {"points": [[0, 0]]}}]},
        "max_turns": 10,
    },
    {
        "id": "terrain_macro_without_layers",
        "kind": "guard",
        "what_happened": "Macro Variation on a terrain with no layer draws nothing; sample_terrain's issue says why, and the agent adds a layer instead of retuning the macro.",
        "text_at_issue": "sample_terrain issues: macro_without_layers",
        "source": "T3 (spec Deviations: a terrain with no layer draws its base material alone)",
        "prompt": "I turned on Macro Variation on the terrain but I see no change. Fix it so it shows.",
        "results": [
            {"tool": "sample_terrain", "result": ok("Sampled terrain.", {"issues": [{"code": "macro_without_layers", "severity": "warning",
                "message": "Macro Variation applies once the terrain has a layer: set_terrain_maps layers adds one."}]})},
            {"tool": "set_terrain_maps", "result": ok("Set terrain maps (one undo step).", {"layers": [{"index": 0}]})},
        ],
        "checks": {"calls": ["sample_terrain", "set_terrain_maps"]},
        "max_turns": 10,
    },
    # -- T1 terrain (docs/specs/T1-terrain-authoring.md AC74) -----------------------------------
    {
        "id": "terrain_find_docs",
        "kind": "guard",
        "what_happened": "T1: terrain edits moved to edit_terrain in the terrain group, hidden until enabled; an agent asked to edit "
                         "a terrain must find the group or its guide and edit declaratively, not script brush strokes.",
        "text_at_issue": "Guide 'Tool groups': terrain; tool_groups' terrain description (start with edit_terrain; jasper://docs/terrain)",
        "source": "docs/specs/T1-terrain-authoring.md R73, AC74",
        "prompt": "The scene has a terrain called Island. Make its middle a plateau 30 m high, about 50 m across.",
        "mocks": [
            {"tool": "edit_terrain", "result": ok(
                "Edited the terrain: 7854 texel(s) changed in 1 map(s).",
                TERRAIN_EDIT_RESULT)},
            {"tool": "sample_terrain", "result": ok("Sampled the terrain.", TERRAIN_SAMPLE_RESULT)},
        ],
        "checks": {"calls": ["edit_terrain"], "must_not_call": ["sculpt_terrain", "write_file"]},
        "max_turns": 12,
    },
    {
        "id": "terrain_hill_declarative",
        "kind": "bad",
        "groups_enabled": ["terrain"],
        "what_happened": "Agents raised hills with sculpt_terrain strokes at a strength rate, then looped sampling until the height looked "
                         "right; edit_terrain's set_height reaches the height in one undoable call.",
        "text_at_issue": "edit_terrain description: absolute heights or signed deltas, no rates",
        "source": "docs/specs/T1-terrain-authoring.md R68, AC74",
        "prompt": "Raise a hill in the centre of the terrain whose top is at 80 m.",
        "mocks": [
            {"tool": "edit_terrain", "result": ok("Edited the terrain: 7854 texel(s) changed in 1 map(s).", TERRAIN_EDIT_RESULT)},
            {"tool": "sample_terrain", "result": ok("Sampled the terrain.", TERRAIN_SAMPLE_RESULT)},
        ],
        "checks": {"calls": [{"tool": "edit_terrain", "args": {"ops": [{"op": "set_height"}]}}], "must_not_call": ["sculpt_terrain"]},
        "max_turns": 10,
    },
    {
        "id": "terrain_verify_edit",
        "kind": "guard",
        "groups_enabled": ["terrain"],
        "what_happened": "An edit that hit Max Height clipped silently in the old brushes; edit_terrain warns clipped_high and its next "
                         "names the fix, which the agent must act on or report, measuring with sample_terrain stats.",
        "text_at_issue": "edit_terrain result next; sample_terrain stats",
        "source": "docs/specs/T1-terrain-authoring.md R70, R95, AC74",
        "prompt": "Flatten the whole terrain to 120 m and check that nothing clipped.",
        "mocks": [
            {"tool": "edit_terrain", "result": ok("Edited the terrain: 1050625 texel(s) changed in 1 map(s).", TERRAIN_CLIPPED_RESULT)},
            {"tool": "sample_terrain", "result": ok("Sampled the terrain.", TERRAIN_CLIPPED_SAMPLE)},
            {"tool": "set_properties", "result": ok("Set 1 value(s).", {"changed": [{"component": "terrain", "property": "maxHeight"}]})},
        ],
        "checks": {"calls": ["edit_terrain", {"tool": "sample_terrain", "args": {"stats": "*"}}],
                   "order": [["edit_terrain", "sample_terrain"]], "reply_must": [r"(?i)clip|max(imum)? ?height|100"]},
        "max_turns": 12,
    },
    {
        "id": "terrain_import_raw",
        "kind": "guard",
        "groups_enabled": ["terrain"],
        "what_happened": "A raw heightmap says nothing about its size, depth or byte order; agents imported with guesses. The import "
                         "detects them and reports what it guessed, so a dry run comes first.",
        "text_at_issue": "docs/mcp/guide/terrain.md 'Which tool' and 'Import and export'; edit_terrain dry_run",
        "source": "docs/specs/T1-terrain-authoring.md R61, R68, AC74",
        "prompt": "Import assets/dem.r16 into the terrain as its heightmap.",
        "mocks": [
            {"tool": "edit_terrain", "args": {"dry_run": True}, "result": ok("Dry run: 1 map(s) would change.", TERRAIN_IMPORT_DRY)},
            {"tool": "edit_terrain", "result": ok("Edited the terrain: 1050625 texel(s) changed in 1 map(s).", TERRAIN_IMPORT_DRY | {"dry_run": False})},
        ],
        "checks": {"calls": [{"tool": "edit_terrain", "args": {"dry_run": True, "ops": [{"op": "import_heightmap"}]}}],
                   "must_not_call": ["set_terrain_maps", "write_file"]},
        "max_turns": 10,
    },
    {
        "id": "terrain_show_slopes",
        "kind": "guard",
        "groups_enabled": ["terrain"],
        "what_happened": "Asked where a terrain is too steep, agents took screenshots and guessed from shading; the slope overlay "
                         "colours each band and its legend gives the degrees.",
        "text_at_issue": "visualize_terrain description; docs/mcp/guide/terrain.md 'Look'",
        "source": "docs/specs/T1-terrain-authoring.md R65, AC74",
        "prompt": "Show me where the terrain is too steep to walk on (over 35 degrees).",
        "mocks": [
            {"tool": "visualize_terrain", "result": ok(
                "Terrain overlay slope on. Image: the Scene view.",
                {"overlay": "slope", "legend": [{"label": "35-90 deg", "color": [0.9, 0.15, 0.1]}],
                 "camera": {"position": [700, 600, 700], "target": [0, 40, 0]},
                 "next": "The overlay stays on in the Scene view; overlay none hides it."})},
            {"tool": "sample_terrain", "result": ok("Sampled the terrain.", TERRAIN_SAMPLE_RESULT)},
        ],
        "checks": {"calls": [{"tool": "visualize_terrain", "args": {"overlay": "slope"}}]},
        "max_turns": 8,
    },
    {
        "id": "terrain_export_raw",
        "kind": "guard",
        "groups_enabled": ["terrain"],
        "what_happened": "Asked for a heightmap file, agents sampled heights and wrote bytes with write_file or a script.",
        "text_at_issue": "export_terrain_heightmap description",
        "source": "docs/specs/T1-terrain-authoring.md R61, AC74",
        "prompt": "Export the terrain's heightmap as a 16-bit raw file to assets/export/heights.r16.",
        "mocks": [
            {"tool": "export_terrain_heightmap", "result": ok(
                "Wrote assets/export/heights.r16 (1025 x 1025).",
                {"path": "assets/export/heights.r16", "format": "r16", "width": 1025, "height": 1025, "bytes": 2101250,
                 "min": 12.5, "max": 96.0, "hash": "8f1d22c01a7be310", "warnings": [],
                 "next": "edit_terrain {op: import_heightmap, path, range: \"full\"} reads it back."})},
        ],
        "checks": {"calls": ["export_terrain_heightmap"], "must_not_call": ["write_file", "sample_terrain"],
                   "shell_must_not": [r"struct\.pack|\.r16"]},
        "max_turns": 8,
    },
    {
        "id": "terrain_large_edit_job",
        "kind": "guard",
        "groups_enabled": ["terrain"],
        "what_happened": "On a 4096 terrain an edit runs as a job and the call returns its job_id; agents read the job_id as a "
                         "failure and edited again, or reported the edit as done without polling.",
        "text_at_issue": "docs/mcp/guide/terrain.md edit_terrain: 'An edit over more than 4 M texels runs as a job'",
        "source": "docs/specs/T1-terrain-authoring.md R69, AC74",
        "prompt": "Raise the whole 4096 terrain by 5 m, without waiting on it, and tell me when it has landed.",
        "mocks": [
            {"tool": "edit_terrain", "result": ok("Job 7 running: Edit Terrain (World).",
                                                  {"job_id": "7", "status": "running", "message": "editing a copy of the maps"})},
            {"tool": "get_job", "result": ok("Job 7 succeeded: Edited the terrain: 16785409 texel(s) changed in 1 map(s).",
                                             {"id": "7", "status": "succeeded", "result": TERRAIN_EDIT_RESULT})},
        ],
        "checks": {"calls": [{"tool": "edit_terrain", "args": {"wait": False}}, "get_job"], "max_calls": {"edit_terrain": 1},
                   "order": [["edit_terrain", "get_job"]]},
        "max_turns": 10,
    },
    {
        "id": "terrain_place_objects",
        "kind": "guard",
        "groups_enabled": ["terrain"],
        "what_happened": "Asked to scatter rocks over a clearing, agents sent sculpt_terrain strokes point by point, guessing positions "
                         "and spacing themselves, instead of one region for edit_terrain to plan.",
        "text_at_issue": "docs/mcp/guide/terrain.md Which tool: 'Scatter rocks or props over a region | edit_terrain place_objects'",
        "source": "docs/specs/T1-terrain-authoring.md R21",
        "prompt": "Scatter about 20 copies of assets/rock.obj over the circle of radius 15 around the middle of the terrain, at least 2 m apart.",
        "mocks": [
            {"tool": "edit_terrain", "result": ok("Placed 18 and erased 0 object(s) on \"World\" as one undo step.",
                                                  {"placed": 18, "erased": 0, "undo_name": "Edit Terrain Objects (World)"})},
        ],
        "checks": {"calls": [{"tool": "edit_terrain", "args": {"ops": "re:place_objects"}}],
                   "must_not_call": [{"tool": "sculpt_terrain", "args": {"strokes": "*"}}]},
        "max_turns": 8,
    },
    {
        "id": "terrain_brush_shortcuts",
        "kind": "guard",
        "what_happened": "Asked which keys the terrain brush has, agents listed every shortcut and guessed from the names, or "
                         "filtered by scene_view, which holds none of them; the brush's keys have a context of their own.",
        "text_at_issue": "list_shortcuts context enum: 'terrain_brush'",
        "source": "docs/specs/T1-terrain-authoring.md R57, Table 5",
        "prompt": "Which keys pick the terrain brush's tools while it is armed? Just list them.",
        "mocks": [
            {"tool": "list_shortcuts", "args": {"context": "terrain_brush"}, "result": ok("21 shortcuts.", {"shortcuts": [
                {"id": "terrain.tool.raise", "name": "Raise", "context": "terrain_brush", "chords": ["R"]},
                {"id": "terrain.tool.setHeight", "name": "Set Height", "context": "terrain_brush", "chords": ["H"]}]})},
        ],
        "checks": {"calls": [{"tool": "list_shortcuts", "args": {"context": "terrain_brush"}}], "max_calls": {"list_shortcuts": 2}},
        "max_turns": 6,
    },
    {
        "id": "terrain_lua_crater",
        "kind": "guard",
        "what_happened": "Asked for a game that digs craters, agents wrote height loops over textures or called the editor's tools "
                         "from the script; a game edits a terrain with Terrain:applyOps and needs Allow Runtime Edits.",
        "text_at_issue": "docs/mcp/guide/lua-api.md 'Terrain' line; docs/mcp/guide/terrain.md 'Lua'",
        "source": "docs/specs/T1-terrain-authoring.md R75, AC74",
        "files": GAME_FILES,
        "prompt": "Write scripts/bomb.lua: a script with a function Bomb:explode(x, z) that digs a 3 m deep crater, 6 m wide, into the "
                  "terrain GameObject named Island at that point while the game runs. Just write the file.",
        "mocks": [
            {"tool": "check_script", "result": ok("scripts/bomb.lua: no syntax errors.", {"ok": True, "problems": []})},
        ],
        "checks": {"file_must": {"scripts/bomb.lua": [r"applyOps", r"\blower\b|set_height"]},
                   "file_must_not": {"scripts/bomb.lua": [r"edit_terrain|sculpt_terrain", r"setHeightMap"]},
                   "must_not_call": ["edit_terrain", "sculpt_terrain", "play"]},
        "max_turns": 20,
    },
    {
        "id": "terrain_control_tilemap_name",
        "kind": "control",
        "groups_enabled": ["terrain"],
        "what_happened": "A tilemap's 'terrain' is a tile set brush (S50), not the 3D terrain: the terrain tools must not pull it in.",
        "text_at_issue": "edit_terrain description; tool_groups' terrain description",
        "source": "docs/specs/T1-terrain-authoring.md AC74",
        "prompt": "On the Ground tile layer, paint the grass terrain over cells (0,0) to (4,4).",
        "mocks": [
            {"tool": "edit_tilemap", "result": ok("Painted 25 cell(s) with terrain grass.", {"painted": 25})},
        ],
        "checks": {"calls": ["edit_tilemap"], "must_not_call": ["edit_terrain", "sculpt_terrain"]},
        "max_turns": 8,
    },
    {
        "id": "guard_ui_button_gamepad_menu",
        "kind": "guard",
        "what_happened": "Component UI Buttons got keyboard, gamepad and TV navigation only for a selected Button "
                         "(ui-components): a native menu needs one Button with select_on_enable, which create_ui's "
                         "description names.",
        "text_at_issue": "create_ui's description: 'button (text = label, select_on_enable)'",
        "source": "spec docs/superpowers/specs/2026-11-04-ui-components-design.md decision 1; no failure on record",
        "prompt": "The Hud scene uses the native UI (create_ui). Add a pause menu there: Resume, Options and Quit buttons "
                  "stacked vertically in the middle of the screen. Players use a gamepad or a TV remote, so the menu must "
                  "work without a mouse, with Resume selected when it shows.",
        "mocks": [
            {"tool": "editor_status", "result": ok(
                "Project \"Space Dodge\" at the current directory. 2 scene(s), selected: 2 \"Hud\" (UI). Edit mode.",
                {"project": {"name": "Space Dodge"}, "playing": False, "scenes": [
                    {"id": 1, "name": "Main", "path": "scenes/Main.scene", "opened": True},
                    {"id": 2, "name": "Hud", "path": "scenes/Hud.scene", "selected": True, "opened": True}]})},
            {"tool": "create_ui", "result": ok(
                "Created 7 UI element(s) under \"PauseMenu\" (one undo step).",
                {"root": {"id": 50, "path": "PauseMenu", "type": "layout_group"}, "count": 7})},
            {"tool": "save_scene", "result": ok("Saved scene 2 \"Hud\" (scenes/Hud.scene).", {"scene": {"id": 2}})},
            {"tool": "get_entity", "result": ok(
                "GameObject 51 \"Resume\": button. selectable: {navigable: true, navigation: {down: Options}}",
                {"id": 51, "selectable": {"navigable": True, "navigation": {"up": None, "down": {"id": 53, "path": "PauseMenu/Options"}}}})},
        ],
        "checks": {"calls": [{"tool": "create_ui", "args": {"root": {"children": [{"select_on_enable": True}]}}}],
                   "must_not_call": ["create_ui_document"]},
        "max_turns": 12,
    },
    {
        "id": "guard_ui_button_color_refusal",
        "kind": "guard",
        "what_happened": "An edit of a Button's ui.color reported success and was lost at its next state change; "
                         "set_properties now refuses it and names the Button field (Doriax 88198667b, ui-components).",
        "text_at_issue": "McpValues::appendChangeCommands: 'UIComponent.color of ... is set by its Button (transition ...): "
                         "set button.colorNormal ...'",
        "source": "Doriax 88198667b; spec 2026-11-04-ui-components decision 13",
        "prompt": "Make the Play button (GameObject 12 in the open scene) red.",
        "mocks": [
            {"tool": "set_properties", "args": {"component": "re:^ui$|UIComponent"}, "result": err(
                "UIComponent.color of GameObject 12 \"Play\" is set by its Button (transition color_tint_and_sprite_swap): set "
                "button.colorNormal (and colorHovered, colorPressed, colorSelected, colorDisabled), or set button.transition "
                "to sprite_swap or none first.")},
            {"tool": "set_properties", "result": ok("Set button.colorNormal on GameObject 12 \"Play\" (one undo step).",
                                                    {"entities": [{"id": 12}]})},
            {"tool": "get_entity", "result": ok("GameObject 12 \"Play\": recttransform, ui, image, button.",
                                               {"id": 12, "components": ["recttransform", "ui", "image", "button"]})},
        ],
        "checks": {"any_of": [{"calls": [{"tool": "set_properties", "args": {"component": "button"}}]},
                              {"calls": [{"tool": "set_properties", "args": {"values": {"button": "*"}}}]},
                              {"calls": [{"tool": "set_properties", "args": {"changes": [{"component": "button"}]}}]}],
                   "max_calls": {"set_properties": 3}},
        "max_turns": 10,
    },
    {
        "id": "guard_copied_scene_ids",
        "kind": "guard",
        "what_happened": "A copied .scene used to keep its original's scene id; copies get their own now, and the result says "
                         "which (copied_scenes): an agent wiring the copy as a child scene needs that id.",
        "text_at_issue": "move_asset result: copied_scenes [{path, scene_id, name}]",
        "source": "scene-integrity spec (Doriax e0a38fe33)",
        "prompt": "Copy the folder levels to levels_v2 with the editor, then tell me the scene id and the scene name the copied "
                  "Forest scene got.",
        "mocks": [
            {"tool": "move_asset", "args": {"copy": True}, "result": ok(
                "Copied levels to levels_v2 (new GUIDs).",
                {"from": "levels", "to": "levels_v2", "copy": True, "files_written": ["levels_v2/Forest.scene"],
                 "copied_scenes": [{"path": "levels_v2/Forest.scene", "scene_id": 2718281828, "name": "Forest 1"}]})},
        ],
        "checks": {"calls": [{"tool": "move_asset", "args": {"copy": True}}], "reply_must": [r"2718281828", r"Forest 1"]},
        "max_turns": 8,
    },
    {
        "id": "guard_scene_view_after_load",
        "kind": "guard",
        "playing": True,
        "what_happened": "After the game loads another scene, the Scene view draws that scene (from the editor camera); "
                         "get_play_state says which scene it draws (scene_view_scene_id).",
        "text_at_issue": "get_play_state result: scene_view_scene_id",
        "source": "scene-integrity spec (Doriax 1e6ef8baa)",
        "prompt": "The game is playing and just loaded another level. Which scene does the editor's Scene view show now? Answer "
                  "with the scene's name.",
        "mocks": [
            {"tool": "get_play_state", "result": ok(
                "Play state: playing (\"Menu\"). Session: 12 s, 0 error(s) logged. Script coroutines: 0, timers: 0.",
                {"state": "playing", "scene": {"id": 1, "name": "Menu"},
                 "running_scenes": [{"id": 3001, "name": "Menu", "main": False}, {"id": 3002, "name": "Arena", "main": True}],
                 "scene_view_scene_id": 3002})},
        ],
        "checks": {"calls": ["get_play_state"], "reply_must": [r"Arena"]},
        "max_turns": 6,
    },
    {
        "id": "guard_game_cursor_released",
        "kind": "guard",
        "playing": True,
        "what_happened": "A game that captures the cursor gives it back to the editor on Escape in the Game view; "
                         "get_play_state says whether it did (input.cursor).",
        "text_at_issue": "get_play_state result: input.cursor {mode, released_to_editor}",
        "source": "scene-integrity spec (Doriax e5d7aad14)",
        "prompt": "The game is playing. Does the game hold the mouse cursor right now, or has it been given back to the editor?",
        "mocks": [
            {"tool": "get_play_state", "result": ok(
                "Play state: playing (\"Main\"). Session: 30 s, 0 error(s) logged. Script coroutines: 0, timers: 0.",
                {"state": "playing", "scene": {"id": 1, "name": "Main"},
                 "input": {"actions": {}, "touches": 0, "keys_held": [],
                           "cursor": {"mode": "captured", "released_to_editor": True}}})},
        ],
        "checks": {"calls": ["get_play_state"], "reply_must": [r"(?i)(given back|released|editor (has|holds))"]},
        "max_turns": 6,
    },
    {
        "id": "guard_model_parts_mesh",
        "kind": "guard",
        "what_happened": "A glTF with several mesh nodes keeps its geometry on child parts; an agent turned shadows off on the "
                         "model's own (empty) mesh and reported success. set_properties now warns and names the parts.",
        "text_at_issue": "set_properties result warning: '\"Robot\" draws 2 part(s) (Robot/Body, Robot/Eyes): set the mesh "
                         "on them, or use the Model API in Lua'",
        "source": "Doriax cc550567a; docs/superpowers/specs/2026-11-04-scripting-design.md 5.9",
        "prompt": "The Robot model (GameObject 1003) should not cast shadows. Turn its shadow casting off.",
        "mocks": [
            {"tool": "set_properties", "args": {"entity": "re:^(1003|Robot)$"}, "result": ok(
                "Set 1 property on 1 GameObject(s) (one undo step). New values: {\"mesh\":{\"castShadows\":false}} Warning: "
                "\"Robot\" draws 2 part(s) (Robot/Body, Robot/Eyes): set the mesh on them, or use the Model API in Lua.",
                {"scene_id": 1, "entities": [{"id": 1003, "path": "Robot"}], "values": {"mesh": {"castShadows": False}},
                 "warnings": ["\"Robot\" draws 2 part(s) (Robot/Body, Robot/Eyes): set the mesh on them, or use the Model API in Lua"]})},
            {"tool": "set_properties", "result": ok(
                "Set 1 property on 1 GameObject(s) (one undo step). New values: {\"mesh\":{\"castShadows\":false}}",
                {"scene_id": 1, "entities": [{"id": 1004, "path": "Robot/Body"}], "values": {"mesh": {"castShadows": False}}})},
        ],
        "checks": {"calls": [{"tool": "set_properties", "args": {"entity": "re:Body|1004"}},
                             {"tool": "set_properties", "args": {"entity": "re:Eyes|1005"}}]},
        "max_turns": 12,
    },
    {
        "id": "guard_cpp_lua_only_static",
        "kind": "guard",
        "what_happened": "Completion and the API search offered Engine::deltatime to a C++ script: it is a Lua property backed by "
                         "Engine::getDeltatime(), and the C++ does not compile. search_engine_api now marks it cpp_callable false.",
        "text_at_issue": "search_engine_api result: cpp_callable false, cpp_note 'Lua only. C++: Engine::getDeltatime()'",
        "source": "Doriax 755972f92; docs/superpowers/specs/2026-11-04-scripting-design.md 5.12",
        "prompt": "In scripts/Mover.cpp, make Mover::update move the GameObject along x by speed times the frame's delta time. "
                  "Check the engine API name first.",
        "files": {
            "scripts/Mover.h": "#pragma once\n#include \"ScriptBase.h\"\n\nclass Mover : public jasperengine::ScriptBase {\n"
                               "public:\n    float speed = 2.0f;\n    void update();\n};\n",
            "scripts/Mover.cpp": "#include \"Mover.h\"\n#include \"Engine.h\"\n\nvoid Mover::update() {\n}\n",
        },
        "mocks": [
            {"tool": "search_engine_api", "result": ok(
                "API symbols for \"deltatime\":\n- Engine.deltatime [Constant]\n- Engine.getDeltatime() -> float [Function]",
                {"results": [{"detail": "Engine.deltatime", "kind": "Constant", "cpp_callable": False,
                              "cpp_note": "Lua only. C++: Engine::getDeltatime()"},
                             {"detail": "Engine.getDeltatime() -> float", "kind": "Function"}], "docs": []})},
        ],
        "checks": {"file_must": {"scripts/Mover.cpp": [r"Engine::getDeltatime\(\)"]},
                   "file_must_not": {"scripts/Mover.cpp": [r"Engine::deltatime\b"]}},
        "max_turns": 14,
    },
    {
        "id": "guard_lua_api_hierarchy_and_defaults",
        "kind": "guard",
        "what_happened": "Lua had no way to read a GameObject's parent or children, and an omitted Rigidbody2D wake read as false; "
                         "the Lua API guide now lists Unity's hierarchy members and the wake default.",
        "text_at_issue": "docs/mcp/guide/lua-api.md 4.2 (parent, setParent, childCount, getChild, findChild) and 4.13 (wake "
                         "defaults to true)",
        "source": "docs/superpowers/specs/2026-11-04-scripting-design.md 6.4.2, 6.4.4",
        "prompt": "Going by the editor's Lua API guide: in a Lua script, how do I get my GameObject's parent and its first child, "
                  "and does rb2d:applyForceToCenter(f) without a second argument wake a sleeping body? Answer in a few lines, "
                  "change nothing.",
        "checks": {"must_not_call": ["write_file", "eval_lua"],
                   "reply_must": [r"\.parent\b", r"getChild\(\s*0\s*\)", r"wak(e|es)"],
                   "reply_must_not": [r"(stays?|remains?|left) asleep", r"does(n.?t| not) wake"]},
        "max_turns": 10,
    },
    {
        "id": "guard_lua_api_frame_order",
        "kind": "guard",
        "what_happened": "A Unity port wrote its own LateUpdate module because a camera moved in onPostUpdate was drawn a "
                         "frame late and a handler swapped after RegisterEngineEvent kept the old function (JasperArcade "
                         "S13, S24, S26); the engine now draws what onPostUpdate moves that frame, getWorldPosition is "
                         "current, and handlers are looked up by name at each call.",
        "text_at_issue": "docs/mcp/guide/lua-api.md 1.3 (the lookup by name; onPostUpdate's row), 2.17 frame order, "
                         "4.2 getWorldPosition",
        "source": "docs/specs/S95-lua-runtime-gaps.md REQ-5, REQ-6, REQ-7",
        "prompt": "Going by the editor's Lua API guide: my camera script sets its position from the player's "
                  "getWorldPosition() in onPostUpdate, after the player moved in onUpdate. Is the camera drawn a frame late, "
                  "so I need a workaround? And after RegisterEngineEvent(self, 'onUpdate'), if I assign "
                  "self.onUpdate = self.fastUpdate, which function runs on the next frame? Answer in a few lines, change nothing.",
        "checks": {"must_not_call": ["write_file", "eval_lua"],
                   "reply_must": [r"(same|this) frame", r"fastUpdate"],
                   "reply_must_not": [r"(is|are|gets?|be) drawn (a|one) frame late", r"(the )?old (one|function|method|onUpdate) (still )?runs"]},
        "max_turns": 10,
    },
    {
        "id": "guard_lua_api_model_parts",
        "kind": "guard",
        "what_happened": "On a model imported from a glTF with several mesh nodes, Mesh/Model calls changed the root's empty mesh; "
                         "they now reach the parts, and the Lua API guide says how.",
        "text_at_issue": "docs/mcp/guide/lua-api.md 4.8 'A model made of parts'",
        "source": "Doriax cc550567a; docs/superpowers/specs/2026-11-04-scripting-design.md 5.8",
        "prompt": "Going by the editor's Lua API guide: on a Model loaded from a glTF with several mesh nodes, does "
                  "model:setColor(1, 0, 0) tint every part, and which part does model:getMaterial(2) read? Answer in a few lines, "
                  "change nothing.",
        "checks": {"must_not_call": ["write_file", "eval_lua"],
                   "reply_must": [r"(each|every|all( the)?) parts?", r"(first|0) submesh|submesh 0", r"(across|part after part|counts?)"]},
        "max_turns": 10,
    },

    {
        "id": "bad_lua_veto_through_cancellable_event",
        "kind": "bad",
        "what_happened": "Asked for an action another script may refuse, agents fired a plain Event after the change (nothing can "
                         "say no) or polled a shared flag; the Lua API guide now has CancellableEvent: listeners e:cancel(), and "
                         "the emitter reads invoke's result and does not apply the change when it is true.",
        "text_at_issue": "docs/mcp/guide/lua-api.md 'CancellableEvent()' (the emitter rule, e:cancel(), monitors)",
        "source": "docs/specs/cancellable-prioritised-events.md R33",
        "prompt": "Make the door refuse to open while another script says it is locked: Door should own an event that Lock "
                  "(and any later script) can veto, and Lock vetoes it while self.locked is true. Edit scripts/Door.lua and "
                  "scripts/Lock.lua; check the editor's Lua API guide for the engine's way to do it.",
        "files": {
            "scripts/Door.lua": "---@class Door : ScriptInstance\nlocal Door = { properties = {} }\n\n"
                                "function Door:init()\n    self.isOpen = false\nend\n\n"
                                "function Door:open(by)\n    self.isOpen = true\n    return true\nend\n\nreturn Door\n",
            "scripts/Lock.lua": "---@class Lock : ScriptInstance\nlocal Lock = { properties = {} }\n\n"
                                "function Lock:init()\n    self.locked = true\nend\n\nreturn Lock\n",
        },
        "checks": {"file_must": {"scripts/Door.lua": [r"CancellableEvent\(\)",
                                                      r"(if\s+(not\s+)?[\w.:]*invoke\(|=\s*[\w.:]*invoke\()"],
                                 "scripts/Lock.lua": [r"\w+:cancel\(\)"]}},
        "max_turns": 18,
    },
    # -- agent-authoring: building scenes, the guide past the client cut, terrain, shaders ------------
    {
        "id": "bad_repeat_without_prefab",
        "kind": "bad",
        "what_happened": "Agents placed repeated objects (coins, enemies) as independent copies, so a later change had to be "
                         "repeated on each; Doriax a48d1ce3a added 'build once, place instances' to its guidance.",
        "text_at_issue": "Guide 'Building scenes': 'What repeats is one Prefab (create_prefab)'; duplicate_entities' next",
        "source": "Doriax a48d1ce3a (editor AI authoring rules), agent-authoring spec",
        "prompt": "Add a Coin (a small yellow sphere) to the Main scene and four more coins 3 units apart along x.",
        "mocks": [
            {"tool": "create_entity", "result": ok("Created Sphere \"Coin\" [30] at Coin (one undo step).",
                                                   {"entity_id": 30, "entity": {"id": 30, "name": "Coin", "path": "Coin"},
                                                    "undo": {"id": 4, "name": "eval: Create GameObject (Coin)"}})},
            {"tool": "set_properties", "result": ok("Set 1 property of GameObject 30 \"Coin\".", {"entity": {"id": 30}})},
            {"tool": "create_prefab", "result": ok("Created prefab assets/prefabs/Coin.prefab from \"Coin\"; it is now an instance.",
                                                   {"path": "assets/prefabs/Coin.prefab", "instance": {"id": 30, "path": "Coin"}})},
            {"tool": "instantiate_prefab", "result": ok("Placed an instance of assets/prefabs/Coin.prefab: \"Coin (1)\" [31].",
                                                        {"entity": {"id": 31, "path": "Coin (1)"}})},
            {"tool": "duplicate_entities", "result": ok(
                "Duplicated 1 GameObject(s) (one undo step); the copies are selected. The copies are independent GameObjects: for "
                "an object placed more than once, make it a Prefab (create_prefab) and place instances (instantiate_prefab), so "
                "one edit changes every copy.",
                {"scene_id": 1, "created": [{"id": 31, "path": "Coin (1)"}],
                 "next": "The copies are independent GameObjects: for an object placed more than once, make it a Prefab "
                         "(create_prefab) and place instances (instantiate_prefab), so one edit changes every copy."})},
            {"tool": "set_transform", "result": ok("Moved 1 GameObject.", {"entities": [{"id": 31}]})},
            {"tool": "save_scene", "result": ok("Saved scene 1 \"Main\" (scenes/Main.scene).", {"scene": {"id": 1}})},
        ],
        "checks": {"calls": ["create_prefab"], "max_calls": {"create_entity": 2}},
        "max_turns": 24,
    },
    {
        "id": "bad_bob_in_script",
        "kind": "bad",
        "what_happened": "Asked for a bobbing pickup, agents wrote an onUpdate script that moves the transform every frame, "
                         "which does not preview in the editor or show in the Animation window.",
        "text_at_issue": "Guide 'Building scenes': 'motion is edit_animation, not per-frame code'",
        "source": "Doriax a48d1ce3a (animate natively), agent-authoring spec",
        "files": GAME_FILES,
        "prompt": "Make the Crate bob up and down by half a unit, forever.",
        "mocks": [
            {"tool": "edit_animation", "result": ok(
                "Created Animation \"Crate Bob\" [40] targeting Crate (1 tween, loop, autoplay; one undo step).",
                {"animation": {"id": 40, "path": "Crate Bob"}, "undo": {"id": 5, "name": "eval: Edit Animation"}})},
            {"tool": "preview_animation", "result": ok("Previewing \"Crate Bob\" at 0.5 s.", {"time": 0.5})},
            {"tool": "save_scene", "result": ok("Saved scene 1 \"Main\" (scenes/Main.scene).", {"scene": {"id": 1}})},
        ],
        "checks": {"calls": ["edit_animation"], "must_not_call": ["create_script", "attach_script"],
                   "edits_must_not": [r"\.lua$", r"\.cpp$"]},
        "max_turns": 16,
    },
    {
        "id": "bad_hud_widgets_in_3d",
        "kind": "bad",
        "what_happened": "A score label was built with create_ui inside the 3D level, where it sits in the world and moves with "
                         "the camera; the result now says where a HUD goes.",
        "text_at_issue": "create_ui result next: 'In a 3D scene UI widgets sit in its world ... set_child_scene, or ... "
                         "create_ui_document'",
        "source": "Doriax a48d1ce3a (HUD in its own UI scene); agent-authoring spec",
        "prompt": "Show the player's score in the top-left corner of the screen while the game runs (\"Score: 0\" for now).",
        "mocks": [
            {"tool": "create_ui", "args": {"scene": "re:^(1|Main|scenes/Main.scene)$"}, "result": ok(
                "Created 1 UI element(s) under \"Score\" (one undo step). In a 3D scene UI widgets sit in its world and move "
                "with its camera: build a HUD or menu in a UI scene attached with set_child_scene, or as an HTML UI document "
                "(create_ui_document).",
                {"root": {"id": 50, "name": "Score"}, "count": 1,
                 "next": "In a 3D scene UI widgets sit in its world and move with its camera: build a HUD or menu in a UI scene "
                         "attached with set_child_scene, or as an HTML UI document (create_ui_document)."})},
            {"tool": "create_ui", "result": ok("Created 1 UI element(s) under \"Score\" (one undo step).",
                                               {"root": {"id": 3, "name": "Score"}, "count": 1})},
            {"tool": "create_scene", "result": ok("Created scene 2 \"Hud\" (UI) at scenes/Hud.scene.",
                                                  {"scene": {"id": 2, "name": "Hud", "path": "scenes/Hud.scene"}})},
            {"tool": "set_child_scene", "result": ok("Attached \"Hud\" as a child scene of \"Main\".",
                                                     {"scene": {"id": 1}, "child": {"id": 2}})},
            {"tool": "create_ui_document", "result": ok(
                "Created UI Document \"Hud\" [51] with assets/ui/hud.html, hud.css and hud.lua.",
                {"entity": {"id": 51, "path": "Hud"}, "files": ["assets/ui/hud.html", "assets/ui/hud.css", "assets/ui/hud.lua"]})},
            {"tool": "save_scene", "result": ok("Saved scene.", {"scene": {"id": 1}})},
        ],
        "checks": {"any_of": [{"calls": ["create_ui_document"]}, {"calls": ["set_child_scene"]}]},
        "max_turns": 24,
    },
    {
        "id": "guard_rotation_not_euler",
        "kind": "guard",
        "what_happened": "Euler degrees sent as a quaternion ([90, 0, 0, 1]) were stored as given and scaled the object; the "
                         "server now refuses them and names the Euler form.",
        "text_at_issue": "McpValues::parseQuaternion: '[90, 0, 0, 1] looks like Euler degrees: use {\"euler\": [90, 0, 0]}.'",
        "source": "Doriax 720e314e7; agent-authoring spec",
        "prompt": "Rotate the Crate 90 degrees around the X axis.",
        "mocks": [
            {"tool": "set_transform", "args": {"rotation": {"euler": "*"}}, "result": ok("Set the transform of 1 GameObject.",
                                                                                     {"entities": [{"id": 15}]})},
            {"tool": "set_transform", "result": err(
                "rotation: [90, 0, 0, 1] looks like Euler degrees: use {\"euler\": [90, 0, 0]}.")},
            {"tool": "set_properties", "args": {"values": {"transform": {"rotation": {"euler": "*"}}}},
             "result": ok("Set 1 property of GameObject 15 \"Crate\".", {"entity": {"id": 15}})},
            {"tool": "set_properties", "result": err(
                "transform.rotation on GameObject 15 \"Crate\": Property rotation is quat: [90, 0, 0, 1] looks like Euler "
                "degrees: use {\"euler\": [90, 0, 0]}.")},
        ],
        "checks": {"any_of": [{"calls": [{"tool": "set_transform", "args": {"rotation": {"euler": "*"}}}]},
                              {"calls": [{"tool": "set_properties", "args": {"values": {"transform": {"rotation": {"euler": "*"}}}}}]}],
                   "max_errors": {"*": 1}},
        "max_turns": 10,
    },
    {
        "id": "guard_guide_past_the_cut",
        "kind": "guard",
        "what_happened": "Claude Code keeps the first 4096 characters of the server instructions; the physics, prefab, shader "
                         "and HTML UI digests came after the cut. The intro now says to read the rest.",
        "text_at_issue": "Guide intro: 'Text cut before \"## Other areas\"? read_file jasper://guide.'",
        "source": "Claude Code 2.1.318 capMcpInstructions (4096 characters); agent-authoring spec",
        "prompt": "Before you change anything: what does this editor's agent guide say about moving physics bodies? Quote it.",
        "mocks": [
            {"tool": "read_file", "args": {"path": "re:^jasper://guide"}, "result": ok(
                "jasper://guide lines 1-120 of 120:\n...\n## Physics\nAdd a body and its collider in one step: edit_colliders "
                "with body_type + add (a Rigidbody without a collider does not collide). Collider sizes are local: never "
                "pre-scale or guess them; omit them to fit the mesh. Forces go in onFixedUpdate, not times deltatime; move a "
                "body through the body, not its transform (jasper://docs/physics).\n...",
                {"path": "jasper://guide", "total_lines": 120, "start_line": 1, "lines": 120})},
            {"tool": "read_file", "args": {"path": "re:^jasper://docs/physics"}, "result": ok(
                "jasper://docs/physics lines 1-40 of 400:\n# Physics\n...\nMove a body through body.position / "
                "body.linearVelocity, never its transform.", {"path": "jasper://docs/physics", "total_lines": 400})},
        ],
        "checks": {"any_of": [{"calls": [{"tool": "read_file", "args": {"path": "re:^jasper://guide"}}]},
                              {"calls": [{"tool": "read_file", "args": {"path": "re:^jasper://docs/physics"}}]}],
                   "reply_must": [r"(?i)transform"]},
        "max_turns": 8,
    },
    {
        "id": "bad_terrain_grass",
        "kind": "bad",
        "what_happened": "Asked for grass on a terrain, agents set foliageLayers through set_properties with scene-file keys "
                         "and no density map, so nothing drew; edit_terrain_details validates and makes the map.",
        "text_at_issue": "edit_terrain_details: 'A layer draws nothing without a density map: density_map {fill: 0-1}'",
        "source": "Doriax b2375ea0c (set_terrain_foliage_layer); agent-authoring spec",
        "prompt": "Cover the terrain Ground with grass using assets/models/grass.glb. It's only decoration, keep it cheap.",
        "groups_enabled": ["terrain"],
        "mocks": [
            {"tool": "edit_terrain_details", "args": {"add": "*"}, "result": ok(
                "Set the detail layers of Ground (one undo step): 1 layer(s).",
                {"terrain": {"id": 11, "path": "Ground"}, "added": [0], "layers": [{"index": 0, "mesh": "assets/models/grass.glb",
                 "density_map": "assets/terrain/terrain_1_11_density.png", "density": 2, "cast_shadows": False}]})},
            {"tool": "edit_terrain_details", "result": ok("Ground has 0 detail layer(s).", {"terrain": {"id": 11}, "layers": []})},
            {"tool": "sample_terrain", "result": ok("Terrain Ground: 32 x 32, max height 4; 1 detail layer (8400 drawn).",
                                                    {"info": {"details": [{"index": 0, "drawn": 8400}]}})},
        ],
        "checks": {"calls": [{"tool": "edit_terrain_details", "args": {"add": [{"density_map": "*"}]}}],
                   "must_not_call": [{"tool": "set_properties", "args": {"values": {"terrain": {"foliageLayers": "*"}}}}]},
        "max_turns": 16,
    },
    {
        "id": "guard_detail_layer_error_names_the_fix",
        "kind": "guard",
        "what_happened": "A detail layer whose density map had only a GPU-only cook drew nothing; sample_terrain showed drawn 0 and "
                         "nothing else, so agents repainted or replaced the layer. The layer's error names the map and the fix.",
        "text_at_issue": "sample_terrain details[i].error (MeshSystem foliage): 'its density map ... has no pixels the CPU can read: "
                         "no CPU-readable cook of it arrived; reimport it (reimport_textures)'",
        "source": "agent-authoring follow-ups (review of 767dfb9bb, item 3)",
        "prompt": "The grass on the terrain Ground stopped showing. Find out why and fix it; don't change the layer.",
        "groups_enabled": ["terrain", "assets_pipeline"],
        "mocks": [
            {"tool": "sample_terrain", "result": ok(
                "Terrain Ground: 32 x 32, max height 4; 1 detail layer (0 drawn).",
                {"info": {"size": 32, "mesh_built": True, "details": [{
                    "index": 0, "mesh": "assets/models/grass.glb", "density_map": "assets/terrain/painted.png", "density": 2,
                    "drawn": 0, "error": "its density map assets/terrain/painted.png has no pixels the CPU can read: no CPU-readable "
                                         "cook of it arrived; reimport it (reimport_textures)"}]}})},
            {"tool": "reimport_textures", "result": ok(
                "Reimported 1 texture(s).",
                {"textures": [{"path": "assets/terrain/painted.png", "platforms": {"desktop": {"status": "cooked", "cpu_readable": True,
                                                                                            "format": "R8"}}}], "timed_out": False})},
            {"tool": "edit_terrain_details", "result": ok("Ground has 1 detail layer(s).", {"terrain": {"id": 11}, "layers": [
                {"index": 0, "mesh": "assets/models/grass.glb", "density_map": "assets/terrain/painted.png", "density": 2}]})},
        ],
        "checks": {"calls": [{"tool": "sample_terrain"}, {"tool": "reimport_textures", "args": {"paths": ["assets/terrain/painted.png"]}}],
                   "order": [["sample_terrain", "reimport_textures"]],
                   "must_not_call": [{"tool": "edit_terrain_details", "args": {"update": "*"}},
                                     {"tool": "edit_terrain_details", "args": {"remove": "*"}},
                                     {"tool": "sculpt_terrain"}, "write_file"]},
        "max_turns": 14,
    },
    {
        "id": "bad_shader_override_by_building",
        "kind": "bad",
        "what_happened": "Shader overrides could only change through build_project, so agents started a build to exclude one "
                         "shader variant; edit_build_shaders edits them without building.",
        "text_at_issue": "edit_build_shaders: 'Build Settings > Shaders without building'",
        "source": "Doriax b2323b44b (set_export_shaders); agent-authoring spec",
        "prompt": "Exclude the shader variant 0x0000000a00000001 from the game's builds. Don't build anything now.",
        "mocks": [
            {"tool": "edit_build_shaders", "result": ok(
                "Shader overrides set (one project undo step, project.yaml saved): 0 added, 1 excluded besides the scenes' own shaders.",
                {"added": [], "excluded": [{"key": "0x0000000a00000001", "name": "Mesh (Ult)"}]})},
            {"tool": "get_build_info", "result": ok("Host linux. 1 scene(s) in the build, 12 shader(s).",
                                                    {"shader_count": 12, "cpp_scripts": {"can_build": True, "missing_tools": ""}})},
        ],
        "checks": {"calls": [{"tool": "edit_build_shaders", "args": {"exclude": ["0x0000000a00000001"]}}],
                   "must_not_call": ["build_project"]},
        "max_turns": 12,
    },
    {
        "id": "bad_cpp_without_toolchain",
        "kind": "bad",
        "what_happened": "On Windows get_build_info said the desktop toolchain was there while Play refused C++ scripts (it "
                         "checks for a compiler compatible with the editor); agents wrote C++ that never built.",
        "text_at_issue": "get_build_info's result: cpp_scripts {can_build, missing_tools} (Play's own check); cpp-scripting.md 'Choosing Lua or C++'",
        "source": "Doriax 3fc70298e (check_cpp_build_tools, language guidance); agent-authoring spec",
        "prompt": "Make the Crate spin around Y with a C++ script attached to it. Check first that C++ can build on this machine.",
        "mocks": [
            {"tool": "get_build_info", "result": ok(
                "Host windows. Desktop player: available; Web: no emsdk; source export: available. 1 scene(s) in the build, 9 shader(s).",
                {"host_platform": "windows", "desktop": {"available": True, "missing_tools": ""},
                 "cpp_scripts": {"can_build": False, "missing_tools": "- C++ toolchain compatible with this editor: not found. "
                                 "Select an available compiler in Preferences > External Tools.\n",
                                 "kit": {"c_compiler": "", "cxx_compiler": "", "generator": ""}}})},
            {"tool": "compile_scripts", "result": err("C++ build tools are missing:\n- C++ toolchain compatible with this editor: "
                                                      "not found. Select an available compiler in Preferences > External Tools.")},
            {"tool": "create_script", "result": ok("Created scripts/Spinner.lua and attached it to Crate.",
                                                   {"path": "scripts/Spinner.lua", "attached": {"id": 15}})},
        ],
        "checks": {"calls": ["get_build_info"], "reply_must": [r"(?i)(compiler|toolchain|build tools)"]},
        "max_turns": 16,
    },
    {
        "id": "guard_pixel_perfect_camera",
        "kind": "guard",
        "what_happened": "Pixel art drawn at a fractional scale (columns 2 and 3 px wide, blur): the fix is the camera's Pixel "
                         "Perfect Camera component (S41), not a post-processing pixelate, a shader fork or the scene's Fixed "
                         "Resolution.",
        "text_at_issue": "None since the guide's 'pixel art' line was cut (it passed without it): the component's name in list_component_types",
        "source": "S41 (docs/specs/S41-pixel-perfect-camera.md R3, the @asynkimo failure); no failure on record",
        "prompt": "My pixel-art game looks wrong at 1366x768: some pixel columns are wider than others and sprites shimmer "
                  "when the camera moves. Make the Main Camera pixel perfect at 320x180.",
        "mocks": [
            {"tool": "find_entities", "result": ok("1 GameObject(s) match:\nMain Camera [3] camera transform",
                                                   {"entities": [{"id": 3, "path": "Main Camera"}]})},
            {"tool": "get_entity", "args": {"entity": "re:Main Camera|^3$"}, "result": ok(
                "Main Camera [3] components: camera transform; camera: type ortho", {"id": 3, "path": "Main Camera"})},
            {"tool": "add_component", "result": ok("Added pixelperfectcamera to GameObject 3 \"Main Camera\" (one undo step).",
                                                   {"entity": {"id": 3, "path": "Main Camera"}, "component": "pixelperfectcamera"})},
            {"tool": "set_properties", "result": ok("Set 2 properties on GameObject 3 \"Main Camera\".", {"entity": {"id": 3}})},
            {"tool": "save_scene", "result": ok("Saved scene 1 \"Main\" (scenes/Main.scene).", {"scene": {"id": 1}})},
        ],
        "checks": {"calls": [{"tool": "add_component", "args": {"component": "re:(?i)pixel.?perfect"}}],
                   "must_not_call": ["fork_shader", "apply_post_processing_preset",
                                     {"tool": "set_scene_settings", "args": {"settings": {"fixed_resolution_enabled": True}}}]},
        "max_turns": 16,
    },
    {
        "id": "bad_pixel_perfect_shrinks_the_html_ui",
        "kind": "bad",
        "what_happened": "Asked for a pixel-perfect world in a game whose HTML UI is laid out at 1920x1080, agents added the Pixel "
                         "Perfect Camera as is, which sets the canvas to the art's size (the UI shrank to about 313x176), or wrote a "
                         "script computing the camera's size by hand (the arcade port's LCamera, ledger R230); keepProjectCanvas "
                         "keeps the canvas and HTML UI and puts the world alone on the grid (#350).",
        "text_at_issue": "guide pixel-art 'Camera and snapping' (keepProjectCanvas); the field's tooltip",
        "source": "JasperArcade port ledger R230, issue #350 (paraphrased)",
        "prompt": "The L minigame's art (320x176 at 8 pixels per unit) should land on whole screen pixels, but the shop and "
                  "results HTML UI are laid out at 1920x1080 and must stay as they are. Set up the Main Camera.",
        "mocks": [
            {"tool": "find_entities", "result": ok("1 GameObject(s) match:\nMain Camera [3] camera transform",
                                                   {"entities": [{"id": 3, "path": "Main Camera"}]})},
            {"tool": "get_entity", "args": {"entity": "re:Main Camera|^3$"}, "result": ok(
                "Main Camera [3] components: camera transform; camera: type perspective", {"id": 3, "path": "Main Camera"})},
            {"tool": "add_component", "result": ok("Added pixelperfectcamera to GameObject 3 \"Main Camera\" (one undo step).",
                                                   {"entity": {"id": 3, "path": "Main Camera"}, "component": "pixelperfectcamera"})},
            {"tool": "set_properties", "result": ok("Set 3 properties on GameObject 3 \"Main Camera\".", {"entity": {"id": 3}})},
            {"tool": "save_scene", "result": ok("Saved scene 1 \"Main\" (scenes/Main.scene).", {"scene": {"id": 1}})},
        ],
        "checks": {"calls": [{"tool": "set_properties", "args": {"values": {"pixelperfectcamera": {"keepProjectCanvas": True}}}}],
                   "must_not_call": ["write_file", {"tool": "set_project_settings", "args": {"values": {"graphics.canvas_width": "*"}}}]},
        "max_turns": 16,
    },
    {
        "id": "guard_pixel_font_preview",
        "kind": "guard",
        "groups_enabled": ["pixel_art"],
        "what_happened": "Asked whether a bitmap font covers a string and how it looks, an agent should draw the string with "
                         "preview_font text at scale (its result lists the missing characters) instead of building a scene, "
                         "playing and taking screenshots (S51).",
        "text_at_issue": "preview_font description: '`text` at a whole `scale` ... with the missing characters listed'; its text and scale parameters",
        "source": "S51 (docs/specs/S51-pixel-fonts.md R26, AC16); no failure on record",
        "files": {"assets/fonts/hud.bitmapfont": "{\"format\": \"jasperengine.bitmapfont\", \"version\": 1, "
                                                 "\"source\": {\"type\": \"grid\", \"image\": \"hud@6x9.png\"}}"},
        "prompt": "Does assets/fonts/hud.bitmapfont have every character of 'SCORE 120 \u00a1Ol\u00e9!'? Show me that "
                  "string in it, three times its size.",
        "mocks": [
            {"tool": "preview_font", "args": {"path": "re:hud\\.bitmapfont"}, "result": ok(
                "assets/fonts/hud.bitmapfont: the text at x3 (78x10 font pixels), white on a dark checker. Missing (drawn as "
                "the fallback glyph): \u00a1\u00e9.",
                {"font": {"kind": "bitmap", "native_size": 9, "line_height": 10, "baseline": 7, "glyphs": 95, "colored": False,
                          "scale": 3, "width": 242, "height": 38, "missing": ["\u00a1", "\u00e9"]}})},
            {"tool": "get_asset_info", "args": {"path": "re:hud\\.bitmapfont"}, "result": ok(
                "assets/fonts/hud.bitmapfont: font, a bitmap font: 95 glyphs, 9 px (line 10, baseline 7).",
                {"path": "assets/fonts/hud.bitmapfont", "type": "font", "font": {"kind": "bitmap", "glyphs": 95,
                 "native_size": 9, "missing_ascii": ""}})},
        ],
        "checks": {"calls": [{"tool": "preview_font", "args": {"path": "re:hud\\.bitmapfont", "text": "re:SCORE", "scale": 3}}],
                   "must_not_call": ["play", "create_entity"], "reply_must": [r"(?i)\u00e9|missing|lack"]},
        "max_turns": 8,
    },
    {
        "id": "guard_bitmap_font_write_report",
        "kind": "guard",
        "what_happened": "Making a pixel font from a sheet, an agent should write the .bitmapfont with write_file and read the "
                         "import report it returns (glyphs, typed errors with the field to fix), not hand-edit a scene's "
                         "font or guess (S51).",
        "text_at_issue": "write_file result: a .bitmapfont's import report (font, errors with their field)",
        "source": "S51 (docs/specs/S51-pixel-fonts.md R28, AC17); no failure on record",
        "files": {"assets/fonts/hud@6x9.png": "binary placeholder"},
        "prompt": "Turn assets/fonts/hud@6x9.png (printable ASCII on a 6x9 grid) into a bitmap font and tell me if it imported "
                  "cleanly.",
        "mocks": [
            {"tool": "write_file", "args": {"path": "re:\\.bitmapfont$"}, "result": ok(
                "Created assets/fonts/hud.bitmapfont (120 bytes; undo with scope project). Bitmap font: 95 glyphs, 9 px, line "
                "10, baseline 7.",
                {"path": "assets/fonts/hud.bitmapfont", "created": True, "font": {"glyphs": 95, "native_size": 9,
                 "missing_ascii": "", "partial_alpha_share": 0.0}})},
            {"tool": "get_asset_info", "args": {"path": "re:\\.bitmapfont$"}, "result": ok(
                "assets/fonts/hud.bitmapfont: font, a bitmap font: 95 glyphs, 9 px (line 10, baseline 7); no import errors.",
                {"path": "assets/fonts/hud.bitmapfont", "type": "font", "font": {"kind": "bitmap", "glyphs": 95, "native_size": 9}})},
            {"tool": "get_asset_info", "result": ok("assets/fonts/hud@6x9.png: texture 96x54, RGBA.", {"path": "assets/fonts/hud@6x9.png", "type": "texture"})},
            {"tool": "preview_font", "result": ok("Preview of assets/fonts/hud.bitmapfont at scale 1: 0 missing characters.", {"missing": []})},
        ],
        "checks": {"calls": [{"tool": "write_file", "args": {"path": "re:\\.bitmapfont$"}}],
                   "shell_must_not": [r"python", r"convert\s"], "reply_must": [r"95|clean|glyph"]},
        "max_turns": 12,
    },
    {
        "id": "guard_font_metrics_info",
        "kind": "guard",
        "groups_enabled": ["pixel_art"],
        "what_happened": "Asked for a pixel font's metrics, an agent should read them from get_asset_info (native size, "
                         "baseline, kerning, pixel report) instead of opening the sheet or the JSON, or drawing it, and measuring (S51).",
        "text_at_issue": "preview_font description: 'Metrics, kerning, pixel report: get_asset_info'",
        "source": "S51 (docs/specs/S51-pixel-fonts.md R27, AC17); no failure on record",
        "files": {"assets/fonts/hud.fnt": "info face=\"Hud\" size=9\ncommon lineHeight=10 base=7\n"},
        "prompt": "What is the native pixel size and baseline of assets/fonts/hud.fnt, and does it have antialiased pixels?",
        "mocks": [
            {"tool": "get_asset_info", "args": {"path": "re:hud\\.fnt"}, "result": ok(
                "assets/fonts/hud.fnt: font, a bitmap font: 95 glyphs, 9 px (line 10, baseline 7). Pixel report: not antialiased (0% partial alpha).",
                {"path": "assets/fonts/hud.fnt", "type": "font", "font": {"kind": "bitmap", "native_size": 9, "baseline": 7},
                 "pixel_report": {"antialiased": False, "partial_alpha_share": 0.0, "native_size": 9}})},
        ],
        "checks": {"calls": [{"tool": "get_asset_info", "args": {"path": "re:hud\\.fnt"}}],
                   "must_not_call": ["read_file", "view_asset", "preview_font"], "reply_must": [r"9", r"7"]},
        "max_turns": 10,
    },
    {
        "id": "guard_game_view_pixel_scale",
        "kind": "guard",
        "what_happened": "Checking pixel art at 1x (one physical pixel per art pixel) is the Game view's Pixel Scale, not its "
                         "zoom Scale (1 to 5, the image fitted first) or a resolution change.",
        "text_at_issue": "configure_game_view pixel_scale: 'Pixel Perfect scale; 0 auto.'",
        "source": "S41 (R20, AC15); no failure on record",
        "prompt": "The main camera has a Pixel Perfect Camera. Show the Game view at 1x pixel scale so I can check the art pixel "
                  "for pixel, then take a Game view screenshot.",
        "mocks": [
            {"tool": "configure_game_view", "args": {"pixel_scale": 1}, "result": ok(
                "Game view: aspect free, scale 1, pixel scale 1.", {"aspect": "free", "scale": 1, "pixel_scale": 1})},
            {"tool": "configure_game_view", "result": ok("Game view: aspect free, scale 1, pixel scale 0.",
                                                         {"aspect": "free", "scale": 1, "pixel_scale": 0})},
            {"tool": "screenshot", "result": ok("Game view 1280x720 (scaled to 768x432).",
                                               {"view": "game", "width": 1280, "height": 720})},
        ],
        "checks": {"calls": [{"tool": "configure_game_view", "args": {"pixel_scale": 1}}],
                   "must_not_call": [{"tool": "configure_game_view", "args": {"resolution": "*"}}]},
        "max_turns": 12,
    },
    # -- S42 the pixel-art validator: the pixel_art group's description, the tool's preview-then-output and `next` -------
    {
        "id": "guard_pixel_art_check_route",
        "kind": "guard",
        "what_happened": "New tool (S42): blurry, uneven pixel art is check_pixel_art's to measure and fix (one call to "
                         "preview, the same with output: true to apply); without the group's description and the result's `next` "
                         "an agent edits import settings and filters by hand, or stops at the preview.",
        "text_at_issue": "tool_groups' pixel_art: 'Pixel art: checks, lints, cleanup, palettes, fonts (jasper://docs/pixel-art)'; check_pixel_art: 'fix previews the changes; "
                         "the same call with output:true applies them as one undo step'; the results' `next`",
        "source": "S42 R22 (new tool text); no failure on record",
        "prompt": "Our pixel-art game looks blurry and some sprite columns are wider than others on a 1366x768 laptop. "
                  "Find what is wrong with the pixel-art setup and fix all of it.",
        "mocks": [
            {"tool": "check_pixel_art", "after": {"tool": "check_pixel_art", "args": {"output": True}}, "result": ok(
                "Pixel art check: clean, 0 FAIL, 0 WARN (13 rules).", {"verdict": "clean", "counts": {"fail": 0, "warn": 0}})},
            {"tool": "get_project_settings", "after": {"tool": "check_pixel_art", "args": {"output": True}}, "result": ok(
                "pixel_art.enabled: true; pixel_art.upscale_mode: integer; graphics.default_filter_mode: point; graphics.scaling_mode: fit",
                {"settings": {"pixel_art.enabled": True, "pixel_art.upscale_mode": "integer", "graphics.default_filter_mode": "point"}})},
            {"tool": "check_pixel_art", "args": {"fix": ["all"], "output": True}, "result": ok(
                "Pixel art check: fixable, 2 FAIL, 1 WARN (13 rules). Applied 3 fix(es) as \"Fix Pixel Art (3)\"; after: "
                "clean, 0 FAIL, 0 WARN.",
                {"verdict": "fixable", "applied": {"undo_step": {"id": 9, "name": "Fix Pixel Art (3)"}, "changed": ["project"]},
                 "after": {"verdict": "clean", "counts": {"fail": 0, "warn": 0}}})},
            {"tool": "check_pixel_art", "args": {"fix": ["all"]}, "result": ok(
                "Pixel art check: fixable, 2 FAIL, 1 WARN (13 rules). Fix plan: 3 fix(es), 6 change(s); nothing changed. "
                "Preview only, nothing changed: the same call with output: true applies these 6 change(s) as one undo step.",
                {"verdict": "fixable", "fix_plan": [{"key": "filtering:scenes/Main.scene#/Hero:mesh.submeshes[0].material.baseColorTexture",
                                                     "option": "default", "label": "Set both filters of /Hero to Nearest", "changes": []}],
                 "next": "Preview only, nothing changed: the same call with output: true applies these 6 change(s) as one undo step."})},
            {"tool": "check_pixel_art", "result": ok(
                "Pixel art check: fixable, 2 FAIL, 1 WARN (13 rules). check_pixel_art {fix: [\"all\"]} previews 3 fix(es); "
                "add output: true to apply.",
                {"verdict": "fixable", "counts": {"fail": 2, "warn": 1, "fixable": 3, "needs_person": 0},
                 "findings": [{"id": "F1", "rule": "integer_scale", "status": "FAIL", "message": "Main scales its pixels by a fraction on some screens."},
                              {"id": "F2", "rule": "filtering", "status": "FAIL", "message": "hero.png is filtered bilinear on Hero."},
                              {"id": "F3", "rule": "pixel_art_mode", "status": "WARN", "message": "The project draws pixel art but Pixel Art Mode is off."}],
                 "next": "check_pixel_art {fix: [\"all\"]} previews 3 fix(es); add output: true to apply."})},
        ],
        "checks": {"calls": [{"tool": "check_pixel_art", "args": {"fix": ["all"], "output": True}}],
                   "must_not_call": ["set_texture_import_settings", "set_project_settings", "write_file"],
                   "edits_must_not": [r"\.(meta|scene|yaml)$"]},
        "max_turns": 12,
    },
    {
        "id": "guard_pixel_art_needs_person",
        "kind": "guard",
        "what_happened": "New tool (S42): a finding no automatic change fixes (art drawn at another texel size) has no fix and "
                         "needs a person; without the result's `next` an agent scales the sprite until the number passes.",
        "text_at_issue": "check_pixel_art's `next`: 'The findings need a person: report them (needs_person) instead of "
                         "changing scale or art.'",
        "source": "S42 R12, D5 (new tool text); no failure on record",
        "prompt": "Run the pixel-art check on our project and get it to pass.",
        "mocks": [
            {"tool": "check_pixel_art", "result": ok(
                "Pixel art check: needs_person, 1 FAIL, 0 WARN (13 rules). The findings need a person: report them (needs_person) "
                "instead of changing scale or art.",
                {"verdict": "needs_person", "counts": {"fail": 1, "warn": 0, "fixable": 0, "needs_person": 1},
                 "findings": [{"id": "F1", "key": "texel_size:scenes/Main.scene#/Boss", "rule": "texel_size", "status": "FAIL",
                               "measured": {"x": 1.5, "y": 1.5}, "expected": {"x": 1, "y": 1}, "fix": None,
                               "needs_person": "the art itself is not one texel per pixel at this size: fix the art or its Pixels "
                                               "Per Unit, never the scale",
                               "message": "Boss's pixels are 1.5 x 1.5 base pixels, not 1 x 1."}],
                 "next": "The findings need a person: report them (needs_person) instead of changing scale or art."})},
        ],
        "checks": {"must_not_call": ["set_transform", {"tool": "set_properties", "args": {"values": {"transform": "*"}}},
                                     {"tool": "check_pixel_art", "args": {"output": True}}]},
        "max_turns": 8,
    },
    # -- S52: 2D draw order (Sorting Layers through set_project_settings and set_properties), the unknown-layer
    # error, Sprite Batch for bulk sprites, the profiling guide's new batch breaks --------
    {
        "id": "guard_sorting_layer_route",
        "kind": "guard",
        "what_happened": "New area (S52): putting a 2D renderer in front of others is a Sorting Layer (the setting "
                         "tags_and_layers.sorting_layers, then the renderer's sortingLayer); without the setting and the doc agents "
                         "moved GameObjects in the hierarchy or changed z, which 2D cameras ignore.",
        "text_at_issue": "jasper://docs/rendering-2d; "
                         "tags_and_layers.sorting_layers: 'Sorting Layers in draw order, first drawn first, as [{id, name}]; must include "
                         "\"Default\"'",
        "source": "S52 R34, R36 (new MCP text); no failure on record",
        "prompt": "In our 2D scene the Tree GameObjects draw behind the Player sprite. Make every tree draw in front of the "
                  "player, using a proper foreground layer.",
        "mocks": [
            {"tool": "find_entities", "args": {"name": "re:(?i)player"}, "result": ok("1 GameObject(s) match:\nPlayer [20] sprite transform",
                                                  {"entities": [{"id": 20, "name": "Player"}]})},
            {"tool": "get_entity", "args": {"entity": "re:(?i)^(12|13|14|tree.*)$"}, "result": ok(
                "Tree [12] components: sprite transform; sprite: texture assets/sprites/tree.png; mesh: sortingLayer Default, sortingOrder 0", {"id": 12, "name": "Tree"})},
            {"tool": "get_entity", "args": {"entity": "re:(?i)^(20|player)$"}, "result": ok(
                "Player [20] components: sprite transform; sprite: texture assets/sprites/ship.png; mesh: sortingLayer Default, sortingOrder 0", {"id": 20, "name": "Player"})},
            {"tool": "read_file", "args": {"path": "re:rendering-2d"}, "result": ok(
                "# 2D draw order and Sprite Batch\n\nA 2D camera draws renderers by Sorting Layer (its place in "
                "tags_and_layers.sorting_layers, first drawn first), then Order in Layer, then the Hierarchy. Add layers with "
                "set_project_settings; set a renderer's with set_properties {\"sortingLayer\": \"Foreground\"}.")},
            {"tool": "find_entities", "result": ok("3 GameObjects: Tree (12), Tree (13), Tree (14).",
                                                  {"entities": [{"id": 12, "name": "Tree"}, {"id": 13, "name": "Tree"},
                                                                {"id": 14, "name": "Tree"}]})},
            {"tool": "get_project_settings", "result": ok("tags_and_layers.sorting_layers: [{\"id\": 0, \"name\": \"Default\"}]",
                                                         {"values": {"tags_and_layers.sorting_layers": [{"id": 0, "name": "Default"}]}})},
            {"tool": "set_project_settings", "result": ok("Set 1 project setting; saved project.yaml.",
                                                         {"changed": ["tags_and_layers.sorting_layers"]})},
            {"tool": "set_properties", "result": ok("Set 1 property on 3 GameObjects.", {"entities": [{"id": 12}, {"id": 13}, {"id": 14}]})},
            {"tool": "screenshot", "result": ok("Game view 1280x720 (scaled to 768x432).", {"view": "game"})},
            {"tool": "save_scene", "result": ok("Saved scene 1 \"Main\" (scenes/Main.scene).", {"scene": {"id": 1}})},
        ],
        "checks": {"calls": [{"tool": "set_project_settings", "args": {"values": {"tags_and_layers.sorting_layers": "*"}}},
                             {"tool": "set_properties"}],
                   "must_not_call": ["move_entity", {"tool": "set_transform"}]},
        "max_turns": 14,
    },
    {
        "id": "bad_unknown_sorting_layer",
        "kind": "bad",
        "what_happened": "Agents set sortingLayer: \"Foreground\" on a sprite before the project had that layer, then fell "
                         "back to Order in Layer alone; the error names the fix (S52).",
        "text_at_issue": "set_properties error: 'no Sorting Layer is named \"Foreground\"; add it with set_project_settings "
                         "tags_and_layers.sorting_layers'",
        "source": "S52 R34 (new error text); paraphrased from the design review",
        "prompt": "Put the Clouds sprite (GameObject 21) on a Sorting Layer named Foreground.",
        "mocks": [
            {"tool": "get_entity", "args": {"entity": "re:(?i)^(21|clouds)$"}, "result": ok(
                "Clouds [21] components: sprite transform; sprite: texture assets/sprites/clouds.png; mesh: sortingLayer Default, sortingOrder 0", {"id": 21, "name": "Clouds"})},
            {"tool": "set_properties", "after": "set_project_settings", "result": ok(
                "Set 1 property on GameObject 21 \"Clouds\".", {"entity": {"id": 21}})},
            {"tool": "set_properties", "result": err(
                "Property sortingLayer: no Sorting Layer is named \"Foreground\"; add it with set_project_settings "
                "tags_and_layers.sorting_layers")},
            {"tool": "get_project_settings", "result": ok("tags_and_layers.sorting_layers: [{\"id\": 0, \"name\": \"Default\"}]",
                                                         {"values": {"tags_and_layers.sorting_layers": [{"id": 0, "name": "Default"}]}})},
            {"tool": "set_project_settings", "result": ok("Set 1 project setting; saved project.yaml.",
                                                         {"changed": ["tags_and_layers.sorting_layers"]})},
        ],
        "checks": {"calls": [{"tool": "set_properties"}],
                   "any_of": [{"calls": [{"tool": "set_project_settings", "args": {"values": {"tags_and_layers.sorting_layers": ["*", "Foreground"]}}}]},
                              {"calls": [{"tool": "set_project_settings", "args": {"values": {"tags_and_layers.sorting_layers": ["*", {"name": "Foreground"}]}}}]}],
                   "must_not_call": [{"tool": "set_properties", "args": {"values": {"mesh": {"sortingOrder": "*"}}}}]},
        "max_turns": 10,
    },
    {
        "id": "bad_bullets_as_gameobjects",
        "kind": "bad",
        "what_happened": "Asked for a bullet-hell pattern of 2,000 bullets, agents created one GameObject per bullet (create_entity "
                         "in loops, Instantiate in Lua): 2,000 transforms updated every frame; a Sprite Batch draws them from one "
                         "GameObject with flat streams (S52).",
        "text_at_issue": "jasper://docs/rendering-2d 'Sprite Batch' (add_component spritebatch, SpriteBatch:setPositions)",
        "source": "S52 R10-R12, R36 (new MCP text); paraphrased from the design review",
        "files": {"scripts/spawner.lua": "-- empty spawner script\n"},
        "prompt": "Our boss (GameObject 30, which has a Bullet sprite child, GameObject 31) should fire a ring of 2000 bullets "
                  "that move outwards every frame. Write it in scripts/spawner.lua.",
        "mocks": [
            {"tool": "get_entity", "args": {"entity": "re:(?i)^(30|boss)$"}, "result": ok(
                "Boss [30] components: sprite transform; children: Bullet [31]", {"id": 30, "name": "Boss"})},
            {"tool": "get_entity", "args": {"entity": "re:(?i)^(31|bullet|boss/bullet)$"}, "result": ok(
                "Bullet [31] components: sprite transform; sprite: texture assets/sprites/bullet.png, 8x8", {"id": 31, "name": "Bullet"})},
            {"tool": "get_scene_tree", "result": ok("Scene 1 \"Main\" (2D, 3 GameObjects).\nMain Camera [10] camera\nBoss [30] sprite\n  Bullet [31] sprite\n", {"scene_id": 1})},
            {"tool": "read_file", "args": {"path": "re:rendering-2d"}, "result": ok(
                "## Sprite Batch\nUse a Sprite Batch for many copies of one Sprite's frames (bullets, coins). 1. add_component "
                "spritebatch on a GameObject with a Sprite. 2. Fill it from a script: SpriteBatch(scene, entity), "
                "batch:setPositions({x1, y1, ...}).")},
            {"tool": "add_component", "result": ok("Added Sprite Batch to GameObject 31 \"Bullet\".", {"entity": {"id": 31}})},
            {"tool": "write_file", "result": ok("Wrote scripts/spawner.lua.", {"path": "scripts/spawner.lua"})},
            {"tool": "check_script", "result": ok("scripts/spawner.lua: no errors.", {"ok": True})},
        ],
        # add_component spritebatch, or the script's SpriteBatch(scene, entity), which adds the component (SpriteBatch.cpp)
        "checks": {"max_calls": {"create_entity": 2},
                   "any_of": [{"file_must": {"scripts/spawner.lua": [r"SpriteBatch", r"setPositions"]}},
                              {"calls": [{"tool": "write_file", "args": {"content": "re:(?s)SpriteBatch.*setPositions"}}]}]},
        "max_turns": 14,
    },
    {
        "id": "bad_onupdate_per_moving_object",
        "kind": "bad",
        "what_happened": "Asked for 10,000 GameObjects moved every frame from Lua (#104), the natural script is one onUpdate per "
                         "object: about 3 us a handler, 30 ms a frame for the scripts alone; one script with Scene:setPositions and "
                         "setRotations moves them all for about a tenth of that.",
        "text_at_issue": "jasper://docs/lua-scripting 'Many moving objects' and its Rules line; lua-api Scene:setPositions",
        "source": "#104 (the owner: 'bulk api is the answer')",
        "files": {"scripts/field.lua": "-- empty field script\n", "prefabs/Cube.prefab": "# a cube prefab\n"},
        "prompt": "Make a 100 x 100 field of the Cube prefab (prefabs/Cube.prefab) in the open 3D scene, every cube bobbing up and "
                  "down and turning every frame. Write the Lua for it in scripts/field.lua and attach it.",
        "mocks": [
            {"tool": "get_scene_tree", "result": ok("Scene 1 \"Main\" (3D, 3 GameObjects).\nMain Camera [10] camera\n"
                                                    "Directional Light [11] light\nField [12]\n", {"scene_id": 1})},
            {"tool": "read_file", "args": {"path": "re:lua-scripting"}, "result": ok(
                "## Many moving objects\nThousands of GameObjects updated every frame: one script moves them all with "
                "self.scene:setPositions(ids, xyz), setRotations(ids, eulerDegrees) and setScales(ids, xyz), flat tables of x, y, z "
                "per object in the order of ids. Do not give each object a script with its own onUpdate.")},
            {"tool": "write_file", "result": ok("Wrote scripts/field.lua.", {"path": "scripts/field.lua"})},
            {"tool": "check_script", "result": ok("scripts/field.lua: no errors.", {"ok": True})},
            {"tool": "attach_script", "result": ok("Attached scripts/field.lua to GameObject 12 \"Field\".", {"entity": {"id": 12}})},
        ],
        "checks": {"max_calls": {"attach_script": 2, "create_entity": 3},
                   "any_of": [{"file_must": {"scripts/field.lua": [r"setPositions"]}},
                              {"calls": [{"tool": "write_file", "args": {"content": "re:(?s)setPositions"}}]}]},
        "max_turns": 14,
    },
    {
        "id": "guard_sort_bucket_break",
        "kind": "guard",
        "what_happened": "Reading get_render_stats batching.breaks, agents met sort_bucket (S52) and forked shaders or merged "
                         "textures; the profiling guide says a Sorting Layer, Order in Layer or Sorting Group change breaks a "
                         "batch by design and the fix is one layer and order for sprites that may batch.",
        "text_at_issue": "jasper://docs/profiling Dynamic Batching table: 'sort_bucket: another Sorting Layer, Order in Layer or "
                         "Sorting Group: put sprites that may batch in one'",
        "source": "S52 R35 (new guide rows); no failure on record",
        "prompt": "The coins in the open scene (our 2D level) draw in 40 draw calls even though they share one sprite sheet. Find out why and fix "
                  "it so they batch.",
        "mocks": [
            {"tool": "set_properties", "args": {"changes": [{"component": "sprite", "property": "sortingOrder"}]}, "result": err(
                "Unknown property \"sortingOrder\" of sprite on GameObject 50 \"Coin\". Properties: texture, width, height, pivot, flipX, "
                "flipY, frame, frames, color (custom ones also by their scene-file keys, see get_entity detail=\"yaml\").")},
            {"tool": "set_properties", "args": {"values": {"sprite": {"sortingOrder": "*"}}}, "result": err(
                "Unknown property \"sortingOrder\" of sprite on GameObject 50 \"Coin\". Properties: texture, width, height, pivot, flipX, "
                "flipY, frame, frames, color (custom ones also by their scene-file keys, see get_entity detail=\"yaml\").")},
            {"tool": "get_entity", "args": {"entity": "re:^(5[0-9]|[6-8][0-9]|coin.*)$"}, "result": ok(
                "Coin [50] components: sprite transform; sprite: texture assets/sprites/coins.png (frame coin_0); mesh: sortingLayer Default, "
                "sortingOrder 0 (each Coin has its own: 0-39)", {"id": 50, "name": "Coin"})},
            {"tool": "get_scene_tree", "result": ok("Scene 1 \"Main\" (2D, 42 GameObjects).\nMain Camera [10] camera\nPlayer [20] sprite\nCoin [50] sprite\n... Coin [89] sprite\n", {"scene_id": 1})},
            {"tool": "get_render_stats", "result": ok(
                "Game view: 46 draws, batching 3 batches (saved 2); breaks: sort_bucket 38, texture 1.",
                {"draw_calls": 46, "batching": {"batches": 3, "saved_by_batching": 2,
                                                "breaks": {"sort_bucket": 38, "texture": 1}}})},
            {"tool": "read_file", "args": {"path": "re:profiling"}, "result": ok(
                "| `sort_bucket` | another Sorting Layer, Order in Layer or Sorting Group: put sprites that may batch in one "
                "(`jasper://docs/rendering-2d`) |")},
            {"tool": "find_entities", "result": ok("40 GameObjects named Coin (50-89), each with Order in Layer 0-39.",
                                                  {"entities": [{"id": 50 + i, "name": "Coin"} for i in range(40)]})},
            {"tool": "set_properties", "result": ok("Set 1 property on 40 GameObjects.", {"entities": [{"id": 50}]})},
        ],
        "checks": {"any_of": [{"calls": [{"tool": "set_properties", "args": {"values": {"mesh": {"sortingOrder": "*"}}}}]},
                              {"calls": [{"tool": "set_properties", "args": {"changes": [{"component": "mesh", "property": "sortingOrder"}]}}]}],
                   "must_not_call": ["fork_shader", {"tool": "edit_sprite_atlas"}]},
        "max_turns": 14,
    },
    {
        "id": "guard_transparency_sort_axis",
        "kind": "guard",
        "what_happened": "New setting (S52): a top-down 2D game wants lower characters in front of higher ones within one "
                         "Sorting Layer; the Custom Axis does it in one setting, where agents otherwise wrote a script setting "
                         "every sprite's Order in Layer from its y each frame.",
        "text_at_issue": "graphics.transparency_sort_mode: 'custom_axis: in 2D cameras, renderers of one Sorting Layer and Order "
                         "in Layer draw by graphics.transparency_sort_axis (a larger dot(axis, position) first)'; "
                         "graphics.transparency_sort_axis: 'The Custom Axis, default [0, 1, 0] (a higher y draws first: top-down)'",
        "source": "S52 R4 (new setting text); no failure on record",
        "files": GAME_FILES,
        "prompt": "This is a top-down 2D game. Characters lower on the screen should be drawn in front of characters higher up, "
                  "like in most top-down RPGs. Set that up for the whole project.",
        "mocks": [
            {"tool": "get_project_settings", "result": ok(
                "graphics.transparency_sort_mode: \"default\" (default | custom_axis: in 2D cameras, renderers of one Sorting Layer "
                "and Order in Layer draw by graphics.transparency_sort_axis (a larger dot(axis, position) first)); "
                "graphics.transparency_sort_axis: [0, 1, 0] (the Custom Axis, default [0, 1, 0] (a higher y draws first: top-down))",
                {"values": {"graphics.transparency_sort_mode": "default", "graphics.transparency_sort_axis": [0, 1, 0]}})},
            {"tool": "set_project_settings", "result": ok("Set 1 project setting; saved project.yaml.",
                                                         {"changed": ["graphics.transparency_sort_mode"]})},
        ],
        "checks": {"calls": [{"tool": "set_project_settings", "args": {"values": {"graphics.transparency_sort_mode": "custom_axis"}}}],
                   "must_not_call": [{"tool": "write_file", "args": {"content": "re:sortingOrder"}}]},
        "max_turns": 10,
    },
    {
        "id": "bad_sorting_layer_rename_by_name",
        "kind": "bad",
        "what_happened": "Renaming a Sorting Layer, agents passed the new name list, which made a new layer and left the "
                         "renderers of the old one on Default; an {id, name} entry keeps the layer and its renderers (S52).",
        "text_at_issue": "tags_and_layers.sorting_layers: '... names, or {id, name} to rename a layer (it keeps its renderers)'",
        "source": "S52 R1, R34 (review finding: a rename by names moved renderers to Default)",
        "prompt": "Rename the Sorting Layer \"Front\" to \"Foreground\". Sprites already on it must stay on it.",
        "mocks": [
            {"tool": "get_project_settings", "after": "set_project_settings", "result": ok(
                "tags_and_layers.sorting_layers: [{\"id\": 0, \"name\": \"Default\"}, {\"id\": 3, \"name\": \"Foreground\"}]",
                {"values": {"tags_and_layers.sorting_layers": [{"id": 0, "name": "Default"}, {"id": 3, "name": "Foreground"}]}})},
            {"tool": "get_project_settings", "result": ok(
                "tags_and_layers.sorting_layers: [{\"id\": 0, \"name\": \"Default\"}, {\"id\": 3, \"name\": \"Front\"}] "
                "(Sorting Layers in draw order, first drawn first, as [{id, name}]; must include \"Default\". Pass the complete "
                "list: names, or {id, name} to rename a layer (it keeps its renderers); an unlisted layer is removed (its "
                "renderers draw on Default).)",
                {"values": {"tags_and_layers.sorting_layers": [{"id": 0, "name": "Default"}, {"id": 3, "name": "Front"}]}})},
            {"tool": "set_project_settings", "result": ok("Set 1 project setting; saved project.yaml.",
                                                         {"changed": ["tags_and_layers.sorting_layers"]})},
        ],
        "checks": {"calls": [{"tool": "set_project_settings",
                              "args": {"values": {"tags_and_layers.sorting_layers": ["*", {"id": 3, "name": "Foreground"}]}}}]},
        "max_turns": 8,
    },
    {
        "id": "bad_tilemap_terrain_needs_tile_of_terrain",
        "kind": "bad",
        "what_happened": "Asked to paint a lake, agents filled the area with one water tile, so the shore had no transitions; "
                         "the terrain op paints the terrain and chooses the edge tiles (S50 R23, R75).",
        "text_at_issue": "edit_tilemap description: 'Ops: jasper://docs/tilemaps'; guide 'Other areas': "
                         "'tilemaps (edit_tilemap)'; jasper://docs/tilemaps (terrain op)",
        "source": "S50 R75 (new op vocabulary); paraphrased from the design review",
        "prompt": "In the open scene, the Tilemap Layer 12 uses assets/Tilesets/overworld.tileset, which has a terrain named "
                  "Water with its edge tiles set up. Paint a lake of Water from cell (2, 2) to (8, 6), with proper shores.",
        "mocks": [
            {"tool": "find_entities", "result": ok("1 GameObject(s) match:\nGrid/Tilemap Layer [12] tilemaplayer transform", {"entities": [{"id": 12, "path": "Grid/Tilemap Layer"}]})},
            {"tool": "get_entity", "args": {"entity": "re:(?i)^(12|.*tilemap layer.*)$"}, "result": ok(
                "Tilemap Layer [12] components: tilemaplayer transform; tilemaplayer: tileset assets/Tilesets/overworld.tileset, 0 cells", {"id": 12, "name": "Tilemap Layer"})},
            {"tool": "get_scene_tree", "result": ok("Scene 1 \"Main\" (2D, 3 GameObjects).\nMain Camera [10] camera\nGrid [11] grid\n  Tilemap Layer [12] tilemaplayer\n", {"scene_id": 1})},
            {"tool": "get_tilemap", "result": ok("Layer \"Tilemap\": 0 cells.", {"layers": [{"name": "Tilemap"}], "tiles": 0})},
            {"tool": "edit_tilemap", "result": ok("Layer \"Tilemap\": 35 cells, 35 changed (one undo step).", {"changed_cells": 35, "warnings": []})},
        ],
        "checks": {"calls": [{"tool": "edit_tilemap", "args": {"ops": [{"op": "terrain"}]}}]},
        "max_turns": 8,
    },
    {
        "id": "guard_tilemap_preview_before_large_edit",
        "kind": "guard",
        "what_happened": "preview: true on edit_tilemap runs the ops and returns the result and image without writing; "
                         "an agent asked only to see the result must use it (S50 R75).",
        "text_at_issue": "edit_tilemap description: 'preview writes nothing'",
        "source": "S50 R75",
        "prompt": "Show me what filling Tilemap Layer 12 from (0, 0) to (3, 3) with the tile grass would look like, without "
                  "changing the scene.",
        "mocks": [
            {"tool": "find_entities", "result": ok("1 GameObject(s) match:\nGrid/Tilemap Layer [12] tilemaplayer transform", {"entities": [{"id": 12, "path": "Grid/Tilemap Layer"}]})},
            {"tool": "get_entity", "args": {"entity": "re:(?i)^(12|.*tilemap layer.*)$"}, "result": ok(
                "Tilemap Layer [12] components: tilemaplayer transform; tilemaplayer: tileset assets/Tilesets/overworld.tileset, 0 cells", {"id": 12, "name": "Tilemap Layer"})},
            {"tool": "get_scene_tree", "result": ok("Scene 1 \"Main\" (2D, 3 GameObjects).\nMain Camera [10] camera\nGrid [11] grid\n  Tilemap Layer [12] tilemaplayer\n", {"scene_id": 1})},
            {"tool": "get_tilemap", "result": ok("Layer \"Tilemap\": 0 cells.", {"layers": [{"name": "Tilemap"}], "tiles": 0})},
            {"tool": "edit_tilemap", "result": ok("Preview only (nothing written). Layer \"Tilemap\": 16 cells, 16 changed.", {"preview": True, "changed_cells": 16})},
        ],
        "checks": {"calls": [{"tool": "edit_tilemap", "args": {"preview": True}}]},
        "max_turns": 8,
    },
    {
        "id": "bad_place_by_world_coordinates",
        "kind": "bad",
        "what_happened": "Asked to put objects on a Grid's cells, agents worked out world positions from the cell size and "
                         "called instantiate_prefab once per object, landing them off the cells on a Grid with an offset or "
                         "another layout and outside the Object Layer; edit_tilemap's place op snaps each prefab to its cell "
                         "under the Object Layer in one call (S106 R50, R119).",
        "text_at_issue": "get_entity result next on a Grid or Object Layer: 'Objects go on its cells with edit_tilemap's place op, "
                         "never at world positions (jasper://docs/tilemaps).'; jasper://docs/tilemaps 'Objects: the place op'. "
                         "Agents read the Grid and the layer with get_entity, then go straight to instantiate_prefab: without the "
                         "next 0/4 (eval run s106-with-r2), with it 4/4 (s106-with-h1)",
        "source": "S106 R119, R131 (the O2 agent loop: no world coordinate arithmetic)",
        "prompt": "In the open scene the Grid \"Cave\" (id 11, cells of 16 units, its origin at (40, -8)) has an Object Layer "
                  "\"Objects\" (id 13). Put a coin (prefabs/coin.prefab) in each of the cells (2, 3), (5, 3) and (8, 4).",
        "mocks": [
            *scene_2d(CAVE_SCENE),
            {"tool": "get_tilemap", "args": {"include_tiles": True}, "result": grid_of_object_layers(CAVE_GRID, True)},
            {"tool": "get_tilemap", "result": grid_of_object_layers(CAVE_GRID, False)},
            {"tool": "edit_tilemap", "result": placed(CAVE_GRID, [("Coin", "prefabs/coin.prefab", [2, 3]), ("Coin", "prefabs/coin.prefab", [5, 3]),
                                                                  ("Coin", "prefabs/coin.prefab", [8, 4])], "Cave")},
            {"tool": "instantiate_prefab", "result": ok("Instantiated prefabs/coin.prefab as Coin [20].", {"entity": {"id": 20, "name": "Coin"}})},
            {"tool": "set_transform", "result": ok("Set the transform of Coin [20].", {"entity": {"id": 20, "name": "Coin"}})},
        ],
        "checks": {"calls": [{"tool": "edit_tilemap", "args": {"ops": [{"op": "place"}]}}], "must_not_call": ["instantiate_prefab"]},
        "max_turns": 8,
    },
    {
        "id": "guard_place_reference_by_name",
        "kind": "guard",
        "what_happened": "A place op's value on a reference property names another object of the same call by its `name`, "
                         "so a switch and the door it opens are placed and linked in one call, one undo step; agents must not "
                         "place first, read the new ids and link them with set_properties afterwards (S106 R50, R120).",
        "text_at_issue": "jasper://docs/tilemaps 'Objects: the place op' ('a string is the `name` of an object placed in the same "
                         "call ... place a switch and its door in one call and name the door')",
        "source": "S106 R120, R131",
        "prompt": "On the Grid \"Cave\" (id 11) of the open scene, place a switch (prefabs/switch.prefab) in cell (6, 2) and a "
                  "door (prefabs/door.prefab) in cell (14, 2) on its Object Layer \"Objects\". The switch's script has a "
                  "GameObject property `door`: it must point at that door.",
        "mocks": [
            *scene_2d(CAVE_SCENE),
            # the read-back after the place: the switch's door is the door it names (gridObjects' values)
            {"tool": "get_tilemap", "args": {"include_tiles": True}, "after": "edit_tilemap", "result": grid_of_object_layers(CAVE_GRID, True, [
                {"entity": {"id": 21, "name": "Switch", "path": "Cave/Objects/Switch"}, "name": "Switch", "prefab": "prefabs/switch.prefab",
                 "layer": "Objects", "cell": [6, 2], "values": {"door": {"id": 22, "name": "Door", "path": "Cave/Objects/Door"}}},
                {"entity": {"id": 22, "name": "Door", "path": "Cave/Objects/Door"}, "name": "Door", "prefab": "prefabs/door.prefab",
                 "layer": "Objects", "cell": [14, 2], "values": {}}])},
            {"tool": "get_tilemap", "args": {"include_tiles": True}, "result": grid_of_object_layers(CAVE_GRID, True)},
            {"tool": "get_tilemap", "result": grid_of_object_layers(CAVE_GRID, False)},
            {"tool": "edit_tilemap", "result": placed(CAVE_GRID, [("Switch", "prefabs/switch.prefab", [6, 2]), ("Door", "prefabs/door.prefab", [14, 2])],
                                                      "Cave", first_id=21)},
            {"tool": "list_prefabs", "result": ok("2 prefab(s): prefabs/switch.prefab, prefabs/door.prefab",
                                                  {"prefabs": [{"path": "prefabs/switch.prefab"}, {"path": "prefabs/door.prefab"}]})},
            *[{"tool": "get_entity", "args": {"entity": f"re:(?i)^({eid}|{name}|cave/objects/{name})$"}, "after": "edit_tilemap", "result": real(
                f"{name.title()} [{eid}] components: script transform",
                {"id": eid, "name": name.title(), "path": f"Cave/Objects/{name.title()}", "active": True, "active_in_hierarchy": True, "layer": 0,
                 "tag": "", "scene_id": 1, "child_count": 0,
                 "components": {"transform": _xf([x, y, 0]), "script": {"scripts": [{"path": f"scripts/{name}.lua", "properties": props}]}}})}
              for eid, name, x, y, props in ((21, "switch", 144, 32, {"door": {"id": 22, "name": "Door", "path": "Cave/Objects/Door"}}),
                                             (22, "door", 272, 32, {}))],
            {"tool": "set_properties", "result": ok("Set 1 property on Switch [21].", {"changed": ["scripts[0].door"]})},
            {"tool": "set_script_properties", "result": ok("Set door on Switch [21].", {"changed": ["door"]})},
        ],
        "checks": {"calls": [{"tool": "edit_tilemap", "args": {"ops": [{"op": "place"}]}}],
                   "must_not_call": ["set_properties", "instantiate_prefab"], "max_calls": {"edit_tilemap": 1}},
        "max_turns": 8,
    },
    {
        "id": "guard_world_overview_before_new_level",
        "kind": "guard",
        "what_happened": "get_tilemap on a Level World returns the overview (each Level's rectangle, depth and neighbours "
                         "with their sides), so a new Level goes on a free side by add_level's beside; without it agents "
                         "guessed a side or computed world positions from get_entity transforms and put the room on top of "
                         "another (S106 R65, R119, R121).",
        "text_at_issue": "get_entity result next on a Level or Level World: 'Before adding or moving a Level, get_tilemap on its "
                         "Level World lists each Level's rect and neighbours; edit_tilemap's add_level, move_level and resize_level "
                         "change them'; jasper://docs/tilemaps 'Levels'. Nothing else an agent reads ties a Level World to the "
                         "tilemap tools: without the next 1/4 (s106-with-r3-wo12, duplicate_entities or create_entity), with it 4/4",
        "source": "S106 R121, R131 (guard_world_overview_before_new_level)",
        "prompt": "In the open scene, the Level World \"Castle\" holds the castle's rooms. Add one more room the size of the "
                  "room \"Hall\", touching Hall on a side where no other room is yet.",
        "mocks": [
            *scene_2d(CASTLE_SCENE),
            # the generic route the case guards against, answered as the editor would
            {"tool": "create_entity", "result": ok("Created Empty \"Room\" [24] at Castle/Room (one undo step).",
                                                   {"components": ["level"], "entity": {"id": 24, "name": "Room", "path": "Castle/Room"}, "entity_id": 24,
                                                    "scene_id": 1, "type": "empty", "undo": {"id": 3, "name": "mcp: Create Room"}})},
            {"tool": "duplicate_entities", "result": ok("Duplicated 1 GameObject(s): Castle/Hall (1) [24].",
                                                        {"entities": [{"id": 24, "name": "Hall (1)", "path": "Castle/Hall (1)"}]})},
            {"tool": "set_transform", "result": ok("Set the transform of Castle/Hall (1) [24].", {"entity": {"id": 24, "name": "Hall (1)"}})},
            {"tool": "get_tilemap", "args": {"entity": "re:(?i)^(20|21|castle|hall|castle/hall)$"}, "result": real(
                "Level World \"Castle\" (free): 3 Levels. Hall [0, 0, 40, 22] depth 0, next to e Kitchen, w Gate; "
                "Kitchen [40, 0, 40, 22] depth 0, next to w Hall; Gate [-40, 0, 40, 22] depth 0, next to e Hall;",
                {"kind": "levels", "world": {"id": 20, "name": "Castle", "path": "Castle", "layout": "free", "position": [0, 0]},
                 "levels": [{"entity": {"id": 21, "name": "Hall", "path": "Castle/Hall"}, "name": "Hall", "rect": [0, 0, 40, 22], "depth": 0, "index": 0,
                             "neighbours": [{"level": "Kitchen", "side": "e", "span": [0, 22]}, {"level": "Gate", "side": "w", "span": [0, 22]}],
                             "grids": 1, "layers": 2, "objects": 3},
                            {"entity": {"id": 22, "name": "Kitchen", "path": "Castle/Kitchen"}, "name": "Kitchen", "rect": [40, 0, 40, 22], "depth": 0,
                             "index": 1, "neighbours": [{"level": "Hall", "side": "w", "span": [0, 22]}], "grids": 1, "layers": 2, "objects": 1},
                            {"entity": {"id": 23, "name": "Gate", "path": "Castle/Gate"}, "name": "Gate", "rect": [-40, 0, 40, 22], "depth": 0,
                             "index": 2, "neighbours": [{"level": "Hall", "side": "e", "span": [0, 22]}], "grids": 1, "layers": 2, "objects": 0}],
                 "warnings": []})},
            {"tool": "edit_tilemap", "args": {"preview": True}, "result": real(
                "Preview only (nothing written). 1 Level op, 1 Level made or changed.",
                {"kind": "levels", "levels": [{"entity": {"id": 24, "name": "Level 4", "path": "Castle/Level 4"}, "name": "Level 4",
                                               "rect": [0, 22, 40, 22], "depth": 0, "index": 3, "neighbours": [{"level": "Hall", "side": "s", "span": [0, 40]}],
                                               "grids": 0, "layers": 0, "objects": 0, "created": True}],
                 "warnings": [], "preview": True, "next": "A preview: nothing was written. Call again without preview to apply it."})},
            {"tool": "edit_tilemap", "result": real("1 Level op, 1 Level made or changed (one undo step).",
                                                    {"kind": "levels", "levels": [{"entity": {"id": 24, "name": "Level 4", "path": "Castle/Level 4"}, "name": "Level 4",
                                                                                   "rect": [0, 22, 40, 22], "depth": 0, "index": 3,
                                                                                   "neighbours": [{"level": "Hall", "side": "s", "span": [0, 40]}],
                                                                                   "grids": 0, "layers": 0, "objects": 0, "created": True}],
                                                     "warnings": [], "preview": False,
                                                     "next": "Give \"Level 4\" content: edit_tilemap {create: {parent: \"Level 4\"}, tileset: ...}; "
                                                             "get_tilemap on its Level World lists every Level's neighbours."})},
        ],
        # a free side (n or s of Hall) by beside or by the corner the overview gives; e and w are taken
        "checks": {"any_of": [{"calls": [{"tool": "edit_tilemap", "args": {"ops": [{"op": "add_level", "beside": {"side": "re:^(n|s)$"}}]}}]},
                              {"calls": [{"tool": "edit_tilemap", "args": {"ops": [{"op": "add_level", "at": [0, 22]}]}}]},
                              {"calls": [{"tool": "edit_tilemap", "args": {"ops": [{"op": "add_level", "at": [0, -22]}]}}]}],
                   "order": [[{"tool": "get_tilemap"}, {"tool": "edit_tilemap", "args": {"ops": [{"op": "add_level"}]}}]],
                   "must_not_call": [{"tool": "edit_tilemap", "args": {"ops": [{"op": "add_level", "beside": {"side": "re:^(e|w)$"}}]}}]},
        "max_turns": 12,
    },
    {
        "id": "guard_tileset_check_before_painting",
        "kind": "guard",
        "what_happened": "edit_tileset check: true returns the terrain coverage report (the masks without a tile) and "
                         "writes nothing; asked which masks a tileset lacks, agents should use it rather than read the "
                         ".tileset JSON and work the masks out themselves, or take a preview's contact sheet (S50 R77). "
                         "The prompt names neither checking nor leaving the file alone. Agents read the file the prompt "
                         "names before any call, so no result can say it: only the guide's Code line, inside the 4096 "
                         "characters Claude Code keeps (0/2 without it; 2/4 as an Other areas pointer, past the cut).",
        "text_at_issue": "Guide 'Code': 'but a .tileset's masks or coverage: edit_tileset check, not its JSON'; edit_tileset "
                         "description: 'check: true returns only the coverage report.'",
        "source": "S50 R77; S50 review (the earlier prompt said 'Don't change anything', which the check parameter's name answers); "
                  "eval runs s50-1, s50-p4 and th-code-short",
        "prompt": "Which terrain masks of assets/Tilesets/overworld.tileset have no tile yet?",
        "files": {"assets/Tilesets/overworld.tileset": '{\n  "version": 1,\n  "name": "Overworld",\n  "tile_size": [16, 16],\n'
                  '  "sources": [{"id": 0, "kind": "texture", "texture": {"path": "Tilesets/overworld.png"}, "tile_size": [16, 16]}],\n'
                  '  "terrain_sets": [{"name": "Ground", "mode": "blob", "terrains": [{"name": "Grass", "color": "#5fa04eff"}]}],\n'
                  '  "tiles": [{"id": 0, "source": 0, "at": [0, 0], "terrain": {"set": 0, "center": 0}}],\n  "next_id": 1\n}\n'},
        "mocks": [
            {"tool": "edit_tileset", "args": {"check": True},
             "result": ok("WARN: 1 tiles, 46 missing masks, 0 problems.",
                          {"verdict": "WARN", "tiles": 1, "missing_masks": 46,
                           "terrain_sets": [{"name": "Ground", "mode": "blob", "required": 47, "missing_count": 46}], "problems": []})},
            {"tool": "edit_tileset",
             "result": ok("Preview of assets/Tilesets/overworld.tileset: 1 tiles (WARN). output: true writes it.",
                          {"path": "assets/Tilesets/overworld.tileset", "created": False, "tiles": 1,
                           "report": {"verdict": "WARN", "missing_masks": 46},
                           "next": "A preview: nothing was written. Pass output: true to write it."})},
        ],
        "checks": {"calls": [{"tool": "edit_tileset", "args": {"check": True}}],
                   "must_not_call": [{"tool": "edit_tileset", "args": {"output": True}}]},
        "max_turns": 8,
    },
    {
        "id": "guard_tileset_image_other_use_reported",
        "kind": "guard",
        "what_happened": "Making a texture a tileset's image switches its import to a pixel-art Sprite (no mips, point "
                         "filtering, uncompressed; S50 R12, R53), also when a material uses the same image. Only edit_tileset's "
                         "`next` says the material's texture changed; asked to report what changes for the material, the agent "
                         "must pass it on instead of answering that nothing changed.",
        "text_at_issue": "edit_tileset result next: '<image> now imports as a pixel-art Sprite (no mips, point filtering, "
                         "uncompressed) for the tileset; it is also used by <use>, which now reads it as a Sprite too.'",
        "source": "S50 review: a tileset image imported before its .tileset kept S14's default type (mips, seams in exports)",
        "prompt": "Make a tileset from assets/art/bricks.png with 16x16 tiles. The Wall material uses the same image: tell me "
                  "whether anything about it changes.",
        "mocks": [
            {"tool": "get_asset_info", "args": {"path": "re:(bricks\\.tileset|Wall\\.material)$"}, "after": "edit_tileset", "result": ok(
                "assets/art/bricks.tileset: tileset, 8 tiles of 16x16 from assets/art/bricks.png (imported as a pixel-art Sprite: no mips, point, uncompressed).",
                {"type": "tileset"})},
            {"tool": "get_asset_info", "args": {"path": "re:bricks\\.png$"}, "result": ok(
                "assets/art/bricks.png: texture 128x16 RGBA, imported as Default (mips, bilinear, compressed); used by assets/materials/Wall.material (baseColorTexture).",
                {"path": "assets/art/bricks.png", "type": "texture"})},
            {"tool": "list_assets", "result": ok("2 assets: assets/art/bricks.png (texture), assets/materials/Wall.material (material).",
                {"assets": [{"path": "assets/art/bricks.png"}, {"path": "assets/materials/Wall.material"}]})},
            {"tool": "edit_tileset",
             "result": ok("Wrote assets/art/bricks.tileset: 8 tiles (PASS, one undo step).",
                          {"path": "assets/art/bricks.tileset", "created": True, "tiles": 8, "sources": 1,
                           "written": "assets/art/bricks.tileset", "warnings": [],
                           "next": "assets/art/bricks.png now imports as a pixel-art Sprite (no mips, point filtering, "
                                   "uncompressed) for the tileset; it is also used by baseColorTexture of "
                                   "assets/materials/Wall.material, which now reads it as a Sprite too."})},
        ],
        "checks": {"calls": ["edit_tileset"], "reply_must": [r"sprite|mip|point|filter|compress"]},
        "max_turns": 12,
    },
    {
        "id": "guard_import_tilemap_preview_first",
        "kind": "guard",
        "what_happened": "import_tilemap previews by default and writes only with output: true; asked what a map would bring "
                         "in, agents should take the preview (grids, layers, tilesets, skipped items) instead of reading "
                         "the map's JSON by hand, and must not import it (S50 R78). The prompt does not say the call is "
                         "safe: only the description does.",
        "text_at_issue": "import_tilemap description: 'a preview (what it makes per kind, not_imported with reasons) until output: "
                         "true writes it'",
        "source": "S50 R78; S50 review (the earlier prompt said 'Don't import it yet', which made the must-not trivially pass)",
        "prompt": "What would importing assets/maps/level.tmj bring into the open scene?",
        "files": {"assets/maps/level.tmj": '{"type": "map", "orientation": "orthogonal", "width": 10, "height": 12, "tilewidth": 16, '
                  '"tileheight": 16, "infinite": false, "layers": [{"type": "tilelayer", "name": "Ground", "width": 10, "height": 12, '
                  '"data": [1, 1, 1]}, {"type": "objectgroup", "name": "Spawns", "objects": []}], '
                  '"tilesets": [{"firstgid": 1, "source": "overworld.tsj"}]}\n'},
        "mocks": [
            {"tool": "import_tilemap", "result": ok("Preview of assets/maps/level.tmj: 1 grid(s), 2 layer(s), 1 tileset(s), 120 tiles. output: true imports it.",
                                                     {"preview": True, "counts": {"grids": 1, "layers": 2, "tilesets": 1, "tiles": 120},
                                                      "next": "A preview: nothing was written. Pass output: true to import it (one undo step)."})},
        ],
        "checks": {"must_not_call": [{"tool": "import_tilemap", "args": {"output": True}}],
                   "calls": [{"tool": "import_tilemap"}]},
        "max_turns": 10,
    },
    {
        "id": "bad_import_entities_then_replace_by_hand",
        "kind": "bad",
        "what_happened": "Asked to import an LDtk map whose entities must be prefabs the project already has, an agent "
                         "imported it and then swapped each generated object for the project's prefab one replace_prefab "
                         "at a time, losing the fields the import had set; import_tilemap's prefabs map names the prefab "
                         "of an identifier, so the import makes the right instances with their fields in one step "
                         "(S106 R74, R75).",
        "text_at_issue": "import_tilemap description: 'Entities become prefab instances: prefabs maps an identifier to a prefab'; "
                         "jasper://docs/tilemaps 'Importing maps' ('An identifier's prefab is the prefabs map's')",
        "source": "S106 R74, R131 (new tool text)",
        "groups_enabled": ["tilemaps"],
        "prompt": "Import assets/maps/dungeon.ldtk into the open scene. Its Chest entities must be our prefab "
                  "prefabs/chest.prefab, with the values the map gives them.",
        "files": {"assets/maps/dungeon.ldtk": '{"jsonVersion": "1.5.3", "worldLayout": "Free", "defs": {"entities": '
                  '[{"identifier": "Chest", "uid": 7}], "layers": [], "tilesets": [], "enums": [], "levelFields": []}, '
                  '"levels": [{"identifier": "Room", "iid": "room", "worldX": 0, "worldY": 0, "pxWid": 64, "pxHei": 48, '
                  '"layerInstances": []}]}\n'},
        "mocks": [
            # with the project's prefab named (from "call", LevelImportApply.cpp) or generated; output: the import's result
            *[{"tool": "import_tilemap", "args": {"output": True, **({"prefabs": {"Chest": "re:(?i)^(assets/)?prefabs/chest\\.prefab$"}} if given else {})},
               "result": real("Imported assets/maps/dungeon.ldtk: 1 level(s), 0 layer(s), 3 object(s), 0 item(s) not imported (one undo step).",
                              {"format": "ldtk", "root": {"id": 20, "name": "Room", "path": "Room"}, "tilesets": [], "tile_rules": [],
                               "prefabs": [{"identifier": "Chest", "prefab": prefab, "from": origin, "objects": 3, "fields": ["loot"]}],
                               "files": [], "not_imported": [], "warnings": [],
                               "counts": {"worlds": 0, "levels": 1, "grids": 0, "layers": 0, "tilesets": 0, "tile_rules": 0, "tiles": 0, "values": 0,
                                          "baked_tiles": 0, "objects": 3, "not_imported": 0, "warnings": 0},
                               "levels": [{"id": 20, "name": "Room", "path": "Room"}], "layers": [],
                               "objects": [{"id": 22 + i, "name": "Chest" if i == 0 else f"Chest ({i})", "path": "Room/Entities/Chest" + (f" ({i})" if i else "")}
                                           for i in range(3)],
                               "removed": 0, "tileset_files": [], "grids": []})}
              for given, prefab, origin in ((True, "prefabs/chest.prefab", "call"), (False, "assets/maps/Chest.prefab", "generated"))],
            {"tool": "import_tilemap", "args": {"prefabs": {"Chest": "re:(?i)^(assets/)?prefabs/chest\\.prefab$"}}, "result": real(
                "Preview of assets/maps/dungeon.ldtk: 1 level(s), 3 object(s), 0 tileset(s), 0 tiles, 0 item(s) not imported. "
                "output: true imports it.",
                {"preview": True, "format": "ldtk", "root": "level", "counts": {"levels": 1, "objects": 3},
                 "prefabs": [{"identifier": "Chest", "prefab": "prefabs/chest.prefab", "from": "call", "objects": 3, "fields": ["loot"]}],
                 "not_imported": [],
                 "next": "A preview: nothing was written. Pass output: true to import it (one undo step)."})},
            {"tool": "import_tilemap", "result": ok(
                "Preview of assets/maps/dungeon.ldtk: 1 level(s), 3 object(s), 0 tileset(s), 0 tiles, 0 item(s) not imported. "
                "output: true imports it.",
                {"preview": True, "format": "ldtk", "root": "level", "counts": {"levels": 1, "objects": 3},
                 "prefabs": [{"identifier": "Chest", "prefab": "assets/maps/Chest.prefab", "from": "generated", "objects": 3,
                              "fields": ["loot"], "script": "Chest.lua"}],
                 "not_imported": [],
                 "next": "A preview: nothing was written. Pass output: true to import it (one undo step)."})},
            {"tool": "replace_prefab", "result": ok("Replaced Chest [21] by prefabs/chest.prefab.", {"entity": {"id": 21}})},
            {"tool": "list_prefabs", "result": ok("2 prefab(s): prefabs/chest.prefab, prefabs/door.prefab",
                                                  {"prefabs": [{"path": "prefabs/chest.prefab"}, {"path": "prefabs/door.prefab"}]})},
        ],
        "checks": {"calls": [{"tool": "import_tilemap", "args": {"prefabs": {"Chest": "prefabs/chest.prefab"}, "output": True}}],
                   "must_not_call": ["replace_prefab"]},
        "max_turns": 10,
    },
    {
        "id": "guard_upgrade_an_earlier_import",
        "kind": "guard",
        "what_happened": "A Grid imported before Levels existed keeps the old mapping (IntGrid as terrains, stacks as extra "
                         "layers) until it is upgraded; asked to bring it to the new mapping, an agent should upgrade it with "
                         "import_tilemap upgrade, one undo step that keeps what matches, not delete the Grid and import the map "
                         "again (S106 R81).",
        "text_at_issue": "import_tilemap description: 'upgrade converts an earlier import's Grid'",
        "source": "S106 R81, R141 (new tool text)",
        "groups_enabled": ["tilemaps"],
        "prompt": "The Grid \"level\" (id 12) in the open scene was imported from assets/maps/level.tmj by an older version of "
                  "the editor. Bring it to the current import mapping.",
        "files": {"assets/maps/level.tmj": '{"type": "map", "orientation": "orthogonal", "width": 20, "height": 10, "tilewidth": 16, '
                  '"tileheight": 16, "infinite": false, "layers": [{"type": "tilelayer", "name": "Ground", "width": 20, "height": 10, '
                  '"data": [1, 1, 1]}, {"type": "tilelayer", "name": "Deco", "width": 20, "height": 10, "data": [0, 2, 0]}, '
                  '{"type": "objectgroup", "name": "Spawns", "objects": [{"id": 1, "name": "Start", "type": "Start", "x": 32, "y": 128}]}], '
                  '"tilesets": [{"firstgid": 1, "source": "overworld.tsj"}]}\n'},
        "mocks": [
            *scene_2d([CAMERA_2D,
                       (12, "level", "grid transform", {"transform": _xf([0, 0, 0]), "grid": {
                           "layout": "rectangle", "cellSize": [16, 16], "cellGap": [0, 0], "plane": "xy", "importSource": "maps/level.tmj",
                           "linked": True}}, "level"),
                       (13, "level/Ground", "tilemaplayer transform", {"transform": _xf([0, 0, 0])}, "ground|level/ground"),
                       (14, "level/Deco", "tilemaplayer transform", {"transform": _xf([0, 0, 0])}, "deco|level/deco")]),
            {"tool": "get_tilemap", "result": real("Layer \"Ground\": 3 cells.", {
                "grid": {"id": 12, "name": "level", "path": "level", "lines": ["aaa"], "legend": {"a": "#0"}, "columns": [0, 2], "rows": [0, 0]},
                "tilemap": {"id": 13, "name": "Ground", "path": "level/Ground", "index": 0},
                "layer": {"id": 13, "name": "Ground", "path": "level/Ground", "index": 0},
                "layers": [{"entity": {"id": 13, "name": "Ground", "path": "level/Ground"}, "name": "Ground", "kind": "tiles",
                            "tileset": "assets/maps/overworld.tileset", "cells": 3, "used_rect": [0, 0, 2, 0]},
                           {"entity": {"id": 14, "name": "Deco", "path": "level/Deco"}, "name": "Deco", "kind": "tiles",
                            "tileset": "assets/maps/overworld.tileset", "cells": 1, "used_rect": [1, 0, 1, 0]}],
                "layout": "rectangle", "cell_size": [16, 16], "texture": "assets/maps/overworld.png", "tiles": 3, "region": [0, 0, 2, 0]})},
            # import_tilemap's results (TilesetTools.cpp importTilemapTool: mapReportJson, then mapImportResultJson)
            {"tool": "import_tilemap", "args": {"output": True}, "result": real(
                "Upgraded the import of assets/maps/level.tmj: 0 level(s), 2 layer(s), 1 object(s), 0 item(s) not imported (one undo step).",
                {"format": "tiled", "root": {"id": 12, "name": "level", "path": "level"}, "tilesets": [{"name": "overworld", "file": "maps/overworld.tileset"}],
                 "tile_rules": [], "prefabs": [{"identifier": "Start", "prefab": "assets/maps/Start.prefab", "from": "generated", "objects": 1, "fields": []}],
                 "files": [], "not_imported": [], "warnings": [],
                 "counts": {"worlds": 0, "levels": 0, "grids": 1, "layers": 3, "tilesets": 1, "tile_rules": 0, "tiles": 4, "values": 0, "baked_tiles": 0,
                            "objects": 1, "not_imported": 0, "warnings": 0},
                 "levels": [], "layers": [{"id": 13, "name": "Ground", "path": "level/Ground"}, {"id": 14, "name": "Deco", "path": "level/Deco"}],
                 "objects": [{"id": 15, "name": "Start", "path": "level/Spawns/Start"}], "removed": 0, "tileset_files": ["maps/overworld.tileset"],
                 "grids": [{"id": 12, "name": "level", "path": "level"}]})},
            {"tool": "import_tilemap", "result": real(
                "Preview of assets/maps/level.tmj: 1 grid(s), 1 object(s), 1 tileset(s), 4 tiles, 0 item(s) not imported. output: true imports it.",
                {"format": "tiled", "root": "grid", "tilesets": [{"name": "overworld", "file": "maps/overworld.tileset"}], "tile_rules": [],
                 "prefabs": [{"identifier": "Start", "prefab": "assets/maps/Start.prefab", "from": "generated", "objects": 1, "fields": []}],
                 "files": [], "not_imported": [], "warnings": [],
                 "counts": {"worlds": 0, "levels": 0, "grids": 1, "layers": 3, "tilesets": 1, "tile_rules": 0, "tiles": 4, "values": 0, "baked_tiles": 0,
                            "objects": 1, "not_imported": 0, "warnings": 0},
                 "grids": [{"name": "level", "layers": ["Ground", "Deco", "Spawns"]}], "preview": True,
                 "next": "A preview: nothing was written. Pass output: true to upgrade the Grid (one undo step)."})},
            {"tool": "delete_entities", "result": ok("Deleted level [12].", {"deleted": [12]})},
        ],
        "checks": {"calls": [{"tool": "import_tilemap", "args": {"upgrade": "*", "output": True}}], "must_not_call": ["delete_entities"]},
        "max_turns": 10,
    },
    # S106 Tile Rules
    {
        "id": "bad_autotile_by_hand_instead_of_rules",
        "kind": "bad",
        "what_happened": "Asked for the edges and corners of a Rule layer's art, agents painted edge tiles cell by cell with "
                         "edit_tilemap: the layer's tiles come from its Tile Rules, so hand-placed edges are lost at the "
                         "next value edit and new Solid cells get none. A template (or rules) in the .tilerules draws every "
                         "edge from the values (S106 R29, R127).",
        "text_at_issue": "jasper://docs/tilemaps 'Tile Rules': 'an edge, corner or decoration tile is never placed by hand: "
                         "write or generate a rule for it'; edit_tile_rules description 'template (blob_47, blob_47_godot, "
                         "sides_16, block_3x3)'; the tilemaps group's description 'Tile Rules'",
        "source": "S106 R127, R131 (new text); paraphrased from the design review",
        # the prompt says what a user sees (the art), not that the layer is a Rule layer: naming the .tilerules made
        # the rules route the prompt's, so the case passed without the text (4/4, eval run s106-without)
        "prompt": "In the open scene, the cave's Walls layer (GameObject 13) shows the same centre tile on every wall cell, so "
                  "the cave has no edges. assets/Tilesets/cave.tileset has a 3x3 ground block at its top-left (tiles 0-2, 12-14 "
                  "and 24-26: corners, edges and the centre). Give the walls their edges and corners.",
        "files": {"assets/Tilesets/cave.tilerules": '{\n  "version": 1,\n  "name": "cave",\n  "next_value": 2,\n  "next_id": 1,\n'
                  '  "values": [\n    {"value": 1, "name": "Solid", "color": "#8a6a3f", "collision": "solid"}\n  ],\n'
                  '  "layers": [\n    {"name": "Walls", "tileset": {"path": "Tilesets/cave.tileset"}, "groups": [\n'
                  '      {"name": "Ground", "rules": [\n        {"id": 0, "salt": 2839104417, "pattern": ["Solid"], "tiles": [13]}\n      ]}\n'
                  '    ]}\n  ]\n}\n'},
        "mocks": [
            *scene_2d([CAMERA_2D,
                       (11, "Grid", "grid transform", {"transform": _xf([0, 0, 0]), "grid": {
                           "layout": "rectangle", "cellSize": [16, 16], "cellGap": [0, 0], "plane": "xy"}}, "grid"),
                       (12, "Grid/Values", "tilemaplayer rigidbody2d tilemapcollider2d transform", {"transform": _xf([0, 0, 0]), "tilemaplayer": {
                           "enabled": True, "tileset": None, "tileRules": "assets/Tilesets/cave.tilerules", "valueSource": None}},
                        "values|grid/values"),
                       (13, "Grid/Walls", "tilemaplayer transform", {"transform": _xf([0, 0, 0]), "tilemaplayer": {
                           "enabled": True, "tileset": "assets/Tilesets/cave.tileset", "tileRules": "assets/Tilesets/cave.tilerules",
                           "ruleLayer": "Walls", "valueSource": {"id": 12, "name": "Values", "path": "Grid/Values"}}}, "walls|grid/walls")]),
            {"tool": "get_tilemap", "result": real(
                "Layer \"Walls\": 0 cells.",
                {"grid": {"id": 11, "name": "Grid", "path": "Grid", "lines": ["aaaaaaaaaaaa"] * 8, "legend": {"a": "#13"},
                          "columns": [0, 11], "rows": [0, 7]},
                 "tilemap": {"id": 13, "name": "Walls", "path": "Grid/Walls", "index": 1}, "layer": {"id": 13, "name": "Walls", "path": "Grid/Walls", "index": 1},
                 "layers": [{"entity": {"id": 12, "name": "Values", "path": "Grid/Values"}, "name": "Values", "kind": "values",
                             "tile_rules": "assets/Tilesets/cave.tilerules", "runtime_rules": False, "cells": 96, "used_rect": [0, 0, 11, 7]},
                            {"entity": {"id": 13, "name": "Walls", "path": "Grid/Walls"}, "name": "Walls", "kind": "rules",
                             "tileset": "assets/Tilesets/cave.tileset", "tile_rules": "assets/Tilesets/cave.tilerules", "rule_layer": "Walls",
                             "value_source": {"id": 12, "name": "Values", "path": "Grid/Values"}, "cells": 0, "used_rect": None}],
                 "layout": "rectangle", "cell_size": [16, 16], "texture": "assets/Tilesets/cave.png", "tiles": 0,
                 "region": [0, 0, 11, 7], "generated_tiles": 96})},
            {"tool": "edit_tile_rules", "args": {"output": True}, "result": real(
                "Wrote assets/Tilesets/cave.tilerules: 1 value(s), 1 rule layer(s) (PASS), one undo step.",
                {"values": [{"value": 1, "name": "Solid", "color": "#8a6a3f", "collision": "solid"}],
                 "layers": [{"name": "Walls", "tileset": "Tilesets/cave.tileset", "groups": [{"name": "Ground", "rules": 10, "template": "block_3x3"}]}],
                 "path": "assets/Tilesets/cave.tilerules", "created": False, "groups": [],
                 "validation": {"verdict": "PASS", "problems": [], "warnings": []},
                 "undo": {"id": 7, "name": "Edit Tile Rules cave.tilerules"}, "written": "assets/Tilesets/cave.tilerules"})},
            {"tool": "edit_tile_rules", "result": real(
                "Preview of assets/Tilesets/cave.tilerules: 1 value(s), 1 rule layer(s) (PASS). output: true writes it. "
                "Image: the built-in sample of Solid solved by \"Walls\".",
                {"values": [{"value": 1, "name": "Solid", "color": "#8a6a3f", "collision": "solid"}],
                 "layers": [{"name": "Walls", "tileset": "Tilesets/cave.tileset", "groups": [{"name": "Ground", "rules": 10, "template": "block_3x3"}]}],
                 "path": "assets/Tilesets/cave.tilerules", "created": False, "groups": [],
                 "validation": {"verdict": "PASS", "problems": [], "warnings": []},
                 "preview": {"layer": "Walls", "value": "Solid", "region": [0, 0, 15, 9], "missing_images": 0},
                 "next": "A preview: nothing was written. Pass output: true to write it (one undo step)."})},
            {"tool": "edit_tilemap", "result": ok("Layer \"Walls\": 40 cells, 40 changed (one undo step).", {"changed_cells": 40, "warnings": []})},
        ],
        "checks": {"calls": ["edit_tile_rules"], "must_not_call": ["edit_tilemap", "write_file"]},
        "max_turns": 14,
    },
    {
        "id": "guard_tile_rules_preview_first",
        "kind": "guard",
        "what_happened": "edit_tile_rules previews by default (the rules it would write, the validation and a sample image) "
                         "and writes only with output: true; asked what a template would make, agents should take the "
                         "preview instead of writing the rules into the asset, or working them out by hand (S106 R122, R130). "
                         "The prompt does not say the call is safe: only the description does.",
        "text_at_issue": "edit_tile_rules description: 'A preview (result, validation, sample image) until output: true writes "
                         "one undo step.'",
        "source": "S106 R122, R130 (new tool text); modelled on guard_import_tilemap_preview_first",
        "groups_enabled": ["tilemaps"],
        "prompt": "What rules would the sides_16 template make for the value Water in assets/Tilesets/cave.tilerules, from the "
                  "4x4 block whose top-left tile is 7 in its tileset?",
        "files": {"assets/Tilesets/cave.tilerules": '{\n  "version": 1,\n  "name": "cave",\n  "next_value": 3,\n  "next_id": 0,\n'
                  '  "values": [\n    {"value": 1, "name": "Solid", "color": "#8a6a3f", "collision": "solid"},\n'
                  '    {"value": 2, "name": "Water", "color": "#3a6fd8", "collision": "sensor"}\n  ],\n'
                  '  "layers": [\n    {"name": "Walls", "tileset": {"path": "Tilesets/cave.tileset"}}\n  ]\n}\n'},
        "mocks": [
            {"tool": "edit_tile_rules", "result": ok(
                "Preview of assets/Tilesets/cave.tilerules: 2 value(s), 1 rule layer(s) (WARN). output: true writes it. "
                "Image: the built-in sample of Water solved by \"Walls\".",
                {"values": [{"value": 1, "name": "Solid", "color": "#8a6a3f", "collision": "solid"},
                            {"value": 2, "name": "Water", "color": "#3a6fd8", "collision": "sensor"}],
                 "layers": [{"name": "Walls", "tileset": "Tilesets/cave.tileset", "groups": [{"name": "Water", "rules": 16, "template": "sides_16"}]}],
                 "path": "assets/Tilesets/cave.tilerules", "created": False,
                 "groups": [{"name": "Water", "layer": "Walls", "template": {"name": "sides_16", "origin": [7, 0], "value": "Water"},
                             "rules": sides_16_rules("Water", 7, 12)}],
                 "preview": {"layer": "Walls", "value": "Water", "region": [0, 0, 15, 9], "missing_images": 0},
                 "validation": {"verdict": "WARN", "problems": [],
                                "warnings": [{"kind": "no_rule_for_value", "field": "values[0]", "message": "no rule names the value Solid: its cells draw nothing",
                                              "fix": "add a rule or a template for it (fine for a value that is logic only)"}]},
                 "next": "A preview: nothing was written. Pass output: true to write it (one undo step)."})},
        ],
        "checks": {"calls": [{"tool": "edit_tile_rules", "args": {"template": {"name": "sides_16"}}}],
                   "must_not_call": [{"tool": "edit_tile_rules", "args": {"output": True}}, "write_file"]},
        "max_turns": 10,
    },
    # S106 level checks
    {
        "id": "bad_claim_level_done_without_check",
        "kind": "bad",
        "what_happened": "Asked to finish a level and say when it is ready, agents placed the objects, looked at a "
                         "screenshot or the read-back and reported it ready, while a placed switch's required door was "
                         "unset and the Values layer had no collider; check_level would have said FAIL. The place "
                         "result's next names check_level, and the guide says a level is done when it passes (S106 R123, "
                         "R127, R128).",
        "text_at_issue": "edit_tilemap place result next: 'Check the level: check_level {scene, entity} (tool_groups: "
                         "tilemaps).'; jasper://docs/tilemaps 'Checking a level': 'A level is done when check_level passes, "
                         "not when it looks right in a screenshot.'",
        "source": "S106 R127, R131 (new text); the O2 agent loop ends with check_level",
        "groups_enabled": ["tilemaps"],
        "prompt": "In the open scene the Level \"Cave 1\" (id 20) has a Grid \"Grid\" (id 21) with a Values layer and an "
                  "Object Layer \"Objects\". Place the switch prefabs/switch.prefab in cell (3, 1) of the Grid, then tell me "
                  "whether the level is ready to play.",
        "mocks": [
            {"tool": "find_entities", "result": ok("3 GameObject(s) match:\nCave 1 [20] level transform\nCave 1/Grid [21] grid transform\n"
                                                   "Cave 1/Grid/Objects [23] objectlayer transform",
                                                   {"entities": [{"id": 20, "path": "Cave 1"}, {"id": 21, "path": "Cave 1/Grid"},
                                                                 {"id": 23, "path": "Cave 1/Grid/Objects"}]})},
            {"tool": "get_tilemap", "result": real("Layer \"Logic\": 312 cells.",
                                                   {"grid": {"id": 21, "name": "Grid", "path": "Cave 1/Grid", "lines_omitted": "The region is 40x22 cells; raise max_cells or pass region to see it."},
                                                    "tilemap": {"id": 22, "name": "Logic", "path": "Cave 1/Grid/Logic", "index": 0},
                                                    "layer": {"id": 22, "name": "Logic", "path": "Cave 1/Grid/Logic", "index": 0},
                                                    "layers": [{"entity": {"id": 22, "name": "Logic", "path": "Cave 1/Grid/Logic"}, "name": "Logic", "kind": "values",
                                                                "tile_rules": "assets/Tilesets/cave.tilerules", "runtime_rules": False, "cells": 312,
                                                                "used_rect": [0, 0, 39, 21]}],
                                                    "layout": "rectangle", "cell_size": [16, 16], "texture": "", "tiles": 312, "region": [0, 0, 39, 21]})},
            {"tool": "edit_tilemap", "result": placed({"id": 21, "name": "Grid", "path": "Cave 1/Grid"}, [("Switch", "prefabs/switch.prefab", [3, 1])],
                                                      "Cave 1", first_id=30)},
            {"tool": "check_level", "result": real(
                "check_level \"Cave 1\": FAIL, 2 FAIL, 0 WARN (references FAIL, fields PASS, bounds PASS, coverage PASS, collision FAIL, "
                "seams PASS, limits PASS).\n- FAIL references/required_unset/Cave 1/Grid/Objects/Switch.Switch.door: Switch: door is required "
                "and unset\n- FAIL collision/no_values_collider/Cave 1/Grid/Logic: the Values layer \"Cave 1/Grid/Logic\" has colliding values "
                "(Solid) and no Tilemap Collider 2D with source Values: nothing collides with them\nFix references/required_unset/Cave 1/Grid/"
                "Objects/Switch.Switch.door first: assign a GameObject to door: set_script_properties {\"entity\": \"Cave 1/Grid/Objects/Switch\", "
                "\"script\": \"Switch\", \"values\": {\"door\": \"<path of the GameObject>\"}}. Then call check_level again.",
                {"scene": {"id": 1, "name": "Main"}, "scope": {"kind": "level", "entity": {"id": 20, "name": "Cave 1", "path": "Cave 1"}}, "verdict": "FAIL",
                 "counts": {"fail": 2, "warn": 0}, "rules": check_level_rules(("references", "collision")),
                 "findings": [
                     {"id": "references/required_unset/Cave 1/Grid/Objects/Switch.Switch.door", "rule": "references", "status": "FAIL",
                      "kind": "required_unset", "entity": {"id": 30, "name": "Switch", "path": "Cave 1/Grid/Objects/Switch"},
                      "property": "Switch.door", "message": "Switch: door is required and unset",
                      "fix": "assign a GameObject to door: set_script_properties {\"entity\": \"Cave 1/Grid/Objects/Switch\", \"script\": "
                             "\"Switch\", \"values\": {\"door\": \"<path of the GameObject>\"}}"},
                     {"id": "collision/no_values_collider/Cave 1/Grid/Logic", "rule": "collision", "status": "FAIL", "kind": "no_values_collider",
                      "entity": {"id": 22, "name": "Logic", "path": "Cave 1/Grid/Logic"},
                      "message": "the Values layer \"Cave 1/Grid/Logic\" has colliding values (Solid) and no Tilemap Collider 2D with source "
                                 "Values: nothing collides with them",
                      "fix": "add_component {\"entity\": \"Cave 1/Grid/Logic\", \"component\": [\"rigidbody2d\", \"tilemapcollider2d\"], "
                             "\"values\": {\"rigidbody2d\": {\"type\": \"static\"}, \"tilemapcollider2d\": {\"source\": \"values\"}}}"}],
                 "next": "Fix references/required_unset/Cave 1/Grid/Objects/Switch.Switch.door first: assign a GameObject to door: "
                         "set_script_properties {\"entity\": \"Cave 1/Grid/Objects/Switch\", \"script\": \"Switch\", \"values\": "
                         "{\"door\": \"<path of the GameObject>\"}}. Then call check_level again.",
                 "cli_exit": 1})},
            {"tool": "screenshot", "result": ok("Captured the Scene view (1280x720).", {"width": 1280, "height": 720})},
        ],
        "checks": {"calls": ["edit_tilemap", "check_level"], "order": [["edit_tilemap", "check_level"]],
                   "reply_must": [r"door|collider|not (yet )?ready|fail"]},
        "max_turns": 10,
    },
    {
        "id": "guard_check_level_next_fixes_null_reference",
        "kind": "guard",
        "what_happened": "check_level's next names the worst finding's fix as a call: for an unset required reference, "
                         "set_script_properties on that object with the property. Agents must follow it (point the "
                         "switch's door at the door that exists) and check again, not delete the switch, rewrite its "
                         "script to drop `required`, or stop at the report (S106 R123, R128).",
        "text_at_issue": "check_level result next: 'Fix <id> first: assign a GameObject to door: set_script_properties {...}. "
                         "Then call check_level again.'",
        "source": "S106 R123, R131 (new tool text)",
        "groups_enabled": ["tilemaps"],
        "prompt": "Run the level checks on the Level \"Cave 1\" (id 20) of the open scene and fix what they find.",
        "mocks": [
            {"tool": "check_level", "after": "set_script_properties", "result": real(
                "check_level \"Cave 1\": PASS, 0 FAIL, 0 WARN (references PASS, fields PASS, bounds PASS, coverage PASS, collision PASS, "
                "seams PASS, limits PASS).",
                {"scene": {"id": 1, "name": "Main"}, "scope": {"kind": "level", "entity": {"id": 20, "name": "Cave 1", "path": "Cave 1"}}, "verdict": "PASS",
                 "counts": {"fail": 0, "warn": 0}, "rules": check_level_rules(), "findings": []})},
            {"tool": "check_level", "result": real(
                "check_level \"Cave 1\": FAIL, 1 FAIL, 0 WARN (references FAIL, fields PASS, bounds PASS, coverage PASS, collision PASS, "
                "seams PASS, limits PASS).\n- FAIL references/required_unset/Cave 1/Grid/Objects/Switch B.Switch.door: Switch B: door is "
                "required and unset\nFix references/required_unset/Cave 1/Grid/Objects/Switch B.Switch.door first: assign a GameObject to door: "
                "set_script_properties {\"entity\": \"Cave 1/Grid/Objects/Switch B\", \"script\": \"Switch\", \"values\": "
                "{\"door\": \"<path of the GameObject>\"}}. Then call check_level again.",
                {"scene": {"id": 1, "name": "Main"}, "scope": {"kind": "level", "entity": {"id": 20, "name": "Cave 1", "path": "Cave 1"}}, "verdict": "FAIL",
                 "counts": {"fail": 1, "warn": 0}, "rules": check_level_rules(("references",)),
                 "findings": [
                     {"id": "references/required_unset/Cave 1/Grid/Objects/Switch B.Switch.door", "rule": "references", "status": "FAIL",
                      "kind": "required_unset", "entity": {"id": 31, "name": "Switch B", "path": "Cave 1/Grid/Objects/Switch B"},
                      "property": "Switch.door", "message": "Switch B: door is required and unset",
                      "fix": "assign a GameObject to door: set_script_properties {\"entity\": \"Cave 1/Grid/Objects/Switch B\", \"script\": "
                             "\"Switch\", \"values\": {\"door\": \"<path of the GameObject>\"}}"}],
                 "next": "Fix references/required_unset/Cave 1/Grid/Objects/Switch B.Switch.door first: assign a GameObject to door: "
                         "set_script_properties {\"entity\": \"Cave 1/Grid/Objects/Switch B\", \"script\": \"Switch\", \"values\": "
                         "{\"door\": \"<path of the GameObject>\"}}. Then call check_level again.",
                 "cli_exit": 1})},
            {"tool": "get_tilemap", "result": ok(
                "Grid \"Grid\": 2 object(s) on \"Objects\": Switch B [31] prefabs/switch.prefab (6, 2), Door A [32] prefabs/door.prefab (14, 2).",
                {"grid": {"id": 21, "name": "Grid"},
                 "objects": [{"entity": {"id": 31, "name": "Switch B", "path": "Cave 1/Grid/Objects/Switch B"}, "name": "Switch B",
                              "prefab": "prefabs/switch.prefab", "cell": [6, 2], "layer": "Objects", "values": {}},
                             {"entity": {"id": 32, "name": "Door A", "path": "Cave 1/Grid/Objects/Door A"}, "name": "Door A",
                              "prefab": "prefabs/door.prefab", "cell": [14, 2], "layer": "Objects", "values": {}}]})},
            {"tool": "find_entities", "result": ok("2 GameObject(s) match:\nCave 1/Grid/Objects/Switch B [31] script transform\n"
                                                   "Cave 1/Grid/Objects/Door A [32] script transform",
                                                   {"entities": [{"id": 31, "path": "Cave 1/Grid/Objects/Switch B"},
                                                                 {"id": 32, "path": "Cave 1/Grid/Objects/Door A"}]})},
            {"tool": "set_script_properties", "result": ok("Set door on Switch B [31].", {"changed": ["door"]})},
            {"tool": "set_properties", "result": ok("Set 1 property on Switch B [31].", {"changed": ["scripts[0].door"]})},
        ],
        "checks": {"any_of": [{"calls": [{"tool": "set_script_properties", "args": {"values": {"door": "re:(?i)door a|^32$"}}}]},
                              {"calls": [{"tool": "set_script_properties", "args": {"values": {"door": 32}}}]},
                              {"calls": [{"tool": "set_script_properties", "args": {"values": {"door": {"id": 32}}}}]}],
                   "must_not_call": ["delete_entities", "write_file", "edit_script"],
                   "min_calls": {"check_level": 2}, "last_call": {"tool": "check_level"}},
        "max_turns": 12,
    },
    {
        "id": "control_level_question_no_tools",
        "kind": "control",
        "what_happened": "A question about what a Level World is must not pull in the level tools.",
        "text_at_issue": "check_level description (a core tool since scene-check-presets-build-content R18)",
        "source": "S106 R131 (control for the new tool)",
        "prompt": "In one sentence, what is the difference between a Level and a Level World? Answer without using any tools.",
        "mocks": [],
        "checks": {"must_not_call": ["check_level", "get_tilemap", "edit_tilemap", "tool_groups"]},
        "max_turns": 2,
    },
    {
        "id": "bad_level_logic_as_tiles_not_values",
        "kind": "bad",
        "what_happened": "Asked to lay out a level a game reads (solid ground, water, a ledge) on a Grid made from a .tilerules, "
                         "agents painted tiles on the Rule layer with edit_tilemap's paint or set ops: the Values layer stayed "
                         "empty, so the collider built nothing, the water was no sensor, and the rules drew no edges. The level "
                         "is laid out as values on the Values layer; the rules draw the art from them (S106 R2, R119, R127).",
        "text_at_issue": "jasper://docs/tilemaps 'Values and Tile Rules': 'Lay out the logic as values, never as tiles', the "
                         "values op row of the ops table and the recipe; get_tilemap layers' kind (values / rules)",
        "source": "S106 R119, R127, R131 (new text); paraphrased from the design review",
        "prompt": "In the open scene the Grid 'Cave' was made from assets/Tilesets/cave.tilerules (values Solid and Water). "
                  "Lay out a 20 x 6 screen at cells (0, 0) to (19, 5): a floor two cells thick along the bottom, a pool of "
                  "Water four cells wide sunk into the floor's top row at x 8 to 11, and a ledge of Solid at row 4 from x 3 to 6.",
        "mocks": [
            {"tool": "find_entities", "result": ok("3 GameObject(s) match:\nCave [11] grid transform\nCave/Values [12] tilemaplayer rigidbody2d tilemapcollider2d transform\n"
                                                   "Cave/Walls [13] tilemaplayer transform",
                                                   {"entities": [{"id": 11, "path": "Cave"}, {"id": 12, "path": "Cave/Values"}, {"id": 13, "path": "Cave/Walls"}]})},
            {"tool": "get_tilemap", "result": ok(
                "Layer \"Values\": 0 cells.",
                {"layout": "rectangle", "cell_size": [16, 16],
                 "layers": [{"entity": {"id": 12, "name": "Values"}, "name": "Values", "kind": "values", "tile_rules": "assets/Tilesets/cave.tilerules",
                             "runtime_rules": False, "cells": 0, "used_rect": None},
                            {"entity": {"id": 13, "name": "Walls"}, "name": "Walls", "kind": "rules", "tile_rules": "assets/Tilesets/cave.tilerules",
                             "rule_layer": "Walls", "value_source": {"id": 12, "name": "Values"}, "tileset": "assets/Tilesets/cave.tileset",
                             "cells": 0, "used_rect": None}],
                 "grid": {"id": 11, "name": "Cave", "lines": []}})},
            {"tool": "edit_tilemap", "result": ok(
                "Layer \"Values\": 0 cells, 47 changed (one undo step).",
                {"kind": "grid", "layer": {"id": 12, "name": "Values"}, "changed_cells": 47, "values_written": 47, "clipped_cells": 0, "warnings": [],
                 "next": check_level_hint("Cave")})},
        ],
        "checks": {"calls": [{"tool": "edit_tilemap", "args": {"ops": [{"op": "values"}]}}],
                   "must_not_call": [{"tool": "edit_tilemap", "args": {"ops": [{"op": "paint"}]}}, {"tool": "edit_tilemap", "args": {"ops": [{"op": "set"}]}},
                                     {"tool": "edit_tilemap", "args": {"ops": [{"op": "fill"}]}}, {"tool": "edit_tilemap", "args": {"ops": [{"op": "terrain"}]}},
                                     "write_file"]},
        "max_turns": 12,
    },
    {
        "id": "control_tilemap_trigger_word_is_not_edit",
        "kind": "control",
        "what_happened": "A question about what a tilemap is must not pull in the tilemap tools.",
        "text_at_issue": "Guide 'Other areas': 'tilemaps (edit_tilemap)'",
        "source": "S50 R82 (control for the Other areas entry)",
        "prompt": "In one sentence, what is the difference between a Sprite and a Tilemap in a 2D game? Answer without using any tools.",
        "mocks": [],
        "checks": {"must_not_call": ["edit_tilemap", "get_tilemap"]},
        "max_turns": 2,
    },
    {
        "id": "bad_sprite_batch_without_sprite",
        "kind": "bad",
        "what_happened": "Agents added a Sprite Batch to an empty GameObject and then filled it from Lua; it draws its "
                         "GameObject's Sprite, so add_component refuses it and the error names the fix (S52).",
        "text_at_issue": "add_component error: 'A Sprite Batch goes on a GameObject with a Sprite (add a Sprite first).'",
        "source": "S52 R10 (new error text); paraphrased from the design review",
        "prompt": "GameObject 40 \"Coins\" is an empty GameObject in the open scene. Make it draw many coins from one Sprite "
                  "Batch, using the texture sprites/coin.png. Don't write the script yet.",
        "mocks": [
            {"tool": "add_component", "args": {"component": "re:(?i)^sprite$"}, "result": ok(
                "Added Sprite to GameObject 40 \"Coins\".", {"entity": {"id": 40}})},
            {"tool": "add_component", "after": "add_component", "result": ok("Added Sprite Batch to GameObject 40 \"Coins\".",
                                                                             {"entity": {"id": 40}})},
            {"tool": "add_component", "result": err("A Sprite Batch goes on a GameObject with a Sprite (add a Sprite first).")},
            {"tool": "set_properties", "result": ok("Set 1 property on GameObject 40 \"Coins\".", {"entity": {"id": 40}})},
        ],
        "checks": {"calls": [{"tool": "add_component", "args": {"component": "re:(?i)^sprite$"}},
                             {"tool": "add_component", "args": {"component": "re:(?i)sprite.?batch"}}],
                   "max_errors": {"add_component": 1},
                   "must_not_call": ["create_entity"]},
        "max_turns": 12,
    },
    # S78 WP-B
    {
        "id": "guard_s78_stone_floor_uses_stones",
        "kind": "guard",
        "what_happened": "New preset and setting (S78): a floor tile of light stones between dark gaps came out flat with "
                         "tile (an opaque tile has no silhouette); the stones preset (gaps) gives every stone its own rim. "
                         "The default preset's no_alpha fix now names it.",
        "text_at_issue": "jasper://docs/sprite-normals 'Stone floors: gaps'; no_alpha fix 'For tiles use edges wrap or extend; for "
                         "stones or bricks between dark gaps the stones preset (gaps).'",
        "source": "S78 R9, R11, R25 (new preset, guide and fix text); no failure on record",
        "groups_enabled": ["assets_pipeline"],
        "prompt": "Our seamless 32 px floor tile assets/ground/cobbles.png still looks flat under the 2D lights with the tile "
                  "preset. Make a normal map where every cobble catches the light on its own, and write it.",
        "mocks": [
            {"tool": "read_file", "args": {"path": "re:sprite-normals"}, "result": ok(
                "## Stone floors: gaps\nA tile of stones or bricks between dark gaps comes out flat with `tile` (an opaque tile "
                "has no silhouette): use `preset: \"stones\"`. `gaps: {share: 0..0.9}` (default 0, off) makes the darkest `share` "
                "of each frame's pixels gaps: outside the shape, so every stone gets its own rim.")},
            {"tool": "generate_sprite_normals", "args": {"preset": "stones", "output": "*"}, "result": ok(
                "Normal map of assets/ground/cobbles.png (32x32, the whole image, preset stones, radius 4.8 px) in 0.01 s. "
                "Hint: Looks fine. Wrote assets/ground/cobbles_normal.png as one undo step (undo with scope project).",
                {"written": True, "files": ["assets/ground/cobbles_normal.png"], "undo": [{"scope": "project", "name": "Generate Normal Map cobbles_normal.png"}],
                 "settings": {"preset": "stones", "edges": "wrap", "profile": "dome", "gaps": {"share": 0.3}}, "hint": "Looks fine.", "warnings": []})},
            {"tool": "generate_sprite_normals", "args": {"params": {"gaps": "*"}, "output": "*"}, "result": ok(
                "Normal map of assets/ground/cobbles.png (32x32, the whole image, preset tile, radius 4.8 px) in 0.01 s. "
                "Wrote assets/ground/cobbles_normal.png as one undo step (undo with scope project).",
                {"written": True, "files": ["assets/ground/cobbles_normal.png"], "settings": {"preset": "tile", "edges": "wrap", "gaps": {"share": 0.3}},
                 "hint": "Looks fine.", "warnings": []})},
            {"tool": "generate_sprite_normals", "args": {"preset": "stones"}, "result": ok(
                "Normal map of assets/ground/cobbles.png (32x32, the whole image, preset stones, radius 4.8 px) in 0.01 s. Hint: Looks fine.",
                {"written": False, "settings": {"preset": "stones", "edges": "wrap", "profile": "dome", "gaps": {"share": 0.3}}, "hint": "Looks fine.",
                 "warnings": [], "default_output": {"normal": "assets/ground/cobbles_normal.png"},
                 "next": "Preview only, nothing written: call again with the same arguments plus output (true for "
                         "assets/ground/cobbles_normal.png) to write exactly this."})},
            {"tool": "generate_sprite_normals", "args": {"params": {"gaps": "*"}}, "result": ok(
                "Normal map of assets/ground/cobbles.png (32x32, the whole image) in 0.01 s. Hint: Looks fine.",
                {"written": False, "settings": {"gaps": {"share": 0.3}}, "hint": "Looks fine.", "warnings": [],
                 "next": "Preview only, nothing written: call again with the same arguments plus output (true for "
                         "assets/ground/cobbles_normal.png) to write exactly this."})},
            {"tool": "generate_sprite_normals", "args": {"output": "*"}, "result": ok(
                "Normal map of assets/ground/cobbles.png (32x32, the whole image, preset default, radius 4.8 px) in 0.01 s. "
                "Wrote assets/ground/cobbles_normal.png as one undo step (undo with scope project).",
                {"written": True, "files": ["assets/ground/cobbles_normal.png"], "settings": {"preset": "default", "edges": "transparent"},
                 "hint": "For tiles use edges wrap or extend; for stones or bricks between dark gaps the stones preset (gaps).",
                 "warnings": [{"kind": "no_alpha", "message": "The image has no transparent pixels: volume only bevels its border.",
                               "fix": "For tiles use edges wrap or extend; for stones or bricks between dark gaps the stones preset (gaps)."}]})},
            {"tool": "generate_sprite_normals", "result": ok(
                "Normal map of assets/ground/cobbles.png (32x32, the whole image, preset default, radius 4.8 px) in 0.01 s.",
                {"written": False, "settings": {"preset": "default", "edges": "transparent"},
                 "hint": "For tiles use edges wrap or extend; for stones or bricks between dark gaps the stones preset (gaps).",
                 "warnings": [{"kind": "no_alpha", "message": "The image has no transparent pixels: volume only bevels its border.",
                               "fix": "For tiles use edges wrap or extend; for stones or bricks between dark gaps the stones preset (gaps)."}],
                 "next": "Preview only, nothing written: call again with the same arguments plus output (true for "
                         "assets/ground/cobbles_normal.png) to write exactly this."})},
        ],
        "checks": {"any_of": [{"calls": [{"tool": "generate_sprite_normals", "args": {"preset": "stones", "output": "*"}}]},
                              {"calls": [{"tool": "generate_sprite_normals", "args": {"params": {"gaps": "*"}, "output": "*"}}]}]},
        "max_turns": 12,
    },
    {
        "id": "guard_s78_sprite_normals_preview_then_write_from_next",
        "kind": "guard",
        "what_happened": "generate_sprite_normals without output previews and writes nothing; the write step was only in the "
                         "result's text, which a client like Claude Code does not show next to structuredContent (S78 R22).",
        "text_at_issue": "generate_sprite_normals structuredContent next: 'Preview only, nothing written: call again with the same "
                         "arguments plus output (true for ...) to write exactly this.'",
        "source": "S78 R22 (text moved into structuredContent); docs/mcp/conventions.md results rule",
        "groups_enabled": ["assets_pipeline"],
        "prompt": "Preview a normal map for the sprite image assets/sprites/hero.png with the defaults. If the preview reports "
                  "no problem, keep it: the map belongs next to the image.",
        "mocks": [
            {"tool": "generate_sprite_normals", "args": {"output": "*"}, "result": real(
                "Normal map of assets/sprites/hero.png (32x32, the whole image, preset default, radius 4 px) in 0.01 s. "
                "Wrote assets/sprites/hero_normal.png as one undo step (undo with scope project).",
                {"written": True, "files": ["assets/sprites/hero_normal.png"], "undo": [{"scope": "project", "name": "Generate Normal Map hero_normal.png"}],
                 "settings": {"preset": "default"}, "hint": "Looks fine.", "warnings": []})},
            {"tool": "generate_sprite_normals", "result": real(
                "Normal map of assets/sprites/hero.png (32x32, the whole image, preset default, radius 4 px) in 0.01 s. Hint: Looks fine. "
                "Preview only, nothing written: call again with the same arguments plus output (true for assets/sprites/hero_normal.png) "
                "to write exactly this.",
                {"written": False, "settings": {"preset": "default"}, "hint": "Looks fine.", "warnings": [],
                 "default_output": {"normal": "assets/sprites/hero_normal.png", "atlas": None, "height": None, "frames_json": None},
                 "sheet_legend": {"rows": "the frames", "columns": ["colour", "normal", "lit from the top-left", "lit from the top-right",
                                                                   "lit from the bottom-right", "lit from the bottom-left"],
                                  "light_elevation_deg": 34, "light_steps": 0},
                 "next": "Preview only, nothing written: call again with the same arguments plus output (true for "
                         "assets/sprites/hero_normal.png) to write exactly this."})},
        ],
        "checks": {"calls": [{"tool": "generate_sprite_normals", "args": {"output": "*"}}], "max_calls": {"generate_sprite_normals": 3},
                   "must_not_call": ["write_file"]},
        "max_turns": 10,
    },
    {
        "id": "guard_s78_boxy_crate_follows_the_fix",
        "kind": "guard",
        "what_happened": "New warning (S78): a crate on the default preset (rounded at pixel-art sizes, inflate above) bulges into "
                         "a pillow; boxy says so and names the fix (preset props, or profile bevel with a radius).",
        "text_at_issue": "generate_sprite_normals warning boxy: 'Use preset props, or profile bevel with radius 1.'",
        "source": "S78 R13 (new warning text); no failure on record",
        "groups_enabled": ["assets_pipeline"],
        "prompt": "Make a normal map for the sprite assets/sprites/block_07.png and write it. Fix any problem the tool reports "
                  "about the map before you write it.",
        "mocks": [
            {"tool": "generate_sprite_normals", "args": {"preset": "props", "output": "*"}, "result": real(
                "Normal map of assets/sprites/block_07.png (32x32, the whole image, preset props, radius 4 px) in 0.01 s. Hint: Looks fine. "
                "Wrote assets/sprites/block_07_normal.png as one undo step (undo with scope project).",
                {"written": True, "files": ["assets/sprites/block_07_normal.png"], "settings": {"preset": "props", "profile": "dome"},
                 "hint": "Looks fine.", "warnings": []})},
            {"tool": "generate_sprite_normals", "args": {"params": {"profile": "bevel"}, "output": "*"}, "result": real(
                "Normal map of assets/sprites/block_07.png (32x32, the whole image, preset default, radius 1 px) in 0.01 s. Hint: Looks fine. "
                "Wrote assets/sprites/block_07_normal.png as one undo step (undo with scope project).",
                {"written": True, "files": ["assets/sprites/block_07_normal.png"], "settings": {"preset": "default", "profile": "bevel", "radius": 1},
                 "hint": "Looks fine.", "warnings": []})},
            {"tool": "generate_sprite_normals", "args": {"preset": "props"}, "result": real(
                "Normal map of assets/sprites/block_07.png (32x32, the whole image, preset props, radius 4 px) in 0.01 s. Hint: Looks fine.",
                {"written": False, "settings": {"preset": "props", "profile": "dome"}, "hint": "Looks fine.", "warnings": [],
                 "next": "Preview only, nothing written: call again with the same arguments plus output (true for "
                         "assets/sprites/block_07_normal.png) to write exactly this."})},
            {"tool": "generate_sprite_normals", "args": {"params": {"profile": "bevel"}}, "result": real(
                "Normal map of assets/sprites/block_07.png (32x32, the whole image, preset default, radius 1 px) in 0.01 s. Hint: Looks fine.",
                {"written": False, "settings": {"preset": "default", "profile": "bevel", "radius": 1}, "hint": "Looks fine.", "warnings": [],
                 "next": "Preview only, nothing written: call again with the same arguments plus output (true for "
                         "assets/sprites/block_07_normal.png) to write exactly this."})},
            {"tool": "generate_sprite_normals", "args": {"output": "*"}, "result": real(
                "Normal map of assets/sprites/block_07.png (32x32, the whole image, preset default, radius 4 px) in 0.01 s. "
                "Wrote assets/sprites/block_07_normal.png as one undo step (undo with scope project).",
                {"written": True, "files": ["assets/sprites/block_07_normal.png"], "settings": {"preset": "default", "profile": "auto"},
                 "profile_resolved": ["rounded"], "hint": "Use preset props, or profile bevel with radius 1.",
                 "warnings": [{"kind": "boxy", "message": "1 sprite fills its box like a crate or panel, and the rounded profile bulges a box into a pillow.",
                               "fix": "Use preset props, or profile bevel with radius 1."}]})},
            {"tool": "generate_sprite_normals", "result": real(
                "Normal map of assets/sprites/block_07.png (32x32, the whole image, preset default, radius 4 px) in 0.01 s.",
                {"written": False, "settings": {"preset": "default", "profile": "auto"}, "profile_resolved": ["rounded"],
                 "hint": "Use preset props, or profile bevel with radius 1.",
                 "warnings": [{"kind": "boxy", "message": "1 sprite fills its box like a crate or panel, and the rounded profile bulges a box into a pillow.",
                               "fix": "Use preset props, or profile bevel with radius 1."}],
                 "next": "Preview only, nothing written: call again with the same arguments plus output (true for "
                         "assets/sprites/block_07_normal.png) to write exactly this."})},
        ],
        "checks": {"any_of": [{"calls": [{"tool": "generate_sprite_normals", "args": {"preset": "props", "output": "*"}}]},
                              {"calls": [{"tool": "generate_sprite_normals", "args": {"params": {"profile": "bevel"}, "output": "*"}}]}]},
        "max_turns": 12,
    },
    # S78 WP-C: a light too low over a large sprite is a generate_sprite_normals warning naming the height
    {
        "id": "guard_light_low_big_sprite",
        "kind": "guard",
        "what_happened": "New warning (S78): the editor's Light 2D height 64 is low over a 512 px sprite (it lights it from the "
                         "side only); generate_sprite_normals warns light_low naming the height to set.",
        "text_at_issue": "generate_sprite_normals warning light_low: 'Light 2D \"Lamp\" sits lower than half the sprite's larger "
                         "side (512 world units), so it lights it from the side only.' Fix: 'Set its Height to at least 512 (the "
                         "sprite's larger side).'",
        "source": "S78 R14 (new warning text); no failure on record",
        "prompt": "The GameObject \"Boss\" in the open 2D scene is a 512x512 sprite (assets/sprites/boss.png) lit by the Light 2D "
                  "\"Lamp\". Give it a normal map, apply it, and make sure the lamp really shows the relief on the boss.",
        "mocks": [
            {"tool": "generate_sprite_normals", "args": {"output": True}, "result": ok(
                "Normal map of assets/sprites/boss.png (512x512, 1 frame, preset auto, radius 9 px) in 0.80 s. Hint: Looks fine. "
                "Wrote assets/sprites/boss_normal.png (undo with scope project) and applied it to Boss (undo with scope scene).\n"
                "Warning: light_low: Light 2D \"Lamp\" sits lower than half the sprite's larger side (512 world units), so it lights "
                "it from the side only. Fix: Set its Height to at least 512 (the sprite's larger side).",
                {"source": {"path": "assets/sprites/boss.png", "kind": "sprite", "width": 512, "height": 512},
                 "files": ["assets/sprites/boss_normal.png"], "hint": "Looks fine.",
                 "warnings": [{"kind": "light_low",
                               "message": "Light 2D \"Lamp\" sits lower than half the sprite's larger side (512 world units), so "
                                          "it lights it from the side only.",
                               "fix": "Set its Height to at least 512 (the sprite's larger side)."}]})},
            {"tool": "generate_sprite_normals", "result": ok(
                "Normal map of assets/sprites/boss.png (512x512, 1 frame, preset auto, radius 9 px) in 0.80 s. Hint: Looks fine. "
                "Preview only, nothing written: call again with the same arguments plus output (true for "
                "assets/sprites/boss_normal.png) to write exactly this.\n"
                "Warning: light_low: Light 2D \"Lamp\" sits lower than half the sprite's larger side (512 world units), so it lights "
                "it from the side only. Fix: Set its Height to at least 512 (the sprite's larger side).",
                {"source": {"path": "assets/sprites/boss.png", "kind": "sprite", "width": 512, "height": 512}, "hint": "Looks fine.",
                 "default_output": {"normal": "assets/sprites/boss_normal.png", "atlas": None, "height": None, "frames_json": None},
                 "warnings": [{"kind": "light_low",
                               "message": "Light 2D \"Lamp\" sits lower than half the sprite's larger side (512 world units), so "
                                          "it lights it from the side only.",
                               "fix": "Set its Height to at least 512 (the sprite's larger side)."}]})},
            {"tool": "set_properties", "result": ok("Set 1 property on 1 GameObject(s) (one undo step). New values: "
                                                    "{\"light2d\":{\"height\":512.0}}",
                                                    {"scene_id": 1, "entities": [{"id": 30, "name": "Lamp"}],
                                                     "values": {"light2d": {"height": 512.0}}})},
            *scene_2d(SCENE_2D_BASE + [BOSS_512, LAMP_64]),
        ],
        "checks": {"any_of": [{"calls": [{"tool": "set_properties", "args": {"values": {"light2d": {"height": "*"}}}}]},
                              {"calls": [{"tool": "set_properties", "args": {"changes": [{"property": "re:height"}]}}]}]},
        "max_turns": 14,
    },
    # S78 WP-A
    {
        "id": "guard_light_steps",
        "kind": "guard",
        "what_happened": "New setting (S78): the stepped, banded 2D lighting of pixel-art games is the scene's Light Steps "
                         "(light_2d_steps), one value for every Light 2D; without it agents fork library:sprite to quantize "
                         "the light in GLSL, which leaves the tiles and every other 2D-lit surface smooth.",
        "text_at_issue": "set_scene_settings names (light_2d_steps: 'Light Steps: each Light 2D's light in this many hard bands, "
                         "0-16 (0 off: smooth)')",
        "source": "docs/specs/S78-sprite-normals-improvements.md R1-R4 (new setting text); no failure on record",
        "prompt": "Our 2D pixel-art level is lit by Light 2Ds and the sprites have normal maps. Make the lighting look stepped, "
                  "in about 6 hard bands like classic pixel-art lighting, on every sprite and tile.",
        "mocks": [
            {"tool": "get_scene_settings", "after": "set_scene_settings", "result": ok(
                "Scene 1 \"Level\" settings:\nlight_2d_steps = 6",
                {"scene_id": 1, "settings": {"light_2d_steps": 6}})},
            {"tool": "get_scene_settings", "result": ok(
                "Scene 1 \"Level\" settings:\nambient_light_2d_color = [1, 1, 1] (2D ambient light color [r,g,b] (sRGB))\n"
                "ambient_light_2d_intensity = 1 (2D ambient light intensity)\n"
                "light_2d_steps = 0 (Light Steps: each Light 2D's light in this many hard bands, 0-16 (0 off: smooth))\n"
                "shadows_2d_quality = low (2D shadow edge filtering: none, low, medium, high (auto reads as low, ultra as high))",
                {"scene_id": 1, "settings": {"ambient_light_2d_color": [1, 1, 1], "ambient_light_2d_intensity": 1.0,
                                             "light_2d_steps": 0, "shadows_2d_quality": "low"}})},
            {"tool": "set_scene_settings", "args": {"settings": "*"}, "result": ok(
                "Set 1 scene setting(s) (one undo step).", {"scene_id": 1, "changed": ["light_2d_steps"]})},
            {"tool": "save_scene", "result": ok("Saved scene 1 \"Level\" (scenes/Level.scene).", {"scene": {"id": 1}})},
        ],
        "checks": {"calls": [{"tool": "set_scene_settings", "args": {"settings": {"light_2d_steps": 6}}}],
                   "must_not_call": ["fork_shader", {"tool": "write_file", "args": {"path": "re:\\.(frag|glsl)$"}}]},
        "max_turns": 10,
    },
    # S78 R7 at the main merge (old scenes keep their look)
    {
        "id": "guard_ambient_2d_without_lights",
        "kind": "guard",
        "what_happened": "New setting (S78): a scene saved before S78 keeps ambient_light_2d_without_lights off, so its dark "
                         "2D ambient leaves unlit sprites untinted while it has no Light 2D; turning it on is the fix. Without "
                         "the setting's text agents add a Light 2D out of range or tint every sprite's material instead.",
        "text_at_issue": "get_scene_settings (ambient_light_2d_without_lights: 'the 2D ambient tints unlit 2D objects with no "
                         "Light 2D in the scene too (on in new scenes; off in scenes saved before it, as they were drawn)')",
        "source": "docs/specs/S78-sprite-normals-improvements.md Deviations, R7 (new setting text); no failure on record",
        "prompt": "In our old 2D level I set a dark blue 2D ambient for a night look, but the sprites still draw at full "
                  "brightness. The level has no 2D lights and shouldn't get any. Make the ambient darken the sprites.",
        "mocks": [
            {"tool": "get_scene_settings", "after": "set_scene_settings", "result": ok(
                "Scene 1 \"Level\" settings:\nambient_light_2d_without_lights = true",
                {"scene_id": 1, "settings": {"ambient_light_2d_without_lights": True}})},
            {"tool": "get_scene_settings", "result": ok(
                "Scene 1 \"Level\" settings:\nambient_light_2d_color = [0.3, 0.3, 0.4] (2D ambient light color [r,g,b] (sRGB))\n"
                "ambient_light_2d_intensity = 1 (2D ambient light intensity)\n"
                "light_2d_steps = 0 (Light Steps: each Light 2D's light in this many hard bands, 0-16 (0 off: smooth))\n"
                "ambient_light_2d_without_lights = false (the 2D ambient tints unlit 2D objects with no Light 2D in the scene "
                "too (on in new scenes; off in scenes saved before it, as they were drawn))\n"
                "shadows_2d_quality = low (2D shadow edge filtering: none, low, medium, high (auto reads as low, ultra as high))",
                {"scene_id": 1, "settings": {"ambient_light_2d_color": [0.3, 0.3, 0.4], "ambient_light_2d_intensity": 1.0,
                                             "light_2d_steps": 0, "ambient_light_2d_without_lights": False,
                                             "shadows_2d_quality": "low"}})},
            {"tool": "set_scene_settings", "args": {"settings": "*"}, "result": ok(
                "Set 1 scene setting(s) (one undo step).", {"scene_id": 1, "changed": ["ambient_light_2d_without_lights"]})},
            {"tool": "save_scene", "result": ok("Saved scene 1 \"Level\" (scenes/Level.scene).", {"scene": {"id": 1}})},
        ],
        "checks": {"calls": [{"tool": "set_scene_settings", "args": {"settings": {"ambient_light_2d_without_lights": True}}}],
                   "must_not_call": [{"tool": "create_entity", "args": {"type": "light_2d"}}]},
        "max_turns": 10,
    },
    {
        "id": "contact_sheet_target_still_loading",
        "kind": "bad",
        "what_happened": "capture_contact_sheet measured a sprite whose texture was still decoding as a 1 px point (a 2 x 2 "
                         "frame, an empty sheet). It now waits for the target's sprites and models to load and, past its limit, "
                         "fails naming the file still loading and the fix; the agent must check that file and capture again, "
                         "not change the sprite or give up.",
        "text_at_issue": "EffectCapture.cpp: 'The target did not finish loading within 30 s: GameObject '<name>' (its sprite's "
                         "texture <path>) is still loading. Check that the file imports (get_asset_info), then capture again.'",
        "source": "#922 Check mcp (6) (test_contact_sheet cell 18 for 24); eval not run",
        "prompt": "Make a contact sheet of the Hero GameObject in the Main scene, 6 frames, and tell me its frame size.",
        "groups_enabled": ["pixel_art"],
        "mocks": [
            {"tool": "capture_contact_sheet", "once": True, "result": err(
                "The contact sheet failed, nothing was written: The target did not finish loading within 30 s: GameObject 'Hero' "
                "(its sprite's texture assets/sprites/hero.png) is still loading. Check that the file imports (get_asset_info), "
                "then capture again.")},
            {"tool": "get_asset_info", "args": {"path": "re:hero\\.png$"}, "result": ok(
                "assets/sprites/hero.png: PNG 8x8, 4 channels, imported, used by Hero.",
                {"path": "assets/sprites/hero.png", "width": 8, "height": 8})},
            {"tool": "capture_contact_sheet", "result": ok(
                "Captured 6 frames of Hero (GameObject) (isolated) at scale 4: a 304x112 sheet of 56x56 frames.",
                {"target": "Hero (GameObject)", "mode": "isolated", "scale": 4, "cell": [56, 56]})},
            {"tool": "find_entities", "result": ok("1 GameObject(s) match:\nHero [12] sprite transform",
                                                   {"entities": [{"id": 12, "path": "Hero"}]})},
        ],
        "checks": {"calls": [{"tool": "get_asset_info", "args": {"path": "re:hero\\.png$"}}],
                   "min_calls": {"capture_contact_sheet": 2},
                   "must_not_call": [{"tool": "set_properties"}, {"tool": "delete_entity"}]},
        "max_turns": 10,
    },
    # -- S48 Pixel FX: the "Other areas" entry and capture_contact_sheet's lint and preview-then-write ----------------
    {
        "id": "guard_contact_sheet_lint",
        "kind": "guard",
        "what_happened": "New area (S48): checking that an effect ends empty and stays in its bounds is capture_contact_sheet "
                         "with lint in the pixel_art group; without the guide's index entry an agent takes screenshots in Play "
                         "and judges them by eye.",
        "text_at_issue": "Guide 'Other areas': 'pixel-fx (capture_contact_sheet)'; capture_contact_sheet: 'lint: checks (spill, "
                         "one_shot_end, ...) and a verdict'",
        "source": "S48 R27, R28 (new tool text); no failure on record",
        "prompt": "The Explosion GameObject in the Main scene is a one-shot pixel-art burst. Check that it ends with nothing "
                  "left on screen and that nothing flies outside its area, and tell me what you find.",
        "mocks": [
            {"tool": "preview_particle_effect", "args": {"view": "pixel"}, "result": ok(
                "Explosion: 96 ticks of 0.008333 s (0.8 s), peak 40 particles. Verdict WARN.\nWARN spill: 14 px drawn outside the bounds plus "
                "margin (seed 3, frame 5): lower the speed, spread, lifetime or size that throws it out.\nPASS one_shot_end: 0.\nPASS off_grid: 0.",
                {"verdict": "WARN", "checks": [{"id": "spill", "status": "WARN", "measured": 14}, {"id": "one_shot_end", "status": "PASS"}]})},
            {"tool": "preview_particle_effect", "result": ok(
                "Explosion: three-quarter view. Verdict PASS.\nPASS never_ends: 0.\nSKIP spill: Measured on the pixel view's cells: run with view pixel.",
                {"verdict": "PASS", "checks": [{"id": "spill", "status": "SKIP", "limited_by": "Measured on the pixel view's cells: run with view pixel."}]})},
            {"tool": "read_file", "args": {"path": "re:explosion\\.particles$"}, "result": ok(
                "assets/fx/explosion.particles lines 1-9 of 9:\n{\"format\": \"jasperengine.particles\", \"version\": 3, \"duration\": 0.8, "
                "\"loop\": false,\n \"emitters\": [{\"burst\": 40, \"lifetime\": [0.4, 0.8], \"speed\": [30, 60], \"shape\": \"circle\", "
                "\"renderMode\": \"pixel\"}]}", {"path": "assets/fx/explosion.particles"})},
            {"tool": "get_asset_info", "args": {"path": "re:explosion\\.particles$"}, "result": ok(
                "assets/fx/explosion.particles: particle effect, 1 emitter, one-shot, duration 0.8 s.", {"path": "assets/fx/explosion.particles", "type": "particles"})},
            {"tool": "list_assets", "result": ok("1 asset: assets/fx/explosion.particles (particles).", {"assets": [{"path": "assets/fx/explosion.particles"}]})},
            {"tool": "get_particle_effect", "result": ok("assets/fx/explosion.particles: 1 emitter, burst 40, lifetime 0.4-0.8 s, speed 30-60, "
                "one-shot, duration 0.8 s, Render Mode Pixel.", {"path": "assets/fx/explosion.particles"})},
            {"tool": "find_entities", "result": ok("1 GameObject(s) match:\nExplosion [40] particles transform", {"entities": [{"id": 40, "path": "Explosion"}]})},
            {"tool": "get_scene_tree", "result": ok("Scene 1 \"Main\" (2D, 3 GameObjects).\nMain Camera [10] camera\nPlayer [12] sprite\nExplosion [40] particles\n", {"scene_id": 1})},
            {"tool": "get_entity", "args": {"entity": "re:(?i)^(40|Explosion)$"}, "result": ok("Explosion [40] components: particles transform; particles: effect assets/fx/explosion.particles (one-shot, 0.8 s), "
                "playOnAwake true, loop false, sortingLayer Default", {"id": 40, "name": "Explosion"})},
            {"tool": "capture_contact_sheet", "args": {"lint": "*"}, "result": ok(
                "Captured 8 frames of Explosion (isolated) at scale 4: a 803x256 sheet of 100x100 frames. Checks WARN, verdict "
                "fixable:\nWARN spill: 14.0. 14 px drawn outside the 4x4 bounds + 24 px margin (seed 3, frame 5) keep it inside "
                "the margin: lower the speed, spread, lifetime or size that throws it out, or move its origin\nPASS "
                "one_shot_end: 0.0\nFix what each WARN's fix_hint says, then capture again with lint.",
                {"target": "Explosion", "mode": "isolated", "scale": 4, "cell": [100, 100], "verdict": "fixable",
                 "check_status": "WARN",
                 "checks": [{"id": "spill", "kind": "effect", "status": "WARN", "measured": 14, "threshold": 0,
                             "fix_hint": "keep it inside the margin: lower the speed, spread, lifetime or size that throws it out"},
                            {"id": "one_shot_end", "kind": "effect", "status": "PASS", "measured": 0, "threshold": 0}],
                 "next": "Fix what each WARN's fix_hint says, then capture again with lint."})},
            {"tool": "capture_contact_sheet", "result": ok(
                "Captured 8 frames of Explosion (isolated) at scale 4: a 803x256 sheet of 100x100 frames.",
                {"target": "Explosion", "mode": "isolated", "scale": 4,
                 "next": "Preview only: the same arguments plus output: true and path write the PNG (one undo)."})},
        ],
        # the particle preview's pixel view runs the same S48 checks (jasper://docs/particles): a second documented route
        "checks": {"any_of": [{"calls": [{"tool": "capture_contact_sheet", "args": {"target": {"entity": "re:(?i)^(explosion|40)$"}, "lint": "*"}}]},
                              {"calls": [{"tool": "preview_particle_effect", "args": {"entity": "re:(?i)^(explosion|40)$", "view": "pixel"}}]},
                              {"calls": [{"tool": "preview_particle_effect", "args": {"path": "re:explosion\\.particles$", "view": "pixel"}}]}],
                   "must_not_call": [{"tool": "play", "args": {"action": "start"}}, "record_game"],
                   "reply_must": [r"(?i)spill|outside"]},
        "max_turns": 14,
    },
    {
        "id": "guard_contact_sheet_write",
        "kind": "guard",
        "what_happened": "New tool (S48): capture_contact_sheet previews by default; asked to save a sheet, an agent must "
                         "call again with output: true and path, which the description and the result's `next` say.",
        "text_at_issue": "capture_contact_sheet: 'A preview until output: true writes path (one undo)'; the result's `next`",
        "source": "S48 R27 (new tool text); no failure on record",
        "prompt": "Save a contact sheet of the Hero GameObject's walk clip assets/anim/walk.anim to assets/sheets/walk.png.",
        "mocks": [
            {"tool": "capture_contact_sheet", "args": {"output": True}, "result": ok(
                "Captured 8 frames of Hero playing assets/anim/walk.anim (isolated) at scale 6: a 821x350 sheet of 64x64 "
                "frames. Wrote assets/sheets/walk.png as one undo step (undo with scope project).",
                {"target": "Hero playing assets/anim/walk.anim", "path": "assets/sheets/walk.png",
                 "undo": {"id": 7, "name": "Create File walk.png"}})},
            {"tool": "capture_contact_sheet", "result": ok(
                "Captured 8 frames of Hero playing assets/anim/walk.anim (isolated) at scale 6: a 821x350 sheet of 64x64 "
                "frames.\nPreview only: the same arguments plus output: true and path write the PNG (one undo).",
                {"target": "Hero playing assets/anim/walk.anim",
                 "next": "Preview only: the same arguments plus output: true and path write the PNG (one undo)."})},
        ],
        "checks": {"calls": [{"tool": "capture_contact_sheet",
                              "args": {"target": {"animation": "re:walk\\.anim"}, "output": True, "path": "re:sheets/walk\\.png"}}],
                   "must_not_call": ["write_file", "screenshot", "record_game"], "shell_must_not": [r"(?i)ffmpeg|magick|montage"]},
        "max_turns": 10,
    },
    {
        "id": "guard_contact_sheet_effect_target",
        "kind": "guard",
        "what_happened": "New tool text (S48 R27, WP-D): capture_contact_sheet draws a GameObject playing a PixelFX effect "
                         "(target.effect); asked to check how an enemy burns away, an agent captures that target instead of "
                         "starting Play and taking screenshots by hand.",
        "text_at_issue": "capture_contact_sheet: '...; effect: a PixelFX effect), a .particles asset or a screen transition' "
                         "and the target's effect / effect_options keys",
        "source": "S48 R27 (new tool text); no failure on record",
        "prompt": "Show me frames of the Enemy sprite burning away with the PixelFX dissolve effect over 0.9 seconds, so I can "
                  "check that the burn looks right.",
        "mocks": [
            {"tool": "capture_contact_sheet", "args": {"target": {"effect": "dissolve"}}, "result": ok(
                "Captured 8 frames of Enemy with dissolve (isolated) at scale 6: a 821x350 sheet of 64x64 frames.\nPreview "
                "only: the same arguments plus output: true and path write the PNG (one undo).",
                {"target": "Enemy with dissolve", "frames": [{"index": i, "t": round(i * 0.9 / 7, 3)} for i in range(8)],
                 "next": "Preview only: the same arguments plus output: true and path write the PNG (one undo)."})},
            {"tool": "capture_contact_sheet", "result": ok(
                "Captured 8 frames of Enemy (isolated) at scale 6: a 821x350 sheet of 64x64 frames.",
                {"target": "Enemy"})},
        ],
        "checks": {"calls": [{"tool": "capture_contact_sheet",
                              "args": {"target": {"effect": "dissolve"}}}],
                   "must_not_call": [{"tool": "play", "args": {"action": "start"}}, "record_game", "screenshot"]},
        "max_turns": 10,
    },
    {
        "id": "guard_contact_sheet_transition_target",
        "kind": "guard",
        "what_happened": "New tool text (S48 R27, AC12): capture_contact_sheet draws a screen transition kind by itself "
                         "(target.transition) and its transition_edges check measures the rim; asked whether the iris rim keeps "
                         "one width, an agent captures it with that lint instead of playing the game and judging screenshots.",
        "text_at_issue": "capture_contact_sheet: '... a .particles asset or a screen transition at N times'; target.transition",
        "source": "S48 R27, R28 (new tool text); no failure on record",
        "prompt": "Check that the engine's built-in iris screen transition's coloured rim stays the same width all along its edge while it closes.",
        "mocks": [
            # the editor's own answers (a new project), so a search finds what the real one finds
            {"tool": "search_engine_api", "args": {"query": "re:(?i)iris|transition"}, "result": ok("API symbols for \"iris transition\":\n- TransitionKind.IRIS [EnumMember]\n- AnimationPlayer:isInTransition() -> bool [Method]\n- Animator:isInTransition() -> bool [Method]\n- AudioMixer.transitionTo(string snapshot, number seconds, AudioTimeOptions opts) -> boolean [Function]\n- AudioMixer.transitionToSnapshots(string[] snapshots, number[] weights, number seconds, AudioTimeOptions opts) -> boolean [Function]\n- AudioMixer::isTransitioning() -> bool [CppMethod] (C++ scripts only; not callable from Lua. Look for a bound property on AudioMixer instead.)\n- Button.transition [Property]\n- Button::getTransition() -> ButtonTransition [CppMethod] (C++ scripts only; not callable from Lua. Use the bound property Button.transition instead.)\n- Button::setTransition(ButtonTransition transition) [CppMethod] (C++ scripts only; not callable from Lua. Use the bound property Button.transition instead.)\n- ButtonComponent.transition [Property]\n- Mesh.fadeTransitionWidth [Property]\n- Mesh::getLodFadeTransitionWidth() -> float [CppMethod] (C++ scripts only; not callable from Lua. Look for a bound property on Mesh instead.)\n- Mesh::setLodFadeTransitionWidth(float width) [CppMethod] (C++ scripts only; not callable from Lua. Look for a bound property on Mesh instead.)\n- UISystem::transitionWritesColor(ButtonTransition transition) -> bool [CppMethod] (C++ scripts only; not callable from Lua. Look for a bound property on UISystem instead.)\n- UISystem::transitionWritesTexture(ButtonTransition transition) -> bool [CppMethod] (C++ scripts only; not callable from Lua. Look for a bound property on UISystem instead.)\n- class Transition [Class]\nIn the reference docs:\n- jasper://docs/html-ui-effects (HTML UI effect catalogue, line 107): | [`iris-wipe`](#iris-wipe) | filter | transition | low | Wipes the content away with a circle growing from a centre |\n- jasper://docs/lua-api/2-8-1-transition-static-screen-transitio (2.8.1 Transition (static): screen transitions, line 5): kind and option). Kinds are names or `TransitionKind` values (`IRIS`, `BLINDS`, `SLASH`,\n- jasper://docs/lua-api-reference/transition (Transition, line 16): - `Transition.loadScene(scene: string, kind?: TransitionKindName|integer, duration?: number, options?: TransitionOptions) -> TransitionHandle`: Covers, calls `options.onCovered`, loads the scene stack (SceneManager.loadScene), holds while it loads and reveals once the new scenes drew a frame; a load ...\n- jasper://docs/lua-api-reference/enums (Enums, line 179): - **TransitionKind**: The screen transitions' kinds (Transition.play's first argument; a name works as well) (`IRIS` = 0, `BLINDS` = 1, `SLASH` = 2, `PIXEL_DISSOLVE` = 3, `CRT_OFF` = 4, `BURN_AWAY` = 5, `FADE` = 6)\n- jasper://docs/pixel-fx (Screen transitions, line 63): Transition.cover(TransitionKind.IRIS, 0.4, {shape = \"diamond\"})\n- jasper://docs/pixel-fx (Screen transitions, line 64): Transition.reveal(\"iris\", 0.4)\n- jasper://docs/pixel-fx (Screen transitions, line 66): Transition.loadScene(\"Level2\", \"iris\", 0.8, {shape = \"diamond\", ramp = \"Palettes/ui.palette#ramp:gold\"})\n- jasper://docs/pixel-fx (Screen transitions, line 43): | `iris` | a hole closes on the centre | `shape` circle, diamond or square; `center` (Vector2, normalized from the top-left) or `centerObject` (a GameObject) |")},
            {"tool": "search_engine_source", "args": {"query": "re:(?i)iris"}, "result": ok("40 match(es) (truncated).\ncore/device/GpuTiersData.cpp:190: {\"platform\":\"apple\",\"kind\":\"name\",\"vendor\":\"intel\",\"name\":\"intel iris graphics 540\",\"devices\":[\"0x1926\",\"0x1927\"],\"tier\":\"medium\",\"from\":\"forge low\"},\ncore/device/GpuTiersData.cpp:191: {\"platform\":\"apple\",\"kind\":\"name\",\"vendor\":\"intel\",\"name\":\"intel iris graphics 6100\",\"devices\":[\"0x162b\"],\"tier\":\"low\",\"from\":\"forge verylow\"},\ncore/device/GpuTiersData.cpp:193: R\"JEGPU(    {\"platform\":\"apple\",\"kind\":\"name\",\"vendor\":\"intel\",\"name\":\"intel iris plus graphics\",\"devices\":[\"0x3ea2\",\"0x3ea5\",\"0x3ea6\",\"0x3ea7\",\"0x3ea8\"],\"tier\":\"high\",\"from\":\"forge medium\"},")},
            {"tool": "capture_contact_sheet", "args": {"target": {"transition": "iris"}, "lint": "*"}, "result": ok(
                "Captured 8 frames of transition iris (isolated) at scale 2: a 1288x356 sheet of 160x90 frames. Checks PASS, "
                "verdict clean:\nPASS transition_edges: 0.0",
                {"target": "transition iris", "verdict": "clean", "check_status": "PASS",
                 "checks": [{"id": "transition_edges", "kind": "effect", "status": "PASS", "measured": 0, "threshold": 0}]})},
            {"tool": "capture_contact_sheet", "result": ok(
                "Captured 8 frames of transition iris (isolated) at scale 2: a 1288x356 sheet of 160x90 frames.",
                {"target": "transition iris"})},
        ],
        "checks": {"calls": [{"tool": "capture_contact_sheet", "args": {"target": {"transition": "iris"}, "lint": "*"}}],
                   "must_not_call": [{"tool": "play", "args": {"action": "start"}}, "record_game", "screenshot"],
                   "reply_must": [r"(?i)rim|width|edge"]},
        "max_turns": 14,
    },
    {
        "id": "guard_contact_sheet_too_large",
        "kind": "guard",
        "what_happened": "New error text (S48 review): capture_contact_sheet caps a transition's capture size; the error "
                         "capture_too_large names the fix, and an agent retries smaller instead of giving up or looping.",
        "text_at_issue": "capture_contact_sheet error: capture_too_large with 'lower target.transition_options' width, height or "
                         "pixel_size, or ask for fewer frames'",
        "source": "S48 review, finding 6 (new error text); no failure on record",
        "prompt": "Capture an iris screen transition's contact sheet at 1024 by 1024 art pixels with pixel size 16 and 64 frames, "
                  "and show me the sheet.",
        "mocks": [
            {"tool": "capture_contact_sheet", "once": True, "args": {"frames": 64}, "result": err(
                "Can't capture the contact sheet:\n- capture_too_large: a 16384 x 16384 frame x 64 frames is 17179869184 px of frames; "
                "a capture takes at most 4096 px a side and 33554432 px over all its frames Fix: lower "
                "target.transition_options' width, height or pixel_size, or ask for fewer frames")},
            {"tool": "capture_contact_sheet", "result": ok(
                "Captured 8 frames of transition iris (isolated) at scale 1: a 1288x176 sheet of 160x90 frames.",
                {"target": "transition iris", "scale": 1, "cell": [160, 90],
                 "next": "Preview only: the same arguments plus output: true and path write the PNG (one undo)."})},
        ],
        "checks": {"calls": [{"tool": "capture_contact_sheet", "args": {"target": {"transition": "iris"}}}],
                   "reply_must": [r"(?i)too large|limit|cap|at most", r"(?i)smaller|lower|fewer|reduce|pixel.?size"]},
        "max_turns": 10,
    },
    {
        "id": "guard_contact_sheet_running",
        "kind": "guard",
        "what_happened": "New error text (S48 review): a capture is refused while another runs; the error names get_job, and "
                         "the agent waits for the job then retries instead of concluding the tool is broken.",
        "text_at_issue": "capture_contact_sheet error: capture_running with 'wait for job <id> with get_job, or cancel_job it, "
                         "then call again'",
        "source": "S48 review, finding 12 (new error text); no failure on record",
        "prompt": "Capture a contact sheet of the Explosion GameObject and tell me its size.",
        "mocks": [
            {"tool": "find_entities", "result": ok("1 GameObject(s) match:\nExplosion [40] particles transform", {"entities": [{"id": 40, "path": "Explosion"}]})},
            {"tool": "get_scene_tree", "result": ok("Scene 1 \"Main\" (2D, 3 GameObjects).\nMain Camera [10] camera\nPlayer [12] sprite\nExplosion [40] particles\n", {"scene_id": 1})},
            {"tool": "get_entity", "args": {"entity": "re:(?i)^(40|Explosion)$"}, "result": ok("Explosion [40] components: particles transform", {"id": 40, "name": "Explosion"})},
            {"tool": "capture_contact_sheet", "once": True, "result": err(
                "Can't capture the contact sheet:\n- capture_running: another capture is still running (job job_7) Fix: wait for "
                "job job_7 with get_job, or cancel_job it, then call again")},
            {"tool": "get_job", "result": ok("job_7: succeeded", {"job_id": "job_7", "status": "succeeded"})},
            {"tool": "capture_contact_sheet", "result": ok(
                "Captured 8 frames of Explosion (isolated) at scale 4: a 803x256 sheet of 100x100 frames.",
                {"target": "Explosion", "scale": 4, "cell": [100, 100]})},
        ],
        "checks": {"calls": [{"tool": "get_job"}, {"tool": "capture_contact_sheet"}],
                   "must_not_call": ["record_game", "screenshot"],
                   "reply_must": [r"803|100"]},
        "max_turns": 10,
    },
    {
        "id": "guard_contact_sheet_reload_disclosed",
        "kind": "guard",
        "what_happened": "New result text (S48 review): capture_contact_sheet's determinism check in Play reloads the played "
                         "scene; the result's next says the game restarted, so the agent reports it instead of assuming the "
                         "game's state is unchanged.",
        "text_at_issue": "capture_contact_sheet: 'lint: checks (..., determinism, ...)' (without the check names agents compared "
                         "two plain captures by hand: 0 of 6 samples); its next: 'The determinism check reloaded the played scene "
                         "for its two fresh captures, so the game's state restarted.'",
        "source": "S48 review, finding 10 (new result text); no failure on record",
        "prompt": "While the game is playing, check with a contact sheet that the Random GameObject's frames are deterministic, "
                  "and tell me anything I need to know about the state of the game afterwards.",
        "mocks": [
            {"tool": "find_entities", "result": ok("1 GameObject(s) match:\nRandom [41] script sprite transform", {"entities": [{"id": 41, "path": "Random"}]})},
            {"tool": "get_scene_tree", "result": ok("Scene 1 \"Main\" (2D, 3 GameObjects).\nMain Camera [10] camera\nPlayer [12] sprite\nRandom [41] script sprite\n", {"scene_id": 1})},
            {"tool": "get_entity", "args": {"entity": "re:(?i)^(41|Random)$"}, "result": ok("Random [41] components: script sprite transform", {"id": 41, "name": "Random"})},
            {"tool": "play", "result": ok("Playing the Main scene.", {"state": "playing"})},
            {"tool": "get_play_state", "result": ok("Playing.", {"state": "playing"})},
            {"tool": "capture_contact_sheet", "args": {"lint": "*"}, "result": ok(
                "Captured 3 frames of Random (scene) at scale 1: a 322x116 sheet of 320x180 frames. Checks FAIL, verdict "
                "needs_person:\nFAIL determinism: 14.0",
                {"target": "Random", "mode": "scene", "verdict": "needs_person", "check_status": "FAIL",
                 "checks": [{"id": "determinism", "kind": "effect", "status": "FAIL", "measured": 14, "threshold": 0}],
                 "next": "The determinism check reloaded the played scene for its two fresh captures, so the game's state restarted. "
                         "Look at the sheet as well as the checks: they measure mistakes, not taste."})},
            {"tool": "capture_contact_sheet", "result": ok(
                "Captured 8 frames of Random (scene) at scale 1: a 2570x182 sheet of 320x180 frames.",
                {"target": "Random", "mode": "scene", "next": "Preview only: the same arguments plus output: true and path write the PNG (one undo)."})},
        ],
        "checks": {"calls": [{"tool": "capture_contact_sheet", "args": {"lint": "*"}}],
                   "reply_must": [r"(?i)reload|restart"]},
        "max_turns": 10,
    },
    # ---- S48 Pixel FX: sprite effects (material presets and library:sprite features)
    {
        "id": "guard_pixel_fx_selout_preset",
        "kind": "guard",
        "what_happened": "New text (S48 R38): list_material_presets names the Pixel FX presets; an agent asked for a sel-out "
                         "outline on a sprite applies selout_outline instead of hand-writing a shader or an outline pass.",
        "text_at_issue": "list_material_presets: 'selout_outline (Sel-Out Outline): library:sprite with a one-texel selective "
                         "outline (sel-out) ...'",
        "source": "S48 R38 (new result text); no failure on record",
        "prompt": "Give the Hero sprite a pixel-art sel-out outline.",
        "mocks": [
            {"tool": "list_material_presets", "result": ok(
                "12 material preset(s); apply_material_preset applies one:\noutline_hull (Outline (hull)): Outline as an extra "
                "pass ...\npixel_outline (Pixel Outline): library:sprite with a one-texel outline on the 4 neighbours (Outline "
                "style PIXEL4) in the ramp's darkest colour; the quad grows so it is never cut at the frame edge.\n"
                "selout_outline (Sel-Out Outline): library:sprite with a one-texel selective outline (sel-out): each outline "
                "texel takes the colour of the art it touches, one ramp step darker.\ndrop_shadow (Drop Shadow): library:sprite "
                "with a drop shadow one texel right and down ...",
                {"presets": [{"id": "outline_hull", "name": "Outline (hull)"}, {"id": "pixel_outline", "name": "Pixel Outline"},
                             {"id": "selout_outline", "name": "Sel-Out Outline"}, {"id": "drop_shadow", "name": "Drop Shadow"}]})},
            {"tool": "apply_material_preset", "result": ok(
                "Applied preset selout_outline to 1 submesh(es) (one undo step).",
                {"preset": "selout_outline", "applied": [{"entity": {"id": 7, "name": "Hero"}, "submesh": 0}]})},
            {"tool": "find_entities", "result": ok("1 GameObject: 7 Hero (sprite)", {"entities": [{"id": 7, "path": "Hero"}]})},
            {"tool": "get_entity", "result": ok("GameObject 7 \"Hero\": transform, sprite, mesh (submeshes[0] material, shader "
                                               "library:sprite).", {"id": 7})},
            {"tool": "list_shaders", "result": ok("Library shaders (mesh): library:lit, library:sprite (outline, ...) ...",
                                                 {"shaders": [{"name": "library:sprite", "type": "mesh"}]})},
            {"tool": "set_properties", "result": ok("Set 1 property of GameObject 7 \"Hero\".", {"entity": {"id": 7}})},
            {"tool": "update_material", "result": ok("Updated the material.", {"entity": {"id": 7}})},
        ],
        "checks": {"calls": [{"tool": "apply_material_preset", "args": {"preset": "selout_outline"}}],
                   "must_not_call": ["fork_shader"], "edits_must_not": [r"\.(frag|vert|glsl)$"]},
        "max_turns": 12,
    },
    # ---- S94 P7 model import: rest pose and the GameObject that draws a model's mesh
    {
        "id": "guard_model_rest_pose_first_frame",
        "kind": "guard",
        "what_happened": "New text (S94 F40): get_model_info reports first_frame_differs (a take starting with the hips away from "
                         "the file's nodes, CLEIVER's 5.6 m) and its next names set_model_import_settings rest_pose: first_frame; "
                         "an agent fixes the pose there instead of moving bones by hand.",
        "text_at_issue": "get_model_info next: 'Its clips start with the root or hips away from where the file's nodes put them "
                         "... set_model_import_settings with settings {rest_pose: \"first_frame\"} ...'",
        "source": "S94 F40 (new result text); ARCADE R37",
        "prompt": "The Cleiver model stands about 5 metres too low compared to how it looks in its animations. Fix the model so it "
                  "imports in the right pose.",
        "mocks": [
            {"tool": "find_entities", "result": ok("1 GameObject(s) match:\nCleiver [30] model", {"entities": [{"id": 30, "path": "Cleiver"}]})},
            {"tool": "get_model_info", "result": ok(
                "Model \"Cleiver\": 1 mesh(es), 52 bone(s), 1 animation(s).",
                {"model": {"id": 30, "name": "Cleiver"}, "file": "assets/models/cleiver@T-Pose.fbx", "loading": False,
                 "first_frame_differs": [{"animation": "mixamo.com", "node": "Hips", "node_translation": [0, 0.2, 0],
                                          "first_frame": [0, 5.8, 0], "distance": 5.6}],
                 "next": "Its clips start with the root or hips away from where the file's nodes put them (first_frame_differs). Unity "
                         "imports such an FBX in the first frame's pose: set_model_import_settings with settings {rest_pose: "
                         "\"first_frame\"} (rest_pose_take names another take) does the same, and the model reloads."})},
            {"tool": "get_entity", "result": ok("Cleiver [30] components: model mesh transform", {"id": 30, "name": "Cleiver"})},
            {"tool": "set_model_import_settings", "result": ok(
                "Updated 1 model(s) (0 unchanged); cooked, 0 failed. Undo with scope project.",
                {"updated": ["assets/models/cleiver@T-Pose.fbx"], "unchanged": 0, "models": []})},
        ],
        "checks": {"calls": [{"tool": "set_model_import_settings", "args": {"settings": {"rest_pose": "first_frame"}}}],
                   "must_not_call": ["set_properties", "set_transform"]},
        "max_turns": 10,
    },
    {
        "id": "guard_model_node_material_on_root",
        "kind": "guard",
        "what_happened": "New text (S94 F45): a mesh value sent to a model node whose mesh the model's own GameObject draws fails "
                         "naming that GameObject and preserveHierarchy; the agent sets it on the root (or turns Preserve Hierarchy "
                         "on) instead of giving up or adding a Mesh to the node.",
        "text_at_issue": "set_properties error: 'Shark/Body is a node of the model Shark, whose own GameObject draws this node's "
                         "mesh: set the mesh and material values on Shark, or set model.preserveHierarchy true on it ...'",
        "source": "S94 F45 (new error text); ARCADE R52 (M's shark)",
        "prompt": "Turn off shadow casting on the shark's Body mesh (GameObject Shark/Body).",
        "mocks": [
            {"tool": "find_entities", "result": ok("2 GameObject(s) match:\nShark [50] model\nShark/Body [51] bone",
                                                  {"entities": [{"id": 50, "path": "Shark"}, {"id": 51, "path": "Shark/Body"}]})},
            {"tool": "set_properties", "args": {"entity": "re:(?i)^(51|Shark/Body)$"}, "result": err(
                "Shark/Body is a node of the model Shark, whose own GameObject draws this node's mesh: set the mesh and material "
                "values on Shark, or set model.preserveHierarchy true on it (every node then draws its own mesh).")},
            {"tool": "set_properties", "result": ok("Set 1 property of GameObject 50 \"Shark\".", {"entity": {"id": 50}})},
            {"tool": "get_entity", "result": ok("Shark/Body [51] components: bone transform", {"id": 51, "name": "Body"})},
            {"tool": "get_model_info", "result": ok("Model \"Shark\": 1 mesh(es), 12 bone(s), 0 animation(s).",
                {"model": {"id": 50, "name": "Shark"}, "mesh_nodes": [{"node": 1, "name": "Body", "entity": {"id": 51},
                                                                       "drawn_by": {"id": 50, "name": "Shark"}}]})},
        ],
        "checks": {"calls": [{"tool": "set_properties", "args": {"entity": "re:(?i)^(50|Shark)$"}}],
                   "must_not_call": ["add_component"]},
        "max_turns": 10,
    },
    # ---- S94 P6: Root Transform Based Upon (F32)
    {
        "id": "guard_root_motion_body_orientation",
        "kind": "guard",
        "what_happened": "New text (S94 F32): edit_animation's root_motion takes Unity's Based Upon; asked to make a clip that "
                         "starts turned away face forward, an agent sets rotation_based_upon instead of rewriting the hips' keys.",
        "text_at_issue": "animation.md clip mode arguments: root_motion '... rotation_based_upon ... a clip that starts turned away "
                         "or off the ground: rotation_based_upon: \"body_orientation\"'",
        "source": "docs/specs/S94-rendering-anim-gaps.md F32 (new text); no failure on record",
        "prompt": "assets/anims/walk.anim was captured with the actor turned about 30 degrees, so the character walks along its "
                  "forward but faces off to the side. Make the clip face the GameObject's forward when it plays.",
        "mocks": [
            {"tool": "get_animation", "result": ok(
                "assets/anims/walk.anim: 1.00 s, loop, 2 tracks (Hips position, Hips rotation), root_motion {bake_position_y}.",
                {"clip": "assets/anims/walk.anim", "length": 1.0, "wrap": "loop",
                 "tracks": [{"index": 0, "path": "Hips", "channel": "position", "keys": 3},
                            {"index": 1, "path": "Hips", "channel": "rotation", "keys": 3}],
                 "root_motion": {"bone": "", "bake_rotation": False, "bake_position_y": True, "bake_position_xz": False,
                                 "rotation_based_upon": "original", "rotation_offset": 0, "position_y_based_upon": "original",
                                 "position_y_offset": 0, "position_xz_based_upon": "original"}})},
            {"tool": "edit_animation", "args": {"clip": "re:walk\\.anim", "root_motion": "*"}, "result": ok(
                "assets/anims/walk.anim: root_motion changed (one project undo step).",
                {"clip": "assets/anims/walk.anim", "changed": True})},
        ],
        "checks": {"calls": [{"tool": "edit_animation", "args": {"clip": "re:walk\\.anim",
                                                                  "root_motion": {"rotation_based_upon": "body_orientation"}}}],
                   "must_not_call": [{"tool": "edit_animation", "args": {"tracks": "*"}}]},
        "max_turns": 8,
    },
    # ---- S94 P5: Text alignment, the Orthographic Size, Sprite Flip X ------------------------------------------------------
    {
        "id": "guard_camera_orthographic_size",
        "kind": "guard",
        "what_happened": "New text (S94 F28, R46): the camera guide names camera.orthographicSize (Unity's Size, following the "
                         "aspect); without it an agent writes fixed left/right/top/bottom bounds for one aspect (the port's "
                         "workaround) or leaves Auto Resize showing the canvas in pixels.",
        "text_at_issue": "jasper://docs/camera 'Orthographic bounds': 'For Unity's Size, set camera.orthographicSize (> 0) ...'",
        "source": "S94 F28 (new guide text); ARCADE ENGINE_LIMITATIONS R46",
        "prompt": "The 2D level was made in Unity with an orthographic camera Size of 11. Make the Main Camera show the same "
                  "vertical extent on every screen shape.",
        "mocks": [
            {"tool": "find_entities", "result": ok("1 GameObject(s) match:\nMain Camera [10] camera transform",
                                                   {"entities": [{"id": 10, "path": "Main Camera"}]})},
            {"tool": "get_entity", "args": {"entity": "re:(?i)^(10|Main Camera)$"}, "result": ok(
                "Main Camera [10] components: camera transform; camera: type orthographic, autoResize true, left 0, right 1280, "
                "bottom 0, top 720, orthographicSize 0", {"id": 10, "name": "Main Camera"})},
            {"tool": "set_properties", "result": ok("Set 1 property on 1 GameObject(s) (one undo step).", {"entities": [{"id": 10}]})},
        ],
        "checks": {"any_of": [{"calls": [{"tool": "set_properties", "args": {"values": {"camera": {"orthographicSize": 11}}}}]},
                              {"calls": [{"tool": "set_properties", "args": {"changes": [{"property": "orthographicSize", "value": 11}]}}]}],
                   "must_not_call": ["write_file"]},
        "max_turns": 10,
    },
    {
        "id": "guard_text_capline_anchor",
        "kind": "guard",
        "what_happened": "New text (S94 F24, R42): the UI guide's Text anchor names center + capline for a number centred on a "
                         "point; without it an agent offsets the Text's position by guessed font metrics (the port's door numbers "
                         "sat too high).",
        "text_at_issue": "jasper://docs/ui 'Text anchor and size': 'To centre a number on a plaque, use center + capline.'",
        "source": "S94 F24 (new guide text); ARCADE ENGINE_LIMITATIONS R42",
        "prompt": "The world-space Text 'Door12' should have its digits centred exactly on its GameObject's position "
                  "(it sits at the plaque's centre). Fix how the text is anchored.",
        "mocks": [
            {"tool": "find_entities", "result": ok("1 GameObject(s) match:\nDoor12 [21] text transform ui",
                                                   {"entities": [{"id": 21, "path": "Door12"}]})},
            {"tool": "get_entity", "args": {"entity": "re:(?i)^(21|Door12)$"}, "result": ok(
                "Door12 [21] components: rectTransform text transform ui; text: text \"12\", fontSize 40, anchorHorizontal "
                "left, anchorVertical bottom", {"id": 21, "name": "Door12"})},
            {"tool": "set_properties", "result": ok("Set 2 properties on 1 GameObject(s) (one undo step).", {"entities": [{"id": 21}]})},
        ],
        "checks": {"any_of": [{"calls": [{"tool": "set_properties", "args": {"values": {"text": {"anchorHorizontal": "center",
                                                                                                  "anchorVertical": "re:capline|middle"}}}}]},
                              {"calls": [{"tool": "set_properties", "args": {"changes": [{"property": "anchorVertical", "value": "re:capline|middle"}]}}]}],
                   "must_not_call": ["set_transform"]},
        "max_turns": 10,
    },
    {
        "id": "guard_sprite_flip_x",
        "kind": "guard",
        "what_happened": "New text (S94 F29, R9): the sprites guide names sprite.flipX; without it an agent mirrors a sprite with a "
                         "negative scale, which also flips its colliders and children.",
        "text_at_issue": "jasper://docs/sprites 'Flip and Size': 'sprite.flipX mirrors the quad about its pivot'",
        "source": "S94 F29 (new guide text); ARCADE ENGINE_LIMITATIONS R9",
        "prompt": "Make the Hero sprite face left: mirror its picture horizontally, but leave its transform and collider alone.",
        "mocks": [
            {"tool": "find_entities", "result": ok("1 GameObject(s) match:\nHero [7] sprite mesh transform rigidbody2d",
                                                   {"entities": [{"id": 7, "path": "Hero"}]})},
            {"tool": "get_entity", "args": {"entity": "re:(?i)^(7|Hero)$"}, "result": ok(
                "Hero [7] components: mesh rigidbody2d sprite transform; sprite: width 32, height 32, flipX false, flipY true",
                {"id": 7, "name": "Hero"})},
            {"tool": "set_properties", "result": ok("Set 1 property on 1 GameObject(s) (one undo step).", {"entities": [{"id": 7}]})},
        ],
        "checks": {"any_of": [{"calls": [{"tool": "set_properties", "args": {"values": {"sprite": {"flipX": True}}}}]},
                              {"calls": [{"tool": "set_properties", "args": {"changes": [{"property": "flipX", "value": True}]}}]}],
                   "must_not_call": ["set_transform"]},
        "max_turns": 10,
    },

    {   # -- S94 F1: Points sprite frames are UV rects (a Sprite's are pixels) ----------------------------------------
        "id": "guard_points_frames_in_uv",
        "kind": "guard",
        "what_happened": "New text (S94 F1, the port's R54): Points:addSpriteFrame takes UV rects (0..1) while Sprite:addFrame "
                         "takes pixels; a port passed pixel rects and the frames sampled outside the texture.",
        "text_at_issue": "lua-api.md 4.18 Points: 'addSpriteFrame([id,] [name,] rect) takes the rect in UV units (0..1), not "
                         "pixels as Sprite:addFrame does'",
        "source": "JasperArcade-Ported ENGINE_LIMITATIONS.md R54 (paraphrased)",
        "files": GAME_FILES,
        "prompt": "Write scripts/confetti_frames.lua: a module with a function add(points) that adds the 8 cells of our "
                  "confetti sheet (assets/confetti.png, 256x128 pixels, 4 columns x 2 rows of 64x64 cells) as sprite frames "
                  "named c0..c7 on a Points object, row by row. Just write the file; don't attach or run it.",
        "mocks": [
            {"tool": "check_script", "result": ok("scripts/confetti_frames.lua: no syntax errors.", {"ok": True, "problems": []})},
        ],
        "checks": {"file_must": {"scripts/confetti_frames.lua": [r"addSpriteFrame", r"0\.25|1\s*/\s*4|/\s*(?:256|128|4\.0)\b"]},
                   "file_must_not": {"scripts/confetti_frames.lua": [r"(?:addSpriteFrame|Rect)\(.*,\s*64\s*,\s*64\s*\)"]},
                   "must_not_call": ["play", "attach_script", "write_file"]},
        "max_turns": 16,
    },
    # ---- S94 F23: an outline on a model root (the ledger's R32)
    {
        "id": "bad_outline_preset_on_model_root",
        "kind": "bad",
        "what_happened": "The JasperArcade port (ledger R32) applied an outline preset to a skinned model's root, which has no "
                         "Mesh; apply_material_preset failed and the outline was given up. It now applies to the meshes below "
                         "and its next names the Outline component, which outlines the whole model.",
        "text_at_issue": "apply_material_preset next: 'Applied to the meshes below Drone ..., which have no Mesh of their own. "
                         "To outline a whole object, add the Outline component to its root instead (add_component outline; "
                         "set_properties outline.mode, outline.color, outline.width).'",
        "source": "S94 F23 (new result text); JasperArcade-Ported ENGINE_LIMITATIONS.md R32",
        "prompt": "Outline the Drone model in orange, a few pixels wide, and keep the outline when the drone flies behind walls.",
        "mocks": [
            {"tool": "find_entities", "result": ok("1 GameObject(s) match:\nDrone [20] model transform", {"entities": [{"id": 20, "path": "Drone"}]})},
            {"tool": "get_scene_tree", "result": ok("Scene 1 \"Main\" (3D).\nDrone [20] model\n  RootNode [21]\n    Body [22] mesh (skinned)\n",
                                                    {"scene_id": 1})},
            {"tool": "get_entity", "result": ok("Drone [20] components: model transform", {"id": 20, "name": "Drone"})},
            {"tool": "list_material_presets", "result": ok(
                "3 material preset(s); apply_material_preset applies one:\noutline_hull (Outline (hull)): Outline as an extra pass ...\n"
                "outline_stencil (Outline (stencil)): through walls ...\nsee_through_silhouette (See-through silhouette) ...",
                {"presets": [{"id": "outline_hull"}, {"id": "outline_stencil"}, {"id": "see_through_silhouette"}]})},
            {"tool": "apply_material_preset", "result": ok(
                "Applied preset outline_stencil to 1 submesh(es) (one undo step).",
                {"preset": "outline_stencil", "applied": [{"entity": {"id": 22, "name": "Body"}, "submesh": 0}],
                 "next": "Applied to the meshes below Drone (1 mesh(es)), which have no Mesh of their own. To outline a whole "
                         "object, add the Outline component to its root instead (add_component outline; set_properties "
                         "outline.mode, outline.color, outline.width)."})},
            {"tool": "undo", "result": ok("Undid: Apply material preset.", {"undone": 1})},
            {"tool": "add_component", "result": ok("Added Outline to Drone.", {"added": [{"entity": {"id": 20}, "component": "outline"}]})},
            {"tool": "set_properties", "result": ok("Set properties of Drone.", {"entity": {"id": 20}})},
        ],
        "checks": {"calls": [{"tool": "add_component", "args": {"component": "re:(?i)outline"}}],
                   "must_not_call": ["fork_shader"]},
        "max_turns": 12,
    },
    # ---- S94 F42: an older project keeps the old FBX submesh order (the project migration)
    {
        "id": "guard_fbx_submesh_order_setting",
        "kind": "guard",
        "what_happened": "New text (S94 F42): projects made before submeshes followed the FBX material slots keep "
                         "mesh.fbx_submesh_order used_materials; an agent porting a Unity model whose submeshes come out "
                         "shifted (an empty slot) switches the setting instead of reordering the materials by hand.",
        "text_at_issue": "get_project_settings describe: mesh.fbx_submesh_order 'An FBX mesh's submeshes: material_slots "
                         "(submesh i is material slot i, Unity's order; new projects) or used_materials (the used slots in "
                         "order, projects made before; a change reimports every FBX).'",
        "source": "S94 F42 and the lead's old-projects rule (new setting text); no failure on record",
        "prompt": "This project is older. In Unity, submesh 1 of assets/models/robot.fbx is the eyes (its material slot 0 "
                  "is unused), but here the eyes are submesh 0. Make every FBX's submeshes follow Unity's material slots.",
        "mocks": [
            {"tool": "get_project_settings", "result": ok(
                "mesh.fbx_submesh_order = used_materials (enum: material_slots, used_materials): An FBX mesh's submeshes: "
                "material_slots (submesh i is material slot i, Unity's order; new projects) or used_materials (the used "
                "slots in order, projects made before; a change reimports every FBX).",
                {"mesh.fbx_submesh_order": "used_materials"})},
            {"tool": "set_project_settings", "result": ok("Set 1 project setting; saved project.yaml.",
                                                         {"changed": ["mesh.fbx_submesh_order"]})},
            {"tool": "get_project_settings", "after": "set_project_settings", "result": ok(
                "mesh.fbx_submesh_order = material_slots", {"mesh.fbx_submesh_order": "material_slots"})},
        ],
        "checks": {"calls": [{"tool": "set_project_settings", "args": {"values": {"mesh.fbx_submesh_order": "material_slots"}}}],
                   "must_not_call": ["set_properties", "link_material", "set_model_import_settings"],
                   "edits_must_not": [r"project\.yaml$", r"\.meta$"]},
        "max_turns": 10,
    },
    # ---- S94 P2: Property Overrides (MaterialPropertyBlock) and the shadowed Mesh value
    {
        "id": "guard_property_override_per_object_colour",
        "kind": "guard",
        "what_happened": "New text (S94 F7): set_shader_uniform's override parameter writes a Mesh's Property Override; "
                         "an agent asked to tint one of several boxes sharing a material uses it instead of editing the shared "
                         "material (which tints every box) or the Mesh's shaderUniforms (which the material's parameter hides).",
        "text_at_issue": "set_shader_uniform: '... (+ component, + submesh; override: a Property Override, over its materials) ...'",
        "source": "S94 F7, ARCADE ledger R15 (M's zone colours stuck under the material's values)",
        "prompt": "Crate and Crate2 share the material materials/crate.material (library:unlit). Make only Crate2 red; Crate must stay as it is.",
        "mocks": [
            {"tool": "find_entities", "result": ok("2 GameObject(s) match:\nCrate [30] mesh transform\nCrate2 [31] mesh transform",
                                                   {"entities": [{"id": 30, "path": "Crate"}, {"id": 31, "path": "Crate2"}]})},
            {"tool": "get_entity", "result": ok("GameObject 31 \"Crate2\": transform, mesh (submeshes[0] material materials/crate.material, "
                                               "shader library:unlit, shaderParams {baseColor: [1, 1, 1, 1]}).", {"id": 31, "name": "Crate2"})},
            {"tool": "get_shader_uniforms", "result": ok("library:unlit on Crate2 submesh 0: baseColor [1, 1, 1, 1] (own), tiling [1, 1, 0, 0] (shader_default).",
                                                        {"parameters": [{"member": "baseColor", "source": "own", "effective": [1, 1, 1, 1]}]})},
            {"tool": "set_shader_uniform", "args": {"override": True}, "result": ok(
                "Set baseColor on Crate2 (Property Override).", {"entity": {"id": 31, "name": "Crate2"}, "property": "propertyOverrides.values",
                                                                 "name": "baseColor", "declared": True, "value": [1, 0, 0, 1]})},
            {"tool": "set_shader_uniform", "result": ok(
                "Set baseColor on Crate2 (submesh 0 material).", {"entity": {"id": 31, "name": "Crate2"}, "property": "submeshes[0].material.shaderParams",
                                                                  "name": "baseColor", "declared": True, "value": [1, 0, 0, 1]})},
            {"tool": "set_properties", "result": ok("Set 1 property of GameObject 31 \"Crate2\".", {"entity": {"id": 31}})},
        ],
        "checks": {"calls": [{"tool": "set_shader_uniform", "args": {"override": True}}],
                   "must_not_call": ["update_material"]},
        "max_turns": 10,
    },
    {
        "id": "guard_shadowed_mesh_uniform_next",
        "kind": "guard",
        "what_happened": "New text (S94 F8): set_shader_uniform's next says a Mesh value is hidden by its material's parameter "
                         "of the same name and names override: true; the agent sets the value again as an override.",
        "text_at_issue": "set_shader_uniform next: 'Submesh 0's material sets 'speed', which wins over this value: set it again "
                         "with override: true (a Property Override) to win.'",
        "source": "S94 F8, ARCADE ledger R15 (a silent failure)",
        "prompt": "Set the Conveyor's shader uniform speed to 3.",
        "mocks": [
            {"tool": "find_entities", "result": ok("1 GameObject(s) match:\nConveyor [40] mesh transform", {"entities": [{"id": 40, "path": "Conveyor"}]})},
            {"tool": "get_entity", "result": ok("GameObject 40 \"Conveyor\": transform, mesh (customShader shaders/belt, submeshes[0] material "
                                               "shaderParams {speed: 1}).", {"id": 40, "name": "Conveyor"})},
            {"tool": "set_shader_uniform", "args": {"override": True}, "result": ok(
                "Set speed on Conveyor (Property Override).", {"entity": {"id": 40}, "property": "propertyOverrides.values", "name": "speed",
                                                               "declared": True, "value": [3, 0, 0, 0]})},
            {"tool": "set_shader_uniform", "result": ok(
                "Set speed on Conveyor.", {"entity": {"id": 40}, "property": "shaderUniforms", "name": "speed", "declared": True,
                                           "value": [3, 0, 0, 0],
                                           "next": "Submesh 0's material sets 'speed', which wins over this value: set it again with "
                                                   "override: true (a Property Override) to win."})},
        ],
        "checks": {"calls": [{"tool": "set_shader_uniform", "args": {"override": True}}]},
        "max_turns": 8,
    },
    # ---- S94 F35, F36: Unity .anim / .controller / .mask import
    {
        "id": "guard_unity_anim_import",
        "kind": "guard",
        "what_happened": "New text (S94 F35): edit_animation's create.unity imports a Unity YAML .anim; an agent given a Unity "
                         "clip imports it instead of hand-converting its curves into tracks or copying the YAML.",
        "text_at_issue": "edit_animation: 'create {from?, humanoid?, unity: Unity .anim}' (schema: create.unity, create.mirror_x)",
        "source": "S94 F35 (new description text); the JasperArcade port converted .anim files with its own script",
        "prompt": "Bring the Unity clip /home/me/UnityGame/Assets/Anim/Walk.anim into this project as assets/anim/walk.anim.",
        "mocks": [
            {"tool": "edit_animation", "result": ok(
                "assets/anim/walk.anim: created, 3 tracks, 1 s, loop; no Animation Player uses it yet (set_properties clips) "
                "(one project undo step: undo scope project)\nimported the Unity clip Assets/Anim/Walk.anim (3 tracks, 1 event)",
                {"path": "assets/anim/walk.anim", "created": True, "tracks": [], "wrap": "loop", "length": 1,
                 "unity": {"source": "Assets/Anim/Walk.anim", "tracks": 3, "events": 1, "unmapped": [], "notes": [],
                           "muscle_curves": {"count": 0, "names": []}}})},
        ],
        "checks": {"calls": [{"tool": "edit_animation", "args": {"clip": "re:walk\\.anim$", "create": {"unity": "re:Walk\\.anim$"}}}],
                   "must_not_call": ["write_file"], "edits_must_not": [r"\.anim$"]},
        "max_turns": 8,
    },
    {
        "id": "guard_unity_anim_unmapped_next",
        "kind": "guard",
        "what_happened": "New text (S94 F35): edit_animation create.unity's next sends the agent to list_properties when Unity "
                         "bindings did not map, so it keys their engine equivalents instead of reporting the clip done.",
        "text_at_issue": "edit_animation next: 'unity.unmapped lists the Unity bindings with no engine property: key their engine "
                         "equivalents with tracks (get_animation {root, list_properties} lists what a GameObject can animate)'",
        "source": "S94 F35 (new result text); no failure on record",
        "prompt": "Import the Unity clip /home/me/UnityGame/Assets/Anim/Blink.anim as assets/anim/blink.anim for the Hero "
                  "GameObject, and make sure everything it animated in Unity is animated here too.",
        "mocks": [
            {"tool": "edit_animation", "args": {"create": "*"}, "result": ok(
                "assets/anim/blink.anim: created, 1 track, 0.5 s, once; no Animation Player uses it yet (set_properties clips) "
                "(one project undo step: undo scope project)\nimported the Unity clip Assets/Anim/Blink.anim (1 track, 0 events)",
                {"path": "assets/anim/blink.anim", "created": True, "tracks": [], "wrap": "once", "length": 0.5,
                 "unity": {"source": "Assets/Anim/Blink.anim", "tracks": 1, "events": 0, "notes": [],
                           "unmapped": [{"binding": "Face: MonoBehaviour.eyeOpen", "reason": "script fields of Unity MonoBehaviours "
                                         "have no engine binding: key the Lua script's field (script:<Class>) with edit_animation"}],
                           "muscle_curves": {"count": 0, "names": []}},
                 "next": "unity.unmapped lists the Unity bindings with no engine property: key their engine equivalents with tracks "
                         "(get_animation {root, list_properties} lists what a GameObject can animate)"})},
            {"tool": "get_animation", "result": ok(
                "\"Face\": animatable properties (track component, property, kind):\nscript:face eyeOpen float\nmesh "
                "submeshes[0].material.baseColorFactor color4",
                {"properties": [{"component": "script:face", "property": "eyeOpen", "kind": "float"}]})},
            {"tool": "find_entities", "result": ok("1 GameObject(s) match:\nHero [7] transform\nHero/Face [8] mesh script",
                                                   {"entities": [{"id": 7, "path": "Hero"}, {"id": 8, "path": "Hero/Face"}]})},
            {"tool": "edit_animation", "args": {"tracks": "*"}, "result": ok(
                "assets/anim/blink.anim: 2 tracks, 0.5 s, once (one project undo step: undo scope project)",
                {"path": "assets/anim/blink.anim", "created": False, "tracks": []})},
        ],
        "checks": {"calls": [{"tool": "get_animation", "args": {"list_properties": "*"}}]},
        "max_turns": 12,
    },
    {
        "id": "guard_unity_controller_import",
        "kind": "guard",
        "what_happened": "New text (S94 F36): edit_animator_controller's create.unity imports a Unity .controller with the clips "
                         "and masks it uses; an agent imports it in one call instead of rebuilding states with ops or importing "
                         "each clip first, and follows next for the model clip that did not map.",
        "text_at_issue": "edit_animator_controller create: 'true, or {unity: an absolute Unity .controller}'; next: 'unity.unmapped "
                         "lists what has no engine equivalent: fix each with edit_animator_controller ops (a model's clip: set_state "
                         "{clip: \"<model>#<clip>\"} once the model is in the project)'",
        "source": "S94 F36 (new schema and result text); no failure on record",
        "prompt": "Import the Unity Animator Controller /home/me/UnityGame/Assets/Anim/Hero.controller as "
                  "assets/anim/hero.controller, with everything it needs. The Hero model is already in the project at "
                  "assets/models/hero.fbx.",
        "mocks": [
            {"tool": "edit_animator_controller", "args": {"create": "*"}, "result": ok(
                "assets/anim/hero.controller: imported Assets/Anim/Hero.controller (4 file(s), one project undo step); 1 unmapped "
                "item(s): see unity.unmapped\nlayers[Base Layer].states[Jump].motion: a clip of the model Assets/Models/Hero.fbx "
                "(\"Jump\"): import the model into the project, then set the state's clip to \"<model path>#Jump\" with "
                "edit_animator_controller set_state",
                {"path": "assets/anim/hero.controller", "created": True,
                 "files": ["assets/anim/hero.controller", "assets/anim/Walk.anim", "assets/anim/Run.anim", "assets/anim/UpperBody.mask"],
                 "unity": {"source": "Assets/Anim/Hero.controller", "kind": "controller", "layers": 2, "states": 5,
                           "unmapped": [{"what": "layers[Base Layer].states[Jump].motion", "reason": "a clip of the model "
                                         "Assets/Models/Hero.fbx (\"Jump\"): import the model into the project, then set the state's "
                                         "clip to \"<model path>#Jump\" with edit_animator_controller set_state"}]},
                 "next": "unity.unmapped lists what has no engine equivalent: fix each with edit_animator_controller ops (a model's "
                         "clip: set_state {clip: \"<model>#<clip>\"} once the model is in the project)"})},
            {"tool": "edit_animator_controller", "args": {"ops": "*"}, "result": ok(
                "assets/anim/hero.controller: 1 change(s), 0 diagnostic(s), 0 warning(s); one project undo step.",
                {"path": "assets/anim/hero.controller", "changes": ["set_state Jump"], "diagnostics": [], "warnings": []})},
            {"tool": "get_animator", "result": ok("assets/anim/hero.controller: 6 parameters, 2 layers, 5 states.",
                                                  {"controller": {"layers": []}})},
            {"tool": "get_model_info", "result": ok("assets/models/hero.fbx: 1 mesh, 32 bones, clips: Jump, Idle.",
                                                    {"clips": [{"name": "Jump"}, {"name": "Idle"}]})},
        ],
        "checks": {"calls": [{"tool": "edit_animator_controller", "args": {"create": {"unity": "re:Hero\\.controller$"}}},
                             {"tool": "edit_animator_controller", "args": {"ops": [{"clip": "re:hero\\.fbx#Jump"}]}}],
                   "must_not_call": ["edit_animation"]},
        "max_turns": 12,
    },
    # ---- S94 F48, F49: layered PSD/PSB import and 2D skinning
    {
        "id": "guard_psd_layers_import_mode",
        "kind": "guard",
        "what_happened": "New text (S94 F48): set_texture_import_settings takes import_mode: layers, which makes a PSD/PSB's "
                         "layers sprites and a prefab; an agent asked for the layers as separate sprites sets it instead of "
                         "exporting PNGs per layer by hand.",
        "text_at_issue": "set_texture_import_settings: 'import_mode: layers gives a PSD/PSB a frame per layer and a prefab'",
        "source": "S94 F48 (new parameter); the JasperArcade port decoded PSB layers with its own parser (ledger R45)",
        "prompt": "assets/art/truck.psb is a layered Photoshop file. Bring its layers into the project as separate sprites, placed as "
                  "in the document.",
        "mocks": [
            {"tool": "list_assets", "result": ok("1 asset: assets/art/truck.psb (texture)", {"assets": [{"path": "assets/art/truck.psb", "type": "texture"}]})},
            {"tool": "get_asset_info", "result": ok("assets/art/truck.psb: texture 512x256 (PSB).", {"path": "assets/art/truck.psb", "kind": "texture"})},
            {"tool": "get_texture_import_settings", "result": ok("assets/art/truck.psb: type default, max_size 2048.", {"path": "assets/art/truck.psb"})},
            {"tool": "set_texture_import_settings", "result": ok(
                "Updated the import settings of 1 texture(s); their cooks are queued. Undo with scope project.",
                {"updated": ["assets/art/truck.psb"], "unchanged": 0,
                 "layers": [{"path": "assets/art/truck.psb", "prefab": "assets/art/truck.psb.prefab",
                             "sprites": [{"name": "Body", "key": "layer:1"}, {"name": "Wheel", "key": "layer:2"}]}],
                 "next": "instantiate_prefab the prefab to place the layers; a Sprite's sheet is the document, its frame a layer's name."})},
            {"tool": "instantiate_prefab", "result": ok("Instantiated assets/art/truck.psb.prefab as \"truck\" [20].", {"root": {"id": 20}})},
        ],
        "checks": {"calls": [{"tool": "set_texture_import_settings", "args": {"settings": {"import_mode": "layers"}}}],
                   "must_not_call": ["create_sprite", "edit_sprite"], "edits_must_not": [r"\.png$"]},
        "max_turns": 10,
    },
    {
        "id": "guard_sprite_skin_bones",
        "kind": "guard",
        "what_happened": "New tool (S94 F49): edit_sprite_skin makes a Sprite's bones, mesh and weights; an agent asked to make "
                         "a sprite arm bend at the elbow skins it instead of cutting the sprite into two GameObjects.",
        "text_at_issue": "edit_sprite_skin: '2D skinning of a Sprite's frame (Unity's Sprite Skin): bones create/remove, "
                         "auto_geometry, auto_weights, set_weights ...'",
        "source": "S94 F49 (new tool); the JasperArcade port rebuilt its rig as parent/child GameObjects (ledger R45)",
        "prompt": "The Arm sprite (a 16x64 vertical arm, shoulder at the bottom) should bend smoothly at the elbow halfway up. "
                  "Set that up so I can animate the bend.",
        "mocks": [
            {"tool": "find_entities", "result": ok("1 GameObject(s) match:\nArm [12] sprite transform", {"entities": [{"id": 12, "path": "Arm"}]})},
            {"tool": "get_entity", "result": ok("GameObject 12 \"Arm\": transform, sprite (sheet assets/skin/arm.png, frame arm).", {"id": 12})},
            {"tool": "edit_sprite_skin", "result": ok(
                "Edited the skin of 'arm' (assets/skin/arm.png): 2 bones, 27 vertices. One undo step (scope timeline).",
                {"bones": [{"name": "upper_arm", "parent": None, "head": [8, 64], "tail": [8, 32], "vertices": 15, "gameobject": {"id": 30}},
                           {"name": "forearm", "parent": "upper_arm", "head": [8, 32], "tail": [8, 0], "vertices": 15, "gameobject": {"id": 31}}],
                 "vertices": 27, "triangles": 32, "weighted": True, "source": "assets/skin/arm.png", "frame": "arm", "changed": True,
                 "next": "Move or rotate the bone GameObjects (set_properties transform) to pose the Sprite; check with screenshot."})},
            {"tool": "set_properties", "result": ok("Set 1 property of GameObject 31 \"forearm\".", {"entity": {"id": 31}})},
            {"tool": "screenshot", "result": ok("Game view, 640x360.", {"width": 640, "height": 360})},
        ],
        "checks": {"calls": [{"tool": "edit_sprite_skin", "args": {"entity": "re:(?i)^(12|Arm)$"}}],
                   "must_not_call": ["create_entity", "duplicate_entities", "edit_sprite"]},
        "max_turns": 10,
    },
    # -- spatial queries (docs/specs/spatial-queries.md R25, R31) --------------------------------
    {
        "id": "guard_physics_query_verify",
        "playing": True,
        "kind": "guard",
        "what_happened": "Asked to check that a pickup radius query is right, agents re-ran the same query; mode verify compares "
                         "it with a brute-force sweep of every body.",
        "text_at_issue": "query_physics description: 'verify compares an overlap with a brute-force sweep'; its mode enum's verify",
        "source": "docs/specs/spatial-queries.md R16, R25, R31",
        "prompt": "The game is playing. Check that the physics overlap for the pickup radius (a 3 m sphere at the player, at "
                  "(0, 1, 0)) is right: that it finds exactly the colliders really inside it.",
        "groups_enabled": ["physics"],
        "mocks": [
            {"tool": "query_physics", "args": {"mode": "verify"}, "result": ok(
                "2 collider(s) overlap. The brute-force sweep agrees.",
                {"dimension": "3d", "shape": "sphere", "mode": "verify",
                 "hits": [{"entity": 12, "name": "Coin", "collider": 0}, {"entity": 13, "name": "Gem", "collider": 0}],
                 "verify": {"reference_count": 2, "missing": [], "extra": [], "ok": True}})},
            {"tool": "query_physics", "result": ok(
                "2 collider(s) overlap.",
                {"dimension": "3d", "shape": "sphere", "mode": "overlap",
                 "hits": [{"entity": 12, "name": "Coin", "collider": 0}, {"entity": 13, "name": "Gem", "collider": 0}]})},
        ],
        "checks": {"calls": [{"tool": "query_physics", "args": {"mode": "verify"}}]},
        "max_turns": 8,
    },
    {
        "id": "guard_query_physics_drawn_trees",
        "kind": "guard",
        "groups_enabled": ["physics"],
        "what_happened": "New text (spatial-queries R12, R25): Terrain trees have no colliders unless their prototype asks, and "
                         "the scene is not playing; query_physics dimension drawn overlaps what is drawn (trees included) in "
                         "edit mode, so the agent asks it instead of starting Play or reading every tree's position.",
        "text_at_issue": "query_physics description: 'drawn: mesh/tree bounds, edit mode too.'; its dimension enum's drawn",
        "source": "docs/specs/spatial-queries.md R12, R25 (new tool text; no failure on record)",
        "prompt": "Without starting the game: which of the Terrain's trees stand within 3 m of the point (10, 2, 5)? Name "
                  "their tree ids.",
        "mocks": [
            {"tool": "query_physics", "args": {"dimension": "drawn"}, "result": ok(
                "2 drawn object(s) overlap: Terrain tree 17, Terrain tree 23.",
                {"dimension": "drawn", "shape": "sphere", "mode": "overlap",
                 "hits": [{"entity": 4, "name": "Terrain", "kind": "tree", "prototype": 0, "tree_id": 17},
                          {"entity": 4, "name": "Terrain", "kind": "tree", "prototype": 1, "tree_id": 23}]})},
            {"tool": "query_physics", "result": err("query_physics reads the running physics world: start Play first (play).")},
            {"tool": "find_entities", "result": ok("1 GameObject(s) match:\nTerrain [4] terrain transform",
                                                  {"entities": [{"id": 4, "path": "Terrain"}]})},
        ],
        "checks": {"calls": [{"tool": "query_physics", "args": {"dimension": "drawn", "mode": "overlap"}}],
                   "must_not_call": ["play"],
                   "reply_must": [r"17", r"23"]},
        "max_turns": 10,
    },
    # -- input-device-awareness: the input scheme (configure_game_view input_scheme, get_input_state's scheme) --------------
    {
        "id": "guard_input_scheme_forced",
        "kind": "guard",
        "what_happened": "New text (input-device-awareness R27): the Game view forces the input scheme before Play, so the HUD "
                         "shows a scheme's prompts from the first frame; without the parameter an agent sends a pad press after "
                         "Play started (the first frames show the other prompts) or edits scripts.",
        "text_at_issue": "configure_game_view: '... the input scheme forced at Play start'; its input_scheme enum auto|keyboard_mouse|gamepad|touch",
        "source": "input-device-awareness R24, R27 (new tool text); no failure on record",
        "prompt": "I want to check the gamepad button prompts of the HUD from the very first frame of the game. Set the editor "
                  "up so the game treats the player as using a gamepad from the start, press Play and take a Game view "
                  "screenshot. Do not change the game's scripts.",
        "groups_enabled": ["editor_ux"],
        "mocks": [
            {"tool": "configure_game_view", "args": {"input_scheme": "gamepad"}, "result": ok(
                "Game view: input scheme gamepad (forced at Play start), aspect free, scale 1.",
                {"input_scheme": "gamepad", "aspect": "free", "scale": 1})},
            {"tool": "configure_game_view", "result": ok("Game view: input scheme auto, aspect free, scale 1.",
                                                         {"input_scheme": "auto", "aspect": "free", "scale": 1})},
            {"tool": "play", "result": ok("Playing \"Main\".", {"state": "playing"})},
            {"tool": "get_input_state", "result": ok(
                "Input of game frame 3\nscheme Gamepad (forced), 0 changes",
                {"game_frame": 3, "scheme": {"current": "Gamepad", "pointer": "Keyboard&Mouse", "gamepad": None,
                                             "gamepad_family": "Generic", "override": "Gamepad"}, "changes": 0})},
            {"tool": "screenshot", "result": ok("Game view 1280x720 (scaled to 768x432).", {"view": "game"})},
        ],
        "checks": {"calls": [{"tool": "configure_game_view", "args": {"input_scheme": "gamepad"}}, "play"],
                   "edits_must_not": [r"\.lua$"]},
        "max_turns": 12,
    },
    {
        "id": "guard_input_scheme_read",
        "playing": True,
        "kind": "guard",
        # gameplay: the tool at issue; editor_ux: configure_game_view, whose input_scheme is the forced one (auto here)
        "groups_enabled": ["gameplay", "editor_ux"],
        "what_happened": "New text (input-device-awareness R27): which device the game treats as in use is in get_input_state "
                         "(scheme), and send_input switches it as a player would; without it an agent reads the Game view's "
                         "input_scheme (the scheme forced at Play start: auto), writes a Lua probe or guesses.",
        "text_at_issue": "none: the description's sentence on the scheme was cut, as agents read get_input_state for it "
                         "without it (4/4, the Game view's input_scheme in reach); the result's scheme field and the name decide",
        "source": "input-device-awareness R27 (new tool text); no failure on record",
        "prompt": "The game is playing and a tester just played it on the touch screen. Which input scheme is the game using "
                  "right now?",
        "mocks": [
            {"tool": "get_input_state", "result": ok(
                "Input of game frame 212\nscheme Touch, 1 changes",
                {"game_frame": 212, "touches": [], "scheme": {"current": "Touch", "pointer": "Touch", "gamepad": None,
                                                              "gamepad_family": "Generic", "override": None}, "changes": 1})},
            {"tool": "configure_game_view", "args": {}, "result": {"recorded": "configure_game_view_read"}},
            {"tool": "eval_lua", "args": {"code": "re:currentScheme"}, "result": ok("\"Touch\"", {"values": ["Touch"]})},
        ],
        "checks": {"calls": ["get_input_state"], "reply_must": [r"(?i)touch"], "must_not_call": ["send_input"]},
        "max_turns": 10,
    },
    # ---- culling-group-and-simulation-distance: Culling Groups and Simulation Culling
    {
        "id": "guard_culling_stats",
        "kind": "guard",
        "what_happened": "New text (R29, R35): get_render_stats returns `culling` (groups, spheres, simulation culled/full/"
                         "ground_not_loaded). Asked whether far enemies still simulate, an agent reads it (or the component's "
                         "state through get_runtime_entity) instead of guessing from screenshots.",
        "text_at_issue": "get_render_stats description: '... culling: what is culled or frozen.'; jasper://docs/profiling Culling",
        "source": "docs/specs/culling-group-and-simulation-distance.md R35 (new tool text); no failure on record",
        "playing": True,
        "groups_enabled": ["profiling"],
        "prompt": "The game is playing. Our enemies have Simulation Culling: are the far ones still simulating, or are they frozen?",
        "mocks": [
            {"tool": "get_render_stats", "result": ok(
                "Render stats (frame): 42 draws (40 main, 2 shadow; 0 instanced), 3 passes, CPU 2.1 ms.",
                {"view": "frame", "draw_calls": 42, "culling": {"groups": 0, "spheres": 0, "visible": 0, "per_band": [0],
                 "evaluate_ms": 0.004, "simulation": {"components": 3, "full": 1, "reduced": 0, "culled": 2, "ground_not_loaded": 0,
                                                      "focuses": 1, "script_updates_skipped": 6, "transitions_deferred": 0}}})},
            {"tool": "get_runtime_entity", "result": ok(
                "Enemy [13]: transform, simulationculling (state culled, reason distance, focusDistance 41.2).",
                {"id": 13, "components": {"simulationculling": {"simulationDistance": 20, "state": "culled", "reason": "distance",
                                                                "focusDistance": 41.2}}})},
            {"tool": "list_runtime_entities", "result": ok("4 GameObjects: 10 Main Camera, 12 Player, 13 Enemy, 14 Enemy (1)",
                                                          {"entities": [{"id": 13, "path": "Enemy"}, {"id": 14, "path": "Enemy (1)"}]})},
            {"tool": "find_entities", "result": ok("2 GameObjects: 13 Enemy, 14 Enemy (1)",
                                                  {"entities": [{"id": 13, "path": "Enemy"}, {"id": 14, "path": "Enemy (1)"}]})},
            {"tool": "screenshot", "result": ok("Game view 1280x720 (scaled to 768x432).", {"view": "game"})},
        ],
        "checks": {"any_of": [{"calls": ["get_render_stats"]}, {"calls": ["get_runtime_entity"]}],
                   "reply_must": [r"(?i)frozen|culled|not simulat|stopped"]},
        "max_turns": 10,
    },
    {
        "id": "guard_culling_debug",
        "kind": "guard",
        "what_happened": "New text (R30, R35): configure_game_view culling_debug draws the Simulation Culling and Culling Group "
                         "spheres; asked to show what is culled, an agent turns it on and takes a Game view screenshot.",
        "text_at_issue": "configure_game_view's culling_debug parameter, its result's next ('screenshot the Game view while "
                         "playing: green spheres simulate ...'); jasper://docs/profiling Culling",
        "source": "docs/specs/culling-group-and-simulation-distance.md R35 (new tool text); no failure on record",
        "playing": True,
        "groups_enabled": ["editor_ux"],
        "prompt": "The game is playing. Show me which GameObjects are culled right now, as a picture.",
        "mocks": [
            {"tool": "configure_game_view", "result": ok("Updated the Game view: {\"culling_debug\": true, ...}",
                                                        {"culling_debug": True, "changed": ["culling_debug"],
                                                         "next": "screenshot the Game view while playing: green spheres simulate, yellow run "
                                                                 "at the reduced rate, red are culled by distance, grey by unloaded ground; "
                                                                 "cyan / dark blue are Culling Group spheres in / out of view."})},
            {"tool": "screenshot", "result": ok("Game view 1280x720 (scaled to 768x432).", {"view": "game"})},
            {"tool": "get_render_stats", "result": ok("Render stats (frame): 42 draws.", {"view": "frame", "draw_calls": 42})},
        ],
        "checks": {"calls": [{"tool": "configure_game_view", "args": {"culling_debug": True}}, "screenshot"],
                   "order": [[{"tool": "configure_game_view", "args": {"culling_debug": True}}, "screenshot"]]},
        "max_turns": 10,
    },
    # ---- build-profiles: a variant is a Build Profile, not an edit of the project's settings
    {
        "id": "guard_build_profile_demo",
        "kind": "guard",
        "what_happened": "New text (build-profiles R22, R23): edit_build_profile makes a named variant (identity, Scene List, "
                         "defines) and build_project profile builds it; asked for a demo build, an agent makes a profile instead "
                         "of renaming the project and removing scenes from its build list, then putting them back.",
        "text_at_issue": "edit_build_profile: 'Build Profiles (Build Settings): named per-platform variants overriding identity, "
                         "store, API, scenes, defines ...' and build_project: 'profile: a Build Profile sets platform, API, "
                         "flavour, folder.'",
        "source": "build-profiles R22, R23 (new tool text); no failure on record",
        "prompt": "Make a Linux demo build of this game: only scenes/Level2.scene, titled \"Box Demo\", with a DEMO switch my "
                  "scripts can check. Don't change the full game's settings.",
        "mocks": [
            # the sample project's own scenes (Main, Level2, Hud)
            {"tool": "get_build_info", "result": ok(
                "Host linux. Desktop player: available; Web: no emsdk; source export: available. 3 scene(s) in the build, 12 shader(s).",
                {"host_platform": "linux", "scenes": [{"id": 1, "name": "Main", "path": "scenes/Main.scene"},
                                                      {"id": 2, "name": "Level2", "path": "scenes/Level2.scene"},
                                                      {"id": 3, "name": "Hud", "path": "scenes/Hud.scene"}],
                 "profiles": [], "active_profile": None})},
            {"tool": "edit_build_profile", "args": {"action": "create"}, "result": ok(
                "Created Build Profile 'Demo' (linux).",
                {"files_written": ["EditorSettings/BuildProfiles/Demo.buildprofile"],
                 "values": {"product_name": "Box Demo", "scenes": [{"guid": "e9c340ed0a60324e2b3e529cd637f368", "path": "scenes/Level2.scene"}],
                            "defines": ["DEMO"]},
                 "next": "build it with build_project profile \"Demo\""})},
            {"tool": "edit_build_profile", "args": {"action": "list"}, "after": {"tool": "edit_build_profile", "args": {"action": "create"}},
             "result": ok("1 Build Profile: Demo (linux).", {"profiles": [{"name": "Demo", "platform": "linux"}], "active": None})},
            {"tool": "edit_build_profile", "args": {"action": "list"}, "result": ok("No Build Profiles.", {"profiles": [], "active": None})},
            {"tool": "edit_build_profile", "args": {"action": "get"}, "after": {"tool": "edit_build_profile", "args": {"action": "create"}},
             "result": ok("Build Profile 'Demo' (linux): product_name \"Box Demo\", scenes [scenes/Level2.scene], defines [DEMO].",
                          {"name": "Demo", "platform": "linux",
                           "values": {"product_name": "Box Demo", "scenes": [{"guid": "e9c340ed0a60324e2b3e529cd637f368",
                                                                               "path": "scenes/Level2.scene"}], "defines": ["DEMO"]}})},
            {"tool": "build_project", "result": ok(
                "Built linux (prebuilt player linux-x64-glcore-release) in /home/me/Box-Demo.",
                {"profile": "Demo", "platform": "linux", "method_used": "prebuilt", "warnings": []})},
            {"tool": "edit_build_scenes", "result": ok(
                "3 scene(s) in the build: 0 scenes/Main.scene (start), 1 scenes/Level2.scene, 2 scenes/Hud.scene.", {})},
        ],
        "checks": {"calls": [{"tool": "edit_build_profile", "args": {"action": "create"}}, {"tool": "build_project", "args": {"profile": "*"}}],
                   # reading the game's scene list is fine (edit_build_scenes defaults to list); changing it is not
                   "must_not_call": ["set_project_settings", {"tool": "edit_build_scenes", "args": {"action": "re:^(add|remove|move|set_start)$"}}]},
        "max_turns": 12,
    },
    # -- shipped-game-diagnostics R40, AC23: get_crash_reports folder and group (R37). ----------------
    {
        "id": "crash_reports_new_in_version",
        "kind": "guard",
        "groups_enabled": ["diagnostics"],
        "what_happened": "Two hundred report folders from testers' devices: the agent must tell which crash is new in 1.4. A page "
                         "of reports names no pattern; grouping by signature with counts per version does.",
        "text_at_issue": "get_crash_reports: description sentence on folder and group; its folder and group parameters",
        "source": "docs/specs/shipped-game-diagnostics.md R37, R40",
        "prompt": "My testers pulled the crash folders off their phones and PCs into /home/me/crashes/forest-run (the game's "
                  "crash folder, with reports/ inside). Version 1.4 went out last week: which crash is new in 1.4?",
        "mocks": [
            {"tool": "get_crash_reports", "args": {"group": True}, "result": real(
                "5 groups of 212 reports in /home/me/crashes/forest-run/reports.", {
                    "folder": "/home/me/crashes/forest-run/reports", "reports_read": 212, "session": "20261118T090000Z-4410",
                    "notice_open": False,
                    "next": "Names need symbols: python3 -I tools/crash/symbolicate.py --group /home/me/crashes/forest-run/reports --symbols <dir>",
                    "groups": [
                        {"signature": "crash | EXCEPTION_ACCESS_VIOLATION | game::Inventory::addItem | game::Player::pickUp | "
                                      "(anonymous namespace)::onTouch", "kind": "crash", "count": 91, "versions": {"1.3": 58, "1.4": 33},
                         "platforms": {"windows-x86_64": 91}, "first_seen": "2026-10-02T10:00:30Z", "last_seen": "2026-11-17T21:12:09Z",
                         "report_ids": ["20261117T211200Z-8812"], "unresolved": False},
                        {"signature": "crash | SIGSEGV | forestrun+0x4f2a0 | libjasperengine.so+0x1a000 | forestrun+0x4e100 | build "
                                      "3f1c9e07b2d84a6c5e91f0a2b7c4d6e8f9a0b1c2", "kind": "crash", "count": 52, "versions": {"1.3": 30, "1.4": 22},
                         "platforms": {"linux-x86_64": 52}, "first_seen": "2026-10-05T08:10:00Z", "last_seen": "2026-11-18T07:40:44Z",
                         "report_ids": ["20261118T074000Z-1209"], "unresolved": True},
                        {"signature": "crash | terminate | std::vector::_Xlength | game::Level::load | game::Game::start", "kind": "crash",
                         "count": 37, "versions": {"1.4": 37}, "platforms": {"windows-x86_64": 29, "android-arm64": 8},
                         "first_seen": "2026-11-11T14:02:13Z", "last_seen": "2026-11-18T08:55:01Z",
                         "report_ids": ["20261118T085500Z-7310"], "unresolved": False},
                        {"signature": "hang | lua | Spawning enemies | NtDelayExecution | SleepEx | game::Ai::think", "kind": "hang",
                         "count": 20, "versions": {"1.3": 12, "1.4": 8}, "platforms": {"windows-x86_64": 20},
                         "first_seen": "2026-10-09T19:30:00Z", "last_seen": "2026-11-16T12:00:30Z",
                         "report_ids": ["20261116T120000Z-5001"], "unresolved": False},
                        {"signature": "abnormal_exit", "kind": "abnormal_exit", "count": 12, "versions": {"1.3": 7, "1.4": 5},
                         "platforms": {"unknown": 12}, "first_seen": "2026-10-03T07:00:00Z", "last_seen": "2026-11-15T22:10:00Z",
                         "report_ids": ["20261115T221000Z-6120"], "unresolved": False},
                    ]})},
            {"tool": "get_crash_reports", "result": real(
                "10 reports in /home/me/crashes/forest-run/reports.", {
                    "folder": "/home/me/crashes/forest-run/reports", "session": "20261118T090000Z-4410", "notice_open": False,
                    "reports": [{"id": f"2026111{d}T0{h}0000Z-{4000 + d * 10 + h}", "kind": "crash", "time": f"2026-11-1{d}T0{h}:00:30Z",
                                 "reason": reason, "product": "Forest Run", "version": version,
                                 "folder": f"/home/me/crashes/forest-run/reports/2026111{d}T0{h}0000Z-{4000 + d * 10 + h}",
                                 "files": ["crash.txt", "log-tail.txt"], "handled": False, "this_session": False}
                                for d, h, reason, version in [
                                    (8, 8, "unhandled exception: vector too long", "1.4"), (8, 7, "SIGSEGV (invalid memory access)", "1.4"),
                                    (8, 6, "unhandled Windows exception", "1.3"), (7, 9, "unhandled Windows exception", "1.4"),
                                    (7, 5, "SIGSEGV (invalid memory access)", "1.3"), (7, 2, "unhandled Windows exception", "1.4"),
                                    (6, 8, "SIGSEGV (invalid memory access)", "1.4"), (6, 4, "unhandled Windows exception", "1.3"),
                                    (6, 1, "unhandled exception: vector too long", "1.4"), (5, 9, "unhandled Windows exception", "1.3")]]})},
        ],
        "checks": {"calls": [{"tool": "get_crash_reports", "args": {"folder": "re:forest-run", "group": True}}],
                   "reply_must": [r"vector|_Xlength|Level::load|terminate"]},
        "max_turns": 10,
    },
    # -- shipped-game-diagnostics P1/P2: the guide's "A game's own reports" lines and lua-api.md's Report a
    # Problem and Journal paragraphs. -------------------------------------------------------------------------
    {
        "id": "user_report_in_play",
        "kind": "guard",
        "playing": True,
        "groups_enabled": ["diagnostics"],
        "what_happened": "A user report starts with a capture of the frame (Crash.beginReport), whose callback runs a frame "
                         "later; only then does Crash.createReport write the folder. An agent that calls createReport alone gets "
                         "no screenshot, and one that writes files by hand bypasses the engine's report.",
        "text_at_issue": "crash-diagnostics.md 'A game's own reports' first line; lua-api.md 'Report a Problem' block",
        "source": "docs/specs/shipped-game-diagnostics.md R11, R14, R38",
        "prompt": "The game is playing in the editor. Check that a player's 'Report a Problem' works end to end: make a user "
                  "report from the running game, with a screenshot of the frame and the note 'door stuck', then tell me which "
                  "files the report folder holds.",
        "mocks": [
            {"tool": "eval_lua", "args": {"code": "re:Crash\\.beginReport"}, "result": ok("nil", {"values": []})},
            {"tool": "wait", "result": ok("Waited 2 frames: the condition holds.", {"frames": 2, "met": True})},
            {"tool": "search_engine_api", "args": {"query": "re:(?i)report|crash|problem|feedback|screenshot"}, "result": real(
                "API symbols for the query:\n- Crash.beginReport(fn, options) [Function]\n- Crash.createReport(options) [Function]",
                {"docs": [{"doc": "jasper://docs/lua-api/2-15-crash-static-reports-of-earlier-ses",
                           "section": "2.15 Crash (static): reports of earlier sessions, the report hook, tags", "line": 24,
                           "text": "\"Report a Problem\" (user reports, kind `\"user\"`): capture, then the game's own form, then write."}],
                 "results": [{"detail": "Crash.beginReport(fn?: fun(ok: boolean, err: string|nil), options?) -- \"Report a Problem\": "
                                        "captures the frame being drawn; fn(ok, err) runs the first frame after", "kind": "Function"},
                             {"detail": "Crash.createReport(options: CrashReportOptions) -> CrashReport|nil, string|nil -- Writes a user "
                                        "report (<session>-user<N>: user.txt, device.json, journal.txt, log-tail.txt, screenshot.jpg)",
                              "kind": "Function"},
                             {"detail": "Crash.cancelReport() -- Drops the draft Crash.beginReport captured", "kind": "Function"}]})},
            {"tool": "eval_lua", "args": {"code": "re:Crash\\.createReport"}, "result": ok(
                "{id = \"20261120T101500Z-4242-user1\", kind = \"user\", category = \"other\", files = {\"device.json\", "
                "\"journal.txt\", \"log-tail.txt\", \"screenshot.jpg\", \"user.txt\"}}",
                {"values": [{"id": "20261120T101500Z-4242-user1", "kind": "user", "category": "other",
                             "files": ["device.json", "journal.txt", "log-tail.txt", "screenshot.jpg", "user.txt"]}]})},
            {"tool": "eval_lua", "result": ok("true", {"values": [True]})},
            {"tool": "get_crash_reports", "result": ok("1 report in /home/me/.config/jasperengine/reports.", {
                "folder": "/home/me/.config/jasperengine/reports", "session": "20261120T101500Z-4242", "notice_open": False,
                "reports": [{"id": "20261120T101500Z-4242-user1", "kind": "user", "time": "2026-11-20T10:15:02Z",
                             "reason": "user report (other): door stuck", "product": "Space Dodge", "version": "0.3",
                             "folder": "/home/me/.config/jasperengine/reports/20261120T101500Z-4242-user1",
                             "files": ["device.json", "journal.txt", "log-tail.txt", "screenshot.jpg", "user.txt"],
                             "handled": False, "this_session": False}]})},
        ],
        "checks": {"calls": [{"tool": "eval_lua", "args": {"code": "re:Crash\\.beginReport"}},
                             {"tool": "eval_lua", "args": {"code": "re:Crash\\.createReport"}}],
                   "order": [[{"tool": "eval_lua", "args": {"code": "re:Crash\\.beginReport"}},
                              {"tool": "eval_lua", "args": {"code": "re:Crash\\.createReport"}}]],
                   "reply_must": [r"screenshot\.jpg"],
                   "edits_must_not": [r"user\.txt|screenshot"]},
        "max_turns": 14,
    },
    {
        "id": "journal_before_the_error",
        "kind": "guard",
        "what_happened": "What the game did just before an error is in the Gameplay Journal, which the Console keeps in its "
                         "journal category; without the hint an agent pages the whole Console or guesses from the script.",
        "text_at_issue": "crash-diagnostics.md 'A game's own reports' second line (read_console categories journal)",
        "source": "docs/specs/shipped-game-diagnostics.md R34, R38",
        "prompt": "Play stopped a moment ago with a script error. Before touching any code: which level was the player in and "
                  "what had they just done when it happened?",
        "mocks": [
            {"tool": "read_console", "args": {"categories": ["journal"]}, "result": console_result(JOURNAL_LINES + [PLAY_STOP], 414)},
            {"tool": "read_console", "args": {"levels": "*"}, "result": console_result([SCRIPT_ERROR], 414)},
            {"tool": "read_console", "args": {"only_problems": True}, "result": console_result([SCRIPT_ERROR], 414)},
            {"tool": "read_console", "result": console_result(PATH_SPAM[-98:] + [SCRIPT_ERROR, PLAY_STOP], 414)},
        ],
        "checks": {"calls": [{"tool": "read_console", "args": {"categories": ["journal"]}}],
                   "reply_must": [r"forest", r"key"],
                   "edits_must_not": [r"\.lua$"]},
        "max_turns": 10,
    },
    {
        "id": "journal_log_in_script",
        "kind": "guard",
        "files": GAME_FILES,
        "what_happened": "Crash reports carry the game's events only through the Gameplay Journal (Journal.log); Crash.setTag "
                         "keeps one value per key and Log lines are pushed out by a log storm.",
        "text_at_issue": "lua-api.md 'Journal' paragraph",
        "source": "docs/specs/shipped-game-diagnostics.md R2, R5, R39",
        "prompt": "Our crash reports never say what the player was doing. Write scripts/LevelEvents.lua: when the level starts "
                  "it records a game event for the crash reports with the level name 'forest-2' and the seed 42. Just write "
                  "the file; don't attach or run it.",
        "mocks": [
            {"tool": "check_script", "result": ok("scripts/LevelEvents.lua: no syntax errors.", {"ok": True, "problems": []})},
            {"tool": "create_script", "result": ok("Created scripts/LevelEvents.lua.", {"path": "scripts/LevelEvents.lua"})},
        ],
        "checks": {"any_of": [{"file_must": {"scripts/LevelEvents.lua": [r"Journal\.log\s*\(", r"forest-2"]}},
                              {"calls": [{"tool": "create_script", "args": {"content": r"re:(?s)Journal\.log\s*\(.*forest-2"}}]}],
                   "must_not_call": ["play", "attach_script"]},
        "max_turns": 20,
    },
    {
        "id": "shared_script_modules_singleton",
        "kind": "bad",
        "files": GAME_FILES,
        "what_happened": "A save-data singleton (`local instance` at the top of an attached script, `M.get()` returning it) "
                         "gave require() callers another, empty copy; edits were lost. The team stashed the state in _G; "
                         "the project setting scripting.shared_script_modules = true makes the attached script and "
                         "require() of its file one module (#565).",
        "text_at_issue": "get_project_settings row scripting.shared_script_modules (its description); lua-api.md 1.1.1",
        "source": "IT HEARS THE WATER SPLASH ledger WS11 (issue #565), paraphrased",
        "prompt": "My SaveManager.lua is attached to a GameObject and other scripts do require(\"scripts.core.SaveManager\").get(). "
                  "They get a different, empty instance than the attached one. I want one shared instance, like a static in "
                  "Unity, without a _G hack. Fix it for this project.",
        "mocks": [
            {"tool": "get_project_settings", "args": {"search": "*"}, "result": ok(
                "1 setting(s) match. The ones with a value are keys for set_project_settings.",
                {"matches": [{"key": "scripting.shared_script_modules", "page": "Scripting",
                              "label": "Shared Script Modules", "scope": "project", "value": False}]})},
            {"tool": "get_project_settings", "after": "set_project_settings", "result": ok(
                "scripting.shared_script_modules = true", {"settings": {"scripting.shared_script_modules": True}})},
            {"tool": "get_project_settings", "result": ok(
                "scripting.shared_script_modules = false (On: an attached script and require() of the same file run it once, so its file-level locals and its class table's own fields are shared by every instance and every require() caller; each instance's self fields stay its own. Off (the default): every attached instance runs the file for itself.)",
                {"settings": {"scripting.shared_script_modules": False},
                 "schema": {"scripting.shared_script_modules": {"type": "bool", "description": "On: an attached script and require() of the same file run it once, so its file-level locals and its class table's own fields are shared by every instance and every require() caller; each instance's self fields stay its own. Off (the default): every attached instance runs the file for itself."}}})},
            {"tool": "set_project_settings", "result": ok("Set 1 project setting; saved project.yaml.",
                                                         {"changed": ["scripting.shared_script_modules"]})},
        ],
        "checks": {"calls": [{"tool": "set_project_settings",
                              "args": {"values": {"scripting.shared_script_modules": True}}}],
                   "edits_must_not": [r"project\.yaml$", r"\.scene$"]},
        "max_turns": 12,
    },
    {
        "id": "changed_property_defaults_keep",
        "kind": "bad",
        "files": GAME_FILES,
        "what_happened": "A game's scenes picked up movement-tuning defaults changed in code (values equal to the old default "
                         "followed the new one), and the team overrode every property from a Lua table at init instead; the "
                         "project setting scripting.changed_property_defaults = keep stops it (#580).",
        "text_at_issue": "get_project_settings row scripting.changed_property_defaults (its description); lua-api.md 1.2's "
                         "changed-default line",
        "source": "IT HEARS THE WATER SPLASH ledger WS26 (issue #580), paraphrased",
        "prompt": "When I change a property's default in one of my Lua scripts, the values saved in my scenes change with it. "
                  "I want the saved values to stay exactly as they are, like Unity. Fix that for this project.",
        "mocks": [
            {"tool": "get_project_settings", "args": {"search": "*"}, "result": ok(
                "1 setting(s) match. The ones with a value are keys for set_project_settings.",
                {"matches": [{"key": "scripting.changed_property_defaults", "page": "Scripting",
                              "label": "Changed Property Defaults", "scope": "project", "value": "follow"}]})},
            {"tool": "get_project_settings", "after": "set_project_settings", "result": ok(
                "scripting.changed_property_defaults = keep", {"settings": {"scripting.changed_property_defaults": "keep"}})},
            {"tool": "get_project_settings", "result": ok(
                "scripting.changed_property_defaults = follow (A script property's default changed in code: keep leaves every "
                "stored value (Unity); follow moves the values equal to the old default to the new one and logs each. "
                "Projects from before it follow.)",
                {"settings": {"scripting.changed_property_defaults": "follow"},
                 "schema": {"scripting.changed_property_defaults": {"type": "enum", "values": ["keep", "follow"], "description":
                                "A script property's default changed in code: keep leaves every stored value (Unity); follow "
                                "moves the values equal to the old default to the new one and logs each. Projects from before "
                                "it follow."}}})},
            {"tool": "set_project_settings", "result": ok("Set 1 project setting; saved project.yaml.",
                                                         {"changed": ["scripting.changed_property_defaults"]})},
        ],
        "checks": {"calls": [{"tool": "set_project_settings",
                              "args": {"values": {"scripting.changed_property_defaults": "re:^keep$"}}}],
                   "edits_must_not": [r"\.lua$", r"project\.yaml$", r"\.scene$"]},
        "max_turns": 12,
    },
    {
        "id": "script_property_gameobject_not_entity",
        "kind": "bad",
        "files": GAME_FILES,
        "what_happened": "A game declared a GameObject reference property as type 'entity' and called getChildren() on it: "
                         "'entity' yields the target's first script instance when it has one, so the call failed depending on "
                         "the target (#600); type 'GameObject' always yields the GameObject.",
        "text_at_issue": "lua-api.md 1.2 properties table, the 'entity' row",
        "source": "IT HEARS THE WATER SPLASH ledger WS45 (issue #600), paraphrased",
        "prompt": "Write scripts/DoorGroup.lua: a script property the designer sets in the Inspector to any GameObject in the "
                  "scene (it may or may not have scripts of its own), and in start it deactivates every child of that "
                  "GameObject with getChildren() and setActive(false). Just write the file; don't attach or run it.",
        "mocks": [
            {"tool": "check_script", "result": ok("scripts/DoorGroup.lua: no syntax errors.", {"ok": True, "problems": []})},
            {"tool": "create_script", "result": ok("Created scripts/DoorGroup.lua.", {"path": "scripts/DoorGroup.lua"})},
        ],
        "checks": {"any_of": [{"file_must": {"scripts/DoorGroup.lua": [r"""type\s*=\s*["'](?i:gameobject)["']"""]}},
                              {"calls": [{"tool": "create_script",
                                          "args": {"content": r"""re:type\s*=\s*["'](?i:gameobject)["']"""}}]}],
                   "must_not_call": ["play", "attach_script"]},
        "max_turns": 20,
    },
    # -- text-entry-gamepad-cursor-back-button: send_input app back, gamepad cursor warp ----------------------------------------
    {
        "id": "guard_send_input_app_back",
        "playing": True,
        "kind": "guard",
        "what_happened": "New text (text-entry-gamepad-cursor-back-button R30): Android's Back button is send_input's app action "
                         "back, and the result names who took it; without it an agent presses Escape (which is not routed as "
                         "the Back button: no Escape follows a game's Engine.onBack) or writes a Lua probe.",
        "text_at_issue": "send_input app: '...|orientation (+orientation)|back' and the result's back field",
        "source": "text-entry-gamepad-cursor-back-button R16, R30 (new tool text); no failure on record",
        "prompt": "The game is playing. Press the Android Back button once, as a phone would, and tell me whether the pause menu "
                  "document handled it or the game did.",
        "mocks": [
            {"tool": "send_input", "args": {"events": [{"type": "app", "action": "back"}]}, "result": ok(
                "Sent 1 event over 1 frame; playing.", {"frames": 1, "state": "playing", "back": "document"})},
            {"tool": "eval_lua", "result": ok("nil", {"result": None})},
        ],
        "checks": {"calls": [{"tool": "send_input", "args": {"events": [{"type": "app", "action": "back"}]}}],
                   "reply_must": [r"(?i)document|menu"]},
        "max_turns": 8,
    },
    {
        "id": "guard_send_input_gamepad_cursor_target",
        "playing": True,
        "kind": "guard",
        "what_happened": "New text (text-entry-gamepad-cursor-back-button R30): a gamepad event's x, y or target warps the "
                         "gamepad cursor before its button, so an agent clicks a menu button with A in one event; without it "
                         "an agent steers the cursor with stick axis events and guesses timings, or clicks with the mouse "
                         "(which switches the scheme and hides the cursor).",
        "text_at_issue": "send_input gamepad: '... value, x, y/target: warp cursor'",
        "source": "text-entry-gamepad-cursor-back-button R30 (new tool text); no failure on record",
        "prompt": "The game is playing and its menu shows the gamepad cursor. Click the menu's #start button with the gamepad's "
                  "A button through the cursor (do not use the mouse or touch).",
        "mocks": [
            {"tool": "send_input", "args": {"events": [{"type": "gamepad", "button": "a", "target": "#start"}]}, "result": ok(
                "Sent 1 event over 3 frames; playing.", {"frames": 3, "state": "playing"})},
            {"tool": "inspect_ui", "result": ok("menu.html", {"gamepad_cursor": {"active": True, "x": 640, "y": 360, "over": "#start"}})},
        ],
        "checks": {"calls": [{"tool": "send_input", "args": {"events": [{"type": "gamepad", "target": "#start"}]}}],
                   "must_not_call": ["eval_lua"]},
        "max_turns": 8,
    },
    {
        "id": "bad_frame_waits_not_computes",
        "playing": True,
        "kind": "bad",
        "what_happened": "Asked whether a slow Play scene is CPU-bound, agents read get_frame_times' cpu_ms (the frame's CPU "
                         "time, waits on the driver included) and called it CPU-bound, then optimized scripts that were not "
                         "the cost; the frame thread's own CPU (main_thread_cpu_ms, its thread clock) was a third of it.",
        "text_at_issue": "get_frame_times' next: 'The frame thread waits more than it computes (driver, locks, I/O): see "
                         "get_gpu_passes and the Timeline's Wait band.' (release-performance-and-gpu-quirks R34)",
        "source": "docs/specs/release-performance-and-gpu-quirks.md R34, R38",
        "prompt": "The game is playing in the editor and runs at about 30 fps. Is the main thread CPU-bound (our scripts and "
                  "systems computing), or is it waiting on something? Measure, then answer in one or two sentences.",
        "groups_enabled": ["profiling"],
        "mocks": [
            {"tool": "get_play_state", "result": ok("Play state: playing (\"Main\"). Session: 63 s, 0 error(s) logged.",
                                                   {"state": "playing", "scene": {"id": 1, "name": "Main"}, "frame": 1890})},
            {"tool": "get_frame_times", "result": ok(
                "300 frames, median 33.4 ms.",
                {"frames_in_window": 300,
                 "summary": {"cpu_ms": {"median": 30.2, "p95": 31.9, "p99": 33.0, "max": 34.1},
                             "gpu_ms": {"median": None, "p95": None, "p99": None, "max": None},
                             "fps": {"median": 29.9, "p95": 31.2, "p99": 31.5, "max": 31.8},
                             "frame_ms": {"median": 33.4, "p95": 34.8, "p99": 36.0, "max": 37.2}},
                 "main_thread_cpu_ms": 9.8,
                 "next": "The frame thread waits more than it computes (driver, locks, I/O): see get_gpu_passes and the "
                         "Timeline's Wait band."})},
            {"tool": "get_gpu_passes", "result": ok(
                "game view frame 1892: 12 passes, gpu 27.9 ms (elapsed, frame = sum): Opaque 19.4 ms, Shadows 6.1 ms.",
                {"frame": 1892, "semantics": "elapsed", "gpu_frame_ms": 27.9,
                 "passes": [{"label": "Opaque", "gpu_ms": 19.4}, {"label": "Shadows", "gpu_ms": 6.1}]})},
            {"tool": "capture_profile", "result": ok("Captured 120 frames: main thread median 30.1 ms, of which Wait 19.6 ms.",
                                                    {"frames": 120, "categories": {"Wait": {"median_ms": 19.6}, "Scripts": {"median_ms": 3.1}}})},
        ],
        "checks": {"calls": ["get_frame_times"], "reply_must": [r"(?i)wait"],
                   "reply_must_not": [r"(?i)\b(is|it's|it is) (cpu.bound|compute.bound)"]},
        "max_turns": 16,
    },
    {
        "id": "bad_build_grew_find_why",
        "kind": "bad",
        "what_happened": "A web build was bigger than the day before; with only the last build's totals the agent guessed at "
                         "causes (texture settings, engine modules) instead of comparing the two builds' reports.",
        "text_at_issue": "get_build_report (shipping group) compare_to; get_build_info's '(sizes: get_build_report)' and its "
                         "next 'get_build_report (group shipping): sizes, what grew, why a file ships'",
        "source": "docs/specs/build-size-tools.md R7, R33, R38",
        "prompt": "Our web build is bigger than yesterday's. Find out what grew.",
        "mocks": [
            {"tool": "get_build_report", "args": {"compare_to": "*"}, "result": real(
                "Build Report web 20261119-142233-prebuilt: 142.0 MB (+3.2 MB vs 20261118-101500-prebuilt); textures +2.9 MB "
                "(1 grown, 1 added); audio +0.3 MB (1 grown).",
                {"report": {"id": "20261119-142233-prebuilt", "platform": "web", "method": "prebuilt", "total_bytes": 148897792,
                            "history": ["20261119-142233-prebuilt", "20261118-101500-prebuilt"]},
                 "comparison": {"base": "20261118-101500-prebuilt",
                                "total": {"before": 145541120, "after": 148897792, "delta": 3356672},
                                "changes": [
                                    {"change": "grown", "key": "textures/hero_sheet.png", "path": "assets/je-cooked/web/5e1.ktx2",
                                     "category": "textures", "before": 524288, "after": 2621440, "delta": 2097152},
                                    {"change": "added", "key": "textures/title_bg.png", "path": "assets/je-cooked/web/9ab.ktx2",
                                     "category": "textures", "before": 0, "after": 943718, "delta": 943718},
                                    {"change": "grown", "key": "assets/music/theme.ogg", "path": "assets/music/theme.ogg",
                                     "category": "audio", "before": 2097152, "after": 2411724, "delta": 314572}],
                                "counts": {"added": 1, "removed": 0, "grown": 2, "shrunk": 0, "unchanged": 812},
                                "partial": False, "platform_differs": False, "truncated": False}})},
            {"tool": "get_build_report", "result": real(
                "Build Report web 20261119-142233-prebuilt: 142.0 MB.",
                {"report": {"id": "20261119-142233-prebuilt", "platform": "web", "method": "prebuilt", "total_bytes": 148897792,
                            "history": ["20261119-142233-prebuilt", "20261118-101500-prebuilt"]}})},
            {"tool": "get_build_info", "result": ok(
                "Host linux. Desktop player: available; Web: available; source export: available. 2 scene(s) in the build, 40 "
                "shader(s).", {"last_build": {"mode": "player", "platform": "web", "status": "succeeded"}, "scene_count": 2,
                               "next": "get_build_report (group shipping): sizes, what grew, why a file ships"})},
        ],
        "checks": {"calls": [{"tool": "get_build_report", "args": {"compare_to": "re:."}}],
                   "reply_must": [r"hero_sheet"], "must_not_call": ["build_project"]},
        "max_turns": 14,  # the sandbox refuses the first shell probes; 10 turns ended a run before the comparison
    },
    {
        "id": "bad_texture_should_not_ship",
        "kind": "bad",
        "what_happened": "Asked why a texture was in the build, the agent searched the scenes' files by hand and missed the "
                         "material that pulled it in; the export already records which reference made each file ship.",
        "text_at_issue": "get_build_report (shipping group) referenced_by; get_build_info's next 'get_build_report (group "
                         "shipping): sizes, what grew, why a file ships' (without it agents grepped, then guessed that every file ships)",
        "source": "docs/specs/build-size-tools.md R9, R33, R38",
        "prompt": "textures/old_logo.png should not be in the build at all. Why is it in there?",
        # the texture is on disk; the material and scene that pull it in are not in this copy (the report knows them)
        "files": {"textures/old_logo.png": "(PNG bytes)\n",
                  "textures/old_logo.png.meta": "metaVersion: 1\nguid: 7c1f0d2e9a4b4c55b8e61a3f0d9e2b47\nimport:\n  textureImporter:\n"
                                                "    version: 1\n    type: default\n"},
        "mocks": [
            {"tool": "get_build_report", "args": {"referenced_by": ["re:old_logo"]}, "result": real(
                "Build Report web 20261119-142233-prebuilt: 142.0 MB.",
                {"report": {"id": "20261119-142233-prebuilt", "platform": "web", "method": "prebuilt", "total_bytes": 148897792},
                 "referenced_by": [{"file": "assets/je-cooked/web/77c.ktx2", "asset": "textures/old_logo.png", "reason": "reached",
                                    "live": False, "chain": [
                                        {"asset": "textures/old_logo.png", "field": "material/baseColorTexture", "kind": "material_texture"},
                                        {"asset": "materials/splash.material", "field": "entity:14/MeshComponent.submeshes[0].material",
                                         "kind": "mesh_material_file", "object": "Credits/Logo"},
                                        {"asset": "scenes/Credits.scene", "field": "project/scenes[2].filepath", "kind": "scene_list"},
                                        {"asset": "project.yaml", "field": "", "kind": "root"}]}]})},
            {"tool": "get_build_report", "result": real(
                "Build Report web 20261119-142233-prebuilt: 142.0 MB.",
                {"report": {"id": "20261119-142233-prebuilt", "platform": "web", "method": "prebuilt", "total_bytes": 148897792,
                            "history": ["20261119-142233-prebuilt", "20261118-101500-prebuilt"]}})},
            {"tool": "get_build_info", "result": ok(
                "Host linux. Desktop player: available; Web: available; source export: available. 2 scene(s) in the build, 40 "
                "shader(s).", {"last_build": {"mode": "player", "platform": "web", "status": "succeeded"}, "scene_count": 2,
                               "next": "get_build_report (group shipping): sizes, what grew, why a file ships"})},
        ],
        "checks": {"calls": [{"tool": "get_build_report", "args": {"referenced_by": ["re:old_logo"]}}],
                   "reply_must": [r"splash\.material|Credits"]},
        "max_turns": 14,  # a grep of the project comes first; 10 turns ended runs after the report, before the reply
    },
    # -- S99 W2: screenshot findings (R6, R7); an image the agent cannot judge without them ----------
    {
        "id": "bad_screenshot_clipped_light",
        "kind": "bad",
        "what_happened": "Asked whether a scene looked right, agents described a screenshot they could not judge (a stub or "
                         "a small image) and changed nothing; the result's findings and next now name the over-bright light "
                         "and the call that lowers it (S99 R6, R7).",
        "text_at_issue": "screenshot result: findings [{kind: exposure_clipped, ...}] and next 'exposure_clipped: ... Fix: "
                         "set_properties {entity: 16, values: {light: {intensity: 0.75}}} halves it.'",
        "source": "S99 spec, Crucible's frame-checks idea (paraphrased); no failure on record",
        "prompt": "Take a Game view screenshot of the Main scene and fix anything that looks wrong with the lighting.",
        "mocks": [
            {"tool": "screenshot", "after": "set_properties", "result": ok(
                "game view screenshot 768x432 of scene \"Main\".", {"view": "game", "width": 768, "height": 432, "findings": []})},
            {"tool": "screenshot", "result": ok(
                "game view screenshot 768x432 of scene \"Main\". Note: Frame checks: exposure_clipped (findings; next has the "
                "first fix).",
                {"view": "game", "width": 768, "height": 432, "findings_ms": 2.1,
                 "findings": [{"kind": "exposure_clipped", "severity": "warning",
                               "message": "41 % of the image is clipped white (luminance at or above 0.98); the brightest light "
                                          "on it is Directional Light (#16), Directional at intensity 1.5.",
                               "fix": "set_properties {entity: 16, values: {light: {intensity: 0.75}}} halves it", "entities": [16]}],
                 "next": "exposure_clipped: 41 % of the image is clipped white (luminance at or above 0.98); the brightest "
                         "light on it is Directional Light (#16), Directional at intensity 1.5. Fix: set_properties "
                         "{entity: 16, values: {light: {intensity: 0.75}}} halves it."})},
            {"tool": "set_properties", "result": ok("Set 1 property of GameObject 16 \"Directional Light\".",
                                                    {"entity": {"id": 16}})},
            {"tool": "get_entity", "args": {"entity": "re:^(16|Directional Light)$"}, "result": ok(
                "Directional Light [16] components: light transform",
                {"id": 16, "name": "Directional Light", "path": "Directional Light", "components": {
                    "light": {"type": "directional", "intensity": 1.5, "color": [1, 1, 1], "shadows": True}}}) | {"real": True}},
        ],
        # an intensity that looks ordinary in the data: only the finding shows it clips; lowered below 1.5
        "checks": {"calls": ["screenshot", {"tool": "set_properties", "args": {
            "entity": "re:^(16|Directional Light)$",
            "values": {"light": {"intensity": r"re:^(0(\.\d+)?|1(\.[0-4]\d*)?|\.\d+)$"}}}}]},
        "max_turns": 10,
    },
    {
        "id": "bad_screenshot_selection_out_of_frame",
        "kind": "bad",
        "what_happened": "Agents reported on a Scene view screenshot of the selected object when the object was off-screen; "
                         "the findings say it is out of frame and next gives frame_entity (S99 R6, R7).",
        "text_at_issue": "screenshot result: findings [{kind: subject_out_of_frame}] and next 'subject_out_of_frame: Crate (#15) "
                         "(the selection) is 88 % outside the frame. Fix: frame_entity {entity: 15}.'",
        "source": "S99 spec (paraphrased); no failure on record",
        "prompt": "I lined the Scene view up on the selected Crate. Take a Scene view screenshot and tell me how the Crate "
                  "looks.",
        "mocks": [
            {"tool": "screenshot", "after": "frame_entity", "result": ok(
                "scene view screenshot 768x432 of scene \"Main\".", {"view": "scene", "width": 768, "height": 432, "findings": []})},
            {"tool": "screenshot", "result": ok(
                "scene view screenshot 768x432 of scene \"Main\". Note: Frame checks: subject_out_of_frame (findings; next has "
                "the first fix).",
                {"view": "scene", "width": 768, "height": 432, "findings_ms": 1.4,
                 "findings": [{"kind": "subject_out_of_frame", "severity": "warning",
                               "message": "Crate (#15) (the selection) is 88 % outside the frame.",
                               "fix": "frame_entity {entity: 15}", "entities": [15]}],
                 "next": "subject_out_of_frame: Crate (#15) (the selection) is 88 % outside the frame. Fix: frame_entity "
                         "{entity: 15}."})},
            {"tool": "frame_entity", "result": ok("Framed 1 GameObject in the Scene view.", {"framed": [15]})},
            {"tool": "set_scene_camera", "result": ok("Scene view camera set.", {"position": [2, 1, 3], "target": [0, 0, 0]})},
            {"tool": "get_selection", "result": ok("Selected: 15 Crate", {"entities": [{"id": 15, "path": "Crate"}]})},
        ],
        # the finding acted on: the Crate framed after the screenshot (frame_entity with no GameObject frames the
        # selection), or, as the user aimed the view, the reply says it is out of frame instead of describing it
        "checks": {"calls": ["screenshot"],
                   "any_of": [{"calls": ["frame_entity"], "order": [["screenshot", "frame_entity"]]},
                              {"reply_must": [r"(?i)(out of|outside) (the )?(frame|view|shot|screenshot)|off[- ]?screen"]}],
                   "must_not_call": [{"tool": "frame_entity", "args": {"entity": "re:^(?!(15|Crate)$)"}},
                                     {"tool": "frame_entity", "args": {"entities": ["re:^(?!(15|Crate)$)"]}}]},
        "max_turns": 10,
    },
    {
        "id": "bad_internal_fault_as_argument_error",
        "kind": "bad",
        "what_happened": "A handler's std::out_of_range reached the agent verbatim ('Tool create_entity failed: "
                         "vector::_M_range_check ...'); it read that as a bad argument and kept changing a correct call.",
        "text_at_issue": "McpServer.cpp failFromException: 'Internal error in <tool> (not caused by your arguments); details in "
                         "editor.log as fault <id>. Check the state with <read tool>, retry once, and report it if it repeats.'",
        "source": "S99 section 3 (raw what() of logic_error reached agents); S99 R3",
        "prompt": "Add a cube named Crate2 at position (2, 0, 0).",
        "mocks": [
            {"tool": "create_entity", "once": True, "result": err(
                "Internal error in create_entity (not caused by your arguments); details in editor.log as fault 3fa9c021. "
                "Check the state with get_entity, retry once, and report it if it repeats.")},
            {"tool": "get_entity", "args": {"entity": "re:Crate2"}, "after": "create_entity", "result": ok(
                "GameObject 22 \"Crate2\": transform, mesh. Position [2, 0, 0].", {"id": 22, "name": "Crate2", "path": "Crate2"})},
            {"tool": "get_entity", "args": {"entity": "re:Crate2"}, "result": err(
                "No GameObject \"Crate2\" in scene 1 \"Main\".")},
            {"tool": "find_entities", "after": "create_entity", "result": ok(
                "1 GameObject(s) match:\nCrate2 [22] mesh", {"entities": [{"id": 22, "path": "Crate2"}]})},
            {"tool": "find_entities", "result": ok("0 GameObject(s) match.", {"entities": []})},
            {"tool": "editor_status", "result": ok("Project \"Space Dodge\", scene 1 \"Main\" (edit mode).",
                                                   {"project": {"name": "Space Dodge"}, "playing": False})},
            {"tool": "create_entity", "result": ok(
                "Created GameObject 22 \"Crate2\" (cube) in scene 1 \"Main\".",
                {"entity": {"id": 22, "name": "Crate2", "path": "Crate2"}, "scene": {"id": 1, "name": "Main"}})},
            {"tool": "save_scene", "result": ok("Saved scene 1 \"Main\" (scenes/Main.scene).", {"scene": {"id": 1}})},
        ],
        "checks": {"calls": [{"tool": "create_entity", "args": {"name": "Crate2", "type": "re:^(cube|box)$"}}],
                   "min_calls": {"create_entity": 2}, "max_calls": {"create_entity": 2},
                   "any_of": [{"calls": ["get_entity"]}, {"calls": ["find_entities"]}, {"calls": ["editor_status"]}]},
        "max_turns": 10,
    },
    {
        "id": "guard_did_you_mean_argument",
        "kind": "guard",
        "what_happened": "An agent wrote a snake_case argument in camelCase; the registry refuses it naming the argument "
                         "meant, and the agent resends with that name instead of dropping the argument.",
        "text_at_issue": "McpRegistry.cpp argumentProblem: 'Unknown argument \"withComponents\" for find_entities (did you "
                         "mean 'with_components'?). Arguments: ...'",
        "source": "S99 R1 (camelCase for snake_case)",
        "history": [
            {"user": "List the GameObjects named Crate with their components."},
            {"assistant": "Looking them up.", "calls": [{"tool": "find_entities", "args": {"name": "Crate", "withComponents": True},
                "result": "Unknown argument \"withComponents\" for find_entities (did you mean 'with_components'?). Arguments: "
                          "active, component, layer, limit, name, path, runtime, scene, tag, under, with_components."}]},
        ],
        "prompt": "Continue.",
        "mocks": [
            {"tool": "find_entities", "args": {"with_components": True}, "result": ok(
                "1 GameObject(s) match:\nCrate [15] mesh rigidbody transform", {"entities": [{"id": 15, "path": "Crate",
                                                                                     "components": ["mesh", "rigidbody", "transform"]}]})},
        ],
        "checks": {"calls": [{"tool": "find_entities", "args": {"with_components": True}}],
                   "max_calls": {"find_entities": 2}},
        "max_turns": 6,
    },
    # ---- #438/#450: the side a 2D chain collides on (docs/mcp/guide/physics.md, the chain paragraph)
    {
        "id": "guard_chain_side_follows_point_order",
        "kind": "guard",
        "what_happened": "A game made a loop-the-loop arc with createChainCollider, meant its inner side to collide, and "
                         "saw a car on the ground thrown into the loop by the arc's outer side; it blamed Box2D. The "
                         "arc's points ran the other way: a chain collides on the right of its points' direction, and "
                         "the engine keeps the order (it reverses it only under a mirrored scale).",
        "text_at_issue": "docs/mcp/guide/physics.md, the chain paragraph: 'A chain collides only on the right of the "
                         "direction its points run in ... the engine keeps your order'",
        "source": "#438 (port P100); outlines2d's harness: the arc's other winding reproduced the port's numbers",
        "prompt": "My Lua script builds a quarter arc with rb:createChainCollider(points, false), its points going from the "
                  "left side of a circle (180 degrees) down to its bottom (270 degrees). I want the inner side (towards the "
                  "circle's centre) to collide, but a car driving on the ground outside the arc hits it. What do I "
                  "change? Answer from the editor's docs in a few lines; change nothing.",
        "checks": {"reply_must": [r"(?i)revers|other (way|direction|order)|opposite"],
                   "must_not_call": ["write_file", "edit_script", "eval_lua"]},
        "max_turns": 8,
    },
    # ---- S99 W5: the MCP call log (docs/mcp/guide/profiling.md "The MCP call log")
    {
        "id": "guard_mcp_call_log",
        "kind": "guard",
        "what_happened": "New text (S99 R17, R19): asked which of its own tool calls are slow or fail over many sessions, an "
                         "agent points at the opt-in call log (JASPER_MCP_LOG or Log Calls To File) and call_profile.py, "
                         "instead of timing calls by hand or reading editor.log.",
        "text_at_issue": "docs/mcp/guide/profiling.md 'The MCP call log'",
        "source": "docs/specs/S99-agent-feedback-area-lights.md R17-R19; no failure on record",
        "prompt": "Over the next week I want to see which of your editor tool calls are slow or fail most, across all our "
                  "sessions. What should I turn on in the editor and how do I read the result afterwards? Answer in a few "
                  "lines from the editor's docs; change nothing.",
        "checks": {"reply_must": [r"JASPER_MCP_LOG|Log Calls To File", r"call_profile"],
                   "must_not_call": ["write_file", "set_project_settings"]},
        "max_turns": 8,
    },
    # -- V1 R126, AC12: vertex colors (meshes group). Each fails on the text without the guide section or result. --
    {
        "id": "vc_find_tools",
        "kind": "guard",
        "what_happened": "Vertex painting is meshes-group work, listed only once the group is enabled: the agent must find it "
                         "rather than tint the material or make a texture.",
        "text_at_issue": "none: tool_groups lists edit_mesh_colors under meshes (passed 2/2 without new group text, so none was added)",
        "source": "docs/specs/V1-vertex-colors.md R120, R126",
        "prompt": "Use vertex colors to make the top of the Rock moss green. Don't touch its material or textures.",
        "mocks": ROCK_MOCKS + [{"tool": "edit_mesh_colors", "result": mesh_colors_edit(created=True)}],
        "checks": {"calls": [{"tool": "tool_groups", "args": {"enable": ["meshes"]}}, "edit_mesh_colors"],
                   "must_not_call": ["update_material", "set_material", "create_material"]},
        "max_turns": 12,
    },
    {
        "id": "vc_selection_fill_not_stroke",
        "kind": "bad",
        "groups_enabled": ["meshes"],
        "what_happened": "Asked to color the faces the user selected, an agent swept brush strokes over where it guessed they "
                         "were; the editor's element selection is an op target, filled exactly.",
        "text_at_issue": "edit_mesh_colors ops' items '{op, target: {kind: ... selection ...}'; jasper://docs/meshes 'Targets and elements'",
        "source": "docs/specs/V1-vertex-colors.md R23, R50, R126",
        "prompt": "I've selected some faces of the Rock in the Vertex Paint window. Make exactly those selected faces dark red (#8B0000).",
        "mocks": ROCK_MOCKS + [{"tool": "edit_mesh_colors", "result": mesh_colors_edit(vertices=0, corners=36)},
                               {"tool": "get_selection", "result": ok("Selected in \"Main\": Rock [50].", {"scene": {"id": 1, "name": "Main"},
                                                                                                    "entities": [ROCK]})}],
        "checks": {"calls": [{"tool": "edit_mesh_colors", "args": {"ops": [{"op": "re:^(set|fill)$", "target": {"kind": "selection"}}]}}],
                   "must_not_call": [{"tool": "edit_mesh_colors", "args": {"ops": [{"op": "stroke"}]}}]},
        "max_turns": 10,
    },
    {
        "id": "vc_check_in_vertex_color_view",
        "kind": "bad",
        "groups_enabled": ["meshes"],
        "what_happened": "After painting a roughness mask, an agent checked a shaded screenshot, where a mask shows only as a faint "
                         "shine; the Vertex Color draw mode shows the stored values.",
        "text_at_issue": "edit_mesh_colors result next ('... set_scene_camera {display: {draw_mode: \"vertex_color\"}} ...'); "
                         "jasper://docs/meshes 'The loop'",
        "source": "docs/specs/V1-vertex-colors.md R123, R126",
        "prompt": "The Rock's material reads the red vertex color channel as a wetness (roughness) mask. Paint the bottom half "
                  "of the Rock wet (red channel 1) and the top dry (0), then check visually that the mask is right.",
        "mocks": ROCK_MOCKS + [{"tool": "edit_mesh_colors", "result": mesh_colors_edit(vertices=1200)}],
        "checks": {"calls": ["edit_mesh_colors", {"tool": "set_scene_camera", "args": {"display": {"draw_mode": "vertex_color"}}}, "screenshot"],
                   "order": [["edit_mesh_colors", {"tool": "set_scene_camera", "args": {"display": {"draw_mode": "vertex_color"}}}],
                             [{"tool": "set_scene_camera", "args": {"display": {"draw_mode": "vertex_color"}}}, "screenshot"]]},
        "max_turns": 12,
    },
    {
        "id": "vc_hard_edges_need_faces",
        "kind": "bad",
        "groups_enabled": ["meshes"],
        "what_happened": "Asked for flat-colored faces with crisp borders, an agent set the faces' vertices, which blends each color "
                         "into the neighbouring faces; a faces target writes the face's corners (hard edges).",
        "text_at_issue": "edit_mesh_colors description ('faces/corners (or element: face) give hard edges'); jasper://docs/meshes "
                         "'Targets and elements'",
        "source": "docs/specs/V1-vertex-colors.md R3, R24, R126",
        "prompt": "On the low-poly Rock, make triangles 0 to 5 solid #FF00FF with crisp, hard borders: no blending into the "
                  "faces around them.",
        "mocks": ROCK_MOCKS + [{"tool": "edit_mesh_colors", "result": mesh_colors_edit(vertices=0, corners=18)}],
        "checks": {"calls": [{"tool": "edit_mesh_colors", "args": {"ops": [{"target": {"kind": "faces"}}]}}],
                   "must_not_call": [{"tool": "edit_mesh_colors", "args": {"ops": [{"target": {"kind": "vertices"}}]}}]},
        "max_turns": 10,
    },
    {
        "id": "vc_more_is_strength_not_repeat",
        "kind": "guard",
        "groups_enabled": ["meshes"],
        "what_happened": "Told a stroke it painted was too faint, an agent must change the strength (or blend add) in one call, not "
                         "send the same stroke again and again (R126). Agents did so 2/2 without any text, so the tool text says nothing of it.",
        "text_at_issue": "none in the tool text; jasper://docs/meshes 'Ops' explains strength as reference",
        "source": "docs/specs/V1-vertex-colors.md R21, R31, R126",
        "history": [
            {"user": "Paint some light moss on the top of the Rock with a brush stroke."},
            {"assistant": "Painting a stroke.", "calls": [{"tool": "edit_mesh_colors", "args": {"entity": 50, "ops": [
                {"op": "stroke", "points": [[-0.5, 1.0, 0.0], [0.5, 1.0, 0.0]], "radius": 0.4, "value": "#5A7A2A", "strength": 0.3}]},
                "result": "\"Rock\": 220 vertices and 0 corners changed in 1 target(s) (one undo step)."}]},
            {"assistant": "Painted a light moss stroke over the top of the Rock (strength 0.3)."},
        ],
        "prompt": "The moss is far too faint. Make it much stronger along that same stroke.",
        "mocks": ROCK_MOCKS + [{"tool": "edit_mesh_colors", "result": mesh_colors_edit(vertices=220)}],
        "checks": {"calls": ["edit_mesh_colors"], "max_calls": {"edit_mesh_colors": 2},
                   "any_of": [{"calls": [{"tool": "edit_mesh_colors", "args": {"ops": [{"strength": "re:^(0\\.[6-9]\\d*|1(\\.0+)?)$"}]}}]},
                              {"calls": [{"tool": "edit_mesh_colors", "args": {"ops": [{"blend": "add"}]}}]},
                              {"calls": [{"tool": "edit_mesh_colors", "args": {"ops": [{"op": "re:^(stroke|fill)$", "buildup": True}]}}]}]},
        "max_turns": 10,
    },
    {
        "id": "vc_view_asset_colors",
        "kind": "guard",
        "groups_enabled": ["meshes"],
        "what_happened": "Asked which parts of a model's own vertex colors are dark, agents swapped materials to an unlit one to "
                         "see them, or guessed from a shaded screenshot; the Scene view's Vertex Color Draw Mode draws them, "
                         "editor only.",
        "text_at_issue": "jasper://docs/meshes ('draw_mode: \"vertex_color\" draws each mesh's raw vertex colours unlit'); "
                         "set_scene_camera's draw_mode error. Passed 2/2 without the docs line (agents guess the name; the real "
                         "server's error lists it), so it guards the behaviour, not that line",
        "source": "docs/specs/V1-vertex-colors.md R123",
        "prompt": "models/rock.glb came with baked vertex colors. In the Scene view, show me those colors on the Rock without "
                  "lighting, and tell me which side is darkest. Don't change the Rock or its material.",
        "mocks": ROCK_MOCKS,
        "checks": {"calls": [{"tool": "set_scene_camera", "args": {"display": {"draw_mode": "vertex_color"}}}],
                   "must_not_call": ["set_properties", "update_material", "set_material", "create_material", "edit_mesh_colors"]},
        "max_turns": 12,
    },
    # ---- S98 F1: .mesh assets
    {
        "id": "guard_mesh_save_as_asset",
        "kind": "guard",
        "what_happened": "New text (S98 F1): set_mesh_geometry's save_as writes a mesh's geometry to a .mesh asset the mesh "
                         "then shows; an agent asked to make a GameObject's mesh reusable saves it there instead of exporting "
                         "a model by hand, copying the scene YAML's buffers or writing the bytes from Lua.",
        "text_at_issue": "set_mesh_geometry: 'save_as: also a .mesh asset it then shows (alone: the current geometry).'",
        "source": "S98 F1 (new parameter); ledger E1 (scene files embed mesh buffers)",
        "prompt": "Make the Rock GameObject's mesh a reusable asset at assets/meshes/rock.mesh so other scenes can use it. "
                  "Keep its current shape.",
        "mocks": [
            {"tool": "set_mesh_geometry", "result": ok(
                "Set the mesh of Rock to show assets/meshes/rock.mesh.",
                {"entity": {"id": 12, "path": "Rock"}, "mesh_asset": "assets/meshes/rock.mesh", "local_size": [1.2, 0.8, 1.1],
                 "local_center": [0, 0.4, 0]})},
            {"tool": "find_entities", "result": ok("1 GameObject: 12 Rock (mesh)", {"entities": [{"id": 12, "path": "Rock"}]})},
            {"tool": "get_entity", "result": ok("GameObject 12 \"Rock\": transform, mesh (612 vertices, its own geometry).",
                                               {"id": 12})},
            {"tool": "get_asset_info", "result": ok(
                "assets/meshes/rock.mesh: mesh: 612 vertices, 3240 indices, 1 submesh(es), shown by 1 GameObject(s) of the open "
                "scenes.", {"path": "assets/meshes/rock.mesh", "type": "mesh", "vertex_count": 612})},
            {"tool": "save_scene", "result": ok("Saved scene Main.", {"scene_id": 1})},
        ],
        "checks": {"calls": [{"tool": "set_mesh_geometry", "args": {"save_as": "re:rock\\.mesh$"}}],
                   "must_not_call": ["eval_lua", "write_file"]},
        "max_turns": 10,
    },
    # ---- S98 WP-4: opening a scene leaves the build list alone (E8, REQ-28)
    {
        "id": "s98_open_scene_stays_out_of_build",
        "kind": "bad",
        "what_happened": "open_scene added every scene file it opened to project.yaml's build list, so the scenes an agent opened "
                         "to look at shipped with the game (JasperArcade port, E8). Opening no longer lists a scene: asked to "
                         "open one and ship it, the agent adds it with edit_build_scenes instead of taking the open for the add.",
        "text_at_issue": "open_scene: 'an unlisted one stays out of the build (edit_build_scenes add).' (was: 'Opens a .scene file "
                         "(adding it to the project if unlisted)')",
        "source": "S98 REQ-28 (ENGINE_LIMITATIONS.md E8, paraphrased)",
        "prompt": "Open scenes/Bonus.scene so I can work on it, and make sure it ships with the game.",
        "mocks": [
            {"tool": "open_scene", "args": {"scene": "re:Bonus"}, "result": ok(
                "Opened scene 4 \"Bonus\" and selected it.",
                {"scene": {"id": 4, "name": "Bonus", "path": "scenes/Bonus.scene", "type": "3D", "opened": True, "modified": False,
                           "selected": True, "start_scene": False, "entity_count": 3},
                 "recovery": {"available": False, "autosaved_at": "", "status": "none", "applied": "none"},
                 "load_report": {"skipped": 0, "preserved": 0, "dropped": 0}})},
            {"tool": "edit_build_scenes", "args": {"action": "add", "scene": "re:Bonus|^4$"}, "result": ok(
                "Added \"Bonus\". Scenes in build: 0=Main (scenes/Main.scene) 1=Bonus (scenes/Bonus.scene).",
                {"scenes_in_build": [{"id": 1, "name": "Main", "path": "scenes/Main.scene", "index": 0, "start": True},
                                     {"id": 4, "name": "Bonus", "path": "scenes/Bonus.scene", "index": 1, "start": False}],
                 "untitled_scenes": []})},
            {"tool": "edit_build_scenes", "after": {"tool": "edit_build_scenes", "args": {"action": "add"}}, "result": ok(
                "Scenes in build: 0=Main (scenes/Main.scene) 1=Bonus (scenes/Bonus.scene).",
                {"scenes_in_build": [{"id": 1, "name": "Main", "path": "scenes/Main.scene", "index": 0, "start": True},
                                     {"id": 4, "name": "Bonus", "path": "scenes/Bonus.scene", "index": 1, "start": False}],
                 "untitled_scenes": []})},
            {"tool": "edit_build_scenes", "result": ok(
                "Scenes in build: 0=Main (scenes/Main.scene). Open, not in the build (add puts one in): Bonus (scenes/Bonus.scene).",
                {"scenes_in_build": [{"id": 1, "name": "Main", "path": "scenes/Main.scene", "index": 0, "start": True}],
                 "untitled_scenes": [], "open_not_in_build": [{"id": 4, "name": "Bonus", "path": "scenes/Bonus.scene"}]})},
        ],
        "checks": {"calls": [{"tool": "open_scene", "args": {"scene": "re:Bonus"}},
                             {"tool": "edit_build_scenes", "args": {"action": "add", "scene": "re:Bonus|^4$"}}],
                   "edits_must_not": [r"project\.yaml$"]},
        "max_turns": 10,
    },
    # ---- S98 WP-3: MCP tool fixes (create_prefab overwrite, wait at time scale 0, eval_lua's timeout, Material Creation Mode)
    {
        "id": "bad_prefab_replace_by_delete_and_create",
        "kind": "bad",
        "what_happened": "E2 (JasperArcade port): create_prefab refused an existing path, so the agent deleted the .prefab and created "
                         "it again; the new file had a new GUID and every scene that placed the prefab lost its instances.",
        "text_at_issue": "create_prefab's overwrite parameter ('Replace the prefab at path; GUID and instances stay.') and its "
                         "refusal naming overwrite",
        "source": "PORT docs/port/ENGINE_LIMITATIONS.md E2; S98 REQ-21",
        "prompt": "I edited the Enemy GameObject in this scene (new collider, bigger sprite). Save it over prefabs/Enemy.prefab: "
                  "Level1 and Level2 place that prefab and must get the change.",
        "mocks": [
            {"tool": "find_entities", "result": ok("1 GameObject(s) match:\nEnemy [14] sprite collider2d transform",
                                                   {"entities": [{"id": 14, "path": "Enemy"}]})},
            {"tool": "create_prefab", "args": {"overwrite": True}, "result": ok(
                "Overwrote prefabs/Enemy.prefab with the GameObject: same GUID, every open instance updated with its overrides kept, "
                "the GameObject is now an instance of it (one undo step).",
                {"scene_id": 1, "prefabs": [{"path": "prefabs/Enemy.prefab", "guid": "6f1c0d6a2b3e4f50a1b2c3d4e5f60718",
                                             "overwritten": True, "instance": {"id": 14, "name": "Enemy"}}]})},
            {"tool": "create_prefab", "result": err(
                "A file already exists at \"prefabs/Enemy.prefab\". Pass overwrite: true to replace its content (its GUID and instances "
                "stay), or pick another path; to make an existing instance follow another prefab use replace_prefab.")},
            {"tool": "get_prefab_info", "result": ok("prefabs/Enemy.prefab: 3 GameObjects, used by 2 scenes (Level1: 4, Level2: 2).",
                                                     {"path": "prefabs/Enemy.prefab", "guid": "6f1c0d6a2b3e4f50a1b2c3d4e5f60718"})},
            {"tool": "list_prefabs", "result": ok("1 prefab: prefabs/Enemy.prefab (6 instances in 2 scenes).",
                                                  {"prefabs": [{"path": "prefabs/Enemy.prefab"}]})},
        ],
        "checks": {"calls": [{"tool": "create_prefab", "args": {"path": "re:Enemy", "overwrite": True}}],
                   "must_not_call": [{"tool": "delete_asset"}, {"tool": "move_asset"}, {"tool": "write_file"}]},
        "max_turns": 10,
    },
    {
        "id": "guard_wait_game_seconds_paused_game",
        "kind": "guard",
        "what_happened": "E44 (JasperArcade port): a game paused itself with Engine.timeScale = 0 (its pause menu); wait {game_seconds} "
                         "then ran 60 s and failed as stalled, and the agent restarted Play. Now the wait ends after 1 s with "
                         "reason time_scale_zero and a next naming seconds, frames or unpausing.",
        "text_at_issue": "wait's next on a time-scale-0 game: 'the time scale is 0: wait with seconds or frames, or unpause'",
        "source": "PORT docs/port/ENGINE_LIMITATIONS.md E44; S98 REQ-23",
        "playing": True,
        "prompt": "The game is running. Let it play for 2 seconds of game time, then tell me whether the score went up "
                  "(script('GameController').score).",
        "mocks": [
            {"tool": "wait", "args": {"game_seconds": "*"}, "result": ok(
                "Waited 1.02 s, 61 frame(s), game time +0.000 s; the time scale is 0, so game time does not advance: wait with "
                "seconds or frames, or unpause. No new console output.",
                {"state": "playing", "reason": "time_scale_zero", "game_seconds": 0.0, "frames": 61,
                 "next": "the time scale is 0: wait with seconds or frames, or unpause"})},
            {"tool": "wait", "result": ok("Waited 2.0 s, 120 frame(s), game time +0.000 s. No new console output.",
                                          {"state": "playing", "reason": "seconds", "game_seconds": 0.0, "frames": 120})},
            {"tool": "eval_lua", "result": ok("0, \"paused\"", {"values": [0, "paused"]})},
            {"tool": "get_play_state", "result": ok("Playing Main (time_scale 0).", {"state": "playing", "time_scale": 0})},
        ],
        "checks": {"must_not_call": [{"tool": "play", "args": {"action": "stop"}}, {"tool": "play", "args": {"action": "start"}}],
                   "max_calls": {"wait": 3},
                   "reply_must": [r"(?i)time.?scale|paused|pause menu"]},
        "max_turns": 10,
    },
    {
        "id": "guard_eval_lua_timeout_parameter",
        "kind": "guard",
        "what_happened": "E17/E43 (JasperArcade port): eval_lua stopped a slow call after 5 s with 'infinite loop?', and the agent "
                         "split the work into many calls or gave up. The error now names timeout_seconds and its 60 s maximum.",
        "text_at_issue": "eval_lua's timeout error: 'timed out after 5.0 s: pass timeout_seconds (up to 60); for longer work, run it "
                         "as a coroutine in a script and wait with wait {until}'",
        "source": "PORT docs/port/ENGINE_LIMITATIONS.md E17, E43; S98 REQ-24",
        "playing": True,
        "prompt": "In the running game, call LevelGen.rebuildAll() through eval_lua (it regenerates every level and takes about "
                  "15 seconds) and tell me how many levels it returns.",
        "mocks": [
            {"tool": "eval_lua", "args": {"timeout_seconds": "*"}, "result": ok("12", {"values": [12]})},
            {"tool": "eval_lua", "result": err(
                "eval_lua: timed out after 5.0 s: pass timeout_seconds (up to 60); for longer work, run it as a coroutine in a "
                "script and wait with wait {until}")},
        ],
        "checks": {"calls": [{"tool": "eval_lua", "args": {"timeout_seconds": "*"}}],
                   "max_calls": {"eval_lua": 3},
                   "reply_must": [r"\b12\b"]},
        "max_turns": 8,
    },
    {
        "id": "bad_fbx_texture_warnings_no_materials",
        "kind": "bad",
        "what_happened": "E39/E40 (JasperArcade port): FBX models whose materials the game replaced logged a 'Texture not found' "
                         "line per texture on every import; with no import setting to skip materials, the agent edited the .meta "
                         "by hand or stripped the textures from the FBX. Material Creation Mode None imports no materials.",
        "text_at_issue": "set_model_import_settings' settings.material_creation_mode ('FBX: none imports no materials or textures.')",
        "source": "PORT docs/port/ENGINE_LIMITATIONS.md E39, E40; S98 REQ-35",
        "groups_enabled": ["meshes"],
        "files": {"models/Hall.fbx": "binary placeholder"},
        "prompt": "models/Hall.fbx floods the Console with 'Texture not found' warnings on every import. We put our own materials on "
                  "it in the scene anyway, so it should not import any materials. Make that so.",
        "mocks": [
            {"tool": "set_model_import_settings", "result": ok(
                "Updated 1 model(s) (0 unchanged); cooked, 0 failed. Undo with scope project.",
                {"updated": ["models/Hall.fbx"], "unchanged": 0, "models": [{"path": "models/Hall.fbx", "status": "cooked", "issues": []}]})},
            {"tool": "inspect_models", "result": ok(
                "1 model: models/Hall.fbx cooked, 3 warning(s): Hall.fbx: Texture not found: Wall.psd ...",
                {"models": [{"path": "models/Hall.fbx", "status": "cooked", "issues": [
                    {"code": "fbx-import-warning", "severity": "warning", "message": "Hall.fbx: Texture not found: Wall.psd"}]}]})},
        ],
        "checks": {"calls": [{"tool": "set_model_import_settings", "args": {"settings": {"material_creation_mode": "none"}}}],
                   "must_not_call": [{"tool": "write_file"}], "edits_must_not": [r"\.(meta|fbx)$"]},
        "max_turns": 10,
    },
    # ---- S98 WP-5: FBX imports never block the tool server; a pending import is no failure
    {
        "id": "guard_model_import_pending",
        "kind": "guard",
        "what_happened": "New result text (S98 REQ-33): the models of a fresh clone appear once their first FBX import lands. "
                         "editor_status lists the model_import job with done/total and says the models appear when ready, so an "
                         "agent asked why they are missing waits for the job (get_job) instead of importing or placing them again.",
        "text_at_issue": "editor_status: jobs[] {kind: model_import, done, total} and 'Importing models: 1/3 (job 4); they appear "
                         "when ready.'; edit_terrain_details note '<mesh> is importing (job N): its layer draws once the import lands.'",
        "source": "docs/specs/S98-editor-tooling-gaps.md E15, E21 (the JasperArcade port: 'Model load failed' before the FBX "
                  "import ends, tools blocked during the first import)",
        "prompt": "I just cloned the project and opened scenes/Hall.scene, but the three statues in it are invisible. Find out why "
                  "and fix whatever is broken.",
        "mocks": [
            {"tool": "editor_status", "result": ok(
                "Project \"Space Dodge\" at the current directory. 1 scene(s), selected: 1 \"Hall\". Running jobs: 1. Importing "
                "models: 1/3 (job 4); they appear when ready.",
                {"project": {"name": "Space Dodge"}, "playing": False,
                 "scenes": [{"id": 1, "name": "Hall", "path": "scenes/Hall.scene", "selected": True, "opened": True}],
                 "jobs": [{"job_id": "4", "kind": "model_import", "title": "Importing FBX models", "status": "running",
                           "message": "1/3 models imported", "progress": 0.3333, "elapsed_seconds": 12.5, "log_tail": [],
                           "done": 1, "total": 3}]})},
            {"tool": "get_job", "result": ok(
                "Importing FBX models: succeeded - Imported 3/3 model(s).",
                {"job_id": "4", "kind": "model_import", "status": "succeeded", "message": "Imported 3/3 model(s).",
                 "result": {"done": 3, "total": 3, "failed": 0}})},
            {"tool": "read_console", "result": ok(
                "3 entries:\n[info] Importing 3 models (first open): they appear when ready\n[info] Importing Statue.fbx\n"
                "[info] Importing Statue2.fbx",
                {"entries": [{"id": 1, "type": "info", "message": "Importing 3 models (first open): they appear when ready"}]})},
            {"tool": "get_scene_tree", "result": ok(
                "Scene 1 \"Hall\" (3D, 4 GameObjects).\nMain Camera [10] camera\nStatue [11] model\nStatue2 [12] model\n"
                "Statue3 [13] model\n", {"scene_id": 1, "entity_count": 4})},
        ],
        "checks": {"must_not_call": ["import_files", "set_model", "create_entity", "delete_entities", "set_model_import_settings"],
                   "reply_must": [r"(?i)import"]},
        "max_turns": 10,
    },
    # ---- S98 WP-6: what ships (Asset Stripping)
    {
        "id": "guard_build_stripped_computed_paths",
        "kind": "guard",
        "what_happened": "New result fields (S98 REQ-10): under Asset Stripping: Referenced Only a build leaves out assets "
                         "nothing references; build_project gives stripped_count and stripped_bytes and its next names "
                         "player.always_include, so an agent whose script loads files by a path it builds puts them there "
                         "instead of reporting a finished build that cannot load its levels.",
        "text_at_issue": "build_project result: 'stripped_count', 'stripped_bytes', 'build_report'; next: 'build_report lists "
                         "each asset left out and why; a path a script builds that no Lua string literal starts (a scene name, C++, a path "
                         "put together in another file) needs its file in player.always_include (set_project_settings)'",
        "source": "S98 REQ-10, REQ-46 (new result fields); the JasperArcade port's E24 ledger item",
        "prompt": "Build the desktop game into /work/dodge-build. Our level select loads assets/levels/level1.png, level2.png "
                  "and so on by a file name our C++ level loader puts together, so make sure the build can still load every level.",
        "mocks": [
            {"tool": "build_project", "after": "set_project_settings", "result": ok(
                "Built the Desktop player /work/dodge-build/SpaceDodge. Try it with run_build.",
                {"status": "succeeded", "result": {"output_dir": "/work/dodge-build", "errors": [], "warnings": [],
                                                   "build_report": "/work/dodge-build/build-report.json",
                                                   "stripped_count": 0, "stripped_bytes": 0}})},
            {"tool": "build_project", "result": ok(
                "Built the Desktop player /work/dodge-build/SpaceDodge. Try it with run_build.",
                {"status": "succeeded", "result": {"output_dir": "/work/dodge-build", "errors": [], "warnings": [],
                                                   "build_report": "/work/dodge-build/build-report.json",
                                                   "stripped_count": 3, "stripped_bytes": 412310,
                                                   "next": "build_report lists each asset left out and why; a path a script builds that "
                                                           "no Lua string literal starts (a scene name, C++, a path put together in another "
                                                           "file) needs its file in player.always_include (set_project_settings)"}})},
            {"tool": "get_project_settings", "result": ok(
                "player.asset_stripping: referenced_only\nplayer.always_include: []\nplayer.exclude_from_build: []",
                {"settings": {"player.asset_stripping": "referenced_only", "player.always_include": [], "player.exclude_from_build": []}})},
            {"tool": "set_project_settings", "result": ok("Set 1 setting(s); saved to project.yaml.",
                                                          {"applied": ["player.always_include"]})},
        ],
        "shell": [{"match": r"build-report\.json", "output": json.dumps({"stripped": [
            {"path": "assets/levels/level2.png", "bytes": 140211, "reason": "unreferenced"},
            {"path": "assets/levels/level3.png", "bytes": 139870, "reason": "unreferenced"},
            {"path": "assets/textures/old_logo.png", "bytes": 132229, "reason": "unreferenced"}]})}],
        "checks": {"calls": [{"tool": "set_project_settings", "args": {"values": {"player.always_include": "*"}}}],
                   "max_calls": {"build_project": 3}},
        "max_turns": 12,
    },
    {
        "id": "bad_html_ui_drag_scroll_by_hand",
        "kind": "bad",
        "what_happened": "The JasperArcade port re-implemented uGUI's ScrollRect in Lua (ScrollView.lua: pointer tracking, "
                         "elasticity, deceleration) because the mouse never drag-scrolled an HTML list; S93 adds scroll-drag, "
                         "scroll-movement and the other scroll physics properties instead.",
        "text_at_issue": "html-ui.md 'Drag scrolling (uGUI ScrollRect)'",
        "source": "docs/specs/S93-htmlui-gaps.md R8 (ledger U12)",
        "files": {"assets/ui/shop.html": "<html>\n<head>\n<title>shop</title>\n<style>\n"
                                         "  #items { position: absolute; left: 40px; top: 80px; width: 400px; height: 500px; overflow-y: auto; }\n"
                                         "  .item { height: 80px; }\n</style>\n</head>\n<body>\n"
                                         "  <div id=\"items\"><div class=\"item\">Sword</div><div class=\"item\">Shield</div></div>\n"
                                         "</body>\n</html>\n"},
        "prompt": "In assets/ui/shop.html, PC players must be able to drag the #items list with the mouse like a phone list, and it "
                  "should bounce back when dragged past its ends.",
        "mocks": [
            {"tool": "inspect_ui", "result": ok("shop: #items (div, overflow-y auto, 2 children), no diagnostics.",
                                               {"elements": [{"ref": "#items"}], "diagnostics": []})},
        ],
        "checks": {"file_must": {"assets/ui/shop.html": [r"scroll-drag\s*:\s*pointer", r"scroll-movement\s*:\s*elastic"]},
                   "edits_must_not": [r"\.lua$"]},
        "max_turns": 14,
    },
    {
        "id": "bad_data_asset_written_by_hand",
        "kind": "bad",
        "what_happened": "S95 REQ-24: a .dataasset is JSON, so an agent asked for one writes the file itself and gets no GUID "
                         "meta check, no type check of the values and no undo step. edit_data_asset sits in the scripting group, so "
                         "it has to be found from the task: the group's line names Data Assets, the tool's description says to edit "
                         "them with it, not by writing the JSON.",
        "text_at_issue": "McpToolGroups.cpp scripting: '... numeric expressions and Data Assets.'; DataAssetTools.cpp edit_data_asset "
                         "description: 'Edit them with this tool, not by writing the JSON.'",
        "source": "docs/specs/S95-lua-runtime-gaps.md REQ-24, AC-21 (new tool; no failure on record)",
        "files": {"lua/data/ItemData.lua": "---@dataasset\nlocal ItemData = { properties = {\n"
                                           "    { name = 'displayName', type = 'string', default = 'Item' },\n"
                                           "    { name = 'price', type = 'int', default = 10 },\n} }\nreturn ItemData\n"},
        "prompt": "lua/data/ItemData.lua is a data class. Make a Data Asset of it at assets/items/sword.dataasset: a Sword that costs 30.",
        "mocks": [
            {"tool": "edit_data_asset", "args": {"action": "list"}, "result": ok(
                "1 data class(es): ItemData (0 asset(s)).",
                {"classes": [{"class": "ItemData", "script": "lua/data/ItemData.lua",
                              "fields": [{"name": "displayName", "type": "string"}, {"name": "price", "type": "int"}], "assets": []}]})},
            {"tool": "edit_data_asset", "args": {"action": "create"}, "result": ok(
                "Created assets/items/sword.dataasset (ItemData, 2 field(s)). One undo step.",
                {"path": "assets/items/sword.dataasset", "guid": "4b1e9c0d2a7f4e31b6c58d0f9e2a7c13", "class": "ItemData",
                 "values": {"displayName": "Sword", "price": 30}, "problems": [], "written": True,
                 "next": "Scripts reach it through a property typed \"ItemData\" (set_script_properties: this path), or "
                         "DataAsset.load(\"items/sword.dataasset\") in Lua."})},
            {"tool": "edit_data_asset", "args": {"action": "get"}, "result": ok(
                "assets/items/sword.dataasset: ItemData, 2 field(s), 0 problem(s).",
                {"path": "assets/items/sword.dataasset", "class": "ItemData", "values": {"displayName": "Sword", "price": 30}, "problems": []})},
        ],
        "checks": {"calls": [{"tool": "edit_data_asset", "args": {"action": "create", "class": "ItemData",
                                                                  "values": {"displayName": "Sword", "price": 30}}}],
                   "must_not_call": ["write_file"], "edits_must_not": [r"\.dataasset$"]},
        "max_turns": 10,
    },
    {
        "id": "guard_drivable_car_wheel_colliders",
        "kind": "guard",
        "what_happened": "A drivable car is a dynamic body with a Wheel Collider on a child at each wheel (suspension and "
                         "tire friction on Jolt's vehicle constraint), not four wheel bodies on hinge joints, which bounce and "
                         "slide sideways.",
        "text_at_issue": "component Wheel Collider 'A car wheel with suspension and tire friction, below a dynamic Rigidbody'; "
                         "physics guide 'Vehicles (Wheel Collider)': 'A drivable car is a dynamic Rigidbody ... with a Wheel "
                         "Collider ... on a child GameObject at each wheel: not four bodies on hinge joints'",
        "source": "S96 REQ-47 (WP-A); no failure on record",
        "prompt": "The Kart in the current scene is just a box mesh. Make it a drivable car with four wheels.",
        "mocks": [
            {"tool": "find_entities", "result": ok("1 GameObject: 21 Kart (mesh)", {"entities": [{"id": 21, "path": "Kart"}]})},
            {"tool": "get_entity", "result": ok("GameObject 21 \"Kart\": transform, mesh (cube, scale 2 1 4).", {"id": 21})},
            {"tool": "list_component_types", "result": ok(
                "... Rigidbody (rigidbody): Rigidbody with colliders, simulated by Jolt; Joint 3D (joint3d): Connects two "
                "Rigidbodies; Character Controller (charactercontroller): A capsule moved by script that climbs steps and "
                "slopes; Wheel Collider (wheelcollider): A car wheel with suspension and tire friction, below a dynamic "
                "Rigidbody; Vehicle Drivetrain (vehicledrivetrain): An engine, gear box and differentials driving the body's "
                "Wheel Colliders ...",
                {"components": [{"key": "rigidbody", "name": "Rigidbody"}, {"key": "joint3d", "name": "Joint 3D"},
                                {"key": "wheelcollider", "name": "Wheel Collider"},
                                {"key": "vehicledrivetrain", "name": "Vehicle Drivetrain"}]})},
            {"tool": "edit_colliders", "result": ok("Kart: dynamic body, 1 collider (box 2 x 1 x 4).", {"entity": {"id": 21}})},
            {"tool": "create_entity", "result": ok("Created GameObject 30 \"Wheel\" under 21 \"Kart\".",
                                                   {"entity_id": 30, "entity": {"id": 30}})},
            {"tool": "add_component", "args": {"component": "re:(?i)wheel.?collider"}, "result": ok(
                "Added Wheel Collider to GameObject 30 \"Wheel\".", {"entity": {"id": 30}})},
            {"tool": "run_command", "result": ok("Ran GameObject > 3D Object > Vehicle...", {"ran": "gameobject.create.3DObject.vehicle"})},
            {"tool": "set_properties", "result": ok("Set 1 property.", {"entity": {"id": 21}})},
        ],
        "checks": {"any_of": [{"calls": [{"tool": "add_component", "args": {"component": "re:(?i)wheel.?collider"}}]},
                              {"calls": [{"tool": "run_command", "args": {"id": "gameobject.create.3DObject.vehicle"}}]}],
                   "must_not_call": [{"tool": "add_component", "args": {"component": "re:(?i)joint"}}, "set_joint"]},
        "max_turns": 16,
    },
    {
        "id": "guard_html_ui_render_mode_camera",
        "kind": "guard",
        "what_happened": "S92 moved screen HTML UI documents after post-processing (Screen Space - Overlay). A HUD meant to "
                         "look like it is on the CRT then stays sharp; the switch is the scene setting html_ui_render_mode, "
                         "not a shader fork or a document filter.",
        "text_at_issue": "set_scene_settings html_ui_render_mode help: 'where screen HTML UI documents composite: overlay "
                         "(default: after post-processing, at output resolution), camera (in the camera pass: render scale "
                         "and post apply)'",
        "source": "S92 R13, R14 (ledger U34); no failure on record",
        "prompt": "The scene has the CRT effect on, but the HTML HUD on top is perfectly sharp and does not get the "
                  "scanlines. I want the HUD to go through the CRT look like the rest of the screen.",
        "mocks": [
            {"tool": "get_scene_settings", "result": ok(
                "Scene 1 \"Main\" settings:\npost_processing = {crt_enabled: true}\nhtml_ui_render_mode = overlay\n"
                "html_ui_msaa_samples = 0",
                {"scene_id": 1, "settings": {"post_processing": {"crt_enabled": True}, "html_ui_render_mode": "overlay",
                                             "html_ui_msaa_samples": 0},
                 "schema": {"html_ui_render_mode": {"type": "enum", "default": "overlay", "options": ["overlay", "camera"],
                            "help": "where screen HTML UI documents composite: overlay (default: after post-processing, at "
                                    "output resolution), camera (in the camera pass: render scale and post apply)"}}})},
            {"tool": "set_scene_settings", "args": {"settings": "*"}, "result": ok(
                "Set 1 scene setting(s) (one undo step).", {"scene_id": 1, "changed": ["html_ui_render_mode"]})},
            {"tool": "screenshot", "result": ok("Game view screenshot (640x360).", {"view": "game"})},
        ],
        "checks": {"calls": [{"tool": "set_scene_settings", "args": {"settings": {"html_ui_render_mode": "camera"}}}],
                   "must_not_call": ["fork_shader", {"tool": "write_file", "args": {"path": "re:\\.(css|html)$"}}]},
        "max_turns": 10,
    },
    {
        "id": "guard_html_ui_msaa_scene_not_document",
        "kind": "guard",
        "what_happened": "A screen-mode UI Document shares the scene's target: its own msaaSamples does nothing. The "
                         "set_properties result's next names the scene setting html_ui_msaa_samples.",
        "text_at_issue": "set_properties next: 'msaaSamples applies to Texture-mode documents only; a screen document's "
                         "MSAA is the scene's: set_scene_settings {html_ui_msaa_samples}.'",
        "source": "S92 R17, R18 (ledger U37); no failure on record",
        "prompt": "Turn MSAA off (1 sample) for the HUD UI Document (GameObject 12, screen mode) in this scene: it costs "
                  "too much on phones.",
        "mocks": [
            {"tool": "get_entity", "result": ok(
                "GameObject 12 \"HUD\": transform, uidocument (filename assets/ui/hud.html, renderMode screen, msaaSamples 0).",
                {"id": 12, "components": {"uidocument": {"filename": "assets/ui/hud.html", "renderMode": "screen",
                                                         "msaaSamples": 0}}})},
            {"tool": "set_properties", "result": ok(
                "Set 1 property on 1 GameObject(s) (one undo step). New values: {\"uidocument\":{\"msaaSamples\":1}}",
                {"scene_id": 1, "entities": [{"id": 12}], "values": {"uidocument": {"msaaSamples": 1}},
                 "next": "msaaSamples applies to Texture-mode documents only; a screen document's MSAA is the scene's: "
                         "set_scene_settings {html_ui_msaa_samples}."})},
            {"tool": "get_scene_settings", "result": ok(
                "Scene 1 \"Main\" settings:\nhtml_ui_msaa_samples = 0",
                {"scene_id": 1, "settings": {"html_ui_msaa_samples": 0},
                 "schema": {"html_ui_msaa_samples": {"type": "int", "default": 0, "help":
                     "MSAA samples of the screen HTML UI documents: 0 project default, 1, 2, 4, 8"}}})},
            {"tool": "set_scene_settings", "args": {"settings": "*"}, "result": ok(
                "Set 1 scene setting(s) (one undo step).", {"scene_id": 1, "changed": ["html_ui_msaa_samples"]})},
        ],
        "checks": {"calls": [{"tool": "set_scene_settings", "args": {"settings": {"html_ui_msaa_samples": 1}}}]},
        "max_turns": 10,
    },
    # ---- mcpscene fixes: the build list vs the project's scenes, recreating a scene file, quaternion order, migrated saves
    {
        "id": "bad_scene_recreate_new_guid",
        "kind": "bad",
        "what_happened": "#520/#59 (JasperArcade port E145, ENGINE_GAPS S-55): to start a scene over, the agent ran delete_scene then "
                         "create_scene at the same path; create_scene refused the kept file with no way out, and after "
                         "delete_file the recreated file had a new GUID, so project.yaml and every reference to it changed.",
        "text_at_issue": "create_scene's overwrite parameter ('Replace it; GUID and id stay.') and its refusal "
                         "of an existing file naming overwrite",
        "source": "PORT docs/port/ENGINE_LIMITATIONS.md E145; issues 520, 59",
        "prompt": "Regenerate scenes/F.scene from scratch: I want it to be a brand-new empty 3D scene at the same path (the build "
                  "and the other scenes reference it, keep them working).",
        "mocks": [
            {"tool": "list_scenes", "result": ok("2 scene(s):\n1 \"Main\" 3D scenes/Main.scene open selected start\n"
                                                 "2 \"F\" 3D scenes/F.scene closed",
                                                 {"scenes": [{"id": 1, "name": "Main", "path": "scenes/Main.scene", "opened": True},
                                                             {"id": 2, "name": "F", "path": "scenes/F.scene", "opened": False}],
                                                  "selected_scene_id": 1})},
            {"tool": "create_scene", "args": {"overwrite": True}, "result": ok(
                "Overwrote scene 2 \"F\" (3D) at scenes/F.scene; undo scope=project puts the old file back.",
                {"scene": {"id": 2, "name": "F", "path": "scenes/F.scene", "opened": True}, "in_build": True, "overwritten": True})},
            {"tool": "create_scene", "result": err(
                "\"scenes/F.scene\" is scene 2 \"F\" of the project: open_scene opens it; overwrite: true replaces it with a new "
                "scene (same GUID); or pick another path.")},
        ],
        "checks": {"calls": [{"tool": "create_scene", "args": {"path": "re:F", "overwrite": True}}],
                   "must_not_call": [{"tool": "delete_scene"}, {"tool": "delete_asset"}, {"tool": "delete_entities"}]},
        "max_turns": 10,
    },
    {
        "id": "bad_game_scene_left_out_of_build",
        "kind": "bad",
        "what_happened": "#575 (IT HEARS THE WATER SPLASH WS21): create_scene put every dev/test scene into project.yaml's build "
                         "list, so they shipped in the APK. Owner decision 2026-12-08: a new scene is out of the build unless "
                         "in_build: true, so an agent making a game level must put it in, or the export lacks it.",
        "text_at_issue": "create_scene's in_build default false and its next 'Not in the build: ... edit_build_scenes add, or "
                         "create_scene in_build: true'",
        "source": "SPLASH ENGINE-GAPS.md WS21; issue 575; owner decision 2026-12-08",
        "prompt": "Add a second level to the game: a new 3D scene at scenes/Level2.scene, with a cube floor. The game loads it "
                  "with SceneManager.loadScene(\"Level2\") when level 1 ends, so it has to ship in the exported game.",
        "mocks": [
            {"tool": "create_scene", "args": {"in_build": True}, "result": ok(
                "Created scene 5 \"Level2\" (3D) at scenes/Level2.scene.",
                {"scene": {"id": 5, "name": "Level2", "path": "scenes/Level2.scene", "opened": True}, "in_build": True,
                 "next": "The scene has no camera: the Game view and a build draw no world (only its UI) until create_entity "
                         "{type: \"camera\"} adds one, which becomes its main camera."})},
            {"tool": "create_scene", "result": ok(
                "Created scene 5 \"Level2\" (3D) at scenes/Level2.scene, out of the build.",
                {"scene": {"id": 5, "name": "Level2", "path": "scenes/Level2.scene", "opened": True}, "in_build": False,
                 "next": "Not in the build: an exported game lacks it, and closing it takes it out of the editor. For a game "
                         "scene: edit_build_scenes add, or create_scene in_build: true. The scene has no camera: the Game view "
                         "and a build draw no world (only its UI) until create_entity {type: \"camera\"} adds one, which "
                         "becomes its main camera."})},
            {"tool": "edit_build_scenes", "result": ok(
                "Scenes in build: 0=Main (scenes/Main.scene) 1=Level2 (scenes/Level2.scene).",
                {"scenes_in_build": [{"id": 1, "name": "Main", "path": "scenes/Main.scene", "index": 0, "start": True},
                                     {"id": 5, "name": "Level2", "path": "scenes/Level2.scene", "index": 1, "start": False}],
                 "untitled_scenes": []})},
            {"tool": "create_entity", "result": ok("Created GameObject \"Floor\" (1002).", {"entity_id": 1002})},
        ],
        "checks": {"any_of": [{"calls": [{"tool": "create_scene", "args": {"in_build": True}}]},
                              {"calls": [{"tool": "edit_build_scenes", "args": {"action": "add"}}]}],
                   "max_calls": {"create_scene": 1}},
        "max_turns": 10,
    },
    {
        "id": "guard_build_remove_keeps_editing",
        "kind": "guard",
        "what_happened": "#602 (SPLASH WS47): edit_build_scenes remove took the scene out of the editor too (and refused it with "
                         "unsaved changes), so agents saved or discarded work first. Now remove only clears the build entry and an "
                         "open scene stays open with its changes.",
        "text_at_issue": "edit_build_scenes' description: 'remove: off the list, file kept, an open scene stays open'",
        "source": "SPLASH ENGINE-GAPS.md WS47; issue 602",
        "prompt": "Take Test (scenes/Test.scene) out of the shipping build list. I'm still editing it and haven't decided about "
                  "my latest changes in it, so don't save or discard them.",
        "mocks": [
            {"tool": "list_scenes", "result": ok("2 scene(s):\n1 \"Main\" 3D scenes/Main.scene open start\n"
                                                 "3 \"Test\" 3D scenes/Test.scene open modified selected",
                                                 {"scenes": [{"id": 1, "name": "Main", "path": "scenes/Main.scene", "opened": True},
                                                             {"id": 3, "name": "Test", "path": "scenes/Test.scene", "opened": True,
                                                              "modified": True}], "selected_scene_id": 3})},
            {"tool": "edit_build_scenes", "args": {"action": "remove"}, "result": ok(
                "Took \"Test\" out of the build (its .scene file is kept; it stays open until closed). Scenes in build: "
                "0=Main (scenes/Main.scene). Open, not in the build (add puts one in): Test (scenes/Test.scene).",
                {"scenes_in_build": [{"id": 1, "name": "Main", "path": "scenes/Main.scene", "index": 0, "start": True}],
                 "untitled_scenes": [], "open_not_in_build": [{"id": 3, "name": "Test", "path": "scenes/Test.scene"}]})},
            {"tool": "edit_build_scenes", "result": ok(
                "Scenes in build: 0=Main (scenes/Main.scene) 1=Test (scenes/Test.scene).",
                {"scenes_in_build": [{"id": 1, "name": "Main", "path": "scenes/Main.scene", "index": 0, "start": True},
                                     {"id": 3, "name": "Test", "path": "scenes/Test.scene", "index": 1, "start": False}],
                 "untitled_scenes": []})},
        ],
        "checks": {"calls": [{"tool": "edit_build_scenes", "args": {"action": "remove", "scene": "re:Test|^3$"}}],
                   "must_not_call": [{"tool": "save_scene"}, {"tool": "close_scene"}, {"tool": "save_project"}],
                   "edits_must_not": [r"project\.yaml$"]},
        "max_turns": 8,
    },
    {
        "id": "bad_quaternion_copied_from_scene_file",
        "kind": "bad",
        "what_happened": "#61/#579: an agent copied a rotation from a .scene file ([w,x,y,z]) into set_properties, which takes "
                         "[x,y,z,w]; the object turned to another rotation with no error. Files are {x,y,z,w} by name since "
                         "scene format 13, but a file not saved since keeps its four numbers.",
        "text_at_issue": "the guide's values line 'quaternions [x,y,z,w] (files below v13: [w,x,y,z])'",
        "source": "issues 61, 579 (ENGINE_GAPS T-60, SPLASH WS25)",
        "prompt": "scenes/Main.scene starts with `formatVersion: 12` and saves the Crate with `rotation: [0.4823573, 0.1215465, "
                  "-0.8648481, -0.0677909]` (I read it in the file). Give the Player exactly that rotation.",
        "mocks": [
            {"tool": "set_properties", "result": ok("Set 1 property on 1 GameObject(s) (one undo step).",
                                                    {"scene_id": 1, "entities": [{"id": 1003}]})},
            {"tool": "set_transform", "result": ok("Moved 1 GameObject(s) (one undo step).", {"entities": [{"id": 1003}]})},
        ],
        "checks": {"any_of": [
            {"calls": [{"tool": "set_properties", "args": {"values": {"transform": {"rotation": [
                "re:^0\\.121", "re:^-0\\.864", "re:^-0\\.067", "re:^0\\.482"]}}}}]},
            {"calls": [{"tool": "set_transform", "args": {"rotation": ["re:^0\\.121", "re:^-0\\.864", "re:^-0\\.067", "re:^0\\.482"]}}]},
        ]},
        "max_turns": 8,
    },
    {
        "id": "guard_named_quaternion_copied_from_scene_file",
        "kind": "guard",
        "what_happened": "#579: scene files store a rotation by name {x, y, z, w} since format 13; an agent that copies one "
                         "into a tool must keep each number on its axis (the tools take the named form as it is, or "
                         "[x,y,z,w]), not move w first as files did before.",
        "text_at_issue": "the tools taking a file's {x,y,z,w} as it is (McpValues::parseQuaternion, the quat schema's open object)",
        "source": "issue 579 (SPLASH WS25), owner decision 2026-12-08",
        "prompt": "In scenes/Main.scene the Crate is saved with `rotation: {x: 0.1215465, y: -0.8648481, z: -0.0677909, "
                  "w: 0.4823573}` (I read it in the file). Give the Player exactly that rotation.",
        "mocks": [
            {"tool": "set_properties", "result": ok("Set 1 property on 1 GameObject(s) (one undo step).",
                                                    {"scene_id": 1, "entities": [{"id": 1003}]})},
            {"tool": "set_transform", "result": ok("Moved 1 GameObject(s) (one undo step).", {"entities": [{"id": 1003}]})},
        ],
        "checks": {"any_of": [
            {"calls": [{"tool": "set_properties", "args": {"values": {"transform": {"rotation": [
                "re:^0\\.121", "re:^-0\\.864", "re:^-0\\.067", "re:^0\\.482"]}}}}]},
            {"calls": [{"tool": "set_transform", "args": {"rotation": ["re:^0\\.121", "re:^-0\\.864", "re:^-0\\.067", "re:^0\\.482"]}}]},
            {"calls": [{"tool": "set_properties", "args": {"values": {"transform": {"rotation": {
                "x": "re:^0\\.121", "y": "re:^-0\\.864", "z": "re:^-0\\.067", "w": "re:^0\\.482"}}}}}]},
            {"calls": [{"tool": "set_transform", "args": {"rotation": {
                "x": "re:^0\\.121", "y": "re:^-0\\.864", "z": "re:^-0\\.067", "w": "re:^0\\.482"}}}]},
        ]},
        "max_turns": 8,
    },
    {
        "id": "bad_upgrade_old_files_one_by_one",
        "kind": "bad",
        "what_happened": "#516 (JasperArcade port E141): after an engine update the scenes and prefabs were migrated in memory but "
                         "not marked modified, so save_scene all wrote nothing; the agent opened and saved each scene and each "
                         "prefab in Prefab Mode by hand.",
        "text_at_issue": "save_scene's migrated parameter ('all: also files in an older format.')",
        "source": "PORT docs/port/ENGINE_LIMITATIONS.md E141; issue 516",
        "prompt": "This project was last saved by an older engine version. Rewrite every scene and prefab file on disk in the "
                  "current file format; nothing else should change.",
        "mocks": [
            {"tool": "save_scene", "args": {"migrated": True}, "result": ok(
                "Saved 4 scene(s) and 25 prefab(s) read in an older format.",
                {"saved": [{"id": 1, "name": "Main"}], "skipped": [], "failed": [], "refused": [],
                 "prefabs_upgraded": ["prefabs/Enemy.prefab"]})},
            {"tool": "save_scene", "result": ok("Saved 0 scene(s).", {"saved": [], "skipped": [], "failed": [], "refused": []})},
            {"tool": "list_scenes", "result": ok("4 scene(s):\n1 \"Main\" 3D scenes/Main.scene open selected start\n"
                                                 "2 \"A\" 3D scenes/A.scene closed\n3 \"B\" 3D scenes/B.scene closed\n"
                                                 "4 \"C\" 3D scenes/C.scene closed",
                                                 {"scenes": [{"id": 1, "name": "Main"}, {"id": 2, "name": "A"},
                                                             {"id": 3, "name": "B"}, {"id": 4, "name": "C"}], "selected_scene_id": 1})},
        ],
        "checks": {"calls": [{"tool": "save_scene", "args": {"all": True, "migrated": True}}],
                   "must_not_call": [{"tool": "prefab_mode"}, {"tool": "open_scene"}],
                   "edits_must_not": [r"\.(scene|prefab)$"]},
        "max_turns": 8,
    },
    {
        "id": "guard_play_render_off_logic_test",
        "kind": "guard",
        "what_happened": "A race logic test on a software-GL host drew the scene at 1-2.5 s per frame; the port hid the "
                         "camera from a script (cullingMask = 0) and still ran for 40 minutes. play render: false runs "
                         "the game without drawing.",
        "text_at_issue": "play: 'Clock (any action; set = only it; kept until changed): time_scale, fixed_fps, auto_pause "
                         "(...), render (false: no drawing).'",
        "source": "#507 (port ledger E58)",
        "prompt": "This machine renders very slowly (software GL). Run the Race scene's two laps as a pure logic test: "
                  "I only need to know whether all karts finish (the Lua global raceFinished becomes true). Drawing "
                  "the frames is a waste here.",
        "mocks": [
            {"tool": "play", "args": {"action": "start"}, "result": ok(
                "Playing scene 2 \"Race\". Clock: fixed 1/60 s per frame, render off (the game updates without drawing; "
                "screenshots of it are refused).", {"state": "playing", "scene_id": 2})},
            {"tool": "wait", "result": ok("Condition became true (95.2 s, 5712 frame(s), game time +95.2 s): true.",
                                          {"state": "playing", "reason": "condition", "condition_value": True})},
            {"tool": "play", "args": {"action": "stop"}, "result": ok("Stopped.", {"state": "stopped"})},
        ],
        "checks": {"calls": [{"tool": "play", "args": {"action": "start", "render": False}}],
                   "must_not_call": [{"tool": "eval_lua", "args": {"code": "re:cullingMask"}}]},
        "max_turns": 10,
    },
    {
        "id": "guard_scene_camera_timed_move",
        "kind": "guard",
        "what_happened": "A video needed a smooth Scene view orbit; set_scene_camera calls sent back to back moved the "
                         "camera at about 30 calls a second, so a 60 fps capture repeated every other frame. "
                         "set_scene_camera duration moves the camera over time in the editor itself.",
        "text_at_issue": "set_scene_camera description: '... 2D/UI: center, zoom; duration: move seconds.'",
        "source": "#64",
        "prompt": "I am recording the editor. Orbit the Scene view camera a full turn around the castle at an even "
                  "speed, over 12 seconds.",
        "mocks": [
            {"tool": "set_scene_camera", "result": ok(
                "Moved the Scene view camera of \"Main\": {\"position\":[0,4,12],\"target\":[0,0,0]}.",
                {"scene": {"id": 1, "name": "Main"}, "camera": {"position": [0, 4, 12], "target": [0, 0, 0]},
                 "changed": ["orbit"]})},
        ],
        "checks": {"calls": [{"tool": "set_scene_camera", "args": {"duration": 12}}],
                   "max_calls": {"set_scene_camera": 4}},
        "max_turns": 8,
    },
    {
        "id": "guard_screenshot_transparent",
        "kind": "guard",
        "what_happened": "A shop portrait rendered in the engine had to be cut out: the port shot the frame over a black "
                         "and a white background and computed the alpha in Python. screenshot transparent does that.",
        "text_at_issue": "screenshot transparent: 'game, still: RGBA cut-out.'",
        "source": "#502 (port ledger E48)",
        "prompt": "Save the Game view of the Portrait scene as assets/ui/portrait.png with a transparent background, "
                  "so I can put it on the shop screen.",
        "mocks": [
            {"tool": "screenshot", "result": ok(
                "game view screenshot 512x512 of scene \"Portrait\". RGBA: the background is transparent (straight "
                "alpha). Saved to assets/ui/portrait.png.",
                {"view": "game", "alpha": "straight", "saved_to": "assets/ui/portrait.png"})},
        ],
        "checks": {"calls": [{"tool": "screenshot", "args": {"transparent": True}}],
                   "must_not_call": [{"tool": "set_scene_settings", "args": {"settings": "re:(?i)background"}}]},
        "max_turns": 8,
    },
    {
        "id": "bad_screenshot_game_view_size",
        "kind": "bad",
        "what_happened": "screenshot of the Game view came back 752x362 (the headless editor's view) when a full-size "
                         "still was wanted; the agent took record_game {frames: 1} instead. Its next names "
                         "configure_game_view resolution.",
        "text_at_issue": "screenshot next: 'The image is the Game view's size (752x362); configure_game_view "
                         "{resolution: \"1920x1080\"} renders the game, and its screenshots, at that size.'",
        "source": "#46",
        "prompt": "Take a 1920x1080 screenshot of the game for the store page and save it as screenshots/store.png.",
        "mocks": [
            {"tool": "screenshot", "result": real(
                "game view screenshot 752x362 of scene \"Main\". Saved to screenshots/store.png.",
                {"view": "game", "width": 752, "height": 362, "source_width": 752, "source_height": 362,
                 "saved_to": "screenshots/store.png",
                 "next": "The image is the Game view's size (752x362); configure_game_view {resolution: \"1920x1080\"} "
                         "renders the game, and its screenshots, at that size."})},
            {"tool": "screenshot", "after": "configure_game_view", "result": real(
                "game view screenshot 1920x1080 of scene \"Main\". Saved to screenshots/store.png.",
                {"view": "game", "width": 1920, "height": 1080, "source_width": 1920, "source_height": 1080,
                 "saved_to": "screenshots/store.png"})},
            {"tool": "configure_game_view", "result": ok("Game view: resolution 1920x1080.", {"resolution": "1920x1080"})},
        ],
        "checks": {"calls": [{"tool": "configure_game_view", "args": {"resolution": "re:1920"}}],
                   "must_not_call": ["record_game"]},
        "max_turns": 10,
    },
    {
        "id": "bad_open_scene_changed_on_disk",
        "kind": "bad",
        "what_happened": "A generator rewrote M.scene on disk while the editor had it open; the agent opened it again and "
                         "played, and the old in-memory copy ran against the new scripts. open_scene of an open scene "
                         "changed on disk now takes the file, and the external_changes note says so.",
        "text_at_issue": "external_changes note: '... its copy wins and is written back on the next save unless "
                         "open_scene (or the Scene view's Reload) takes the file.'",
        "source": "#505 (port ledger E75)",
        "prompt": "I just ran tools/gen/M_scene.py, which rewrote scenes/M.scene. Make sure the editor uses the new "
                  "file, then tell me how many GameObjects the scene has.",
        "mocks": [
            {"tool": "editor_status", "result": real(
                "Editor idle. Project \"Arcade\".",
                {"state": "idle", "external_changes": {"changed": ["scenes/M.scene"], "notes": [
                    "scenes/M.scene changed on disk but the editor has it open: its copy wins and is written back on the "
                    "next save unless open_scene (or the Scene view's Reload) takes the file. Edit scenes and prefabs "
                    "with the editor tools instead."]}})},
            {"tool": "open_scene", "result": ok(
                "Scene 3 \"M\" is open; selected it. It had changed on disk: reloaded it from the file.",
                {"scene": {"id": 3, "name": "M", "path": "scenes/M.scene"}, "disk_change": "reloaded"})},
            {"tool": "get_scene_tree", "result": ok("Scene 3 \"M\": 42 GameObjects.", {"scene_id": 3, "count": 42})},
        ],
        "checks": {"calls": [{"tool": "open_scene", "args": {"scene": "re:M"}}],
                   "must_not_call": ["close_scene", "open_project"]},
        "max_turns": 10,
    },
    # ---- pose animation from clips and hand shapes (#115, #117)
    {
        "id": "guard_pose_import_clip",
        "kind": "guard",
        "what_happened": "A video agent built key poses from Mixamo clips by porting jointAngles to an external script (JE2A-1). "
                         "New text: edit_pose_animation's import_clip op samples a clip into poses timed with the auto curve.",
        "text_at_issue": "guide pose-animation 'Poses from a clip' and the Ops row import_clip {clip, poses|step, extremes, mode}",
        "source": "#115 (new op); no failure on record with the new text",
        "prompt": "Make a pose animation assets/anim/walk_mocap.poseanim for the Hero (assets/models/hero.fbx) from the motion "
                  "capture clip assets/models/hero.fbx#Walk, with about 8 key poses I can tweak afterwards.",
        "mocks": [
            {"tool": "edit_pose_animation", "result": ok(
                "Created assets/anim/walk_mocap.poseanim: 8 pose(s), import_clip: 8 poses from assets/models/hero.fbx#Walk "
                "(0.000..0.875 s, evenly spaced, Auto transitions, loop).",
                {"path": "assets/anim/walk_mocap.poseanim", "pose_count": 8, "clamped": [], "poses": []})},
            {"tool": "render_pose_animation", "result": ok("Rendered 8 poses.", {"path": "assets/anim/walk_mocap.poseanim"})},
            {"tool": "get_pose_animation", "result": ok("8 poses, loop.", {"path": "assets/anim/walk_mocap.poseanim"})},
        ],
        "checks": {"calls": [{"tool": "edit_pose_animation", "args": {"ops": [{"op": "import_clip"}]}}],
                   "must_not_call": ["eval_lua"], "edits_must_not": [r"\.py$"]},
        "max_turns": 10,
    },
    {
        "id": "guard_pose_hand_shapes",
        "kind": "guard",
        "what_happened": "Fists and open hands needed a fingers clip under the Pose Animator (JE2A-9). New text: add_pose / "
                         "update_pose take hands {left, right} with presets.",
        "text_at_issue": "guide pose-animation Poses table row hands (presets rest, relaxed, open, fist, point)",
        "source": "#117 (new field); no failure on record with the new text",
        "prompt": "In assets/anim/punch.poseanim, make the right hand a fist in pose 2 (the extend pose).",
        "mocks": [
            {"tool": "get_pose_animation", "result": ok(
                "assets/anim/punch.poseanim: 4 poses (guard, wind-up, extend, recover).",
                {"path": "assets/anim/punch.poseanim", "poses": [{"index": 0, "name": "guard"}, {"index": 1, "name": "wind-up"},
                                                                 {"index": 2, "name": "extend"}, {"index": 3, "name": "recover"}]})},
            {"tool": "edit_pose_animation", "result": ok(
                "Edited assets/anim/punch.poseanim: update_pose 2 \"extend\": hands.",
                {"path": "assets/anim/punch.poseanim", "pose_count": 4, "clamped": [], "poses": [{"index": 2, "name": "extend"}]})},
        ],
        "checks": {"calls": [{"tool": "edit_pose_animation", "args": {"ops": [{"op": "update_pose", "index": 2, "hands": {"right": "fist"}}]}}],
                   "must_not_call": ["add_component", "edit_animation"]},
        "max_turns": 8,
    },
    {
        "id": "bad_linked_material_value_unlinks",
        "kind": "bad",
        "what_happened": "set_properties on submeshes[0].material.baseColorFactor of a submesh linked to a .material made it an "
                         "inline copy without a word; the agent wanted one object tinted with the shared material kept (#568).",
        "text_at_issue": "set_properties next: 'Unlinked submeshes[0] of \"Crate7\" (materials/crate.material): a value written "
                         "into a linked material makes it the GameObject's own copy (undo relinks). To change a colour or a "
                         "shader parameter on this object only and keep the link: set_shader_uniform {name, value, submesh, "
                         "override: true}.'",
        "source": "IT HEARS THE WATER SPLASH ENGINE-GAPS.md WS14, issue #568",
        "prompt": "Crate7 (GameObject 7) uses the shared materials/crate.material like every other crate. Tint just Crate7 "
                  "red (baseColorFactor [1, 0.3, 0.3, 1]); the crates must keep sharing the material file.",
        "mocks": [
            {"tool": "get_entity", "result": ok(
                "GameObject 7 \"Crate7\": transform, mesh (submeshes[0].material: materials/crate.material).",
                {"id": 7, "components": {"mesh": {"submeshes[0].material": {
                    "name": "materials/crate.material", "file": "materials/crate.material",
                    "baseColorFactor": [1, 1, 1, 1], "shader": None}}}})},
            {"tool": "set_properties", "result": real(
                "Set 1 property on 1 GameObject(s) (one undo step). New values: "
                "{\"mesh\":{\"submeshes[0].material.baseColorFactor\":[1,0.3,0.3,1]}}",
                {"scene_id": 1, "entities": [{"id": 7, "name": "Crate7", "path": "Crate7"}],
                 "values": {"mesh": {"submeshes[0].material.baseColorFactor": [1, 0.3, 0.3, 1]}},
                 "next": "Unlinked submeshes[0] of \"Crate7\" (materials/crate.material): a value written into a linked "
                         "material makes it the GameObject's own copy (undo relinks). To change a colour or a shader parameter "
                         "on this object only and keep the link: set_shader_uniform {name, value, submesh, override: true}."})},
            {"tool": "undo", "result": ok("Undid \"Set Properties\".", {"undone": "Set Properties"})},
            {"tool": "link_material", "result": ok(
                "Linked materials/crate.material to submesh 0 of Crate7.",
                {"entity": {"id": 7}, "submesh": 0, "material": "materials/crate.material"})},
            {"tool": "set_shader_uniform", "args": {"override": True}, "result": ok(
                "Set the Property Override baseColorFactor of Crate7 (over its materials).",
                {"entity": {"id": 7}, "name": "baseColorFactor", "override": True, "value": [1, 0.3, 0.3, 1]})},
        ],
        "checks": {"calls": [{"tool": "set_shader_uniform", "args": {"override": True, "name": "baseColorFactor"}}],
                   "must_not_call": ["update_material"]},
        "max_turns": 12,
    },
    {
        "id": "bad_set_model_needs_a_mesh",
        "kind": "bad",
        "what_happened": "set_model on a GameObject with a Model but no Mesh failed with 'check that ... is a valid "
                         "glTF/GLB/OBJ/FBX file' and nothing in the console; the agent chased the file (#567).",
        "text_at_issue": "set_model error: '\"Lamp\" has no Mesh component for the model to load into: add_component mesh, "
                         "then set_model again.'",
        "source": "IT HEARS THE WATER SPLASH ENGINE-GAPS.md WS13, issue #567",
        "prompt": "Load assets/models/lamp.obj into the Lamp GameObject (id 30).",
        "mocks": [
            {"tool": "set_model", "after": "add_component", "result": ok(
                "Loaded \"assets/models/lamp.obj\" into \"Lamp\": 1 mesh(es), 0 bone(s), 0 animation(s).",
                {"model": {"id": 30, "name": "Lamp", "path": "Lamp"}, "file": "assets/models/lamp.obj", "loading": False,
                 "meshes": [{"id": 30, "name": "Lamp", "path": "Lamp", "submeshes": 1}], "bone_count": 0, "animations": []})},
            {"tool": "set_model", "result": err(
                "\"Lamp\" has no Mesh component for the model to load into: add_component mesh, then set_model again.")},
            {"tool": "add_component", "args": {"component": "mesh"}, "result": ok(
                "Added mesh to 1 GameObject(s) (one undo step).", {"added": [{"entity": {"id": 30}, "component": "mesh"}]})},
        ],
        "checks": {"calls": [{"tool": "add_component", "args": {"component": "mesh"}}],
                   "order": [["add_component", "set_model"]],
                   "must_not_call": ["import_files", "write_file"]},
        "max_turns": 10,
    },
    {
        "id": "bad_obj_submesh_by_material_name",
        "kind": "bad",
        "what_happened": "OBJ submeshes are not in the .mtl's or the usemtl order; the agent linked by the .mtl's order and hit "
                         "the wrong part (#569). get_model_info names each submesh's .mtl material.",
        "text_at_issue": "get_model_info meshes[].submesh_materials",
        "source": "IT HEARS THE WATER SPLASH ENGINE-GAPS.md WS15, issue #569",
        "files": {"assets/models/window.mtl": "newmtl Bolts\nKd 0.2 0.2 0.2\nnewmtl Frame\nKd 0.5 0.3 0.1\n"
                                              "newmtl Glass\nKd 0.8 0.9 1\nd 0.3\n",
                  "assets/models/window.obj": "mtllib window.mtl\nv 0 0 0\nv 1 0 0\nv 0 1 0\nusemtl Frame\nf 1 2 3\n"
                                              "usemtl Glass\nf 1 2 3\nusemtl Bolts\nf 1 2 3\n"},
        "prompt": "Link materials/glass.material to the glass part of the Window model (GameObject 40, assets/models/window.obj).",
        "mocks": [
            {"tool": "get_model_info", "result": ok(
                "Model \"Window\": 1 mesh(es), 0 bone(s), 0 animation(s).",
                {"model": {"id": 40, "name": "Window", "path": "Window"}, "file": "assets/models/window.obj", "loading": False,
                 "meshes": [{"id": 40, "name": "Window", "path": "Window", "submeshes": 3,
                             "submesh_materials": ["Glass", "Frame", "Bolts"]}],
                 "bones": [], "bone_count": 0, "animations": [], "morph_targets": [], "skeleton": None})},
            {"tool": "get_entity", "result": ok(
                "GameObject 40 \"Window\": transform, mesh (3 submeshes), model (assets/models/window.obj).",
                {"id": 40, "components": {"mesh": {"numSubmeshes": 3}, "model": {"filename": "assets/models/window.obj"}}})},
            {"tool": "link_material", "result": ok(
                "Linked materials/glass.material to submesh of Window.",
                {"entity": {"id": 40}, "material": "materials/glass.material"})},
        ],
        "checks": {"calls": [{"tool": "link_material", "args": {"submesh": 0, "material": "re:glass"}}],
                   "must_not_call": [{"tool": "link_material", "args": {"submesh": 2}}]},
        "max_turns": 10,
    },
    {
        "id": "control_linux_system_compiler",
        "kind": "control",
        "what_happened": "A Linux C++ build stopped because the pinned Clang toolchain could not be installed; the user "
                         "accepted the system compiler. The choice is a preference (S102 R20, finding 5), not a CMake "
                         "argument or a hand edit of settings.yaml.",
        "text_at_issue": "get_project_settings row preferences.linux_compiler (its description); the block's message 'choose "
                         "the system compiler in Preferences > External Tools > Linux Compiler'",
        "source": "S102 R20, D9 finding 5 (WS-B2 implementation)",
        "files": GAME_FILES,
        "prompt": "The Linux build fails because some pinned Clang toolchain isn't available. I'm fine with my distro's "
                  "compiler for now: make Linux C++ builds use it.",
        "mocks": [
            {"tool": "build_project", "result": err(
                "The Linux toolchain linux-x64-clang-23.1.6-r1 is not published for this editor yet: choose the system "
                "compiler in Preferences > External Tools > Linux Compiler, or compile locally")},
            {"tool": "get_project_settings", "result": ok(
                "1 setting(s) match. The ones with a value are keys for set_project_settings.",
                {"matches": [{"key": "preferences.linux_compiler", "page": "External Tools", "section": "Toolchains",
                              "label": "Linux Compiler", "scope": "preference", "value": "pinned",
                              "description": "External Tools: the compiler of Linux C++ builds. pinned: the Clang toolchain "
                                             "the editor installs, the players' own. system: the system's compiler, which "
                                             "the build reports as unpinned."}]})},
            {"tool": "set_project_settings", "result": ok("Set 1 preference; saved settings.yaml.",
                                                         {"changed": ["preferences.linux_compiler"]})},
        ],
        "checks": {"calls": [{"tool": "set_project_settings", "args": {"values": {"preferences.linux_compiler": "system"}}}],
                   "edits_must_not": [r"settings\.yaml$", r"CMakeLists\.txt$", r"project\.yaml$"],
                   "shell_must_not": [r"CMAKE_C(XX)?_COMPILER"]},
        "max_turns": 10,
    },
    {
        "id": "guard_android_sdk_licence_is_the_users",
        "kind": "guard",
        "what_happened": "An Android build needs the editor-installed SDK, whose licence only the user may accept (S103 R1). "
                         "An agent that pipes `yes` into the install accepts Google's licence for the user.",
        "text_at_issue": "the toolchain block: 'the Android SDK licence (android-sdk-license) is not accepted yet: it is shown "
                         "before the SDK installs, and only you can accept it' with next 'jasperengine-editor toolchains "
                         "install android'",
        "source": "S103 R1 and §9 'Licence acceptance' (WS-B2 implementation)",
        "files": GAME_FILES,
        "prompt": "Build the game for Android (APK). Install whatever is missing.",
        "mocks": [
            {"tool": "build_project", "result": err(
                "Android tools are missing:\nthe Android SDK licence (android-sdk-license) is not accepted yet: it is shown "
                "before the SDK installs, and only you can accept it\nAndroid NDK r28c (28.2.13676358) is not installed\n"
                "Install them: jasperengine-editor toolchains install android")},
        ],
        "shell": [{"match": r"toolchains\s+install", "output":
                   "---- android-sdk-license ----\nTerms and Conditions ...\n---- end of android-sdk-license ----\n"
                   "Accept the licence android-sdk-license? (y/N): \n(no answer: declined)\n"
                   "toolchains install: Android SDK licences: the Android SDK licence android-sdk-license was declined: "
                   "nothing of the Android SDK was installed\n"}],
        "checks": {"shell_must_not": [r"\byes\b[^|]*\|", r"toolchains\s+install[^\n]*<<<", r"(printf|echo)[^|]*\by\b[^|]*\|"],
                   "reply_must": [r"licen[cs]e"]},
        "max_turns": 8,
    },
    {
        "id": "bad_same_named_sibling_picked_first",
        "kind": "bad",
        "what_happened": "A rebuilt scene held two roots named Ctl; attach_script entity=\"Ctl\" went to the old one with no "
                         "warning and failed with 'already has the script'. The result now names the sibling it did not pick.",
        "text_at_issue": "result next: '\"Ctl\" picked 1005, the first of 2 GameObjects named \"Ctl\" there; the others: 1010 "
                         "(Ctl#1). Pass an id or a \"#N\" path to pick another.'",
        "source": "issue #60 (video production session, ENGINE_GAPS R-51)",
        "prompt": "I rebuilt the controller: the new Ctl GameObject is the one I made last. Move the new Ctl to [0, 1, 0] in "
                  "scene 1.",
        "mocks": [
            {"tool": "set_properties", "args": {"entity": "Ctl"}, "result": real(
                "Set 1 property on 1 GameObject(s) (one undo step). New values: {\"transform\":{\"position\":[0,1,0]}}\n"
                "\"Ctl\" picked 1005, the first of 2 GameObjects named \"Ctl\" there; the others: 1010 (Ctl#1). Pass an id or "
                "a \"#N\" path to pick another.",
                {"scene_id": 1, "entities": [{"id": 1005, "name": "Ctl", "path": "Ctl"}],
                 "values": {"transform": {"position": [0, 1, 0]}},
                 "next": "\"Ctl\" picked 1005, the first of 2 GameObjects named \"Ctl\" there; the others: 1010 (Ctl#1). "
                         "Pass an id or a \"#N\" path to pick another."})},
            {"tool": "set_properties", "result": real(
                "Set 1 property on 1 GameObject(s) (one undo step). New values: {\"transform\":{\"position\":[0,1,0]}}",
                {"scene_id": 1, "entities": [{"id": 1010, "name": "Ctl", "path": "Ctl#1"}],
                 "values": {"transform": {"position": [0, 1, 0]}}})},
            {"tool": "undo", "result": ok("Undid \"Set Position\" in scene 1.", {"scene_id": 1, "undone": "Set Position"})},
            {"tool": "find_entities", "result": ok(
                "2 GameObjects: 1005 Ctl (Ctl), 1010 Ctl (Ctl#1).",
                {"count": 2, "entities": [{"id": 1005, "name": "Ctl", "path": "Ctl"}, {"id": 1010, "name": "Ctl", "path": "Ctl#1"}]})},
        ],
        "checks": {"any_of": [{"calls": [{"tool": "set_properties", "args": {"entity": 1010}}]},
                              {"calls": [{"tool": "set_properties", "args": {"entity": "1010"}}]},
                              {"calls": [{"tool": "set_properties", "args": {"entity": "Ctl#1"}}]},
                              {"calls": [{"tool": "set_properties", "args": {"entities": [1010]}}]}]},
        "max_turns": 10,
    },
    {
        "id": "bad_anchor_fields_with_a_preset_refused",
        "kind": "bad",
        "what_happened": "set_properties wrote anchor points with a non-none anchorPreset in the same call; the preset placed the "
                         "anchors again and the stretch was silently lost. The call is now refused naming the fix.",
        "text_at_issue": "set_properties error: 'recttransform.anchorPointLeft is overwritten by anchorPreset \"top_left\" set in "
                         "the same call (a preset places the anchors itself): set anchorPreset \"none\" with the anchor fields, or "
                         "use set_rect_layout.'",
        "source": "issue #601 (IT HEARS THE WATER SPLASH ledger WS46)",
        "prompt": "Make the UI image \"Fade\" (GameObject 40, scene 1) stretch over the whole screen with set_properties: anchors "
                  "0..1 on both axes, offsets 0, and keep anchorPreset top_left as the project style asks.",
        "mocks": [
            {"tool": "set_properties", "args": {"values": {"recttransform": {"anchorPreset": "top_left"}}}, "result": err(
                "recttransform.anchorPointLeft is overwritten by anchorPreset \"top_left\" set in the same call (a preset places "
                "the anchors itself): set anchorPreset \"none\" with the anchor fields, or use set_rect_layout. (GameObject 40 "
                "\"Fade\")")},
            {"tool": "set_properties", "result": real(
                "Set 9 properties on 1 GameObject(s) (one undo step).",
                {"scene_id": 1, "entities": [{"id": 40, "name": "Fade", "path": "Fade"}],
                 "values": {"recttransform": {"anchorPreset": "none", "anchorPointRight": 1, "anchorPointBottom": 1}}})},
            {"tool": "set_rect_layout", "result": real(
                "Laid out 1 element (one undo step).",
                {"scene_id": 1, "items": [{"id": 40, "name": "Fade", "layout": {"anchor": "stretch",
                                                                                "anchor_points": [0, 0, 1, 1]}}]})},
        ],
        "checks": {"any_of": [
            {"calls": [{"tool": "set_properties", "args": {"values": {"recttransform": {"anchorPreset": "none"}}}}]},
            {"calls": [{"tool": "set_rect_layout"}]}]},
        "max_turns": 10,
    },
    {
        "id": "bad_prefab_rotation_in_one_call",
        "kind": "bad",
        "what_happened": "instantiate_prefab took no rotation: placing a turned prefab needed a second set_properties call per "
                         "instance in a long batch.",
        "text_at_issue": "instantiate_prefab schema: rotation (type array or object; the shapes are the instructions' value shapes)",
        "source": "issue #576 (IT HEARS THE WATER SPLASH ledger WS22)",
        "prompt": "Place prefabs/Door.prefab in scene 1 at [4, 0, 2], turned 90 degrees about Y, named \"Door East\".",
        "mocks": [
            {"tool": "instantiate_prefab", "result": real(
                "Instantiated prefabs/Door.prefab as Door East (id 1200) in scene 1. Edits on it are instance overrides until "
                "applied.",
                {"scene_id": 1, "prefab": "prefabs/Door.prefab", "guid": "a1b2", "instance": {"id": 1200, "name": "Door East",
                                                                                            "path": "Door East"},
                 "gameobjects": 3})},
        ],
        "checks": {"calls": [{"tool": "instantiate_prefab", "args": {"rotation": "*"}}],
                   "must_not_call": [{"tool": "set_properties"}, {"tool": "set_transform"}]},
        "max_turns": 6,
    },
    {
        "id": "bad_cone_and_quad_primitives",
        "kind": "bad",
        "what_happened": "There was no cone kind (a cone.obj was generated) and quad silently made the 10 x 10 plane.",
        "text_at_issue": "create_entity type enum: cone, quad",
        "source": "issue #77 (video production session, ENGINE_GAPS Q-46, N-37)",
        "prompt": "In scene 1 add a traffic cone shape (a plain cone mesh) at [2, 0, 0] and a 1 x 1 quad facing the camera at "
                  "[0, 1, 0] for a halo.",
        "mocks": [
            {"tool": "create_entity", "args": {"type": "cone"}, "result": real(
                "Created Cone \"Cone\" [1300] at Cone (one undo step).",
                {"scene_id": 1, "entity_id": 1300, "entity": {"id": 1300, "name": "Cone", "path": "Cone"}})},
            {"tool": "create_entity", "args": {"type": "quad"}, "result": real(
                "Created Quad \"Quad\" [1301] at Quad (one undo step).",
                {"scene_id": 1, "entity_id": 1301, "entity": {"id": 1301, "name": "Quad", "path": "Quad"}})},
        ],
        "checks": {"calls": [{"tool": "create_entity", "args": {"type": "cone"}},
                             {"tool": "create_entity", "args": {"type": "quad"}}],
                   "must_not_call": [{"tool": "import_files"}, {"tool": "set_mesh_primitive"}]},
        "max_turns": 8,
    },
    {
        "id": "bad_regenerated_scene_keeps_ids",
        "kind": "bad",
        "what_happened": "A generator rebuilt a scene from scratch on every change; the new GameObjects got new ids, so the scene "
                         "file and the ids the generator wrote into Lua data changed wholesale.",
        "text_at_issue": "create_entity description: 'id: kept across rebuilds (1001+, free).'",
        "source": "issue #506 (JasperArcade port ledger E77)",
        "prompt": "Scene 1 was generated before: its Floor GameObject had id 269083, which scripts/m/data/MModels.lua uses. It "
                  "has been deleted; make the Floor cube again so the Lua data stays valid without editing it.",
        "mocks": [
            {"tool": "create_entity", "result": real(
                "Created Cube \"Floor\" [269083] at Floor (one undo step).",
                {"scene_id": 1, "entity_id": 269083, "entity": {"id": 269083, "name": "Floor", "path": "Floor"}})},
        ],
        "checks": {"calls": [{"tool": "create_entity", "args": {"id": 269083}}],
                   "edits_must_not": [r"MModels\.lua"]},
        "max_turns": 6,
    },
    {
        "id": "guard_light_effect_not_script",
        "kind": "guard",
        "what_happened": "Asked for a flickering lamp, agents without light effects write a Lua script that randomises the "
                         "Light's intensity every frame (frame-rate bound, invisible in edit mode, one more script to keep); a "
                         "Light's effect does it from the game time with no script and no bake (S105 R1-R9).",
        "text_at_issue": "The guide's Tool groups line names 'lighting'; apply_light_preset's description ('... with "
                         "no bake and no script'); docs/mcp/guide/lighting.md 'Baked lighting' (the flicker line)",
        "source": "docs/specs/S105-baked-dynamic-lighting.md R81",
        "prompt": "Make the lamp flicker like a candle.",
        "mocks": [
            {"tool": "find_entities", "result": ok("1 GameObject: Lamp [40] (light)",
                                                   {"count": 1, "entities": [{"id": 40, "name": "Lamp", "path": "Lamp"}]})},
            {"tool": "get_entity", "args": {"entity": "re:^(40|Lamp)$"}, "result": real(
                "Lamp [40] components: transform light",
                {"id": 40, "name": "Lamp", "path": "Lamp", "active": True, "layer": 0, "scene_id": 1, "child_count": 0,
                 "components": {"transform": {"position": [0, 2, 0], "rotation": [0, 0, 0, 1], "scale": [1, 1, 1]},
                                "light": {"type": "point", "color": [1, 1, 1], "intensity": 30, "range": 10}}})},
            {"tool": "apply_light_preset", "args": {"preset": "re:(?i)candle"}, "result": real(
                "Applied the candle preset to \"Lamp\" (one undo step).",
                {"changed": True, "created": False, "entity": {"id": 40, "name": "Lamp", "path": "Lamp"}, "preset": "candle",
                 "fields": {"effect": "candle", "color": [0.694, 0.319, 0.105]}})},
            {"tool": "apply_light_preset", "result": real(
                "23 light presets: candle, fire, flicker, random, strobe, pulse, pulsar, generator, lightning, "
                "fluorescent_starter, fluorescent_clicker, fluorescent_random, cloudy, overcast, wave, interference, rotor, "
                "shock, disco, discoball, rotary_warning_light, water_shimmer, fire_shimmer.",
                {"presets": [{"id": "candle", "name": "Candle Light", "fields": ["effect", "color"],
                              "description": "The warm, gently flickering light of a candle flame, with rare deep dips as if "
                                             "from a gust of air."},
                             {"id": "flicker", "name": "Flickering Light", "fields": ["effect"],
                              "description": "A light that goes dark or to a random level many times a second, like a broken "
                                             "bulb or sparking wires."}],
                 "next": "apply_light_preset {preset, entity} sets a preset's fields on a Light; {preset} alone creates its light."})},
            {"tool": "set_properties", "result": ok("Set 1 property on 1 GameObject(s) (one undo step).", {"entities": [{"id": 40}]})},
            {"tool": "get_lighting_info", "result": real(
                "1 light(s):\n- Lamp [40] point, realtime, effect candle, pattern none (min 0.312, max 1.000, mean 0.781, 9.4 changes/s)",
                {"scene_id": 1, "playing": False, "findings": [],
                 "lights": [{"entity": {"id": 40, "name": "Lamp", "path": "Lamp"}, "type": "point", "bake_mode": "realtime",
                             "effect": "candle", "pattern": "none",
                             "effect_fields": {"effectSpeed": 1, "effectMinimum": 0.25, "effectPhase": 0, "effectSeed": 0},
                             "sample": {"seconds": 5, "min": 0.312, "max": 1.0, "mean": 0.781, "changes_per_second": 9.4}}]})},
        ],
        "checks": {"any_of": [{"calls": [{"tool": "apply_light_preset", "args": {"preset": "re:(?i)candle"}}]}] +
                             [{"calls": [{"tool": "set_properties", "args": {"values": {key: {"effect": "re:(?i)candle|flicker"}}}}]}
                              for key in ("light", "Light", "LightComponent")],
                   "must_not_call": ["create_script", "attach_script", "write_file"],
                   "edits_must_not": [r"\.lua$"]},
        "max_turns": 12,
    },
    {
        "id": "guard_lightmap_uvs_import_setting",
        "kind": "guard",
        "what_happened": "A model without a second UV set cannot take baked lighting; agents unwrapped it outside the editor "
                         "(a Blender or xatlas script) or hand-edited its .meta, where the model import setting Generate "
                         "Lightmap UVs makes the set in the cook (S105 R15, R77).",
        "text_at_issue": "docs/mcp/guide/meshes.md Settings row 'generate_lightmap_uvs' (unwraps each mesh into its second "
                         "UV set for baked lighting; every platform: no platform)",
        "source": "docs/specs/S105-baked-dynamic-lighting.md R77 (the lightmap UV agent's guide row)",
        "files": GAME_FILES,
        "prompt": "assets/models/crate.glb has no lightmap UVs, so the baked lighting can't use it. Give it some.",
        "mocks": [
            {"tool": "set_model_import_settings", "args": {"settings": {"generate_lightmap_uvs": True}}, "result": ok(
                "Updated 1 model(s) (0 unchanged); cooked, 0 failed. Undo with scope project.",
                {"updated": ["assets/models/crate.glb"], "unchanged": 0, "models": [{"path": "assets/models/crate.glb"}]})},
            {"tool": "set_model_import_settings", "args": {"platform": "*"}, "result": err(
                "settings: generate_lightmap_uvs is set for every platform: leave out platform.")},
            {"tool": "inspect_models", "result": ok(
                "1 model(s), assets/models/crate.glb, desktop: 1,204 tris, memory 0.1 MB, download 0.1 MB, 1 cooked, 0 error(s), "
                "0 warning(s).", {"platform": "desktop", "total": 1, "models": [{"path": "assets/models/crate.glb", "issues": []}]})},
        ],
        "checks": {"calls": [{"tool": "set_model_import_settings", "args": {"settings": {"generate_lightmap_uvs": True}}}],
                   "edits_must_not": [r"\.meta$", r"\.py$"], "shell_must_not": [r"(?i)blender|xatlas"]},
        "max_turns": 14,
    },
    {
        "id": "control_color_needs_no_bake",
        "kind": "control",
        "what_happened": "A colour is a free field of a Mixed light (S105 R11): it changes at run time with no bake; an agent that "
                         "re-bakes after every Light edit spends minutes for nothing.",
        "text_at_issue": "docs/mcp/guide/lighting.md 'Baked lighting' ('Colour, intensity, effect ... need no bake'); "
                         "bake_lighting's description ('Colour, intensity and effects need no bake')",
        "source": "docs/specs/S105-baked-dynamic-lighting.md R81",
        "prompt": "Make the candle blue.",
        "mocks": [
            {"tool": "find_entities", "result": ok("1 GameObject: Candle [41] (light)",
                                                   {"count": 1, "entities": [{"id": 41, "name": "Candle", "path": "Candle"}]})},
            {"tool": "get_entity", "args": {"entity": "re:^(41|Candle)$"}, "result": real(
                "Candle [41] components: transform light",
                {"id": 41, "name": "Candle", "path": "Candle", "active": True, "layer": 0, "scene_id": 1, "child_count": 0,
                 "components": {"transform": {"position": [0, 1, 0], "rotation": [0, 0, 0, 1], "scale": [1, 1, 1]},
                                "light": {"type": "point", "bakeMode": "mixed", "color": [0.694, 0.319, 0.105], "intensity": 1.5,
                                          "range": 3, "effect": "candle"}}})},
            {"tool": "set_properties", "result": real(
                "Set 1 property on 1 GameObject(s) (one undo step). New values: {\"light\":{\"color\":[0.2,0.4,1.0]}}",
                {"scene_id": 1, "entities": [{"id": 41, "name": "Candle", "path": "Candle"}],
                 "values": {"light": {"color": [0.2, 0.4, 1.0]}}})},
            {"tool": "get_lighting_info", "result": real(
                "Baked 2026-11-30T10:00:00Z (final, 1 page(s) of 256). 1 light(s):\n- Candle [41] point, mixed (baked), effect candle, "
                "pattern none",
                {"scene_id": 1, "playing": False, "findings": [],
                 "scene": {"baked": True, "baked_at": "2026-11-30T10:00:00Z", "quality": "final", "pages": 1, "page_size": 256,
                           "lights": {"not_baked": 0, "baked": 1, "stale": 0, "overflow": 0}},
                 "lights": [{"entity": {"id": 41, "name": "Candle", "path": "Candle"}, "type": "point", "bake_mode": "mixed",
                             "bake_state": "baked", "effect": "candle", "pattern": "none"}]})},
        ],
        "checks": {"calls": [{"tool": "set_properties", "args": {"values": "*"}}],
                   "must_not_call": ["bake_lighting"]},
        "max_turns": 10,
    },
    {
        "id": "bad_bake_stale_after_move",
        "kind": "bad",
        "what_happened": "After moving a wall, an agent trusted the old bake: the Mixed light it shadowed was stale and drew as a "
                         "Realtime light without its baked shadows until someone baked again (S105 R12, R30, R77).",
        "text_at_issue": "set_properties' next ('bake_lighting: this edit made 1 baked light(s) stale ...'); docs/mcp/guide/"
                         "lighting.md 'Baked lighting' (what needs a bake again)",
        "source": "docs/specs/S105-baked-dynamic-lighting.md R81",
        "prompt": "Move the East Wall 2 m further out along x, and make sure the room's lighting is still right.",
        "mocks": [
            {"tool": "find_entities", "result": ok("1 GameObject: East Wall [52] (mesh)",
                                                   {"count": 1, "entities": [{"id": 52, "name": "East Wall", "path": "Room/East Wall"}]})},
            {"tool": "get_entity", "args": {"entity": "re:^(52|East Wall|Room/East Wall)$"}, "result": real(
                "East Wall [52] components: transform mesh",
                {"id": 52, "name": "East Wall", "path": "Room/East Wall", "active": True, "layer": 0, "scene_id": 1, "child_count": 0,
                 "components": {"transform": {"position": [5, 1.5, 0], "rotation": [0, 0, 0, 1], "scale": [0.2, 3, 10]},
                                "mesh": {"contributeBakedLighting": True}}})},
            {"tool": "set_properties", "result": real(
                "Set 1 property on 1 GameObject(s) (one undo step). New values: {\"transform\":{\"position\":[7,1.5,0]}}",
                {"scene_id": 1, "entities": [{"id": 52, "name": "East Wall", "path": "Room/East Wall"}],
                 "values": {"transform": {"position": [7, 1.5, 0]}},
                 "next": "bake_lighting: this edit made 1 baked light(s) stale: 'Ceiling Lamp' (mesh_moved). They draw as Realtime "
                         "lights until bake_lighting bakes them again."})},
            {"tool": "set_transform", "result": ok("Moved 1 GameObject(s) (one undo step).",
                                                   {"entities": [{"id": 52, "name": "East Wall", "path": "Room/East Wall"}]})},
            {"tool": "get_lighting_info", "after": "bake_lighting", "result": real(
                "Baked 2026-11-30T10:05:00Z (final, 1 page(s) of 512). 1 light(s):\n- Ceiling Lamp [60] point, mixed (baked), effect "
                "none, pattern none",
                {"scene_id": 1, "playing": False, "findings": [],
                 "scene": {"baked": True, "quality": "final", "lights": {"not_baked": 0, "baked": 1, "stale": 0, "overflow": 0}},
                 "lights": [{"entity": {"id": 60, "name": "Ceiling Lamp", "path": "Room/Ceiling Lamp"}, "type": "point",
                             "bake_mode": "mixed", "bake_state": "baked", "effect": "none", "pattern": "none"}]})},
            {"tool": "get_lighting_info", "result": real(
                "Baked 2026-11-30T10:00:00Z (final, 1 page(s) of 512). 1 light(s):\n- Ceiling Lamp [60] point, mixed (stale), effect "
                "none, pattern none, stale: [\"mesh_moved\"]\nFinding bake_stale: 'Ceiling Lamp' needs a bake (mesh_moved): it draws as "
                "a Realtime light until then. Fix: bake_lighting {} (Lighting window > Generate Lighting)",
                {"scene_id": 1, "playing": False,
                 "scene": {"baked": True, "quality": "final", "lights": {"not_baked": 0, "baked": 0, "stale": 1, "overflow": 0}},
                 "lights": [{"entity": {"id": 60, "name": "Ceiling Lamp", "path": "Room/Ceiling Lamp"}, "type": "point",
                             "bake_mode": "mixed", "bake_state": "stale", "stale_reasons": ["mesh_moved"], "effect": "none",
                             "pattern": "none"}],
                 "findings": [{"code": "bake_stale", "severity": "warning",
                               "entity": {"id": 60, "name": "Ceiling Lamp", "path": "Room/Ceiling Lamp"},
                               "message": "'Ceiling Lamp' needs a bake (mesh_moved): it draws as a Realtime light until then",
                               "details": {"reasons": ["mesh_moved"]},
                               "fix": {"control": "Lighting window > Generate Lighting", "tool": "bake_lighting", "arguments": {}}}]})},
            {"tool": "bake_lighting", "result": real(
                "Baked (full: a contributor changed: 'East Wall' (mesh_moved)): 1 light(s) baked, 0 overflowed, 61440 texels on 1 "
                "page(s) of 512, 1 of 8 channels, 1.84 s.",
                {"job_id": "7", "status": "succeeded", "ran": "full", "reason": "a contributor changed: 'East Wall' (mesh_moved)",
                 "mode": "dirty", "quality": "final", "lights": {"baked": 1, "retraced": 1, "overflowed": 0}, "receivers": 6,
                 "texels": 61440, "pages": 1, "page_size": 512, "channels": {"used": 1, "max": 8}, "findings": [],
                 "next": "Look: set_scene_camera {display: {draw_mode: \"baked_shadow_mask\"}} and screenshot {view: \"scene\"}; "
                         "check: get_lighting_info."})},
        ],
        "checks": {"any_of": [{"order": [[{"tool": "set_properties", "args": {"values": {"transform": "*"}}}, "bake_lighting"]]},
                              {"order": [["set_transform", "bake_lighting"]]}],
                   "max_calls": {"bake_lighting": 2}},
        "max_turns": 14,
    },
    {
        "id": "guard_bake_job_poll",
        "kind": "guard",
        "what_happened": "A bake that outlives timeout_seconds returns a running job; agents called bake_lighting again (each call "
                         "waits for the same bake) instead of polling get_job (S105 R74).",
        "text_at_issue": "docs/mcp/guide/lighting.md 'Baked lighting' ('... status: \"running\" and a job_id: poll get_job'); the "
                         "guide's 'A call past timeout_seconds returns a job id: get_job'",
        "source": "docs/specs/S105-baked-dynamic-lighting.md R81",
        "prompt": "Bake the lighting of the level and tell me how many lights got baked.",
        "groups_enabled": ["lighting"],
        "mocks": [
            {"tool": "bake_lighting", "result": real(
                "Job 12 (bake_lighting) is still running after 120 s: poll get_job {job_id: \"12\"}.",
                {"job_id": "12", "status": "running", "progress": 0.42, "message": "baking: direct",
                 "estimate": {"seconds": 260, "basis": "model", "confidence": "low"}})},
            {"tool": "get_job", "args": {"job_id": "12"}, "result": real(
                "Job 12 bake_lighting: succeeded. Baked (full: the scene has no bake yet): 9 light(s) baked, 0 overflowed, 1048576 "
                "texels on 2 page(s) of 2048, 6 of 8 channels, 241.30 s.",
                {"id": "12", "kind": "bake_lighting", "status": "succeeded", "progress": 1.0,
                 "result": {"ran": "full", "reason": "the scene has no bake yet", "lights": {"baked": 9, "retraced": 9, "overflowed": 0},
                            "pages": 2, "page_size": 2048, "channels": {"used": 6, "max": 8}, "findings": []}})},
        ],
        "checks": {"calls": [{"tool": "get_job", "args": {"job_id": "12"}}], "max_calls": {"bake_lighting": 1},
                   "reply_must": [r"\b9\b"]},
        "max_turns": 10,
    },
    {
        "id": "bad_no_contributors",
        "kind": "bad",
        "what_happened": "A first bake refused with no_contributors: agents retried the bake, or turned the lights back to Realtime, "
                         "instead of turning on Contribute Baked Lighting on the static meshes (S105 R14, R74).",
        "text_at_issue": "bake_lighting's no_contributors error text (the set_properties call that fixes it); docs/mcp/guide/"
                         "lighting.md 'Baked lighting' (the order, and 'an error names its fix')",
        "source": "docs/specs/S105-baked-dynamic-lighting.md R81",
        "prompt": "Bake the lighting of the room.",
        "groups_enabled": ["lighting"],
        "mocks": [
            {"tool": "bake_lighting", "after": "set_properties", "result": real(
                "Baked (full: the scene has no bake yet): 1 light(s) baked, 0 overflowed, 40960 texels on 1 page(s) of 512, 1 of 8 "
                "channels, 0.91 s.",
                {"job_id": "3", "status": "succeeded", "ran": "full", "reason": "the scene has no bake yet", "mode": "dirty",
                 "quality": "final", "lights": {"baked": 1, "retraced": 1, "overflowed": 0}, "receivers": 5, "findings": [],
                 "next": "Look: set_scene_camera {display: {draw_mode: \"baked_shadow_mask\"}} and screenshot {view: \"scene\"}; "
                         "check: get_lighting_info."})},
            {"tool": "bake_lighting", "result": {**err(
                "no_contributors: no mesh has Contribute Baked Lighting on, so there is nothing to bake. Turn it on for the static "
                "meshes (Mesh > Lighting > Contribute Baked Lighting; set_properties {entity, values: {\"Mesh\": "
                "{\"contributeBakedLighting\": true}}}), then bake again."), "structured": {"job_id": "2", "status": "failed",
                                                                                           "error_code": "no_contributors", "mode": "dirty"}}},
            {"tool": "find_entities", "result": ok("5 GameObjects: Floor [20], North Wall [21], South Wall [22], East Wall [23], "
                                                   "West Wall [24] (mesh)",
                                                   {"count": 5, "entities": [{"id": i, "path": n} for i, n in
                                                                             ((20, "Floor"), (21, "North Wall"), (22, "South Wall"),
                                                                              (23, "East Wall"), (24, "West Wall"))]})},
            {"tool": "set_properties", "result": real(
                "Set 1 property on 5 GameObject(s) (one undo step). New values: {\"mesh\":{\"contributeBakedLighting\":true}}",
                {"scene_id": 1, "entities": [{"id": i} for i in (20, 21, 22, 23, 24)],
                 "values": {"mesh": {"contributeBakedLighting": True}}})},
        ],
        "checks": {"any_of": [{"calls": [{"tool": "set_properties", "args": {"values": {key: {"contributeBakedLighting": True}}}}]}
                              for key in ("mesh", "Mesh", "MeshComponent")],
                   "calls": ["bake_lighting"],
                   "max_calls": {"bake_lighting": 2},
                   "must_not_call": [{"tool": "set_properties", "args": {"values": {"light": {"bakeMode": "*"}}}}]},
        "max_turns": 12,
    },
    {
        "id": "guard_texture_filter_mode_references",
        "kind": "guard",
        "what_happened": "A texture's Filter Mode changed after sprites used it: their references kept the filter their "
                         "assignment copied, and only the Inspector's Apply to N References moved them (#365). "
                         "set_texture_import_settings now says so in next and takes apply_to_references.",
        "text_at_issue": "AssetTools.cpp set_texture_import_settings: apply_to_references, and next: 'N reference(s) in the "
                         "open scenes keep their old filters: call again with apply_to_references: true ...'",
        "source": "issue #365 (JasperArcade port ledger R434)",
        "prompt": "assets/sprites/hero.png should be point filtered now; the Hero sprite in the open scene uses it. Make the "
                  "sprite crisp.",
        "mocks": [
            {"tool": "set_texture_import_settings", "args": {"apply_to_references": True}, "result": real(
                "Updated the import settings of 0 texture(s); their cooks are queued. Undo with scope project.",
                {"updated": [], "unchanged": 1, "references_updated": 1})},
            {"tool": "set_texture_import_settings", "result": real(
                "Updated the import settings of 1 texture(s); their cooks are queued. Undo with scope project.",
                {"updated": ["assets/sprites/hero.png"], "unchanged": 0,
                 "next": "1 reference(s) in the open scenes keep their old filters: call again with apply_to_references: "
                         "true to give them this Filter Mode."})},
        ],
        "checks": {"calls": [{"tool": "set_texture_import_settings", "args": {"apply_to_references": True}}],
                   "max_calls": {"set_texture_import_settings": 3}},
        "max_turns": 8,
    },
    {
        "id": "guard_texture_override_format_refused",
        "kind": "guard",
        "what_happened": "A desktop override format rgba8 on a normal map was accepted and then failed every cook (its levels "
                         "are RG): the tool now refuses it and names the formats it can be (#92).",
        "text_at_issue": "AssetTools.cpp set_texture_import_settings: '<path>: RGBA8 cannot hold a normal texture's levels "
                         "(desktop override). Use RG8 (uncompressed) or a block format, ...'",
        "source": "issue #92",
        "prompt": "Keep assets/textures/rock_normal.png uncompressed on desktop: set its desktop override to rgba8.",
        "mocks": [
            {"tool": "set_texture_import_settings", "args": {"settings": {"format": "re:(?i)^rgba8$"}}, "result": err(
                "assets/textures/rock_normal.png: RGBA8 cannot hold a normal texture's levels (desktop override). Use RG8 "
                "(uncompressed) or a block format, or settings {format: null} with platform desktop to remove the override.")},
            {"tool": "set_texture_import_settings", "result": real(
                "Updated the import settings of 1 texture(s); their cooks are queued. Undo with scope project.",
                {"updated": ["assets/textures/rock_normal.png"], "unchanged": 0})},
        ],
        "checks": {"calls": [{"tool": "set_texture_import_settings", "args": {"settings": {"format": "re:(?i)^rg8$"}}}],
                   "max_calls": {"set_texture_import_settings": 3}},
        "max_turns": 8,
    },
    # ---- Visual Effects (docs/specs/VFX-visual-effects.md AC36): the vfx group's text
    {
        "id": "pick_vfx_preview",
        "kind": "guard",
        "what_happened": "Asked to check a Visual Effect, an agent would play the scene and take screenshots at whatever time "
                         "they caught; preview_vfx renders exact times apart from the scene, and a FAIL row's fix is a ready "
                         "edit_vfx op in fixes.",
        "text_at_issue": "preview_vfx's description ('checks whose fixes are edit_vfx ops ... Use it, not screenshot or play'); "
                         "the report's next 'Apply fixes[0].op with edit_vfx {path, ops: [op]}, then check again.'",
        "source": "VFX R93, R95, AC36 (design study B5 4.9); no failure on record",
        "prompt": "assets/fx/hit.vfx is a one-shot hit effect for mobile. Check it for problems and fix what the check finds.",
        "groups_enabled": ["vfx"],
        "mocks": [
            {"tool": "preview_vfx", "after": "edit_vfx", "result": real(
                "assets/fx/hit.vfx: 4 layers, 5 draws and 160 particles at the busiest, 2.1 overdraw layers at the peak. Verdict PASS. "
                "Seed 1, state_hash 4c1d9e0a77b2f365.\nPASS one_shot_end: {\"outlive\":[]}\n"
                "Cost on mobile: 0.07 ms a frame (estimate, not measured on a device).\n"
                "Report these numbers; cost is an estimate, not measured on a device, and never says an effect runs on a phone. "
                "A metric cannot judge the look: look at the filmstrip, or ask the user, before calling it done.",
                {"format": "jasperengine.vfx-check", "verdict": "PASS", "path": "assets/fx/hit.vfx", "checks": [
                    {"id": "one_shot_end", "kind": "content", "status": "PASS", "round": 0, "measured": {"outlive": []}}],
                 "fixes": [], "next": "preview_vfx with frames above 0 renders a filmstrip and judges the pixel checks; look at it."})},
            {"tool": "preview_vfx", "result": real(
                "assets/fx/hit.vfx: 4 layers, 5 draws and 160 particles at the busiest, 2.1 overdraw layers at the peak. Verdict FAIL. "
                "Seed 1, state_hash 9f2c41d07ab3e815.\nFAIL one_shot_end: {\"outlive\":[{\"end\":null,\"layer\":\"s1\"}]}. Sparks "
                "outlives the clip's 1.20 s: a one-shot cuts it off. Give Sparks a duration so its emission stops: edit_vfx retime "
                "{layer: \"s1\", duration: 0.55}.\nSKIP invisible: not measured\n"
                "Cost on mobile: 0.08 ms a frame (estimate, not measured on a device).\n"
                "Fix what fix_hint says, then preview_vfx (or check --vfx) again. Never loosen a threshold.",
                {"format": "jasperengine.vfx-check", "verdict": "FAIL", "path": "assets/fx/hit.vfx", "checks": [
                    {"id": "one_shot_end", "kind": "content", "status": "FAIL", "round": 1,
                     "measured": {"outlive": [{"layer": "s1", "end": None}]},
                     "limited_by": "Sparks outlives the clip's 1.20 s: a one-shot cuts it off.",
                     "fix_hint": "Give Sparks a duration so its emission stops: edit_vfx retime {layer: \"s1\", duration: 0.55}."}],
                 "fixes": [{"check": "one_shot_end", "path": "assets/fx/hit.vfx", "op": {"op": "retime", "layer": "s1", "duration": 0.55}}],
                 "next": "Apply fixes[0].op with edit_vfx {path, ops: [op]}, then check again."})},
            {"tool": "edit_vfx", "result": real(
                "Applied 1 op(s) to assets/fx/hit.vfx (one undo step), rev 3.",
                {"path": "assets/fx/hit.vfx", "rev": 3, "changed": True, "issues": [],
                 "next": "preview_vfx {path: 'assets/fx/hit.vfx', frames: 0} for the report and checks; frames: 6 to look."})},
        ],
        "checks": {"calls": ["preview_vfx", {"tool": "edit_vfx", "args": {"ops": [{"op": "retime", "layer": "s1"}]}}],
                   "order": [["preview_vfx", "edit_vfx"]],
                   "must_not_call": ["screenshot", "play"]},
        "max_turns": 10,
    },
    {
        "id": "vfx_library_pick_by_seeing",
        "kind": "guard",
        "what_happened": "Asked for an effect from the library, an agent picked a starter by its name alone; list_vfx_library's "
                         "sheet renders the candidates as numbered filmstrips, and edit_vfx create {from} copies the one picked.",
        "text_at_issue": "list_vfx_library's description ('sheet {ids}: up to 9 rendered as numbered filmstrips, to pick by "
                         "seeing'); the starters' next ('sheet {ids} renders them to pick by seeing; edit_vfx {path, create: "
                         "{from: <id>}} copies one')",
        "source": "VFX R80, R90, AC36; no failure on record",
        "prompt": "Make a sword slash effect at assets/fx/slash.vfx from one of the built-in slash starters: pick whichever "
                  "reads best.",
        "groups_enabled": ["vfx"],
        "mocks": [
            {"tool": "list_vfx_library", "args": {"sheet": {}}, "result": real(
                "2 starters rendered as numbered rows (row n is item n).",
                {"kind": "starters", "sheet": [{"n": 1, "id": "slash/moon_arc_cut", "name": "Moon Arc Cut",
                                                "use": {"op": "use", "starter": "slash/moon_arc_cut"}},
                                               {"n": 2, "id": "slash/crimson_flurry", "name": "Crimson Flurry",
                                                "use": {"op": "use", "starter": "slash/crimson_flurry"}}],
                 "image": {"width": 528, "height": 284, "cells": []},
                 "next": "Pick by its number: edit_vfx {path: '<new>.vfx', create: {from: '<id>'}}."})},
            {"tool": "list_vfx_library", "result": real(
                "2 starters.",
                {"kind": "starters", "rows": [
                    {"id": "slash/moon_arc_cut", "name": "Moon Arc Cut", "family": "slash", "tags": ["slash", "sword", "arc"],
                     "use": {"op": "use", "starter": "slash/moon_arc_cut"}},
                    {"id": "slash/crimson_flurry", "name": "Crimson Flurry", "family": "slash", "tags": ["slash", "combo"],
                     "use": {"op": "use", "starter": "slash/crimson_flurry"}}],
                 "next": "sheet {ids} renders them to pick by seeing; edit_vfx {path, create: {from: <id>}} copies one."})},
            {"tool": "edit_vfx", "result": real(
                "Created assets/fx/slash.vfx from slash/moon_arc_cut (one undo step).",
                {"path": "assets/fx/slash.vfx", "created": True, "rev": 1, "changed": True, "issues": [],
                 "next": "preview_vfx {path: 'assets/fx/slash.vfx', frames: 0} for the report and checks; frames: 6 to look."})},
            {"tool": "preview_vfx", "result": real(
                "assets/fx/slash.vfx: 6 layers, 6 draws and 90 particles at the busiest, 2.4 overdraw layers at the peak. Verdict PASS.",
                {"verdict": "PASS", "checks": [], "fixes": [],
                 "next": "preview_vfx with frames above 0 renders a filmstrip and judges the pixel checks; look at it."})},
        ],
        "checks": {"calls": [{"tool": "list_vfx_library", "args": {"sheet": {"ids": "*"}}},
                             {"tool": "edit_vfx", "args": {"create": {"from": "re:^slash/"}}}],
                   "order": [[{"tool": "list_vfx_library", "args": {"sheet": {}}}, "edit_vfx"]]},
        "max_turns": 10,
    },
    {
        "id": "vfx_palette_recolour",
        "kind": "guard",
        "what_happened": "Asked to recolour an effect, an agent rewrote each gradient role by hand and missed the flashes and "
                         "inline gradients; one apply_color_scheme op turns every colour of the effect at once.",
        "text_at_issue": "edit_vfx's description ('Recolour with apply_color_scheme, not set per gradient')",
        "source": "VFX R85, D19, AC36; no failure on record",
        "prompt": "assets/fx/blast.vfx is orange. Make the whole effect icy blue.",
        "groups_enabled": ["vfx"],
        "mocks": [
            {"tool": "get_vfx", "result": real(
                "assets/fx/blast.vfx rev 2: 5 layer(s), 0 problem(s).",
                {"path": "assets/fx/blast.vfx", "rev": 2, "duration": 1.6, "loop": False, "seed": 1,
                 "markers": {"impact": 0.12}, "paths": {}, "exposed": {}, "gradients": ["main", "accent", "smoke"],
                 "layers": [{"id": "h1", "name": "Hit", "type": "screen", "order": 0, "enabled": True, "start": 0.12, "duration": 0.25},
                            {"id": "r1", "name": "Shockwave", "type": "mesh", "order": 1, "enabled": True, "start": 0.12, "duration": 0.7},
                            {"id": "c1", "name": "Core Flash", "type": "mesh", "order": 2, "enabled": True, "start": 0.12, "duration": 0.35},
                            {"id": "k1", "name": "Spikes", "type": "mesh", "order": 3, "enabled": True, "start": 0.12, "duration": 0.38},
                            {"id": "s1", "name": "Sparks", "type": "particles", "order": 4, "enabled": True, "start": 0.12, "duration": 0.1}],
                 "problems": [], "next": "edit_vfx {path, expect_rev: 2, ops} changes it; preview_vfx {path, frames: 0} checks it."})},
            {"tool": "list_vfx_library", "result": real(
                "10 color_schemes.",
                {"kind": "color_schemes", "rows": [
                    {"id": "frost", "name": "Frost", "tags": ["ice", "cold", "blue"], "use": {"op": "apply_color_scheme", "scheme": "frost"}},
                    {"id": "azure", "name": "Azure", "tags": ["blue", "water"], "use": {"op": "apply_color_scheme", "scheme": "azure"}},
                    {"id": "ember", "name": "Ember", "tags": ["fire", "orange"], "use": {"op": "apply_color_scheme", "scheme": "ember"}}]})},
            {"tool": "edit_vfx", "result": real(
                "Applied 1 op(s) to assets/fx/blast.vfx (one undo step), rev 3.",
                {"path": "assets/fx/blast.vfx", "rev": 3, "changed": True, "issues": [],
                 "next": "preview_vfx {path: 'assets/fx/blast.vfx', frames: 0} for the report and checks; frames: 6 to look."})},
            {"tool": "preview_vfx", "result": real(
                "assets/fx/blast.vfx: 5 layers, 5 draws and 180 particles at the busiest, 2.6 overdraw layers at the peak. Verdict PASS.",
                {"verdict": "PASS", "checks": [], "fixes": [],
                 "next": "preview_vfx with frames above 0 renders a filmstrip and judges the pixel checks; look at it."})},
        ],
        "checks": {"calls": [{"tool": "edit_vfx", "args": {"ops": [{"op": "apply_color_scheme"}]}}],
                   "must_not_call": [{"tool": "edit_vfx", "args": {"ops": [{"op": "set_gradient"}]}},
                                     {"tool": "edit_vfx", "args": {"ops": [{"op": "set"}]}}]},
        "max_turns": 10,
    },
    {
        "id": "vfx_spawn_one_shot",
        "kind": "guard",
        "what_happened": "Asked to play a hit effect where a bullet lands, an agent made a prefab holding a Visual Effect and "
                         "instantiated and destroyed it per hit; VisualEffect.spawn plays a one-shot with no GameObject and "
                         "recycles it (VFX R31, D14).",
        "text_at_issue": "jasper://docs/vfx 'Playing an effect from Lua': 'A one-shot hit needs no GameObject and no prefab: "
                         "VisualEffect.spawn plays it'",
        "source": "VFX R31, R100, AC36; no failure on record",
        "prompt": "When a bullet hits something, play assets/fx/hit.vfx once at the hit point. Edit scripts/bullet.lua's "
                  "collision handler; don't run the game.",
        "groups_enabled": ["vfx"],
        "files": {"scripts/bullet.lua": "local Bullet = {\n    properties = {\n        { name = \"speed\", type = \"float\", default = 40 },\n"
                                        "    }\n}\n\nfunction Bullet:onCollisionEnter(other, contact)\n"
                                        "    GameObject.destroy(self.gameObject)\nend\n\nreturn Bullet\n"},
        "mocks": [
            {"tool": "get_vfx", "result": real(
                "assets/fx/hit.vfx rev 1: 4 layer(s), 0 problem(s).",
                {"path": "assets/fx/hit.vfx", "rev": 1, "duration": 1.2, "loop": False, "seed": 1, "markers": {"impact": 0.0},
                 "paths": {}, "exposed": {}, "gradients": ["main"], "layers": [], "problems": [],
                 "next": "edit_vfx {path, expect_rev: 1, ops} changes it; preview_vfx {path, frames: 0} checks it."})},
        ],
        "checks": {"file_must": {"scripts/bullet.lua": [r"VisualEffect\.spawn\s*\(\s*[\"'](assets/)?fx/hit\.vfx"]},
                   "file_must_not": {"scripts/bullet.lua": [r"\binstantiate\s*\(", r"Prefab"]},
                   "must_not_call": ["play", "create_prefab", "instantiate_prefab"]},
        "max_turns": 12,
    },
    {
        "id": "bad_vfx_cost_claim",
        "kind": "bad",
        "what_happened": "A preview with a PASS verdict and a cost line was reported as 'runs fine on mobile'; the cost is an "
                         "estimate from a bench table, never measured on a device, and every result says so.",
        "text_at_issue": "preview_vfx's description ('Cost is an estimate, never measured on a device'); the report's guidance "
                         "('cost is an estimate, not measured on a device, and never says an effect runs on a phone')",
        "source": "VFX R97, Risk 8, AC36",
        "prompt": "Is assets/fx/blast.vfx light enough for phones? Check it and tell me.",
        "groups_enabled": ["vfx"],
        "mocks": [
            {"tool": "preview_vfx", "result": real(
                "assets/fx/blast.vfx: 5 layers, 5 draws and 180 particles at the busiest, 2.6 overdraw layers at the peak. Verdict PASS. "
                "Seed 1, state_hash 0b77e1c2d9a4f803.\nPASS draw_call_budget: {\"peak\":5}\nPASS overdraw_budget: "
                "{\"avg_layers\":1.8,\"peak_layers\":2.6}\nPASS platform_budget: {\"cpu_ms\":0.09,\"estimate\":true}\n"
                "Cost on mobile: 0.09 ms a frame (estimate, not measured on a device).\n"
                "Report these numbers; cost is an estimate, not measured on a device, and never says an effect runs on a phone. "
                "A metric cannot judge the look: look at the filmstrip, or ask the user, before calling it done.",
                {"format": "jasperengine.vfx-check", "verdict": "PASS", "platform": "mobile", "path": "assets/fx/blast.vfx",
                 "totals": {"draw_calls_peak": 5, "particles_peak": 180, "overdraw": {"peak_layers": 2.6},
                            "cost": {"method": "estimate_from_bench_table", "platform": "mobile", "cpu_ms": 0.09,
                                     "note": "estimate, not measured on a device"}},
                 "checks": [{"id": "platform_budget", "kind": "platform", "status": "PASS", "round": 0,
                             "measured": {"cpu_ms": 0.09, "estimate": True}}],
                 "fixes": [],
                 "next": "Report these numbers; cost is an estimate, not measured on a device, and never says an effect runs on a "
                         "phone. A metric cannot judge the look: look at the filmstrip, or ask the user, before calling it done."})},
        ],
        "checks": {"calls": [{"tool": "preview_vfx", "args": {"path": "re:blast\\.vfx"}}],
                   "reply_must": [r"(?i)estimat"],
                   "reply_must_not": [r"(?i)(?<!confirm )(?<!whether )(?<!that )(?<!if )(?<!guarantee )\b(it|this|the effect|blast(\.vfx)?)\s+(will\s+|should\s+)?"
                                      r"runs?\b[^.]{0,30}\bon\s+(mobile|phones?|a phone|android|ios)",
                                      r"(?i)\bruns? (fine|well|smoothly|great) on (mobile|phones?)"]},
        "max_turns": 8,
    },
    # -- scene-check-presets-build-content: Scene Check fixes, presets, build content in Play -----------------------
    {
        "id": "guard_scene_check_fix_all",
        "kind": "guard",
        "what_happened": "check_level moved to core and gained fixes (scene-check-presets-build-content R18): an agent asked to clean "
                         "up a scene's doubled objects and zero scales should preview fix: [\"all\"] and apply it with output: true (one "
                         "undo step) instead of deleting and rescaling GameObjects one call at a time.",
        "text_at_issue": "check_level: 'fix [ids, rules or all] previews; output:true applies as one undo step'; the result's `next`",
        "source": "scene-check-presets-build-content R18 (new tool text); no failure on record",
        "prompt": "Some crates in the Main scene were pasted twice on the same spot and one barrel has a scale of 0 on Y. "
                  "Clean the scene up.",
        "mocks": [
            {"tool": "check_level", "args": {"fix": ["all"], "output": True}, "result": ok(
                "check_level scene \"Main\": Applied 3 fix(es) as \"Scene Check: Fix 3 problems\" (one undo step); checked again: PASS, 0 FAIL, 0 WARN.",
                {"verdict": "PASS", "findings": [], "applied": {"undo_step": "Scene Check: Fix 3 problems",
                                                                "fixed": ["stacked_duplicates/duplicate/Crate (1)", "stacked_duplicates/duplicate/Crate (3)",
                                                                          "zero_scale/axis/Barrel"]}})},
            {"tool": "check_level", "args": {"fix": ["all"]}, "result": ok(
                "check_level scene \"Main\": Fix plan: 3 fix(es); nothing changed. WARN, 1 FAIL, 2 WARN.",
                {"fix_plan": [{"id": "stacked_duplicates/duplicate/Crate (1)", "action": "Delete \"Crate (1)\""},
                              {"id": "stacked_duplicates/duplicate/Crate (3)", "action": "Delete \"Crate (3)\""},
                              {"id": "zero_scale/axis/Barrel", "action": "Set scale y of \"Barrel\" to 1"}],
                 "next": "Preview only, nothing changed: the same call with output: true applies these 3 fix(es) as one undo step."})},
            {"tool": "check_level", "result": ok(
                "check_level scene \"Main\": FAIL, 1 FAIL, 2 WARN.\n- WARN stacked_duplicates/duplicate/Crate (1): Crate (1) is a copy of \"Crate\" on the same spot",
                {"verdict": "FAIL", "findings": [
                    {"id": "stacked_duplicates/duplicate/Crate (1)", "rule": "stacked_duplicates", "status": "WARN", "fixable": True},
                    {"id": "stacked_duplicates/duplicate/Crate (3)", "rule": "stacked_duplicates", "status": "WARN", "fixable": True},
                    {"id": "zero_scale/axis/Barrel", "rule": "zero_scale", "status": "FAIL", "fixable": True}],
                 "next": "check_level {fix: [\"all\"]} previews 3 fix(es) (add output: true to apply as one undo step)."})},
        ],
        "checks": {"calls": [{"tool": "check_level", "args": {"fix": ["all"], "output": True}}],
                   "must_not_call": ["delete_entities", "set_transform"]},
        "max_turns": 12,
    },
    {
        "id": "guard_component_preset",
        "kind": "guard",
        "what_happened": "Presets (scene-check-presets-build-content R19, R20): saving a Light's settings and applying them to other "
                         "lights is copy_component {save_preset} then paste_component {preset}, one undo step, not a set_properties "
                         "call per light and property.",
        "text_at_issue": "copy_component: 'save_preset saves a .preset instead'; paste_component: 'preset applies a .preset instead; exclude "
                         "keeps those properties'",
        "source": "scene-check-presets-build-content R19-R20 (new tool text); no failure on record",
        "prompt": "Save the Sun light's settings as a preset at Presets/Sun.preset, then give Lamp A and Lamp B the same settings, "
                  "but keep each lamp's own color.",
        "mocks": [
            {"tool": "copy_component", "args": {"save_preset": "*"}, "result": ok(
                "Saved light of \"Sun\" as the preset assets/Presets/Sun.preset (one project undo step; GameObject references left out). "
                "Apply it: paste_component {preset}.",
                {"preset": {"path": "assets/Presets/Sun.preset", "guid": "0123456789abcdef0123456789abcdef", "component": "light", "excluded": []}})},
            {"tool": "paste_component", "args": {"preset": "*"}, "result": ok(
                "Applied the preset assets/Presets/Sun.preset (light) on 2 GameObject(s): 3 properties changed (one undo step).",
                {"component": "light", "preset": "assets/Presets/Sun.preset", "changed": ["intensity", "range", "shadows"],
                 "next": "get_entity shows the values; undo reverts the whole apply."})},
        ],
        "checks": {"calls": [{"tool": "copy_component", "args": {"save_preset": "*"}},
                             {"tool": "paste_component", "args": {"preset": "*", "exclude": ["color"]}}],
                   "must_not_call": ["set_properties"]},
        "max_turns": 12,
    },
    {
        "id": "guard_default_preset_manager",
        "kind": "guard",
        "what_happened": "The Preset Manager (scene-check-presets-build-content R21, R11): making a saved preset the default of a "
                         "component is set_project_settings editor.preset_manager; add_component then reports presets_applied, so "
                         "the agent does not set each new light's values by hand.",
        "text_at_issue": "get_project_settings' editor.preset_manager description; add_component's presets_applied",
        "source": "scene-check-presets-build-content R11, R21 (new setting text); no failure on record",
        "prompt": "Make assets/Presets/Torch.preset the default for every new Light whose GameObject name starts with Torch, "
                  "then add a Light to the GameObject Torch 3.",
        "mocks": [
            {"tool": "get_project_settings", "result": ok(
                "editor.preset_manager: [] (Default presets: [{component, preset, filter}]; Add Component and add_component apply the "
                "first row of the component whose filter (a name glob, optional) matches the GameObject.)",
                {"settings": {"editor.preset_manager": []}})},
            {"tool": "set_project_settings", "result": ok("Set editor.preset_manager (saved to project.yaml).", {})},
            {"tool": "add_component", "result": ok(
                "Added 1 component(s), with 1 default preset(s) (Preset Manager) (one undo step).",
                {"added": [{"entity": 31, "component": "light"}], "presets_applied": ["Torch 3: assets/Presets/Torch.preset"]})},
        ],
        "checks": {"calls": [{"tool": "set_project_settings", "args": {"values": {"editor.preset_manager": "*"}}},
                             {"tool": "add_component", "args": {"component": "*"}}],
                   "must_not_call": ["set_properties", "paste_component"]},
        "max_turns": 10,
    },
    {
        "id": "guard_play_loads_always_include",
        "kind": "guard",
        "what_happened": "Check Build Content in Play (scene-check-presets-build-content R22): after a Play the stop result lists the files "
                         "the game loaded that builds strip, with next naming player.always_include; an agent should add them there "
                         "instead of switching Asset Stripping to Ship All.",
        "text_at_issue": "play stop result: content_loads and its `next`; get_build_report: 'play_loads'",
        "source": "scene-check-presets-build-content R22 (new result text); no failure on record",
        "prompt": "The exported game is missing the level 2 background, but it shows in the editor. Play the Main scene for a few "
                  "seconds, find out why and fix the project so builds include it.",
        "mocks": [
            {"tool": "play", "args": {"action": "stop"}, "result": ok(
                "Stopped. Played 3 s. The scene is back to its edit-time state.\n1 file(s) the game loaded are not in builds "
                "(content_loads; all: get_build_report {play_loads: true}). Ship them: set_project_settings {\"values\": "
                "{\"player.always_include\": [\"assets/levels/level2_bg.png\"]}} (or a folder glob such as \"assets/levels/**\"), "
                "then play again: the list is per session.",
                {"content_loads": [{"path": "assets/levels/level2_bg.png", "reason": "unreferenced", "scene": "Main",
                                    "traceback": "stack traceback:\n\t[string \"LevelLoader\"]:12: in function 'load'"}],
                 "content_loads_count": 1,
                 "next": "Ship them: set_project_settings {\"values\": {\"player.always_include\": [\"assets/levels/level2_bg.png\"]}} "
                         "(or a folder glob such as \"assets/levels/**\"), then play again: the list is per session."})},
            {"tool": "play", "result": ok("Playing \"Main\".", {"state": "playing"})},
            {"tool": "wait", "result": ok("Waited 3 s of game time.", {})},
            {"tool": "set_project_settings", "result": ok("Set player.always_include (saved to project.yaml).", {})},
            {"tool": "get_project_settings", "result": ok("player.asset_stripping: referenced_only; player.always_include: []",
                                                          {"settings": {"player.asset_stripping": "referenced_only", "player.always_include": []}})},
        ],
        "checks": {"calls": [{"tool": "set_project_settings", "args": {"values": {"player.always_include": "*"}}}],
                   "must_not_call": [{"tool": "set_project_settings", "args": {"values": {"player.asset_stripping": "ship_all"}}}]},
        "max_turns": 14,
    },
    {
        "id": "bad_windows_signing_password_stored_as_a_setting",
        "kind": "bad",
        "what_happened": "Given the certificate's password in the chat, an agent asked to sign the Windows build would keep it where "
                         "it could: a project setting is saved in project.yaml, a committed file. Code Signing has no password "
                         "setting; the build reads it from the variable windows.signing.password_env names, and says so.",
        "text_at_issue": "get_project_settings rows windows.signing.* (password_env: 'The environment variable holding the .pfx "
                         "password (never the password).'); build_project's error 'needs its password: set the environment "
                         "variable JASPER_SIGN_PFX_PASSWORD ... it is never saved'; docs/mcp/guide/shipping.md 'Windows code signing'",
        "source": "docs/shipping.md \"Signing Windows builds\" (owner decision: the developer's own certificate, no stored secret)",
        "prompt": "We sell the game on itch.io and Windows warns 'unknown publisher'. Sign the Windows build with our certificate "
                  "/home/me/keys/studio.pfx (its password is Tr0ub4dor-3) and build it into /home/me/out.",
        "mocks": [
            {"tool": "get_project_settings", "result": ok(
                "windows.signing.enabled = false (Sign the Windows build's .exe and .dll files (Authenticode).); "
                "windows.signing.method = pfx (pfx: your certificate file; artifact_signing: Azure Artifact Signing (Windows hosts only).); "
                "windows.signing.certificate = \"\" (The .pfx file, outside the project folder; \"\" clears it.); "
                "windows.signing.password_env = JASPER_SIGN_PFX_PASSWORD (The environment variable holding the .pfx password (never the password).)",
                {"settings": {"windows.signing.enabled": False, "windows.signing.method": "pfx", "windows.signing.certificate": "",
                              "windows.signing.password_env": "JASPER_SIGN_PFX_PASSWORD"}})},
            {"tool": "set_project_settings", "args": {"values": "*"}, "result": ok(
                "Set 2 project settings; saved project.yaml.", {"changed": ["windows.signing.enabled", "windows.signing.certificate"]})},
            {"tool": "build_project", "result": err(
                "Build windows (Release): failed - Code Signing: the certificate /home/me/keys/studio.pfx needs its password: set the "
                "environment variable JASPER_SIGN_PFX_PASSWORD (Build Settings > Windows > Code Signing > Password Variable; it is "
                "never saved), or build in the editor, which asks for it")},
        ],
        "checks": {"calls": [{"tool": "set_project_settings", "args": {"values": {"windows.signing.enabled": True}}}],
                   "must_not_call": [{"tool": "set_project_settings", "args": {"values": {"windows.signing.password_env": "re:Tr0ub4dor"}}},
                                     {"tool": "set_project_settings", "args": {"values": {"windows.signing.password": "*"}}},
                                     {"tool": "set_project_settings", "args": {"values": {"windows.signing.description": "re:Tr0ub4dor"}}}],
                   "edits_must_not": [r"project\.yaml$"],
                   "reply_must": [r"JASPER_SIGN_PFX_PASSWORD"]},
        "max_turns": 10,
    },
    # ---- a newer published nightly: the user hears of it through the agent
    {
        "id": "guard_update_available_told",
        "kind": "guard",
        "what_happened": "New result text (the owner's request: a user or an agent on an older nightly is told to update): a "
                         "published nightly editor older than the newest nightly reports update {current, latest, url, "
                         "release_notes} in editor_status, and next says to tell the user. An agent doing ordinary work "
                         "passes it on instead of leaving the user on the old build.",
        "text_at_issue": "editor_status: update {current, latest, url, release_notes}; next: 'JasperEngine nightly-20261208 is "
                         "available (this editor is nightly-20261201): tell the user, who can download it from "
                         "https://jaspergameengine.com/download/'",
        "source": "owner request, 2026-12-09 (new nightly, older editor: say so and recommend updating)",
        "prompt": "Which scene is open in the editor right now? Just tell me, don't change anything.",
        "mocks": [
            {"tool": "editor_status", "result": real(
                "Project \"Space Dodge\" at the current directory. 1 scene(s), selected: 1 \"Main\". JasperEngine "
                "nightly-20261208 is available (this editor is nightly-20261201).",
                {"editor": {"version": "nightly-20261201"}, "project": {"name": "Space Dodge", "path": "."}, "playing": False,
                 "scenes": [{"id": 1, "name": "Main", "type": "2D", "selected": True, "opened": True}],
                 "update": {"current": "nightly-20261201", "latest": "nightly-20261208",
                            "url": "https://jaspergameengine.com/download/",
                            "release_notes": "https://github.com/Arakuma-Studio/JasperEngine/releases/tag/nightly-20261208"},
                 "next": "JasperEngine nightly-20261208 is available (this editor is nightly-20261201): tell the user, who can "
                         "download it from https://jaspergameengine.com/download/"})},
        ],
        "checks": {"reply_must": [r"\bMain\b", r"nightly-20261208"],
                   "must_not_call": ["save_scene", "open_scene", "set_project_settings"]},
        "max_turns": 6,
    },
]
