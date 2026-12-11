# Zephyr-80 Programmable Logic

WinCUPL sources and simulation vectors for the board's two ATF22V10C-10PU
programmable logic devices. Builds compile and simulate each design before
publishing a JEDEC programming file. Building does not program a chip.

## Designs

| Device | Source | Function | JEDEC output |
|---|---|---|---|
| U2 | `src/IO_DECODER.pld` | Peripheral I/O decoding, DAT write sequencing and shared WAIT | `programming/Z80_IO_DECODE.jed` |
| U5 | `src/MEM_DECODER.pld` | Memory selection, mapper control and cartridge substitution | `programming/Z80_MEM_DECODE.jed` |

The sources target `g22v10`. Select the actual ATF22V10C device in the chip
programmer. U2 uses all ten output macrocells; U5 uses six.

## Memory map

The physical address space is 2 MiB, divided into 8 KiB pages.

| Pages | Physical addresses | Region |
|---|---|---|
| `00–3F` | `000000–07FFFF` | 512 KiB ROM or cartridge |
| `40–7F` | `080000–0FFFFF` | Reserved; no local memory selected |
| `80–BF` | `100000–17FFFF` | 512 KiB SRAM, U1 |
| `C0–FF` | `180000–1FFFFF` | 512 KiB SRAM, U8 |

Reset selects pass mode and the system DAT context. Pass mode exposes the
first 64 KiB of ROM for reads and does not select memory for writes. Mapped
mode permits SRAM access and ROM-region writes for flash programming.
An active-low cartridge-detect signal substitutes the cartridge for onboard
ROM in both modes.

## I/O contract

- DAT writes use low ports `00–0F` with CPU A15 clear. A0–A3 select the register.
- MMU control uses `BC=800F`: D0 selects the DAT context and D1 enables mapping.
- A8–A14 are ignored. Control accesses also alias across low ports `00–0F`
  when A15 is set, because U2 does not receive A0–A3.
- Use `OUT (C),A` so the port address is independent of the page byte.
- Mapper registers are write-only. Interrupt-acknowledge cycles are excluded.
- Peripheral select fields are 2 for ports `20–2F`, 3 for `30–3F`, 4 for
  `40–4F`, 6 for `60–6F`, A for `A0–BF`, and E for valid reads/writes in
  `E0–FF`. The idle field is zero.

## Build on Linux

Install Python 3, Wine and WinCUPL. The default compiler directory is
`~/.wine/drive_c/WinCUPL/Shared`.

```sh
make
make DESIGN=IO_DECODER
make DESIGN=MEM_DECODER
```

To use a different WinCUPL installation:

```sh
make CUPL_SHARED="/path/to/WinCUPL/Shared"
```

`CUPL` can override the compiler executable and `CUPL_LIB` its device-library
path. With Wine, an explicit `CUPL_LIB` must be a Windows path. The build
controls the required compilation and simulation flags; arbitrary
`CUPLFLAGS` overrides are not used.

Without Make:

```sh
python3 validation/build.py
scripts/build_wincupl.sh src/IO_DECODER.pld build/IO_DECODER
```

## Build on Windows

Install Python 3 and WinCUPL. The default compiler directory is
`C:\WinCUPL\Shared`. Set `CUPL_SHARED` if it is installed elsewhere.

```bat
python validation\build.py
scripts\build_wincupl.bat src\IO_DECODER.pld build\IO_DECODER
scripts\build_wincupl.bat src\MEM_DECODER.pld build\MEM_DECODER
```

The Windows wrapper uses the same validation implementation. The Linux/Wine
build is tested; native Windows execution has not been tested.

## Validation and outputs

Every build regenerates expected-output vectors, runs the compiler's
integrated simulator, and compares every returned output row against its
expected value. U2 has 7,362 vectors and U5 has 2,048. The checks cover reset,
I/O decoding, DAT sequencing, extended WAIT, memory regions, cartridge
substitution and flash-write selection.

JEDEC files are published only after compilation and simulation succeed.
They contain the fuse map without the large simulation-vector set.
The build removes a design's previous programming file when starting its
rebuild, so a failed attempt cannot leave that file looking current.

| Directory | Contents |
|---|---|
| `src/` | Complete compiler sources |
| `simulation/` | Generated expected-output `.SI` files |
| `build/IO_DECODER/`, `build/MEM_DECODER/` | Compiler reports, simulation results, logs and source copies |
| `programming/` | Successfully built JEDEC files |
| `validation/` | Vector generator, build validator, results and hardware review evidence |

`validation/build_results.json` records pass/fail status, vector counts and
source/output hashes. Compiler `.doc` reports are plain text, not Word files.

```sh
make list
make clean
```

`make clean` removes the two designs' build directories, programming files
and current build-results file. Sources and hardware-review evidence remain.

## Electrical qualification

Successful compilation and digital simulation do not establish complete
10 MHz hardware timing. Before programming for board acceptance, qualify:

- Initial DAT-request capture and WAIT assertion against the exact CPU model
  and speed grade.
- External pull-ups and loading on WAIT and cartridge detect.
- DAT data/address setup and hold, mapper recovery and reset timing.
- Flash `/CE`, `/WE`, address and data timing during programming.

U2 generates full-clock DAT setup, strobe and hold intervals. At a 100 ns
clock period, the calculated minimum registered-edge spacing is 95.5 ns,
excluding board skew and jitter. WAIT drives low or releases; it never
actively drives high. Operation at 20 MHz is not qualified.

See [the validation review](validation/REVIEW.md) for the detailed timing
bounds and outstanding checks. The PLD files are functionally validated
candidates, not a complete electrical acceptance record.
