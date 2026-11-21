# Zephyr-80 MAME — the Mk2 machine

`zephyr80mk2` is the Zephyr-80 board with the memory latch and decoder replaced
by a 74LS612 mapper (KonaOS `docs/architecture.md`, section 2.7). Every other
part is the `zephyr80` machine's: the Z80, CTC, SIOs, IO controller and its
card, V9958, sound card, flash and SRAM, with the same options (`-flash`,
`-card`, `-carddir`, `-ioc_speed`, the SIO0/B pty). It is a second memory
configuration beside Mk1, not a new value of the Mk1 latch mode field, and it
runs no guest image of its own yet: the design is the source of truth, and the
machine exists so the mapper, reset and I/O behaviour can be proved before any
board.

```sh
./mamepbitzd zephyr80mk2 -flash rom.bin
```

## Structure

`zephyr80.cpp` holds a base class with the shared board (`board()`, the
peripheral I/O decode) and two memory configurations, `zephyr80_state` (Mk1:
the latch, `zephyr80_map::decode`) and `zephyr80mk2_state` (the mapper,
`zephyr80_mk2_map.h`). A configuration supplies its program handlers, its I/O
map and the debugger's `phys()`. The Mk2 state saves the sixteen entries and
the control register (`m_mapper.entry`, `m_mapper.control`).

## Memory

128 pages of 8 KiB over a 1 MiB physical space: pages 00h–3Fh are the 512 KiB
`-flash` image (physical 00000h–7FFFFh, padded with FFh like Mk1), pages
40h–7Fh the 512 KiB SRAM (80000h–FFFFFh, the `sram` share at address −
80000h). Sixteen 7-bit entries translate the 64 KiB logical space: entries 0–7
are the system bank, 8–15 the working bank, `physical = page << 13 | (logical &
1FFFh)`. ROM is never written; no RAM shadows it.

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
| A15 = 0, low byte 00h–0Fh | entry (low byte) takes the low 7 data bits | FFh |
| A15 = 1, low byte 0Fh (`800Fh`) | control: D0 DAT_BANK, D1 MAP_ENABLE, D7–D2 ignored | FFh |
| A15 = 1, low byte 00h–0Eh | nothing | FFh |

A14–A8 are not decoded: every value of them reaches the same register (the
alias set of `800Fh` is `800Fh`–`FF0Fh`, of entry 2 `0002h`–`7F02h`). A write
to `OUT (0Fh),A` with A ≥ 80h is therefore a control write of the value A. No
mapper port reads back; software keeps mirrors. Every other device decodes the
low byte alone, as on Mk1: the Mk2 I/O map repeats each peripheral's range
across A15–A8.

## Debugger and plugin

`phys(a)` (`-debug`) is the Mk2 physical address of logical address `a` under
the current mapping, from the same `translate()` the CPU's accesses use: ROM
00000h–7FFFFh, SRAM 80000h–FFFFFh. On Mk1 the same function numbers SRAM first
(see [debugging](zephyr80-debugging.md#physical-memory)). The `konaos` plugin
asks the machine for every translation: `konaos.translate([expr])` returns the
device and physical address, `konaos.here()` the stopped PC's, and
`konaos.sram(phys)` takes the physical address. The bank-based functions
(`where`, `locate`, `bp`) are Mk1's and raise an error on Mk2.

## Not modelled

- LS612 timing, pin and PLD detail: the architecture freezes none.
- Page attributes, privilege or protection: none exist in the design.
- The mapper's readback: none exists (reads are the idle bus).
- A KonaOS image for Mk2: none runs yet.

Tests: [`mk2-machine`](../tests/README.md#mk2-machine).
