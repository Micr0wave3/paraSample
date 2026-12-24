"""Write the project footprints: force pad electrodes and the OLED module.

    python hardware/lib/gen_footprints.py

Coordinates are KiCad's: millimetres, y down, seen from the front of the board.
"""
import uuid
from pathlib import Path

OUT = Path(__file__).resolve().parent / "parasample.pretty"

FINGER = 0.5   # finger width, and gap between fingers
PITCH = 1.0
CLEAR = 3.5    # half of the 7 mm square kept clear for the LED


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
    for number, boxes in electrodes(size).items():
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
    # Keep copper pours out of the finger gaps and out of the mask opening, where
    # bare ground could touch the resistive sheet.
    for i, (x0, y0, x1, y1) in enumerate(frame(edge + 0.25, bare)):
        points = " ".join(f"(xy {num(x)} {num(y)})"
                          for x, y in ((x0, y0), (x1, y0), (x1, y1), (x0, y1)))
        body.append(
            f'\t(zone (net 0) (net_name "") (layer "F.Cu") {uid(name, "keepout", i)} '
            f'(hatch edge 0.5) (connect_pads (clearance 0)) (min_thickness 0.25)\n'
            f'\t\t(keepout (tracks allowed) (vias allowed) (pads allowed) '
            f'(copperpour not_allowed) (footprints allowed))\n'
            f'\t\t(fill (thermal_gap 0.5) (thermal_bridge_width 0.5))\n'
            f'\t\t(polygon (pts {points})))')
    write(name, f"Force sensing pad under a resistive sheet: two interdigitated electrodes, "
          f"{size} mm square, 0.5 mm fingers and gaps, clear 7 mm centre for an LED; "
          f"the {cap} mm cap is on F.Fab",
          "smd exclude_from_pos_files exclude_from_bom allow_soldermask_bridges",
          cap / 2 + 1.2, body)


# --- OLED module -------------------------------------------------------------

def oled():
    """2.42 inch 128 x 64 SPI module, LCD wiki / QDtech MSP242X drawing V1.0.

    Dimensions vary between sellers: hardware/panel/README.md. The module lies
    on the front of the board with the display facing the user. The origin is
    the centre of its circuit board.
    """
    name = "OLED_2.42in_SPI_72x43mm"
    half_w, half_h = 72 / 2, 43 / 2
    body = []
    for i in range(7):                           # GND is the lowest pin
        shape = "rect" if i == 0 else "circle"
        body.append(
            f'\t(pad "{i + 1}" thru_hole {shape} (at {num(-half_w + 2.5)} {num(7.62 - 2.54 * i)}) '
            f'(size 1.7 1.7) (drill 1) (layers "*.Cu" "*.Mask") (remove_unused_layers no) '
            f'{uid(name, "pad", i + 1)})')
    for i, (x, y) in enumerate(((-34, -19.5), (34, -19.5), (-34, 19.5), (34, 19.5))):
        body.append(
            f'\t(pad "" np_thru_hole circle (at {x} {num(y)}) (size 2.7 2.7) (drill 2.7) '
            f'(layers "*.Cu" "*.Mask") {uid(name, "hole", i)})')
    outline = (-half_w, -half_h, half_w, half_h)
    body.append(rect(name, "fab", outline, "F.Fab", 0.1))
    body.append(rect(name, "silk", outline, "F.SilkS"))
    # Lit area: 55.01 x 27.49 mm, 8.5 mm from the right and 5.07 mm from the top.
    body.append(rect(name, "lit", (half_w - 8.5 - 55.01, -half_h + 5.07,
                                   half_w - 8.5, -half_h + 5.07 + 27.49), "F.Fab", 0.1))
    body.append(rect(name, "yard", (-half_w - 0.25, -half_h - 0.25,
                                    half_w + 0.25, half_h + 0.25), "F.CrtYd", 0.05))
    write(name, "2.42 inch 128x64 SSD1309 OLED module, 72 x 43 mm, 7-pin SPI header "
          "GND VCC SCL SDA RES DC CS, http://www.lcdwiki.com/2.42inch_SPI_OLED_Module_SKU:MSP242X. "
          "Measure the module before ordering boards.",
          "through_hole", half_h + 1.5, body)


if __name__ == "__main__":
    OUT.mkdir(exist_ok=True)
    force_pad(24, cap=27)
    force_pad(19, cap=22)
    oled()
