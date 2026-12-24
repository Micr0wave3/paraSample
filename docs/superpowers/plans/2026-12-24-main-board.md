# Main Board Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** A manufacturable XU316 main board that powers up safely, can be debugged, and mates with the panel board and case.

**Architecture:** One machine-readable port map drives the schematic, the tests and later the firmware. Python scripts generate the schematic with `tools/kisch.py` and place the board; KiCad does the checking.

**Tech Stack:** KiCad 10.0.7, Python 3.12 standard library, Freerouting 2.6.0.

**Spec:** `docs/superpowers/specs/2026-12-24-parasample-design.md` (sections 4, 5, 7, 11, 12). Chip facts: `docs/xu316-hardware-notes.md` and `hardware/main/xu316_pins.csv`.

## Global Constraints

- 4 layers: signal, ground, power, signal. 172 x 75 mm, 1.6 mm.
- The J1 pinout and rear connector positions are fixed by the panel plan and must match exactly.
- 3.3 V on banks L, R and T. LV_L_N, LV_R_N and LV_T_N unconnected. No 3.3 V signal on any 1.8 V pin.
- Every chip pin comes from `xu316_pins.csv`; none is typed from memory.
- 0603 passives by default for hand soldering, smaller only where a datasheet needs it.
- Every fitted part has a verified manufacturer part number.
- Minimum track and gap 0.12 mm; minimum via 0.45/0.2 mm; anything finer is not allowed.
- Never commit vendor PDFs.

## Fixed interfaces

**Port map.** Free 3.3 V one-bit pins on tile 0: nine, all used.

| Tile | Port | Signal | Tile | Port | Signal |
|---|---|---|---|---|---|
| 0 | 1B, 1C, 4B | Flash CS, clock, data | 1 | 1B, 1C | I2S word clock, bit clock |
| 0 | 1D | Master clock in | 1 | 1D | Master clock out (X1D11) |
| 0 | 1L, 1M | I2C clock, data | 1 | 1P, 1O | I2S to main DAC, to codec |
| 0 | 1N, 1O | Panel UART out, in | 1 | 1N | I2S from codec |
| 0 | 1A, 1P | MIDI in, out | 1 | 1G, 1F, 4C | Card clock, command, data |
| 0 | 4E | Out: panel reset, panel boot, 2 spare | 1 | 1I, 1K, 1L, 8C | PSRAM clock, CS A, CS B, data |
| 0 | 4F | In: card detect, phones detect, 2 spare | 1 | 4D | Out: DAC mute, codec reset, card power, mic/guitar select |

**Memory change from the spec:** four 8 MB PSRAM chips as two side-by-side pairs on 8-bit port 8C, instead of three on a 4-bit port. Raw bandwidth is 50 MB/s at 50 MHz, or 25 MB/s at 25 MHz, against about 14 MB/s needed. Total 32 MB. This removes most of the timing risk the datasheet leaves open, for one extra chip.

**Rails**

| Rail | Source | Notes |
|---|---|---|
| +5V | USB-C, protected and switched | Soft start; at most 10 uF before the switch; feeds the panel |
| +3V3 | Buck, at least 2 A | First up |
| +1V8 | LDO, at least 300 mA | Second; enabled by +3V3 good |
| +0V9 | Buck, at least 1.5 A | Third; enabled by +1V8 good |
| +3V3A | Low-noise LDO from +5V | Converters and codec only |

A supervisor with an open-drain output holds RST_N low until +3V3, +1V8 and +0V9 are all good, and again if any drops.

## Review Focus

1. Power cycled quickly or a slow supply: the 3.3 V rail must never lead an unpowered 1.8 V rail for long, and RST_N must hold. Task 2.
2. Card inserted while running: the 3.3 V rail must not dip enough to reset. Task 3 gives the card its own switched, current-limited supply.
3. Line output at power on and off must not thump. Task 3 holds the DAC muted by default.
4. Cable plugged with static on it: every connector pin that leaves the case has ESD protection. Task 3.
5. Blank flash on a new board: JTAG must work with nothing programmed and no panel attached. Task 2.

---

### Task 1: Port map, symbols and footprints

**Files:** Create `hardware/main/portmap.json`, `hardware/main/gen_symbols.py`; extend `hardware/lib/parasample.kicad_sym` and `hardware/lib/parasample.pretty/`; test `tools/tests/test_portmap.py`

