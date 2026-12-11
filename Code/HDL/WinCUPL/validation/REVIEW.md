# Validation evidence and remaining limits

## Hardware snapshot

The saved project under `Documents/Zephyr-80/Schem/Zephyr-80-CPU` was copied for analysis, including its project rules. The newer `_autosave` board was not substituted for the saved board. Input hashes and pin nets are in `provenance.json` and `pin_nets.json`. The hardware review used unchanged copied inputs. Current PLD sources and results are identified by build_results.json.

CPU_A13/14/15 are now separate from mapper MO8/9/10 and the connector-side addresses. U2 pin 11 receives CPU_A15. The exported netlist and independent PCB pad-net comparison agree. The earlier CPU/mapper contention is resolved in this saved revision.

DRC: zero errors, five missing-library warnings, zero unrouted items and zero parity issues, after in-memory zone refill. This result uses the user's project settings, including their ignored checks/exclusions; it is not an assertion that every optional mechanical check is enabled. See `drc.json`. ERC is included separately; imported symbol pin-type and library warnings are not suppressed by this review.

Flash U4 remains the 55 ns SST39SF040 PLCC device, with the standard through-hole PLCC socket pad mapping. WAIT and cartridge-detect pull-ups are still external dependencies. Neither is present on the CPU board. A floating ATF input keeper is not a substitute for a defined cartridge-absent level or a shared-WAIT pull-up.

## I/O contract

| Condition | Behavior |
|---|---|
| /IORQ low, /M1 high, reset released | Ordinary I/O |
| Low byte 00–0F, A15 low, write | DAT register write; A0–A3 directly select LS612 register |
| Low byte 00–0F, A15 high, write | MMU control write; aliases are unavoidable |
| DAT/control read | No readback and no DAT transaction |
| Interrupt acknowledge | Neither mapper operation nor peripheral field asserted |
| Peripheral blocks 20,30,40,60 | Fields 2,3,4,6 |
| Peripheral blocks A0/B0 | Field A |
| Peripheral blocks E0/F0, valid read or write | Field E |
| Other/idle/reset | Peripheral field 0 |

Use OUT (C),A, with B bit 7 clear, to write any full-byte DAT value. Use BC=800F for control. Control D0 selects system/working; D1 selects pass/mapped; reset yields system/pass. Hardware readback is not required by the inspected KonaOS contract.

## Macrocell and product-term fit

These values come from the compiler's expanded product-term and symbol-table reports, not an estimate. Constants are counted as one term by this compiler.

| U2 pin | Function | Data terms used / available |
|---|---|---|
| 14 | /MMU_CTRL | 1 / 8 |
| 15 | DAT_FINISHED.D, internally fed back | 2 / 10 |
| 16 | WAIT_N constant 0 | 1 / 12 |
| 17 | CS_SEL0 | 1 / 14 |
| 18 | CS_SEL1 | 4 / 16 |
| 19 | CS_SEL2 | 3 / 16 |
| 20 | CS_SEL3 | 3 / 14 |
| 21 | DAT_RW constant 0 | 1 / 12 |
| 22 | /DAT_STROBE register | 1 / 10 |
| 23 | /DAT_CS register | 1 / 8 |

U2 uses 18 data-array terms across 10 macrocells. WAIT OE uses one term, `RESET_N & DAT_SEL`, within its one-term limit. The shared asynchronous-reset term is `!RESET_N`. Pin 13 has no register or output equation.

| U5 pin | Function | Data terms used / available |
|---|---|---|
| 18 | DAT_BANK.D | 4 / 16 |
| 19 | /MAP_MODE register | 4 / 16 |
| 20 | /CART_CS | 3 / 14 |
| 21 | /ROM_CS | 3 / 12 |
| 22 | /SRAMH_CS | 2 / 10 |
| 23 | /SRAML_CS | 2 / 8 |

U5 uses 18 data-array terms, six macrocells and one shared reset term. Four macrocells remain unused. Full reports are in `build/IO_DECODER/*.doc` and `build/MEM_DECODER/*.doc` (plain-text CUPL reports, not Word documents).

## DAT write sequence and timing

After a DAT request is sampled on a rising edge:

| Edge/state | /CS | /STROBE | U2 WAIT contribution |
|---|---|---|---|
| Idle | 1 | 1 | Z |
| E1: setup | 0 | 1 | 0 |
| E2: strobe | 0 | 0 | 0 |
| E3: hold | 0 | 1 | 0 |
| E4: complete | 1 | 1 | Z |
| Request still active | 1 | 1 | Z |

DAT_FINISHED prevents a second pulse if another device keeps the CPU waiting. At least one rising edge with DAT_WRITE inactive re-arms the sequencer. Normal intervening Z80 cycles provide this interval. Reset aborts the state machine; a reset during a write is not a guarantee that the addressed DAT entry remains unchanged. Boot must initialize the DAT contents before enabling mapping.

At an exact 100 ns period, ATF22V10C-10 clock-to-output bounds of 2–6.5 ns give **95.5 ns minimum** between successive registered edges, before subtracting board skew/jitter. This applies to CS setup, strobe width and CS hold. The LS612 requires 20 ns CS setup, 75 ns strobe width and 20 ns CS hold, giving conditional margins of 75.5, 20.5 and 75.5 ns respectively. R/W remains low throughout. These margins depend on successful request capture and a CPU-held write transaction.

