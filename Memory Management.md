# Zephyr-80 Memory Management

This document describes the memory of the Mk2 CPU board: the physical memory,
the SN74LS612 mapper that places it in the Z80's 64 KiB, and the ports that
control the mapper. It also shows how KonaOS uses them.

The board revision of 11 December 2026 replaces the earlier one with its
banking latch and 512 KiB of SRAM. Software for the latch does not run on it.

> **Test status:** the decoder equations are simulated, and KonaOS runs on this
> memory in the emulator. The new board has not been tested yet. See
> [Limits](#limits).

## In short

- The physical space is 2 MiB, divided into 256 pages of 8 KiB.
- The Z80 sees eight pages at a time, one in each 8 KiB of its address space.
- The mapper holds two such sets of eight, the **system context** and the
  **working context**. One port write switches between them.
- After a reset the mapper is off and the Z80 reads the start of the ROM.

## Parts

| Designator | Part | Task |
|---|---|---|
| U3 | Z84C0020PEC | CPU, at 10 MHz |
| J1 | SN74LS612N | memory mapper, 16 entries |
| U1 | AS7C4096A-12TCN | 512 KiB SRAM, pages `80–BF` |
| U8 | AS7C4096A-12TCN | 512 KiB SRAM, pages `C0–FF` |
| U4 | SST39SF040-55 | 512 KiB flash ROM, pages `00–3F` |
| U5 | ATF22V10C-10 | memory decoder and mapper control register |
| U2 | ATF22V10C-10 | I/O decoder, sequence of mapper writes, WAIT |

## Physical memory

| Pages | Physical addresses | Contents |
|---|---|---|
| `00–3F` | `000000–07FFFF` | flash ROM, or the cartridge if one is inserted |
| `40–7F` | `080000–0FFFFF` | reserved, no memory on the CPU board |
| `80–BF` | `100000–17FFFF` | SRAM U1 |
| `C0–FF` | `180000–1FFFFF` | SRAM U8 |

Nothing drives the bus for a read from pages `40–7F`. Software must not depend
on the value.

## Address translation

The upper three address bits choose one of eight mapper entries, and the
context bit chooses the set. The entry supplies the page number. The lower 13
bits pass through unchanged.

```text
entry            = context × 8 + (address >> 13)
physical address = page[entry] << 13 | (address & 1FFFh)
```

| CPU address | System context | Working context |
|---|---:|---:|
| `0000–1FFF` | entry 0 | entry 8 |
| `2000–3FFF` | entry 1 | entry 9 |
| `4000–5FFF` | entry 2 | entry 10 |
| `6000–7FFF` | entry 3 | entry 11 |
| `8000–9FFF` | entry 4 | entry 12 |
| `A000–BFFF` | entry 5 | entry 13 |
| `C000–DFFF` | entry 6 | entry 14 |
| `E000–FFFF` | entry 7 | entry 15 |

Any page can be in any entry, also in several at once. There are no access
rights: every program can reach every page.

The expansion bus carries the **translated** address lines A13–A18.

## Pass mode and mapped mode

| | Pass mode | Mapped mode |
|---|---|---|
| when | after a reset, or D1 of the control register = 0 | D1 = 1 |
| reads | the first 64 KiB of ROM or cartridge | the page in the entry |
| writes to SRAM pages | reach no memory | write |
| writes to ROM pages | reach no memory | reach the flash chip, for programming |

A reset selects pass mode and the system context. The contents of the entries
are undefined after power-on, so the startup code must set all the entries it
uses before it turns the mapper on.

## Mapper ports

All mapper registers are write-only. Software that needs the values keeps its
own copy.

| Register | Port in BC | Data |
|---|---|---|
| entries 0–15 | `0000h–000Fh` | page number |
| control | `800Fh` | D0 context, D1 mapper on |

| Control value | Effect |
|---:|---|
| `00h` | pass mode, system context |
| `02h` | mapped, system context |
| `03h` | mapped, working context |

**Use `OUT (C),A`.** The Z80 puts B on A8–A15, and A15 decides between an entry
and the control register. `OUT (n),A` puts A there instead, so the page number
itself would decide.

```asm
        ld      bc,#0x000A      ; entry 10: 4000-5FFF of the working context
        ld      a,#0x90         ; page 90h
        out     (c),a

        ld      bc,#0x800F      ; control register
        ld      a,#0x03         ; mapped, working context
        out     (c),a
```

- A8–A14 are ignored.
- With A15 set, all low ports `00–0F` reach the control register. Use only
  `800Fh`.
- The code that changes an entry or the context must itself stay visible
  afterwards, and so must the stack. KonaOS keeps such code in a page that both
  contexts share.

### What happens during an entry write

The LS612 is slower than a Z80 I/O cycle at 10 MHz. U2 therefore holds the CPU
with WAIT and gives setup, strobe and hold a full clock each. Software needs no
delay of its own. Interrupt acknowledge cycles do not trigger a write.

## Writing the flash

In mapped mode, writes to pages `00–3F` reach the flash chip. It accepts them
only as the command sequences of its data sheet; an ordinary stray write is not
such a sequence. While the chip erases or programs, it returns status instead
of its contents. The code doing the work must therefore run from SRAM, with
nothing else reading the ROM.

The KonaOS boot loader and `kflash` do this. A program should not do it itself.

## Cartridge

An inserted cartridge pulls the detect line low. U5 then selects the cartridge
instead of the flash chip for pages `00–3F`, in both modes. After a reset the
machine starts from the cartridge.

## How KonaOS uses the memory

### Flash

| Pages | Size | Contents |
|---|---:|---|
| `00` | 8 KiB | boot loader |
| `01–3C` | 480 KiB | KonaOS |
| `3D` | 8 KiB | free |
| `3E` | 8 KiB | settings |
| `3F` | 8 KiB | always erased |

An entry holding page `3F` marks a closed part of a program's address space:
reads return `FFh`.

`konaos-flash.bin` is the complete 512 KiB image with the boot loader, for a
programmer. `konaos.img` is KonaOS alone, for an update through the boot loader
or `kflash`. To reach the boot loader's monitor, hold Escape in the terminal
program and press reset. See the [boot loader document][loader].

### Contexts

KonaOS itself runs in the system context, programs in the working context.

| System entry | CPU address | Contents |
|---:|---|---|
| 0 | `0000–1FFF` | page `80`: vectors and entry points |
| 1–2 | `2000–5FFF` | pages `81–82`: fixed part of the nucleus |
| 3–4 | `6000–9FFF` | the code currently needed, such as a driver |
| 5–6 | `A000–DFFF` | data and copy windows |
| 7 | `E000–FFFF` | page `FF`: common page |

Page `FF` is also in entry 15. The common page is thus at `E000–FFFF` in both
contexts and holds the switching code, the interrupt vectors at `FD00h` and the
interrupt stack. The rest of the working context belongs to the running
program. Details are in the [KonaOS memory document][memory].

## I/O address decoding

U2 decodes A4–A7 and passes the result to the bus as a four-bit select field.
Each device card compares this field with its own setting.

| Low port | Field | Device |
|---|---:|---|
| `00–0F` | – | memory mapper |
| `20–2F` | 2 | SIO0: console and user serial port |
| `30–3F` | 3 | SIO1: I/O Controller link |
| `40–4F` | 4 | CTC |
| `60–6F` | 6 | cartridge I/O |
| `A0–BF` | A | video card |
| `E0–FF` | E | writes: sound card; reads: controllers |

`10–1F`, `50–5F`, `70–9F` and `C0–DF` are free. Except for the mapper, no
device decodes A8–A15.

The registers of each device are in
[Z80 Peripherals Controller](Z80%20Peripherals%20Controller.md#io-port-map).

## Limits

- **10 MHz timing:** the equations pass their simulation, but the electrical
  timing of the board has not been measured. The open checks are in the
  [decoder review](Code/HDL/WinCUPL/validation/REVIEW.md).
- **20 MHz is not supported.** The LS612 needs a longer strobe than one clock at
  that speed.
- WAIT and cartridge detect need pull-up resistors, which are not on the CPU
  board.
- In the emulator only the low port `0F` reaches the control register, on the
  board all of `00–0F` do. `800Fh` works on both.

## Sources of truth

If this document disagrees with one of these, they are right:

1. the schematic, [`Schem/Zephyr-80-CPU`](Schem/Zephyr-80-CPU)
2. the equations, [`MEM_DECODER.pld`](Code/HDL/WinCUPL/src/MEM_DECODER.pld) and
   [`IO_DECODER.pld`](Code/HDL/WinCUPL/src/IO_DECODER.pld), with their
   [README](Code/HDL/WinCUPL/README.md)
3. the constants in KonaOS, [`hardware.h`][hardware]

The emulator's model is described in
[zephyr80-memory.md](Code/MODERN/Emulator/docs/zephyr80-memory.md).

[loader]: https://github.com/dumaiss/KonaOS/blob/zephyr-mk2/docs/loader.md
[memory]: https://github.com/dumaiss/KonaOS/blob/zephyr-mk2/docs/memory.md
[hardware]: https://github.com/dumaiss/KonaOS/blob/zephyr-mk2/platform/zephyr80/public/hardware.h
