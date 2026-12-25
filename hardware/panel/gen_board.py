"""Build the panel board from the schematic.

    KPY hardware/panel/gen_board.py              # panel.kicad_pcb from the scripts and routes.json
    KPY hardware/panel/gen_board.py place        # placement only, no copper
    KPY hardware/panel/gen_board.py --output PATH    # another file, the project is left alone

KPY is the Python that comes with KiCad. Millimetres, y down, origin at the top left
corner of the board seen from the front, for both sides. Positions of controls, holes
and J1 come from mechanical.json, everything else is placed here. routes.json holds the
signals laid by router.py. See README.md.
"""
import json
import math
import os
import shutil
import subprocess
import sys
import tempfile
import xml.etree.ElementTree as ET
from pathlib import Path

import pcbnew
from pcbnew import FromMM, ToMM, VECTOR2I_MM
from shapely import STRtree
from shapely.geometry import LineString, MultiPolygon, Point, Polygon, box
from shapely.ops import unary_union

HERE = Path(__file__).resolve().parent
ROOT = HERE.parents[1]
sys.path.insert(0, str(ROOT))

BOARD = HERE / "panel.kicad_pcb"
PROJECT = HERE / "panel.kicad_pro"
SCHEMATIC = HERE / "panel.kicad_sch"
ROUTES = HERE / "routes.json"
MECHANICAL = json.loads((HERE / "mechanical.json").read_text(encoding="utf-8"))
KCLI = os.environ.get("KCLI", "C:/Program Files/KiCad/10.0/bin/kicad-cli.exe")
FOOTPRINTS = Path(os.environ.get(
    "KICAD10_FOOTPRINT_DIR", "C:/Program Files/KiCad/10.0/share/kicad/footprints"))

F, B = pcbnew.F_Cu, pcbnew.B_Cu
IN1, IN2 = pcbnew.In1_Cu, pcbnew.In2_Cu        # unbroken ground, supplies
V5, V5_LED, V3, V3A, V1, GND = "+5V", "+5V_LED", "+3V3", "+3V3A", "+1V1", "GND"
WIDTH, HEIGHT = MECHANICAL["outline"]
CONTROLS = MECHANICAL["items"]
HOLES = MECHANICAL["holes"]
SHAFT = {"RV": (7.5, 2.5), "EN": (7.5, 2.5)}    # shaft in the footprint's own frame

SWITCH = {n: (CONTROLS[f"SW{n}"]["x"], CONTROLS[f"SW{n}"]["y"]) for n in range(1, 33)}
LED = {n: (CONTROLS[f"LED{n}"]["x"], CONTROLS[f"LED{n}"]["y"]) for n in range(1, 50)}


# --- Placement ---------------------------------------------------------------
# Reference: (x, y, angle) of the footprint's origin, all on the back unless listed
# in FRONT. Angle 0 has pad 1 of a two-pin part at the left as seen from the front,
# 90 at the bottom, 180 at the right, 270 at the top.

FRONT = {"D33"}
SCREW = 3.5         # no copper on the outer layers within this distance of a screw's centre

PLACES = {
    "U1": (149.5, 69.5, 180),
    # Core regulator, above the chip's pins 61 to 65.
    "L1": (146.5, 60.7, 180), "C22": (146.5, 63.38, 180), "C23": (146.5, 62.44, 180),
    "C24": (144.05, 62.88, 270), "C18": (142.84, 63.3, 270), "R2": (144.05, 60.85, 270),
    # Its other supply pins.
    "C19": (149.11, 62.0, 90), "C20": (150.66, 60.55, 90), "C21": (154.6, 61.4, 90),
    "C7": (157.4, 67.0, 0), "C8": (157.4, 69.6, 0), "C9": (157.8, 72.2, 0),
    "C10": (154.4, 78.15, 270), "C11": (151.6, 78.1, 270),
    "C93": (148.75, 76.05, 270), "C12": (146.75, 77.1, 180),
    "C13": (141.675, 74.0, 180), "C25": (140.6, 76.1, 180),
    "C14": (141.675, 72.4, 180), "C15": (141.675, 70.9, 180),
    "C16": (141.2, 67.2, 180), "C17": (141.675, 65.7, 180),
    "C6": (137.9, 67.1, 180), "R1": (134.0, 66.5, 0),
    # Crystal.
    "Y1": (149.05, 80.0, 270), "R3": (146.2, 79.45, 270),
    "C26": (152.4, 80.4, 0), "C27": (144.6, 81.75, 180),
    # Flash.
    "U2": (154.8, 54.6, 90), "C28": (159.4, 51.0, 0),
    "R4": (160.3, 57.4, 0), "R5": (160.3, 59.0, 0),
    # Resistors at the chip's other pins.
    "R10": (137.6, 69.1, 0), "R9": (137.6, 70.65, 0), "R57": (137.6, 72.2, 0), "R58": (137.6, 73.75, 0),
    "R59": (159.6, 60.9, 180),
    "R60": (140.8, 78.3, 0), "R61": (140.8, 79.85, 0), "R6": (140.8, 81.4, 0),
    "R7": (146.3, 55.6, 0), "R8": (146.3, 54.0, 0), "TP11": (143.0, 54.9, 0), "TP12": (143.0, 51.8, 0),
    "R11": (136.6, 77.5, 0), "D33": (143.6, 77.4, 0),
    "J3": (141.9, 90.0, 90),
    # 3.3 V regulator.
    "U4": (166.5, 67.9, 0), "C3": (160.75, 67.8, 270), "C4": (162.9, 63.3, 0), "C5": (160.75, 71.35, 270),
    # Power input and LED supply.
    "D34": (165.3, 104.6, 180), "C1": (165.0, 114.2, 0), "C2": (165.0, 129.3, 0),
    "U5": (134.9, 91.6, 180), "C39": (131.9, 91.0, 270), "R40": (130.7, 93.6, 180),
    # Screen.
    "C29": (87.0, 49.6, 0), "C30": (87.0, 47.6, 0), "C94": (87.0, 45.4, 0),
    "R62": (95.3, 30.2, 0), "R63": (95.3, 40.4, 0), "R64": (95.3, 15.0, 0),
    # Pad multiplexer.
    "U3": (68.0, 43.0, 270), "C31": (59.2, 47.6, 90),
    # Knobs and encoder.
    "C32": (103.0, 28.4, 270), "C33": (128.0, 28.4, 270), "C34": (153.0, 28.4, 270), "C35": (103.0, 56.4, 270),
    "C36": (122.3, 54.0, 180), "R29": (122.3, 55.6, 180),
    "C37": (133.7, 54.0, 0), "R30": (133.7, 55.6, 0),
    "C38": (133.7, 39.0, 0), "R31": (133.7, 37.4, 0),
    # Sub pad.
    "C56": (157.0, 43.9, 0), "C90": (157.3, 41.6, 0), "R28": (164.9, 46.0, 90),
    # Test points.
    "TP1": (161.5, 98.0, 0), "TP2": (163.3, 74.0, 0), "TP3": (133.6, 63.2, 0), "TP4": (143.6, 84.5, 0),
    "TP5": (130.6, 74.6, 0), "TP6": (156.0, 113.0, 0), "TP7": (153.3, 113.0, 0), "TP8": (150.6, 113.0, 0),
    "TP9": (129.2, 96.9, 0), "TP10": (147.9, 113.0, 0), "TP13": (170.0, 98.0, 0),
}


