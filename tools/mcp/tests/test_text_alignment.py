"""Text Anchor (Unity TextMesh's), layout on demand and the em font size over MCP and Lua
(docs/specs/S94-rendering-anim-gaps.md F24-F26; AC24's MCP side, AC25's Lua play test, AC26's
field): a world-space Text reads Left / Bottom (the old anchor), set_properties writes the
anchor and the font size unit in one undo step each, the pivot booleans are gone from MCP (the
scene migration turns them into the anchor), Lua's TextAnchor table drives both properties and a
value of one is refused by the other, pivotBaseline / pivotCentered stay as Lua aliases, and
Text.width is final right after setText (R42: it read 0 until the first draw). S93's Alignment (the
lines inside the box) has its own keys and Lua properties beside the anchor. S107's Text Mesh (text in
the world, docs/specs/S107-text-mesh.md AC14, AC15): Lua's TextMesh has the Text's names."""

from harness import Editor

EDITOR = {"create": True, "name": "Text Anchor"}
CI = True

S: dict = {}


async def setup(ed: Editor) -> dict:
    if S.get("ed") is ed:
        return S
    S.clear()
    S["ed"] = ed
    made = await ed.call("create_scene", name="Plaques", type="3D", path="scenes/Plaques")
    S["scene"] = made["scene"]["id"]
    S["path"] = "scenes/Plaques.scene"
    await ed.call("create_entity", scene=S["scene"], type="camera", name="Cam", position=[0, 0, 300])
    await ed.call("set_main_camera", scene=S["scene"], entity="Cam")
    await ed.call("create_entity", scene=S["scene"], type="text", name="Door", values={"text": {"text": "12"}})
    await ed.call("save_scene", scene=S["scene"], path=S["path"])
    return S


async def text_values(ed: Editor, s: dict) -> dict:
    got = await ed.call("get_entity", scene=s["scene"], entity="Door", components=["text"])
    return got["components"]["text"]


async def test_anchor_properties(ed: Editor):
    s = await setup(ed)
    text = await text_values(ed, s)
    ed.check_eq((text["anchorHorizontal"], text["anchorVertical"]), ("left", "bottom"), f"the old anchor by default: {text}")
    ed.check("pivotBaseline" not in text and "pivotCentered" not in text, f"the pivot booleans are gone: {text}")

    await ed.call("set_properties", scene=s["scene"], entity="Door",
                  values={"text": {"anchorHorizontal": "center", "anchorVertical": "capline", "fontSizeUnit": "em"}})
    text = await text_values(ed, s)
    ed.check_eq((text["anchorHorizontal"], text["anchorVertical"], text["fontSizeUnit"]), ("center", "capline", "em"))
    await ed.check_error("set_properties", scene=s["scene"], entity="Door", values={"text": {"anchorVertical": "centre"}},
                         contains="middle")
    await ed.call("undo", scene=s["scene"])
    text = await text_values(ed, s)
    ed.check_eq((text["anchorHorizontal"], text["anchorVertical"], text["fontSizeUnit"]), ("left", "bottom", "pixel_height"),
                "one undo step")

    # S93's Alignment (the lines inside the box) is another pair of keys, set with the anchor at once
    await ed.call("set_properties", scene=s["scene"], entity="Door",
                  values={"text": {"anchorHorizontal": "right", "anchorVertical": "top",
                                   "horizontalAlignment": "justified", "verticalAlignment": "middle"}})
    text = await text_values(ed, s)
    ed.check_eq((text["anchorHorizontal"], text["anchorVertical"], text["horizontalAlignment"], text["verticalAlignment"]),
                ("right", "top", "justified", "middle"), f"anchor and alignment side by side: {text}")


async def test_text_in_a_3d_scene_names_world_text(ed: Editor):
    """#1065: a Text made in a 3D scene is a UI element; the result's next names the World Space UI
    Document for text in the world"""
    s = await setup(ed)
    made = await ed.call("create_entity", scene=s["scene"], type="text", name="Sign")
    hint = made.get("next", "")
    ed.check("create_ui_document" in hint and "world" in hint, f"the next names the World Space document: {made}")
    await ed.call("delete_entities", scene=s["scene"], entities=[made["entity_id"]])
    await ed.call("save_scene", scene=s["scene"])


