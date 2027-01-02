# Zephyr-80 Peripherals

This document describes the I/O board and the ports through which software
reaches it: serial ports, timers and the I/O Controller with card, keyboard,
mouse and gamepads. It also lists the ports of the video and sound cards.

KonaOS is the system of the machine. Its drivers own these devices, and
programs use them through the drivers. Read this document to write a driver, to
check the hardware or to change the firmware.

## Parts of the I/O board

| Designator | Part | Task |
|---|---|---|
| IC1 | Z80 CTC | timers, clock of the user serial port |
| IC2 | Z80 SIO/0 | SIO0: user serial port and console |
| IC3 | Z80 SIO/0 | SIO1: link to the I/O Controller |
| U15 | PIC18F57Q84 | I/O Controller |
| U1, U2 | 74AHCT125, 74AHCT1G125 | clock and data gates between SIO1 and the I/O Controller |
| U4, U5 | 74AHC595 | controller latches |
| U6 | 74HC138 | selects the latch for a controller read |
| U7 | FT230XS | USB serial interface of the console |
| U14 | MAX202 | RS-232 levels of the user serial port |
| U8 | 74HC4040 | divides 14.7456 MHz for the timers and serial ports |
| U9–U12 | 74HC688 | compare the select field with the rotary switches |
| SW1 | | reset button |
| SW2 | | NMI button, wired to the I/O Controller, not used by the firmware |

The Z80 side of the CTC and both SIOs runs from the 10 MHz system clock. See
[Clock Architecture](Clock%20Architecture.md).

### Device addresses

The CPU board sends a four-bit select field with each I/O access. Four rotary
switches on the I/O board set the value to which each device answers:

| Device | Comparator | Switch value | Ports |
|---|---|---:|---|
| SIO0 | U9 | 2 | `20–2F` |
| SIO1 | U12 | 3 | `30–3F` |
| CTC | U11 | 4 | `40–4F` |
| controllers | U10 | E | `E0–FF` |

KonaOS expects these values.

## I/O port map

| Port | Device | KonaOS driver |
|---:|---|---|
| `20h` / `21h` | SIO0/A data / control: user serial port | none |
| `22h` / `23h` | SIO0/B data / control: console | `sio` |
| `30h` / `31h` | SIO1/A data / control: bulk lane | `ioc` |
| `32h` / `33h` | SIO1/B data / control: command lane | `ioc` |
| `40h` | CTC channel 0 | none |
| `41h` | CTC channel **2** | `timer` |
| `42h` | CTC channel **1** | none |
| `43h` | CTC channel 3 | `timer` |
| `A0h` | V9958 data | `v9958` |
| `A1h` | V9958 command and status | `v9958` |
| `A2h` | V9958 palette | `v9958` |
| `A3h` | V9958 indirect register access | `v9958` |
| `A4h` | video card configuration | `v9958` |
| `E0h–E3h` | write: the four SN76489 | `sound` |
| `E4h` | write: 8-bit DAC, `80h` is the middle | `sound` |
| `FCh` | read: controller 0 | `joy` |
| `FFh` | read: controller 1 | `joy` |

**CTC channels 1 and 2 are swapped against their port numbers.** The board
connects A0 to CS1 and A1 to CS0. A text note in the schematic and earlier
versions of this document give the ports the other way round. The netlist and
KonaOS agree with the table above.

