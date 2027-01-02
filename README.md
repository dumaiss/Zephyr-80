# Zephyr-80

**Retro Soul, Modern Flow**

Zephyr-80 is a homebrew Z80 computer built from real retro parts and modern
support hardware. It has a Z80 at 10 MHz, 1 MiB of SRAM behind a memory mapper,
and expansion cards for video and sound. An I/O Controller looks after the SD
card, USB keyboard, mouse and gamepads.

Its operating system is [KonaOS](https://github.com/dumaiss/KonaOS), written for
this machine: several programs at once, windows on a desktop, and a shell.

![KonaOS on the Zephyr-80: the desktop, an editor, and a game](docs/images/konaos.gif)

*Recorded in the emulator; waiting times are cut out.*

Zephyr-80 is the Z80 member of the pBITz / coffee-machine family of homebrew
computers. It is a hobby project under development, not a finished product.

**This repository contains the hardware:** schematics, programmable logic, the
firmware of the I/O Controller and the emulator. KonaOS has its own repository.

## Status

The CPU board was revised on 11 December 2026 (Mk2). It runs KonaOS since
1 January 2027, with display, USB keyboard, mouse and SD card.

| Part | Status |
|---|---|
| Mk2 CPU board with memory mapper | runs KonaOS |
| KonaOS 1.0.0 | runs on the Mk2 board and in the emulator |
| I/O board: console, timers, I/O Controller | tested with the earlier CPU board |
| SD card, USB keyboard and mouse | tested with the Mk2 board |
| USB gamepads | tested with the earlier CPU board |
| Lunch Crema video card, V9958 | tested with the Mk2 board |
| Afternoon Blend sound card | tested with the earlier CPU board |
| I/O Controller firmware, level 78 | tested with the Mk2 board |
| power control by software | not finished |

## Hardware

| Part | |
|---|---|
| CPU | Z84C0020PEC at 10 MHz |
| Memory | 1 MiB SRAM, 512 KiB flash ROM that the machine can rewrite itself |
| Memory mapper | SN74LS612, 8 KiB pages, two contexts |
| Logic | two ATF22V10C |
| Timers and serial ports | Z80 CTC, two Z80 SIO |
| I/O Controller | PIC18F57Q84 |
| Console | USB serial, 115,200 baud |
| Storage | SD card with a FAT file system |
| Input | USB keyboard, mouse, up to two Logitech F310 gamepads |
| Expansion | pBITz bus, cartridge |

### Memory

The Z80 can address 64 KiB. The mapper divides them into eight pieces of 8 KiB
and places any page of the 2 MiB physical space in each. It holds two complete
sets, so a single port write switches between the system and a program.

After a reset the machine runs from the ROM. KonaOS then sets up the mapper and
moves into SRAM.

[Memory Management](Memory%20Management.md) describes pages, ports and flash.

### Ports, timers and I/O Controller

The Z80 talks to the I/O Controller through one of its SIOs. The I/O Controller
runs the FAT file system and the USB devices, so the Z80 exchanges only short
commands and blocks of data with it. It also resets the machine and can supply
an even interrupt for sampled sound.

[Z80 Peripherals Controller](Z80%20Peripherals%20Controller.md) has the port map
and the link. [Clock Architecture](Clock%20Architecture.md) has the clocks.

### Expansion cards

| Card | |
|---|---|
| **Lunch Crema** | V9958 video with 128 KiB of video memory and RGB output |
| **Afternoon Blend** | four SN76489 sound generators and an 8-bit DAC |
| **Morning Joe** | TMS9918 video, for experiments; KonaOS does not use it |

The cards are maintained in the
[PercolatorLabs repository](https://github.com/dumaiss/PercolatorLabs), the bus,
backplane and mezzanine cards in the
[pBITzPlatform repository](https://github.com/dumaiss/pBITzPlatform).

## Software

KonaOS is in the flash ROM together with a boot loader. The
[KonaOS release](https://github.com/dumaiss/KonaOS/releases/tag/sdk-1.0.0)
contains the images for the board, the SDK and a starter project for VS Code.

| To | Read |
|---|---|
| use the machine | [KonaOS user guide][user] |
| install or update KonaOS | [boot loader][loader] |
| write programs | [SDK][sdk] and [tutorials][tutorials] |
| write a driver | [driver development][drivers] |

**A new flash chip** needs `konaos-flash.bin` from a programmer. It contains the
boot loader. Later updates go over the serial port or from the SD card.

**ColecoVision games** run through [ColecoGo][coleco], a KonaOS program. It hands
the whole machine to the game; a reset leads back.

### CP/M

Earlier versions of the machine ran CP/M 2.2 with ZSDOS. KonaOS has replaced it.
The CP/M code in `Code/HOST/` needs the memory latch of the earlier CPU board,
does not run on the Mk2 board and is no longer maintained.

## Emulator

`Code/MODERN/Emulator/` contains the Zephyr-80 machine for MAME. It runs the same
KonaOS image as the board, with video, sound, card, keyboard, mouse and gamepads.
It does not reproduce the exact timing of the board.

- [Build and run](Code/MODERN/Emulator/docs/build-and-run.md)
- [What the model covers](Code/MODERN/Emulator/docs/zephyr80-device-model.md)

A ready-built emulator is part of the KonaOS release.

## Repository layout

| Path | Contents |
|---|---|
| `Schem/` | KiCad projects of the boards |
| `Code/HDL/WinCUPL/` | [equations of the two ATF22V10C](Code/HDL/WinCUPL/README.md) |
| `Code/MCU/IOController/` | [firmware of the I/O Controller](Code/MCU/IOController/README.md) |
| `Code/MCU/PMU/` | [firmware of the power unit](Code/MCU/PMU/README.md) |
| `Code/MODERN/Emulator/` | MAME machine, its documents and tests |
| `Code/HOST/` | programs and tests of the CP/M system, no longer maintained |

MAME and TinyUSB are Git submodules:

```sh
git clone --recurse-submodules https://github.com/dumaiss/Zephyr-80.git
```

## Documents

| Document | |
|---|---|
| [Memory Management](Memory%20Management.md) | memory, mapper, flash, cartridge |
| [Z80 Peripherals Controller](Z80%20Peripherals%20Controller.md) | ports, timers, serial, I/O Controller |
| [Clock Architecture](Clock%20Architecture.md) | clocks and derived timing |
| [Lessons Learned](LESSONS-LEARNED.md) | history: the bring-up of the earlier system |

If a document and the hardware sources disagree, the schematics and PLD
equations are right. Before programming a chip or applying power, check that
board, logic and firmware belong to the same revision.

## License

Zephyr-80 is licensed under the
[Solderpad Hardware License v2.1](Licence.md), with the option described there
to treat the work as Apache License 2.0.

[user]: https://github.com/dumaiss/KonaOS/blob/zephyr-mk2/docs/user-guide.md
[loader]: https://github.com/dumaiss/KonaOS/blob/zephyr-mk2/docs/loader.md
[sdk]: https://github.com/dumaiss/KonaOS/blob/zephyr-mk2/docs/sdk.md
[tutorials]: https://github.com/dumaiss/KonaOS/blob/zephyr-mk2/docs/tutorials.md
[drivers]: https://github.com/dumaiss/KonaOS/blob/zephyr-mk2/docs/driver-development.md
[coleco]: https://github.com/dumaiss/KonaOS/tree/zephyr-mk2/UserSoftware/ColecoGo
