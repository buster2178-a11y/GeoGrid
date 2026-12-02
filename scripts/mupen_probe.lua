-- Instrumented Mupen64Plus (BizHawk) run: logs progress to a file so a crash or
-- stuck frame can be located, and captures frames at fixed points.
local base = "C:/Users/buster2178/Desktop/AI Work Place/N64 Geo SDK/build/"
local logPath = "C:/Users/buster2178/AppData/Local/Temp/mupen_probe.txt"
local logf = io.open(logPath, "w")

local function log(s)
    logf:write(s .. "\n")
    logf:flush()
end

local function shot(name)
    local path = base .. name
    local ok, err = pcall(client.screenshot, path)
    log("shot " .. name .. " frame=" .. emu.framecount() .. " ok=" .. tostring(ok) .. " err=" .. tostring(err))
end

log("start frame=" .. emu.framecount())

for i = 1, 120 do emu.frameadvance() end
log("t120 frame=" .. emu.framecount())

for i = 1, 120 do emu.frameadvance() end
log("t240 frame=" .. emu.framecount())

shot("mupen_a_4s.png")

for i = 1, 120 do emu.frameadvance() end
log("t360 frame=" .. emu.framecount())

for i = 1, 120 do emu.frameadvance() end
log("t480 frame=" .. emu.framecount())
shot("mupen_b_8s.png")

log("press start")
for i = 1, 6 do
    joypad.set({ Start = true }, 1)
    emu.frameadvance()
end
joypad.set({}, 1)
log("start released frame=" .. emu.framecount())

for i = 1, 30 do emu.frameadvance() end
log("t516 frame=" .. emu.framecount())
shot("mupen_c_after_start.png")

for i = 1, 90 do emu.frameadvance() end
log("t606 frame=" .. emu.framecount())
shot("mupen_d_play_2s.png")

for i = 1, 120 do emu.frameadvance() end
log("t726 frame=" .. emu.framecount())

for i = 1, 120 do emu.frameadvance() end
log("t846 frame=" .. emu.framecount())
shot("mupen_e_play_6s.png")

log("done frame=" .. emu.framecount())
client.exit()