The memory mapper at `00h–0Fh` is described in
[Memory Management](Memory%20Management.md#mapper-ports).

## SIO0: serial ports

### Channel B: console

| | |
|---|---|
| Connection | USB through the FT230XS |
| Format | 115,200 baud, 8 data bits, no parity, 1 stop bit |
| Clock | 1.8432 MHz, x16 |
| Ports | `22h` data, `23h` control |

The boot loader and KonaOS both use this port. KonaOS polls it and leaves the
SIO interrupts off. A program that must receive without gaps binds the serial
device exclusively and then reads the ports itself.

### Channel A: user serial port

| | |
|---|---|
| Connection | RS-232 through the MAX202 |
| Clock | output of CTC channel 0 |
| Ports | `20h` data, `21h` control |

The baud rate follows from CTC channel 0 (port `40h`) and the clock setting in
WR4 of the SIO. KonaOS has no driver for this port.

## CTC: timers

| Channel | Port | Trigger input | Output | Use |
|---:|---:|---:|---|---|
| 0 | `40h` | 1.8432 MHz | clock of SIO0/A | free, or baud rate of the user port |
| 1 | `42h` | 3.6864 MHz | bus `CLK1`, J3 pin 26 | free |
| 2 | `41h` | 7.3728 MHz | J3 pin 25 | KonaOS system tick |
| 3 | `43h` | 7.3728 MHz | none | KonaOS program timer |

**System tick:** KonaOS runs channel 2 as a timer, with prescaler 256 and time
constant 250 from the 10 MHz clock. This gives 156.25 interrupts per second,
one every 6.4 ms.

Programs use the timer driver, which counts, measures and sends events. They do
not write to the CTC.

## SIO1: link to the I/O Controller

SIO1 is not an asynchronous serial port. It is a synchronous link with two
lanes, and the I/O Controller supplies the clock.

| Lane | Channel | Ports | Carries | Largest DATA |
|---|---|---|---|---:|
| Command | SIO1/B | `32h` / `33h` | commands and replies | 26 bytes |
| Bulk | SIO1/A | `30h` / `31h` | blocks announced by a reply | 512 bytes |

- Both lanes use External Sync with x1 clock. The I/O Controller drives
  `/SYNCA` and `/SYNCB`; an SIO mode that drives these pins itself would fight
  against it.
- The clock runs only during a transfer and rests high.
- Once synchronised, a lane stays so. Every transfer must contain whole bytes.
- Auto Enables stay off. `/DCD` and `/CTS` are only status inputs here.
- The host polls both lanes. SIO1 generates no interrupts.
- The two lanes share clock and data lines of the I/O Controller and never run
  at the same time.

### Packet

Both lanes use the same packet in both directions:

```text
A5 5A LEN_LO LEN_HI TYPE SEQ STATUS DATA... CRC_HI CRC_LO
```

`LEN` counts TYPE, SEQ, STATUS and DATA. The CRC is CRC-16-CCITT: polynomial
`1021h`, start value `0000h`, most significant bit first, no final XOR. It
covers everything from `LEN_LO` to the last DATA byte.

**The bulk lane currently does not use its CRC.** The firmware sends zeros, and
both sides ignore the two bytes. This saves time per block. The command lane
always checks its CRC. Both sides must have the same setting
(`IOC_BULK_CRC_BYPASS` in the firmware, `KOS_IOC_BULK_CRC_BYPASS` in KonaOS).

### Command

| Signal | Direction | Meaning |
|---|---|---|
| `/DCDB` | to the Z80 | the I/O Controller is ready for a command |
| `/RTSB` (`/SIO1B_INT`) | from the Z80 | a command is waiting |
| `/CTSB` | to the Z80 | doorbell: keyboard or mouse has something new |
| `/SYNCB` | to the Z80 | synchronises the lane |

1. The host waits for `/DCDB`, prepares the packet and asserts `/RTSB`.
2. The I/O Controller clocks the request in.
3. The host releases `/RTSB` and waits for the reply.
4. The I/O Controller carries out the command and sends the reply.

If a request arrives damaged, there is no reply and the host times out. The
reply type is the command with bit 7 set.

### Block transfer

```text
command             -> READY(id, direction, length)     command lane
one packet of DATA                                      bulk lane
CMD_XFER_STATUS     -> DONE(id, status), when required  command lane
```

`/RTSA` from the host and `/DCDA` or `/CTSA` from the I/O Controller admit the
block. During the block the host keeps interrupts off, because the clock does
not wait for it.

### Recovery

An ordinary error does not disturb the synchronisation. `CMD_LINK_SYNC`
synchronises both lanes again after a real loss.

The signals, timing and reasons are described in
[two-lane-transport.md](Code/MCU/IOController/docs/two-lane-transport.md) and
[external_sync_protocol.md](Code/MCU/IOController/docs/external_sync_protocol.md).

## I/O Controller

The PIC18F57Q84 works on the slow and complicated devices, so that the Z80 only
exchanges short commands with it.

| Task | Connected to |
|---|---|
| FAT file system on the SD card | card socket |
| USB keyboard, mouse and gamepads | MAX3421E USB host with hub |
| controller latches | U4, U5 |
| reset of the machine | `/RESET`, `RESET_HIGH` |
| real-time clock interrupt | `/NMI` |

Power control is prepared on the board, but the firmware leaves the power-off
line undriven until the power unit is finished. There is no battery-backed
clock: the "real-time clock" below is a fast periodic interrupt, not the time of
day.

### Commands

Firmware level 78. PING returns the level, and the host checks it before it uses
newer commands. The layouts are in
[`ioc_frame.h`](Code/MCU/IOController/include/ioc_frame.h).

| Group | Commands | Values |
|---|---|---|
| Link | PING, RESET, XFER_STATUS, PROFILE, LINK_SYNC | `01h`, `02h`, `06h`, `0Bh`, `0Ch` |
| Card blocks | SD_READ, SD_READ_BULK, SD_WRITE_BULK, SD_READ_REC, SD_WRITE_REC, SD_FLUSH, SD_READ_BLOCK | `03h`, `05h`, `07h`–`0Ah`, `0Fh` |
| Input | HID_STATUS, HID_INPUT, HID_MOUSE, HID_SERVICE | `0Dh`, `0Eh`, `12h`, `13h` |
| Card images | VOL_MOUNT, VOL_INFO | `10h`, `11h` |
| Shared folder | FS_OPENDIR to FS_SELFTEST | `20h–28h` |
| Files | FS2_CAPS to FS2_RMDIR, FS2_READ_RUN | `30h–44h`, `45h` |
| Real-time clock | RT_CLOCK | `50h` |

KonaOS uses the **Files** group for `/fs`. It offers eight open files, four
up to level 77, and one open directory at a time. READ_RUN delivers up to 2,048 consecutive bytes for
one command. The groups "Card images" and "Shared folder" were made for the
earlier CP/M system.

`04h`, a test of the bulk lane, has been removed.

| Level | Added |
|---:|---|
| 73 | storage figures in PROFILE |
| 74 | the FS2 file commands |
| 75 | HID_MOUSE |
| 76 | RT_CLOCK |
| 77 | HID_SERVICE and the doorbell for the mouse |
| 78 | eight open files instead of four |

### Keyboard and mouse

The I/O Controller translates key presses into characters and terminal
sequences and keeps them in a queue. It adds up mouse movements until the host
fetches them.

**The doorbell `/CTSB`** is low while a selected source has something for the
host. It is a level, not a pulse, and it does not cause an interrupt. The host
reads it as bit 5 of RR0 on port `33h`, after a "Reset External/Status
Interrupts" command, because the SIO latches the status bits.

`HID_SERVICE` selects the sources (bit 0 keyboard, bit 1 mouse) and fetches keys
and a mouse report in one command. After a reset only the keyboard is selected.
Without this command the host has to ask for the mouse regularly, which costs
far more time.

### Gamepads

Up to two Logitech F310 gamepads in DirectInput mode feed the controller
latches. The Z80 reads them directly, without a command, in the active-low
format of a ColecoVision controller. The idle value is `7Fh`. Address line A0
selects the pad: even port for controller 0, odd for controller 1.

The digits, `*` and `#` of a USB keyboard also appear on controller 0 as the
ColecoVision keypad. The complete mapping is in the
[firmware README](Code/MCU/IOController/README.md#controller-latch-bring-up).

### Real-time clock interrupt

`RT_CLOCK` makes the I/O Controller pulse `/NMI` at 1,000 to 32,000 Hz, or stops
it with rate 0. A program uses this to play sampled sound at an even rate.

An NMI cannot be masked, so it could also interrupt a block transfer. The
firmware therefore pauses both lanes around each pulse. The length of the pause
is part of the command. The line is open drain and undriven while the clock is
off.

## Video and sound cards

| Card | Contents | Ports |
|---|---|---|
| Lunch Crema | V9958 with 128 KiB of video memory | `A0h–A4h` |
| Afternoon Blend | four SN76489 at 3.579545 MHz, 8-bit DAC | `E0h–E4h` |

In the configuration port `A4h`, D0 selects the route of the V9958 interrupt.
D1 = 1 bypasses the wait states the card adds itself; those of the V9958 are
separate. The cards are maintained in the
[PercolatorLabs repository](https://github.com/dumaiss/PercolatorLabs).

## Interrupts

The hardware priority on the I/O board is:

```text
bus IEI -> CTC -> SIO0 -> SIO1 -> bus IEO
```

KonaOS uses interrupt mode 2 with its vector table at `FD00h`, in memory that is
always visible. The CTC has vector base `00h`.

| Source | Vector | Use in KonaOS |
|---|---:|---|
| CTC channel 0 | `00h` | entry installed, no driver |
| CTC channel 2 | `04h` | system tick |
| CTC channel 3 | `06h` | program timer |
| SIO0, SIO1 | – | off, polled |
| `/NMI` | `0066h` | real-time clock, if a program has claimed it |

Both SIOs have their W/RDY outputs on the `/WAIT` line. **Never set them to
Ready mode:** it drives the line high against other devices. KonaOS leaves the
function off.

## Status

"Tested" means tried on the physical machine.

| Function | Status |
|---|---|
| console over USB | tested |
| CTC, controller latches, gamepads | tested with the earlier CPU board |
| command and bulk lane, SD card, USB keyboard and mouse | tested with the Mk2 CPU board |
| video card | tested with the Mk2 CPU board |
| sound card | tested with the earlier CPU board |
| firmware level 78 and KonaOS | tested with the Mk2 CPU board |
| user serial port | wired, no driver |
| power control | not finished |

## Sources of truth

If this document disagrees with one of these, they are right:

1. the schematic, [`Schem/Zephyr-80-IO`](Schem/Zephyr-80-IO), except its text
   note about the CTC ports
2. the firmware, [`Code/MCU/IOController`](Code/MCU/IOController), above all
   [`ioc_frame.h`](Code/MCU/IOController/include/ioc_frame.h) and
   [`dispatch.c`](Code/MCU/IOController/src/dispatch.c)
3. the constants in KonaOS, [`hardware.h`][hardware], and its
   [drivers][drivers]

The [pin list of the I/O Controller](Code/MCU/IOController/docs/pinout.md) names
every signal. [KonaOS: devices][devices] describes the drivers.

[hardware]: https://github.com/dumaiss/KonaOS/blob/zephyr-mk2/platform/zephyr80/public/hardware.h
[drivers]: https://github.com/dumaiss/KonaOS/tree/zephyr-mk2/drivers
[devices]: https://github.com/dumaiss/KonaOS/blob/zephyr-mk2/docs/devices.md
