#!/usr/bin/env python3
"""Derive the Zephyr-80 mapper expectations from the architecture tables.

The rules below are written out from KonaOS docs/architecture.md sections
2.7.2 (translation, the register table) and 2.7.4 (programming: low ports
00h-0Fh, I/O A15 = 0 entries, A15 = 1 with low byte 0Fh the control, eight
page bits, D0 DAT_BANK, D1 MAP_ENABLE, pass mode showing the first 64 KiB
of ROM).  They import nothing from the C++ model, the Lua probes or the
KonaOS simulator.  Rows:

  MAP e0 .. e15 control logical device physical
        entries (hex), control (hex), a logical address, then `rom` or
        `pma` or `sram` and the physical address that logical address translates to
  PORT port value effect index
        an I/O write of `value` at the 16-bit `port`: `entry n` (the entry
        takes the full byte), `control` (the control register takes value & 3)
        or `none` (nothing changes)

    python3 tests/dat_fixture.py           write tests/fixtures/dat.txt
    python3 tests/dat_fixture.py --check   fail if the checked-in file is stale
"""
import argparse
import hashlib
from pathlib import Path
import random

HERE = Path(__file__).resolve().parent
FIXTURE = HERE / "fixtures" / "dat.txt"


def translate(entries, control, logical):
    """2.7.2: PA = page << 13 | (LA & 1FFFh); pages 00h-3Fh ROM, 40h-7Fh PMA, 80h-FFh SRAM."""
    if not control & 2:                      # pass mode: the first 64 KiB of ROM
        return "rom", logical
    slot = logical >> 13
    register = slot + (8 if control & 1 else 0)
    page = entries[register] & 0xFF
    return ("rom" if page < 0x40 else "pma" if page < 0x80 else "sram"), (page << 13) | (logical & 0x1FFF)


def port_effect(port):
    """2.7.4: the low byte selects the slot; I/O A15 picks entry or control."""
    low, a15 = port & 0xFF, port >> 15
    if low > 0x0F:
        return "none", "-"
    if a15 == 0:
        return "entry", str(low)
    if low == 0x0F:
        return "control", "-"
    return "none", "-"


def map_rows():
    rng = random.Random(1302)
    sets = [[0x80 + i for i in range(16)],
            [0x00, 0x3F, 0x40, 0x7F, 0x80, 0xFE, 0xFF, 0x81,
             0xFF, 0xFE, 0x80, 0x7F, 0x40, 0x3F, 0x00, 0x82]]
    sets += [[p] * 16 for p in (0x00, 0x3F, 0x40, 0x7F, 0x80, 0xFE, 0xFF)]
    sets += [[0x3F, 0x40] * 8, [0x7F, 0x80] * 8, [0xFE, 0xFF] * 8]
    sets += [[rng.randrange(256) for _ in range(16)] for _ in range(6)]
    rows = []
    offsets = (0x0000, 0x0001, 0x0123, 0x0FFF, 0x1000, 0x1FFE, 0x1FFF)
    for entries in sets:
        for control in range(4):
            for slot in range(8):
                for off in rng.sample(offsets, 4):
                    rows.append((entries, control, (slot << 13) | off))
    # Every page number reaches every entry: entry i holds page (p + i) mod 256.
    for p in range(256):
        entries = [(p + i) & 0xFF for i in range(16)]
        for control in (2, 3):
            for slot in range(8):
                rows.append((entries, control, (slot << 13) | rng.randrange(0x2000)))
    out = []
    for entries, control, logical in rows:
        device, physical = translate(entries, control, logical)
        out.append("MAP %s %x %04x %s %05x\n" % (" ".join("%02x" % e for e in entries), control, logical, device, physical))
    return out


def port_rows():
    lows = list(range(0x20)) + [0x20, 0x22, 0x40, 0x70, 0x80, 0xAF, 0xE0, 0xF0, 0xFF]
    highs = (0x00, 0x01, 0x0F, 0x2A, 0x55, 0x7E, 0x7F, 0x80, 0x81, 0xAA, 0xFE, 0xFF)
    values = (0x00, 0x3F, 0x40, 0x7F, 0x80, 0xFE, 0xFF)
    out = []
    for low in lows:
        for high in highs:
            port = (high << 8) | low
            effect, index = port_effect(port)
            for value in values:
                out.append("PORT %04x %02x %s %s\n" % (port, value, effect, index))
    return out


def build():
    header = ("# Zephyr-80 mapper fixture, written from architecture 2.7.2 and 2.7.4 by tests/dat_fixture.py.\n"
              "# MAP e0..e15 control logical device physical | PORT port value effect index (hex)\n")
    return (header + "".join(map_rows()) + "".join(port_rows())).encode()


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--check", action="store_true")
    args = parser.parse_args()
    data = build()
    if args.check:
        assert FIXTURE.read_bytes() == data, f"Stale fixture: {FIXTURE}"
    else:
        FIXTURE.write_bytes(data)
    maps = data.count(b"\nMAP ")
    ports = data.count(b"\nPORT ")
    print(f"PASS fixture: {maps} translations, {ports} port writes")
    print(f"fixture sha256={hashlib.sha256(data).hexdigest()}")


if __name__ == "__main__":
    main()
