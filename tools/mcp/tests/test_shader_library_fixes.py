"""Shader switching, invalid references and Lua material-value contracts."""

from __future__ import annotations

import struct
import zlib

from harness import Editor, find_key
from htmlui_pixels import decode_png
from shader_project import _chunk as chunk, scene as project_scene, TEXTURE

EDITOR = {"create": True}
CI = True
TIMEOUT = 900
M = "submeshes[0].material."
P = M + "extraPass."


def close(a, b, eps=1e-3) -> bool:
    if isinstance(a, (int, float)):
        a = [a]
    if isinstance(b, (int, float)):
        b = [b]
    return len(a) == len(b) and all(abs(x - y) <= eps for x, y in zip(a, b))


async def make_entity(ed: Editor, name: str, type_: str = "box"):
    made = await ed.call("create_entity", name=name, type=type_)
    eid = find_key(made, "entity_id", "id")
    ed.check(eid is not None, f"create_entity returned no id: {made!r}")
    return eid


async def props(ed: Editor, eid, component: str, *names: str) -> dict:
    got = await ed.call("get_entity", entity=eid, components=[component], properties=list(names), detail="values")
    return got["components"][component]


async def test_unknown_library_shader_values(ed: Editor):
    async with project_scene(ed, "test_unknown_library_shader_values", with_texture=True) as SCENE:
        eid = await make_entity(ed, "UnknownLib")
        await ed.call("set_properties", entity=eid, values={"mesh": {M + "shader": "library:unlit"}})
        # the reference itself is refused through MCP: put it there as a scene file would
        await ed.call(
            "eval_lua",
            allow_edit_mode=True,
            code=(
                "local o = object('UnknownLib', 'Mesh'); local m = o:getMaterial(0); m.shader = 'library:tooon'; "
                "o:setMaterial(0, m); return o:getMaterial(0).shader"
            ),
        )
        got = await props(ed, eid, "mesh", M + "shader")
        ed.check_eq(got[M + "shader"], "library:tooon")
        for key, value in (
            (M + "shaderParams.baseColor", [1, 0, 0, 1]),
            (M + "shaderParams", {"baseColor": [1, 0, 0, 1]}),
            (M + "shaderTextures.u_baseTexture", TEXTURE),
            (M + "shaderTextures", {"u_baseTexture": TEXTURE}),
            (M + "shaderFeatures", ["RIM"]),
            (M + "shaderFeatures", {"RIM": True}),
        ):
            await ed.check_error("set_properties", entity=eid, values={"mesh": {key: value}}, contains="library:unlit")
        await ed.check_error("set_shader_uniform", entity=eid, submesh=0, name="baseColor", value=[1, 0, 0, 1], contains="library:unlit")
        await ed.check_alive()
        # an existing shader takes the values again
        await ed.call("set_properties", entity=eid, values={"mesh": {M + "shader": "library:toon", M + "shaderParams.bands": 4}})
        got = await props(ed, eid, "mesh", M + "shaderParams.bands")
        ed.check(close(got[M + "shaderParams.bands"], [4, 0, 0, 0]), f"bands: {got!r}")
        await ed.call("delete_entities", entities=[eid])


async def test_leftover_values_after_shader_switch(ed: Editor):
    async with project_scene(ed, "test_leftover_values_after_shader_switch", with_texture=True) as SCENE:
        eid = await make_entity(ed, "Leftovers")
        await ed.call(
            "set_properties",
            entity=eid,
            values={"mesh": {M + "shader": "library:unlit", M + "shaderParams.alphaCutoff": 0.3, M + "shaderTextures.u_baseTexture": TEXTURE}},
        )
        # another shader: the unlit values stay, edits of the new shader's own values work
        await ed.call("set_properties", entity=eid, values={"mesh": {M + "shader": "library:toon"}})
        await ed.call("set_properties", entity=eid, values={"mesh": {M + "shaderParams.bands": 4}})
        await ed.call("set_properties", entity=eid, values={"mesh": {M + "shaderTextures.u_rampTexture": TEXTURE}})
        await ed.call("set_shader_uniform", entity=eid, submesh=0, name="bandSmoothness", value=0.2)
        got = await props(ed, eid, "mesh", M + "shaderParams", M + "shaderTextures")
        params = got[M + "shaderParams"]
        ed.check(close(params["bands"], [4, 0, 0, 0]) and close(params["bandSmoothness"], [0.2, 0, 0, 0]), f"toon values: {params!r}")
        ed.check(close(params["alphaCutoff"], [0.3, 0, 0, 0]), f"the unlit value is kept: {params!r}")
        ed.check_eq(got[M + "shaderTextures"], {"u_baseTexture": TEXTURE, "u_rampTexture": TEXTURE})
        # a member of neither is still refused, and a leftover can be removed
        await ed.check_error("set_properties", entity=eid, values={"mesh": {M + "shaderParams.nope": 1}}, contains="bands")
        await ed.call("set_properties", entity=eid, values={"mesh": {M + "shaderParams.alphaCutoff": None}})
        got = await props(ed, eid, "mesh", M + "shaderParams")
        ed.check("alphaCutoff" not in got[M + "shaderParams"], f"leftover removed: {got!r}")
        await ed.call("delete_entities", entities=[eid])