**Timing validation is incomplete, and the candidate is not electrically qualified at 10 MHz.** Specifically:

1. The schematic identifies U3 generically as Z084000xP. The exact NMOS/CMOS CPU and speed grade, clock duty-cycle limits and loading are not established. The DAT request is derived from CPU strobes and is sampled by U2; its setup/hold at the first eligible edge must be proved, not assumed from functional simulation. An input transition in the register aperture is not modeled by CSIM.
2. WAIT first asserts after E1. A conservative registered-output-plus-OE propagation bound is 6.5 + 10 = 16.5 ns, excluding board delay. This must meet the CPU's first applicable I/O WAIT sampling deadline, including its automatic I/O wait state. No unconditional margin is claimed here. A missed first WAIT can invalidate the whole transaction.
3. At E4, WAIT release requires the external pull-up to overcome bus capacitance and input keepers. A slow rise may add wait states; the resistor value, fanout and capacitance are not supplied. Do not use an actively driven high level to accelerate a shared WAIT line.
4. Data and register-address setup/hold, reset recovery, and the LS612's CS-release-to-valid-map recovery must be checked against actual CPU bus timing. The TI recovery maximum is 85 ns under its specified test conditions. Full-period CS timing alone does not establish these checks.
5. No 20 MHz claim is made: a 50 ns period would give a 45.5 ns minimum strobe, below the LS612's 75 ns requirement.

## WAIT electrical behavior

The compiled equation has data fixed to 0 and a single product-term OE. Tested states produce only L or Z, including asynchronous reset. The logic never substitutes a registered high data value at release; therefore it avoids the high-drive transient risk of using an inverted registered DONE output as a pseudo-open-drain output. The ATF output is still a tri-state output with a keeper, not a physical open-drain transistor. A real external pull-up and shared-bus electrical checks remain necessary.

## Cartridge substitution

For every tested mode, region and read/write combination, cartridge-present (detect low) redirects the ROM-region select to CART_CS and suppresses ROM_CS. Cartridge-absent selects onboard flash. Pass mode permits reads only. Mapped mode permits reads and writes. Neither memory is selected for refresh/idle, I/O, reset, invalid simultaneous RD/WR, or the reserved region.

Only a cartridge compatible with the exported physical address bus and write semantics should be used. Hot insertion and cartridge-detect transitions during a cycle were not qualified. Detect is a static presence input, not a debounce circuit. Flash programming software must refuse onboard programming while a cartridge substitutes for it.

## In-system flash programming

Functional select gating passes: mapped ROM writes reach flash when no cartridge is present; pass-mode writes cannot select flash; SRAM and reserved-region accesses do not select flash. U4 /WE follows CPU /WR and /OE follows /RD. The full eight-bit DAT permutation was exhaustively checked for all 256 page values, with boundary/offset checks; it preserves all six device-local page bits. Both command addresses 5555h and 2AAAh are reachable (ROM-local pages 2 and 1 respectively).

The PLD does not generate the flash command sequence, erase polling or verification. Those remain software responsibilities, with executing code, stack and required interrupt handlers resident in SRAM. No physical erase/program operation or flash-chip behavioral simulation was performed.

Electrical programming acceptance remains open. The SST39SF040 specifies 40 ns minimum WE/CE pulse width, 40 ns data setup, 30 ns address hold and 30 ns WE/CE high time. Check the actual overlap of CE and WE and the terminating edge, including mapper settling and PLD delay, rather than adding access-time numbers. Select gating alone does not prove those margins. The candidate does not add memory-cycle wait states.

## Simulation coverage and limits

U2 covers every address-block/control-bit combination, with reset between cases and six clocks per case; held requests, back-to-back writes, and reset without a clock in every phase are added. U5 covers every control mode, physical region, cartridge state, reset state and memory-strobe combination, plus control updates and invalid strobes. Expectations come from an independent state-table generator; the compiler's integrated CSIM evaluates the actual compiled equations against them. Every output is checked (including Z); no wildcard output acceptance is used.

These are digital functional vectors. They do not model metastability, propagation hazards, analog WAIT rise, PCB loading, physical flash storage, or all power-up transients. JEDEC generation proves a compiler mapping exists, not physical programming success or hardware acceptance.

## References

- TI SN74LS610–613, pin-function table and timing: https://www.pulsar-cad.com/datasheets/32/04/00000000432.pdf
- Microchip ATF22V10C, architecture and -10 AC characteristics: https://www.microchip.com/content/dam/mchp/documents/OTH/ProductDocuments/DataSheets/doc0735.pdf
- Microchip SST39SF040, pinout and program-cycle timing: https://ww1.microchip.com/downloads/en/DeviceDoc/20005022C.pdf
- Installed WinCUPL CUPL Programmer's Reference Guide, register/OE extensions and CSIM vector syntax.
- Local KonaOS hardware.h and architecture.md; hardware constants were inspected at their recorded source path.
