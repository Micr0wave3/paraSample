# XU316-1024-TQ128 hardware design notes

Source: XMOS "XU316-1024-TQ128 Datasheet" (local copy in `docs/datasheets/`, not committed).
Page numbers below ("p12") are **PDF page numbers**. The number printed in the page footer is one lower.
Pin table: `hardware/main/xu316_pins.csv`, checked by `tools/tests/test_xu316_pins.py`.

Text marked **[design choice]** is a recommendation of ours, not a datasheet requirement.
The datasheet labels its operating conditions, clock figures and ordering data as preliminary (p35, p38, p41).

## 0. Read first: points that affect this design

1. **LV_L_N, LV_R_N, LV_T_N are 1.8 V domain inputs.** For 3.3 V on L, R, T leave them unconnected. Never pull them to 3V3 (p10).
2. **RST_N, JTAG, XIN and X0D12, X0D13, X0D22, X0D23, X1D12, X1D23 are 1.8 V only** (p8-10). No 3.3 V signal may reach them.
3. **3.3 V IO needs sequencing or RST_N control** (p30). See section 3.
4. **USB takes ports on the tile that runs it** (p26). Run it on tile 0; on tile 1 it would take the 4C and 4D pins. Tile 0 still has an overlap with the flash data pins that needs confirming (section 10).
5. **No xSCOPE with 4C/4D in use:** link XL0 shares those tile 1 pins (p8). Fit a JTAG-only debug connector.
6. **IO is not 5 V tolerant.** Input limit is VDDIO + 0.5 V (p34). Do not drive pins while their VDDIO is off.

## 1. Supplies

Operating limits p35, absolute maximum p34, currents p37, pins p6-7.

| Net | Pins | Min / nom / max (V) | Abs max (V) | Current | Decoupling and filtering |
|---|---|---|---|---|---|
| VDD (core) | 5, 11, 14, 18, 39, 45, 50, 54, 68, 85, 95, 104, 105, 106, 113 | 0.855 / 0.90 / 0.945 | 1.05 | 225 mA typ, 830 mA max (budget figures); 5 mA quiescent | at least 12 x 100 nF low-inductance MLCC close in, plus 10 uF or more bulk (p29, p30) |
| VDDIOL | 10, 17 | 3.3 V mode: 2.97 / 3.30 / 3.63. 1.8 V mode: 1.62 / 1.80 / 1.98 | 3.63 (1.98) | load dependent; limit 252 mA | 100 nF per pin, 10 uF or more bulk (p29, p30) |
| VDDIOR | 72, 89 | same as VDDIOL | 3.63 (1.98) | load dependent; limit 378 mA | same |
| VDDIOT | 109, 121 | same as VDDIOL | 3.63 (1.98) | load dependent; limit 504 mA | same |
| VDDIOB18 | 35, 56 | 1.62 / 1.80 / 1.98 | 1.98 | not stated; limit 126 mA | 100 nF per pin, 10 uF or more bulk (p29, p30) |
| PLL_AVDD | 41 (return PLL_AGND, 42) | 0.855 / 0.90 / 0.945 | 1.05 | 0.2 mA min, 5 mA typ | ferrite 600 ohm at 100 MHz, DCR below 1 ohm (example Taiyo Yuden BKH1005LM601-T) plus 1 uF MLCC at the pin (p29) |
| USB_VDD33 | 61 | 3.0 / 3.3 / 3.6 | not listed | HS: 0.8 typ, 1 max mA. FS transmit: 7 to 25 mA | capacitor at pin, value not stated (p26). 100 nF [design choice] |
| USB_VDD18 | 62 | 1.62 / 1.80 / 1.98 | not listed | HS: 30 typ, 36 max mA. FS transmit: 6.8 typ, 8.2 max mA | same |
| MIPI_VDD09 | 27 | 0.855 / 0.90 / 0.99 | not listed | 5.5 mA typ when used | unused: tie to GND (p30) |
| MIPI_VDD18 | 24 | 1.62 / 1.80 / 1.98 | not listed | 10 mA typ when used | unused: tie to GND (p30) |
| GND | 30, paddle (129) | - | - | - | every ground pin straight to the ground plane (p30) |

Other current facts:

