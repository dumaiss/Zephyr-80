# Debugging Zephyr-80

Start MAME with `-debug -plugin konaos` to inspect the CPU, mapped memory and
devices. Logical addresses use the current DAT context. The debugger
expression `phys(address)` returns the corresponding physical address:
000000h–07FFFFh for ROM, 080000h–0FFFFFh for absent PMA,
100000h–1FFFFFh for SRAM.

## Mapping and breakpoints

Use a physical-address condition to distinguish code sharing a logical
window: `bpset 8000,phys(pc)==128000`. The condition uses the same translator
as CPU accesses. `konaos.translate("pc")` returns the device and address;
`konaos.here()` formats the current PC's translation. PMA is named `pma`;
translation itself accesses no device. SRAM inspection rejects ROM, PMA and
addresses at or above the end-exclusive 200000h boundary.

## Physical memory

The `:sram` share contains 1 MiB starting at physical address 100000h.
Debugger share offsets start at zero; `konaos.sram(phys[, count])` accepts
physical addresses. `konaos.vram(offset[, count])` reads V9958 VRAM. These
inspection paths do not change mapper registers or VDP port state.

## The console

`konaos.console.read()` returns the V9958 console's 26 rows as text: cells
matched against the font the image ships (its ROMFS `v9958.mod`, read from the
`-flash` file), read from VRAM and the saved registers without a port access.
`find(text)`, `text()` and `printable(row)` help scripts;
`capture(path[, every])` appends every changed screen with its emulated time to
a file, `stop()` ends it. `konaos.keys.queue(text)` types on the USB keyboard
through MAME's input path (US legends, Shift as needed), one change a frame;
`konaos.keys.idle()` reports when it is done.

## `make run`

The KonaOS SDK's `make run` (its `docs/sdk.md`, "Running in the emulator")
stages a program into a card folder and starts this machine with `-carddir`,
`-plugin konaos` and `KONAOS_SESSION` naming a session file. The session
(`session.lua`) waits for the shell prompt on the console, types `/fs/<NAME>.EXE` and its
arguments, waits for the prompt to return and writes the program's screen lines
to the result file; `exit 1` ends MAME then. ## Save states

Every device's state is save-registered and restores in a fresh process; host
resources are never saved and are rebuilt or refused on load.

| Device | State | Handling |
|---|---|---|
| Z80 | registers, IFFs, halt, suspend (the PSG READY stretch) | stock |
| SRAM, DAT | the `sram` share (1 MiB), sixteen entries and control register | saved |
| Flash | the host `-flash` image | contents and command state saved; the length and SHA-1 of the `-flash` image are saved and compared on load, another image is a fatal error |
| CTC, SIO0, daisy chain, `/INT`, V9958 latch | stock CTC and SIO0, `m_vdp_int`, `m_vdp_config` | saved; the RS232 slot's host pty is not state |
| SIO1 lanes | registers, FIFOs, pipes, hunt, CRC, RTS/CTS/DCD/sync | saved |
| IO controller | transport phase, window, reply, bulk buffer, counters, the timer (scheduler), HID epoch, pending report | saved |
| Protocol core | FS2 tokens, cookies, positions, resolver, generation, `/SHARED`, volumes, transfers, staged writes, chunk/block/record buffers, HID queue, held keys, repeat, mouse totals, buttons and pending motion, pad slots, controller latches | saved |
| USB keyboard | held keys, last report | saved; MAME's host key levels are input, not state |
| USB mouse, gamepads | the mouse's last field positions, motion owed, button ring; each device's connection as of its last scan; each pad's slot | saved; MAME's host mouse and joystick levels are input, not state |
| Card socket | session, mount, the 16 objects, FatFs's volume and FIL/DIR objects | saved without pointers ([card socket](zephyr80-card.md#save-states)); the media's identity is saved and compared on load |
| V9958, VRAM | stock chip, 128 KiB | saved |
| PSGs, DAC | stock | saved |

A state is restored with `-state NAME` (with the media given as when it was
saved) or `manager.machine:load(NAME)`. Restoring onto media that differ from
those saved, or with another flash image, ends MAME with a fatal error naming
both identities (exit status 3); nothing saved is replayed onto changed
media. The `save-restore` case saves idle at the prompt, mid-command,
mid-bulk, mid-write and while a program runs the timer, the console and the
PSGs, on a card image and a card folder, and restores each in a fresh process:
the run ends exactly as the saving run did.
