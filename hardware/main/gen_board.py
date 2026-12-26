"""Build the main board from the schematic.

    KPY hardware/main/gen_board.py              # main.kicad_pcb and the design rules in main.kicad_pro, main.kicad_dru
    KPY hardware/main/gen_board.py place        # placement only, no copper
    KPY hardware/main/gen_board.py --output PATH    # another file, the project is left alone

KPY is the Python that comes with KiCad. Millimetres, y towards the front, origin at the
rear left corner seen from above. Positions of the connectors, the switch and the holes
come from mechanical.json, everything else is placed here. All parts are on the top.
routes.json holds the tracks laid by router.py.
See README.md.
"""
import json
import math
import os
import re
import shutil
import subprocess
import sys
import tempfile
import xml.etree.ElementTree as ET
from pathlib import Path

import pcbnew
from pcbnew import FromMM, ToMM, VECTOR2I_MM
from shapely.geometry import LineString, Point, Polygon, box
from shapely.ops import unary_union

HERE = Path(__file__).resolve().parent
ROOT = HERE.parents[1]
sys.path.insert(0, str(ROOT))

from tools.export_mech import footprint_axis  # noqa: E402

BOARD = HERE / "main.kicad_pcb"
PROJECT = HERE / "main.kicad_pro"
RULES = HERE / "main.kicad_dru"
SCHEMATIC = HERE / "main.kicad_sch"
ROUTES = HERE / "routes.json"
MECHANICAL = json.loads((HERE / "mechanical.json").read_text(encoding="utf-8"))
KCLI = os.environ.get("KCLI", "C:/Program Files/KiCad/10.0/bin/kicad-cli.exe")
FOOTPRINTS = Path(os.environ.get(
    "KICAD10_FOOTPRINT_DIR", "C:/Program Files/KiCad/10.0/share/kicad/footprints"))

F, B = pcbnew.F_Cu, pcbnew.B_Cu
IN1, IN2 = pcbnew.In1_Cu, pcbnew.In2_Cu        # unbroken ground, supplies
V5, V3, V1, V0, V3A, GND = "+5V", "+3V3", "+1V8", "+0V9", "+3V3A", "GND"
WIDTH, HEIGHT = MECHANICAL["outline"]
HOLES = sorted(MECHANICAL["holes"], key=lambda h: (h["y"], h["x"]))
FIXED = ("SW1", *(f"J{n}" for n in range(1, 13)))       # placed by the case

# Copper-free radius on the outer layers: head or post plus 1 mm (case/README.md), and a little.
CLEAR = {3.2: 4.0, 7.6: 4.8, 6.6: 4.3}


# --- Placement ---------------------------------------------------------------
# Reference: (x, y, angle) of the footprint's origin. Angle 0 has pad 1 of a two-pin part at
# the left, 90 at the bottom, 180 at the right, 270 at the top.

U1 = (47.0, 43.5)               # turned by 180: pin 1 at the bottom right, USB and crystal at the rear


def at_u1(side, along, out, flip=False):
    """A two-pin part standing on a side of U1, pad 1 towards the chip."""
    x, y = U1
    return {"top": (x + along, y - out, 90), "bottom": (x + along, y + out, 270),
            "left": (x - out, y + along, 180), "right": (x + out, y + along, 0)}[side]


