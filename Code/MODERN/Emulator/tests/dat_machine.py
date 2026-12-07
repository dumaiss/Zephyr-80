"""machine probes: the `dat-machine` case of tests/run.py.

The `zephyr80` machine (the LS612 DAT of KonaOS architecture 2.7), probed
through MAME's own handlers by dat_machine.lua under harness.lua, one MAME
process per probe.  The expectations are tests/fixtures/dat.txt
(tests/dat_fixture.py, from the architecture tables) and the guest program
below, whose stage expectations are written out by hand.  The guest is
assembled here; it uses the real Z80 instructions that drive the mapper, so
the I/O address the CPU core presents (A on A15-A8 for OUT (n),A, B for
OUT (C),A, the decremented B for OUTI/OTIR) is what decides each write.
"""
import hashlib
import json
import os
from pathlib import Path
import re
import subprocess
import time

import mame_args

HERE = Path(__file__).resolve().parent
CASES = ("reset", "translate", "ports", "peripherals", "guest", "state", "plugin")
DEADLINE = 5   # emulated seconds per probe; MAME's own bound is two seconds later
WALL = 120
ROM_SIZE = 0x80000
MARKER_PORT = 0x0070   # unmapped: the guest's stage marker, seen by a tap

SYSTEM = [0x00, 0x80, 0x40, 0x10, 0x7F, 0xFE, 0x81, 0xFF]    # entries 0-7
WORKING = [0x00, 0x90, 0x7F, 0x11, 0x40, 0xFE, 0x80, 0xFF]   # entries 8-15


def sha(path):
    return hashlib.sha256(path.read_bytes()).hexdigest()


def rom_byte(pa):
    return (pa * 7 + (pa >> 13) * 49 + (pa >> 8) * 3 + 17) & 0xFF


# ---- a tiny Z80 assembler ---------------------------------------------------

def ld_a(n):
    return [0x3E, n]


def ld_bc(nn):
    return [0x01, nn & 0xFF, nn >> 8]


def ld_hl(nn):
    return [0x21, nn & 0xFF, nn >> 8]


def out_n(n):                   # OUT (n),A: the I/O address is A << 8 | n
    return [0xD3, n]


def in_n(n):                    # IN A,(n)
    return [0xDB, n]


OUT_C_A = [0xED, 0x79]          # the I/O address is BC
IN_A_C = [0xED, 0x78]
OUTI = [0xED, 0xA3]             # the I/O address is the decremented B, C
OTIR = [0xED, 0xB3]
HALT = [0x76]
DI = [0xF3]


def st_a(nn):                   # LD (nn),A
    return [0x32, nn & 0xFF, nn >> 8]


def ld_a_mem(nn):               # LD A,(nn)
    return [0x3A, nn & 0xFF, nn >> 8]


def entry_write(index, page):
    return ld_bc(index) + ld_a(page) + OUT_C_A


def control(value):             # BC = 800Fh, OUT (C),A
    return ld_bc(0x800F) + ld_a(value) + OUT_C_A


def marker(stage):
    return ld_bc(MARKER_PORT) + ld_a(stage) + OUT_C_A


def program_entries():
    code = []
    for index, page in enumerate(SYSTEM + WORKING):
        code += entry_write(index, page)
    return code


DATA_AT = 0x0400                # two bytes for OUTI/OTIR, in ROM page 0
DATA = [0xFE, 0xFF]


