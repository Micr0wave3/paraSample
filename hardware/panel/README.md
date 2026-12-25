# Panel board

Schematic and board are generated. Edit the scripts, not the KiCad files. `KPY` is the Python that
comes with KiCad 10.

    python hardware/lib/gen_footprints.py      # force pads, screen module, core regulator
    python hardware/panel/gen_schematic.py     # panel.kicad_sch
    KPY hardware/panel/gen_board.py            # panel.kicad_pcb
    KPY tools/export_mech.py board hardware/panel/panel.kicad_pcb hardware/panel/mechanical.json
    python -m unittest tools.tests.test_panel_netlist tools.tests.test_panel_board

`python tools/export_fab.py hardware/panel` writes the fabrication files to `fab/`; what to order
and how is in `fab/README.md`.

The tests run ERC and DRC (with the check against the schematic). Both report 0 violations and
nothing is excluded. `renders/` shows the finished board; KiCad's library has no 3D model for the chip,
the LEDs, the pots, the encoder and a few others, so those are missing in the pictures.

## Board

172 x 200 mm, 1.6 mm, four layers. Smallest track and gap 0.15 mm, smallest via 0.6 mm with a 0.3 mm
hole, through vias only, gold finish (ENIG) for the bare electrodes.

| Layer | Copper | Use |
|---|---|---|
| F.Cu | 35 um | electrodes, signals, ground pour |
| 0.21 mm prepreg | | |
| In1.Cu | 15 um | ground, whole; no tracks |
| 1.06 mm core | | |
| In2.Cu | 15 um | areas: +3V3 behind the screen and chip, +5V_LED under pads and buttons, +5V at `J1` and in a strip to the screen, +1V1 into the chip, ground under the crystal, the chip's pad and two pad lines; no tracks |
| 0.21 mm prepreg | | |
| B.Cu | 35 um | signals, ground pour, parts |

These thicknesses are typical for a low-cost 1.6 mm stack. Nothing on the board depends on them, so any
maker's standard 4-layer stack will do. Two layers were tried first and did not route.

**Where the tracks come from.** `gen_board.py` lays supplies, the chip's surroundings, the crystal, the
LED chain in the pads and most of the pad lines by script. All other tracks are data, in `routes.json`.
They were laid by our own router (`router.c`, `router.py`), in several runs with small changes to the
scripts in between, so a fresh run gives another, equally valid result and not this one.
`gen_board.py` needs only `routes.json` and rebuilds the committed board exactly; a test checks that.
After moving a part, delete the rows of `routes.json` that no longer fit and let the router close the
gaps:

    gcc -O3 -o router hardware/panel/router.c -lm
    KPY hardware/panel/router.py path/to/router          # only what is open
    KPY hardware/panel/router.py path/to/router fresh    # everything

The router knows our rules but only KiCad's DRC decides.

**The ground plane and the pads.** The plane is 0.21 mm below the electrodes and pad lines. Calculated,
not measured: one electrode has about 25 to 45 pF to it, and the longest line (176 mm) 18 pF, so at most
about 65 pF. Against the 10k resistor that is 0.7 us. It shifts no reading, because the pads are read as
a DC voltage. After switching the multiplexer, wait 10 us before converting. In return the plane keeps
the LED data and the other signals on the back away from the pad lines.

**What lies under the signals.** Signals on the front run above ground. Signals on the back, the flash
lines included, run above the supplies on In2, not above ground: mostly +3V3, some +5V_LED. Their
return current goes through the ground pour beside them and the 100 nF capacitors. The flash lines are
at most 21 mm long. If the flash is ever unreliable, lower its clock first.

**The encoder and the pads.** `ENC_A`, `ENC_B` and `ENC_SW` run 0.15 mm beside `PAD17_SENSE` and
`PAD_MUX` for a few millimetres. Turning or pressing the knob can disturb a reading for 1 to 2 us, by
about 10 mV (estimated). Take the median of several readings.