- USB operation adds VDD current: HS 6 typ / 9 max mA, FS transmit 1.6 / 6.5 mA (p37).
- Whole-chip typical: 270 mW active, 5 mA standby (p5).
- VDDIO limits are the sum per bank, to be shared evenly over that bank's pins (p34).
- Per GPIO: +/-25 mA absolute, stated at 1.8 V (p34).
- Size the 0.9 V regulator for at least 1 A **[design choice]**, given the 830 mA budget maximum.

## 2. VDDIO banks and voltage select

- Four IO domains: left (L), right (R), top (T) run at 1.8 V or 3.3 V; bottom (VDDIOB18) is always 1.8 V and carries JTAG and the oscillator (p10).
- Bank of each GPIO is in the CSV `bank` column (p7-9). Banks do not follow the physical package side exactly: for example X1D13 and X1D14 sit on the bottom edge but belong to R.
- Select pins: LV_L_N = 40, LV_R_N = 52, LV_T_N = 43, each with an internal pull-up (p10).
  - 3.3 V: **leave unconnected** (tying high is also allowed). "High" means the 1.8 V domain.
  - 1.8 V: tie to GND (p10, p29).
- **For 3.3 V on L, R and T:** no connection on pins 40, 43, 52; feed 3V3 to pins 10, 17, 72, 89, 109, 121; keep pins 35 and 56 at 1V8.
- While VDDIOB18 is below its minimum and VDD is above its minimum, L/R/T behave as 1.8 V domains with the 1.8 V absolute maximum (p30).

## 3. Power-up, reset, brown-out, watchdog

### Sequencing rules (p30-31)

- Every supply must rise monotonically.
- VDD and VDDIO may ramp independently; keeping them within 50 ms of each other is preferred.
- L/R/T must be valid before reset is released (boot pins are on L). With more than one IO voltage, either hold RST_N low until L/R/T are valid, or have L/R/T valid before VDDIOB18 and VDD are.
- With 3.3 V IO: while VDDIOB18 is off, the 3.3 V rail must stay below 1.98 V unless VDD is also off. Easiest way: VDDIOB18 must not be the last rail up.
- Relying on the internal power-on reset, VDD and VDDIOB18 must both reach valid levels within T(POR) of crossing their thresholds (p31). **The datasheet gives no T(POR) value.**

**[design choice]** Order 3V3, then 1V8, then 0V9, and also hold RST_N low with a supervisor (open-drain output) until all three are good. This satisfies both sequencing options and the flash start-up time.

### Reset (p19-20, p37)

| Item | Value |
|---|---|
| RST_N | pin 38, 1.8 V, internal pull-up, Schmitt trigger, active low (p10) |
| Minimum reset pulse | 5 us |
| POR threshold VDD | 0.722 to 0.798 V |
| POR threshold VDDIOB18 | 1.425 to 1.575 V |
| RST_N high to boot start | 295 us typ, 480 us max |

- RST_N may be left unconnected if the internal reset is enough (p12).
- Drive it only open-drain or from 1.8 V logic.
- With an external reset, RST_N must also rise fast enough for USB timing; no figure is given (p95).
- All GPIO have pull-downs while in reset (p19).
- A software reset through the PLL control register keeps the PLL settings (p19).

### Brown-out and watchdog

- No brown-out behaviour is specified; only power-up is described (p19). The POR thresholds are well below the operating minimums. **[design choice]** supervise the rails externally.
- Watchdog: runs from XIN, 12-bit timer with 16-bit divider, timeout from 1 to 268,435,456 input clocks (just over 11 s at 24 MHz), resets the chip (p20).

## 4. Signal levels

### VDDIOB18 signals (p10)

| Pin | Signal | Internal | External parts |
|---|---|---|---|
| 38 | RST_N | pull-up, Schmitt | open-drain supervisor or button; none required |
| 51 | TCK | pull-down, Schmitt | to debug connector |
| 44 | TMS | pull-up | to debug connector |
| 36 | TDI | pull-up | to debug connector |
| 37 | TDO | output | to debug connector |
| 34 / 33 | XIN / XOUT | - | crystal circuit |
| 40, 52, 43 | LV_x_N | pull-up | none for 3.3 V |

- No external JTAG resistors are called for. All JTAG signals are 1.8 V (p28). TCK max 25 MHz (p39).
- GPIO X0D12, X0D13, X0D22, X0D23, X1D12, X1D23 are also on this domain (p8).
- Pin 55 is NC: connect nothing (p6).

