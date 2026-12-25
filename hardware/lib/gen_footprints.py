"""Write the project footprints: force pads, the screen module and the core regulator's parts.

    python hardware/lib/gen_footprints.py [output folder]

Coordinates are KiCad's: millimetres, y down, seen from the front of the board.
"""
import math
import sys
import uuid
from pathlib import Path

OUT = Path(__file__).resolve().parent / "parasample.pretty"

FINGER = 0.5   # finger width, and gap between fingers
PITCH = 1.0
CLEAR = 3.5    # half of the 7 mm square kept clear for the LED
SCREW = 3.5    # radius kept clear around the screen's holes: an M3 washer is 7 mm across


# --- S-expression helpers ----------------------------------------------------

def num(value):
    return format(round(value, 4) + 0.0, "g")


def uid(*key):
    return '(uuid "%s")' % uuid.uuid5(
        uuid.NAMESPACE_URL, "parasample/" + "/".join(map(str, key)))


def text(name, kind, content, x, y, layer, hide=False):
    return (f'\t(property "{kind}" "{content}" (at {num(x)} {num(y)} 0) '
            f'(layer "{layer}") {"(hide yes) " if hide else ""}{uid(name, kind)}\n'
            f'\t\t(effects (font (size 1 1) (thickness 0.15))))')


def rect(name, key, box, layer, width=0.12, fill=False):
    x0, y0, x1, y1 = box
    return (f'\t(fp_rect (start {num(x0)} {num(y0)}) (end {num(x1)} {num(y1)}) '
            f'(stroke (width {num(width)}) (type solid)) '
            f'(fill {"yes" if fill else "no"}) (layer "{layer}") {uid(name, key)})')


def corners(box):
    x0, y0, x1, y1 = box
    return (x0, y0), (x1, y0), (x1, y1), (x0, y1)


def around(x, y, radius, sides=32):
    """Corners of a regular polygon that contains the circle."""
    reach = radius / math.cos(math.pi / sides)
    return [(x + reach * math.cos(math.tau * (i + 0.5) / sides),
             y + reach * math.sin(math.tau * (i + 0.5) / sides)) for i in range(sides)]


def rule_area(name, key, shape, *banned, layers=("F.Cu",)):
    """Forbid `banned` ("tracks", "vias", "copperpour", "footprints") inside a polygon."""
    points = " ".join(f"(xy {num(x)} {num(y)})" for x, y in shape)
    where = " ".join(f'"{layer}"' for layer in layers)
    where = f'(layer{"s" if len(layers) > 1 else ""} {where})'
    rules = " ".join(f'({thing} {"not_allowed" if thing in banned else "allowed"})'
                     for thing in ("tracks", "vias", "pads", "copperpour", "footprints"))
    return (f'\t(zone (net 0) (net_name "") {where} {uid(name, key)} '
            f'(hatch edge 0.5) (connect_pads (clearance 0)) (min_thickness 0.25)\n'
            f'\t\t(keepout {rules})\n'
            f'\t\t(fill (thermal_gap 0.5) (thermal_bridge_width 0.5))\n'
            f'\t\t(polygon (pts {points})))')


def write(name, description, attributes, value_y, body):
    lines = [f'(footprint "{name}"',
             '\t(version 20260206)',
             '\t(generator "gen_footprints")',
             '\t(generator_version "10.0")',
             '\t(layer "F.Cu")',
             f'\t(descr "{description}")',
             text(name, "Reference", "REF**", 0, -value_y, "F.SilkS"),
             text(name, "Value", name, 0, value_y, "F.Fab"),
             text(name, "Datasheet", "", 0, 0, "F.Fab", hide=True),
             text(name, "Description", "", 0, 0, "F.Fab", hide=True),
             f'\t(attr {attributes})',
             *body, ')']
    (OUT / f"{name}.kicad_mod").write_text(
        "\n".join(lines) + "\n", encoding="utf-8", newline="\n")


# --- Force pad ---------------------------------------------------------------