PLACES = {
    "U1": (*U1, 180),
    # Its supply pins: 100 nF each, in the order of the pins round the chip.
    "C200": at_u1("right", 4.6, 11.3), "C201": at_u1("right", 2.95, 11.3), "C202": at_u1("right", 1.39, 11.3),
    "C203": at_u1("right", -0.17, 11.3), "C204": at_u1("right", -1.73, 11.3), "C205": at_u1("right", -3.9, 10.25),
    "C206": at_u1("top", 6.0, 10.25), "C207": at_u1("top", 4.5, 10.25), "C243": at_u1("top", 3.0, 10.25),
    "C208": at_u1("top", 1.5, 10.25), "C209": at_u1("top", 0.0, 10.25), "C210": at_u1("top", -1.5, 10.25),
    "C211": at_u1("top", -3.0, 10.25), "C212": at_u1("top", -5.8, 11.3), "C213": at_u1("top", -7.9, 11.3),
    "C214": at_u1("left", -5.0, 10.25), "C215": at_u1("left", -3.1, 11.3), "C216": at_u1("left", 1.8, 10.25),
    "C217": at_u1("left", 3.7, 11.3), "C218": at_u1("left", 6.1, 10.25),
    "C219": at_u1("bottom", -6.5, 10.25), "C220": at_u1("bottom", -4.9, 10.25), "C221": at_u1("bottom", -3.3, 10.25),
    "C222": at_u1("bottom", -1.7, 11.3), "C223": at_u1("bottom", 0.5, 10.25), "C224": at_u1("bottom", 4.0, 11.3),
    "C240": (35.6, 53.6, 0), "C241": (61.9, 48.0, 90), "C242": (45.6, 30.6, 180), "FB200": (49.9, 30.55, 0),
    # Crystal.
    "Y200": (62.9, 28.7, 0), "R200": (55.4, 33.2, 270), "R201": (61.5, 33.2, 0),
    "C250": (51.1, 28.95, 180), "C251": (68.3, 33.1, 180),
    # Flash and debug header.
    "U2": (65.2, 53.5, 0), "C260": (71.4, 51.6, 0), "R210": (59.0, 57.0, 0),
    "J200": (46.5, 20.6, 0), "C261": (52.8, 20.4, 90), "R166": (52.8, 23.5, 90),
    # Power input.
    "D100": (17.4, 13.5, 270), "C101": (16.1, 18.7, 270), "C100": (18.0, 18.9, 270),
    "U100": (11.5, 19.5, 180), "C102": (17.0, 22.0, 0), "R110": (6.0, 20.3, 180), "R112": (6.0, 21.9, 180),
    "R111": (11, 23.5, 0), "R113": (11, 25.8, 0), "R114": (11, 28.1, 0), "C103": (11, 30.4, 0),
    "R115": (14.4, 25.8, 0), "Q100": (3.0, 13.6, 0), "R118": (8.2, 12.6, 0), "R116": (3.0, 16.4, 0), "R117": (3.0, 18.0, 0),
    "TP100": (18.5, 25.0, 0), "TP101": (12.6, 14.6, 0),
    # USB.
    "U107": (22.0, 11.5, 270), "D101": (26.8, 11.7, 0), "R101": (26.2, 14.4, 180), "R102": (26.2, 16, 180),
    "R103": (26.2, 17.6, 0), "R104": (26.2, 19.2, 0), "Q101": (18.4, 28.6, 0), "Q102": (22.9, 29.6, 0),
    # 3.3 V and 0.9 V switching regulators.
    **{ref: (x + dx, 57.2 + dy, turn) for x, parts in (
        (12.0, ("U102", "L100", "C110", "C111", "R131", "R130")),
        (26.0, ("U103", "L101", "C130", "C131", "R151", "R150")))
       for ref, (dx, dy, turn) in zip(parts, ((0, 0, 180), (3.57, -4.65, 0), (-3.15, -1.9, 90), (5.2, 0, 270),
                                             (-0.5, 2.6, 0), (-0.36, 4.2, 180)))},
    "TP102": (4.5, 53.0, 0), "TP104": (35.2, 57.0, 0), "R152": (37.6, 56.27, 270),
    # Supervisors.
    "U101": (13.6, 65.4, 0), "C104": (13.6, 68, 0), "R122": (13.6, 69.6, 0), "R120": (13.6, 71.2, 0),
    "R121": (13.6, 72.8, 0), "R132": (17.4, 72, 0), "R140": (17.4, 70.4, 0), "D103": (4.2, 62.6, 0),
    "R164": (33.0, 60.4, 0), "R165": (33.0, 62.0, 0), "U106": (34.2, 66.2, 270), "C150": (33.6, 70.6, 180),
    "R160": (33.6, 72.2, 0), "R161": (33.6, 73.8, 0), "R162": (37.0, 72.2, 0), "R163": (37.0, 73.8, 0),
    # 1.8 V.
    "U104": (45.6, 27.4, 270), "C120": (49.1, 25.7, 0), "C121": (49.1, 27.3, 0), "D102": (35.9, 30.1, 0), "TP103": (55.3, 23.9, 0),
    # Card.
    "C312": (19.3, 39.9, 0), "U305": (23.4, 41.0, 90), "U306": (20.4, 34.3, 90),
    "C311": (28.6, 45.7, 0), "U304": (24.6, 46.6, 0), "C310": (24.2, 44, 0), "R313": (32.2, 46.3, 0),
    "R310": (32.2, 48.3, 0), "R311": (28.7, 47.6, 0), "R312": (20.3, 46, 0), "TP300": (14.3, 30.6, 0), "R340": (24.3, 32.2, 0),
    "R335": (27.4, 32.5, 0), "R334": (27.4, 34.9, 0), "R332": (27.4, 37.3, 0), "R331": (27.4, 39.7, 0), "R330": (27.4, 42.1, 0),
    "R324": (31.8, 31.9, 0), "R322": (31.8, 34.3, 0), "R325": (31.8, 36.7, 0), "R320": (31.8, 39.1, 0), "R321": (31.8, 41.5, 0), "R323": (31.8, 43.9, 0),
    # PSRAM.
    "U300": (42.5, 61.2, 0), "U302": (42.5, 68.2, 0), "U301": (54.5, 61.2, 0), "U303": (54.5, 68.2, 0),
    "C301": (48.4, 59.4, 0), "C300": (48.4, 57, 0), "C305": (48.4, 66.2, 0), "C304": (48.4, 63.8, 0),
    "C303": (60.4, 58.9, 0), "C302": (60.4, 60.5, 0), "C307": (60.4, 65.9, 0), "C306": (60.4, 64.3, 0),
    "R300": (43.5, 57.2, 0), "R301": (60.4, 67.6, 0), "R302": (60.4, 69.2, 0),
    # MIDI.
    "U500": (34.5, 21.7, 0), "D500": (36.2, 16.45, 0), "C500": (29.3, 16.8, 0), "D501": (29.5, 28.6, 0),
    "R500": (34.0, 28.0, 0), "C501": (39.9, 16.5, 0), "R501": (39, 27.6, 0),
    "U502": (53.9, 17.1, 0), "U501": (58.45, 17.1, 0), "R511": (62.3, 21, 0), "R512": (57.3, 21, 0),
    "C510": (62, 17.4, 0), "R510": (59, 23.6, 0),
    # Clocks and serial audio, resistors at the driving end.
    "R400": (64.9, 46.8, 0), "R401": (64.9, 38, 0), "R402": (64.9, 35.8, 0), "R403": (64.9, 40.2, 0),
    "R404": (64.9, 42.4, 0), "R405": (64.9, 44.6, 0), "R406": (95.2, 47.9, 270), "TP200": (68.4, 48.9, 0),
    # Phones.
    "U402": (73.7, 40.5, 0), "C440": (82.4, 32, 180), "C441": (82.4, 39.5, 180), "D402": (75.6, 25.5, 0),
    "R440": (75.7, 27.8, 0), "R441": (79.2, 44, 0), "R442": (79.2, 25.6, 0), "R443": (79.2, 27.2, 0),
    "R413": (73, 46.8, 0), "R414": (73, 48.6, 0), "Q400": (79, 48, 0), "R410": (79, 51, 0),
    "R450": (84.5, 55.8, 0), "R451": (84.5, 57.4, 0), "C450": (78, 55.8, 0), "D403": (84.5, 46, 0), "R452": (84.5, 53.9, 0),
    "R453": (78, 54.2, 0), "U404": (84.5, 49.8, 0), "C451": (84.5, 52.3, 0),
    # Codec.
    "U403": (96.8, 43, 90), "C438": (97.5, 47.8, 270), "C437": (99.1, 47.8, 270), "C435": (91.8, 43.4, 180),
    "C434": (91.5, 45.4, 180), "C431": (91.8, 41.1, 180), "C430": (91.7, 38.95, 180), "C433": (95, 38.2, 90),
    "C432": (94.5, 35.35, 180), "C436": (98.2, 37.9, 90), "C439": (101.2, 37.6, 0), "R430": (91.8, 47.5, 0),
    "R431": (103.3, 46.3, 0), "R432": (103.3, 48, 0),
    "C486": (102.3, 40.6, 180), "C461": (102.3, 43.8, 180), "C466": (102.3, 42.2, 180),
    # Microphone and guitar input.
    "D406": (85.8, 26.0, 0), "R480": (89.2, 25.9, 0), "C480": (92.4, 25.9, 0), "R481": (92.4, 27.5, 0),
    "U406": (98.6, 29.6, 0), "C473": (104.2, 29.9, 0), "C474": (103.9, 27.2, 0), "C475": (93, 33.3, 180), "C476": (93.3, 31.5, 180),
    "R482": (104.3, 32.5, 180), "R483": (104.3, 34.9, 0), "C481": (105.35, 37.4, 0), "R484": (99.4, 33.2, 0), "R485": (99.4, 34.8, 180),
    "R487": (114, 35, 180), "R488": (114, 36.6, 0), "C482": (105.35, 39.8, 0), "C483": (114, 38.2, 180), "R486": (105.35, 42, 180),
    "R489": (114, 39.8, 0), "R490": (114, 41.6, 0), "R491": (114, 43.2, 0), "C484": (114.2, 45.1, 0), "U407": (109.2, 43.2, 180),
    "C485": (109.2, 46.8, 0), "R492": (109.2, 48.4, 0),
    "U405": (104, 53, 270), "C470": (101.4, 53.1, 270), "C471": (104, 50.05, 180), "C472": (106.6, 53.1, 270), "D407": (110.8, 52.7, 0),
    "R471": (110.1, 55, 0), "R470": (110.1, 56.6, 0), "TP400": (115.4, 57, 0), "TP401": (115.4, 54.2, 0),
    # Line inputs.
    "D405": (101, 25.5, 0), "R465": (121.7, 36, 180), "R466": (121.7, 37.6, 0), "C465": (121.7, 39.2, 0),
    "D404": (121.0, 26.0, 0), "R460": (121.7, 41.5, 180), "R461": (121.7, 43.1, 0), "C460": (121.7, 44.7, 0),
    # Analogue supply.
    "FB100": (116.7, 49.2, 0), "C140": (120.2, 49.2, 180), "U105": (124, 49, 0), "C141": (127.9, 49.2, 0), "C142": (127.6, 47.4, 0),
    "TP105": (131.5, 45, 0),
    # DAC and line outputs.
    "U400": (150.0, 46.0, 270), "C400": (155.4, 43.6, 270), "C403": (153.2, 40.4, 90), "C404": (155.2, 39, 90),
    "C401": (151.4, 40.4, 90), "R420": (149.8, 40.4, 90), "R425": (148.2, 40.4, 90), "C405": (146.6, 40.4, 90),
    "C406": (144.6, 40.6, 90), "C420": (149.8, 34.2, 90), "C425": (148.2, 34.2, 90),
    "C407": (153.4, 51.5, 270), "C408": (155, 51.5, 270), "C402": (151.8, 51.5, 270),
    "U401": (150.5, 28.7, 270), "D401": (141.6, 25.7, 0), "D400": (158.6, 25.7, 0),
    "R421": (159.5, 39, 0), "C421": (159.5, 40.6, 0), "R422": (159.5, 42.2, 0), "R426": (141, 39, 0), "C426": (141, 40.6, 0), "R427": (141, 42.2, 0),
    "R411": (159, 34.5, 0), "R412": (159, 36.1, 0),
    # Panel.
    "U503": (127.5, 60, 0), "C520": (127.5, 57.4, 0), "R520": (127.5, 64.4, 0), "Q500": (132, 60, 0), "Q501": (132, 63.6, 0),
    "R521": (132, 66.3, 0), "R522": (132, 67.9, 0), "R105": (127.5, 66.3, 0), "R106": (127.5, 67.9, 0),
    # Test points.
    "TP106": (62.5, 24, 0), "TP107": (21.2, 72.9, 0), "TP108": (72, 60, 0),
    "TP500": (76, 60, 0), "TP501": (79, 60, 0), "TP502": (82, 60, 0), "TP504": (130.4, 71.5, 0), "TP505": (133.5, 71.5, 0),
}


def pad_shape(pad, layer=None):
    out = pcbnew.SHAPE_POLY_SET()
    pad.TransformShapeToPolygon(out, pad.GetPrincipalLayer() if layer is None else layer, 0, 2000, pcbnew.ERROR_INSIDE)
    line = out.Outline(0)
    return Polygon([(ToMM(line.CPoint(n).x), ToMM(line.CPoint(n).y)) for n in range(line.PointCount())])


# --- Supply areas on the second inner layer ----------------------------------
# Later ones cut earlier ones; what is left is ground, as under all jacks.
# +0V9 lies under U1's pins and reaches to its regulator, +3V3 around that, +1V8 at U1's rear.
# A tongue of +3V3 reaches pin 30 of the codec, U403.
# +5V comes in at the left and passes along the front to J1. +3V3A is under codec, mixer and DAC.

def boxes(*corners):
    return unary_union([box(*c) for c in corners])


X, Y = U1
PLANES = (
    (V3, boxes((24.6, 10, 88.2, 61.5), (14, 43.5, 30, 55.4), (14, 43.5, 20.1, 57.3), (30.9, 57, 62.6, 71.4), (88, 45.8, 161.3, 61.5),
               (118, 61, 137, 65.2), (157.2, 33, 161.3, 50), (91.3, 43.4, 93.85, 46))),
    (V3A, boxes((88.5, 33, 157, 45.6), (104.5, 45, 112, 47.7), (117.8, 45, 133.5, 51.3))
     - box(91.1, 43.2, 94.05, 45.7)),
    (V5, boxes((0.6, 10, 24.4, 43.3), (0.6, 43, 13.8, 74.4), (0.6, 57.6, 29, 74.4), (20.4, 55.6, 29, 58), (0.6, 57.4, 30.7, 74.4),
               (30, 71.6, 64, 74.4), (62.8, 61.7, 117.8, 74.4), (117, 65.4, 160.2, 74.4))),
    (V0, boxes((29.2, 49.6, 40, 57.2), (X - 9.35, Y - 9.35, X + 9.35, Y + 9.35))),
    (V1, boxes((43.2, 26.6, 57.4, Y - 9.55), (51.6, 19.5, 57.4, 30), (38, 32.9, 44, Y - 9.55),
               (X + 4.75, 33, X + 6.1, Y - 8.25), (X - 3.7, 33, X - 2.6, Y - 8.25))),
)


def plane_at(x, y):
    """The net of the second inner layer around a via, None near a border."""
    at = Point(x, y).buffer(0.3)
    for net, area in reversed(PLANES):
        if area.buffer(0.2).intersects(at):
            return net if area.contains(at) else None
    return GND