### IO drive and thresholds

Drive (p10-11): default 4 mA, fast edge. Software can select 2, 8 or 12 mA and slew control. Inputs default to no Schmitt trigger and no pull. Unused pins get a weak pull-down. Settings apply per port. Pins can also be open-drain (p13-14). All pins of one port must have the same direction (p13).

| Parameter | 3.3 V (p36) | 1.8 V (p35) |
|---|---|---|
| VIH min / max | 2.0 V / VDDIO+0.3 | 0.65 x VDDIO / VDDIO+0.3 |
| VIL min / max | -0.3 / 0.8 V | -0.3 V / 0.35 x VDDIO |
| VOH min (2 mA) | 2.68 V | 1.35 V |
| VOL max (2 mA) | 0.23 V | 0.24 V |
| Internal pull-up current (listed limit) | -65 uA | -35 uA |
| Internal pull-down current (listed limit) | 54 uA | 32 uA |
| Input capacitance typ | 6 pF | 6 pF |

- Use about 4.7 kohm to overcome an internal pull; do not rely on internal pulls for external circuits (p35, p36).
- Rise / fall at 4 mA into 5 pF, 3.3 V: 0.88-2.56 ns / 0.91-2.59 ns. 1.8 V: 0.76-2.09 / 0.68-2.33 ns (p38).

### Port clock rates

- The only stated limit: port sampling up to **60 MHz with respect to an external clock** (p5).
- No separate limits for 1-bit and 4-bit ports, and no setup/hold or clock-to-output figures, were found.
- The reference clock block runs at 100 MHz by default (p14), so divide-by-2 gives 50 MHz.
- Six clock blocks per tile (p14).

## 5. Crystal, PLLs, audio master clock

### Crystal (p16, p18-19)

- With a crystal it must be **24 MHz, +/-500 ppm or better**, fundamental mode, load 12 pF, ESR 60 ohm max.
- Circuit: 1 Mohm from XIN to XOUT; 680 ohm in series with XOUT; crystal between XIN and the far side of the 680 ohm; 22 pF from each crystal terminal to GND.
- Listed parts (all 12 pF, 680 ohm, 2 x 22 pF):

| Part | ESR max | Drive level |
|---|---|---|
| Seiko Epson FA-238 24.0000MD30X-W5 | 60 ohm | 10-200 uW |
| Multicomp MCSJK-7U-24.00-12-10-60-B-10 | 60 ohm | 1-200 uW |
| IQD LFXTAL032813 | 40 ohm | below 500 uW |
| TKC 7M-24.000MAAE-T | 30 ohm | 1-500 uW |

- Alternative: 1.8 V clock into XIN, XOUT open, running before reset ends (p18). 8-30 MHz, slew at least 0.1 V/ns, long-term jitter up to 2 % of period (p38). USB requires 12 or 24 MHz (p96).

### PLLs (p16-18)

- Core PLL: tile clock 600 MHz max (p38). Boot settings OD=2, F=99, R=0; the XMOS tools reprogram it after boot (p17).
- Application ("secondary") PLL: fractional-N. Input is the oscillator or the core PLL output.
  - Fout = Fin x (F + 1 + (f+1)/(p+1)) / 2 / (R+1) / (OD+1), with f < p (drop the fraction term in integer mode).
  - 0 <= R <= 63, 1 <= F <= 8191, 0 <= OD <= 7, and 360 MHz <= Fin x (F+1)/2/(R+1) <= 1800 MHz.
  - Then an application clock divider and a further divide by 2 (p17 figure). Output 171 Hz to 200 MHz.
  - Fractional mode adds jitter; the amount is not stated (p18).
- **Output pin: X1D11 (pin 23, bank L)**, also readable on tile 1 port 1D (p17-18).
- For 24.576 MHz: route X1D11 to the codec MCLK. If tile 0 needs the clock, also route it on the PCB to a free tile 0 1-bit port (p18). With bank L at 3.3 V, MCLK is a 3.3 V signal.

## 6. Boot and QSPI flash

### Boot source (p20)

Unless the OTP secure-boot bit is set, X0D06, X0D05, X0D04 are sampled shortly after reset with internal pull-downs on.