def electrodes(size):
    """Copper of the two combs as lists of rectangles (x0, y0, x1, y1).

    Comb 1 hangs on a bus at the left edge, comb 2 on one at the right edge.
    The clear centre cuts the fingers beside it off from their bus on the far
    side, so comb 2 also gets a bar left of the centre, fed by the full finger
    above it, and comb 1 a bar right of the centre, fed by the finger below.
    """
    edge = size / 2
    count = int(size) // 2 * 2                   # even, so the ends differ
    ys = [(k - (count - 1) / 2) * PITCH for k in range(count)]
    above = max(k for k in range(count) if ys[k] + FINGER / 2 <= -CLEAR)
    below = min(k for k in range(count) if ys[k] - FINGER / 2 >= CLEAR)
    combs = {1: [], 2: []}
    spans = {1: [], 2: []}
    inner = CLEAR + FINGER / 2                   # inside edge of the inner bars
    for k, y in enumerate(ys):
        comb = 2 if (k - above) % 2 == 0 else 1
        top = -edge if k == 0 else y - FINGER / 2
        bottom = edge if k == count - 1 else y + FINGER / 2
        spans[comb] += [top, bottom]
        far = edge - 2 * FINGER                  # stops one gap short of a bus
        left = -edge if comb == 1 else -far
        right = far if comb == 1 else edge
        if above < k < below:
            stop = inner if comb == 2 else inner + 2 * FINGER
            combs[comb].append((left, top, -stop, bottom))
            stop = inner if comb == 1 else inner + 2 * FINGER
            combs[comb].append((stop, top, right, bottom))
        else:
            combs[comb].append((left, top, right, bottom))
    combs[1].append((-edge, min(spans[1]), -edge + FINGER, max(spans[1])))
    combs[2].append((edge - FINGER, min(spans[2]), edge, max(spans[2])))
    reach = ys[below] - FINGER / 2 - FINGER      # one gap short of the finger
    combs[2].append((-inner - FINGER, ys[above], -inner, reach))
    combs[1].append((inner, -reach, inner + FINGER, ys[below]))
    return combs


def frame(outer, inner):
    """The area between two centred squares, as four rectangles."""
    return [(-outer, -outer, outer, -inner), (-outer, inner, outer, outer),
            (-outer, -inner, -inner, inner), (inner, -inner, outer, inner)]


def force_pad(size, cap):
    name = f"ForcePad_{size}mm"
    edge = size / 2
    body = []
    combs = electrodes(size)
    for number, boxes in combs.items():
        # The pad's own shape is a finger-wide square on its outer bus.
        x = (-edge if number == 1 else edge) + (FINGER / 2 if number == 1 else -FINGER / 2)
        shapes = "\n".join(
            f'\t\t\t(gr_rect (start {num(x0 - x)} {num(y0)}) (end {num(x1 - x)} {num(y1)}) '
            f'(width 0) (fill yes))' for x0, y0, x1, y1 in boxes)
        body.append(
            f'\t(pad "{number}" smd custom (at {num(x)} 0) (size {FINGER} {FINGER}) '
            f'(layers "F.Cu" "F.Mask")\n'
            f'\t\t(options (clearance outline) (anchor rect))\n'
            f'\t\t(primitives\n{shapes}\n\t\t)\n\t\t{uid(name, "pad", number)})')
    # Solder mask is open over the gaps too, or it would hold the sheet off the
    # copper; it stays in the centre, around the LED.
    bare = CLEAR + FINGER / 2
    for i, box in enumerate(frame(edge + 0.1, bare)):
        body.append(rect(name, f"mask{i}", box, "F.Mask", 0, fill=True))
    body.append(rect(name, "cap", (-cap / 2, -cap / 2, cap / 2, cap / 2), "F.Fab", 0.1))
    # Two nested outlines: the courtyard has a hole for the LED.
    body.append(rect(name, "yard", (-edge - 0.25, -edge - 0.25, edge + 0.25, edge + 0.25),
                     "F.CrtYd", 0.05))
    body.append(rect(name, "hole", (-CLEAR, -CLEAR, CLEAR, CLEAR), "F.CrtYd", 0.05))
    # The mask is open here, so any other copper could touch the resistive sheet.
    # Pours and vias stay out of the whole opening. Tracks may only end on the two
    # outer buses, coming from outside. The LED in the centre is reached from the
    # back, through vias inside the clear square.
    outer, bus = edge + 0.25, edge - FINGER
    for i, box in enumerate(frame(outer, bare)):
        body.append(rule_area(name, f"keepout{i}", corners(box), "vias", "copperpour"))
    fingers = [(-bus, -outer, bus, -bare), (-bus, bare, bus, outer),
               (-bus, -bare, -bare, bare), (bare, -bare, bus, bare)]
    for number, (left, right) in ((1, (-outer, -bus)), (2, (bus, outer))):
        top, bottom = next((y0, y1) for x0, y0, x1, y1 in combs[number]
                           if (x0 if number == 1 else x1) in (-edge, edge) and x1 - x0 == FINGER)
        fingers += [(left, -outer, right, top), (left, bottom, right, outer)]
    for i, box in enumerate(fingers):
        body.append(rule_area(name, f"tracks{i}", corners(box), "tracks"))
    write(name, f"Force sensing pad under a resistive sheet: two interdigitated electrodes, "
          f"{size} mm square, 0.5 mm fingers and gaps, clear 7 mm centre for an LED; "
          f"the {cap} mm cap is on F.Fab",
          "smd exclude_from_pos_files exclude_from_bom allow_soldermask_bridges",
          cap / 2 + 1.2, body)


