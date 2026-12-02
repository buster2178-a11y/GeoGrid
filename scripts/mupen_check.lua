-- Runs geogrid.z64 on BizHawk's Mupen64Plus core and captures frames so the
-- boot path, title screen and gameplay can be checked without a human at the
-- keyboard.
local base = "C:/Users/buster2178/Desktop/AI Work Place/N64 Geo SDK/build/"

local function log(msg)
    console.log(msg)
end

local function shot(name)
    local path = base .. name
    local ok, err = pcall(client.screenshot, path)
    if ok then
        log("SHOT " .. path .. " frame=" .. emu.framecount())
    else
        log("SHOT-FAIL " .. path .. " frame=" .. emu.framecount() .. " err=" .. tostring(err))
    end
end

local ok, ver = pcall(client.getversion)
log("BIZHAWK " .. tostring(ver) .. " core-check-start")

-- boot + first seconds of the title screen
for i = 1, 180 do
    emu.frameadvance()
end
shot("mupen_boot_3s.png")

-- title screen fully settled / animating
for i = 1, 300 do
    emu.frameadvance()
end
shot("mupen_title_8s.png")

-- leave the title with Start
for i = 1, 6 do
    joypad.set({ Start = true }, 1)
    emu.frameadvance()
end
joypad.set({}, 1)

-- gameplay frames after the wave starts
for i = 1, 120 do
    emu.frameadvance()
end
shot("mupen_play_2s.png")

for i = 1, 300 do
    emu.frameadvance()
end
shot("mupen_play_7s.png")

for i = 1, 180 do
    emu.frameadvance()
end
shot("mupen_play_10s.png")

log("DONE frame=" .. emu.framecount())
client.exit()