| X0D06 X0D05 X0D04 | Tile 0 boots from |
|---|---|
| 000 | QSPI flash (this design) |
| 001 | SPI flash |
| 010, 011 | SPI slave |
| 100 | link / channel |

**Fit no pull-ups on X0D04, X0D05, X0D06**, and make sure nothing else drives them at reset. Tile 1 boots over the internal channel.

### QSPI pins (p21), all bank L, pins hard-coded in boot ROM

| Signal | GPIO | Package pin | Port (tile 0) |
|---|---|---|---|
| CS_N | X0D01 | 2 | 1B |
| SCLK | X0D10 | 4 | 1C |
| IO0 | X0D04 | 127 | 4B0 |
| IO1 | X0D05 | 128 | 4B1 |
| IO2 | X0D06 | 1 | 4B2 |
| IO3 | X0D07 | 3 | 4B3 |

- **External pull-up on CS_N to VDDIOL** is required (p12, p22). No value given; 4.7 kohm **[design choice]**, matching p36.

### Flash requirements (p21-22, p96)

- Supports Quad I/O Read **0xEB**: 3 address bytes (zero), 1 dummy byte, SPI mode 0. Compare the dummy count with the flash datasheet.
- **Quad mode already enabled in the power-up state** (non-volatile quad-enable bit). It must not be left in QPI or another mode, or the next boot fails.
- Ready within **300 us** of power-up, otherwise hold RST_N until it is.
- Must be a part supported by the XMOS tools.
- The boot ROM reads the low nibble of each byte first.
- 3.3 V flash on 3.3 V bank L; 100 nF at its supply **[design choice]**.
- A blank flash (or one without quad enable set) is programmed over JTAG by running code on the chip (p28).

## 7. USB

PHY: high speed and full speed, device, host, OTG (p26).

| Pin | Signal | Wiring for a device |
|---|---|---|
| 60 | USB_DP | to connector D+, 90 ohm differential |
| 59 | USB_DM | to connector D- |
| 58 | USB_ID | leave open (p26) |

- The datasheet shows DP/DM going directly to the connector: **no series resistors or external pull-ups**. ESD protection and a ferrite may be needed for compliance (p26-27).
- VBUS needs 1 to 10 uF at the connector (2.2 uF typical) (p26-27).
- **Bus powered** (our case if there is no battery): no VBUS sensing needed (p26).
- **Self powered:** must sense VBUS on a GPIO (p26-27): 220 kohm from VBUS to the pin; 47 kohm from VBUS to GND; pin to GND 330 kohm (3.3 V bank) or 100 kohm (1.8 V bank).
- One tile only (p26). The XMOS `lib_xud` takes one logical core, plus one per endpoint direction (p27).

### Ports taken by the PHY on its tile (p26 figure, pins from p7-9)

1E, 1F, 1H, 1I, 1J, 1K, 8A, 8B.

On tile 0 that is: X0D12, X0D13, X0D23 (1.8 V pins), X0D24 (86), X0D25 (87), X0D34 (125), and the 8A/8B pin ranges X0D02-09 and X0D14-21, of which X0D04-07 (flash data), X0D09 (not bonded), X0D14 (8) and X0D16 (9) matter here.

On tile 1, 8B is X1D14-21, which is all of 4C and 4D. **So USB goes on tile 0.**

### Layout (p31-32)

| Parameter | USB value |
|---|---|
| Differential impedance | 90 ohm |
| Width / gap | 0.12 / 0.10 mm, for 0.10 mm dielectric height |
| Spacing to low-speed signals / clocks | 0.51 / 1.27 mm |
| D+/D- length mismatch | 1 mm max |

Recalculate width and gap for the real stack-up **[design choice]**.

- Route the pair first, coupled, on top, over an unbroken plane; prefer a layer change over crossing a split.
- Few vias, no stubs, 45 degree or arc corners.
- Keep away from clock sources, switching circuits and magnetics; keep high-speed signals away from other off-board connectors.
- Keep traces 20 x h inside the reference plane edge.

## 8. Unused MIPI

- Tie MIPI_VDD09 (27) and MIPI_VDD18 (24) to GND (p30).
- Pins 25, 26, 28, 29, 31, 32 are MIPI inputs (p9). Their treatment when unused is not stated; leave unconnected **[design choice, confirm]**.

