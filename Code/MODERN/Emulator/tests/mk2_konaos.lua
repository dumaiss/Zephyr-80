-- license:BSD-3-Clause
-- The `mk2-konaos` case (tests/mk2_konaos.py): the KonaOS Mk2 production
-- image on zephyr80mk2, its V9958/HID console driven by keys and read off
-- the screen.  Runs under harness.lua.
local H = harness
local C = H.vdp.console
local K = H.keyboard

if os.getenv("HARNESS_FONT") then C.load_font(os.getenv("HARNESS_FONT")) end

local P = "/> "
local control = emu.item(H.machine.devices[":"].items["0/m_mapper.control"])

-- Machine resets, and every write of the mapper's control register (I/O
-- 800Fh) made while mapping is off: a boot's first write, which must find
-- pass mode on the system bank (00h) and enable mapping there (02h).
local resets, boots = 0, {}
H.keep(emu.add_machine_reset_notifier(function() resets = resets + 1 end))
H.keep(H.io:install_write_tap(0x800f, 0x800f, "mk2-control", function(_, data)
    local before = control:read(0)
    if before & 0x02 == 0 then
        boots[#boots + 1] = { resets = resets, before = before, value = data & 0xff, t = H.now() }
    end
end))

local transcript = assert(io.open(H.dir .. "/transcript.txt", "w"))
local function shot(name)
    transcript:write(string.format("== %s at %.3f emulated s\n", name, H.now()))
    for i, line in ipairs(C.read()) do
        local shown = C.printable(line):gsub("%s+$", "")
        if shown ~= "" then transcript:write(string.format("%2d %s\n", i, shown)) end
    end
    transcript:flush()
end

local function check_boot(n)
    local w = boots[n]
    H.check(w ~= nil, "boot %d enabled no mapping", n)
    H.check(w.before == 0x00 and w.value == 0x02,
        "boot %d: first control write %02X over %02X, want 02 over pass mode 00", n, w.value, w.before)
    return w
end

-- The last prompt row and its text after the prompt.
local function prompt_line(rows)
    for i = #rows, 1, -1 do
        if rows[i]:sub(1, #P) == P then return i, (rows[i]:sub(#P + 1):gsub("%s+$", "")) end
    end
end

-- Type `line` and wait for an answer row holding `expect` (not the
-- command row) with an empty prompt below it.
local function run(line, expect, timeout, what)
    K.type(line .. "\r")
    C.wait_for(function(rows)
        local prompt, rest = prompt_line(rows)
        if not prompt or rest ~= "" then return nil end
        for i = prompt - 1, 1, -1 do
            if rows[i]:sub(1, #P) ~= P and rows[i]:find(expect, 1, true) then return true end
            if rows[i]:sub(1, #P + #line) == P .. line then return nil end
        end
    end, timeout, what)
end

H.case_body("mk2-konaos", function()
    local notes = {}
    local _, _, t = C.wait(P, 40, "the KonaOS shell prompt on the card root")
    check_boot(1)
    H.trace("prompt at %.3f emulated s", t)
    shot("prompt")
    notes[#notes + 1] = string.format("boot 1: control 02h over pass mode, prompt %.3f s", t)

    run("echo mk2 shell", "mk2 shell", 5, "echo's answer")
    run("/fs/place.exe", "placetest PASS", 30, "placetest's verdict")
    for _, line in ipairs({ "place: home to far1 ok", "place: far1 to far2 and home ok",
                            "place: handler while far1 runs ok" }) do
        H.check(C.find(line), "placetest line missing: %s", line)
    end
    shot("placetest")
    notes[#notes + 1] = "placetest PASS (home, far 1, far 2, resident, handler in far code)"

    local t0 = H.now()
    run("/fs/pcmplay.exe /fs/t.pcm", "Playback complete.", 30, "PCMPlay's end")
    H.check(C.find("Title: Mk2 tone"), "PCMPlay printed no title")
    H.check(C.find("underruns 0"), "PCMPlay reported underruns")
    shot("pcmplay")
    notes[#notes + 1] = string.format("PCMPlay complete, underruns 0, %.3f s", H.now() - t0)

    local before = resets
    K.type("reboot\r")
    H.wait(function() return resets > before and boots[2] end, 10, "the reset and the boot after reboot")
    H.check(#boots == 2, "%d pass-mode control writes, want 2", #boots)
    local w = check_boot(2)
    H.trace("reset after reboot at %.3f emulated s", w.t)
    C.wait_for(function(rows) return not C.find("Playback complete.", rows) and prompt_line(rows) end, 40,
        "the second boot's prompt on a fresh screen")
    shot("second boot")
    run("echo again", "again", 5, "echo after the second boot")
    shot("after reboot")
    notes[#notes + 1] = string.format("reboot: reset %d, control 02h over pass mode 00h at %.3f s, second prompt", resets, w.t)
    return table.concat(notes, "; ")
end)
