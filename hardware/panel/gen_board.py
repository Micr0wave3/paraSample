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
    "C19": (149.11, 62.0, 90), "C20": (150.66, 60.75, 90), "C21": (154.6, 61.4, 90),
    "C7": (156.7, 66.9, 0), "C8": (156.7, 69.3, 0), "C9": (156.7, 71.7, 0),
    "C10": (154.0, 77.2, 270), "C11": (151.6, 77.2, 270),
    "C93": (148.75, 76.05, 270), "C12": (146.75, 77.1, 180),
    "C13": (141.675, 74.0, 180), "C25": (140.6, 76.1, 180),
    "C14": (141.675, 72.1, 180), "C15": (141.675, 70.6, 180),
    "C16": (141.675, 67.4, 180), "C17": (141.675, 65.9, 180),
    "C6": (137.9, 67.3, 180), "R1": (134.0, 66.5, 0),
    # Crystal.
    "Y1": (149.05, 80.0, 270), "R3": (146.2, 79.45, 270),
    "C26": (152.4, 79.6, 0), "C27": (144.6, 81.75, 180),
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
    "D34": (165.3, 104.6, 180), "C1": (165.0, 114.2, 180), "C2": (165.0, 129.3, 180),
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
    places.update({"C87": (138.6, 63.9, 0), "C88": (159.9, 62.9, 0), "C86": (118.6, 62.5, 180),
                   "C59": (163.2, 78.6, 180), "C79": (148.6, 183.2, 180),
                   "C63": (137.98, 110.9, 0), "C64": (151.98, 110.9, 0),
                   "D1": (135.0, 88.6, 0), "D5": (149.0, 102.3, 0), "D6": (163.0, 100.9, 0),
                   "C58": (153.1, 81.15, 0),
                   "D31": (133.0, 70.6, 90), "D32": (157.6, 74.4, 0)})
    return places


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
    if output == BOARD:
        write_project()
    board.save(output)


if __name__ == "__main__":
    main(sys.argv[1:])
