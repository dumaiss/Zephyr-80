# Zephyr-80 Clock Architecture

This document describes the clocks of the CPU and I/O boards and the timing that
software derives from them.

The machine has no single master clock. The CPU, the serial ports, the I/O
Controller and the expansion cards have sources of their own.

## Overview

| Clock | Source | Frequency | Used for |
|---|---|---:|---|
| `CLK_10M` | CPU board Y1, ECS-2100AX-100 | 10 MHz | Z80, mapper sequence, system side of CTC and SIOs, pBITz bus |
| serial reference | I/O board Y1 | 14.7456 MHz | divider U8 |
| `CLK_7M3728` | U8, divided by 2 | 7.3728 MHz | trigger of CTC channels 2 and 3 |
| `CLK_3M6864` | U8, divided by 4 | 3.6864 MHz | trigger of CTC channel 1 |
| `CLK_1M8432` | U8, divided by 8 | 1.8432 MHz | console, trigger of CTC channel 0 |
| user serial port | output of CTC channel 0 | programmable | SIO0/A |
| I/O Controller link | PIC, through gates | only during a transfer | SIO1/A and SIO1/B |
| I/O Controller | internal oscillator of the PIC | 64 MHz | firmware |

## CPU clock

Y1 on the CPU board clocks the Z80 (U3) and goes to the expansion bus as
`CLK_10M`. The I/O board uses it for the bus side of the CTC and both SIOs. The
speed cannot be switched.

**The machine runs at 10 MHz, although U3 is a 20 MHz part.** 20 MHz is not
supported: the LS612 mapper needs a 75 ns strobe, longer than one clock at that
speed, and the CTC and SIOs would need a clock of their own. At 10 MHz the
timing of the Mk2 board has been calculated but not yet measured. See the
[decoder review](Code/HDL/WinCUPL/validation/REVIEW.md).

A device or the mapper can lengthen a bus cycle with WAIT. Each write to a
mapper entry does so. Counting T-states therefore gives only the shortest
possible time.

## Timers

The CTC can count two things: the 10 MHz clock divided by 16 or 256 (timer
mode), or its trigger input (counter mode).

| Channel | Port | Trigger input |
|---:|---:|---:|
| 0 | `40h` | 1.8432 MHz |
| 1 | `42h` | 3.6864 MHz |
| 2 | `41h` | 7.3728 MHz |
| 3 | `43h` | 7.3728 MHz |

Ports `41h` and `42h` are in this order because of the
[wiring of the CTC](Z80%20Peripherals%20Controller.md#io-port-map).

**The system tick of KonaOS** comes from channel 2 in timer mode:

```text
10,000,000 Hz / 256 / 250 = 156.25 Hz, one tick every 6.4 ms
```

Three ticks, 19.2 ms, are the turn of one program when several are running.

## Serial ports

**Console, SIO0/B:** 1.8432 MHz goes directly to the channel.

```text
1,843,200 Hz / 16 = 115,200 baud
```

**User serial port, SIO0/A:** CTC channel 0 supplies the clock. Its time
constant and the clock setting in WR4 of the SIO give the baud rate.

## Link to the I/O Controller

SIO1 has `CLK_10M` on its bus side, but the I/O Controller supplies the clock of
both serial lanes. Gates pass it only to the selected lane.

- There is no fixed baud rate, and no clock between transfers.
- The SIO runs in synchronous mode with x1 clock.
- The clock does not wait for the Z80. The firmware leaves 16 µs per byte, so
  the receiving loop must keep up.
- If the I/O Controller stops, a polled loop can time out. A transfer that
  relies on WAIT would hang until a reset. KonaOS polls.

The details are in
[external_sync_protocol.md](Code/MCU/IOController/docs/external_sync_protocol.md).

## Real-time clock interrupt

On request the I/O Controller pulses `/NMI` at 1,000 to 32,000 Hz. A hardware
timer of the PIC produces the pulses, so the work of the firmware does not
shift them. The time base is the internal oscillator of the PIC, independent of
the CPU clock. KonaOS uses this to play sampled sound.

The machine has no clock for the date and time of day.

## Expansion cards

Video and sound cards make their own clocks. The SN76489 on the Afternoon Blend
run at 3.579545 MHz. The cards are maintained in the
[PercolatorLabs repository](https://github.com/dumaiss/PercolatorLabs), the bus
in the [pBITzPlatform repository](https://github.com/dumaiss/pBITzPlatform).

## Sources of truth

If this document disagrees with one of these, they are right:

| Subject | Source |
|---|---|
| CPU clock | `Schem/Zephyr-80-CPU/CPU_AddressDecoding.kicad_sch` |
| serial reference and divider | `Schem/Zephyr-80-IO/BaudClock.kicad_sch` |
| wiring of CTC and SIOs | `Schem/Zephyr-80-IO/IO Controller.kicad_sch`, except its text note about the CTC ports |
| pace of the link | `Code/MCU/IOController/include/external_sync.h` |
| clock of the PIC | `Code/MCU/IOController/include/config.h` |
| real-time clock interrupt | `Code/MCU/IOController/include/rt_clock.h` |
| timer settings of KonaOS | [`hardware.h`](https://github.com/dumaiss/KonaOS/blob/zephyr-mk2/platform/zephyr80/public/hardware.h) |