# --- Screen module -----------------------------------------------------------

def screen():
    """LCD wiki MSP3222, 3.2 inch 320 x 240 IPS, from its size drawing V1.0 (2023-05-25).

    The module lies on the front of the board, display facing the user. The
    drawing shows it upright with the header along the lower edge; here it is
    turned to the left, so the header is on the right and pin 1 at the bottom.
    The origin is the centre of the module's circuit board.
    """
    name = "LCDwiki_MSP3222_90.5x55.04mm"
    width, height = 55.04, 90.5                  # upright, as in the drawing

    def turned(from_left, from_top):
        return from_top - height / 2, width / 2 - from_left

    body = []
    for i in range(14):
        x, y = turned(11.01 + 2.54 * i, height - 2)
        shape = "rect" if i == 0 else "circle"
        body.append(
            f'\t(pad "{i + 1}" thru_hole {shape} (at {num(x)} {num(y)}) '
            f'(size 1.7 1.7) (drill 1) (layers "*.Cu" "*.Mask") (remove_unused_layers no) '
            f'{uid(name, "pad", i + 1)})')
    for i, (from_left, from_top) in enumerate(
            (a, b) for a in (3, 3 + 49.04) for b in (3, 3 + 84.5)):
        x, y = turned(from_left, from_top)
        body.append(
            f'\t(pad "" np_thru_hole circle (at {num(x)} {num(y)}) (size 3.2 3.2) (drill 3.2) '
            f'(layers "*.Cu" "*.Mask") {uid(name, "hole", i)})')
        # Room for a screw head, washer or spacer. On the front the module's own
        # courtyard keeps other parts away.
        body.append(rule_area(name, f"copper{i}", around(x, y, SCREW),
                              "tracks", "vias", "copperpour", layers=("F.Cu", "B.Cu")))
        body.append(rule_area(name, f"parts{i}", around(x, y, SCREW),
                              "footprints", layers=("B.Cu",)))
    outline = (-height / 2, -width / 2, height / 2, width / 2)
    body.append(rect(name, "fab", outline, "F.Fab", 0.1))
    body.append(rect(name, "silk", outline, "F.SilkS"))
    x, y = turned(11.01, height - 2)             # triangle beside pin 1
    body.append(f'\t(fp_poly (pts (xy {num(x - 1.2)} {num(y)}) (xy {num(x - 2)} {num(y - 0.5)}) '
                f'(xy {num(x - 2)} {num(y + 0.5)})) (stroke (width 0.12) (type solid)) '
                f'(fill yes) (layer "F.SilkS") {uid(name, "pin1")})')
    (x0, y1), (x1, y0) = turned(3.22, 9.89), turned(3.22 + 48.6, 9.89 + 64.8)
    body.append(rect(name, "lit", (x0, y0, x1, y1), "F.Fab", 0.1))
    body.append(rect(name, "yard", tuple(v + (0.25 if v > 0 else -0.25) for v in outline),
                     "F.CrtYd", 0.05))
    write(name, "3.2 inch 320x240 IPS module with ILI9341V, no touch, 90.5 x 55.04 mm, 14-pin "
          "header, http://www.lcdwiki.com/3.2inch_IPS_SPI_Module_ILI9341. "
          "Measure the module before ordering boards.",
          "through_hole", width / 2 + 1.5, body)