**Firmware rule for the pads.** Do not switch `MUX_S0`-`MUX_S3`, `ROW0`-`ROW3` or read a new row while
the ADC converts a pad: set the multiplexer, wait 10 us, convert, then scan the next button row. These
lines cross the pad lines at some places closer than 0.5 mm, though never beside each other for more
than 2 mm. LED data, the screen's SCK, MOSI and backlight, and the core regulator stay 0.5 mm away and
may run at any time.

**Holes.** Both outer layers are empty within 3.5 mm of the centre of all eight holes, because an M3
button head is 5.7 mm wide, a brass insert 4.6 mm, and solder mask is no insulation. Inner layers are
only cut by the hole itself.

**Status LED.** `D33` is on the front at x = 143.6, y = 77.4, under a 1.5 mm light hole in the
case between REC and RSMP. It is bright only seen from nearly above.

**Design rule exception.** `panel.kicad_dru` allows the courtyards of buttons and LEDs to meet, which in
effect switches that check off between them. The case's light guide needs the LED 4.6 mm behind the
switch, where the courtyards overlap by 0.05 mm. A test checks instead that the bodies stay at least
0.4 mm apart; they are 0.6 mm apart.

Some references are not printed, because there is no room beside the part. The board file has them all.

## Measure before ordering: screen module

`J2` is LCD wiki's **MSP3222** (made by QDtech): 3.2 inch IPS, 320 x 240, ILI9341V, no touch.
<http://www.lcdwiki.com/3.2inch_IPS_SPI_Module_ILI9341>. The footprint follows size drawing V1.0,
2023-05-25, unmarked tolerance 0.2 mm. **Measure yours before ordering boards.** The touch version
MSP3223 is wider (55.24 mm) and thicker; nothing here is designed for it.

The module lies on its side with the header at the **right**, next to the knobs and away from the
board edge. Positions are from the module's centre, x to the right and y down:

| Dimension | mm |
|---|---|
| Circuit board | 90.5 x 55.04 |
| Header | 14 pins, 2.54 pitch, x = 43.25 (2.0 from the edge), pin 1 at y = +16.51 (bottom), pin 14 at the top |
| Mounting holes | 3.2 diameter at x = +-42.25, y = +-24.52 (3.0 from the edges) |
| Lit area | 64.8 x 48.6, centred at x = -2.96, y = 0 |
| Height above the panel board | 7.04: 2.54 header plastic, 1.6 board, 2.9 screen with adhesive |
| Header pins | 8.38 long from the module's board, so about 4.2 stick out behind the panel board. **Trim them to 2.0 after soldering:** untrimmed they reach the jacks on the main board |

- With the module centred at 48.5, 31.5 the lit area is x 13.14 to 77.94, y 7.20 to 55.80. The case
  window must follow the lit area, not the module.
- Parts on the module's back are up to 2.2 mm high, 0.3 mm above our board. Put nothing on the front
  under the module, and use 2.5 mm spacers at its holes.
- The drawing does not state the header's hole size, whether the mounting holes are connected to
  ground, or how flat the header sits. Check these on the real module, and that the pin labels on its
  back match: VCC, GND, LCD_CS, LCD_RST, LCD_RS, SDI(MOSI), SCK, LED, SDO(MISO), CTP_SCL, CTP_RST,
  CTP_SDA, CTP_INT, SD_CS.

What the module's schematic (2023-05-24) shows, and what we do about it:

- **Supply:** 5 V on VCC, always. An XC6206 on the module makes its 3.3 V. There is no jumper or
  other setting for a 3.3 V supply.
- **Inputs:** CS, reset, RS, MOSI, SCK and SD_CS go into a 74LVC245 that runs from the module's 3.3 V.
  It needs 2.0 V for a high level, so the RP2350 drives it directly.
- **Backlight:** LED drives a BSS138 with 10k up to 3.3 V, so it is **on** when left open. `R62`
  (1k to ground) holds it at 0.3 V, below the lowest threshold in the makers' sheets (0.5 V), until
  GPIO28 drives it high. High is full brightness; PWM dims it. The RP2350's internal pull-down is far
  too weak for this, so do not leave `R62` out. The maker's FAQ describes an open LED pin
  differently, as unstable and possibly very dark; `R62` covers both cases.
