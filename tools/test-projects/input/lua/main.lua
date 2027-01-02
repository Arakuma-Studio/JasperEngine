-- S22's test project: pointer lock, touch phases and the input scheme (main.cpp says where it runs);
-- the scheme's switches also drive FormUI.lua's text field
Engine.mouseMode = MouseMode.CAPTURED

local logged = {}
local downs = {}

local function once(text)
    if not logged[text] then
        logged[text] = true
        Log.print(text)
    end
end

Engine.onUpdate:add("gate", function()
    local lock = Input.getPointerLockState()
    if lock == Input.POINTER_PENDING then once("[gate] pointer pending") end
    if lock == Input.POINTER_LOCKED then once("[gate] pointer locked") end

    for i = 0, Input.getTouchCount() - 1 do
        local touch = Input.getTouch(i)
        if touch.phase == Input.TOUCH_BEGAN or touch.began then once("[gate] touch " .. touch.pointer .. " began") end
        if touch.phase == Input.TOUCH_ENDED then once("[gate] touch " .. touch.pointer .. " ended") end
        if Input.getTouchDown(touch.pointer) then
            downs[touch.pointer] = (downs[touch.pointer] or 0) + 1
            Log.print("[gate] touch " .. touch.pointer .. " down " .. downs[touch.pointer])
        end
    end
    if Input.getTouchCount() >= 2 then once("[gate] two touches in a frame") end
end)

-- how far the mouse turned a look since the last L, each count with its number (the web-mouse-look gates);
-- R switches Mouse Delta to Raw
local look = 0
local looks = 0
Engine.onUpdate:add("look", function()
    look = look + Input.getMouseDelta().x
    if Input.getKeyDown(Input.KEY_L) then
        looks = looks + 1
        Log.print("[gate] look " .. looks .. ": " .. math.floor(look + 0.5))
        look = 0
    end
    if Input.getKeyDown(Input.KEY_R) then Input.rawMouseDelta = true end
end)

-- the app's lifecycle as the game hears it (the emulator's --notify-leave counts these)
Engine.onPause:add("gate", function() Log.print("[gate] app paused") end)
Engine.onResume:add("gate", function() Log.print("[gate] app resumed") end)
Engine.onFocus:add("gate", function(focused) Log.print("[gate] app focus " .. tostring(focused)) end)

-- the input scheme (input-device-awareness AC18): each switch, as the player's device changes
InputActions.onSchemeChanged = function(scheme, previous)
    Log.print("[gate] scheme " .. scheme)
    if FormUIOnScheme then FormUIOnScheme() end
end

-- controllers that come and go (the emulator's --gamepad)
Engine.onGamepadConnect:add("gate", function(pad)
    Log.print("[gate] pad " .. pad .. " connected: " .. Input.getGamepadName(pad))
end)
Engine.onGamepadDisconnect:add("gate", function(pad)
    Log.print("[gate] pad " .. pad .. " disconnected, A held " .. tostring(Input.isGamepadButtonPressed(pad, Input.GAMEPAD_BUTTON_A))
        .. ", connected " .. tostring(Input.isGamepadConnected(pad)))
end)
Engine.onGamepadButtonDown:add("gate", function(pad, button)
    Log.print("[gate] pad " .. pad .. " button " .. button .. " down")
end)
Engine.onGamepadButtonUp:add("gate", function(pad, button)
    Log.print("[gate] pad " .. pad .. " button " .. button .. " up")
end)
-- each time an axis gets to an end or the middle: a stick rests at 0, a trigger at -1
local axisAt = {}
Engine.onGamepadAxisMove:add("gate", function(pad, axis, value)
    local at = math.abs(value) < 0.05 and "0" or value > 0.95 and "1" or value < -0.95 and "-1"
    local key = pad .. " axis " .. axis
    if at and axisAt[key] ~= at then
        axisAt[key] = at
        Log.print("[gate] pad " .. key .. " at " .. at)
    end
end)

-- the Replay menu and its input script (lua/replay.lua)
require("replay")