**Interfaces:** Produces `portmap.json` as `[{"signal", "tile", "port", "bit", "gpio", "pin", "dir"}]`; symbols `parasample:XU316-1024-TQ128` (generated from the CSV, 129 pins) and `parasample:TLV320AIC3204`; footprint `parasample:TQFP-128-1EP_14x14mm_P0.4mm_EP4.7mm` with 16 thermal vias and windowed paste.

- [ ] **Step 1:** Tests: every mapped pin agrees with `xu316_pins.csv`; no pin used twice; every pin except those marked 1.8 V is on bank L, R or T; nothing uses a port `lib_xud` reserves on tile 0, apart from 4B for flash; all bits of one port share a direction, except bidirectional data ports; symbol pins equal the CSV; footprint has 129 pads.
- [ ] **Step 2:** Run, expect FAIL; implement; run, expect PASS. Commit.

### Task 2: Power, processor, boot and debug schematic

**Files:** Create `hardware/main/gen_schematic.py`, `hardware/main/blocks/{power,core}.py`; test `tools/tests/test_main_power.py`

**Interfaces:** Each block is `def add(sheet: Sheet, ports: dict) -> None`. Produces nets `+5V`, `+3V3`, `+1V8`, `+0V9`, `+3V3A`, `RST_N`, and refs `U1` XU316, `U2` flash.

- [ ] **Step 1:** Netlist tests: every VDD, VDDIO, PLL, USB and ground pin on its rail; MIPI supplies grounded; LV pins and pin 55 unconnected; one 100 nF per supply pin and 10 uF bulk per rail; PLL ferrite and 1 uF; crystal with 1 M, 680 R and 2 x 22 pF; flash CS pull-up 4.7k and no pull-ups on X0D04 to X0D06; rail enables chained in order; RST_N driven only by open-drain parts; USB D+ and D- reach the connector only through ESD protection; CC1 and CC2 each 5.1k to ground; 1.8 V JTAG header matching the notes.
- [ ] **Step 2:** Add `docs/power-budget.md`: current per rail, regulator headroom of at least 30%, and heat in each regulator at maximum load.
- [ ] **Step 3:** Run, expect FAIL; implement; run, expect PASS. Commit.

### Task 3: Memory, audio, MIDI and panel link schematic

**Files:** Create `hardware/main/blocks/{memory,audio,io}.py`, `hardware/main/main.kicad_sch`; test `tools/tests/test_main_io.py`

**Interfaces:** Consumes Task 2 nets. Produces refs `J1` panel link and rear connectors `J2`-`J11`, `SW1`, `J12` microSD.

- [ ] **Step 1:** Netlist tests: every `portmap.json` signal reaches its intended part and pin; PSRAM pair A uses the 4E bits and 4F bits as two complete nibbles, and pair B the same; clock and card lines have series resistors at the driver; card lines have pull-ups; J1 equals the panel board's J1; MIDI in is optically isolated with its shield not tied to ground; line input survives 2 Vrms without clipping the codec; DAC mute defaults to muted; ESD parts on every external signal.
- [ ] **Step 2:** Run, expect FAIL; implement; run tests and ERC, expect PASS and 0 violations. Commit.

### Task 4: Layout

**Files:** Create `hardware/main/gen_board.py`, `hardware/main/main.kicad_pcb`; update `hardware/main/mechanical.json`; test `tools/tests/test_main_board.py`

- [ ] **Step 1:** Tests: outline; rear connector centres within 0.05 mm of the panel plan; microSD on the left edge 40 mm from the rear; USB pair 90 ohm for the stated stack-up, matched within 1 mm, on the top layer only; 100 nF within 3 mm of each supply pin; crystal within 8 mm; PSRAM and card groups matched within 5 mm; no signal on the ground layer; no track crosses a split in its reference plane.
- [ ] **Step 2:** Place by script. Route USB, crystal, clocks, PSRAM, card, regulators and analogue deliberately; Freerouting does only the rest.
- [ ] **Step 3:** Run tests and DRC with schematic parity; expect PASS, 0 violations, 0 unconnected. Render and look at every layer. Commit.

### Task 5: Fabrication files, fit check and bring-up guide

**Files:** Create `hardware/main/fab/`, `docs/bring-up-main-board.md`; update the case inputs

- [ ] **Step 1:** Run `export_fab` and its tests; rerun every case test against the real board positions; expect PASS.
- [ ] **Step 2:** Write the bring-up guide: checks before power, first power from a current-limited supply, expected voltage at every test point, JTAG detection, clock, flash, PSRAM, card, audio and panel link, each with a pass value and what to look at if it fails.
- [ ] **Step 3:** Fill in the schematic and layout checklists from `docs/xu316-hardware-notes.md`, one line of evidence per item. Commit.