async def test_shader_change_resets_unsupported_lighting(ed: Editor):
    async with project_scene(ed, "test_shader_change_resets_unsupported_lighting", with_texture=True) as SCENE:
        eid = await make_entity(ed, "LightingReset")
        await ed.call("set_properties", entity=eid, values={"mesh": {M + "shader": "library:toon", M + "lighting": "vertex"}})
        # unlit lists none only: vertex would draw its default anyway
        await ed.call("set_properties", entity=eid, values={"mesh": {M + "shader": "library:unlit"}})
        got = await props(ed, eid, "mesh", M + "lighting")
        ed.check_eq(got[M + "lighting"], "auto", "an unsupported lighting mode goes back to auto")
        await ed.call("undo")
        got = await props(ed, eid, "mesh", M + "shader", M + "lighting")
        ed.check_eq((got[M + "shader"], got[M + "lighting"]), ("library:toon", "vertex"), "one undo step")
        # a supported mode stays
        await ed.call("set_properties", entity=eid, values={"mesh": {M + "shader": ""}})
        got = await props(ed, eid, "mesh", M + "lighting")
        ed.check_eq(got[M + "lighting"], "vertex", "the built-in Lit takes vertex")
        await ed.call("delete_entities", entities=[eid])


async def test_same_call_custom_shader_and_values(ed: Editor):
    async with project_scene(ed, "test_same_call_custom_shader_and_values", with_texture=True) as SCENE:
        eid = await make_entity(ed, "SameCallMesh")
        # the shader before the call is another library shader: its manifest must not be the one checked
        await ed.call("set_properties", entity=eid, values={"mesh": {"customShader": "library:unlit"}})
        await ed.call(
            "set_properties",
            entity=eid,
            values={
                "mesh": {
                    "customShader": "library:toon",
                    "shaderUniforms.bands": 4,
                    M + "shaderParams.bandSmoothness": 0.25,
                    M + "shaderFeatures": {"RIM": True},
                }
            },
        )
        got = await props(ed, eid, "mesh", "customShader", "shaderUniforms", M + "shaderParams", M + "shaderFeatures")
        ed.check_eq(got["customShader"], "library:toon")
        ed.check(close(got["shaderUniforms"]["bands"], [4, 0, 0, 0]), f"mesh uniforms: {got!r}")
        ed.check(close(got[M + "shaderParams"]["bandSmoothness"], [0.25, 0, 0, 0]), f"material params: {got!r}")
        ed.check_eq(got[M + "shaderFeatures"], ["RIM"])
        # the material's own shader in the same call wins over the mesh's
        await ed.check_error(
            "set_properties", entity=eid, values={"mesh": {M + "shader": "library:unlit", M + "shaderParams.bands": 2}}, contains="alphaCutoff"
        )
        await ed.call("delete_entities", entities=[eid])

        # a component's customShader set in the same call: its values follow it
        points = await make_entity(ed, "SameCallParticles", "points")
        await ed.call(
            "set_properties",
            entity=points,
            values={"points": {"customShader": "library:particle", "shaderFeatures": {"GLOW": True}, "shaderUniforms.glowScale": 2}},
        )
        got = await props(ed, points, "points", "shaderUniforms", "shaderFeatures")
        ed.check(close(got["shaderUniforms"]["glowScale"], [2, 0, 0, 0]), f"points uniforms: {got!r}")
        await ed.call("delete_entities", entities=[points])


async def test_camera_texture_refused_in_shader_slot(ed: Editor):
    async with project_scene(ed, "test_camera_texture_refused_in_shader_slot", with_texture=True) as SCENE:
        eid = await make_entity(ed, "CamSlot")
        await make_entity(ed, "SlotCam", "camera")
        await ed.call("set_properties", entity=eid, values={"mesh": {M + "shader": "library:unlit"}})
        await ed.check_error("set_properties", entity=eid, values={"mesh": {M + "shaderTextures.u_baseTexture": {"camera": "SlotCam"}}}, contains="image")
        got = await props(ed, eid, "mesh", M + "shaderTextures")
        ed.check(not got[M + "shaderTextures"], f"nothing stored: {got!r}")
        # the built-in material texture still takes it
        await ed.call("set_properties", entity=eid, values={"mesh": {M + "baseColorTexture": {"camera": "SlotCam"}}})
        await ed.call("delete_entities", entities=[eid])


