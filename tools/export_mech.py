"""Moves board positions from KiCad to the case.

    KPY tools/export_mech.py board <board.kicad_pcb> <mechanical.json>
    python tools/export_mech.py params          # both JSON files -> case/params.scad

The first form needs KiCad's Python. Every position is measured from the top
left corner of the board outline, y down, at the point the case needs: the shaft,
plug axis or body centre listed in AXES, or else the centre of the part's pads.
Every angle is the KiCad footprint angle as placed. So with these footprints:
screen header at the right 0; SJ1-3535NG jacks facing the rear 0; pot and encoder terminals towards the front 90;
right-angle J1 facing the front 270; SW1 and USB-C facing the rear 180; NRJ6HF
jacks facing the rear 90; card slot facing left 270.
Give a footprint a "Height" field (mm above the board) if it is not in HEIGHTS.
A part may also carry "size": [w, h], its courtyard as placed.
"""
import json
import math
import re
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
PANEL_JSON = ROOT / "hardware/panel/mechanical.json"
MAIN_JSON = ROOT / "hardware/main/mechanical.json"
PARAMS = ROOT / "case/params.scad"

# Rear connectors by reference: kind (selects the opening in rear.scad) and label.
REAR = {
    "SW1": ("power", "POWER"), "J2": ("usb_c", "USB"),
    "J3": ("trs35", "MIDI IN"), "J4": ("trs35", "MIDI OUT"),
    "J5": ("trs35", "PHONES"), "J6": ("jack635", "PHONES"),
    "J7": ("jack635", "MIC/GTR"), "J8": ("jack635", "IN R"), "J9": ("jack635", "IN L"),
    "J10": ("jack635", "OUT R"), "J11": ("jack635", "OUT L"),
}
PANEL_CONTROLS = re.compile(r"(PAD|SW|LED|RV)\d+|ENC1|J1|J2")
MAIN_KNOWN = set(REAR) | {"J1", "J12"}

# Height above the board by footprint name, for the board export.
HEIGHTS = [
    (r"PTS645.*43", 4.3), (r"RK09", 20.0), (r"EC11", 24.5), (r"MSP3222", 7.04), (r"Pad|PAD", 0.0),
    (r"SK6812|WS2812B-Mini", 1.9), (r"2812B-2020", 0.9), (r"PinHeader_2x08.*Horizontal", 5.1), (r"PinHeader_2x08", 8.5),
    # Main board only: hardware/main/README.md has the drawings.
    (r"SMDIP-6", 4.8), (r"SOP-8_4.4x9.37", 2.2), (r"TQFP-128", 1.2), (r"T?SSOP-", 1.2), (r"PinHeader_2x05_P1.27", 6.0),
    (r"HC49-SD", 4.3), (r"CP_Elec_6.3x5.8", 6.1), (r"IHLP-2020", 2.0), (r"D_SMA", 2.3), (r"_1206", 0.9),
    # As on the panel board's branch.
    (r"SOIC-8_5.3", 2.16), (r"SOD-123", 1.35),
    (r"EG1224", 8.5), (r"SJ1-3535", 12.7), (r"NRJ6HF", 12.9), (r"USB4105", 3.4), (r"DM3AT", 1.8),
    (r"QFN", 0.9), (r"SOT-223", 1.8), (r"SOIC-24W", 2.65), (r"SOIC-8_5.3", 2.16), (r"SOIC|SOT", 1.8),
    (r"_0402|_0603", 0.9), (r"_0805", 1.4), (r"CP_Elec_6.3x5.8", 5.8), (r"D_SMB", 2.44), (r"SOD-123", 1.35),
    (r"JST_SH_SM", 2.95), (r"Crystal_SMD_Abracon_ABM8", 1.1), (r"L_Abracon_AOTA-B2016", 1.0),
]
# The point to export, in the footprint's own frame, where the pads are not centred on it.
# All are read from KiCad's footprints; MSP3222 and ForcePad are in hardware/lib.
AXES = [
    (r"RK09", (7.5, 2.5)), (r"EC11E", (7.5, 2.5)),          # shaft
    (r"MSP3222|ForcePad", (0, 0)),                          # centre of the module or pad
    (r"NRJ6HF", (16.95, 7.23)),                             # plug axis at the front of the body
    (r"SJ1-3535", (0.9, -1.2)),                             # plug axis at the front of the body
    (r"EG1224", (4, 1.25)),                                 # middle of the body
    (r"USB4105", (0, 3.675)),                               # middle of the opening, at the board edge
    (r"DM3AT", (-0.42, 8.64)),                              # middle of the card, at the board edge: the socket's
                                                            # lands end 0.31 mm inside it
]
DEFAULT_HEIGHT = 3.0
DEFAULT_SIZE = [3, 3]


def scad(value):
    if isinstance(value, str):
        return json.dumps(value)
    if isinstance(value, (list, tuple)):
        return "[" + ", ".join(scad(v) for v in value) + "]"
    return f"{round(value, 4):g}"