- **Reset:** `R63` holds it low until GPIO6 is driven high.
- **Card slot:** unused. `R64` holds SD_CS high, as does 10k on the module.
- **No 5 V reaches the RP2350.** The only signal pins that carry 5 V are CTP_SCL and CTP_SDA (10k
  pull-ups on the module). They, CTP_RST, CTP_INT and SDO are not connected.

## Measure before ordering: pad sheet

Each pad is a divider: the Velostat between the electrodes, against 10k to ground. This assumes
that the unpressed sheet is well above 10k and falls well below it when pressed. That has not been
measured. **Try one pad with the real sheet and cap before ordering boards**, and change R12-R28 if
the resting reading is too high or the pressed range too small.

## Numbering

- `SW1`-`SW24` are the right-hand block, row by row from the top left. `SW25`-`SW32` are the FX
  row, left to right. `SWn` is on matrix row (n-1) / 8 and column (n-1) mod 8.
- `LED1`-`LED17` sit under `PAD1`-`PAD17`; `LED18`-`LED49` belong to `SW1`-`SW32`.
- `PAD1`-`PAD16` are multiplexer channels 0-15. `PAD17` is the sub pad.
- `RV1`-`RV3` are K1-K3, `RV4` is volume. `D33` is the status LED.
- The hidden fields `Decouples` and `Near` tell the layout which pin a part belongs to.

## Design notes

- The RP2350B circuit follows Raspberry Pi's *Hardware design with RP2350*. `VREG_VIN` and
  `VREG_AVDD` have a 100 nF capacitor in addition to the guide's 4.7 uF. `USB_OTP_VDD` and `QSPI_IOVDD` share
  one 100 nF, as in the guide.
- `L1` has a polarity dot, and the regulator needs it the right way round. **The dot goes to pad 1,
  on `+1V1`**; pad 2 is `VREG_LX`. This is how figures 3 and 4 of the guide show it. Pad 1 has a dot
  beside it on the silkscreen.
- The core regulator is laid out as in figure 4 of the guide and section 6.3.8.1 of the datasheet,
  seen from the back, where the parts are: chip, `C22`, `C23`, `L1`, with `VREG_LX` between the
  capacitors' pads. Do not mirror or turn it: the output loop runs anticlockwise, and the other way
  round equals an inductor fitted the wrong way. `C22` and `C23` are normal 0402 parts on Raspberry
  Pi's lands, 0.57 mm apart, because KiCad's leave no room for the track. In2 is cut out under `L1`
  and `VREG_LX`. The filter `C24` has its own ground via.
- `+3V3A` is `+3V3` through 10 ohm and 10 uF. It feeds the ADC, pads, multiplexer and knobs
  together, so its drop of up to about 0.1 V cancels in their readings. It does not cancel for the
  USB-C CC readings, which can be about 3 % off.
- `R41`-`R58` (1k) stand between the bare pad electrodes and the chips, against static discharge:
  one per multiplexer input, one for the sub pad and one behind the multiplexer. Place them at the
  chip pin named in `Near`.
- `R59` (330 ohm, UART from the main board) and `R60`, `R61` (100 ohm, SWD) limit the current that a
  live main board or debug probe can push into an unpowered panel.
- The force pads carry rule areas on F.Cu: no vias and no pours in the mask opening, and tracks
  only onto the two outer buses, from outside. Reach the LED in the centre from the back, through
  vias inside the clear 7 mm square.
- The button columns have 10k pull-ups. A pressed button reads one diode drop, at most about
  0.7 V, against the 0.8 V limit for a low input.
- The QFN footprint is the one without vias: KiCad's version with vias uses 0.2 mm drills, below
  our 0.3 mm minimum. The layout must add ground vias under the chip.
- The main board must drive `PANEL_RUN` and `PANEL_BOOT` as open-drain outputs: both are pulled
  up to the panel's own 3.3 V.
- `C93` is a second 4.7 uF on +1V1, at pin 32 on the bottom edge of the chip. RP2350 datasheet
  section 6.3.8.1 recommends it (pin 23 of the QFN-60) and says to keep it away from `L1`.
