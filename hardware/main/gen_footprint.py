"""Writes the XU316's footprint: KiCad's TQFP-128 plus the exposed pad.

Changes to the stock footprint, from section 11 of docs/xu316-hardware-notes.md:
pad 129 (4.7 x 4.7 mm), a 4 x 4 grid of thermal vias, and paste in windows that
keep clear of the via holes.

    python hardware/main/gen_footprint.py
"""
import os
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT))

from tools.kisch import KICAD_SYMBOLS, Q, _dump, _first, _parse  # noqa: E402

NAME = "TQFP-128-1EP_14x14mm_P0.4mm_EP4.7mm"
STOCK = Path(os.environ.get(
    "KICAD10_FOOTPRINT_DIR", KICAD_SYMBOLS.parent / "footprints"
)) / "Package_QFP.pretty" / "TQFP-128_14x14mm_P0.4mm.kicad_mod"
OUTPUT = ROOT / "hardware" / "lib" / "parasample_main.pretty" / f"{NAME}.kicad_mod"

PAD = 4.7
VIAS = (-1.65, -0.55, 0.55, 1.65)   # both axes
VIA_SIZE, DRILL = 0.6, 0.3
# Paste windows along one axis, (centre, width). Corners stay at least 0.04 mm
# from the edge of a via hole; the outer windows end 0.08 mm inside the pad.
WINDOWS = ((-2.03, 0.48), (-1.1, 0.8), (0.0, 0.8), (1.1, 0.8), (2.03, 0.48))


def _pad(number, kind, shape, x, y, w, h, layers, *extra):
    return ["pad", Q(number), kind, shape, ["at", x, y], ["size", w, h],
            *extra, ["layers", *map(Q, layers)]]


def render():
    tree = _parse(STOCK.read_text(encoding="utf-8"))
    tree[1] = Q(NAME)
    descr = _first(tree, "descr")
    descr[1] = Q(descr[1] + ", exposed pad 4.7x4.7mm with 16 thermal vias "
                 "(XMOS XU316-1024-TQ128)")
    for item in tree:
        if isinstance(item, list) and item[:2] == ["property", "Value"]:
            item[2] = Q(NAME)

    pads = [_pad("129", "smd", "rect", 0.0, 0.0, PAD, PAD, ("F.Cu", "F.Mask"),
                 ["property", "pad_prop_heatsink"], ["zone_connect", "2"])]
    # Copper layers only: the vias are tented on the back.
    pads += [_pad("129", "thru_hole", "circle", x, y, VIA_SIZE, VIA_SIZE, ("*.Cu",),
                  ["drill", DRILL], ["property", "pad_prop_heatsink"],
                  ["zone_connect", "2"])
             for x in VIAS for y in VIAS]
    pads += [_pad("", "smd", "rect", x, y, w, h, ("F.Paste",))
             for x, w in WINDOWS for y, h in WINDOWS]

    end = tree.index(_first(tree, "embedded_fonts"))
    tree[end:end] = pads
    return _dump(tree) + "\n"


if __name__ == "__main__":
    OUTPUT.parent.mkdir(parents=True, exist_ok=True)
    OUTPUT.write_text(render(), encoding="utf-8", newline="\n")