## 9. Debug connector (xSYS2)

Needs a **1.8 V** adapter, XTAG4 or later (p92).

JTAG-only 2x5, 0.05 inch (1.27 mm) header (p93-94). Use this one.

| Pin | Signal | Pin | Signal |
|---|---|---|---|
| 1 | VDDIOB18 (reference, decoupled) | 2 | TMS |
| 3 | GND | 4 | TCK |
| 5 | GND | 6 | TDO |
| 7 | GND | 8 | TDI |
| 9 | GND | 10 | RST_N |

Tag-Connect TC2030 alternative (p93): 1 TCK, 2 GND, 3 TMS, 4 TDI, 5 VREF, 6 TDO (no reset line). Footprint: 6 pads and 3 alignment holes.

Full 2x10 header (p93-94) adds: 11 link VREF, 12/14 link inputs 1/0, 16/18 link outputs 0/1 (43 ohm in series at the chip), 13, 15, 17, 19 GND, 20 DEBUG_N. The appendix names X0D16-19 for link XL0, but the signal table (p8) puts XL0 on **X1D16-19**. Treat the appendix names as suspect. Those pins are 4C/4D here, so do not fit it.

## 10. Planned port use

- **Flash, tile 0:** 1B, 1C, 4B. Matches the boot ROM.
- **4-bit ports, tile 1** (all 3.3 V with R and T at 3.3 V):

| Port | GPIO (bits 0-3) | Package pins | Bank |
|---|---|---|---|
| 4C | X1D14, X1D15, X1D20, X1D21 | 63, 65, 71, 73 | R |
| 4D | X1D16, X1D17, X1D18, X1D19 | 66, 67, 69, 70 | R |
| 4E | X1D26, X1D27, X1D32, X1D33 | 110, 111, 117, 118 | T |
| 4F | X1D28, X1D29, X1D30, X1D31 | 112, 114, 115, 116 | T |

- **Overlap to confirm:** a narrower port overrides a wider one on shared pins (p14). 4B (flash data) shares pins with 8A (USB transmit data). The datasheet says other ports are unaffected by the PHY (p26), but does not say whether tile 0 may access flash on 4B while USB is running. Boot is not affected. Confirm with XMOS documentation or a dev board before relying on run-time flash access (firmware update, settings storage).
- X0D04-07 are flagged by the checklist as usable only as outputs with correct reset-time levels (p96): do not reuse them.
- 1D on tile 1 is the MCLK (X1D11).
- The RP2350 panel link must use 3.3 V bank pins that are not taken by USB.

## 11. Package and footprint

TQFP-128, exposed ground paddle, pin 1 top left, counting anticlockwise (p6, p40). Drawing values in mm (p40):

| Dimension | Min | Nom | Max |
|---|---|---|---|
| Height A | - | - | 1.20 |
| Standoff A1 | 0.05 | - | 0.15 |
| Body thickness A2 | 0.95 | 1.00 | 1.05 |
| Lead width b | 0.13 | 0.16 | 0.23 |
| Lead thickness c | 0.09 | 0.127 | 0.16 |
| Tip to tip D, E | | 16.00 BSC | |
| Body D1, E1 (mould protrusion up to 0.25 per side extra) | | 14.00 BSC | |
| Pitch e | | 0.40 BSC | |
| Foot length L | 0.45 | 0.58 | 0.75 |
| Lead length L1 | | 1.00 REF | |
| Exposed paddle D2, E2 (4 x 0.30 chamfer) | 4.40 | 4.70 | 5.00 |

- **Land pattern:** the datasheet gives none; it says to derive one by IPC-7351B (p32).
- **Thermal vias:** 16 in an evenly spaced 4 x 4 grid under the paddle, into the ground plane (p33).
- Moisture level 3: 168 h floor life; reflow per J-STD-020 (p33).

### KiCad `Package_QFP:TQFP-128_14x14mm_P0.4mm`

It has 128 pads of 1.475 x 0.25 mm, centres at +/-7.6625 mm (outer span 16.80, inner 13.85), pin 1 top left, and **no centre pad**.

Required change (make a project copy of the footprint):