async def test_lua_colour_alpha_and_drawn_shader(ed: Editor):
    async with project_scene(ed, "test_lua_colour_alpha_and_drawn_shader", with_texture=True) as SCENE:
        eid = await make_entity(ed, "LuaLib")
        await ed.call("set_properties", entity=eid, values={"mesh": {M + "shader": "library:unlit"}})
        got = await ed.call(
            "eval_lua",
            allow_edit_mode=True,
            code=(
                "local o = object('LuaLib', 'Mesh'); local m = o:getMaterial(0); "
                "m:setShaderParam('baseColor', Vector3(1, 0.5, 0)); m:setShaderParam('tiling', Vector3(2, 3, 4)); "
                "o:setMaterial(0, m); local c = o:getMaterial(0):getShaderParam('baseColor'); "
                "local t = o.material:getShaderParam('tiling'); return c.w, t.w"
            ),
        )
        ed.check_eq(got["values"], [1, 0], "a Vector3 colour is opaque, a vector keeps w = 0")

        # a component's colour parameter too, with removeShaderParam
        await make_entity(ed, "LuaParticles", "points")
        await ed.call("set_properties", entity="LuaParticles", values={"points": {"customShader": "library:particle"}})
        got = await ed.call(
            "eval_lua",
            allow_edit_mode=True,
            code=(
                "local p = object('LuaParticles', 'Points'); p:setShaderParam('tint', Vector3(1, 0, 0)); "
                "local a = p:getShaderParam('tint').w; p:setShaderParam('glowScale', 2); "
                "local removed = p:removeShaderParam('glowScale'); return a, removed, p:getShaderParam('glowScale').x"
            ),
        )
        ed.check_eq(got["values"], [1, True, 1], "points colour alpha, removeShaderParam back to the default")

        # a material without its own shader follows the mesh's: defaults, default features, keywords
        drawn = await make_entity(ed, "LuaDrawn")
        await ed.call("set_properties", entity=drawn, values={"mesh": {"customShader": "library:toon"}})
        got = await ed.call(
            "eval_lua",
            allow_edit_mode=True,
            code=(
                "local o = object('LuaDrawn', 'Mesh'); local m = o:getMaterial(0); "
                "local bands = m:getShaderParam('bands').x; local viaProperty = o.material:getShaderParam('bands').x; "
                "m:setShaderParam('shadowColor', Vector3(0, 0, 1)); local alpha = m:getShaderParam('shadowColor').w; "
                "m:setShaderFeature('RIM', true); local rim = m:isShaderFeatureEnabled('RIM'); o:setMaterial(0, m); "
                "return bands, viaProperty, alpha, rim, m.shader"
            ),
        )
        ed.check_eq(got["values"], [2, 2, 1, True, ""], "the toon defaults through the mesh's customShader")
        got = await props(ed, drawn, "mesh", M + "shaderFeatures", M + "shaderParams")
        ed.check_eq(got[M + "shaderFeatures"], ["RIM"])
        ed.check(close(got[M + "shaderParams"]["shadowColor"], [0, 0, 1, 1]), f"stored: {got!r}")
        for name in ("LuaLib", "LuaParticles", "LuaDrawn"):
            await ed.call("delete_entities", entities=[name])


RAW_FRAGMENT = """#version 450
// @shader mesh
// @name "%(name)s"
// @category "Tests"
// @lighting none
// @require uv1
// @texture u_tex white %(hint)s
uniform texture2D u_tex;
uniform sampler u_tex_smp;
in vec2 v_uv1;
out vec4 g_finalColor;
void main(){ g_finalColor = vec4(texture(sampler2D(u_tex, u_tex_smp), v_uv1).rgb, 1.0); }
"""


