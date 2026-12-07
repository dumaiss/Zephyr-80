-- license:BSD-3-Clause
-- machine cases (tests/dat_machine.py) under harness.lua: the
-- zephyr80 machine's LS612 mapper, probed through MAME's program and I/O
-- handlers.  Entries and the control register are read from the machine's
-- saved state (no mapper port reads back); translations through the CPU's
-- program accesses; the expected values are tests/fixtures/dat.txt and, for
-- the guest, the stage list the runner writes (DAT_EXPECT).
local H = harness
local program, io_space = H.program, H.io

local function slurp(path)
    local f = assert(io.open(path, "rb"))
    local data = f:read("a")
    f:close()
    return data
end

local image = slurp(assert(os.getenv("DAT_IMAGE")))
local fixture = assert(os.getenv("DAT_FIXTURE"))
local items = H.machine.devices[":"].items
local entry_item = emu.item(items["0/m_mapper.entry"])
local control_item = emu.item(items["0/m_mapper.control"])
local share = assert(H.machine.memory.shares[":sram"])

local SRAM_BASE, SRAM_SIZE = 0x100000, 0x100000

local function entries()
    local t = {}
    for i = 0, 15 do t[i + 1] = entry_item:read(i) end
    return t
end

local function control()
    return control_item:read(0)
end

local function list(t)
    local out = {}
    for i, v in ipairs(t) do out[i] = string.format("%02X", v) end
    return table.concat(out, " ")
end

local function same(a, b)
    for i = 1, 16 do
        if a[i] ~= b[i] then return false end
    end
    return true
end

-- The SRAM's known contents: a function of the offset, so a stray write or a
-- wrong page is a mismatch.
local function sram_byte(offset)
    return (offset * 13 + (offset >> 13) * 53 + 7) & 0xff
end

local function fill_sram()
    for i = 0, SRAM_SIZE - 1 do share:write_u8(i, sram_byte(i)) end
end

-- The whole SRAM against its known contents with `writes` ({{offset, value}}) applied.
local function check_sram(writes, when)
    local special = {}
    for _, w in ipairs(writes) do special[w[1]] = w[2] end
    for i = 0, SRAM_SIZE - 1 do
        local want = special[i] or sram_byte(i)
        local got = share:read_u8(i)
        if got ~= want then H.fail("SRAM offset %05X holds %02X, want %02X %s", i, got, want, when) end
    end
end

local function rom_byte(pa)
    return image:byte(pa + 1)
end

local function expected_byte(device, pa)
    if device == "rom" then return rom_byte(pa) end
    if device == "pma" then return 0xff end
    return sram_byte(pa - SRAM_BASE)
end

local function program_entries(values)
    for i = 0, 15 do io_space:write_u8(i, values[i + 1]) end
end

local resets = 0
H.keep(emu.add_machine_reset_notifier(function() resets = resets + 1 end))

local function soft_reset()
    local before = resets
    H.machine:soft_reset()
    H.wait(function() return resets > before end, 1, "the machine reset")
end