def guest():
    """(program bytes, stage expectations, SRAM writes, sram offset -> ROM address reads)."""
    code, stages = list(DI), []
    entries = SYSTEM + WORKING

    def stage(number, ents, ctl):
        nonlocal code
        code += marker(number)
        stages.append({"stage": number, "entries": list(ents), "control": ctl})

    # 1  pass mode: sixteen full-byte OUT (C),A writes leave ROM alone.
    code += program_entries()
    stage(1, entries, 0)
    # 2  OUT (n),A drives A on A15-A8: LD A,2Ah / OUT (02h),A is the I/O write
    #    at 2A02h, an entry write.  A15-A8 alias.  With A = 0AAh (A15 set) it
    #    is no entry write.
    e2 = list(entries)
    code += ld_a(0x2A) + out_n(0x02)
    e2[2] = 0x2A
    code += ld_a(0x7F) + out_n(0x0A)
    e2[10] = 0x7F
    code += ld_a(0xAA) + out_n(0x03)
    stage(2, e2, 0)
    # 3  OUT (C),A drives B: 0003h entry, 8004h nothing, 2A05h entry (data
    #    bit 7 is retained), 0F0Fh entry 15 (B=C, A15 clear), 800Eh nothing.
    e3 = list(e2)
    code += ld_bc(0x0003) + ld_a(0x33) + OUT_C_A
    e3[3] = 0x33
    code += ld_bc(0x8004) + ld_a(0x34) + OUT_C_A
    code += ld_bc(0x2A05) + ld_a(0xC5) + OUT_C_A
    e3[5] = 0xC5
    code += ld_bc(0x0F0F) + ld_a(0xFF) + OUT_C_A
    e3[15] = 0xFF
    code += ld_bc(0x800E) + ld_a(0x03) + OUT_C_A
    stage(3, e3, 0)
    # 4  OUT (0Fh),A with A = 83h is the I/O write at 830Fh: A15 set, low
    #    byte 0Fh, the control: DAT_BANK and MAP_ENABLE.  Code runs on from
    #    ROM page 0 in entry 8.
    code += ld_a(0x83) + out_n(0x0F)
    stage(4, e3, 3)
    # 5  BC = FF0Fh: A14-A8 alias the control.  D0 only: pass mode, bank 1.
    code += ld_bc(0xFF0F) + ld_a(0x01) + OUT_C_A
    stage(5, e3, 1)
    # 6  Program the clean map and select the system bank, mapped.
    code += program_entries() + control(0x02)
    stage(6, entries, 2)
    # 7  Data through the mapping.  Slot 1 of the system bank is SRAM page
    #    80h; ROM page 10h sits in slot 3 and ignores writes; E000h is page
    #    FFh in both banks. Slots 2/4 select absent PMA. Mapper ports read FFh.
    code += ld_a(0x11) + st_a(0x2000)                         # page 80h, offset 0
    code += ld_a(0x5A) + st_a(0xE010)                         # page FFh, offset 10h
    code += ld_a(0x33) + st_a(0xA000)                         # page FEh first byte
    code += ld_a(0x44) + st_a(0xBFFF)                         # page FEh last byte
    code += ld_a(0x77) + st_a(0x4000) + st_a(0x8000)          # absent PMA: ignored
    code += ld_a_mem(0x4000) + st_a(0xE060)                   # PMA reads FFh
    code += ld_a_mem(0x8000) + st_a(0xE061)
    code += ld_a(0xEE) + st_a(0x6000)                         # ROM page 10h: ignored
    code += ld_a_mem(0x6000) + st_a(0xE020)                   # reads the ROM byte
    code += in_n(0x02) + st_a(0xE040)
    code += in_n(0x0F) + st_a(0xE041)
    code += ld_bc(0x800F) + IN_A_C + st_a(0xE042)
    code += control(0x03)                                     # the working bank
    code += ld_a(0x22) + st_a(0x2000)                         # page 90h, offset 0
    code += ld_a_mem(0xE010) + st_a(0xE030)                   # the common page
    code += ld_a(0xA5) + st_a(0xFFFF)
    code += ld_a(0x99) + st_a(0x6000)                         # ROM page 11h: ignored
    code += ld_a_mem(0x6000) + st_a(0xE050)
    code += control(0x02)
    code += ld_a_mem(0xFFFF) + st_a(0xE031)
    stage(7, entries, 2)
    # 8  OUTI and OTIR drive the decremented B.  8002h counts to 7F02h: an
    #    entry write; 8103h to 8003h: none; OTIR at 0204h: 0104h then 0004h,
    #    both entry 4, the last byte stays.
    e8 = list(entries)
    code += ld_hl(DATA_AT) + ld_bc(0x8002) + OUTI
    e8[2] = DATA[0]
    code += ld_bc(0x8103) + OUTI
    code += ld_hl(DATA_AT) + ld_bc(0x0204) + OTIR
    e8[4] = DATA[1]
    stage(8, e8, 2)
    # 9  Back to pass mode, system bank.
    code += control(0x00)
    stage(9, e8, 0)
    code += HALT
    assert len(code) < DATA_AT, len(code)
    # Independently written SRAM offsets (physical - 100000h).
    # Shared page FFh stores ROM/PMA observations and reaches physical 1FFFFFh.
    sram = {0x00000: 0x11, 0x20000: 0x22, 0xFC000: 0x33, 0xFDFFF: 0x44,
            0xFE010: 0x5A, 0xFE020: rom_byte(0x10 << 13), 0xFE030: 0x5A,
            0xFE031: 0xA5, 0xFFFFF: 0xA5, 0xFE040: 0xFF, 0xFE041: 0xFF,
            0xFE042: 0xFF, 0xFE050: rom_byte(0x11 << 13), 0xFE060: 0xFF, 0xFE061: 0xFF}
    return code, stages, sram


