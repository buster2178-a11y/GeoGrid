-- Captures the minimal smoke-test ROM after the display has had time to settle.
local base = "C:/Users/buster2178/Desktop/AI Work Place/N64 Geo SDK/build/"
for i = 1, 120 do
    emu.frameadvance()
end
client.screenshot(base .. "shot_min.png")
client.exit()
