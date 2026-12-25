# Panel Board and Case Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** A manufacturable RP2350B panel board and a printable case that provably fits it.

**Architecture:** Python scripts are the source of truth. They write a KiCad schematic, build the board from its netlist, and export positions to the OpenSCAD case. KiCad and OpenSCAD do the checking.

**Tech Stack:** KiCad 10.0.7 (`kicad-cli`, bundled Python with `pcbnew`), OpenSCAD 2021.01, Python 3.12 standard library, Freerouting 2.6.0 on Java 25.

**Spec:** `docs/superpowers/specs/2026-12-24-parasample-design.md` (sections 5, 6, 9, 10, 11)

## Global Constraints

- Panel board: 4 layers (signal, ground, supplies, signal; two were tried and did not route), 172 x 200 mm, 1.6 mm. Case: about 180 x 208 x 36 mm, at most 38 mm high without knobs; every part fits a 220 x 220 mm bed.
- 17 pads (30 mm pitch), 32 buttons (4 x 8 matrix), 49 addressable RGB LEDs, 4 knobs, 1 encoder, one 3.2 inch IPS screen module (LCD wiki MSP3222, no touch).
- Minimum track and gap 0.15 mm; minimum via 0.6/0.3 mm.
- No Roland names, logos or artwork. Panel text uses the labels in spec section 6.
- Never commit XMOS or other vendor PDFs.
- `KPY` means `"C:/Program Files/KiCad/10.0/bin/python.exe"`; `KCLI` means `kicad-cli.exe` beside it.
- Each check script finishes in about a minute; independent checks run in parallel.

## Fixed interfaces

**J1, board link, 2 x 8 header, 2.54 mm.** The main board must match it pin for pin.

| Pin | Net | Pin | Net |
|---|---|---|---|
| 1 | +5V | 2 | +5V |
| 3 | GND | 4 | GND |
| 5 | UART_M2P | 6 | UART_P2M |
| 7 | GND | 8 | PANEL_RUN |
| 9 | SWCLK | 10 | SWDIO |
| 11 | GND | 12 | CC1_SENSE |
| 13 | CC2_SENSE | 14 | PANEL_BOOT |
| 15 | GND | 16 | GND |

**RP2350B GPIO**

| GPIO | Use | GPIO | Use |
|---|---|---|---|
| 0 / 1 | UART_P2M / UART_M2P | 24, 25, 26 | Encoder A, B, switch |
| 2, 3, 5 | Screen SCK, MOSI, CS | 27 | Status LED |
| 4, 6 | Screen DC, reset | 28 | Screen backlight, PWM |
| | | 29-39 | Unused, no-connect |
| 7 | LED data | 40 (ADC0) | Pad multiplexer |
| 8-11 | Multiplexer S0-S3 | 41 (ADC1) | Sub pad |
| 12-15 | Matrix rows 0-3 | 42-45 (ADC2-5) | K1, K2, K3, volume |
| 16-23 | Matrix columns 0-7 | 46, 47 (ADC6-7) | CC1, CC2 through 10k |

**Control centres in mm, origin top left of the panel board, y down**

| Item | x | y |
|---|---|---|
| Pads 1-16, row by row | 21, 51, 81, 111 | 93, 123, 153, 183 |
| Right buttons, 3 x 8, row by row | 135, 149, 163 | 85.5 + 15n |
| FX buttons, 8 | 15 + 20.3n | 70 |
| K1, K2, K3 | 103, 128, 153 | 18 |
| Volume, encoder, sub pad | 103, 128, 153 | 46 |
| Screen module outline, 90.5 x 55.04 | 48.5 | 31.5 |

Pads are 27 mm square, the sub pad 22 mm square.

**Rear connector centres, x from the left seen from above, on a 172 mm main board.** Locked here so the case can proceed; the main board plan must conform.