def params_text():
    panel = json.loads(PANEL_JSON.read_text(encoding="utf-8"))
    main = json.loads(MAIN_JSON.read_text(encoding="utf-8"))
    p, m = panel["items"], main["items"]

    def xy(ref):
        return [p[ref]["x"], p[ref]["y"]]

    def rest(items, is_known):
        return [[r, i["x"], i["y"], i["side"], i["height"], *i.get("size", DEFAULT_SIZE)]
                for r, i in sorted(items.items()) if not is_known(r)]

    values = [
        ("panel_size", panel["outline"]), ("panel_t", panel["thickness"]),
        ("panel_holes", [[h["x"], h["y"], h["d"]] for h in panel["holes"]]),
        ("pads", [xy(f"PAD{n}") for n in range(1, 17)]), ("sub_pad", xy("PAD17")),
        ("pad_leds", [xy(f"LED{n}") for n in range(1, 18)]),
        ("pad_led_h", max(p[f"LED{n}"]["height"] for n in range(1, 18))),
        ("buttons", [xy(f"SW{n}") for n in range(1, 33)]), ("switch_h", p["SW1"]["height"]),
        ("button_leds", [xy(f"LED{n}") for n in range(18, 50)]),
        ("button_led_h", max(p[f"LED{n}"]["height"] for n in range(18, 50))),
        ("pots", [xy(f"RV{n}") + [p[f"RV{n}"]["rot"]] for n in range(1, 5)]),
        ("pot_h", p["RV1"]["height"]),
        ("encoder", xy("ENC1")), ("encoder_h", p["ENC1"]["height"]),
        ("screen", xy("J2") + [p["J2"]["rot"]]), ("screen_h", p["J2"]["height"]),
        ("panel_j1", xy("J1") + [p["J1"]["rot"]]),
        ("panel_other", rest(p, PANEL_CONTROLS.fullmatch)),
        ("main_size", main["outline"]), ("main_t", main["thickness"]),
        ("main_holes", [[h["x"], h["y"], h["d"]] for h in main["holes"]]),
        ("rear_parts", [[ref, m[ref]["x"], kind, label, m[ref]["height"], m[ref]["y"]]
                        for ref, (kind, label) in REAR.items()]),
        ("sd_y", m["J12"]["y"]), ("sd_h", m["J12"]["height"]),
        ("main_j1", [m["J1"]["x"], m["J1"]["y"], m["J1"]["rot"]]),
        ("main_other", rest(m, MAIN_KNOWN.__contains__)),
    ]
    lines = ["// Generated by tools/export_mech.py from both mechanical.json files. Do not edit.",
             "// Millimetres; board coordinates: origin top left (rear left), y towards the front."]
    lines += [f"{name} = {scad(value)};" for name, value in values]
    return "\n".join(lines) + "\n"


def footprint_height(name):
    for pattern, height in HEIGHTS:
        if re.search(pattern, name):
            return height
    return DEFAULT_HEIGHT


def footprint_axis(name):
    return next((axis for pattern, axis in AXES if re.search(pattern, name)), None)


def board_json(path):
    import pcbnew
    board = pcbnew.LoadBoard(str(path))
    edges = pcbnew.SHAPE_POLY_SET()
    board.GetBoardPolygonOutlines(edges, False)
    box = edges.Outline(0).BBox()

    def mm(v):
        return round(pcbnew.ToMM(v), 3) + 0

    items, holes = {}, []
    is_panel = board.FindFootprintByReference("PAD1") is not None
    for fp in board.GetFootprints():
        pads = list(fp.Pads())
        name = fp.GetFPIDAsString()
        if "MountingHole" in name:
            c = pads[0].GetPosition()
            holes.append({"x": mm(c.x - box.GetLeft()), "y": mm(c.y - box.GetTop()),
                          "d": mm(pads[0].GetDrillSizeX())})
            continue
        if not pads:
            continue
        area = pads[0].GetBoundingBox()
        for pad in pads[1:]:
            area.Merge(pad.GetBoundingBox())
        c, axis = area.GetCenter(), footprint_axis(name)
        if axis:
            if fp.IsFlipped():
                sys.exit(f"{fp.GetReference()} ({name}) is on the bottom: AXES holds for the top only")
            turn = fp.GetOrientation().AsRadians()              # anticlockwise, with y down
            c = fp.GetPosition() + pcbnew.VECTOR2I_MM(
                axis[0] * math.cos(turn) + axis[1] * math.sin(turn),
                axis[1] * math.cos(turn) - axis[0] * math.sin(turn))
        elif not is_panel and fp.GetReference() in REAR:
            sys.exit(f"add the plug axis of {fp.GetReference()} ({name}) to AXES")
        yard = fp.GetCourtyard(fp.GetLayer()).BBox()
        size = yard if yard.GetWidth() > 0 else area
        height = fp.GetFieldText("Height") if fp.HasField("Height") else ""
        items[fp.GetReference()] = {
            "x": mm(c.x - box.GetLeft()), "y": mm(c.y - box.GetTop()),
            "rot": round(fp.GetOrientationDegrees(), 1) % 360,
            "side": "bottom" if fp.IsFlipped() else "top",
            "height": float(height) if height else footprint_height(name),
            "size": [mm(size.GetWidth()), mm(size.GetHeight())]}
    holes.sort(key=lambda h: (h["y"], h["x"]))
    return {"outline": [int(v) if v == int(v) else v for v in (mm(box.GetWidth()), mm(box.GetHeight()))],
            "thickness": mm(board.GetDesignSettings().GetBoardThickness()),
            "holes": holes, "items": items}


def write_json(path, data):
    def block(entries):
        return ",\n".join("    " + e for e in entries)
    holes = block(json.dumps(h) for h in data["holes"])
    items = block(f"{json.dumps(r)}: {json.dumps(i)}" for r, i in sorted(data["items"].items()))
    text = (f'{{\n  "outline": {json.dumps(data["outline"])},\n  "thickness": {data["thickness"]},\n'
            f'  "holes": [\n{holes}\n  ],\n  "items": {{\n{items}\n  }}\n}}\n')
    Path(path).write_text(text, encoding="utf-8", newline="\n")


def main(argv):
    if argv[:1] == ["params"]:
        PARAMS.write_text(params_text(), encoding="utf-8", newline="\n")
    elif argv[:1] == ["board"] and len(argv) == 3:
        write_json(argv[2], board_json(argv[1]))
    else:
        sys.exit(__doc__)


if __name__ == "__main__":
    main(sys.argv[1:])