async def test_lua_layout_and_anchor(ed: Editor):
    s = await setup(ed)
    cursor = (await ed.call("read_console", limit=1))["next_cursor"]
    await ed.call("play", action="start", scene=s["scene"], fixed_fps=60, auto_pause=True)
    try:
        await ed.call("wait", frames=2)
        # R42: the size right after setText, before any frame drew it
        values = (await ed.call("eval_lua", code="local t = Text(scene) t.text = 'Door 12' local w, h = t.width, t.height "
                                                 "t.text = 'Door 12 and more' return w, h, t.width"))["values"]
        ed.check(values[0] > 0 and values[1] > 0, f"width and height right after setText: {values}")
        ed.check(values[2] > values[0], f"a longer text is wider at once: {values}")

        values = (await ed.call("eval_lua", code="local t = object('Door', 'Text') t.anchorVertical = TextAnchor.Middle "
                                                 "t.anchorHorizontal = TextAnchor.Right "
                                                 "return t.anchorVertical == TextAnchor.Middle, t.anchorHorizontal == TextAnchor.Right"))["values"]
        ed.check_eq(values, [True, True], "TextAnchor drives both properties")
        values = (await ed.call("eval_lua", code="local t = object('Door', 'Text') "
                                                 "t.horizontalAlignment = TextHorizontalAlignment.JUSTIFIED "
                                                 "t.verticalAlignment = TextVerticalAlignment.BOTTOM "
                                                 "return t.anchorHorizontal == TextAnchor.Right, "
                                                 "t.horizontalAlignment == TextHorizontalAlignment.JUSTIFIED, "
                                                 "t.verticalAlignment == TextVerticalAlignment.BOTTOM"))["values"]
        ed.check_eq(values, [True, True, True], "S93's alignment beside the anchor, each its own property")
        values = (await ed.call("eval_lua", code="local t = object('Door', 'Text') t.anchorHorizontal = TextAnchor.Middle "
                                                 "return t.anchorHorizontal == TextAnchor.Right"))["values"]
        ed.check_eq(values, [True], "a vertical value is refused by the horizontal property")
        console = await ed.call("read_console", since=cursor, types=["error"])
        ed.check(any("horizontal anchor" in line.get("message", "") for line in console["entries"]),
                 f"and the Console says why: {console['entries'][-5:]}")

        values = (await ed.call("eval_lua", code="local t = object('Door', 'Text') t.pivotBaseline = true t.pivotCentered = true "
                                                 "return t.anchorVertical == TextAnchor.Baseline, "
                                                 "t.anchorHorizontal == TextAnchor.Center, t.pivotBaseline"))["values"]
        ed.check_eq(values, [True, True, True], "pivotBaseline and pivotCentered are aliases")
        values = (await ed.call("eval_lua", code="local t = object('Door', 'Text') t.fontSizeUnit = TextFontSizeUnit.Em "
                                                 "local em = t.height t.fontSizeUnit = TextFontSizeUnit.PixelHeight return em, t.height"))["values"]
        ed.check(values[0] > values[1], f"the same font size is larger as an em: {values}")
    finally:
        await ed.call("play", action="stop", fixed_fps=0, auto_pause=False)


