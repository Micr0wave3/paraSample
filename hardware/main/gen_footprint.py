"""Writes the footprints of the main board that KiCad does not have.

The PhotoMOS relay follows the recommended mounting pad on page 4 of Panasonic's
datasheet ASCTB141E (December 2019).

The XU316's is KiCad's TQFP-128 plus the exposed pad. Changes to the stock footprint, from section 11 of docs/xu316-hardware-notes.md:
pad 129 (4.7 x 4.7 mm), a 4 x 4 grid of thermal vias, and paste in windows that
keep clear of the via holes.

    python hardware/main/gen_footprint.py
"""
import os
import sys
import uuid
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
    """XU316."""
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


# --- PhotoMOS relay, SOP-8 ----------------------------------------------------

RELAY = "Panasonic_SOP-8_4.4x9.37mm_P2.54mm"
RELAY_OUTPUT = OUTPUT.with_name(f"{RELAY}.kicad_mod")


def render_relay():
    """Pads 1.2 x 0.8 mm, rows 6 mm apart. Pin 1 is at the top left."""
    def uid(key):
        return ["uuid", Q(uuid.uuid5(uuid.NAMESPACE_URL, f"{RELAY}/{key}"))]

    def text(kind, content, y, layer):
        return ["property", Q(kind), Q(content), ["at", 0.0, y, "0"], ["layer", Q(layer)],
                uid(kind), ["effects", ["font", ["size", "1", "1"], ["thickness", "0.15"]]]]

    def line(key, x0, y0, x1, y1, layer, width):
        return ["fp_line", ["start", x0, y0], ["end", x1, y1],
                ["stroke", ["width", width], ["type", "solid"]], ["layer", Q(layer)], uid(key)]

    def outline(key, x, y, layer, width):
        corners = ((-x, -y), (x, -y), (x, y), (-x, y))
        return [line(f"{key}{n}", *corners[n], *corners[(n + 1) % 4], layer, width)
                for n in range(4)]

    rows = (-3.81, -1.27, 1.27, 3.81)
    places = [(-3.0, y) for y in rows] + [(3.0, y) for y in reversed(rows)]
    pads = [_pad(str(n), "smd", "rect", x, y, 1.2, 0.8, ("F.Cu", "F.Mask", "F.Paste"), uid(n))
            for n, (x, y) in enumerate(places, 1)]
    return _dump([
        "footprint", Q(RELAY), ["version", "20241229"], ["generator", Q("gen_footprint")],
        ["layer", Q("F.Cu")],
        ["descr", Q("SOP-8, body 4.4x9.37mm, height 2.2mm at most, Panasonic ASCTB141E")],
        text("Reference", "REF**", -5.9, "F.SilkS"), text("Value", RELAY, 5.9, "F.Fab"),
        ["attr", "smd"],
        line("top", -2.2, -4.85, 2.2, -4.85, "F.SilkS", 0.12),
        line("bottom", -2.2, 4.85, 2.2, 4.85, "F.SilkS", 0.12),
        line("pin1", -3.6, -4.5, -2.4, -4.5, "F.SilkS", 0.12),       # beside pad 1
        *outline("body", 2.2, 4.685, "F.Fab", 0.1),
        line("mark", -2.2, -3.685, -1.2, -4.685, "F.Fab", 0.1),
        *outline("courtyard", 3.85, 5.1, "F.CrtYd", 0.05), *pads]) + "\n"


# --- Holes ----------------------------------------------------------------------

# Drill: radius of the courtyard. M3 button heads (5.7 mm) on the small ones; the posts of the
# case pass through the others, case/README.md.
HOLES = {3.2: 3.3, 6.6: 4.3, 7.6: 4.8}


def hole_output(drill):
    return OUTPUT.with_name(f"MountingHole_{drill}mm.kicad_mod")


def render_hole(drill):
    """A hole without copper that is only on the board, not in the schematic."""
    name = hole_output(drill).stem

    def uid(key):
        return ["uuid", Q(uuid.uuid5(uuid.NAMESPACE_URL, f"{name}/{key}"))]

    def text(kind, content, y):
        return ["property", Q(kind), Q(content), ["at", 0.0, y, "0"], ["layer", Q("F.Fab")],
                uid(kind), ["effects", ["font", ["size", "1", "1"], ["thickness", "0.15"]]]]

    return _dump([
        "footprint", Q(name), ["version", "20241229"], ["generator", Q("gen_footprint")],
        ["layer", Q("F.Cu")], ["descr", Q(f"Hole of {drill} mm for a screw or a post of the case")],
        text("Reference", "REF**", -1.0), text("Value", name, 1.0),
        ["attr", "board_only", "exclude_from_pos_files", "exclude_from_bom"],
        ["fp_circle", ["center", 0, 0], ["end", HOLES[drill], 0],
         ["stroke", ["width", 0.05], ["type", "solid"]], ["fill", "no"], ["layer", Q("F.CrtYd")], uid("yard")],
        ["pad", Q(""), "np_thru_hole", "circle", ["at", 0, 0], ["size", drill, drill], ["drill", drill],
         ["layers", Q("*.Cu"), Q("*.Mask")], uid("hole")]]) + "\n"


if __name__ == "__main__":
    OUTPUT.parent.mkdir(parents=True, exist_ok=True)
    OUTPUT.write_text(render(), encoding="utf-8", newline="\n")
    RELAY_OUTPUT.write_text(render_relay(), encoding="utf-8", newline="\n")
    for size in HOLES:
        hole_output(size).write_text(render_hole(size), encoding="utf-8", newline="\n")