- **Add pad 129, GND**, at the centre. 4.7 x 4.7 mm copper and mask **[design choice: nominal paddle size]**.
- Add the 4 x 4 thermal vias. 0.3 mm drill at about 1.1 mm spacing **[design choice]**; tent or fill per the assembler.
- Split the paste aperture into windows, about 50-70 % cover **[design choice]**.
- Rename it to show the exposed pad, and set the symbol's pin 129.

Signal pads can stay: against the drawing they give about 0.4 mm toe and 0.5 mm heel at nominal (our arithmetic), and the pitch matches. The 0.15 mm gap between pads needs a fab that can hold a mask sliver there, or a gang mask opening.

Order code: XU316-1024-TQ128-C24 (commercial, 0 to 70 C) or -I24 (industrial) (p41).

## 12. Schematic checklist (p95-96 and sections above)

Filled in for `hardware/main`, 26 December 2026. **Everything here is checked on the drawings, nothing on a built board.**
[x] is done, [~] is done with the limit that is named, [ ] is not done. The names in brackets are tests in `tools/tests`:
"power" is `test_main_power.py`, "io" is `test_main_io.py`, "board" is `test_main_board.py`.

- [x] 0.9 V regulator covers the core current (830 mA budget maximum). U103 gives 2 A, the rail needs 938 mA at most, 94 mA of them for R152 (`power-budget.md`).
- [x] All VDD, VDDIO, ground pins and the paddle are connected (power: `test_xu316_supply_pins`; board: `test_everything_is_connected`).
- [x] PLL_AVDD filtered (ferrite + 1 uF). FB200, 600 ohm and 0.38 ohm DC, and C243, 1 uF (power: `test_pll_supply_filter`).
- [x] 100 nF x 12 or more on VDD (one per pin preferred); 100 nF per VDDIO pin. One per pin: 15 on VDD, C200 to C224 in all (power: `test_one_100n_per_supply_pin_and_bulk_on_every_rail`).
- [~] 10 uF or more bulk on VDD and on each VDDIO supply. C240 22 uF on +0V9, C242 22 uF on +1V8, C241 10 uF on +3V3. The three 3.3 V banks are one supply and share C241.
- [x] LV_x_N: grounded only for 1.8 V banks; open for 3.3 V banks. Pins 40, 43 and 52 are open (power: `test_xu316_pins_that_must_stay_open`).
- [x] 3.3 V banks: sequencing met, and/or RST_N held low until all IO rails are good. Start: +3V3, +1V8, +0V9, then RST_N by U106 (power: `test_rails_come_up_in_order`, `test_supervisor_watches_every_rail`). Switch-off: R152 empties +0V9 before +1V8 falls, 7 us or more to spare in the worst case, **calculated**, not measured (`power-budget.md`; power: `test_0v9_is_gone_before_1v8_at_switch_off`).
- [x] RST_N driven only open-drain or 1.8 V. U106 is open drain, R166 pulls up to +1V8 (power: `test_reset_is_driven_only_open_drain`).
- [x] No 3.3 V signal on any VDDIOB18 pin (power: `test_no_3v3_part_touches_a_1v8_pin`; `test_portmap.py`: `test_only_3v3_banks`). The six 1.8 V GPIOs are open.
- [x] 24 MHz crystal with 1 Mohm, 680 ohm, 2 x 22 pF. Y200, R200, R201, C250, C251; Y200 is for 12 pF, 30 ohm (power: `test_crystal`). It is not one of the four parts listed in section 5.
- [~] Flash on X0D01, X0D04-07, X0D10; CS_N pull-up; supported part with quad enable. U2, R210 4.7k; the "IQ" type has quad mode fixed on (power: `test_flash`). **That XMOS supports W25Q128JV was seen only as a search result.**
- [x] X0D04-06 have no pull-ups; X0D04-07 not reused (power: `test_flash`; `test_portmap.py`: `test_no_pin_or_signal_used_twice`).
- [x] No multi-bit port mixes inputs and outputs (`test_portmap.py`: `test_one_direction_per_port`).
- [x] USB_VDD33 and USB_VDD18 powered and decoupled; ID open; VBUS capacitor. C212, C213; pin 58 open; C100 4.7 uF and C101 (power: `test_xu316_supply_pins`, `test_input_capacitance_and_inrush`).
- [x] VBUS sense fitted if self powered. Not needed: USB is the only supply.
- [x] MIPI supplies grounded. Pins 24 and 27 (power: `test_xu316_supply_pins`). The six MIPI signal pins are open, which the datasheet does not comment on.
- [x] xSYS2 header (1.27 mm) present, or another way to program flash/OTP. J200, 2 x 5, 1.8 V (power: `test_jtag_header`). It has never been tried with an adapter.
- [x] NC pin 55 open (power: `test_xu316_pins_that_must_stay_open`).