# S107 R26: every member TextMesh binds, each a Text's through a Text handle on a GameObject without
# a RectTransform (object/ui/Text.h): a Text method that reads the RectTransform fails here
TEXT_MESH_LUA = """
local bad = {}
local function check(ok, what) if not ok then bad[#bad + 1] = what end end
local function near(a, b) return math.abs(a - b) <= 1e-4 * math.max(1, math.abs(b)) end
local t = TextMesh(scene)
t.text = 'Margherita'
check(t.text == 'Margherita', 'text')
t.fontSize = 20
check(t.fontSize == 20, 'fontSize')
check(t:updateLayout() == true, 'updateLayout')
local w, h = t.width, t.height
check(w > 0 and h > 0, 'width and height laid out at once: ' .. w .. ' x ' .. h)
check(near(t.worldSize.x, w / 100) and near(t.worldSize.y, h / 100), 'worldSize is the box over Pixels Per Unit 100')
t.pixelsPerUnit = 50
check(t.pixelsPerUnit == 50 and near(t.worldSize.x, w / 50), 'pixelsPerUnit 50 doubles worldSize')
check(t.boxWidth == 200 and t.boxHeight == 50, 'the default box')
t.boxWidth = 320 t.boxHeight = 64.4
check(t.boxWidth == 320 and t.boxHeight == 64, 'boxWidth and boxHeight')
t.fixedWidth = true
check(t.fixedWidth and t.width == 320, 'fixedWidth lays out in boxWidth')
t.fixedHeight = true
check(t.fixedHeight and t.height == 64, 'fixedHeight lays out in boxHeight')
t:setFixedSize(false)
check(not t.fixedWidth and not t.fixedHeight, 'setFixedSize')
t.sortPriority = 7
check(t.sortPriority == 7, 'sortPriority')
t.sortPriority = 500
check(t.sortPriority == 100, 'sortPriority clamps to 100')
t.receiveFog = false
check(t.receiveFog == false, 'receiveFog')
t.anchorHorizontal = TextAnchor.Center t.anchorVertical = TextAnchor.Middle
check(t.anchorHorizontal == TextAnchor.Center and t.anchorVertical == TextAnchor.Middle, 'anchors')
t.fontSizeUnit = TextFontSizeUnit.Em
check(t.fontSizeUnit == TextFontSizeUnit.Em, 'fontSizeUnit') t.fontSizeUnit = TextFontSizeUnit.PixelHeight
t.maxTextSize = 200
check(t.maxTextSize == 200, 'maxTextSize')
t:setLocalized('menu.title')
check(t.localizationKey == 'menu.title', 'setLocalized')
t.localizationKey = ''
check(t.localizationKey == '', 'localizationKey')
t.font = ''
check(t.font == '' and t:getFont() == '', 'font')
t:setFont('') t:setFont(1, '')
check(t:getFont(1) == '', 'setFont and getFont(index)')
t.horizontalAlignment = TextHorizontalAlignment.CENTER t.verticalAlignment = TextVerticalAlignment.MIDDLE
check(t.horizontalAlignment == TextHorizontalAlignment.CENTER and t.verticalAlignment == TextVerticalAlignment.MIDDLE, 'alignment')
t.fontSizeMin = 8 t.fontSizeMax = 40 t.autoSize = true
check(t.autoSize and t.fontSizeMin == 8 and t.fontSizeMax == 40, 'Auto Size') t.autoSize = false
t.multiline = true
check(t.multiline, 'multiline')
t.color = Vector4(1, 0.5, 0.25, 1)
check(near(t.color.y, 0.5), 'color')
t:setColor(1, 1, 1) t:setColor(1, 1, 1, 0.5)
check(near(t.alpha, 0.5), 'setColor') t.alpha = 1
check(near(t.alpha, 1), 'alpha')
check(t:getAscent() > 0 and t:getDescent() <= 0 and t:getLineGap() >= 0 and t:getLineHeight() > 0, 'font metrics')
check(t:getNumChars() > 1, 'getNumChars: ' .. t:getNumChars())
check(t:getCharPosition(1).x > t:getCharPosition(0).x, 'getCharPosition')
check(t:getCharWidth(77) > 0, 'getCharWidth')
t.customShader = ''
check(t.customShader == '', 'customShader')
t:setShaderUniform('u_tint', Vector4(1, 2, 3, 4)) t:setShaderUniform('u_tint', Vector3(1, 2, 3))
t:setShaderUniform('u_tint', Vector2(1, 2)) t:setShaderUniform('u_tint', 5)
check(t:getShaderUniform('u_tint').x == 5, 'setShaderUniform and getShaderUniform')
check(t:removeShaderUniform('u_tint') == true, 'removeShaderUniform')
-- the shader library members (their meaning is Text's, test_shader_library*.py): each runs on a Text Mesh
t:setShaderParam('u_glow', 2) t:setShaderParam('u_glow', Vector3(1, 0, 0))
check(t:getShaderParam('u_glow') ~= nil, 'getShaderParam')
t:removeShaderParam('u_glow')
t:setShaderGlobalBinding('u_glow', 'gameTime') t:getShaderGlobalBinding('u_glow')
t:setShaderGlobalBinding('u_glow', nil)
check(t:getShaderGlobalBinding('u_glow') == nil, 'getShaderGlobalBinding unbound')
t:setShaderTexture('u_mask', '')
check(t:getShaderTexture('u_mask') == '', 'setShaderTexture')
t:setShaderFeature('USE_GLOW', false)
check(t:isShaderFeatureEnabled('USE_GLOW') == false, 'setShaderFeature')
t.blendMode = MaterialBlendMode.ADDITIVE
check(t.blendMode == MaterialBlendMode.ADDITIVE, 'blendMode') t.blendMode = MaterialBlendMode.AUTO
t.depthWrite = MaterialDepthWrite.ENABLED
check(t.depthWrite == MaterialDepthWrite.ENABLED, 'depthWrite') t.depthWrite = MaterialDepthWrite.AUTO
local stencil = t.stencil t.stencil = stencil
t.colorWrite = -1
check(t.colorWrite == -1, 'colorWrite')
t.outlineWidth = 2 t.outlineColor = Vector4(0, 0, 0, 1)
check(t.outlineWidth == 2 and t.outlineColor.w == 1, 'outline')
t.shadowEnabled = true t.shadowColor = Vector4(0, 0, 0, 0.5) t.shadowOffset = Vector2(2, 2)
t.shadowSoftness = 1 t.shadowDilate = 0.5
check(t.shadowEnabled and near(t.shadowColor.w, 0.5) and t.shadowOffset.x == 2 and t.shadowSoftness == 1 and
      t.shadowDilate == 0.5, 'shadow')
t.visibleCharacters = 4
check(t.visibleCharacters == 4, 'visibleCharacters') t.visibleCharacters = -1
t.outlineNeighbors = 8
check(t.outlineNeighbors == 8, 'outlineNeighbors')
check(t.pixelScale == 0 and t.effectiveFontSize > 0, 'pixelScale and effectiveFontSize: ' .. t.pixelScale .. ', ' .. t.effectiveFontSize)
local box = t:getAABB()
check(box.maximum.x > box.minimum.x and box.maximum.x - box.minimum.x < 10, 'getAABB is in metres')
check(t:getWorldAABB() ~= nil, 'getWorldAABB')
return table.concat(bad, '; '), t.entity
"""


