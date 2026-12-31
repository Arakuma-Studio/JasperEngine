-- SaveGame's test project (main.cpp says where it runs): the first start writes slot1 and, once it
-- is stored, a 256 KiB slot and a file written at time scale 0; a later start (a reload, a relaunch
-- after a kill) reads slot1 back
-- random bytes: the browser compresses what IndexedDB stores, and a repeated byte would fit any quota
local function noise(bytes)
    local parts = {}
    for i = 1, bytes // 1024 do
        local chunk = {}
        for j = 1, 1024 do chunk[j] = math.random(0, 255) end
        parts[i] = string.char(table.unpack(chunk))
    end
    return table.concat(parts)
end

local function writeBig()
    SaveGame.write("big", {blob = noise(256 * 1024)}, {onComplete = function(ok, err)
        if ok then
            Log.print("savegame: big ok")
            -- a pause menu that writes the options: stored while the game is still paused
            Time.timeScale = 0
            File.writeText("data://paused.txt", "volume")
        else
            Log.print("savegame: " .. err.code .. " (" .. err.message .. ")")
        end
    end})
end

if SaveGame.exists("slot1") then
    local data, info = SaveGame.read("slot1")
    if data and data.pos.z == 2 and data.items[5] == "b" and math.type(data.gold) == "integer" then
        Log.print("savegame: read ok gen " .. info.generation)
        -- on the web the generation is the time of the write (saved-data.md)
        if math.type(info.generation) == "integer" and info.generation < 2^53 and math.abs(info.generation // 1000000 - info.savedAt) < 2
           and SaveGame.getBackups("slot1")[1].generation == info.generation then
            Log.print("savegame: the generation is its time")
        end
    else
        Log.print("savegame: read failed (" .. tostring(info and info.message) .. ")")
    end
else
    local ok, err = SaveGame.write("slot1", {gold = 120, pos = Vector3(4, 0, 2), items = {[1] = "a", [5] = "b"}},
        {meta = {title = "Gate"}, onComplete = function(done, e)
            if done then
                Log.print("savegame: written")
                writeBig()
            else
                Log.print("savegame: " .. e.code .. " (" .. e.message .. ")")
            end
        end})
    if not ok then Log.print("savegame: write refused (" .. err.message .. ")") end
end