- The panel has about 275 uF to charge at power-up: 230 uF on +5V (`C1`, `C2` 100 uF each; `C3`,
  `C29`, `C94` 10 uF each; `C4`, `C30`) and 45 uF behind `D34` on +5V_LED (four 10 uF, fifty 100 nF).
  The main board's power switch must limit the inrush current, because USB allows only 10 uF directly
  on the bus.
- The footprint of the screen keeps copper, tracks and vias on both sides, and parts on the back,
  3.5 mm away from the centre of each of its four holes: room for an M3 washer, screw head or spacer.

## LED supply

`D34` (SS26, a 2 A 60 V Schottky diode) feeds the 49 LEDs, their capacitors and `U5` from +5V. This net
is +5V_LED, with test point `TP13`. `U5` shares it, so its output never exceeds the LEDs' supply. The
screen and `U4` stay on +5V. `D34` is on the back beside `J1`. It is up to 2.44 mm high, so it may not go
at y below 24, where the case leaves 2.2 mm above the rear jacks.

Limits, from the makers' sheets for these exact parts:

| | Supply | High level at DIN | Idle current |
|---|---|---|---|
| WS2812B-2020 (32) | 3.7 to 5.3 V, absolute maximum | 0.65 x supply | below 0.6 mA |
| SK6812MINI-012 (17) | 3.7 to 5.5 V | 0.7 x supply | 0.6 mA typical |

So the LEDs idle at 10 to 29 mA together, depending on what the 32 small ones really draw. Forward
voltage read from the typical curves in Vishay's sheet 88748 (-40, 25 and 150 C; 0 and 50 C are
interpolated, reading error about 5 mV; Vishay gives no limits at these currents):

| LED voltage | 0 C | 25 C | 50 C, inside the case | Limit |
|---|---|---|---|---|
| +5V at 5.55 V, LEDs idle, 29 mA | 5.18 | 5.21 | 5.25 | 5.3 |
| +5V at 5.55 V, LEDs idle, 10 mA | 5.20 | 5.24 | 5.28 | 5.3 |
| +5V at 4.07 V, LEDs at 0.4 A | **3.62** | **3.65** | **3.68** | 3.7 |

At the main board's highest cut-off voltage the LEDs stay below their absolute maximum, by 0.02 V in
the worst case. On the weakest USB supply, with everything at full load, they get up to 0.08 V less
than their minimum and may show wrong colours. That is accepted: no diode meets both ends, and SS24,
with less drop, would leave the LEDs up to 0.06 V above their maximum. Do not fit it instead.

**Firmware requirement: hold all LEDs together to 40 mA while the USB source gives only 500 mA.** The
firmware knows the source from the CC lines (`CC1_SENSE`, `CC2_SENSE`). The panel cannot measure +5V,
as all eight analogue inputs are in use, and a weak supply is not reported over the link. So on a
stronger source with a long cable, cold and at full brightness, the LEDs may sit up to 0.08 V below
their minimum and shift in colour. Lowering the brightness cures it.

