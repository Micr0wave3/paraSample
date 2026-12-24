"""Build the panel board from the schematic.

    KPY hardware/panel/gen_board.py              # panel.kicad_pcb from the scripts and routes.json
    KPY hardware/panel/gen_board.py place        # placement only, no copper
    KPY hardware/panel/gen_board.py route [min]  # route again with Freerouting, writes routes.json

KPY is the Python that comes with KiCad. Millimetres, y down, origin at the top left
corner of the board seen from the front, for both sides. Positions of controls, holes
and J1 come from mechanical.json, everything else is placed here. See README.md.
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

PLACES = {
    "U1": (149.5, 69.5, 180),
    # Core regulator, above the chip's pins 61 to 65.
    "L1": (146.21, 61.5, 270), "C22": (147.85, 62.25, 90), "C23": (144.58, 61.2, 270),
    "C18": (143.2, 63.47, 180), "C24": (143.15, 62.21, 180), "R2": (144.4, 57.4, 0),
    # Its other supply pins.
    "C19": (149.11, 62.0, 90), "C20": (150.66, 60.55, 90), "C21": (154.6, 61.4, 90),
    "C7": (157.6, 66.9, 0), "C8": (157.6, 69.3, 0), "C9": (157.6, 71.7, 0),
    "C10": (153.95, 78.15, 270), "C11": (151.6, 78.1, 270),
    "C93": (148.75, 76.05, 270), "C12": (146.75, 77.1, 180),
    "C13": (141.675, 74.0, 180), "C25": (140.6, 76.1, 180),
    "C14": (141.675, 72.1, 180), "C15": (141.675, 70.6, 180),
    "C16": (141.2, 67.4, 180), "C17": (141.675, 65.9, 180),
    "C6": (137.9, 67.3, 180), "R1": (134.0, 66.5, 0),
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
    "U4": (166.0, 67.9, 0), "C3": (160.3, 67.8, 270), "C4": (160.0, 65.3, 180), "C5": (160.3, 71.35, 270),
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
        places[f"R{32 + n}"] = (156.0 + 1.5 * (n % 4), 77.2 + 3.1 * (n // 4), 90)
    places.update({"C91": (141.6, 157.0, 0), "C92": (162.0, 55.0, 0)})
    places.update({"C87": (138.6, 63.9, 0), "C88": (159.9, 62.9, 0),
                   "C59": (163.2, 78.6, 180), "C79": (148.6, 183.2, 180),
                   "C63": (137.98, 110.9, 0), "C64": (151.98, 110.9, 0),
                   "D1": (135.0, 88.6, 0), "D5": (149.0, 102.3, 0), "D6": (163.0, 100.9, 0),
                   "C58": (153.1, 81.95, 0),
                   "D31": (133.0, 70.6, 90), "D32": (157.6, 74.4, 0)})
    return places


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

    def regulator(self):
        """Raspberry Pi's order: the 4.7 uF parts hold the two switching loops, all on
        the back beside the pins. Ground returns to VREG_PGND between L1's two pads."""
        self.back("VREG_LX", 0.25, "U1.63", (146.5, 62.3))
        self.back("VREG_AVDD", 0.2, "U1.61", (145.7, 64.1), (145.1, 63.5), "C18.1")
        self.back("VREG_AVDD", 0.25, "C18.1", "C24.1")
        self.back(GND, 0.25, "U1.62", (146.1, 63.91), (144.95, 62.76), (144.9, 62.1), "C23.2")
        self.back(GND, 0.4, "C23.2", (144.76, 61.5), (147.58, 61.5), "C22.2")
        self.back(GND, 0.4, "C22.2", (148.4, 61.3), "C19.2")
        self.via(GND, (143.75, 61.2), (148.1, 60.75), (149.5, 60.1))
        self.back(GND, 0.4, (143.75, 61.2), "C23.2")
        self.back(GND, 0.4, (148.1, 60.75), "C22.2")
        self.back(GND, 0.4, (149.5, 60.1), "C19.2")
        self.back(V3, 0.25, "U1.64", (146.9, 63.35), (147.25, 63.0), "C22.1")
        self.back(V3, 0.4, "C22.1", "C19.1")
        self.back(V3, 0.3, "C19.1", (149.75, 62.3), "C20.1")
        self.back(V3, 0.2, "U1.68", (148.5, 63.6), (148.8, 63.2))
        self.back(V3, 0.2, "U1.69", (148.9, 63.0))
        # +1V1 leaves L1 around the filter of VREG_AVDD and enters at the chip's corner.
        self.back(V1, 0.5, "L1.1", "C23.1")
        self.back(V1, 0.6, "C23.1", (143.9, 60.04), (142.5, 60.04), (141.3, 61.24), (141.3, 64.45))
        self.back(V1, 0.4, (141.3, 64.45), (144.45, 64.45), (147.05, 67.05))
        self.via(V1, (141.3, 62.6), (141.3, 61.6))

    def chip_supplies(self):
        """Under the chip: a ring of +1V1 inside, arcs of +3V3 outside."""
        x, y = PLACES["U1"][:2]
        for dx in (-1.1, 0, 1.1):
            for dy in (-1.1, 0, 1.1):
                self.via(GND, (x + dx, y + dy))
        r = 2.45
        self.back(V1, 0.4, (x - r, y - r), (x + r, y - r), (x + r, y + r), (x - r, y + r), (x - r, y - r))
        self.back(V1, 0.2, "U1.65", (147.3, y - r))
        self.back(V1, 0.2, "U1.10", (153.6, 69.3), (153.4, 69.5), (x + r, 69.5))
        self.back(V1, 0.2, "U1.32", (148.9, y + r))
        self.back(V1, 0.2, "U1.51", (x - r, 69.3))
        r = 3.55
        self.back(V3, 0.2, "U1.69", (148.9, y - r))
        self.back(V3, 0.4, (148.9, y - r), (x + r, y - r), (x + r, 68.87))
        self.back(V3, 0.2, "U1.76", (151.7, y - r))
        self.back(V3, 0.2, "U1.5", (x + r, 67.3))
        self.via(V3, (x + r, 68.87), (x + r, 70.1))
        self.f(V3, 0.4, (x + r, 68.87), (x + r, 70.1))
        self.back(V3, 0.4, (x + r, 70.1), (x + r, y + r), (149.9, y + r))
        self.back(V3, 0.2, "U1.15", (x + r, 71.3))
        self.back(V3, 0.2, "U1.24", (152.1, y + r))
        self.back(V3, 0.2, "U1.29", (150.1, y + r))
        self.via(V3, (149.9, y + r), (147.9, y + r))
        self.f(V3, 0.4, (149.9, y + r), (147.9, y + r))
        self.back(V3, 0.4, (147.9, y + r), (x - r, y + r), (x - r, 70.1))
        self.back(V3, 0.2, "U1.41", (x - r, 73.3), (x - r, y + r))
        self.back(V3, 0.2, "U1.50", (145.55, 69.7), (x - r, 70.1))
        # From the pins out to their capacitors.
        self.back(V3, 0.2, "U1.60", (143.4, 65.7), "C17.1")
        self.back(V3A, 0.2, "U1.59", (143.7, 66.1), (142.6, 67.2), "C16.1")
        self.back(V1, 0.2, "U1.51", (143.75, 69.3), "C15.1")
        self.back(V3, 0.2, "U1.50", (144.0, 69.7), (143.4, 70.3), (143.4, 71.6), "C14.1")
        self.back("PAD_ADC", 0.15, "U1.49", (144.1, 70.1), (143.8, 70.4), (143.8, 72.5),
                  (143.45, 72.85), (139.3, 72.85), "R58.2")
        self.back(V3, 0.25, "U1.41", (143.6, 73.3), "C13.1")
        self.back(V3, 0.4, "C13.1", "C25.1")
        self.back(V3, 0.2, "U1.5", (155.3, 67.3), (155.7, 66.9), "C7.1")
        self.back(V1, 0.2, "U1.10", "C8.1")
        self.back(V3, 0.2, "U1.15", (155.3, 71.3), (155.7, 71.7), "C9.1")
        self.back(V3, 0.2, "U1.24", (152.1, 74.95), (153.95, 76.8), "C10.1")
        self.back(V3, 0.2, "U1.29", (150.1, 75.6), (151.4, 76.9), "C11.1")
        self.back(V3, 0.2, "U1.76", (151.7, 64.08), (153.4, 62.38), "C21.1")
        self.back(V1, 0.2, "U1.32", (148.9, 75.1), "C93.1")
        self.back(V1, 0.25, "C93.1", (147.9, 76.3), "C12.1")
        # The analogue supply, behind its 10 ohm.
        self.back(V3A, 0.25, "C16.1", (141.6, 66.65), (139.5, 66.65), "C6.1")
        self.back(V3A, 0.3, "C6.1", (138.7, 66.25), (135.3, 66.25), "R1.2")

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
        self.back(V5, 2.0, (159.9, 106.0), (159.9, 113.2), "C1.1")
        self.back(V5, 1.5, (159.7, 112.0), (159.7, 128.3), "C2.1")
        self.back(V5, 1.0, (159.2, 105.0), (159.2, 84.0), (165.9, 84.0), (165.9, 66.6), (164.9, 65.6), "U4.3")
        self.back(V5, 0.6, (159.2, 98.0), "TP1.1")
        self.back(V5, 0.8, "U4.3", "C4.1")
        self.back(V5, 0.8, "C4.1", "C3.1")
        self.back(V3, 0.5, "U4.2", (161.44, 67.9), (161.44, 69.6), (160.64, 70.4), "C5.1")
        # The regulator's tab is its heat sink.
        self.b.zone(V3, F, [(162.3, 65.0), (170.1, 65.0), (170.1, 71.3), (162.3, 71.3)])
        self.via(V3, (167.4, 66.6), (167.4, 67.9), (167.4, 69.2), (164.4, 67.4), (164.4, 68.4))
        self.back(V3, 0.6, (167.4, 66.6), (167.4, 69.2))
        self.back(V3, 0.6, (167.4, 67.9), (169.0, 67.9))
        self.back(V3, 0.6, "U4.2", (164.4, 67.9))
        self.back(V3, 0.6, (164.4, 67.4), (164.4, 68.4))

    def led_supply(self):
        """+5V_LED: D34, a spine at each side of the button block, rungs between them,
        one branch under each pad row and one along the FX row."""
        net = V5_LED
        self.b.zone(net, B, [(166.2, 102.3), (171.4, 102.3), (171.4, 107.0), (166.2, 107.0)])
        for x in (169.5, 170.7):
            for y in (102.9, 104.0, 105.1, 106.2):
                self.via(net, (x, y))
        self.b.zone(net, F, [(168.4, 81.0), (171.4, 81.0), (171.4, 185.0), (168.4, 185.0)])
        self.f(net, 2.0, (128.6, 78.9), (128.6, 183.9))
        self.f(net, 2.6, (128.6, 93.1), (169.8, 93.1))
        for n in range(3, 7):
            y = LED[18 + 3 * n][1] - 2.0
            self.f(net, 1.0, (128.6, y), (169.8, y))
        y = LED[39][1] - 2.0                    # interrupted by the hole at 156, 183
        self.f(net, 1.0, (128.6, y), (149.9, y))
        self.f(net, 1.0, (163.9, y), (169.8, y))
        y = LED[24][1] - 1.5                    # little room beside the pins of J1
        self.f(net, 0.75, (128.6, y), (169.8, y))
        # Top row: the middle of it stays off the crystal.
        self.f(net, 1.0, (128.6, 78.9), (136.0, 78.9))
        self.f(net, 1.0, (170.0, 81.5), (168.2, 79.3), (165.5, 78.9))
        self.f(net, 0.5, (165.5, 78.9), (152.9, 78.9), (151.2, 80.6), (151.2, 81.6))
        self.f(net, 0.5, (151.2, 80.6), "LED19.4")
        # LED49, the flash side and the sub pad.
        self.f(net, 1.0, (171.0, 81.5), (171.0, 64.0), (169.8, 62.8), (157.8, 62.8))
        self.f(net, 0.5, (158.0, 62.8), "LED49.4")
        self.via(net, (157.7, 62.3), (157.7, 63.1), (158.4, 61.9))
        self.back(net, 1.0, (157.8, 62.7), "C88.1")
        self.f(net, 1.0, (166.0, 62.8), (166.0, 41.0), (165.0, 40.0), (163.9, 40.0))
        self.via(net, (163.9, 39.6), (163.9, 40.4), (164.7, 40.0))
        self.back(net, 1.0, (164.7, 40.0), (156.35, 40.0), "C90.1", "C56.1")
        self.back(net, 0.6, "C56.1", (154.75, 43.4))
        self.f(net, 1.0, (166.0, 52.8), (164.6, 52.8))
        self.via(net, (164.6, 52.4), (164.6, 53.2), (165.4, 52.8))
        self.back(net, 1.0, (165.4, 52.8), (161.05, 52.8), "C92.1")
        # FX row.
        self.f(net, 1.5, (128.6, 78.9), (128.6, 62.4))
        for x in (127.6, 128.6, 129.6):
            for y in (61.9, 62.9):
                self.via(net, (x, y))
        self.f(net, 1.6, (127.6, 62.4), (129.6, 62.4))
        self.back(net, 1.5, (129.6, 62.4), (16.4, 62.4))
        self.f(net, 0.8, (129.6, 62.4), (137.715, 62.4), "LED48.4")
        self.via(net, (136.4, 62.6))
        self.back(net, 0.5, (136.4, 62.6), "C87.1")
        for n in range(42, 48):
            x, y = LED[n]
            self.back(net, 0.8, (x + 1.925, 62.4), f"C{39 + n}.1")
            self.via(net, (x + 0.915, 63.2))
            self.f(net, 0.4, (x + 0.915, 63.2), f"LED{n}.4")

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
            self.back(V5_LED, 1.6, (128.6, y - 4.5), (22.6, y - 4.5))
            for dx in (-0.55, 0.55):
                for dy in (-5.05, -3.95):
                    self.via(V5_LED, (128.6 + dx, y + dy))
            for n in range(first, first + 4):
                x = LED[n][0]
                self.back(V5_LED, 0.6, (x + 1.75, y - 2.6), (x + 1.75, y - 4.5))
                self.back(V5_LED, 1.0, f"C{39 + n}.1", (x + 3.2, y - 4.5))
                if n < first + 3:
                    self.back(f"LED{n + 1}_DIN", 0.2, (x - 1.75, y - 2.6), (x - 1.75, y - 1.4),
                              (x - 0.35, y), (x + 5, y), (x + 8.6, y + 3.6), (x + 30.75, y + 3.6),
                              (x + 31.75, y + 2.6))
        self.back(V5_LED, 1.0, "C89.1", (LED[1][0] + 6.55, LED[1][1] - 4.5))
        # From the end of a row to the start of the next: above the next supply branch and
        # round its left end, so that nothing crosses.
        for n in (4, 8, 12):
            x, y = LED[n]
            left, top = LED[n + 1][0], LED[n + 1][1]
            self.back(f"LED{n + 1}_DIN", 0.2, (x - 1.75, y - 2.6), (x - 1.75, y - 1.4),
                      (x - 0.35, y), (x + 13.9, y), (x + 15.7, y + 1.8), (x + 15.7, top - 7.3),
                      (x + 14.2, top - 5.8), (left - 1.6, top - 5.8), (left - 2.8, top - 4.6),
                      (left - 2.8, top + 2.8), (left - 2.1, top + 3.5), (left + 0.85, top + 3.5),
                      (left + 1.75, top + 2.6))

    def pad_lines(self):
        """Sense lines up between the pads on the front, over whole ground."""
        lanes = (12.75, 13.3, 13.85, 14.4)
        for column in range(4):
            x = LED[column + 1][0]
            for row in range(4):
                n = 4 * row + column + 1
                y = LED[n][1] - 6
                net, lane = f"PAD{n}_SENSE", x + lanes[row]
                path = [(x + 11.75, y), (lane, y)]
                if column == 0 and row == 3:            # past the hole at 36, 168
                    path = [(x + 11.75, y), (33.75, y), (33.75, 164.0), (lane, 162.35)]
                if column == 2 and row == 1:            # past the hole at 96, 108
                    path += [(lane, 112.0), (93.45, 111.15), (93.45, 104.5), (lane, 103.65)]
                if column == 2 and row == 2:
                    path += [(lane, 112.0), (93.85, 111.0), (93.85, 104.7), (lane, 103.7)]
                if column == 2 and row == 3:
                    path += [(lane, 113.4), (98.05, 110.75), (98.05, 105.0), (lane, 102.35)]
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
                path = [(lane, 177.0), (lane, 171.0), (38.4, 170.2), (38.4, 165.8), (lane, 165.0), (lane, 80.0)]
            if column == 3:
                path = [(lane, 177.0), (lane, 113.5), (98.5, 112.6), (98.5, 103.4), (lane, 102.5), (lane, 80.0)]
            self.f(V3A, 0.3, *path)
            self.via(V3A, (lane, 80.0))
            for row in range(4):
                y = LED[4 * row + 1][1] - 6
                self.f(V3A, 0.3, (lane, y), (x - 11.75, y))
        self.back(V3A, 0.5, (7.6, 80.0), (97.6, 80.0))
        self.f(V3A, 0.3, (143.75, 46.0), (141.8, 46.0))
        self.f("PAD17_SENSE", 0.2, (162.25, 46.0), (163.6, 46.0))

    def button_leds(self):
        """Supply of the LEDs in the 3 x 8 block, and the long way back to the FX row."""
        for n in range(18, 42):
            x, y = LED[n]
            rung = y - (1.5 if 24 <= n <= 26 else 2.0)
            if n != 19:
                self.f(V5_LED, 0.5, f"LED{n}.4", (x + 0.915, rung))
            if n not in (19, 20, 40):
                self.via(V5_LED, (x + 0.8, rung))
                self.back(V5_LED, 0.4, (x + 0.8, rung), f"C{39 + n}.1")
        self.via(V5_LED, (151.2, 81.6))
        self.back(V5_LED, 0.5, (151.2, 81.6), "C58.1")
        self.back("LED42_DIN", 0.2, (160.4, 185.35), (160.4, 197.2), (159.6, 198.0), (7.0, 198.0),
                  (5.9, 196.9), (5.9, 67.6), (6.75, 66.75), (12.4, 66.75))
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
                "via_drill": 0.3, "priority": 2147483647}]
    rules = {"min_clearance": 0.15, "min_track_width": 0.15, "min_via_diameter": 0.6,
             "min_through_hole_diameter": 0.3, "min_via_annular_width": 0.15,
             "min_copper_edge_clearance": 0.3, "min_hole_clearance": 0.25,
             "min_hole_to_hole": 0.25, "min_text_height": 0.8, "min_text_thickness": 0.12}
    PROJECT.write_text(json.dumps({
        "board": {"design_settings": {"rules": rules}},
        "meta": {"filename": PROJECT.name, "version": 3},
        "net_settings": {"classes": classes, "meta": {"version": 4}}}, indent=2) + "\n",
        encoding="utf-8", newline="\n")


class Board:
    def __init__(self):
        pcbnew.KIID.SeedGenerator(172200)       # the same ids, so the same file, every time
        self.board = pcbnew.CreateEmptyBoard()
        self.parts, self.pin_nets = netlist()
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

    def fill(self):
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


def main(argv):
    output = Path(argv[argv.index("--output") + 1]) if "--output" in argv else BOARD
    board = Board()
    board.outline()
    board.place()
    if "place" not in argv:
        Copper(board).lay()
        board.fill()
    if output == BOARD:
        write_project()
    board.save(output)


if __name__ == "__main__":
    main(sys.argv[1:])