# Signals with fast edges.
FAST = re.compile(r"PSRAM_.*|CARD_(CLK|CMD|D\d)|SD_.*|.*MCLK.*|.*BCLK|.*LRCLK|I2S_.*|AUDIO_.*|FLASH_.*")
RETURN = 1.5                    # so far at most from their vias to a ground via, if there is room


# --- Copper laid by hand -------------------------------------------------------

def beside(points, offset):
    """The line that keeps an offset from another one, to its left as you walk (y points down)."""
    line = LineString(points).parallel_offset(abs(offset), "right" if offset > 0 else "left", join_style=2)
    path = [(x, y) for x, y in line.coords]
    return path if math.dist(path[0], points[0]) < math.dist(path[-1], points[0]) else path[::-1]


class Copper:
    """Tracks, vias and areas that the design depends on. Locked."""

    def __init__(self, board):
        self.b = board

    def points(self, path):
        return [self.b.at(p) if isinstance(p, str) else p for p in path]

    def f(self, net, width, *path):
        self.b.track(net, F, width, self.points(path))

    def back(self, net, width, *path):
        self.b.track(net, B, width, self.points(path))

    def via(self, net, *places, size=0.45):
        for x, y in self.points(places):
            self.b.via(net, x, y, size)

    def area(self, net, *corners, layer=F):
        """A solid area with straight edges: a rectangle from two corners, or a polygon."""
        if len(corners) == 2:
            (x0, y0), (x1, y1) = corners
            corners = (x0, y0), (x1, y0), (x1, y1), (x0, y1)
        self.b.zone(net, layer, corners, priority=5)

    def lay(self):
        self.usb()
        self.input_switch()
        self.buck("U102", V5, V3, "FB_3V3", "SW_3V3", "R130")
        self.buck("U103", V5, V0, "FB_0V9", "SW_0V9", "R150")
        self.core_supplies()
        self.crystal()
        self.other_supplies()
        self.card_supply()
        self.analogue_supply()
        self.core_load()
        self.short_signals()
        self.far_from_their_plane()
        self.plane_vias()

    # --- USB

    def usb(self):
        """ST's figure 6 (DS4260 page 6): the lines run through U107. Both pads of a line at J2
        are joined, D- in front and D+ by a bridge of 1 mm on the back. From U107 to U1 the pair
        keeps 0.25 mm width and 0.15 mm distance, 90 ohm over the ground 0.21 mm below."""
        a6, b6, a7, b7 = (self.b.at(f"J2.{n}") for n in ("A6", "B6", "A7", "B7"))
        dp, dm = "USB_CONN_DP", "USB_CONN_DM"
        y = 8.37
        self.f(dp, 0.15, a6, (a6[0], y))
        self.f(dp, 0.15, b6, (b6[0], y))
        self.via(dp, (a6[0], y), (b6[0], y))
        self.back(dp, 0.15, (a6[0], y), (b6[0], y))
        self.f(dp, 0.2, (b6[0], y), (b6[0], 9.2), (21.05, 9.4), "U107.3")
        self.f(dm, 0.15, a7, (a7[0], 8.75), (a7[0] + 0.2, 8.95), (b7[0], 8.95))
        self.f(dm, 0.15, b7, (b7[0], 8.95))
        self.f(dm, 0.2, (b7[0], 8.95), (b7[0], 9.2), (22.95, 9.4), "U107.1")
        self.f(GND, 0.25, "U107.2", (22.0, 9.48))
        self.via(GND, (22.0, 9.48))
        self.f(V5, 0.3, "U107.5", (22.0, 13.75))
        self.via(V5, (22.0, 13.75))
        middle = [(22, 15.2), (22, 20.6), (27.6, 26.2), (40.6, 26.2), (42.6, 28.2), (42.6, 34.9)]
        for net, side, pin, first in (("USB_DP", -0.2, "U1.60", 21.05), ("USB_DM", 0.2, "U1.59", 22.95)):
            path = beside(middle, side)
            self.f(net, 0.25, (first, 12.64), (first, 14.25), (path[0][0], 14.25 + abs(first - path[0][0])),
                   *path[1:], pin)
        # Ground beside the pair would lower its impedance.
        self.b.no_pour.append(LineString(middle[:-1] + [(42.6, 33.6)]).buffer(0.33 + 0.5, cap_style=2, join_style=2))
        # VBUS on both sides of J2, joined on the back.
        for x in (19.6, 24.4):
            self.f("VBUS", 0.5, (x, 7.4), (x, 8.6))
        self.via("VBUS", (24.4, 8.55), (25.1, 8.8), size=0.6)
        self.f("VBUS", 0.5, (24.4, 8.55), (25.1, 8.8))

    # --- Power

    def input_switch(self):
        """TI's figure 52 (SLVSCE1C page 30), turned by 180 degrees: IN at the top right, its
        capacitors and clamp at the right with ground below, OUT at the top left."""
        self.area("VBUS", (15.6, 10.1), (18.2, 10.1), (19.2, 7.9), (19.95, 7.9), (19.95, 18.5), (13.3, 18.0),
                  (13.3, 17.2), (18.6, 17.2), (18.6, 13.0), (15.6, 13.0))
        self.via("VBUS", (19.5, 9.6), (19.5, 10.4), size=0.6)
        self.back("VBUS", 1.0, (24.75, 8.7), (23.3, 10.6), (20.7, 10.6), (19.5, 10.0))
        self.area(V5, (4.9, 11.6), (7.1, 11.6), (7.1, 16.6), (9.9, 16.6), (9.9, 18.1), (4.9, 18.1))
        for x in (5.4, 6.65):                   # far enough apart to leave the ground layer whole
            for y in (14.4, 15.65, 16.9):
                self.via(V5, (x, y), size=0.6)
        self.f("VBUS", 0.5, (19.2, 17.8), (19.2, 24.55), "TP100.1")       # the bench supply's way in, up to 1 A
        for y in (14.7, 15.5, 16.3):            # the clamp's surge goes to ground here
            self.f(GND, 0.6, (17.0, y), (15.95, y))
            self.via(GND, (15.95, y), size=0.6)

    def buck(self, chip, vin, vout, fb, sw, r_top):
        """TI's figure 8-25 (SLUSEG9E page 18): VIN from the lower left, C1 with its ground up,
        ground under the chip, the choke above, C2 at the right, the divider below FB. The
        divider's upper end and the sense line of the supervisor start at C2, on the back."""
        x, y = PLACES[chip][:2]

        def at(*points):
            return [(x + dx, y + dy) for dx, dy in points]
        self.area(vin, *at((-5.0, -1.55), (-0.52, -1.55), (-0.52, -0.55), (-2.2, -0.55), (-2.2, 0.6), (-5.0, 0.6)))
        self.via(vin, *at((-4.55, -1.15), (-4.55, 0.15), (-3.25, 0.15)), size=0.6)
        self.area(sw, *at((0.2, -5.9), (2.05, -5.9), (2.05, -3.0), (1.75, -0.7), (0.52, -0.7), (0.52, -3.0), (0.2, -3.4)))
        self.area(vout, *at((5.0, -5.95), (7.95, -5.95), (7.95, -0.5), (4.4, -0.5), (4.4, -1.55), (5.0, -2.05)))
        self.via(vout, *at((7.55, -5.4), (7.55, -4.1), (7.55, -2.8), (7.55, -1.5), (6.25, -2.4)), size=0.6)
        # Ground: from C1 above VIN to the chip's pin 2, and from there to C2.
        self.area(GND, *at((-4.9, -3.4), (-0.1, -3.4), (0.3, -3.0), (0.3, -0.33), (4.0, -0.33), (6.0, 0.4), (6.0, 1.5),
                           (2.1, 1.5), (2.1, 0.33), (0.3, 0.33), (0.3, 0.9), (-0.3, 0.9), (-0.3, -1.75), (-2.0, -2.2), (-4.9, -2.2)))
        self.via(GND, *at((0, -0.45), (0, 0.15), (-1.3, -2.7), (-1.95, -2.7), (-4.55, -2.7), (2.5, 0.05), (3.2, 0.05),
                          (2.5, 0.7), (3.2, 0.7), (3.9, 0.7)))
        low = "R131" if chip == "U102" else "R151"
        self.f(fb, 0.2, f"{chip}.6", f"{low}.1", f"{r_top}.2")
        self.f(GND, 0.4, f"{low}.2", (x + 1.25, y + 2.6))
        self.via(GND, (x + 1.25, y + 2.6))
        end, start = (x + 1.3, y + 4.2), (x + 6.5, y - 0.95)
        self.f(vout, 0.3, f"{r_top}.1", end)
        self.via(vout, start, end)
        if chip == "U102":
            self.back(vout, 0.25, start, (start[0], end[1] - 0.6), (start[0] - 0.6, end[1]), end)
        else:                                   # R164 of the supervisor joins at the same via
            sense = (31.45, 60.4)
            self.back(vout, 0.25, start, (start[0], 59.35), sense, (30.45, end[1]), end)
            self.via(vout, sense)
            self.f(vout, 0.25, sense, "R164.1")

    # --- U1

    def u1(self, side, along, out):
        return at_u1(side, along, out)[:2]

    def core_supplies(self):
        """A capacitor outside every supply pin of U1. The current enters between them: a via to the
        supply's area, 0.1 mm or more from the pads, and one to ground behind the capacitor."""
        pins = {"right": ((5, "C200"), (10, "C201"), (11, "C202"), (14, "C203"), (17, "C204"), (18, "C205")),
                "top": ((35, "C206"), (39, "C207"), (45, "C208"), (50, "C209"), (54, "C210"), (56, "C211"),
                        (61, "C212"), (62, "C213")),
                "left": ((68, "C214"), (72, "C215"), (85, "C216"), (89, "C217"), (95, "C218")),
                "bottom": ((104, None), (105, "C220"), (106, "C221"), (109, "C222"), (113, "C223"), (121, "C224"))}
        for side, row in pins.items():
            for pin, cap in row:
                x, y = self.b.at(f"U1.{pin}")
                along = x - X if side in ("top", "bottom") else y - Y
                net = self.b.net_of(f"U1.{pin}")
                first = self.u1(side, along, 8.72)
                if cap:
                    cx, cy = self.b.at(f"{cap}.1")
                    to = cx - X if side in ("top", "bottom") else cy - Y
                if pin == 35:                           # XIN passes beside it
                    first = self.u1("top", 5.25, 8.8)
                if pin == 18:                           # LRCLK, BCLK and MCLK leave between it and C205
                    self.f(net, 0.2, "U1.18", first)
                    self.f(net, 0.25, "C205.1", self.u1("right", to, 8.76))
                    self.via(net, first, self.u1("right", to, 8.76))
                elif net == V0 or pin in (35, 56):
                    self.f(net, 0.2, f"U1.{pin}", self.u1(side, along, 8.45), first)
                    if pin != 105:
                        self.via(net, first)
                    if cap:
                        self.f(net, 0.25, first, f"{cap}.1")
                elif pin == 61:
                    self.f(net, 0.15, "U1.61", self.u1("top", along, 8.85), self.u1("top", -5.8, 9.65), "C212.1")
                    self.f(net, 0.3, "C212.1", (40.15, 32.4))
                    self.via(net, (40.15, 32.4))
                elif pin == 62:
                    self.f(net, 0.15, "U1.62", self.u1("top", along, 8.85), (40.72, 33.77), (39.9, 33.77), "C213.1")
                    self.f(net, 0.3, "C213.1", (38.4, 33.4))
                    self.via(net, (38.4, 33.4))
                else:
                    outside = self.u1(side, to, 9.82)
                    if pin == 17:                       # round the via of pin 18
                        self.f(net, 0.15, "U1.17", self.u1(side, -0.17, 8.5), self.u1(side, -0.17, 9.0),
                               self.u1(side, -0.99, 9.82), outside)
                    else:
                        self.f(net, 0.2, f"U1.{pin}", self.u1(side, along, 8.42), outside)
                    self.via(net, outside)
                    self.f(net, 0.3, outside, f"{cap}.1")
        self.f(V0, 0.25, self.u1("bottom", -3.4, 8.72), self.u1("bottom", -2.6, 8.72))
        self.f(V0, 0.3, "C219.1", self.u1("bottom", -7.2, 9.0))
        self.via(V0, self.u1("bottom", -7.2, 9.0))
        for n in (*range(200, 225), 243):
            ref = f"C{n}"
            (x1, y1), (x2, y2) = self.b.at(f"{ref}.1"), self.b.at(f"{ref}.2")
            step = 0.81 / math.dist((x1, y1), (x2, y2))
            x, y = x2 + (x2 - x1) * step, y2 + (y2 - y1) * step
            if ref in ("C208", "C209"):                 # past the pads of FB200 and C242
                x += -0.2 if ref == "C208" else 0.25
            self.f(GND, 0.4, f"{ref}.2", (x, y))
            self.via(GND, (x, y))
        # PLL supply: from the area at C208 through FB200 to C243 at pin 41; its ground is pin 42.
        self.f(V0, 0.2, "FB200.1", (49.25, 31.2), (49.25, 33.7), "C208.1")
        self.f("+0V9_PLL", 0.2, "FB200.2", (50.75, 31.2), (50.75, 33.6), "C243.1")
        self.f("+0V9_PLL", 0.2, "C243.1", "U1.41")
        # Ground pins, inwards.
        for pin, side, out in ((42, "top", 6.1), (24, "right", 6.1), (27, "right", 6.1), (30, "right", 6.1)):
            x, y = self.b.at(f"U1.{pin}")
            at = self.u1(side, x - X if side == "top" else y - Y, out)
            self.f(GND, 0.2, f"U1.{pin}", at)
            self.via(GND, at)

    def crystal(self):
        """Short, on one side, over whole ground, nothing between."""
        self.f("XIN", 0.12, "U1.34", (52.8, 34.8), (52.9, 34.7), (53.55, 34.7), (53.72, 34.53))
        self.f("XIN", 0.15, (53.72, 34.53), (53.72, 29.2))
        self.f("XIN", 0.2, "C250.1", (53.4, 28.95))
        self.f("XIN", 0.15, "R200.1", (53.72, 32.0))
        self.f("XOUT", 0.12, "U1.33", (53.2, 35.05), (53.29, 34.96), (53.75, 34.96), (54.73, 33.98), "R200.2")
        self.f("XOUT", 0.15, "R200.2", (59.9, 33.98), "R201.1")
        self.f("XTAL_OUT", 0.2, "R201.2", (63.2, 34.12), (68.2, 34.12), "C251.1")
        self.f("XTAL_OUT", 0.2, "C251.1", (69.1, 29.2))

    def other_supplies(self):
        """The 1.8 V regulator: input from C120, output through C242 into its area."""
        self.f(V3, 0.5, "C120.1", "U104.1")
        self.f(V1, 0.5, "U104.5", "C242.1")
        self.via(V1, (47.6, 30.0), (47.6, 29.3))
        self.f(V1, 0.5, "C242.1", (47.6, 30.0), (47.6, 29.3))
        self.f(V1, 0.3, (47.6, 29.3), (47.6, 28.0), "C121.1")
        # NCP164/D page 7: the output capacitors of U105 at its pin, on short wide copper.
        self.b.zone(V3A, F, [(124.45, 47.7), (126.35, 47.7), (126.35, 46.95), (127.25, 46.95), (127.25, 48.45),
                             (127.45, 48.45), (127.45, 49.9), (126.4, 49.9), (126.4, 48.4), (124.45, 48.4)], priority=5)

    def card_supply(self):
        """From the switch U304 to its capacitor C311, and on the back below the card's lines to
        C312 at the socket: up to 0.57 A."""
        self.f("+3V3_CARD", 0.6, "U304.6", "C311.1")
        self.f("+3V3_CARD", 0.6, (26.3, 45.65), (26.3, 43.85))
        self.via("+3V3_CARD", (26.3, 44.65), (26.3, 43.85), size=0.6)
        self.back("+3V3_CARD", 0.8, (26.3, 44.65), (26.3, 43.85), (25.45, 43.0), (19.0, 43.0), (17.42, 41.42), (17.42, 39.62))
        self.via("+3V3_CARD", (17.42, 39.62), (17.42, 40.18))
        self.f("+3V3_CARD", 0.6, "J12.4", "C312.1")

    def analogue_supply(self):
        """+5V from its area to FB100, on the back below the serial audio; then C140 and U105."""
        x = 115.0
        self.area(V5, (114.65, 48.25), (116.0, 49.6))
        self.via(V5, (x, 48.6), (x, 49.25), size=0.6)
        self.back(V5, 1.0, (x, 48.6), (x, 62.4))
        self.back(V5, 1.0, (114.6, 62.4), (115.4, 62.4))
        self.via(V5, (114.6, 62.4), (115.4, 62.4), size=0.6)
        self.b.zone("+5V_A", F, [(117.1, 47.45), (122.3, 47.45), (123.5, 47.8), (123.5, 48.3), (121.6, 48.3), (121.6, 49.9),
                                 (120.7, 49.9), (120.7, 48.25), (117.9, 48.25), (117.9, 49.6), (117.1, 49.6)], priority=5)

    def core_load(self):
        """R152, which empties +0V9 at switch-off. Its ground via is one that stitch would set here anyway."""
        self.f(V0, 0.5, "R152.1", (36.5, 55.36))
        self.via(V0, (36.5, 55.36), size=0.6)
        self.f(GND, 0.5, "R152.2", (38.0, 58.0))
        self.via(GND, (38.0, 58.0))

    def short_signals(self):
        """U100's soft start and current limit (SLVSCE1C page 30), the discharge of +5V, U304's limit, and the reset as far
        as the debug header: down inside U1's pins, on the back between the rear capacitors' vias."""
        self.f("SOFT_START", 0.2, "U100.2", (15.0, 20.14), (16.23, 21.37), "C102.1")
        self.f("ILIM", 0.2, "U100.7", "R110.1")
        self.f("BLEED_R", 0.5, "Q100.3", (4.35, 13.2), (4.35, 11.0), (9.1, 11.0), (9.66, 11.56), "R118.2")
        self.f("CARD_ILIM", 0.2, "U304.5", (26.6, 46.6), (27.6, 47.6), "R311.1")
        self.f("RST_N", 0.15, "U1.38", (51.2, 37.15))
        self.via("RST_N", (51.2, 37.15), (50.75, 23.14))
        self.back("RST_N", 0.15, (51.2, 37.15), (51.45, 36.9), (51.45, 33.4), (50.75, 32.7), (50.75, 23.14))
        self.f("RST_N", 0.2, "J200.10", (51.3, 23.14), (51.76, 22.68), "R166.2")

    def far_from_their_plane(self):
        """Supply pads that stand over another area than their own."""
        self.f(V1, 0.5, "D102.2", (37.55, 32.55), (38.4, 33.4))
        self.f(V1, 0.3, "J200.1", (46.4, 18.06), (46.4, 24.2))
        self.via(V1, (46.4, 24.2))
        self.back(V1, 0.3, (46.4, 24.2), (46.4, 28.1), (47.6, 29.3))
        self.f(V3, 0.3, "TP102.1", (4.5, 49.3), (14.9, 49.3))
        self.via(V3, (14.9, 49.3))
        self.f(V3, 0.3, "Q101.1", (20.9, 27.65), "Q102.1")
        self.via(V3, (15.72, 72.0))
        self.f(V3, 0.3, "R132.1", (15.72, 72.0))
        self.back(V3, 0.25, (15.72, 72.0), (16.92, 73.2), (18.4, 73.2), (19.7, 71.9), (19.7, 57.0), (19.55, 55.7))
        self.f(V5, 0.3, "U106.8", (35.17, 69.8), "C150.1", (35.3, 71.2), (35.3, 72.2))
        self.via(V5, (35.3, 72.2))
        self.via(V5, (24.0, 15.2))                      # towards U502.5, clear of the USB pair
        self.f(V5, 0.3, (24.0, 15.2), (29.05, 15.2), (29.35, 14.9))
        self.f(V3, 0.2, "U403.30", (93.4, 43.85))       # into the tongue of +3V3 at the codec
        self.via(V3, (93.4, 43.85))


    DONE = {GND: {"U1", "D100", "U107", "U102", "U103", "C110", "C111", "C130", "C131", "R131", "R151", "C243", "U403.33", "R152",
                  *(f"C{n}" for n in range(200, 225))},
            V5: {"FB100", "U106", "C150", "U107", "C110", "C130", "U102", "U103"}, V3: {"TP102", "Q101", "R132", "U403.30", "U1", "L100", "C111", "R130", "U104"},
            V0: {"U1", "L101", "C131", "R150", "R164", "FB200", "C240.1", "R152"}, V1: {"D102.2", "J200", "U1", "C242", "C121", "U104"}, V3A: set()}

    def plane_vias(self):
        """A via beside every other pad of a supply or ground. What has none in reach stays for the router."""
        space = Space(self.b)
        waiting = []
        for fp in sorted(self.b.board.GetFootprints(), key=lambda f: f.GetReference()):
            ref = fp.GetReference()
            for pad in fp.Pads():
                net, name = pad.GetNetname(), f"{ref}.{pad.GetNumber()}"
                if pad.GetDrillSize().x or not pad.IsOnLayer(F) or net not in self.DONE \
                        or {ref, name} & self.DONE[net] or ref[0] == "C" and 200 <= int(ref[1:]) < 225:
                    continue
                shape = pad_shape(pad, F)
                x, y = ToMM(pad.GetPosition().x), ToMM(pad.GetPosition().y)
                x0, y0, x1, y1 = shape.bounds
                width = max(0.2, min(0.5, x1 - x0, y1 - y0))
                size = 0.6 if ref[0] in "LUD" and min(x1 - x0, y1 - y0) > 0.5 else 0.45
                spots = []
                for step in range(5, 36):
                    for turn in range(0, 360, 15):
                        a = step / 10
                        spots.append((a + (turn % 90 > 0) * 0.12, x + a * math.cos(math.radians(turn)),
                                      y + a * math.sin(math.radians(turn))))
                spots.sort()
                for width, (_, vx, vy) in ((w, spot) for w in (width, 0.3) for spot in spots if w <= width):
                    vx, vy = round(vx, 3), round(vy, 3)
                    if (net == GND or plane_at(vx, vy) == net) and space.via_fits(net, vx, vy, size) \
                            and space.track_fits(net, F, width, (x, y), (vx, vy), pad=shape):
                        self.via(net, (vx, vy), size=size)
                        self.f(net, width, (x, y), (vx, vy))
                        at = Point(vx, vy)
                        space.add(net, (F, B), at.buffer(size / 2), at.buffer(0.15 if size == 0.6 else 0.1))
                        space.add(net, (F,), LineString([(x, y), (vx, vy)]).buffer(width / 2))
                        break
                else:
                    waiting.append(f"{name} {net}")
        print(f"without a via: {', '.join(waiting)}")


    def stitch(self):
        """Ground vias: one beside every fast via, for the current that returns in the planes, and
        so many that every part of the ground on the outer layers is held often. After load_routes."""
        space = Space(self.b)
        grounds = [Point(ToMM(v.GetPosition().x), ToMM(v.GetPosition().y)) for v in self.b.board.GetTracks()
                   if isinstance(v, pcbnew.PCB_VIA) and v.GetNetname() == GND]
        grounds += [Point(ToMM(p.GetPosition().x), ToMM(p.GetPosition().y)) for fp in self.b.board.GetFootprints()
                    for p in fp.Pads() if p.GetNetname() == GND and p.HasHole()]
        spots = sorted((math.hypot(x, y) / 10, x / 10, y / 10) for x in range(-25, 26) for y in range(-25, 26))

        def add(x, y, near, far):
            """At the first free place between two distances from a point."""
            for away, dx, dy in spots:
                at = round(x + dx, 3), round(y + dy, 3)
                if near <= away < far and space.via_fits(GND, *at, gap=0.2):
                    self.via(GND, at)
                    space.add(GND, (F, B), Point(at).buffer(0.225), Point(at).buffer(0.1))
                    grounds.append(Point(at))
                    return True
            return False
        fast = sorted({(ToMM(v.GetPosition().x), ToMM(v.GetPosition().y)) for v in self.b.board.GetTracks()
                       if isinstance(v, pcbnew.PCB_VIA) and FAST.fullmatch(v.GetNetname())})
        alone = [at for at in fast if all(g.distance(Point(at)) >= RETURN for g in grounds) and not add(*at, 0.55, 2.5)]
        print(f"fast vias without a ground via: {', '.join(f'({x:.2f}, {y:.2f})' for x, y in alone) or 'none'}")
        for x in range(2, WIDTH, 4):
            for y in range(2, HEIGHT, 4):
                if all(g.distance(Point(x, y)) >= 3 for g in grounds):
                    add(x, y, 0, 1.5)