`U5` is an SN74LV1T125 (TI's sheet SCLS745D, DBV package). Over 3.6 to 5.3 V on +5V_LED:

- **Supply:** specified from 1.6 to 5.5 V, absolute maximum 7 V.
- **Input:** it needs at most 1.48 V at 3.6 V, 2.03 V at 4.5 to 5.0 V and 2.11 V at 5.5 V; the RP2350
  gives about 3.3 V.
- **Output:** within 0.1 V of its supply at light load, so 3.5 V at 3.6 V, where the first LED needs
  2.5 V, and 5.2 V at 5.3 V, where it needs 3.7 V.
- **Pins:** the same as the 74AHCT1G125, whose KiCad symbol it uses, with the output enabled by a low
  level on pin 1. Do not fit the AHCT part: TI specifies it only from 4.5 V.

## Current

| +5V load | Typical, A | Maximum, A | From |
|---|---|---|---|
| 49 LEDs and `U5`, through `D34` | 0.15 | 0.40 | typical is a guess; maximum is the firmware's limit |
| Screen | 0.10 | 0.15 | LCD wiki: 95 mA backlight, 0.5 W in the specification, 0.72 W on the web page |
| 3.3 V regulator | 0.03 | 0.17 | below |
| **Total** | **0.28** | **0.72** | leaves about 0.8 A of a 1.5 A USB source for the main board |

Without the limit, 49 LEDs at full white draw well over 1.5 A, so the copper must carry that.
`D34` is rated for 2 A. At 0.4 A it turns 0.17 W into heat, about 13 degrees of warming.

`U4` no longer feeds the screen. Its load is the RP2350 (about 16 mA typical in the datasheet's
examples; at most 113 mA for the core regulator's full 200 mA at 59 % efficiency), the flash (allow
25 mA) and about 25 mA for pads, knobs, pull-ups and outputs. At 5.25 V and 0.17 A it turns 0.33 W
into heat: about 21 degrees of warming at TI's 62.9 C/W, and about 3 degrees in normal use. Its 1 A
rating is far more than needed. TI recommends at most 5.5 V at its input, with an absolute maximum of
6 V, so the main board's highest cut-off of 5.55 V is slightly outside the first and safe for the second.

## Parts

Every fitted part has `MPN` and `Manufacturer` fields. Each number was found on a distributor's or
the maker's page in December 2026, but the makers' datasheets were mostly not opened.
Check these points before ordering:

| Part | Open point |
|---|---|
| `SK6812mini-012` (LED1-17) | Checked in Opsco's sheet for this part (B/0, 2024-04-23). It numbers the pins 1 DIN, 2 VDD, 3 DOUT, 4 GND, KiCad 1 DOUT, 2 VSS, 3 DIN, 4 VDD, but every function is on the same corner. On the board the cut corner is at pad 3 (DIN), where the part's corner mark goes. |
| `WS2812B-2020` (LED18-49) | Worldsemi's drawing (WS2812B-2020 datasheet, pages 1-2, revision table V1.0 of 2018-07-25) shows **no marked corner**: a black stripe underneath, under the DO and GND pins, and the control chip visible from above at the DI-GND edge. The cut corner in the board's print is KiCad's pin 1 sign: the board's cut corner is at pad 1 (DOUT). The stripe goes on that side. The `-V6` variant is drawn the same way; it is a different part, not checked otherwise. |
| `SC1510-A4` (RP2350B) | DigiKey lists this as RP2350B. TME lists `SC1512-A4` under that name, but DigiKey and The Pi Hut say SC1512 is the RP2354B. |
| `W25Q32JVSSIQ` | One source lists tubes as end of life. Any 4 MB SOIC-8 208 mil quad flash that supports command 03h will do. |
| `EC11E15244G1` | Sources disagree on whether it is still made. LCSC had stock. |
| `SN74LV1T125DBVR` (U5) | Datasheet read. LCSC (C473338) and DigiKey list stock. |
| `SS26-E3/52T` (D34) | Datasheet read. The band is the cathode, **pad 1**, on +5V_LED. LCSC (C222436), DigiKey and others list stock. |
| `1N4148W-7-F` | Cathode on pad 1 is KiCad's convention; match the band to the board marking. |
| `AOTA-B201610S3R3-101-T` | Abracon's datasheet (page 4) recommends lands of 1.0 x 1.6 mm with a 1.0 mm gap. Ours are 0.8 x 1.8 mm with a 0.8 mm gap, as KiCad has for Würth's PMCI-201610 with the same body; Raspberry Pi's own layout uses smaller ones still. The part's terminals are 0.6 mm wide and sit fully on ours. |
| `MSP3222` | See the screen section above. |
| `RK09D1130C1B` (RV1-4) | No centre detent. `RK09D1130C3W` is the same pot with a detent and fits the same footprint. Alps' pages give both the same shaft and 10k linear track, and show the same drawings for body and pins. |
| `GRM188R71H103KA01D` | X7R read from the part number only. |

Checked against LCSC's pin and pad data: WS2812B-2020 (1 DOUT, 2 GND, 3 DIN, 4 VDD), the RK09D1130C3W
version of the pots, EC11E15244G1 and ABM8-272-T3. The TLV1117LV33 is rated 1 A; TI's table gives 285 mV dropout
at 500 mA, and pins GND, OUT, IN.