| Power | USB-C | MIDI in | MIDI out | Phones 3.5 | Phones 6.35 | Mic/guitar | In R | In L | Out R | Out L |
|---|---|---|---|---|---|---|---|---|---|---|
| 8 | 22 | 36 | 48 | 60 | 75 | 93 | 111 | 128 | 145 | 162 |

The microSD slot is on the left edge, 40 mm from the rear edge.

## Review Focus

1. LED chain at full white: firmware caps it, but copper must carry 1.5 A on +5V without help. Task 3 checks track width.
2. Two or more buttons held together must not create ghost presses. Task 2 checks a diode on every switch.
3. The panel powered while the main board is off or unplugged must not float RUN or BOOT. Task 2 checks pull-ups.
4. A hard pad hit must not flex the board or crack the screen. Task 5 checks a support rib under every pad.
5. Printer tolerance: caps must not bind. Task 5 checks a 0.3 mm gap on every moving part.

---

### Task 1: Schematic writer

**Files:** Create `tools/kisch.py`; test `tools/tests/test_kisch.py`

**Interfaces:**
- Produces: `class Sheet(title: str)`; `Sheet.add(ref: str, lib_id: str, value: str, footprint: str, nets: dict[str, str | None], **fields: str) -> None`, keyed by pin number, `None` meaning no-connect; `Sheet.power_flag(net: str) -> None`; `Sheet.write(path: str) -> None`. Connections use global labels at the pins. A missing or unknown pin number raises `ValueError` naming the ref and pin.

- [ ] **Step 1:** Write tests: `test_rc_divider_netlist` builds R1/R2 between `VIN`, `MID`, `GND`, exports with `KCLI sch export netlist --format kicadxml`, asserts `MID` holds exactly `{("R1","2"),("R2","1")}`; `test_missing_pin_raises`; `test_multi_unit_symbol` places all units of `Amplifier_Operational:OPA1678`.
- [ ] **Step 2:** Run `python -m unittest tools.tests.test_kisch -v`; expect FAIL, no module.
- [ ] **Step 3:** Implement. Copy symbol definitions, resolving `extends`, from the installed KiCad libraries into the sheet's `lib_symbols`. Use UUIDs derived from the ref so output is reproducible.
- [ ] **Step 4:** Run again; expect PASS. Commit.

### Task 2: Panel schematic

**Files:** Create `hardware/panel/gen_schematic.py`, `hardware/panel/panel.kicad_pro`, `hardware/panel/panel.kicad_sch`; test `tools/tests/test_panel_netlist.py`

**Interfaces:**
- Consumes: `Sheet` from Task 1.
- Produces: refs `U1` RP2350B, `U2` 4 MB QSPI flash, `U3` CD74HC4067, `U4` 3.3 V LDO from 5 V, `U5` 74LV1T125; `PAD1`-`PAD17` (17 is the sub pad); `SW1`-`SW32`, `D1`-`D32`; `LED1`-`LED49` (pads 1-17, then buttons 1-32); `RV1`-`RV4`; `ENC1`; `J1`; `J2` 3.2 inch screen module; `J3` SWD; `Y1` 12 MHz.

Each pad sits between 3.3 V and its input, with 10k to ground. Take the RP2350 regulator, crystal and decoupling circuit from Raspberry Pi's *Hardware design with RP2350*, RP2350B schematic.

- [ ] **Step 1:** Write netlist tests: `test_j1_pinout` and `test_gpio_map` match the tables above; `test_every_switch_has_diode`; `test_led_chain_order` walks DOUT to DIN from LED1 to LED49; `test_run_and_boot_pullups` (10k to 3.3 V); `test_pad_pulldowns` (17); `test_every_ic_supply_pin_has_100nF`.
- [ ] **Step 2:** Run; expect FAIL, no schematic.
- [ ] **Step 3:** Write the generator and generate the schematic.
- [ ] **Step 4:** Run tests and `KCLI sch erc --severity-all --exit-code-violations`; expect PASS and 0 violations. Any excluded warning gets a written reason in `hardware/panel/README.md`. Commit.

