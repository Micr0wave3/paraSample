# Main board sources

| File | Content | Written by |
|---|---|---|
| `xu316_pins.csv` | XU316 pin table | hand, from the datasheet |
| `portmap.json` | signal on each XU316 port bit; direction seen from the XU316 | `gen_portmap.py` |
| `../lib/parasample_main.kicad_sym` | XU316 and TLV320AIC3204 symbols | `gen_symbols.py` |
| `../lib/parasample_main.pretty/` | XU316 footprint | `gen_footprint.py` |

Edit the generators, not their output; `tools/tests/test_portmap.py` fails if a file is stale.

## Sources

**TLV320AIC3204** symbol and package: Texas Instruments datasheet SLOS602E
(September 2008, revised September 2019),
<https://www.ti.com/lit/ds/symlink/tlv320aic3204.pdf>.

- Pin numbers, names and types: section 6, Pin Functions (pages 5-7).
- Package RHB0032E (drawing 4223442/B): VQFN-32, 5 x 5 mm, exposed pad 3.45 +/- 0.1 mm,
  to be connected to ground. It is pin 33 of the symbol.
- Footprint: KiCad's `Package_DFN_QFN:Texas_RHB0032E_VQFN-32-1EP_5x5mm_P0.5mm_EP3.45x3.45mm_ThermalVias`.

**XU316** symbol and footprint: `xu316_pins.csv` and `docs/xu316-hardware-notes.md`.
