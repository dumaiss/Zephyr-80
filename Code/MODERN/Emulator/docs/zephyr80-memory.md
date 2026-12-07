# Zephyr-80 MAME — the machine

The `zephyr80` machine models the Zephyr-80 Z80, LS612 address translator,
CTC, SIOs, IO controller, V9958, sound card, flash and SRAM. The `-flash`,
`-card`, `-carddir` and `-ioc_speed` options configure images and devices.

```sh
./mamepbitzd zephyr80 -flash rom.bin
```

## Structure

`zephyr80.cpp` provides the CPU memory handlers and peripheral I/O map.
`zephyr80_dat.h` defines translation and mapper writes. The state saves
all sixteen DAT entries and the control register.

## Memory

256 pages of 8 KiB over a 21-bit, 2 MiB physical space:

| Pages | Physical addresses | Device |
|---|---|---|
| 00h–3Fh | 000000h–07FFFFh | 512 KiB `-flash` image, padded with FFh |
| 40h–7Fh | 080000h–0FFFFFh | absent PMA; deterministic FFh reads, writes ignored |
| 80h–FFh | 100000h–1FFFFFh | 1 MiB SRAM (`sram` share offset = address − 100000h) |

Sixteen 8-bit entries translate the 64 KiB logical space: entries 0–7 are the
system bank, 8–15 the working bank, `physical = page << 13 | (logical &
1FFFh)`. ROM is never written; neither ROM nor PMA has shadow RAM. PMA selects
no device. Its FFh value is the emulator convention for the undriven bus;
normal software must never depend on PMA accesses.

| State | Reads and fetches show |
|---|---|
| reset, or MAP_ENABLE = 0 (pass mode) | the first 64 KiB of ROM at every address, whatever the entries hold |
| MAP_ENABLE = 1 | the entries of the DAT_BANK selected bank |

Reset selects DAT_BANK 0 and pass mode and fills the entries with sixteen
distinct pages that differ on every reset, standing in for the LS612's
undefined power-on contents; boot never depends on them.

## I/O ports

The Z80 core presents the whole 16-bit I/O address: `OUT (n),A` and `IN A,(n)`
drive A on A15–A8, `OUT (C),r` and `IN r,(C)` drive B, and `OUTI`/`OTIR` drive
the decremented B. The mapper owns low byte 00h–0Fh:

| I/O address | Write | Read |
|---|---|---|
| A15 = 0, low byte 00h–0Fh | entry (low byte) takes the full 8 data bits | FFh |
| A15 = 1, low byte 0Fh (`800Fh`) | control: D0 DAT_BANK, D1 MAP_ENABLE, D7–D2 ignored | FFh |
| A15 = 1, low byte 00h–0Eh | nothing | FFh |

A14–A8 are not decoded: every value of them reaches the same register (the
alias set of `800Fh` is `800Fh`–`FF0Fh`, of entry 2 `0002h`–`7F02h`). A write
to `OUT (0Fh),A` with A ≥ 80h is therefore a control write of the value A. No
mapper port reads back; software keeps mirrors. General entry writes use
`OUT (C),A` with B chosen independently of the page data (A15 clear);
`0F0Fh` writes entry 15, whereas `800Fh` writes control. Every other device decodes the
low byte alone: the I/O map repeats each peripheral's range
across A15–A8.

## Debugger and plugin

`phys(a)` (`-debug`) is the physical address of logical address `a` under
the current mapping, from the same `translate()` the CPU's accesses use: ROM
000000h–07FFFFh, PMA 080000h–0FFFFFh, SRAM 100000h–1FFFFFh. The `konaos` plugin asks the
machine for each translation: `konaos.translate([expr])` returns the device
(`rom`, `pma`, or `sram`) and physical address, `konaos.here()` describes the stopped PC, and
`konaos.sram(phys)` reads SRAM by physical address.

## Not modelled

- LS612 timing, pin and PLD detail: the architecture freezes none.
- Page attributes, privilege or protection: none exist in the design.
- The mapper's readback: none exists (reads are the idle bus).

Tests: [`dat-machine`](../tests/README.md#dat-machine).
