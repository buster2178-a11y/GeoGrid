-- Boots the ROM in BizHawk, captures the title screen, presses Start, then
-- captures the arena a few seconds into a run. Used to verify the port renders
-- in a real N64 emulator without a human at the keyboard.
local base = "C:/Users/buster2178/Desktop/AI Work Place/N64 Geo SDK/build/"

-- let the IPL/boot finish and the title screen animate
for i = 1, 240 do
    emu.frameadvance()
end
client.screenshot(base .. "shot_title.png")

-- press start for a few frames to leave the title screen
for i = 1, 6 do
    joypad.set({ Start = true }, 1)
    emu.frameadvance()
end
joypad.set({}, 1)

-- run for ~6 seconds so enemies spawn and the grid settles
for i = 1, 360 do
    emu.frameadvance()
end
client.screenshot(base .. "shot_play.png")

client.exit()
