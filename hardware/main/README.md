# Main board sources

| File | Content | Written by |
|---|---|---|
| `xu316_pins.csv` | XU316 pin table | hand, from the datasheet |
| `portmap.json` | signal on each XU316 port bit; direction seen from the XU316 | `gen_portmap.py` |
| `../lib/parasample_main.kicad_sym` | XU316, TLV320AIC3204 and power part symbols | `gen_symbols.py` |
| `../lib/parasample_main.pretty/` | XU316 footprint | `gen_footprint.py` |
| `main.kicad_sch`, `sym-lib-table`, `fp-lib-table` | schematic | `gen_schematic.py`, from `blocks/` |

Edit the generators, not their output; `tools/tests/test_portmap.py` and
`test_main_power.py` fail if a file is stale. `docs/power-budget.md` explains the power values.

| Block | References | Content |
|---|---|---|
| `blocks/power.py` | 100-199, J2, SW1 | USB-C, power switch, rails, reset |
| `blocks/core.py` | 200-299, U1, U2 | XU316, crystal, flash, JTAG |

## Sources

**TLV320AIC3204** symbol and package: Texas Instruments datasheet SLOS602E
(September 2008, revised September 2019),
<https://www.ti.com/lit/ds/symlink/tlv320aic3204.pdf>.

- Pin numbers, names and types: section 6, Pin Functions (pages 5-7).
- Package RHB0032E (drawing 4223442/B): VQFN-32, 5 x 5 mm, exposed pad 3.45 +/- 0.1 mm,
  to be connected to ground. It is pin 33 of the symbol.
- Footprint: KiCad's `Package_DFN_QFN:Texas_RHB0032E_VQFN-32-1EP_5x5mm_P0.5mm_EP3.45x3.45mm_ThermalVias`.

**XU316** symbol and footprint: `xu316_pins.csv` and `docs/xu316-hardware-notes.md`.

## Parts of the power and core blocks

Pins, limits and ratings were read from these datasheets. No part except the XU316 has a pad
hidden underneath. Stock was seen in December 2026 and changes daily.

| Ref | Part | Datasheet, revision | Height (mm) | Stock seen |
|---|---|---|---|---|
| U100 | TI TPS25921ADR, input switch | SLVSCE1C, Nov 2015 | 1.75 | DigiKey, over 4,000 |
| U101 | TI TPS3808G01DBVR, +5V monitor | SBVS050N, Aug 2026 | - | Mouser, over 11,000 |
| U102, U103 | TI TPS62A02APDDCR, converter | SLUSEG9E, June 2024 | 1.1 | Mouser, 2,997 |
| U104 | onsemi NCP164ASN180T1G, 1.8 V LDO | NCP164/D Rev 2, Feb 2025 | 1.0 | DigiKey |
| U105 | onsemi NCP164ASN330T1G, 3.3 V LDO | same | 1.0 | DigiKey |
| U106 | TI TPS386596L33DGKR, reset supervisor | SLVSA75A, Aug 2015 | 1.1 | Mouser, 4,400 |
| U107 | ST USBLC6-2SC6, USB data protection | DS4260 Rev 7, Dec 2021 | 1.45 | TME, 143,000 |
| D100 | Littelfuse SMAJ12A, VBUS clamp | Bourns SMAJ series sheet, see note 1 | - | DigiKey, 196,000 |
| D101 | onsemi SM24T1G, CC clamp | SM05T1/D Rev 12, Sept 2026 | - | Farnell, 39,960 |
| D102 | onsemi MBR0520LT1G | MBR0520LT1/D Rev 7, Oct 2024 | - | Future, 210,000 |
| D103 | onsemi BAT54LT1G | Rev 18, Nov 2024 | - | Future, 1.8 million |
| Q100-Q102 | onsemi BSS138 | Rev 7, Apr 2024 | - | RS, 122,000 |
| L100, L101 | Vishay IHLP2020BZER1R0M01, 7 A, 20 mohm | 34253, 30 Sep 2026 | 2.0 | DigiKey, 22,921 |
| FB100, FB200 | Murata BLM18AG601SN1D, 600 ohm, 0.38 ohm DC | distributor data, note 2 | - | DigiKey, 1.9 million |
| J2 | GCT USB4105-GF-A | drawing Rev B4, Dec 2023 | 3.31 | DigiKey, 17,729 |
| SW1 | E-Switch EG1224, terminal 2 is the common | P040042 Rev C, May 2024 | note 3 | DigiKey, 4,976 |
| Y200 | ECS-240-12-5PX-TR, 24 MHz, 12 pF, 30 ohm | CSM-7X series sheet, Rev 2017 | 4.3 | DigiKey, 6,006 |
| U2 | Winbond W25Q128JVSIQ | Rev M, 24 Dec 2024 | 2.16 | DigiKey, 27,461; 0 on some of its sites |
| J200 | Samtec FTSH-105-01-L-DV-K-P-TR | FTSH series, land pattern Rev H | 5.97 (note 4) | Farnell, 5,626 |

Notes:

1. The Littelfuse sheet could not be opened. SMAJ12A is an industry-standard part; the values
   used (12 V standoff, 19.9 V clamp at 20.1 A, cathode at the band) are the same at both makers.
2. Murata's own sheet was not opened. DigiKey's data gives the figures above.
3. SW1 sits on the rear edge. Only the drawing's text could be read, not its lines: the
   pins appear to be 3.5 mm long, so 1.9 mm below the board, and the body 5.5 mm high. Confirm both.
   Slide it once with a meter before engraving ON and OFF: the drawing does not say
   which terminals join at which end.
4. Height of the sister part FTSH-105-01-L-DV-K-A-P. The -K-P sheet gives none.

The heights fit the case: at most 12.7 mm at the rear connectors and 8 mm elsewhere. A dash is
a small surface-mount package (SOT-23, SOD-123, SMA, 0603, SOIC) whose height was not looked up;
the J200 header is by far the tallest part away from the rear edge.

**Flash.** The boot ROM needs quad mode on from the factory. In Winbond's order code the
letters "IQ" mean the quad enable bit is fixed at 1; "IM" is not suitable. Read command 0xEB takes
2 mode and 4 dummy clocks, the 6 the boot ROM sends. XMOS lists W25Q128JV as supported by
XTC Tools 15.2. That page was seen only as a search result, because xmos.com was down: check
it before ordering.

**Passives.** Order codes are in the schematic (field MPN) and in `blocks/parts.py`.