def build_images(output):
    """The flash images and the guest's expectations; returns (pattern, guest, expectations)."""
    pattern = bytearray(rom_byte(pa) for pa in range(ROM_SIZE))
    pattern[0:2] = bytes(DI + HALT)
    # A non-HALT ROM loop lets the isolated debugger probe redirect real CPU
    # execution into its safe SRAM loops without changing CPU HALT state.
    breakpoint_image = bytearray(pattern)
    breakpoint_image[0:4] = bytes(DI + [0xC3, 0x01, 0x00])
    (output / "breakpoint.bin").write_bytes(breakpoint_image)
    code, stages, sram = guest()
    image = bytearray(rom_byte(pa) for pa in range(ROM_SIZE))
    image[0:len(code)] = bytes(code)
    image[DATA_AT:DATA_AT + len(DATA)] = bytes(DATA)
    (output / "pattern.bin").write_bytes(pattern)
    (output / "guest.bin").write_bytes(image)
    lines = ["-- generated by dat_machine.py: the guest's stage expectations and SRAM writes", "return {", "  stages = {"]
    for st in stages:
        lines.append("    { stage = %d, control = %d, entries = { %s } }," % (st["stage"], st["control"], ", ".join(str(e) for e in st["entries"])))
    lines += ["  },", "  sram = {"]
    for offset, value in sorted(sram.items()):
        lines.append("    { 0x%05X, 0x%02X }," % (offset, value))
    lines += ["  },", "}"]
    (output / "guest_expect.lua").write_text("\n".join(lines) + "\n")
    return output / "pattern.bin", output / "guest.bin", output / "guest_expect.lua"


def run_body(mame, image, case_dir, body, extra=(), env=None, deadline=DEADLINE):
    """One MAME process running case body `body`; returns (ok, exit code, log, command)."""
    command = [str(mame.resolve()), "zephyr80", "-noreadconfig", "-skip_gameinfo", "-video", "none", "-sound", "none",
               "-nothrottle", "-seconds_to_run", str(deadline + 2),
               "-cfg_directory", str(case_dir / "cfg"), "-nvram_directory", str(case_dir / "nvram"),
               "-state_directory", str(case_dir / "sta"), "-snapshot_directory", str(case_dir / "snap"),
               "-flash", str(image), "-autoboot_script", str(HERE / "harness.lua"), "-autoboot_delay", "0",
               *mame_args.EXTRA, *extra]
    environment = dict(os.environ, HARNESS_CASE=body, HARNESS_SCRIPT=str(HERE / "dat_machine.lua"),
                       HARNESS_DIR=str(case_dir), HARNESS_DEADLINE=str(deadline),
                       DAT_IMAGE=str(image), DAT_FIXTURE=str(HERE / "fixtures" / "dat.txt"), **(env or {}))
    try:
        result = subprocess.run(command, env=environment, capture_output=True, text=True, timeout=WALL)
        code, log = result.returncode, result.stdout + result.stderr
    except subprocess.TimeoutExpired as exc:
        code = 124
        log = (exc.stdout or b"").decode(errors="replace") + f"\nWALL TIMEOUT after {WALL} seconds\n"
    verdicts = [line for line in log.splitlines() if re.match(rf"(PASS|FAIL) harness {re.escape(body)}: ", line)]
    return code == 0 and len(verdicts) == 1 and verdicts[0].startswith("PASS"), code, log, command


def run(mame, konaos_image, zsdos_image, output, cases=None):
    """Run the probes (all of CASES by default) into `output`; returns one record per probe.

    `state` is two processes: one programs the mapper and saves, the next
    restores."""
    output.mkdir(parents=True, exist_ok=True)
    pattern, image, expect = build_images(output)
    results = []
    for case in cases or CASES:
        case_dir = output / case
        case_dir.mkdir(parents=True, exist_ok=True)
        start = time.monotonic()
        env = {"DAT_EXPECT": str(expect)}
        run_image = output / "breakpoint.bin" if case == "breakpoints" else (image if case == "guest" else pattern)
        if case == "state":
            ok, code, log, command = run_body(mame, run_image, case_dir, "state-save", env=env)
            if ok:
                ok, code, more, command = run_body(mame, run_image, case_dir, "state-load", ("-state", "mapped"), env=env)
                log += more
        elif case in ("plugin", "breakpoints"):
            extra = ("-debug", "-debugger", "none", "-pluginspath", str(Path(mame).resolve().parent / "plugins"), "-plugin", "konaos")
            ok, code, log, command = run_body(mame, run_image, case_dir, case, extra, env=env)
        else:
            ok, code, log, command = run_body(mame, run_image, case_dir, case, env=env)
        wall = time.monotonic() - start
        (output / f"{case}.log").write_text(log)
        lines = log.splitlines()
        emulated = re.search(r"^TRACE emulated ([0-9.]+) s", log, re.M)
        results.append({"case": case, "pass": ok, "exit": code, "wall_seconds": round(wall, 3),
                        "emulated_seconds": float(emulated.group(1)) if emulated else None,
                        "verdict": " / ".join(line for line in lines if re.match(r"(PASS|FAIL) harness ", line)) or None,
                        "traces": [line for line in lines if line.startswith("TRACE ")],
                        "log": str(output / f"{case}.log"), "command": command, "image": str(run_image),
                        "sha256": sha(run_image)})
    (output / "results.json").write_text(json.dumps(results, indent=2) + "\n")
    return results
