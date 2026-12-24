# Panel board

The schematic is generated. Edit the scripts, not the KiCad files:

    python hardware/lib/gen_footprints.py      # force pads and OLED module
    python hardware/panel/gen_schematic.py     # panel.kicad_sch
    python -m unittest tools.tests.test_panel_netlist

The test exports the netlist with `kicad-cli`, checks it and runs ERC. ERC reports
0 violations and nothing is excluded.

## Measure before ordering: OLED module

2.42 inch OLED modules differ between sellers. **Measure yours before ordering boards.**
The footprint follows the LCD wiki / QDtech MSP242X (MSP242W is the white one):
<https://www.lcdwiki.com/2.42inch_SPI_OLED_Module_SKU:MSP242X>, size drawing V1.0, 2023-07-22,
unmarked tolerance 0.3 mm.

| Dimension | mm |
|---|---|
| Circuit board | 72.0 x 43.0 |
| Mounting hole centres | 68.0 x 39.0, 2.0 from each edge |
| Header | 7 pins, 2.54 pitch, 2.5 from the left edge, centred top to bottom |
| Pin order, bottom to top | GND, VCC, SCL, SDA, RES, DC, CS |
| Lit area | 55.01 x 27.49, 8.5 from the right edge, 5.07 from the top edge |
| Total depth including header pins | 12.39 |

- The lit area's centre is 2.7 mm above the module's centre. The case window must follow
  the lit area, not the module.
- The drawing marks the holes with both 3.0 and 2.5 mm, and other sellers quote 2.8. Our board
  has 2.7 mm holes, for M2.5 screws.
- Universal-Solder lists a similar module at 72 x 43.5 mm with the same 68 x 39 mm holes.
  Waveshare's is 61.5 x 39.5 mm with another pin order and **does not fit**.
- The module must be set to 4-wire SPI, the usual default (R5 fitted on the MSP242X).

## Numbering

- `SW1`-`SW24` are the right-hand block, row by row from the top left. `SW25`-`SW32` are the FX
  row, left to right. `SWn` is on matrix row (n-1) / 8 and column (n-1) mod 8.
- `LED1`-`LED17` sit under `PAD1`-`PAD17`; `LED18`-`LED49` belong to `SW1`-`SW32`.
- `PAD1`-`PAD16` are multiplexer channels 0-15. `PAD17` is the sub pad.
- `RV1`-`RV3` are K1-K3, `RV4` is volume. `D33` is the status LED.
- The hidden fields `Decouples` and `Near` tell the layout which pin a part belongs to.

## Design notes

- The RP2350B circuit follows Raspberry Pi's *Hardware design with RP2350*. `VREG_VIN` and
  `VREG_AVDD` have a 100 nF capacitor in addition to the guide's 4.7 uF. Place the 4.7 uF parts
  exactly as in the guide and the 100 nF ones after them. `USB_OTP_VDD` and `QSPI_IOVDD` share
  one 100 nF, as in the guide.
- `L1` has a polarity dot. Its direction matters: copy the guide's layout.
- `+3V3A` is `+3V3` through 10 ohm and 10 uF. It feeds the ADC, pads, multiplexer and knobs
  together, so its drop of up to about 0.1 V cancels in their readings. It does not cancel for the
  USB-C CC readings, which can be about 3 % off.
- The button columns have 10k pull-ups. A pressed button reads one diode drop, at most about
  0.7 V, against the 0.8 V limit for a low input.
- The QFN footprint is the one without vias: KiCad's version with vias uses 0.2 mm drills, below
  our 0.3 mm minimum. The layout must add ground vias under the chip.
- The main board must drive `PANEL_RUN` and `PANEL_BOOT` as open-drain outputs: both are pulled
  up to the panel's own 3.3 V.
- The panel has about 250 uF on +5V. The main board's power switch must limit the inrush current,
  because USB allows only 10 uF directly on the bus.

## Parts

Every fitted part has `MPN` and `Manufacturer` fields. Each number was found on a distributor's or
the maker's page in December 2026, but the makers' datasheets were mostly not opened.
Check these points before ordering:

| Part | Open point |
|---|---|
| `SK6812mini-012` (LED1-17) | Opsco numbers the pins 1 DIN, 2 VDD, 3 DOUT, 4 GND; KiCad's symbol and footprint use 1 DOUT, 2 VSS, 3 DIN, 4 VDD, as in an older datasheet. Going by LCSC's footprint, each function is on the **same physical pad**, so it fits. The pads differ in size and the corner mark may be at another pin: orient by function, not by "pin 1". |
| `SC1510-A4` (RP2350B) | DigiKey lists this as RP2350B. TME lists `SC1512-A4` under that name, but DigiKey and The Pi Hut say SC1512 is the RP2354B. |
| `W25Q32JVSSIQ` | One source lists tubes as end of life. Any 4 MB SOIC-8 208 mil quad flash that supports command 03h will do. |
| `EC11E15244G1` | Sources disagree on whether it is still made. LCSC had stock. |
| `SN74AHCT1G125DBVR` | Pin order taken from KiCad's symbol, not checked in TI's datasheet. |
| `1N4148W-7-F` | Cathode on pad 1 is KiCad's convention; match the band to the board marking. |
| `AOTA-B201610S3R3-101-T` | No Abracon land pattern found; uses Würth's for the same 2.0 x 1.6 x 1.0 mm body. |
| `GRM188R71H103KA01D` | X7R read from the part number only. |

Checked against LCSC's pin and pad data: WS2812B-2020 (1 DOUT, 2 GND, 3 DIN, 4 VDD), RK09D1130C3W,
EC11E15244G1 and ABM8-272-T3. The TLV1117LV33 is rated 1 A; TI's table gives 285 mV dropout
at 500 mA, and pins GND, OUT, IN.