Not on XMOS's list and not settled: whether tile 0 can use the flash while USB runs (section 10).

## 13. Layout checklist (p32-33, p97 and sections above)

- [x] Four layers: signal, ground, power, signal (p31). In1 is ground without tracks, In2 supplies without tracks (board: `test_ground_layer_is_whole`, `test_power_layer_has_no_signals`).
- [x] Paddle stitched to ground with multiple vias (4 x 4). 16 of 0.3 mm (`test_portmap.py`: `test_sixteen_thermal_vias_in_an_even_grid`; board: `test_exposed_pads_have_ground_vias`).
- [~] No or very few non-ground vias under and close around the chip. 15 under the body, all of 0.2 mm, beside 27 ground vias; the test allows 24 (board: `test_few_other_vias_under_the_processor`).
- [x] Every decoupling capacitor close to a supply pin, spread around the package. Each of the 25 supply pins has its own 100 nF within 3 mm, pad to pad (board: `test_xu316_has_100nf_at_every_supply_pin`). Bulk: C242 6 mm, C240 6 mm, C241 8 mm from the nearest pin of their rail.
- [~] Short direct ground return from each capacitor to the paddle. Each capacitor has a ground via within 0.9 mm of its ground pad; the way to the paddle is the whole ground layer, not a track.
- [x] PLL ferrite and especially its capacitor next to pin 41. C243 1.8 mm, FB200 5.3 mm from the pin.
- [~] USB pair and fast clocks routed first, on top, over continuous planes. The USB pair is: top only, no via. **The clocks are not:** PSRAM_SCLK, SD_CLK, MCLK_OUT and AUDIO_MCLK also use the back, over the supply layer. None crosses a border between two supply areas there (board: `test_fast_tracks_do_not_cross_a_split`).
- [~] USB: 90 ohm, matched within 1 mm, 0.51 mm from slow and 1.27 mm from fast signals. 89 ohm **calculated**, for the stack-up in `hardware/main/README.md`; 39.7 mm each; distances kept (board: `test_usb_pair`, `test_usb_pair_keeps_its_distance`). To be ordered with that stack-up; not measured.
- [~] Clocks and pairs away from off-board connectors; minimal vias; no stubs. No clock comes nearer than 11 mm to a connector contact. **Vias are not minimal:** PSRAM_SCLK has 5, AUDIO_MCLK 4, MCLK_OUT 3, SD_CLK 2. PSRAM_SCLK branches to four chips, AUDIO_MCLK to two.

## Unclear or missing

1. **T(POR)** is used in the sequencing figure (p31) but no value is given.
2. **Brown-out:** behaviour when a rail dips during operation is not specified.
3. **RST_N rise time** needed for USB timing: not quantified (p95).
4. **USB plus flash on tile 0:** 8A / 4B pin overlap at run time (section 10).
5. **Port speed:** no per-width maximum and no IO timing data, so 50 MHz microSD and PSRAM timing cannot be verified from this datasheet.
6. **24.576 MHz:** no register values or jitter figure. The appendix register descriptions were not reviewed.
7. **USB_VDD18 / USB_VDD33 capacitor values** and their absolute maxima: not stated.
8. **Unused MIPI signal pins:** treatment not stated.
9. **VDDIOB18 and VDDIO typical currents:** not stated.
10. **OTP_VCC** appears in the absolute maximum table (p34) but this package has no such pin.
11. **Land pattern** and paste design: not given.
12. **CS_N pull-up value:** not given.
13. **Debug appendix** link pin names (X0D16-19) disagree with the signal table (X1D16-19).
14. **USB-C parts** (CC resistors, connector, ESD array): outside this datasheet.
15. Checklist text says PLL_AVDD filter "for example RC" (p95); section 14 recommends ferrite + capacitor (p29). The ferrite is used here.