# --- Free space ----------------------------------------------------------------

GAP = 0.125                 # 0.12 mm and a little for rounding


class Space:
    """Where a track or a via still fits."""

    def __init__(self, board):
        self.copper, self.holes, self.solder, self.closed = {}, {}, {}, []
        for fp in board.board.GetFootprints():
            for pad in fp.Pads():
                if not pad.IsOnCopperLayer() and not pad.HasHole():
                    continue
                drill = ToMM(pad.GetDrillSize().x)
                shape = pad_shape(pad, F)
                at = Point(ToMM(pad.GetPosition().x), ToMM(pad.GetPosition().y))
                self.add(pad.GetNetname() or "none", (F, B) if drill else (F,), shape,
                         at.buffer(ToMM(max(pad.GetDrillSize())) / 2) if drill else None)
                if not drill:
                    for square in self.squares(shape):
                        self.solder.setdefault(square, []).append(shape)
            corners = next((c for name, c in METAL.items() if name in fp.GetFPIDAsString()), None)
            if corners:
                self.closed.append(board.of(fp, corners))
        for hole in HOLES:
            self.closed.append(Point(hole["x"], hole["y"]).buffer(CLEAR[hole["d"]] + 0.1))
        for item in board.board.GetTracks():
            a, b = item.GetStart(), item.GetEnd()
            a, b = (ToMM(a.x), ToMM(a.y)), (ToMM(b.x), ToMM(b.y))
            if isinstance(item, pcbnew.PCB_VIA):
                self.add(item.GetNetname(), (F, B), Point(a).buffer(ToMM(item.GetWidth(F)) / 2),
                         Point(a).buffer(ToMM(item.GetDrillValue()) / 2))
            else:
                self.add(item.GetNetname(), (item.GetLayer(),),
                         LineString([a, b]).buffer(ToMM(item.GetWidth()) / 2))
        for zone in board.board.Zones():
            if zone.GetLayer() in (F, B) and not zone.GetIsRuleArea():
                line = zone.Outline().Outline(0)
                self.add(zone.GetNetname(), (zone.GetLayer(),), Polygon(
                    [(ToMM(line.CPoint(n).x), ToMM(line.CPoint(n).y)) for n in range(line.PointCount())]))

    def add(self, net, layers, shape, hole=None):
        for layer in layers:
            for square in self.squares(shape):
                self.copper.setdefault((layer, *square), []).append((net, shape))
        if hole:
            for square in self.squares(hole):
                self.holes.setdefault(square, []).append(hole)

    @staticmethod
    def squares(shape, more=0.0):
        a, b, c, d = shape.bounds
        x0, y0, x1, y1 = (int(v // 4) for v in (a - more, b - more, c + more, d + more))
        return [(x, y) for x in range(x0, x1 + 1) for y in range(y0, y1 + 1)]

    def fits(self, net, layer, shape, gap):
        return not any(other != net and area.distance(shape) < gap
                       for square in self.squares(shape, gap)
                       for other, area in self.copper.get((layer, *square), []))

    def own_hole(self, net, hole):
        """Whether a hole belongs to a via or pad of the net."""
        return any(other == net and area.contains(hole) for square in self.squares(hole)
                   for other, area in self.copper.get((F, *square), []))

    def near_holes(self, shape):
        return [hole for square in self.squares(shape, 0.5) for hole in self.holes.get(square, [])]

    def track_fits(self, net, layer, width, a, b, gap=GAP, pad=Polygon()):
        """pad: where the track starts; what lies inside it adds no copper."""
        line = LineString([a, b]).buffer(width / 2)
        return self.fits(net, layer, line, gap) and (net == GND or not any(c.intersects(line) for c in self.closed)) \
            and not any(h.distance(line.difference(pad)) < 0.205 and not self.own_hole(net, h) for h in self.near_holes(line))

    def via_fits(self, net, x, y, size=0.45, gap=GAP):
        at, drill = Point(x, y), 0.2 if size < 0.6 else 0.3
        if not (0.8 < x < WIDTH - 0.8 and 0.8 < y < HEIGHT - 0.8):
            return False
        if any(area.distance(at) < size / 2 for area in self.closed):
            return False
        if any(pad.distance(at) < drill / 2 + 0.11 for square in self.squares(at, 0.3) for pad in self.solder.get(square, [])):
            return False
        if any(h.distance(at) < max(drill / 2 + 0.26, size / 2 + 0.205) for h in self.near_holes(at.buffer(size / 2))):
            return False
        return all(self.fits(net, layer, at.buffer(size / 2), gap) for layer in (F, B))


# Metal bodies in the footprint's own frame, as x0, y0, x1, y1: only ground may lie under them.
METAL = {"USB4105": (-4.47, -3.1, 4.47, 3.675), "NRJ6HF": (-7.35, -2.09, 16.95, 13.66),
         "SJ1-3535": (-4, -1.2, 4.2, 12.8), "DM3AT": (-6.925, -7.1, 6.925, 8.325),
         "HC49": (-5.7, -2.4, 5.7, 2.4), "IHLP": (-1.4, -2.6, 1.4, 2.6), "EG1224": (-2.9, -2, 10.9, 4.5)}


# --- Silkscreen --------------------------------------------------------------

PLUS = ("C440", "C441")                 # + at pad 1
CATHODE = ("D100", "D102", "D407", "D501")      # K at pad 1


class Silkscreen:
    """A dot at pin 1 of every chip and header, + and K where a part has a polarity, and the
    references: each beside its part, clear of pads, other text and the bodies of parts."""

    def __init__(self, board):
        self.b = board
        self.closed, self.yards, self.hulls = [], {}, {}        # taken, courtyards, rectangles round the pads
        self.pads = [(fp.GetReference(), p.GetNumber(), pad_shape(p, F)) for fp in board.board.GetFootprints()
                     for p in fp.Pads() if p.GetNumber() and p.IsOnLayer(F)]
        for fp in board.board.GetFootprints():
            ref = fp.GetReference()
            for pad in fp.Pads():
                if pad.IsOnLayer(pcbnew.F_Mask):
                    self.closed.append(pad_shape(pad, F).buffer(0.15))
            for item in fp.GraphicalItems():
                if item.GetLayer() == pcbnew.F_SilkS:
                    self.closed.append(self.box_of(item).buffer(0.1))
            yard = self.box_of(fp.GetCourtyard(F)) if fp.GetCourtyard(F).OutlineCount() else None
            if ref.startswith("H"):
                self.closed.append(Point(ToMM(fp.GetPosition().x), ToMM(fp.GetPosition().y)).buffer(3.5))
            elif yard:
                self.yards[ref] = yard
                self.hulls[ref] = box(*unary_union([pad_shape(p, F) for p in fp.Pads()]).bounds)
                if yard.area > 9 and not ref.startswith("TP"):
                    self.closed.append(yard.buffer(-0.25))
        self.closed.append(box(0, -9, WIDTH, 0.4))

    @staticmethod
    def box_of(item):
        area = item.BBox() if isinstance(item, pcbnew.SHAPE_POLY_SET) else item.GetBoundingBox()
        return box(*(ToMM(v) for v in (area.GetLeft(), area.GetTop(), area.GetRight(), area.GetBottom())))

    def free(self, area):
        return box(0.4, 0.4, WIDTH - 0.4, HEIGHT - 0.4).contains(area) \
            and not any(area.intersects(other) for other in self.closed)

    def write(self, item, x, y, angle, size=0.8):
        item.SetTextSize(VECTOR2I_MM(size, size))
        item.SetTextThickness(FromMM(max(0.12, size * 0.15)))
        item.SetTextAngleDegrees(angle)
        item.SetPosition(VECTOR2I_MM(round(x, 2), round(y, 2)))
        drawn = pcbnew.SHAPE_POLY_SET()         # its own bounding box is half as high again
        item.TransformShapeToPolygon(drawn, pcbnew.F_SilkS, 0, 5000, pcbnew.ERROR_INSIDE)
        return self.box_of(drawn).buffer(0.06, join_style=2)

    def text(self, words, size, spots, angle=0):
        item = pcbnew.PCB_TEXT(self.b.board)
        item.SetText(words)
        item.SetLayer(pcbnew.F_SilkS)
        for x, y in spots:
            area = self.write(item, x, y, angle, size)
            if self.free(area):
                self.closed.append(area)
                self.b.board.Add(item)
                return
        sys.exit(f"no room for the text {words!r}")

    def dot(self, ref):
        """A dot outside pad 1, away from the middle of the part."""
        fp = self.b.footprint(ref)
        pads = {p.GetNumber(): p for p in fp.Pads() if p.IsOnLayer(F)}
        one = pads["1"]
        shapes = {n: pad_shape(p, F) for n, p in pads.items()}
        x, y = ToMM(one.GetPosition().x), ToMM(one.GetPosition().y)
        spots = []
        others = [shape for part, _, shape in self.pads if part != ref and shape.distance(Point(x, y)) < 4]
        for turn in range(0, 360, 15):
            for r in (0.75, 0.9, 1.05, 1.2, 1.4, 1.6, 1.8):
                at = Point(x + r * math.cos(math.radians(turn)), y + r * math.sin(math.radians(turn)))
                gaps = {n: shape.distance(at) for n, shape in shapes.items()}
                if 0.4 <= gaps["1"] < 1.25 and gaps["1"] < min(g for n, g in gaps.items() if n != "1") - 0.1:
                    astray = any(p.distance(at) < gaps["1"] - 0.02 for p in others)
                    inside = self.yards[ref].buffer(-0.6).contains(at)
                    spots.append((astray, inside, gaps["1"], at.x, at.y))
        bodies = self.closed
        for *_, px, py in sorted(spots):
            area = Point(px, py).buffer(0.27)
            if not any(area.intersects(other) for other in bodies if other.area < 30 or not other.equals(self.yards[ref].buffer(-0.25))):
                item = pcbnew.PCB_SHAPE(self.b.board, pcbnew.SHAPE_T_CIRCLE)
                item.SetCenter(VECTOR2I_MM(round(px, 2), round(py, 2)))
                item.SetEnd(VECTOR2I_MM(round(px, 2) + 0.2, round(py, 2)))
                item.SetWidth(FromMM(0.1))
                item.SetFilled(True)
                item.SetLayer(pcbnew.F_SilkS)
                self.b.board.Add(item)
                self.closed.append(area)
                return
        sys.exit(f"no room for the dot of {ref}")

    def sign(self, ref, words):
        """Beside pad 1, as near as there is room."""
        one, two = (self.b.at(f"{ref}.{n}") for n in (1, 2))
        length = math.dist(one, two)
        ux, uy = (one[0] - two[0]) / length, (one[1] - two[1]) / length
        steps = [(a, s) for a in (0.0, 0.5, -0.5, -0.8, -1.2, 1.5, 2.0, 2.4, 2.8, 3.2)
                 for s in (0, 1.4, -1.4, 1.7, -1.7, 2.1, -2.1, 2.6, -2.6, 3.3, -3.3, 4.2, -4.2)]
        spots = [(one[0] + ux * a - uy * s, one[1] + uy * a + ux * s) for a, s in sorted(steps, key=lambda at: math.hypot(*at))]
        near = [(shape, (part, number) != (ref, "1")) for part, number, shape in self.pads if shape.distance(Point(one)) < 10]
        self.text(words, 1.0, [at for at in spots if not min((shape.distance(Point(at)), other) for shape, other in near)[1]])

    def draw(self):
        for fp in self.b.board.GetFootprints():
            ref = fp.GetReference()
            if ref.startswith("U") or ref in ("J1", "J200"):
                self.dot(ref)
        for ref in PLUS:
            self.sign(ref, "+")
        for ref in CATHODE:
            self.sign(ref, "K")
        self.references()
        self.text("paraSample main", 1.5, [(90, 65)])
        self.text("rev A", 1.5, [(90, 68)])

    def references(self):
        """Parts with the fewest free places first. One without a place may push others away."""
        fields, places, taken = {}, {}, {}
        for fp in self.b.board.GetFootprints():
            ref, item = fp.GetReference(), fp.Reference()
            if ref.startswith("H"):
                continue
            item.SetLayer(pcbnew.F_SilkS)
            item.SetVisible(True)
            item.SetKeepUpright(False)
            fields[ref], places[ref] = item, self.places_of(ref, item)

        def in_the_way(area):
            a, b, c, d = area.bounds
            return [r for r, (_, other) in taken.items()
                    if other.bounds[0] < c and a < other.bounds[2] and other.bounds[1] < d and b < other.bounds[3]]

        def settle(ref, depth):
            tries[0] -= 1
            if tries[0] < 0:
                return False
            for place, area in places[ref]:
                if not in_the_way(area):
                    taken[ref] = place, area
                    return True
            if depth:
                for place, area in places[ref]:
                    before, moved = dict(taken), in_the_way(area)
                    if len(moved) > 2:
                        continue
                    for other in moved:
                        del taken[other]
                    taken[ref] = place, area
                    if all(settle(other, depth - 1) for other in moved):
                        return True
                    taken.clear()
                    taken.update(before)
            return False
        order = sorted(places, key=lambda r: (len(places[r]), r))
        tries = [len(order)]
        lost = [ref for ref in order if not settle(ref, 0)]
        for ref in lost[:]:
            tries[0] = 300
            if settle(ref, 3):
                lost.remove(ref)
        for ref, item in fields.items():
            if ref in taken:
                self.write(item, *taken[ref][0])
                self.closed.append(taken[ref][1])
            else:
                item.SetVisible(False)
        if lost:
            print(f"no room for the references {' '.join(sorted(lost))}")

    def places_of(self, ref, item):
        """Free places for a reference, the best first: close by and nearest to its own part."""
        own = self.yards[ref]
        x0, y0, x1, y1 = own.bounds
        cx, cy = (x0 + x1) / 2, (y0 + y1) / 2
        found = []
        for angle in (0, 90):
            a, b, c, d = self.write(item, 0, 0, angle).bounds
            w, h = c - a, d - b
            if own.area > 30:
                found += [(0, cx + dx, cy + dy, angle) for dx, dy in ((0, 0), (0, 2), (0, -2), (2, 0), (-2, 0))]
            for gap in (-0.3, -0.15, 0.0, 0.3, 0.7, 1.2):
                for slide in (0, 0.4, -0.4, 0.8, -0.8, 1.3, -1.3, 2, -2):
                    cost = 1 + gap + abs(slide) + (angle > 0) * 0.3
                    found += [(cost, cx + slide, y0 - h / 2 - gap, angle), (cost, cx + slide, y1 + h / 2 + gap, angle),
                              (cost, x1 + w / 2 + gap, cy + slide, angle), (cost, x0 - w / 2 - gap, cy + slide, angle)]
        result = []
        body = own.buffer(-0.25)
        drawn = {angle: self.write(item, 0, 0, angle).bounds for angle in (0, 90)}
        near = own.buffer(6)
        closed = [o for o in self.closed if o.intersects(near)]
        others = [hull for r, hull in self.hulls.items() if r != ref and hull.intersects(near)]
        board = box(0.4, 0.4, WIDTH - 0.4, HEIGHT - 0.4)
        for cost, x, y, angle in sorted(found):
            a, b, c, d = drawn[angle]
            area = box(x + a, y + b, x + c, y + d)
            if cost == 0:
                good = own.contains(area) and board.contains(area) and not any(area.intersects(o) for o in closed if not o.equals(body))
            else:
                mine = self.hulls[ref].distance(area)
                good = board.contains(area) and not any(area.intersects(o) for o in closed) \
                    and all(hull.distance(area) >= mine + 0.03 for hull in others)
            if good:
                result.append(((x, y, angle), area))
                if len(result) == 60:
                    break
        return result


# --- Board -------------------------------------------------------------------

def netlist():
    """Parts and nets of the schematic, through kicad-cli."""
    with tempfile.TemporaryDirectory() as folder:
        out = Path(folder) / "main.xml"
        subprocess.run([KCLI, "sch", "export", "netlist", "--format", "kicadxml",
                        "-o", str(out), str(SCHEMATIC)], check=True, capture_output=True)
        tree = ET.parse(out)
    parts = {comp.get("ref"): comp for comp in tree.iter("comp")}
    nets = {}
    for net in tree.iter("net"):
        for node in net.iter("node"):
            name = net.get("name")
            if name.startswith("unconnected-"):         # pin names with a slash, as KiCad writes them on boards
                name = name.replace("/", "{slash}")
            nets[node.get("ref"), node.get("pin")] = (name, node)
    return parts, nets


def write_project():
    """Design rules of the plan. KiCad reads them from the project file."""
    def net_class(name, priority, width, via=0.45, drill=0.2):
        return {"name": name, "clearance": 0.12, "track_width": width, "via_diameter": via, "via_drill": drill,
                "priority": priority}
    classes = [net_class("Default", 2147483647, 0.15), net_class("Supply", 0, 0.3, 0.6, 0.3),
               {**net_class("USB", 1, 0.25), "diff_pair_width": 0.25, "diff_pair_gap": 0.15}]
    patterns = [{"netclass": "Supply", "pattern": net}
                for net in (GND, V5, V3, V1, V0, V3A, "VBUS", "+5V_A", "+3V3_CARD", "AMP_POS", "AMP_NEG*")]
    patterns += [{"netclass": "USB", "pattern": "USB_D?"}]
    rules = {"min_clearance": 0.12, "min_track_width": 0.12, "min_via_diameter": 0.45,
             "min_through_hole_diameter": 0.2, "min_via_annular_width": 0.1,
             "min_copper_edge_clearance": 0.3,
             "min_hole_clearance": 0.2,          # J2 has a rule of its own below
             "min_resolved_spokes": 1,           # every ground pad has a via of its own
             "min_hole_to_hole": 0.25, "min_text_height": 0.8, "min_text_thickness": 0.12}
    PROJECT.write_text(json.dumps({
        # Jacks stand over the edge, and the maker cuts their outline there.
        "board": {"design_settings": {"rules": rules, "rule_severities": {"silk_edge_clearance": "ignore"}}},
        "meta": {"filename": PROJECT.name, "version": 3},
        "net_settings": {"classes": classes, "meta": {"version": 4},
                         "netclass_patterns": patterns}}, indent=2) + "\n",
        encoding="utf-8", newline="\n")
    RULES.write_text("""(version 1)

# GCT draws the outer pads of J2 0.175 mm from its pegs.
(rule "pegs of J2"
  (constraint hole_clearance (min 0.17mm))
  (condition "A.memberOfFootprint('J2') && B.memberOfFootprint('J2')"))
""", encoding="utf-8", newline="\n")


def write_routes(rows):
    rows = sorted({tuple(row) for row in rows})
    ROUTES.write_text("[\n" + ",\n".join(json.dumps(row) for row in rows) + "\n]\n",
                      encoding="utf-8", newline="\n")


def key(item):
    """A track or via as a row of routes.json."""
    a, b = item.GetStart(), item.GetEnd()
    a, b = [(round(ToMM(p.x), 3), round(ToMM(p.y), 3)) for p in (a, b)]
    if isinstance(item, pcbnew.PCB_VIA):
        return item.GetNetname(), "via", round(ToMM(item.GetWidth(F)), 3), *a
    a, b = sorted((a, b))
    return item.GetNetname(), "F" if item.GetLayer() == F else "B", round(ToMM(item.GetWidth()), 3), *a, *b


class Board:
    def __init__(self):
        pcbnew.KIID.SeedGenerator(172075)       # the same ids, so the same file, every time
        self.board = pcbnew.CreateEmptyBoard()
        self.parts, self.pin_nets = netlist()
        self.board.SetCopperLayerCount(4)
        settings = self.board.GetDesignSettings()
        settings.SetBoardThickness(FromMM(MECHANICAL["thickness"]))
        settings.m_TrackMinWidth = FromMM(0.12)
        settings.m_MinClearance = FromMM(0.12)
        settings.m_ViasMinSize = FromMM(0.45)
        settings.m_MinThroughDrill = FromMM(0.2)
        settings.SetAuxOrigin(VECTOR2I_MM(0, HEIGHT))
        block = self.board.GetTitleBlock()
        block.SetTitle("paraSample main")
        block.SetRevision("A")
        self.nets = {}
        self.no_pour = []

    def net(self, name):
        if name not in self.nets:
            item = pcbnew.NETINFO_ITEM(self.board, name)
            self.board.Add(item)
            self.nets[name] = item
        return self.nets[name]

    # --- Parts

    def add_part(self, ref, x, y, angle):
        comp = self.parts[ref]
        library, name = comp.findtext("footprint").split(":")
        fp = pcbnew.FootprintLoad(str(self.library / f"{library}.pretty"), name)
        fp.SetFPID(pcbnew.LIB_ID(library, name))
        fp.SetReference(ref)
        fp.SetValue(comp.findtext("value"))
        self.board.Add(fp)
        for field in comp.iter("field"):
            key, value = field.get("name"), field.text or ""
            if key != "Footprint":
                fp.SetField(key, value)
                fp.GetField(key).SetVisible(False)
        fp.SetPath(pcbnew.KIID_PATH("/" + comp.findtext("tstamps")))
        fp.SetSheetname("/")
        fp.SetSheetfile(SCHEMATIC.name)
        flags = {p.get("name") for p in comp.iter("property")}
        fp.SetExcludedFromBOM("exclude_from_bom" in flags)
        fp.SetDNP("dnp" in flags)
        fp.SetOrientationDegrees(angle)
        dx, dy = self.anchor(fp, name) if ref in FIXED else (0, 0)
        fp.SetPosition(VECTOR2I_MM(round(x - dx, 4), round(y - dy, 4)))
        for pad in fp.Pads():
            if (ref, pad.GetNumber()) in self.pin_nets:
                net, node = self.pin_nets[ref, pad.GetNumber()]
                pad.SetNet(self.net(net))
                pad.SetPinFunction(node.get("pinfunction") or "")
                pad.SetPinType(node.get("pintype") or "")
        return fp

    def add_hole(self, ref, x, y, drill):
        """Holes belong to the case, so the schematic does not have them."""
        name = f"MountingHole_{drill}mm"
        fp = pcbnew.FootprintLoad(str(ROOT / "hardware/lib/parasample_main.pretty"), name)
        fp.SetFPID(pcbnew.LIB_ID("parasample_main", name))
        fp.SetReference(ref)
        fp.SetPosition(VECTOR2I_MM(x, y))
        self.board.Add(fp)

    @staticmethod
    def anchor(fp, name):
        """Where the exported point (tools/export_mech.py) of a part at (0, 0) lies."""
        axis = footprint_axis(name)
        if axis:
            turn = fp.GetOrientation().AsRadians()
            return (axis[0] * math.cos(turn) + axis[1] * math.sin(turn),
                    axis[1] * math.cos(turn) - axis[0] * math.sin(turn))
        xs, ys = zip(*(pad.GetPosition() for pad in fp.Pads()))
        return ToMM((min(xs) + max(xs)) / 2), ToMM((min(ys) + max(ys)) / 2)

    def copy_footprints(self, folder):
        """KiCad reads a whole library to load one part, so give it only what is used."""
        self.library = Path(folder)
        for footprint in {comp.findtext("footprint") for comp in self.parts.values()}:
            library, name = footprint.split(":")
            source = ROOT / "hardware/lib" if library == "parasample_main" else FOOTPRINTS
            target = self.library / f"{library}.pretty"
            target.mkdir(exist_ok=True)
            shutil.copy(source / f"{library}.pretty" / f"{name}.kicad_mod", target)

    def place(self):
        with tempfile.TemporaryDirectory() as folder:
            self.copy_footprints(folder)
            for ref in FIXED:
                item = MECHANICAL["items"][ref]
                self.add_part(ref, item["x"], item["y"], item["rot"])
            for n, hole in enumerate(HOLES, 1):
                self.add_hole(f"H{n}", hole["x"], hole["y"], hole["d"])
            for ref, (x, y, angle) in sorted(PLACES.items()):
                self.add_part(ref, round(x, 3), round(y, 3), angle)
        placed = {fp.GetReference() for fp in self.board.GetFootprints() if not fp.IsBoardOnly()}
        if placed != set(self.parts):
            sys.exit(f"not placed: {sorted(set(self.parts) - placed)}")

    def at(self, name):
        """Middle of a pin, 'U1.5'. Of an exposed pad with vias, the pad."""
        ref, number = name.split(".")
        pads = [p for p in self.footprint(ref).Pads() if p.GetNumber() == number]
        pad = max(pads, key=lambda p: p.GetBoundingBox().GetWidth())
        return ToMM(pad.GetPosition().x), ToMM(pad.GetPosition().y)

    def net_of(self, name):
        ref, number = name.split(".")
        return self.pin_nets[ref, number][0]

    @staticmethod
    def of(fp, corners):
        """A rectangle of a footprint's own frame, on the board."""
        x0, y0, x1, y1 = corners
        turn, x, y = fp.GetOrientation().AsRadians(), ToMM(fp.GetPosition().x), ToMM(fp.GetPosition().y)
        c, s = math.cos(turn), math.sin(turn)
        return Polygon([(x + a * c + b * s, y + b * c - a * s) for a, b in ((x0, y0), (x1, y0), (x1, y1), (x0, y1))])

    def footprint(self, ref):
        return self.board.FindFootprintByReference(ref)

    # --- Copper

    def track(self, net, layer, width, points):
        for a, b in zip(points, points[1:]):
            if math.dist(a, b) < 0.001:
                continue
            item = pcbnew.PCB_TRACK(self.board)
            item.SetStart(VECTOR2I_MM(*(round(v, 4) for v in a)))
            item.SetEnd(VECTOR2I_MM(*(round(v, 4) for v in b)))
            item.SetWidth(FromMM(width))
            item.SetLayer(layer)
            item.SetNet(self.net(net))
            item.SetLocked(True)
            self.board.Add(item)

    def via(self, net, x, y, size=0.45):
        item = pcbnew.PCB_VIA(self.board)
        item.SetPosition(VECTOR2I_MM(round(x, 4), round(y, 4)))
        item.SetWidth(FromMM(size))
        item.SetDrill(FromMM(0.2 if size < 0.6 else 0.3))
        item.SetNet(self.net(net))
        item.SetLocked(True)
        self.board.Add(item)

    def zone(self, net, layer, points, priority=1, solid=True):
        item = pcbnew.ZONE(self.board)
        item.SetLayer(layer)
        item.SetNet(self.net(net))
        item.Outline().NewOutline()
        for x, y in points:
            item.Outline().Append(VECTOR2I_MM(x, y))
        item.SetLocalClearance(FromMM(0.15 if solid else 0.2))
        item.SetMinThickness(FromMM(0.2))
        item.SetThermalReliefGap(FromMM(0.25))
        item.SetThermalReliefSpokeWidth(FromMM(0.35))
        item.SetPadConnection(pcbnew.ZONE_CONNECTION_FULL if solid else pcbnew.ZONE_CONNECTION_THERMAL)
        item.SetIslandRemovalMode(pcbnew.ISLAND_REMOVAL_MODE_ALWAYS)
        item.SetAssignedPriority(priority)
        self.board.Add(item)

    def load_routes(self):
        """What router.py has laid: [net, F, B or via, width, points]."""
        if ROUTES.exists():
            for net, layer, width, *at in json.loads(ROUTES.read_text(encoding="utf-8")):
                if layer == "via":
                    self.via(net, *at, size=width)
                else:
                    self.track(net, F if layer == "F" else B, width, [at[:2], at[2:]])

    def planes(self):
        """The inner layers."""
        for ref in ("C110", "C130", "D100"):    # solid ground: the regulators' loops, the surge path
            for pad in self.footprint(ref).Pads():
                pad.SetLocalZoneConnection(pcbnew.ZONE_CONNECTION_FULL)
        whole = list(box(0.5, 0.5, WIDTH - 0.5, HEIGHT - 0.5).exterior.coords)[:-1]
        self.zone(GND, IN1, whole, solid=False)
        self.zone(GND, IN2, whole, priority=0, solid=False)
        for n, (net, area) in enumerate(PLANES, 1):
            for part in getattr(area, "geoms", [area]):
                self.zone(net, IN2, list(part.exterior.coords)[:-1], priority=n, solid=False)

    def pour_ground(self):
        """Ground on both outer layers, none under screw heads and posts."""
        for hole in HOLES:
            for layer in (F, B):
                self.keep_out(Point(hole["x"], hole["y"]).buffer(CLEAR[hole["d"]]), layer)
        for area in self.no_pour:
            self.keep_out(area, F, tracks=False)
        for layer in (F, B):
            self.zone(GND, layer, list(box(0.5, 0.5, WIDTH - 0.5, HEIGHT - 0.5).exterior.coords)[:-1],
                      priority=0, solid=False)

    def keep_out(self, area, layer, tracks=True):
        item = pcbnew.ZONE(self.board)
        item.SetIsRuleArea(True)
        item.SetLayer(layer)
        item.SetDoNotAllowZoneFills(True)
        item.SetDoNotAllowTracks(tracks)
        item.SetDoNotAllowVias(tracks)
        item.SetDoNotAllowPads(False)
        item.SetDoNotAllowFootprints(False)
        item.Outline().NewOutline()
        for x, y in list(area.exterior.coords)[:-1]:
            item.Outline().Append(VECTOR2I_MM(x, y))
        self.board.Add(item)

    def fill(self):
        self.board.BuildConnectivity()          # so that islands without a pad are dropped
        pcbnew.ZONE_FILLER(self.board).Fill(self.board.Zones())

    def outline(self):
        shape = pcbnew.PCB_SHAPE(self.board, pcbnew.SHAPE_T_RECT)
        shape.SetStart(VECTOR2I_MM(0, 0))
        shape.SetEnd(VECTOR2I_MM(WIDTH, HEIGHT))
        shape.SetLayer(pcbnew.Edge_Cuts)
        shape.SetWidth(FromMM(0.1))
        self.board.Add(shape)

    def save(self, path=BOARD):
        pcbnew.SaveBoard(str(path), self.board, True)       # leaves the project alone
        # KiCad's Python cannot describe the stack, so it goes into the file as text.
        words = path.read_text(encoding="utf-8")
        if words.count("\t(setup\n") != 1:
            sys.exit("the board file has another layout than expected")
        path.write_text(words.replace("\t(setup\n", "\t(setup\n" + stackup()), encoding="utf-8", newline="\n")


def stackup():
    """Usual 1.6 mm stack of the low-cost makers: 1 oz outside, 0.5 oz inside, 7628 prepreg."""
    mask = '(type "{} Solder Mask") (color "Green") (thickness 0.015)'
    glass = '(type "{}") (thickness {}) (material "FR4") (epsilon_r {}) (loss_tangent 0.02)'
    rows = [("F.SilkS", '(type "Top Silk Screen") (color "White")'), ("F.Mask", mask.format("Top")),
            ("F.Cu", '(type "copper") (thickness 0.035)'), ("dielectric 1", glass.format("prepreg", 0.21, 4.4)),
            ("In1.Cu", '(type "copper") (thickness 0.0152)'), ("dielectric 2", glass.format("core", 1.065, 4.6)),
            ("In2.Cu", '(type "copper") (thickness 0.0152)'), ("dielectric 3", glass.format("prepreg", 0.21, 4.4)),
            ("B.Cu", '(type "copper") (thickness 0.035)'), ("B.Mask", mask.format("Bottom")),
            ("B.SilkS", '(type "Bottom Silk Screen") (color "White")')]
    return "\t\t(stackup\n" + "".join(f'\t\t\t(layer "{name}" {what})\n' for name, what in rows) \
        + '\t\t\t(copper_finish "ENIG")\n\t\t\t(dielectric_constraints no)\n\t\t)\n'


def main(argv):
    output = Path(argv[argv.index("--output") + 1]) if "--output" in argv else BOARD
    board = Board()
    board.outline()
    board.place()
    if "place" not in argv:
        copper = Copper(board)
        copper.lay()
        board.load_routes()
        copper.stitch()
        board.planes()
        board.pour_ground()
        board.fill()
    Silkscreen(board).draw()
    if output == BOARD:
        write_project()
    board.save(output)


if __name__ == "__main__":
    main(sys.argv[1:])