async def test_lua_text_mesh(ed: Editor):
    """S107 R26, AC15: Lua's TextMesh, a GameObject with the Text's names in text units and metres,
    found by object(name, 'TextMesh'); Text(scene, entity) on it names TextMesh"""
    s = await setup(ed)
    await ed.call("play", action="start", scene=s["scene"], fixed_fps=60, auto_pause=True)
    try:
        await ed.call("wait", frames=2)
        failed, card = (await ed.call("eval_lua", code=TEXT_MESH_LUA))["values"]
        ed.check_eq(failed, "", "every TextMesh member reads and writes")
        await ed.call("wait", frames=2)
        values = (await ed.call("eval_lua", code=f"local t = object({card}, 'TextMesh') local box = t:getWorldAABB() "
                                                 "return t.text, box.maximum.x > box.minimum.x, t.sortPriority"))["values"]
        ed.check_eq(values, ["Margherita", True, 100], "object(entity, 'TextMesh') and the drawn bounds")
        refused = await ed.call("eval_lua", expect_error=True, code=f"return Text(scene, {card}).text")
        ed.check("TextMesh(scene, entity)" in refused, f"Text(scene, entity) on a Text Mesh names TextMesh: {refused}")
    finally:
        await ed.call("play", action="stop", fixed_fps=0, auto_pause=False)