### Task 3: Panel layout

**Files:** Create `hardware/panel/gen_board.py`, `hardware/panel/panel.kicad_pcb`, `hardware/lib/parasample.pretty/` (pad electrodes, 3.2 inch screen module); test `tools/tests/test_panel_board.py`

**Interfaces:**
- Consumes: Task 2 netlist and refs.
- Produces: a routed board; `hardware/panel/mechanical.json` with `{"outline": [w, h], "thickness": t, "holes": [{x, y, d}], "items": {ref: {x, y, rot, side, height}}}`.

Electrodes: interdigitated, gold plated, 0.5 mm fingers and gaps, 24 mm square, with a clear 7 mm centre for the LED. All other parts go on the back. Eight M3 holes, none under a cap.

- [ ] **Step 1:** Write tests: `test_control_positions` within 0.01 mm of the table; `test_outline_172x200`; `test_eight_m3_holes`; `test_5v_width` (at least 1.0 mm or zone up to the LED feeds); `test_all_nets_routed`.
- [ ] **Step 2:** Run with `KPY`; expect FAIL.
- [ ] **Step 3:** Place parts by script, hand-define power, crystal, flash and regulator copper, route the rest with Freerouting through `ExportSpecctraDSN` and `ImportSpecctraSES`, then pour ground on both sides.
- [ ] **Step 4:** Run tests and `KCLI pcb drc --schematic-parity --severity-all --exit-code-violations`; expect PASS, 0 violations, 0 unconnected. Render top and bottom and look at both. Commit.

### Task 4: Panel fabrication files

**Files:** Create `tools/export_fab.py`, `hardware/panel/fab/`; test `tools/tests/test_fab.py`

**Interfaces:** Produces `export_fab(project_dir: str) -> None`, reused by the main board: Gerbers, drill, position file, BOM CSV with manufacturer part numbers, schematic PDF, STEP.

- [ ] **Step 1:** Write tests: every expected layer file exists and is not empty; the BOM covers every fitted ref once; every BOM line has `MPN` and `Manufacturer`.
- [ ] **Step 2:** Run, expect FAIL; implement; run, expect PASS. Commit.

### Task 5: Case

**Files:** Create `tools/export_mech.py`, `hardware/main/mechanical.json` (from the rear connector table; board 172 x 75 mm), `case/params.scad` (generated), `case/{top,base,pad,caps,knobs,lightguide}.scad`, `case/assembly.scad`, `case/stl/`; test `tools/tests/test_case.py`

**Interfaces:** Consumes both `mechanical.json` files. Produces one STL per printed part.

Walls 2.4 mm; heat-set M3 inserts, 4.0 mm holes; 0.3 mm gap around moving parts; main board under the rear 75 mm.

- [ ] **Step 1:** Write tests, one OpenSCAD process per part in parallel: `test_parts_are_closed` (every STL edge shared by exactly two facets); `test_parts_fit_bed` (at most 220 x 220 mm); `test_no_collision` (intersection of case and board envelopes is empty); `test_every_control_has_opening`; `test_rib_under_every_pad`; `test_cap_clearance` (at least 0.3 mm); `test_params_match_boards`, which fails if `params.scad` is stale.
- [ ] **Step 2:** Run, expect FAIL; implement; run, expect PASS.
- [ ] **Step 3:** Render the assembly closed and exploded, and look at both. Commit.

### Task 6: Build notes

**Files:** Create `README.md`, `docs/build-guide.md`

- [ ] **Step 1:** Write the README: what exists, status of each part, "not proven on hardware" labels, how to regenerate and check everything.
- [ ] **Step 2:** Write the build guide: print settings, pad stack assembly, a one-pad test print to do before ordering, panel bring-up order with expected voltages.
- [ ] **Step 3:** Follow the README's commands from a fresh clone; expect all checks to pass. Commit.