# --- Core inductor -----------------------------------------------------------

def inductor():
    """Abracon AOTA-B201610S on the lands KiCad uses for Wuerth's 2.0 x 1.6 mm
    PMCI-201610, with the polarity dot shown beside pad 1."""
    name = "L_Abracon_AOTA-B201610S"
    body = [f'\t(pad "{number}" smd roundrect (at {x} 0) (size 0.8 1.8) '
            f'(layers "F.Cu" "F.Mask" "F.Paste") (roundrect_rratio 0.25) {uid(name, "pad", number)})'
            for number, x in ((1, -0.8), (2, 0.8))]
    body.append(f'\t(fp_circle (center -1.65 0) (end -1.5 0) (stroke (width 0.12) (type solid)) '
                f'(fill yes) (layer "F.SilkS") {uid(name, "dot")})')
    body.append(f'\t(fp_circle (center -0.6 0.4) (end -0.45 0.4) (stroke (width 0.05) (type solid)) '
                f'(fill yes) (layer "F.Fab") {uid(name, "fabdot")})')
    for i, y in enumerate((-1.16, 1.16)):
        body.append(f'\t(fp_line (start -1.11 {y}) (end 1.11 {y}) (stroke (width 0.12) (type solid)) '
                    f'(layer "F.SilkS") {uid(name, "silk", i)})')
    body.append(rect(name, "fab", (-1, -0.8, 1, 0.8), "F.Fab", 0.1))
    body.append(rect(name, "yard", (-1.45, -1.15, 1.45, 1.15), "F.CrtYd", 0.05))
    write(name, "Inductor 2.0 x 1.6 mm with a polarity dot, Abracon AOTA-B201610S; "
          "the dot goes to pad 1", "smd", 1.95, body)


def regulator_capacitor():
    """0402 on the lands of Raspberry Pi's core regulator (RP2350 datasheet, figure 27):
    0.57 mm apart, so that the VREG_LX track passes between them. KiCad's have 0.4 mm."""
    name = "C_0402_RP2350_Regulator"
    body = [f'\t(pad "{number}" smd roundrect (at {x} 0) (size 0.46 0.54) '
            f'(layers "F.Cu" "F.Mask" "F.Paste") (roundrect_rratio 0.25) {uid(name, "pad", number)})'
            for number, x in ((1, -0.515), (2, 0.515))]
    body.append(rect(name, "fab", (-0.5, -0.25, 0.5, 0.25), "F.Fab", 0.1))
    body.append(rect(name, "yard", (-0.91, -0.46, 0.91, 0.46), "F.CrtYd", 0.05))
    write(name, "Capacitor 0402 with 0.57 mm between its lands, as in Raspberry Pi's layout of "
          "the RP2350 core regulator", "smd", 1.16, body)


if __name__ == "__main__":
    if len(sys.argv) > 1:
        OUT = Path(sys.argv[1])
    OUT.mkdir(exist_ok=True)
    force_pad(24, cap=27)
    force_pad(19, cap=22)
    screen()
    inductor()
    regulator_capacitor()