def spread():
    """The parts that repeat: beside pads, buttons, LEDs and the multiplexer."""
    places = {}
    for n in range(1, 17):                       # 100 nF at the pad LEDs
        x, y = LED[n]
        places[f"C{39 + n}"] = (x + 3.975, y - 2.2, 0)
    places["C89"] = (LED[1][0] + 7.5, LED[1][1] - 1.9, 0)
    for n in range(18, 50):                      # 100 nF at the button LEDs
        x, y = LED[n]
        places[f"C{39 + n}"] = (x + 2.7, y - 1.6, 0)
    for n, (x, y) in SWITCH.items():             # matrix diodes, cathode left
        places[f"D{n}"] = (x, y + 5.0, 0) if n < 25 else (x, y + 1.6, 0)
    for n in range(16):                          # 1k at the multiplexer, 10k behind it
        ux, uy, _ = PLACES["U3"]
        step = 1.6
        if n < 8:
            x = ux - 1.27 + (3.5 - n) * step
            places[f"R{41 + n}"] = (x, uy - 7.6, 270)
            places[f"R{12 + n}"] = (x, uy - 10.7, 90)
        else:
            x = ux - 1.27 + (n - 11.5) * step
            places[f"R{41 + n}"] = (x, uy + 7.6, 90)
            places[f"R{12 + n}"] = (x, uy + 10.7, 270)
    for n in range(8):                           # column pull-ups
        places[f"R{32 + n}"] = (121.2 + 1.5 * (n % 4), 66.5 + 3.2 * (n // 4), 90)
    places.update({"C91": (141.6, 157.0, 0), "C92": (162.0, 55.0, 0)})
    places.update({"C87": (138.6, 63.9, 0), "C88": (159.9, 62.9, 0),
                   "C59": (163.2, 78.6, 180), "C79": (148.6, 183.2, 180),
                   "C63": (137.98, 110.9, 0), "C64": (151.98, 110.9, 0),
                   "D1": (135.0, 88.6, 0), "D5": (149.0, 102.3, 0), "D6": (163.0, 100.9, 0),
                   "C58": (153.1, 81.95, 0),
                   "D31": (133.0, 70.6, 90), "D32": (158.5, 80.6, 0)})
    return places


# --- Supply areas on the second inner layer ----------------------------------
# +3V3 behind the screen and the chip, +5V_LED under pads and buttons, +5V around J1 and the big
# capacitors, and +1V1 from its regulator into the chip. At the right edge both 5 V pass the
# screw at 168.5, 76, and +5V runs from there round the flash to the screen's pin. Ground under the crystal, the chip's pad and the lines that pass the screw
# at 96, 108 on the back. Later ones cut earlier ones. None means no copper: under L1 and VREG_LX
# (RP2350 datasheet, figure 27: this is the next layer, as the parts sit on the back).

LX_CUT = Polygon([(145.1, 59.5), (147.9, 59.5), (147.9, 61.6), (147.15, 61.6), (147.15, 64.95),
                  (146.05, 64.95), (146.05, 62.4), (145.1, 61.8)])

PLANES = (
    (V3, box(0.6, 0.6, 171.4, 77.5)),
    (V5_LED, unary_union([box(0.6, 77.9, 171.4, 199.4), box(0.6, 61.2, 119.4, 78.0),
                          box(126.6, 61.2, 139.5, 78.0),
                          box(164.3, 71.7, 171.4, 78.0), box(168.7, 61.2, 171.4, 72.0)])),
    (V5, unary_union([box(155.4, 96.0, 163.0, 133.0), box(162.0, 102.4, 165.0, 106.8)])),
    (V5, box(170.35, 70.5, 171.42, 82.0)),
    (V5, unary_union([box(160.6, 46.4, 162.4, 62.1), box(149.0, 46.4, 162.4, 49.4),
                      box(90.0, 47.6, 150.0, 50.2), box(89.7, 46.9, 94.2, 50.2)])),
    (GND, box(143.9, 77.9, 150.7, 82.6)),
    (GND, box(89.4, 102.4, 102.8, 113.6)),
    (GND, box(147.6, 67.6, 151.4, 71.4)),
    (V1, box(147.55, 61.8, 149.75, 67.15)),
    (None, LX_CUT),
)


def plane_at(x, y):
    """The net of the second inner layer around a via, None near a border."""
    at = Point(x, y).buffer(0.45)
    for net, area in reversed(PLANES):
        if area.buffer(0.2).intersects(at):
            return net if area.contains(at) else None
    return None


# --- Copper laid by hand -------------------------------------------------------
# Locked, so that Freerouting works around it.

class Copper:
    """Tracks, vias and zones that the design depends on."""

    def __init__(self, board):
        self.b = board

    def at(self, name):
        ref, number = name.split(".")
        pads = [p for p in self.b.footprint(ref).Pads() if p.GetNumber() == number]
        return ToMM(pads[0].GetPosition().x), ToMM(pads[0].GetPosition().y)

    def points(self, path):
        return [self.at(p) if isinstance(p, str) else p for p in path]

    def f(self, net, width, *path):
        self.b.track(net, F, width, self.points(path))

    def back(self, net, width, *path):
        self.b.track(net, B, width, self.points(path))

    def via(self, net, *places):
        for x, y in self.points(places):
            self.b.via(net, x, y)

    def lay(self):
        self.regulator()
        self.chip_supplies()
        self.crystal_and_flash()
        self.power_input()
        self.led_supply()
        self.pad_leds()
        self.pad_lines()
        self.button_leds()
        self.switches()
        self.plane_vias()

    def regulator(self):
        """Raspberry Pi's layout, figure 4 of the hardware guide and 6.3.8.1 of the datasheet:
        chip, C22, C23, L1, with VREG_LX between the capacitors' pads. Seen from the back, with
        the chip below, the output loop runs anticlockwise and L1's dot is at the left."""
        self.back("VREG_LX", 0.25, "U1.63", (146.5, 62.0), (145.9, 61.4))
        # In from the supply area through the chip's side, as the guide does.
        self.back(V3, 0.25, "C22.1", (146.9, 63.6), (146.9, 65.5))
        self.back(V3, 0.4, (146.9, 65.5), (146.9, 66.2))
        self.via(V3, (146.9, 65.5), (146.9, 66.2))
        # One ground point, two vias side by side, no pour.
        self.back(GND, 0.25, "U1.62", (146.1, 63.6), "C22.2")
        self.back(GND, 0.4, "C22.2", "C23.2")
        self.back(GND, 0.4, (145.39, 62.95), (145.39, 62.35))
        self.back(GND, 0.4, "C22.2", (145.39, 62.95))
        self.back(GND, 0.4, "C23.2", (145.39, 62.35))
        self.via(GND, (145.39, 62.35), (145.39, 62.95))
        # +1V1 to the chip's ring through its area on the second inner layer; VREG_FB from C23.
        self.back(V1, 0.4, "L1.1", "C23.1")
        self.back(V1, 0.4, "C23.1", (148.0, 62.2))
        self.back(V1, 0.5, (147.35, 61.4), (148.0, 62.05), (148.0, 62.85))
        self.via(V1, (148.0, 62.2), (148.0, 62.85))
        self.back(V1, 0.2, (147.65, 62.3), (147.65, 63.7), (147.3, 64.05), "U1.65")
        self.via(V1, (148.6, 66.7), (149.3, 66.7))
        self.back(V1, 0.4, (148.6, 66.7), (148.6, 67.05))
        self.back(V1, 0.4, (149.3, 66.7), (149.3, 67.05))
        # The filter of VREG_AVDD, with a ground via of its own.
        self.back("VREG_AVDD", 0.2, "U1.61", (145.7, 64.25), (144.7, 63.25), (144.7, 62.7), "C24.1")
        self.back("VREG_AVDD", 0.25, "C24.1", "C18.1")
        self.back("VREG_AVDD", 0.25, "C24.1", "R2.2")
        self.back(GND, 0.4, "C24.2", (144.05, 64.2))
        self.via(GND, (144.05, 64.2))
        # USB_OTP_VDD and QSPI_IOVDD.
        self.back(V3, 0.3, "C19.1", (149.75, 62.3), "C20.1")
        self.back(V3, 0.2, "U1.68", (148.5, 63.6), (148.8, 63.2))
        self.back(V3, 0.2, "U1.69", (148.9, 63.0))
        self.back(GND, 0.4, (149.5, 60.1), "C19.2")
        self.via(GND, (149.5, 60.1), (159.15, 67.0), (159.15, 69.2), (158.6, 73.2))
        self.back(GND, 0.4, "C7.2", (159.15, 67.0))
        self.back(GND, 0.4, "C8.2", (159.15, 69.2))
        self.back(GND, 0.4, "C9.2", (158.6, 73.2))

    def chip_supplies(self):
        """Under the chip: a ring of +1V1 inside, arcs of +3V3 outside."""
        x, y = PLACES["U1"][:2]
        for dx in (-1.1, 0, 1.1):
            for dy in (-1.1, 0, 1.1):
                self.via(GND, (x + dx, y + dy))
        r = 2.45
        self.back(V1, 0.4, (x - r, y - r), (x + r, y - r), (x + r, y + r), (x - r, y + r), (x - r, y - r))
        self.back(V1, 0.2, "U1.10", (153.6, 69.3), (153.4, 69.5), (x + r, 69.5))
        self.back(V1, 0.2, "U1.32", (148.9, y + r))
        self.back(V1, 0.2, "U1.51", (x - r, 69.3))
        r = 3.55
        self.back(V3, 0.2, "U1.69", (148.9, y - r))
        self.back(V3, 0.4, (148.9, y - r), (151.7, y - r))
        self.back(V3, 0.2, "U1.76", (151.7, y - r))
        self.back(V3, 0.4, (152.1, y + r), (149.9, y + r))
        self.back(V3, 0.2, "U1.24", (152.1, y + r))
        self.back(V3, 0.2, "U1.29", (150.1, y + r))
        self.via(V3, (149.9, y + r), (147.9, y + r), (150.3, y - r))
        self.back(V3, 0.4, (147.9, y + r), (x - r, y + r), (x - r, 70.1))
        self.back(V3, 0.2, "U1.41", (x - r, 73.3), (x - r, y + r))
        self.back(V3, 0.2, "U1.50", (145.55, 69.7), (x - r, 70.1))
        # From the pins out to their capacitors.
        self.back(GND, 0.5, "C15.2", "C14.2")
        self.back(GND, 0.4, (140.9, 71.65), (139.5, 71.65))
        self.via(GND, (139.5, 71.65))
        self.back(V3, 0.2, "U1.60", (143.4, 65.7), "C17.1")
        self.back(V3A, 0.2, "U1.59", (143.7, 66.1), (142.6, 67.2), "C16.1")
        self.back(V1, 0.2, "U1.51", (143.75, 69.3), (142.45, 70.6), "C15.1")
        self.back(V3, 0.2, "U1.50", (144.0, 69.7), (143.4, 70.3), (143.4, 71.6), "C14.1")
        self.back("PAD_ADC", 0.15, "U1.49", (144.1, 70.1), (143.8, 70.4), (143.8, 72.5),
                  (143.1, 73.2), (139.0, 73.2), "R58.2")
        self.back(V3, 0.25, "U1.41", (143.75, 73.3), (143.05, 74.0), "C13.1")
        self.back(V3, 0.4, "C13.1", "C25.1")
        self.back(V3, 0.2, "U1.5", (155.3, 67.3), (155.6, 67.0), "C7.1")
        self.back(V1, 0.2, "U1.10", (155.3, 69.3), (155.6, 69.6), "C8.1")
        self.back(V3, 0.2, "U1.15", (155.3, 71.3), (156.2, 72.2), "C9.1")
        self.back(V3, 0.2, "U1.24", (152.1, 74.95), (154.4, 77.25), "C10.1")
        self.back(V3, 0.2, "U1.29", (150.1, 76.4), (151.0, 77.3), "C11.1")
        self.back(V3, 0.2, "U1.76", (151.7, 64.08), (153.4, 62.38), "C21.1")
        self.back(V1, 0.2, "U1.32", (148.9, 75.1), "C93.1")
        self.back(V1, 0.25, "C93.1", (147.9, 76.3), "C12.1")
        # The analogue supply, behind its 10 ohm.
        self.back(V3A, 0.2, "C16.1", (141.5, 66.447), (139.5, 66.447), "C6.1")
        self.back(V3A, 0.3, "C6.1", (138.5, 66.05), (135.3, 66.05), "R1.2")

    def crystal_and_flash(self):
        self.back("XIN", 0.2, "U1.30", (149.7, 78.0), "Y1.1")
        self.back("XIN", 0.2, "Y1.1", (150.4, 79.4), (151.4, 80.4), "C26.1")
        self.back("XOUT", 0.15, "U1.31", (149.3, 77.55), (149.0, 77.85), (146.5, 77.85), "R3.1")
        self.back("XTAL_OUT", 0.2, "R3.2", (147.0, 81.1), "Y1.3")
        self.back("XTAL_OUT", 0.2, "R3.2", (146.2, 81.0), "C27.1")
        # Six lines side by side: they bend one after the other to keep 0.15 mm apart.
        for k, (pin, net) in enumerate((("70", "SD3"), ("71", "SCLK"), ("72", "SD0"),
                                        ("73", "SD2"), ("74", "SD1"), ("75", "SS"))):
            x0, y0 = 149.3 + 0.4 * k, 63.85 + 0.03 * k
            x1 = 151.4 + 0.3 * k
            path = [f"U1.{pin}", (x0, y0), (x1, y0 - (x1 - x0))]
            path += {"SD3": [(x1, 49.65), (155.435, 49.65), "U2.7"],
                     "SCLK": [(x1, 49.95), (154.165, 49.95), "U2.6"],
                     "SD0": [(x1, 51.0), "U2.5"],
                     "SD2": [(x1, 59.3), (154.165, 59.3), "U2.3"],
                     "SD1": [(x1, 59.6), (155.435, 59.6), "U2.2"],
                     "SS": [(x1, 59.9), (156.705, 59.9), "U2.1"]}[net]
            self.back(f"QSPI_{net}", 0.15, *path)
        self.back("QSPI_SS", 0.2, "U2.1", (159.0, 58.2), "R4.1")
        self.back("QSPI_SS", 0.2, (159.0, 58.2), "R5.1")
        self.back(V3, 0.4, "U2.8", "C28.1")

    def power_input(self):
        self.b.zone(V5, B, [(156.7, 104.3), (164.4, 103.4), (164.4, 105.8), (161.6, 107.0),
                            (161.6, 109.0), (156.7, 109.0)])
        self.via(V5, (159.7, 104.6), (159.7, 105.5), (159.7, 106.7), (159.7, 107.6), (160.7, 107.6))
        for ref in ("C1", "C2"):
            x, y = self.at(f"{ref}.1")
            self.back(V5, 1.6, (x, y), (x - 2.4, y))
            self.via(V5, (x - 2.5, y + 0.5), (x - 2.5, y + 1.3), (x - 2.5, y + 2.1))
            self.back(V5, 1.0, (x - 2.4, y), (x - 2.4, y + 2.0))
        # To the 3.3 V regulator, at most 0.2 A: along the right edge, out of the way.
        self.back(V5, 0.5, "TP1.1", (163.1, 96.4), (170.3, 96.4), (171.0, 95.7), (171.0, 80.8))
        self.via(V5, (170.95, 81.5), (170.95, 80.8), (170.95, 71.7), (170.95, 71.0))    # below the screw's head
        self.back(V5, 0.5, (170.95, 71.7), (170.95, 71.0), (171.1, 70.85), (171.1, 65.2), (170.3, 64.4), (163.9, 64.4), "U4.3")
        self.via(V5, (160.4, 96.9), (159.6, 96.9))
        self.back(V5, 0.6, "TP1.1", (160.4, 96.9), (159.6, 96.9))
        self.back(V5, 0.6, (162.7, 65.5), (162.1, 64.7), "C4.1")
        self.back(V5, 0.8, "U4.3", (161.8, 65.8), "C3.1")
        self.back(V5, 0.6, "C4.1", (161.8, 62.4), (161.8, 60.7))     # and on to the screen
        self.via(V5, (161.8, 61.5), (161.8, 60.7))
        self.back(V3, 0.5, "U4.2", (161.92, 67.9), (161.92, 69.6), (161.12, 70.4), "C5.1")
        # The regulator's tab is its heat sink.
        self.b.zone(V3, F, [(162.8, 65.0), (170.4, 65.0), (170.4, 71.3), (162.8, 71.3)])
        self.via(V3, (167.9, 66.6), (167.9, 67.9), (167.9, 69.2), (164.9, 67.4), (164.9, 68.4))
        self.back(V3, 0.6, (167.9, 66.6), (167.9, 69.2))
        self.back(V3, 0.6, (167.9, 67.9), (169.5, 67.9))
        self.back(V3, 0.6, "U4.2", (164.9, 67.9))
        self.back(V3, 0.6, (164.9, 67.4), (164.9, 68.4))

    def led_supply(self):
        """+5V_LED: from D34 through eight vias into its area on the second inner layer. The
        few LEDs over the +3V3 area get a branch at the right: on that layer past the screw,
        then on the front."""
        net = V5_LED
        for layer in (F, B):                    # also D34's heat sink
            self.b.zone(net, layer, [(166.2 if layer == B else 168.4, 102.3), (171.4, 102.3),
                                     (171.4, 107.0), (166.2 if layer == B else 168.4, 107.0)])
        for x in (169.5, 170.7):
            for y in (102.9, 104.0, 105.1, 106.2):
                self.via(net, (x, y))
        # LED49, the flash side and the sub pad.
        self.via(net, (169.2, 62.8), (170.0, 62.8), (170.8, 62.8))
        self.f(net, 1.0, (170.8, 62.8), (157.0, 62.8))
        self.f(net, 0.5, (158.0, 62.8), "LED49.4")
        self.via(net, (157.7, 62.4), (157.7, 63.2), (156.9, 62.8))
        self.back(net, 1.0, (157.0, 62.8), "C88.1")
        self.f(net, 1.0, (166.0, 62.8), (166.0, 41.0), (165.0, 40.0), (163.9, 40.0))
        self.via(net, (163.9, 39.6), (163.9, 40.4), (164.7, 40.0))
        self.back(net, 1.0, (164.7, 40.0), (156.35, 40.0), "C90.1", "C56.1")
        self.back(net, 0.6, "C56.1", (154.75, 43.4))
        self.f(net, 1.0, (166.0, 52.8), (164.6, 52.8))
        self.via(net, (164.6, 52.4), (164.6, 53.2), (165.4, 52.8))
        self.back(net, 1.0, (165.4, 52.8), (161.05, 52.8), "C92.1")
        self.via(GND, (164.4, 56.3))
        self.back(GND, 0.4, "C92.2", (164.4, 56.3))
        # FX row and the button block: a via between each LED and its capacitor.
        for n in range(18, 49):
            x, y = LED[n]
            place = {20: (164.9, 78.9), 40: (150.6, 184.1), 19: (151.2, 81.6), 48: (138.5, 64.5)}.get(
                n, (x + 0.8, y - (1.5 if 24 <= n <= 26 else 2.0)))
            self.via(net, place)
            corner = {19: (151.2, 80.35), 20: (164.9, 79.85)}.get(n, place)
            self.f(net, 0.5, f"LED{n}.4", corner, place)
            self.back(net, 0.5, place, f"C{39 + n}.1")

    def pad_leds(self):
        """LEDs inside the force pads: four vias in the clear square, wiring on the back."""
        for n in range(1, 18):
            x, y = LED[n]
            dout = f"LED{n + 1}_DIN"
            for net, pin, dx, dy in ((dout, 1, -1.75, -2.6), (GND, 2, -1.75, 2.6),
                                     (f"LED{n}_DIN", 3, 1.75, 2.6), (V5_LED, 4, 1.75, -2.6)):
                self.via(net, (x + dx, y + dy))
                self.f(net, 0.4 if net in (GND, V5_LED) else 0.2, (x + dx, y + dy), f"LED{n}.{pin}")
        for row in range(4):
            first = 4 * row + 1
            y = LED[first][1]
            for n in range(first, first + 4):
                x = LED[n][0]
                self.back(V5_LED, 0.6, (x + 1.75, y - 2.6), f"C{39 + n}.1")
                if n < first + 3:
                    self.back(f"LED{n + 1}_DIN", 0.2, (x - 1.75, y - 2.6), (x - 1.75, y - 1.4),
                              (x - 0.35, y), (x + 5, y), (x + 8.6, y + 3.6), (x + 30.75, y + 3.6),
                              (x + 31.75, y + 2.6))
        x, y = LED[1]
        self.back(V5_LED, 0.8, "C40.1", (x + 3.2, y - 3.6), (x + 6.55, y - 3.6), "C89.1")
        # From the end of a row to the start of the next, round its left end, so that nothing
        # crosses.
        for n in (4, 8, 12):
            x, y = LED[n]
            left, top = LED[n + 1][0], LED[n + 1][1]
            self.back(f"LED{n + 1}_DIN", 0.2, (x - 1.75, y - 2.6), (x - 1.75, y - 1.4),
                      (x - 0.35, y), (x + 13.9, y), (x + 15.7, y + 1.8), (x + 15.7, top - 7.3),
                      (x + 14.2, top - 5.8), (left - 1.6, top - 5.8), (left - 2.8, top - 4.6),
                      (left - 2.8, top + 2.8), (left - 2.1, top + 3.5), (left + 0.85, top + 3.5),
                      (left + 1.75, top + 2.6))

    def pad_lines(self):
        """Sense lines up between the pads on the front, over whole ground, and round the
        3.5 mm circles that stay empty at the screws."""
        lanes = (12.75, 13.3, 13.85, 14.4)
        for column in range(4):
            x = LED[column + 1][0]
            for row in range(4):
                n = 4 * row + column + 1
                y = LED[n][1] - 6
                net, lane = f"PAD{n}_SENSE", x + lanes[row]
                path = [(x + 11.75, y), (lane, y)]
                if column == 0 and row == 3:            # past the hole at 36, 168
                    path = [(x + 11.75, y), (33.75, y), (33.75, 170.87), (32.38, 169.5), (32.38, 166.5), (lane, 163.48)]
                if column == 2 and row == 1:            # past the hole at 96, 108
                    path += [(lane, 111.42), (92.38, 109.5), (92.38, 106.5), (lane, 104.58)]
                if column == 2 and row == 2:            # no third way on the front: on the back
                    self.f(net, 0.2, *path, (lane, 112.8), (95.0, 112.6))
                    self.via(net, (95.0, 112.6), (95.0, 103.4))
                    self.back(net, 0.2, (95.0, 112.6), (95.0, 112.23), (92.3, 109.53), (92.3, 106.47),
                              (95.0, 103.77), (95.0, 103.4))
                    path = [(95.0, 103.4), (lane, 103.2)]
                if column == 2 and row == 3:
                    path += [(lane, 113.72), (99.62, 109.5), (99.62, 106.5), (lane, 102.28)]
                top = 79.6 - 0.55 * row
                if column == 0:
                    shift = 7.0
                    path += [(lane, 80.5), (lane + shift, 80.5 - shift), (lane + shift, 60.0)]
                elif column == 1:
                    path += [(lane, 60.0)]
                elif column == 2:
                    path += [(lane, 77.4), (lane - 5.2, 72.2), (lane - 5.2, 61.0)]
                else:
                    turn = 108.9 + 0.55 * row
                    path += [(lane, top + 0.5), (lane - 0.5, top), (turn + 0.5, top),
                             (turn, top - 0.5), (turn, 61.0)]
                self.f(net, 0.2, *path)
        # +3V3A for the left electrode of every pad.
        for column in range(4):
            x = LED[column + 1][0]
            lane = x - 13.4
            path = [(lane, 177.0), (lane, 80.0)]
            if column == 1:
                path = [(lane, 177.0), (lane, 171.59), (39.67, 169.52), (39.67, 166.48), (lane, 164.41), (lane, 80.0)]
            if column == 3:
                self.f(V3A, 0.3, (lane, 177.0), (lane, 112.9))
                self.via(V3A, (lane, 112.9), (lane, 103.1))
                self.back(V3A, 0.5, (lane, 112.9), (lane, 111.77), (99.8, 109.57), (99.8, 106.43),
                          (lane, 104.23), (lane, 103.1))
                path = [(lane, 103.1), (lane, 80.0)]
            self.f(V3A, 0.3, *path)
            self.via(V3A, (lane, 80.0))
            for row in range(4):
                y = LED[4 * row + 1][1] - 6
                self.f(V3A, 0.3, (lane, y), (x - 11.75, y))
        self.via(GND, (90.2, 108.0), (102.0, 108.0))    # of the ground under the two on the back
        self.back(V3A, 0.5, (7.6, 80.0), (97.6, 80.0))
        self.f(V3A, 0.3, (143.75, 46.0), (141.8, 46.0))
        self.f("PAD17_SENSE", 0.2, (162.25, 46.0), (163.6, 46.0))

    def button_leds(self):
        """The long way from the last button LED back to the FX row."""
        self.back("LED42_DIN", 0.2, (160.4, 185.35), (160.4, 197.2), (159.6, 198.0), (8.1, 198.0),
                  (7.12, 197.02), (7.12, 195.0), (5.9, 193.78), (5.9, 67.6), (6.75, 66.75), (12.4, 66.75))
        self.via("LED42_DIN", (160.4, 185.35), (12.4, 66.75))
        self.f("LED42_DIN", 0.2, "LED41.1", (160.4, 185.35))
        self.f("LED42_DIN", 0.2, (12.4, 66.75), (15.6, 66.75), "LED42.3")

    def switches(self):
        """Both pads of a contact are one net; KiCad does not count the link in the switch."""
        for n in SWITCH:
            for pin, y in ((1, -2.25), (2, 2.25)):
                net = self.b.pin_nets[f"SW{n}", str(pin)][0]
                x, cy = SWITCH[n]
                self.f(net, 0.25, (x - 3.98, cy + y), (x + 3.98, cy + y))

    def plane_vias(self):
        """A via beside every pad of a net with an inner layer. Ground pads without room for
        one share the via of a neighbour; supplies then stay for the router."""
        space = Space(self.b)
        done, waiting = [], []
        joined = {GND: {f"LED{n}" for n in range(1, 18)} | {"U1", "C7", "C8", "C9", "C14", "C15", "C19", "C22", "C23", "C24"},
                  V3: {"U1", "U4", "C5"}, V5: {"C1", "C2", "D34", "TP1"},
                  V5_LED: {f"C{n}" for n in range(40, 91)} | {"D34", "C92"} | {f"LED{n}" for n in LED}}
        for fp in sorted(self.b.board.GetFootprints(), key=lambda f: f.GetReference()):
            for pad in fp.Pads():
                net = pad.GetNetname()
                if pad.GetDrillSize().x or net not in joined or fp.GetReference() in joined[net]:
                    continue
                layer = B if fp.IsFlipped() else F
                x, y = ToMM(pad.GetPosition().x), ToMM(pad.GetPosition().y)
                if any(area.contains(Point(x, y)) for area in space.closed) or net != GND and plane_at(x, y) != net:
                    continue                    # under a force pad the pour holds it
                bounds = pad.GetBoundingBox()
                width = min(0.5, ToMM(min(bounds.GetWidth(), bounds.GetHeight())))
                spots = []
                for step in range(6, 41):
                    for turn in range(0, 360, 15):
                        r = step / 10
                        at = x + r * math.cos(math.radians(turn)), y + r * math.sin(math.radians(turn))
                        close = pad_shape(pad).distance(Point(at)) < 0.32
                        spots.append((r + (turn % 90 > 0) * 0.15 + close * 9, at))
                for _, at in sorted(spots):
                    if (net == GND or plane_at(*at) == net) and space.via_fits(net, *at) \
                            and space.track_fits(net, layer, width, (x, y), at):
                        self.b.via(net, *at)
                        self.b.track(net, layer, width, [(x, y), at])
                        space.add(net, (F, B), Point(at).buffer(0.3), Point(at).buffer(0.15))
                        space.add(net, (layer,), LineString([(x, y), at]).buffer(width / 2))
                        done += [(net, layer, at), (net, layer, (x, y))]
                        break
                else:
                    waiting.append((f"{fp.GetReference()}.{pad.GetNumber()}", net, layer, width, (x, y)))
        for name, net, layer, width, at in waiting:
            for _, to in sorted((math.dist(at, p), p) for other, side, p in done if (other, side) == (net, layer)):
                if math.dist(at, to) < 4 and space.track_fits(net, layer, width, at, to):
                    self.b.track(net, layer, width, [at, to])
                    space.add(net, (layer,), LineString([at, to]).buffer(width / 2))
                    done.append((net, layer, at))
                    break
            else:
                if net == GND:
                    sys.exit(f"no ground via within reach of {name}")


def pad_shape(pad):
    shape = pad.GetEffectivePolygon(pad.GetLayer() if pad.GetLayer() in (F, B) else F).Outline(0)
    return Polygon([(ToMM(shape.CPoint(n).x), ToMM(shape.CPoint(n).y))
                    for n in range(shape.PointCount())])


class Space:
    """What is free on the board, for vias that a script adds."""

    def __init__(self, board):
        self.copper, self.holes = {}, {}        # by squares of 4 mm, to keep the search short
        self.solder = {}                        # pads that a via's hole would drink from
        self.closed = []                        # no via here at all
        for fp in board.board.GetFootprints():
            for pad in fp.Pads():
                shape = pad_shape(pad)
                drill = ToMM(pad.GetDrillSize().x)
                layers = (F, B) if drill else (B if fp.IsFlipped() else F,)
                hole = Point(ToMM(pad.GetPosition().x), ToMM(pad.GetPosition().y)).buffer(
                    ToMM(max(pad.GetDrillSize())) / 2) if drill else None
                self.add(pad.GetNetname(), layers, shape, hole)
                if not drill and not fp.GetReference().startswith("PAD"):
                    for square in self.squares(shape):
                        self.solder.setdefault(square, []).append(shape)
            if fp.GetReference().startswith("PAD"):
                self.closed.append(board.electrodes(fp).buffer(0.5))
            for zone in fp.Zones():             # its own keep-out
                bounds = zone.GetBoundingBox()
                self.closed.append(box(*(ToMM(v) for v in (bounds.GetLeft(), bounds.GetTop(),
                                                          bounds.GetRight(), bounds.GetBottom()))).buffer(0.4))
            if fp.GetReference().startswith("H"):
                x, y = ToMM(fp.GetPosition().x), ToMM(fp.GetPosition().y)
                self.closed.append(Point(x, y).buffer(SCREW + 0.31))
        for item in board.board.GetTracks():
            a, b = item.GetStart(), item.GetEnd()
            a, b = (ToMM(a.x), ToMM(a.y)), (ToMM(b.x), ToMM(b.y))
            if isinstance(item, pcbnew.PCB_VIA):
                self.add(item.GetNetname(), (F, B), Point(a).buffer(0.3), Point(a).buffer(0.15))
            else:
                self.add(item.GetNetname(), (item.GetLayer(),),
                         LineString([a, b]).buffer(ToMM(item.GetWidth()) / 2))
        for zone in board.board.Zones():
            if zone.GetLayer() in (F, B) and zone.GetNetname() not in ("", GND):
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
        x0, y0, x1, y1 = (int(v // 4) for v in shape.buffer(more).bounds)
        return [(x, y) for x in range(x0, x1 + 1) for y in range(y0, y1 + 1)]

    def fits(self, net, layer, shape, gap):
        return not any(other != net and area.distance(shape) < gap
                       for square in self.squares(shape, gap)
                       for other, area in self.copper.get((layer, *square), []))

    def near_holes(self, shape):
        return [hole for square in self.squares(shape, 0.5) for hole in self.holes.get(square, [])]

    def track_fits(self, net, layer, width, a, b, gap=0.17):
        line = LineString([a, b]).buffer(width / 2)
        return self.fits(net, layer, line, gap) and all(
            h.distance(line) > 0.27 or h.intersects(Point(b)) for h in self.near_holes(line))

    def via_fits(self, net, x, y, gap=0.17):
        at = Point(x, y)
        if not (0.9 < x < WIDTH - 0.9 and 0.9 < y < HEIGHT - 0.9):
            return False
        if any(area.contains(at) for area in self.closed):
            return False
        if any(pad.distance(at) < 0.25 for square in self.squares(at, 0.25) for pad in self.solder.get(square, [])):
            return False
        if any(h.distance(at) < 0.15 + 0.27 for h in self.near_holes(at.buffer(0.3))):
            return False
        return all(self.fits(net, layer, at.buffer(0.3), gap) for layer in (F, B))


# --- Silkscreen --------------------------------------------------------------

class Silkscreen:
    """References beside their parts where there is room, otherwise only on the
    fabrication layer. Nothing where the case touches the front."""
    HIDDEN = ("PAD", "H")

    def __init__(self, board):
        self.b = board
        self.closed = {F: [self.touching()], B: []}
        for fp in board.board.GetFootprints():
            for pad in fp.Pads():
                shape = pad_shape(pad).buffer(0.2)
                for layer in (F, B) if pad.GetDrillSize().x else (B if fp.IsFlipped() else F,):
                    self.closed[layer].append(shape)
            side = B if fp.IsFlipped() else F
            for item in fp.GraphicalItems():
                if item.GetLayer() in (pcbnew.F_SilkS, pcbnew.B_SilkS):
                    area = item.GetBoundingBox()
                    self.closed[side].append(box(*(ToMM(v) for v in (
                        area.GetLeft(), area.GetTop(), area.GetRight(), area.GetBottom()))).buffer(0.15))

    @staticmethod
    def touching():
        areas = [Point(h["x"], h["y"]).buffer(4.2) for h in HOLES]
        areas += [Point(x, y).buffer(3.7) for x in (36, 66, 96) for y in (108, 138, 168)]
        for n in range(1, 18):                  # the feet of the pads' legs
            x, y = LED[n]
            r = 11.35 if n == 17 else 13.85
            areas += [box(x + dx * r - 2.2, y + dy * r - 2.2, x + dx * r + 2.2, y + dy * r + 2.2)
                      for dx, dy in ((1, 0), (-1, 0), (0, 1), (0, -1))]
        return MultiPolygon(areas)

    def fits(self, layer, area):
        if not box(0.6, 0.6, WIDTH - 0.6, HEIGHT - 0.6).contains(area):
            return False
        return not any(area.intersects(other) for other in self.closed[layer])

    def label(self, item, layer, x, y, angle, size=0.8):
        item.SetTextSize(VECTOR2I_MM(size, size))
        item.SetTextThickness(FromMM(max(0.12, size * 0.15)))
        item.SetTextAngleDegrees(angle)
        item.SetPosition(VECTOR2I_MM(x, y))
        area = item.GetBoundingBox()
        return box(*(ToMM(v) for v in (area.GetLeft(), area.GetTop(), area.GetRight(), area.GetBottom())))

    def text(self, words, layer, x, y, size=1.0, angle=0):
        item = pcbnew.PCB_TEXT(self.b.board)
        item.SetText(words)
        item.SetLayer(pcbnew.F_SilkS if layer == F else pcbnew.B_SilkS)
        item.SetMirrored(layer == B)
        area = self.label(item, layer, x, y, angle, size)
        if not self.fits(layer, area):
            sys.exit(f"no room for the text {words!r}")
        self.closed[layer].append(area)
        self.b.board.Add(item)

    def dot(self, layer, x, y):
        item = pcbnew.PCB_SHAPE(self.b.board, pcbnew.SHAPE_T_CIRCLE)
        item.SetCenter(VECTOR2I_MM(x, y))
        item.SetEnd(VECTOR2I_MM(x + 0.15, y))
        item.SetWidth(FromMM(0.1))
        item.SetFilled(True)
        item.SetLayer(pcbnew.F_SilkS if layer == F else pcbnew.B_SilkS)
        self.b.board.Add(item)

    def draw(self):
        self.text("paraSample panel", F, 118.5, 59.5, 1.2)
        self.text("rev A", F, 133.5, 59.5, 1.2)
        self.text("paraSample panel", B, 110.0, 8.0, 1.5)
        self.text("rev A", B, 125.0, 8.0, 1.5)
        self.text("J1 pin 1", B, 157.9, 110.6, 0.8)
        for n in range(1, 18):          # the pad LEDs' own mark is at DIN; KiCad prints a 1 at DOUT
            fp = self.b.footprint(f"LED{n}")
            for item in list(fp.GraphicalItems()):
                if item.GetLayer() == pcbnew.F_SilkS and item.GetClass() == "PCB_TEXT":
                    fp.Delete(item)
            self.dot(F, LED[n][0] + 3.25, LED[n][1] + 1.75)
        x, y = Copper(self.b).at("J3.1")
        self.text("J3 pin 1", B, x + 1.0, y + 2.6, 0.8)
        for fp in sorted(self.b.board.GetFootprints(), key=lambda f: (f.GetPadCount() < 4, f.GetReference())):
            ref = fp.GetReference()
            if ref.startswith(self.HIDDEN) or not self.place(fp):
                fp.Reference().SetVisible(False)

    def place(self, fp):
        layer = B if fp.IsFlipped() else F
        item = fp.Reference()
        item.SetKeepUpright(False)
        body = fp.GetCourtyard(layer).BBox()
        x0, y0, x1, y1 = (ToMM(v) for v in (body.GetLeft(), body.GetTop(), body.GetRight(), body.GetBottom()))
        cx, cy = (x0 + x1) / 2, (y0 + y1) / 2
        for angle in (0, 90):
            area = self.label(item, layer, 0, 0, angle)
            w, h = area.bounds[2] - area.bounds[0], area.bounds[3] - area.bounds[1]
            spots = [(cx, cy)] if min(x1 - x0, y1 - y0) > 3.5 else []
            for gap in (0.0, 0.3, 0.6):
                for slide in (0, 0.5, -0.5, 1, -1):
                    spots += [(cx + slide, y0 - h / 2 - gap), (cx + slide, y1 + h / 2 + gap),
                              (x1 + w / 2 + gap, cy + slide), (x0 - w / 2 - gap, cy + slide)]
            for x, y in spots:
                area = self.label(item, layer, round(x, 2), round(y, 2), angle)
                if self.fits(layer, area):
                    self.closed[layer].append(area)
                    return True
        return False


def write_routes(rows):
    rows = sorted({tuple(row) for row in rows})
    ROUTES.write_text("[\n" + ",\n".join(json.dumps(row) for row in rows) + "\n]\n",
                      encoding="utf-8", newline="\n")


def key(item):
    """A track or via as a row of routes.json: net, F, B or via, width, points."""
    a, b = item.GetStart(), item.GetEnd()
    a, b = [(round(ToMM(p.x), 3), round(ToMM(p.y), 3)) for p in (a, b)]
    if isinstance(item, pcbnew.PCB_VIA):
        return item.GetNetname(), "via", 0.6, *a
    a, b = sorted((a, b))
    return (item.GetNetname(), "F" if item.GetLayer() == F else "B",
            round(ToMM(item.GetWidth()), 3), *a, *b)


# --- Board -------------------------------------------------------------------

def netlist():
    """Parts and nets of the schematic, through kicad-cli."""
    with tempfile.TemporaryDirectory() as folder:
        out = Path(folder) / "panel.xml"
        subprocess.run([KCLI, "sch", "export", "netlist", "--format", "kicadxml",
                        "-o", str(out), str(SCHEMATIC)], check=True, capture_output=True)
        tree = ET.parse(out)
    parts = {comp.get("ref"): comp for comp in tree.iter("comp")}
    nets = {}
    for net in tree.iter("net"):
        for node in net.iter("node"):
            nets[node.get("ref"), node.get("pin")] = (net.get("name"), node)
    return parts, nets


def write_project():
    """Design rules of the plan. KiCad reads them from the project file."""
    classes = [{"name": "Default", "clearance": 0.15, "track_width": 0.2, "via_diameter": 0.6,
                "via_drill": 0.3, "priority": 2147483647},
               {"name": "Ground", "clearance": 0.15, "track_width": 0.4, "via_diameter": 0.6,
                "via_drill": 0.3, "priority": 0},
               {"name": "Supply", "clearance": 0.15, "track_width": 0.4, "via_diameter": 0.6,
                "via_drill": 0.3, "priority": 1},
               {"name": "Sense", "clearance": 0.15, "track_width": 0.2, "via_diameter": 0.6,
                "via_drill": 0.3, "priority": 2},
               {"name": "Noisy", "clearance": 0.15, "track_width": 0.2, "via_diameter": 0.6,
                "via_drill": 0.3, "priority": 3}]
    patterns = [{"netclass": "Ground", "pattern": GND}]
    patterns += [{"netclass": "Supply", "pattern": net} for net in (V5, V5_LED, V3, V3A, V1)]
    patterns += [{"netclass": "Sense", "pattern": net}
                 for net in ("PAD*_SENSE", "PAD*_MUX", "PAD*_ADC", "PAD_MUX", "PAD_ADC")]
    patterns += [{"netclass": "Noisy", "pattern": net}
                 for net in ("LED*_DIN", "LED_DATA*", "SCREEN_BL", "SCREEN_SCK", "SCREEN_MOSI", "VREG_LX")]
    rules = {"min_clearance": 0.15, "min_track_width": 0.15, "min_via_diameter": 0.6,
             "min_through_hole_diameter": 0.3, "min_via_annular_width": 0.15,
             "min_copper_edge_clearance": 0.3, "min_hole_clearance": 0.25,
             "min_hole_to_hole": 0.25, "min_text_height": 0.8, "min_text_thickness": 0.12}
    PROJECT.write_text(json.dumps({
        "board": {"design_settings": {"rules": rules}},
        "meta": {"filename": PROJECT.name, "version": 3},
        "net_settings": {"classes": classes, "meta": {"version": 4},
                         "netclass_patterns": patterns}}, indent=2) + "\n",
        encoding="utf-8", newline="\n")


class Board:
    def __init__(self):
        pcbnew.KIID.SeedGenerator(172200)       # the same ids, so the same file, every time
        self.board = pcbnew.CreateEmptyBoard()
        self.parts, self.pin_nets = netlist()
        self.board.SetCopperLayerCount(4)
        settings = self.board.GetDesignSettings()
        settings.SetBoardThickness(FromMM(MECHANICAL["thickness"]))
        settings.m_TrackMinWidth = FromMM(0.15)
        settings.m_MinClearance = FromMM(0.15)
        settings.m_ViasMinSize = FromMM(0.6)
        settings.m_MinThroughDrill = FromMM(0.3)
        settings.SetAuxOrigin(VECTOR2I_MM(0, HEIGHT))
        block = self.board.GetTitleBlock()
        block.SetTitle("paraSample panel")
        block.SetRevision("A")
        self.nets = {}

    def net(self, name):
        if name not in self.nets:
            item = pcbnew.NETINFO_ITEM(self.board, name)
            self.board.Add(item)
            self.nets[name] = item
        return self.nets[name]

    # --- Parts

    def add_part(self, ref, x, y, angle, back):
        comp = self.parts[ref]
        library, name = comp.findtext("footprint").split(":")
        fp = pcbnew.FootprintLoad(str(self.library / f"{library}.pretty"), name)
        fp.SetFPID(pcbnew.LIB_ID(library, name))
        fp.SetReference(ref)
        fp.SetValue(comp.findtext("value"))
        self.board.Add(fp)
        for field in comp.iter("field"):
            key, value = field.get("name"), field.text or ""
            if key == "Footprint":
                continue
            fp.SetField(key, value)
            fp.GetField(key).SetVisible(False)
        fp.SetPath(pcbnew.KIID_PATH("/" + comp.findtext("tstamps")))
        fp.SetSheetname("/")
        fp.SetSheetfile(SCHEMATIC.name)
        in_bom = not any(p.get("name") == "exclude_from_bom" for p in comp.iter("property"))
        fp.SetExcludedFromBOM(not in_bom)
        fp.SetPosition(VECTOR2I_MM(0, 0))
        if back:
            fp.Flip(fp.GetPosition(), pcbnew.FLIP_DIRECTION_LEFT_RIGHT)
        fp.SetOrientationDegrees(angle)
        dx, dy = self.anchor(fp, ref)
        fp.SetPosition(VECTOR2I_MM(round(x - dx, 4), round(y - dy, 4)))
        for pad in fp.Pads():
            if (ref, pad.GetNumber()) in self.pin_nets:
                name, node = self.pin_nets[ref, pad.GetNumber()]
                pad.SetNet(self.net(name))
                pad.SetPinFunction(node.get("pinfunction") or "")
                pad.SetPinType(node.get("pintype") or "")
        return fp

    @staticmethod
    def anchor(fp, ref):
        """Where the exported point of a part at (0, 0) lies."""
        if ref[:2] in SHAFT:
            x, y = SHAFT[ref[:2]]
            turn = fp.GetOrientation().AsRadians()
            return (x * math.cos(turn) + y * math.sin(turn), y * math.cos(turn) - x * math.sin(turn))
        if ref == "J1":
            xs, ys = zip(*(pad.GetPosition() for pad in fp.Pads()))
            return ToMM((min(xs) + max(xs)) / 2), ToMM((min(ys) + max(ys)) / 2)
        return 0, 0

    def copy_footprints(self, folder):
        """KiCad reads a whole library to load one part, so give it only what is used."""
        self.library = Path(folder)
        for footprint in {comp.findtext("footprint") for comp in self.parts.values()}:
            library, name = footprint.split(":")
            source = ROOT / "hardware/lib" if library == "parasample" else FOOTPRINTS
            target = self.library / f"{library}.pretty"
            target.mkdir(exist_ok=True)
            shutil.copy(source / f"{library}.pretty" / f"{name}.kicad_mod", target)

    def place(self):
        with tempfile.TemporaryDirectory() as folder:
            self.copy_footprints(folder)
            self.place_parts()

    def place_parts(self):
        for ref, item in CONTROLS.items():
            if ref in self.parts and (ref in ("J1", "J2", "ENC1") or ref[:2] in ("PA", "SW", "LE", "RV")):
                self.add_part(ref, item["x"], item["y"], item["rot"], item["side"] == "bottom")
        for n, hole in enumerate(HOLES, 1):
            self.add_part(f"H{n}", hole["x"], hole["y"], 0, False)
        for ref, (x, y, angle) in sorted({**PLACES, **spread()}.items()):
            self.add_part(ref, x, y, angle, ref not in FRONT)
        placed = {fp.GetReference() for fp in self.board.GetFootprints()}
        if placed != set(self.parts):
            sys.exit(f"not placed: {sorted(set(self.parts) - placed)}")

    # --- Copper

    def footprint(self, ref):
        return self.board.FindFootprintByReference(ref)

    def track(self, net, layer, width, points, locked=True):
        for a, b in zip(points, points[1:]):
            if math.dist(a, b) < 0.001:
                continue
            item = pcbnew.PCB_TRACK(self.board)
            item.SetStart(VECTOR2I_MM(*(round(v, 4) for v in a)))
            item.SetEnd(VECTOR2I_MM(*(round(v, 4) for v in b)))
            item.SetWidth(FromMM(width))
            item.SetLayer(layer)
            item.SetNet(self.net(net))
            item.SetLocked(locked)
            self.board.Add(item)

    def via(self, net, x, y, locked=True):
        item = pcbnew.PCB_VIA(self.board)
        item.SetPosition(VECTOR2I_MM(round(x, 4), round(y, 4)))
        item.SetWidth(FromMM(0.6))
        item.SetDrill(FromMM(0.3))
        item.SetNet(self.net(net))
        item.SetLocked(locked)
        self.board.Add(item)

    def zone(self, net, layer, points, priority=1, solid=True):
        item = pcbnew.ZONE(self.board)
        item.SetLayer(layer)
        item.SetNet(self.net(net))
        outline = item.Outline()
        outline.NewOutline()
        for x, y in points:
            outline.Append(VECTOR2I_MM(x, y))
        item.SetLocalClearance(FromMM(0.2))
        item.SetMinThickness(FromMM(0.2))
        item.SetThermalReliefGap(FromMM(0.25))
        item.SetThermalReliefSpokeWidth(FromMM(0.35))
        item.SetPadConnection(pcbnew.ZONE_CONNECTION_FULL if solid
                              else pcbnew.ZONE_CONNECTION_THERMAL)
        item.SetIslandRemovalMode(pcbnew.ISLAND_REMOVAL_MODE_ALWAYS)
        item.SetAssignedPriority(priority)
        self.board.Add(item)
        return item

    @staticmethod
    def electrodes(fp):
        """The square of a force pad, with its LED inside."""
        shapes = [pad_shape(pad).bounds for pad in fp.Pads()]
        return box(min(s[0] for s in shapes), min(s[1] for s in shapes),
                   max(s[2] for s in shapes), max(s[3] for s in shapes))

    def load_routes(self, locked=True):
        if ROUTES.exists():
            for net, layer, width, *at in json.loads(ROUTES.read_text(encoding="utf-8")):
                if layer == "via":
                    self.via(net, *at, locked=locked)
                else:
                    self.track(net, F if layer == "F" else B, width, [at[:2], at[2:]], locked)

    def trim_lanes(self):
        """The router may meet a sense lane before its end: cut off what is left over."""
        for lane in [t for t in self.board.GetTracks() if t.IsLocked() and t.GetLayer() == F
                     and t.GetNetname().endswith("_SENSE") and ToMM(t.GetEnd().y) in (60.0, 61.0)]:
            x, end = lane.GetEnd().x, lane.GetEnd().y
            meets = [(p.y, p.x) for t in self.board.GetTracks() if t.GetNetname() == lane.GetNetname() and t.m_Uuid != lane.m_Uuid
                     for p in (t.GetStart(), t.GetEnd()) if abs(p.x - x) < FromMM(0.15) and end - FromMM(0.09) <= p.y
                     and p != lane.GetStart() and p.y < lane.GetStart().y]
            if meets and min(meets)[0] > end + FromMM(0.09):
                lane.SetEnd(pcbnew.VECTOR2I(*reversed(min(meets))))

    def planes(self):
        """The inner layers."""
        edge = 0.5
        self.zone(GND, IN1, list(box(edge, edge, WIDTH - edge, HEIGHT - edge).exterior.coords)[:-1], solid=False)
        for n, (net, area) in enumerate(PLANES):
            if not net:
                self.keep_out(area, pour=True, layer=IN2)
                continue
            self.zone(net, IN2, list(area.exterior.coords)[:-1], priority=n + 1, solid=False)

    def pour_ground(self):
        """Ground on both sides, joined by vias wherever both have room for one."""
        for fp in self.board.GetFootprints():
            if fp.GetReference().startswith("PAD"):     # nothing between the fingers
                self.keep_out(self.electrodes(fp).buffer(0.3, join_style=2), pour=True)
        for fp in self.board.GetFootprints():           # under screw heads and inserts
            if fp.GetReference().startswith("H"):
                at = Point(ToMM(fp.GetPosition().x), ToMM(fp.GetPosition().y))
                for layer in (F, B):
                    self.keep_out(at.buffer(SCREW), pour=True, tracks=True, layer=layer)
        # Around the core regulator, whose ground meets the board at one point only.
        self.keep_out(box(144.9, 59.4, 148.4, 64.3), pour=True, layer=B)
        # Scraps of pour that would hang on one or two spokes of a single pin.
        for layer, area in ((B, box(139.0, 104.2, 153.3, 109.2)), (B, box(145.3, 64.2, 147.2, 66.6)),
                            (F, box(105.6, 44.0, 109.2, 49.0))):
            self.keep_out(area, pour=True, layer=layer)
        space = Space(self)
        for x in range(2, int(WIDTH), 5):
            for y in range(2, int(HEIGHT), 5):
                if space.via_fits(GND, x, y, 0.4):
                    self.via(GND, x, y)
        edge = 0.5
        corners = [(edge, edge), (WIDTH - edge, edge), (WIDTH - edge, HEIGHT - edge), (edge, HEIGHT - edge)]
        for layer in (F, B):
            self.zone(GND, layer, corners, priority=0, solid=False)

    def keep_out(self, area, pour=False, tracks=False, layer=F):
        item = pcbnew.ZONE(self.board)
        item.SetIsRuleArea(True)
        item.SetLayer(layer)
        item.SetDoNotAllowZoneFills(pour)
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
    """Typical 1.6 mm stack of the low-cost makers: 1 oz outside, 0.5 oz inside."""
    mask = '(type "{} Solder Mask") (color "Black") (thickness 0.01)'
    glass = '(type "{}") (thickness {}) (material "FR4") (epsilon_r {}) (loss_tangent 0.02)'
    rows = [("F.SilkS", '(type "Top Silk Screen") (color "White")'), ("F.Mask", mask.format("Top")),
            ("F.Cu", '(type "copper") (thickness 0.035)'), ("dielectric 1", glass.format("prepreg", 0.21, 4.4)),
            ("In1.Cu", '(type "copper") (thickness 0.015)'), ("dielectric 2", glass.format("core", 1.06, 4.6)),
            ("In2.Cu", '(type "copper") (thickness 0.015)'), ("dielectric 3", glass.format("prepreg", 0.21, 4.4)),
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
        Copper(board).lay()
        board.load_routes()
        board.trim_lanes()
        board.planes()
        board.pour_ground()
        board.fill()
        Silkscreen(board).draw()
    if output == BOARD:
        write_project()
    board.save(output)


if __name__ == "__main__":
    main(sys.argv[1:])