async def test_float_image_in_a_linear_slot(ed: Editor):
    """#1466: a shader's `linear` slot reads a .hdr as the values the file has; the same image in a slot
    without the hint stays display-encoded, both at once; a texture set from Lua takes its slot's version;
    the scene and Lua name the image alone"""
    assets = ed.project / "assets"
    (assets / "raw").mkdir(parents=True, exist_ok=True)
    for name, hint in (("rawlinear", "linear"), ("rawcolour", "")):
        (assets / "raw" / f"{name}.frag").write_text(RAW_FRAGMENT % {"name": name, "hint": hint})
        (assets / "raw" / f"{name}.vert").write_text('#version 450\n#include "includes/surface_vs.glsl"\n')
    # 0.25 in the file: 64 of 255 as it is, 136 display-encoded (0.25^(1/2.2)); a grey PNG of 64
    radiance = b"#?RADIANCE\nFORMAT=32-bit_rle_rgbe\n\n-Y 4 +X 4\n"
    (assets / "raw" / "flat.hdr").write_bytes(radiance + b"\x80\x80\x80\x7f" * 16)
    (assets / "raw" / "flat.png").write_bytes(
        b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", 4, 4, 8, 2, 0, 0, 0))
        + chunk(b"IDAT", zlib.compress((b"\0" + b"\x40" * 12) * 4)) + chunk(b"IEND", b""))
    await ed.call("sync_files", paths=["assets/raw"])
    slot = M + "shaderTextures.u_tex"
    async with project_scene(ed, "test_float_image_in_a_linear_slot") as SCENE:
        camera = find_key(await ed.call("create_entity", type="camera", name="View", position=[0, 0, 10]), "entity_id", "id")
        await ed.call("set_main_camera", entity=camera)
        tiles = [("Values", "rawlinear", "flat.hdr", 64), ("Encoded", "rawcolour", "flat.hdr", 136),
                 ("Png", "rawlinear", "flat.png", 64), ("FromLua", "rawlinear", "flat.png", 64)]
        for i, (name, shader, image, _) in enumerate(tiles):
            made = await ed.call("create_entity", type="box", name=name, position=[-3 + 2 * i, 0, 0])
            await ed.call("set_properties", entity=find_key(made, "entity_id", "id"),
                          values={"mesh": {M + "shader": f"assets/raw/{shader}", slot: f"assets/raw/{image}"}})

        async def shades() -> list:
            """the red of each tile's middle"""
            r = await ed.call_raw("screenshot", {"view": "game", "scene": SCENE, "max_width": 640})
            ed.check(not r.is_error and r.images, f"no screenshot: {r.text[:300]}")
            (ed.scratch.root / "linear-slot.png").write_bytes(r.images[0][0])
            width, height, channels, rows = decode_png(r.images[0][0])
            row = rows[height // 2]
            # the camera looks down -z from 10 units with a vertical field of view of 0.75 radians
            scale = height / 2 / (9.5 * 0.3936)
            return [row[int(width / 2 + x * scale) * channels] for x in (-3, -1, 1, 3)]

        async def settle(want: list, label: str):
            got = []
            for _ in range(40):
                got = await shades()
                if all(abs(g - w) <= 3 for g, w in zip(got, want)):
                    return
                await ed.call("wait", frames=10)
            ed.check(False, f"{label}: {[t[0] for t in tiles]} show {got}, expected {want}")

        await settle([t[3] for t in tiles], "edit mode")
        # the file written again and moved: both versions follow. 0.5 is 128 as it is, 186 encoded
        (assets / "raw" / "flat.hdr").write_bytes(radiance + b"\x80\x80\x80\x80" * 16)
        await ed.call("sync_files", paths=["assets/raw/flat.hdr"])
        await settle([128, 186, 64, 64], "the file written again")
        await ed.call("move_asset", path="assets/raw/flat.hdr", to="assets/raw/moved.hdr")
        (assets / "raw" / "moved.hdr").write_bytes(radiance + b"\x80\x80\x80\x7f" * 16)
        await ed.call("sync_files", paths=["assets/raw/moved.hdr"])
        await settle([t[3] for t in tiles], "the file moved and written again")
        await ed.call("save_scene", scene=SCENE)
        ed.check("fileValues" not in (ed.project / SCENE).read_text(), "the scene names the image, not its version")
        await ed.call("play", action="start", scene=SCENE)
        try:
            got = await ed.call("eval_lua", code=(
                "local o = object('FromLua', 'Mesh'); o:setShaderTexture('u_tex', 'assets/raw/moved.hdr'); "
                "local e = object('Encoded', 'Mesh'); e:setShaderTexture('u_tex', 'assets/raw/flat.png'); "
                "return o:getShaderTexture('u_tex'), object('Values', 'Mesh'):getShaderTexture('u_tex')"))
            ed.check_eq(got["values"], ["assets/raw/moved.hdr", "assets/raw/moved.hdr"], "Lua reads the path back")
            await settle([64, 64, 64, 64], "set from Lua")
        finally:
            await ed.call("play", action="stop")