local function rows(kind)
    local pattern = "^" .. kind .. " (.*)$"
    local lines = io.lines(fixture)
    return function()
        for line in lines do
            local rest = line:match(pattern)
            if rest then
                local fields = {}
                for token in rest:gmatch("%S+") do fields[#fields + 1] = token end
                return fields
            end
        end
    end
end

-- Reset ------------------------------------------------------------------------------

local function boot_state(label)
    local e = entries()
    local seen = {}
    local distinct = 0
    for i, v in ipairs(e) do
        H.check(v < 256, "%s: entry %d is %02X, over eight bits", label, i - 1, v)
        if not seen[v] then seen[v] = true distinct = distinct + 1 end
    end
    H.check(distinct == 16, "%s: %d distinct power-on entries (%s)", label, distinct, list(e))
    H.check(control() == 0, "%s: control %02X, want system bank and pass mode", label, control())
    local view = program:read_range(0, 0xffff, 8)
    H.check(view == image:sub(1, 0x10000), "%s: pass mode does not show the first 64 KiB of ROM", label)
    return e
end

H.case_body("reset", function()
    local patterns = { boot_state("power-on") }
    -- The mapper's ports read the idle bus whatever the high address byte.
    for _, hi in ipairs({ 0x00, 0x01, 0x2a, 0x55, 0x7f, 0x80, 0xff }) do
        for low = 0, 0x0f do
            local port = (hi << 8) | low
            local value = io_space:read_u8(port)
            H.check(value == 0xff, "IN %04X read %02X, want FF", port, value)
        end
    end
    for round = 1, 4 do
        -- Program an arbitrary map, mapped in the working bank, then reset.
        local custom = {}
        for i = 1, 16 do custom[i] = (0x81 + 5 * i) & 0xff end
        program_entries(custom)
        io_space:write_u8(0x800f, 3)
        H.check(control() == 3 and same(entries(), custom), "round %d: the programmed map did not take", round)
        soft_reset()
        local now = boot_state("reset " .. round)
        for i, previous in ipairs(patterns) do
            H.check(not same(now, previous), "reset %d repeats the power-on pattern %d", round, i)
        end
        patterns[#patterns + 1] = now
    end
    return string.format("power-on and %d resets: 16 distinct nonzero-pattern entries differing every time, system bank, pass mode, "
        .. "the first 64 KiB of ROM read at every address; mapper ports read FF at 7 high bytes", 4)
end)

-- Translation ----------------------------------------------------------------------

H.case_body("translate", function()
    fill_sram()
    local count = { rom = 0, pma = 0, sram = 0 }
    local current, current_control
    for f in rows("MAP") do
        local set = table.concat(f, " ", 1, 16)
        local ctl, la, device, pa = tonumber(f[17], 16), tonumber(f[18], 16), f[19], tonumber(f[20], 16)
        if set ~= current then
            local e = {}
            for i = 1, 16 do e[i] = tonumber(f[i], 16) end
            program_entries(e)
            H.check(same(entries(), e), "entries not programmed: %s", set)
            current, current_control = set, nil
        end
        if ctl ~= current_control then
            io_space:write_u8(0x800f, ctl)
            H.check(control() == ctl, "control %02X not programmed", ctl)
            current_control = ctl
        end
        local want = expected_byte(device, pa)
        local got = program:read_u8(la)
        H.check(got == want, "read %04X (entries %s, control %X): %02X, want %02X from %s %05X", la, set, ctl, got, want, device, pa)
        local value = want ~ 0xff
        program:write_u8(la, value)
        if device == "sram" then
            local off = pa - SRAM_BASE
            H.check(share:read_u8(off) == value, "write %04X (entries %s, control %X) missed the SRAM at %05X", la, set, ctl, pa)
            H.check(program:read_u8(la) == value, "write %04X read back %02X", la, program:read_u8(la))
            share:write_u8(off, want)
            count.sram = count.sram + 1
        else
            H.check(program:read_u8(la) == want, "write %04X changed the protected read to %02X", la, program:read_u8(la))
            -- No shadow RAM sits under ROM/PMA: not at the logical address,
            -- not at the physical address's SRAM offset.
            for _, off in ipairs({ la, pa & 0xfffff, (la | 0x10000) & 0xfffff }) do
                H.check(share:read_u8(off) == sram_byte(off), "protected write %04X reached SRAM offset %05X", la, off)
            end
            count[device] = count[device] + 1
        end
    end
    check_sram({}, "after the run")
    return string.format("%d reads and writes through the CPU's handlers (%d to SRAM pages, %d to ROM and %d to PMA ignored); "
        .. "every page number, both banks, pass mode; the SRAM unchanged elsewhere", count.rom + count.pma + count.sram, count.sram, count.rom, count.pma)
end)

-- Port decode ----------------------------------------------------------------------

H.case_body("ports", function()
    local base = {}
    for i = 1, 16 do base[i] = 0x20 + i - 1 end
    program_entries(base)
    local rows_done, by_effect = 0, { entry = 0, control = 0, none = 0 }
    for f in rows("PORT") do
        local port, value, effect = tonumber(f[1], 16), tonumber(f[2], 16), f[3]
        local index = tonumber(f[4] or "", 10)
        local before_control = effect == "control" and ((~(value & 3)) & 3) or 0
        if control() ~= before_control then
            io_space:write_u8(0x800f, before_control)
            H.check(control() == before_control, "control %02X not programmed", before_control)
        end
        io_space:write_u8(port, value)
        local want = {}
        for i = 1, 16 do want[i] = base[i] end
        if effect == "entry" then want[index + 1] = value end
        local want_control = effect == "control" and (value & 3) or before_control
        H.check(same(entries(), want), "OUT %04X,%02X (%s): entries %s, want %s", port, value, effect, list(entries()), list(want))
        H.check(control() == want_control, "OUT %04X,%02X (%s): control %02X, want %02X", port, value, effect, control(), want_control)
        if effect == "entry" then io_space:write_u8(index, base[index + 1]) end
        rows_done = rows_done + 1
        by_effect[effect] = by_effect[effect] + 1
    end
    return string.format("%d I/O writes: %d entry writes, %d control writes, %d writes that change nothing; "
        .. "A15 selects entry or control, A14-A8 alias, low byte 00h-0Fh only", rows_done, by_effect.entry, by_effect.control, by_effect.none)
end)

-- The other devices ----------------------------------------------------------------

H.case_body("peripherals", function()
    -- Every peripheral decodes the low byte alone: the V9958 takes a VRAM
    -- write through any high address byte, and the controller latches read
    -- the same through any.
    local vram = H.vdp.vram_space
    local highs = { 0x00, 0x01, 0x2a, 0x55, 0x80, 0xaa, 0xff }
    for k, hi in ipairs(highs) do
        local address = 0x0100 + k
        io_space:write_u8((hi << 8) | 0xa1, address & 0xff)
        io_space:write_u8((hi << 8) | 0xa1, 0x40 | (address >> 8))
        io_space:write_u8((hi << 8) | 0xa0, 0xc0 + k)
        local got = vram:read_u8(address)
        H.check(got == 0xc0 + k, "VRAM write through high byte %02X: %02X at %04X, want %02X", hi, got, address, 0xc0 + k)
    end
    local idle = io_space:read_u8(0x00fc)
    H.check(idle == 0x7f, "controller 0 reads %02X, want 7F", idle)
    for _, hi in ipairs(highs) do
        for _, low in ipairs({ 0xe0, 0xfc, 0xff }) do
            local want = io_space:read_u8(low)
            local got = io_space:read_u8((hi << 8) | low)
            H.check(got == want, "IN %02X%02X read %02X, want %02X", hi, low, got, want)
        end
    end
    -- Mapper registers require their decoded 16-bit port addresses.
    local before = entries()
    io_space:write_u8(0x5a05, 0x35)
    H.check(entries()[6] == 0x35 and control() == 0, "the entry write at 5A05h was not taken")
    program_entries(before)
    return "V9958 writes at 7 high address bytes land in VRAM; the controller latches read alike at every high byte"
end)

-- Guest program ---------------------------------------------------------------------

H.case_body("guest", function()
    local expect = dofile(assert(os.getenv("DAT_EXPECT")))
    fill_sram()
    local snapshots = {}
    H.keep(io_space:install_write_tap(0x0070, 0x0070, "dat-stage", function(_, data)
        snapshots[#snapshots + 1] = { stage = data, entries = entries(), control = control() }
    end))
    -- Restart the program with the SRAM in its known state.
    soft_reset()
    H.wait(function() return #snapshots >= #expect.stages end, 2, "the guest's last stage")
    H.wait(function() return H.cpu.state["HALT"].value == 1 end, 1, "the guest's HALT")
    for i, stage in ipairs(expect.stages) do
        local got = snapshots[i]
        H.check(got and got.stage == stage.stage, "stage %d missing", stage.stage)
        H.check(got.control == stage.control, "stage %d: control %02X, want %02X", stage.stage, got.control, stage.control)
        H.check(same(got.entries, stage.entries), "stage %d: entries %s, want %s", stage.stage, list(got.entries), list(stage.entries))
    end
    H.check(#snapshots == #expect.stages, "%d stage markers, want %d", #snapshots, #expect.stages)
    check_sram(expect.sram, "after the guest")
    return string.format("pass-mode boot from ROM and %d stages of real OUT (n),A, OUT (C),A, OUTI, OTIR, IN: the entries and the control "
        .. "after each stage as the architecture's port decode gives; %d SRAM bytes written through the mapping, ROM/PMA writes ignored, "
        .. "the rest of the %d KiB SRAM unchanged", #expect.stages, #expect.sram, SRAM_SIZE // 1024)
end)

-- Save state -----------------------------------------------------------------------

local SAVED = {}
for i = 1, 16 do SAVED[i] = (0x71 + 11 * i) & 0xff end

H.case_body("state-save", function()
    fill_sram()
    share:write_u8(0, 0x80)
    share:write_u8(SRAM_SIZE - 1, 0xff)
    program_entries(SAVED)
    io_space:write_u8(0x800f, 3)
    H.check(same(entries(), SAVED) and control() == 3, "the map did not take")
    H.machine:save("mapped")
    local t = H.now()
    H.wait(function() return H.now() > t + 0.05 end, 1, "the save")
    return "saved with sixteen entries, the working bank and mapped mode"
end)

H.case_body("state-load", function()
    local t = H.now()
    H.wait(function() return H.now() > t + 0.02 end, 1, "the restore")
    H.check(same(entries(), SAVED), "restored entries %s, want %s", list(entries()), list(SAVED))
    H.check(control() == 3, "restored control %02X, want 03", control())
    check_sram({ { 0, 0x80 }, { SRAM_SIZE - 1, 0xff } }, "after fresh-process restore")
    for slot = 0, 7 do
        local la = (slot << 13) | 0x0123
        local page = SAVED[9 + slot]
        local pa = (page << 13) | 0x0123
        local device = page < 0x40 and "rom" or (page < 0x80 and "pma" or "sram")
        local got, want = program:read_u8(la), expected_byte(device, pa)
        H.check(got == want, "restored read %04X: %02X, want %02X (%s %05X)", la, got, want, device, pa)
    end
    return "restored: sixteen entries, working bank and mapped mode, eight window reads through the restored map"
end)

-- Plugin and debugger --------------------------------------------------------------

H.case_body("plugin", function()
    local P = assert(emu.plugin.konaos, "the konaos plugin is not loaded")
    local checked, last_set = 0, nil
    local index = 0
    for f in rows("MAP") do
        index = index + 1
        if index % 16 == 1 then
            local set = table.concat(f, " ", 1, 16)
            if set ~= last_set then
                local e = {}
                for i = 1, 16 do e[i] = tonumber(f[i], 16) end
                program_entries(e)
                last_set = set
            end
            local ctl, la, device, pa = tonumber(f[17], 16), tonumber(f[18], 16), f[19], tonumber(f[20], 16)
            io_space:write_u8(0x800f, ctl)
            local got_device, got_pa = P.translate(string.format("0x%x", la))
            H.check(got_device == device and got_pa == pa, "translate(%04X): %s %05X, want %s %05X", la, got_device, got_pa, device, pa)
            checked = checked + 1
        end
    end
    H.check(checked > 100, "only %d translations checked", checked)
    -- phys(pc) is the same translation of the stopped PC; here() names it.
    local device, pa = P.translate("pc")
    H.check(P.here() == string.format("%05X: %s", pa, device), "here() reads %q", P.here())
    -- Preserve five-digit minimum formatting for ROM; upper SRAM naturally
    -- expands to six digits. The same stopped PC is translated in both maps.
    for _, page in ipairs({ 0x00, 0x80 }) do
        local map = {}
        for i = 1, 16 do map[i] = page end
        program_entries(map)
        io_space:write_u8(0x800f, 2)
        local logical = H.cpu.state["PC"].value
        local want = (page << 13) | (logical & 0x1fff)
        local device = page == 0 and "rom" or "sram"
        H.check(P.here() == string.format("%05X: %s", want, device), "here() format for page %02X", page)
    end
    -- SRAM reads use physical addresses.
    share:write_u8(0x1234, 0x6b)
    H.check(P.sram(SRAM_BASE + 0x1234) == 0x6b, "sram(100000h + 1234h) = %s", tostring(P.sram(SRAM_BASE + 0x1234)))
    H.check(#P.sram(SRAM_BASE + 0x1234, 4) == 4, "sram(addr, 4) length")
    share:write_u8(0, 0x80)
    share:write_u8(SRAM_SIZE - 1, 0xff)
    H.check(P.sram(SRAM_BASE) == 0x80 and P.sram(0x1fffff) == 0xff, "SRAM endpoints")
    for _, address in ipairs({ 0x1000, 0x80000, 0xfffff, 0x200000 }) do
        local ok, err = pcall(P.sram, address)
        H.check(not ok and tostring(err):find("outside SRAM", 1, true), "sram(%06X): %s", address, tostring(err))
    end
    H.check(not pcall(P.sram, 0x1fffff, 2), "SRAM range overrun accepted")
    return string.format("konaos.translate agrees with the fixture on %d samples through the machine's phys(); here, sram by "
        .. "physical address", checked)
end)


-- Optional execution-level debugger qualification; default seven probes unchanged.
H.case_body("breakpoints", function()
    local P = assert(emu.plugin.konaos, "the konaos plugin is not loaded")
    local cpu = H.cpu
    H.check(cpu.debug ~= nil, "conditional breakpoint probe needs -debug")
    for _, page in ipairs({ 0x80, 0x81 }) do
        local base = (page - 0x80) << 13
        -- LD A,page / LD (1000h),A / JP0400h. No stack, interrupts or I/O.
        local code = { 0x3e, page, 0x32, 0x00, 0x10, 0xc3, 0x00, 0x04 }
        for i, byte in ipairs(code) do share:write_u8(base + 0x400 + i - 1, byte) end
        share:write_u8(base + 0x1000, 0)
    end
    local stops, failure = {}, nil
    local breakpoint = cpu.debug:bpset(0x400, "phys(pc)==0x100400", "")
    emu.register_periodic(function()
        if H.machine.debugger.execution_state ~= "stop" then return end
        local ok, err = pcall(function()
            local device, physical = P.translate("pc")
            stops[#stops + 1] = { pc = cpu.state["PC"].value, physical = physical, device = device }
        end)
        if not ok then failure = tostring(err) end
        cpu.debug:bpclear(breakpoint)
        cpu.debug:go(0xffffffff)
    end)
    local map = {}
    for i = 1, 16 do map[i] = 0x81 end
    program_entries(map)
    io_space:write_u8(0x800f, 2)
    cpu.state["PC"].value = 0x400
    H.wait(function() return share:read_u8(0x3000) == 0x81 end, 1, "nonmatching physical-page loop")
    local t = H.now()
    H.wait(function() return H.now() > t + 0.03 end, 1, "nonmatching loop iterations")
    H.check(not failure and #stops == 0, "physical condition stopped in nonmatching page: %s", failure or tostring(#stops))
    H.trace("breakpoint nonmatch: real CPU loop at logical0400 physical102400 wrote81, zero stops")
    io_space:write_u8(0, 0x80)
    H.wait(function() return failure or #stops > 0 end, 1, "matching physical conditional breakpoint")
    H.check(not failure, "debugger observation: %s", failure or "")
    H.check(#stops == 1 and stops[1].pc == 0x400 and stops[1].physical == 0x100400 and stops[1].device == "sram",
        "conditional stop count/identity %d", #stops)
    H.wait(function() return share:read_u8(0x1000) == 0x80 end, 1, "matching page resumes after debugger stop")
    H.check(P.sram(0x101000) == 0x80 and P.sram(0x103000) == 0x81, "physical inspection changed loop bytes")
    H.trace("breakpoint match: stopped logical0400 physical100400 once; resumed real CPU wrote80; both physical reads preserved")
    return "real conditional bpset0400,phys(pc)==100400 discriminates page81 and80 at the same logical PC; plugin physical inspection and resume agree"
end)
