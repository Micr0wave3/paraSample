"""Checks the main board: placement, room for the case, makers' layouts and copper.

Needs pcbnew and shapely, which only KiCad's own Python has. Any other Python runs
this file again with that one, so `python -m unittest` covers it as well.

Set MAIN_BOARD to check another copy of the board. Positions are typed from the plan
and case/README.md; layouts from the makers' figures named at each test.
"""
import csv
import json
import math
import os
import re
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
KCLI = os.environ.get("KCLI", "C:/Program Files/KiCad/10.0/bin/kicad-cli.exe")
KICAD_PYTHON = os.environ.get("KICAD_PYTHON", str(Path(KCLI).with_name("python.exe")))
MAIN = ROOT / "hardware/main"
BOARD = Path(os.environ.get("MAIN_BOARD", MAIN / "main.kicad_pcb"))

try:
    import numpy as np
    import pcbnew
    from shapely.geometry import LineString, Point, Polygon, box
    from shapely.ops import nearest_points, unary_union
except ImportError:
    pcbnew = None

# Reference point (tools/export_mech.py) and KiCad angle: plan table and case/README.md.
FIXED = {"SW1": (8, 6.95, 180), "J2": (22, 0, 180),
         "J3": (36, 0.8, 0), "J4": (48, 0.8, 0), "J5": (60, 0.8, 0),
         "J6": (75, -0.4, 90), "J7": (93, -0.4, 90), "J8": (111, -0.4, 90),
         "J9": (128, -0.4, 90), "J10": (145, -0.4, 90), "J11": (162, -0.4, 90),
         "J12": (0, 40, 270), "J1": (149, 69.7, 270)}
SCREWS = [(5, 27), (110, 29), (167, 47), (5, 69), (110, 69)]                    # 3.2 mm
POSTS = [(166.5, 33.7, 7.6, 3.5), (25.15, 67.2, 7.6, 3.5), (139.5, 33.7, 6.6, 3),
         (139.5, 60.7, 6.6, 3), (166.5, 60.7, 6.6, 3)]                          # x, y, hole, radius of the post
HEAD_R = 2.85                   # M3 button head, ISO 7380
PANEL_DY = 1.2                  # a point of the panel board is 1.2 mm further on in main board coordinates
CASE_SPACE = 14.9               # above the board, less the panel part over it
TAILS = {"SW1": 1.9, "J3": 2.1, "J4": 2.1, "J5": 2.1}     # below a 1.6 mm board, hardware/main/README.md

# Metal bodies (case/README.md, makers' drawings) as x0, y0, x1, y1 in the footprint's frame.
METAL = {"USB4105": (-4.47, -3.1, 4.47, 3.675), "NRJ6HF": (-7.35, -2.09, 16.95, 13.66),
         "SJ1-3535": (-4, -1.2, 4.2, 12.8), "DM3AT": (-6.925, -7.1, 6.925, 8.325),
         "HC49": (-5.7, -2.4, 5.7, 2.4), "IHLP": (-1.4, -2.6, 1.4, 2.6), "EG1224": (-2.9, -2, 10.9, 4.5)}

FAST = re.compile(r"USB_.*|PSRAM_.*|CARD_(CLK|CMD|D\d)|SD_.*|.*MCLK.*|.*BCLK|.*LRCLK|I2S_.*|AUDIO_.*|FLASH_.*|XIN|XOUT|XTAL.*")
ANALOG = re.compile(r"LINE_.*|INST_.*|GUITAR_.*|MIC_.*|CODEC_(IN|HP|REF).*|DAC_OUT.*|PHONES_[LR].*"
                    r"|\+3V3A|\+5V_A|SWITCH_BIAS|CODEC_AVDD|RST_N|SENSE_.*|OVP|ILIM|SOFT_START")
NOISY = re.compile(r"SW_\dV\d|PSRAM_S?CLK|.*MCLK.*|SD_CLK|CARD_CLK|XTAL_OUT|XOUT|XIN|.*_FLY_[PN]|AUDIO_.*|I2S_.*"
                   r"|I2C_.*|.*UART_.*|MIDI_[RT]X")
SLOW = re.compile(r"I2C_.*|.*UART_.*|MIDI_.*")         # of these: enough to hear, but slow for the USB pair
# 0.5 mm of space: with the ground 0.21 mm below, the coupling 1 / (1 + (distance / height)^2) of two
# 0.15 mm tracks is then below 10 %; at the 0.12 mm minimum it would be 38 %.
QUIET_GAP = 0.5
# Pins of one chip that the maker put closer together: chip, quiet pin, noisy pin. Only within 1 mm of both pins.
SAME_CHIP = {("U400", "1", "2")}                        # +3V3A and DAC_FLY_P

# Capacitor at each supply pin, besides those of the XU316: pin, net of its other side, limit in mm.
BYPASS = [("U100.4", "GND"), ("U101.6", "GND"), ("U102.4", "GND"), ("U103.4", "GND"), ("U104.1", "GND"),
          ("U104.5", "GND"), ("U105.1", "GND"), ("U105.5", "GND"), ("U106.8", "GND"), ("U2.8", "GND"),
          ("U300.8", "GND"), ("U301.8", "GND"), ("U302.8", "GND"), ("U303.8", "GND"), ("U304.1", "GND"),
          ("U304.6", "GND"), ("J12.4", "GND"), ("U400.1", "GND"), ("U400.8", "GND"), ("U400.20", "GND"),
          ("U400.5", "GND"), ("U400.18", "GND"), ("U403.6", "GND"), ("U403.18", "GND"), ("U403.24", "GND"),
          ("U403.26", "GND"), ("U403.29", "GND"), ("U404.5", "GND"), ("U405.2", "GND"), ("U405.1", "GND"),
          ("U406.8", "GND"), ("U406.4", "GND"), ("U407.5", "GND"), ("U500.6", "GND"), ("U501.5", "GND"),
          ("U503.5", "GND")]


# Supplies that fill an area of In2: the width at which each pad must reach that area. What is not named here
# has 0.5 mm. The rest are necks at fine pins, and capacitors that share the vias of those pins.
NECKS = {
    "+3V3A": {"U400.1": 0.4, "U400.8": 0.3, "U403.26": 0.25},
    "+0V9": {**{f"U1.{n}": 0.2 for n in (5, 11, 14, 18, 39, 45, 50, 54, 68, 85, 95, 104, 105, 106, 113)},
             "FB200.1": 0.2, "C219.1": 0.3, "R150.1": 0.25, "R164.1": 0.25,     # the PLL's 5 mA; two dividers
             **{f"C{n}.1": 0.25 for n in (200, 202, 203, 205, 207, 208, 209, 210, 214, 216, 218, 220, 221, 223)}},
}
VBUS_SENSE = {"R111.1", "R113.1", "R116.1"}      # dividers, under 1 mA. TP100 takes the bench supply, up to 1 A


def mm(value):
    return pcbnew.ToMM(value)


def xy(point):
    return mm(point.x), mm(point.y)


def shape(poly_set):
    """A KiCad polygon set as one shapely shape."""
    parts = []
    for i in range(poly_set.OutlineCount()):
        def ring(chain):
            return [xy(chain.CPoint(k)) for k in range(chain.PointCount())]
        holes = [ring(poly_set.Hole(i, h)) for h in range(poly_set.HoleCount(i))]
        parts.append(Polygon(ring(poly_set.Outline(i)), holes).buffer(0))
    return unary_union(parts)


# No room for these references, mostly in the ring of capacitors round U1. The assembly drawing
# in hardware/main/renders shows them.
UNPRINTED = {"C101", "C120", "C121", "C201", "C206", "C207", "C208", "C209", "C210", "C220", "C221", "C222", "C243",
             "C436", "C439", "C466", "C473", "FB200", "R320", "R323", "R510"}


def pair_impedance(width, gap, height, er, thickness=0.035, mask=0.015, mask_er=3.8):
    """Differential impedance of two surface tracks over a plane: a finite difference solution
    of the odd mode, over half the pair, once with and once without the dielectrics."""
    step = 0.005
    nx, ny = round(1.2 / step) + 1, round((height + thickness + 0.6) / step) + 1
    x, y = np.arange(nx) * step, np.arange(ny) * step
    metal = np.outer((y > height - 1e-9) & (y < height + thickness + 1e-9),
                     (x > gap / 2 - 1e-9) & (x < gap / 2 + width + 1e-9))
    xc, yc = x[:-1] + step / 2, y[:-1] + step / 2
    stuff = np.ones((ny - 1, nx - 1))
    stuff[yc < height] = er
    stuff[(yc > height) & (yc < height + mask)] = mask_er
    stuff[np.outer((yc > height) & (yc < height + thickness + mask),
                   (xc > gap / 2 - mask) & (xc < gap / 2 + width + mask))] = mask_er
    fixed = metal.copy()
    fixed[0], fixed[-1], fixed[:, 0], fixed[:, -1] = True, True, True, True
    odd = np.add.outer(np.arange(ny), np.arange(nx)) % 2
    capacitance = []
    for cells in (stuff, np.ones_like(stuff)):
        e = np.pad(cells, 1, mode="edge")
        right, left = (e[:-1, 1:] + e[1:, 1:]) / 2, (e[:-1, :-1] + e[1:, :-1]) / 2
        up, down = (e[1:, 1:] + e[1:, :-1]) / 2, (e[:-1, 1:] + e[:-1, :-1]) / 2
        full = np.zeros((ny + 2, nx + 2))
        v = full[1:-1, 1:-1]
        v[metal] = 1
        for _ in range(900):
            for colour in (0, 1):
                new = (right * full[1:-1, 2:] + left * full[1:-1, :-2] + up * full[2:, 1:-1]
                       + down * full[:-2, 1:-1]) / (right + left + up + down)
                free = (odd == colour) & ~fixed
                v[free] += 1.985 * (new - v)[free]
        capacitance.append(8.8541878e-12 * ((right[:, :-1] * np.diff(v, axis=1) ** 2).sum()
                                            + (up[:-1] * np.diff(v, axis=0) ** 2).sum()))
    return 2 / (299792458 * math.sqrt(capacitance[0] * capacitance[1]))


@unittest.skipIf(pcbnew, "already KiCad's Python")
class WithKicadsPython(unittest.TestCase):
    def test_board(self):
        run = subprocess.run([KICAD_PYTHON, "-m", "unittest", "tools.tests.test_main_board"],
                             cwd=ROOT, capture_output=True, text=True)
        self.assertEqual(run.returncode, 0, run.stderr)


@unittest.skipUnless(pcbnew, "needs KiCad's Python")
class BoardCase(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        if cls is BoardCase:
            raise unittest.SkipTest("base class")
        sys.path.insert(0, str(ROOT))
        from tools import export_mech
        cls.export = export_mech
        cls.board = pcbnew.LoadBoard(str(BOARD))
        cls.parts = {fp.GetReference(): fp for fp in cls.board.GetFootprints()}
        cls.pads = {}
        for ref, fp in cls.parts.items():
            for p in fp.Pads():
                cls.pads.setdefault(f"{ref}.{p.GetNumber()}", []).append(p)
        cls.tracks = [t for t in cls.board.GetTracks() if t.GetClass() != "PCB_VIA"]
        cls.vias = [t for t in cls.board.GetTracks() if t.GetClass() == "PCB_VIA"]
        cls.zones = [z for z in cls.board.Zones() if not z.GetIsRuleArea()]
        cls.exported = export_mech.board_json(BOARD)

    def pad(self, name):
        return self.pads[name][0]

    @staticmethod
    def pad_shape(pad, layer=None):
        layer = pad.GetPrincipalLayer() if layer is None else layer
        out = pcbnew.SHAPE_POLY_SET()
        pad.TransformShapeToPolygon(out, layer, 0, 2000, pcbnew.ERROR_INSIDE)
        return shape(out)

    def at(self, name):
        """Middle of a pin; an exposed pad's largest pad, not one of its vias."""
        return xy(max(self.pads[name], key=lambda p: p.GetBoundingBox().GetWidth()).GetPosition())

    @staticmethod
    def track_shape(track):
        return LineString([xy(track.GetStart()), xy(track.GetEnd())]).buffer(mm(track.GetWidth()) / 2)

    @staticmethod
    def via_shape(via):
        return Point(xy(via.GetPosition())).buffer(mm(via.GetWidth(pcbnew.F_Cu)) / 2)

    def courtyard(self, fp):
        yard = fp.GetCourtyard(fp.GetLayer())
        return shape(yard) if yard.OutlineCount() else unary_union([self.pad_shape(p) for p in fp.Pads()])

    def of(self, fp, corners):
        """A rectangle of a footprint's own frame on the board."""
        x0, y0, x1, y1 = corners
        turn, (x, y) = fp.GetOrientation().AsRadians(), xy(fp.GetPosition())
        c, s = math.cos(turn), math.sin(turn)
        return Polygon([(x + a * c + b * s, y + b * c - a * s)
                        for a, b in ((x0, y0), (x1, y0), (x1, y1), (x0, y1))])

    def copper(self, layer, keep=lambda net: True, pads=True):
        """[(net, shape)] of all copper on one layer."""
        items = [(t.GetNetname(), self.track_shape(t)) for t in self.tracks
                 if t.GetLayer() == layer and keep(t.GetNetname())]
        items += [(v.GetNetname(), self.via_shape(v)) for v in self.vias if keep(v.GetNetname())]
        if pads:
            items += [(p.GetNetname(), self.pad_shape(p, layer)) for fp in self.parts.values()
                      for p in fp.Pads() if p.IsOnLayer(layer) and keep(p.GetNetname())
                      and p.GetAttribute() != pcbnew.PAD_ATTRIB_NPTH]
        items += [(z.GetNetname(), shape(z.GetFilledPolysList(layer)))
                  for z in self.zones if z.IsOnLayer(layer) and keep(z.GetNetname())]
        return items

    def gap(self, a, b):
        return self.pad_shape(self.pad(a)).distance(self.pad_shape(self.pad(b)))


class Placement(BoardCase):
    def test_outline_172x75(self):
        self.assertEqual(self.exported["outline"], [172, 75])
        (edge,) = [d for d in self.board.GetDrawings() if d.GetLayer() == pcbnew.Edge_Cuts]
        self.assertEqual((edge.GetShape(), xy(edge.GetStart()), xy(edge.GetEnd())),
                         (pcbnew.SHAPE_T_RECT, (0, 0), (172, 75)))
        self.assertEqual(self.exported["thickness"], 1.6)
        self.assertEqual(self.board.GetCopperLayerCount(), 4)

    def test_connectors_are_where_the_case_expects_them(self):
        for ref, (x, y, turn) in FIXED.items():
            item = self.exported["items"][ref]
            with self.subTest(ref):
                self.assertLess(math.dist((item["x"], item["y"]), (x, y)), 0.05)
                self.assertEqual((item["rot"], item["side"]), (turn, "top"))

    def test_connectors_against_the_board_edge(self):
        """Independent of export_mech.py: faces measured on the footprints' own drawings."""
        def face(ref, corners, side):
            return round(self.of(self.parts[ref], corners).bounds[side], 2)
        self.assertEqual(face("J2", (-4.47, -3.675, 4.47, 3.675), 1), 0)
        for ref in ("J3", "J4", "J5"):
            self.assertEqual(face(ref, (-4, -1.2, 4.2, 12.8), 1), 0.8)
        for n in range(6, 12):
            self.assertEqual(face(f"J{n}", (-7.35, -2.09, 16.95, 13.66), 1), -0.4)
        # The card socket's lands end at its front face and need 0.3 mm of board in front of them.
        self.assertTrue(0.3 <= face("J12", (-6.925, -7.825, 6.925, 8.325), 0) <= 0.35)
        rows = sorted({round(xy(p.GetPosition())[1], 2) for p in self.parts["J1"].Pads()})
        self.assertAlmostEqual(rows[0] + 4.04 + 2.54, 75, delta=0.05)     # front of the header's plastic

    def test_holes(self):
        expected = sorted([(x, y, 3.2) for x, y in SCREWS] + [(x, y, d) for x, y, d, _ in POSTS])
        self.assertEqual(sorted((h["x"], h["y"], h["d"]) for h in self.exported["holes"]), expected)

    def test_all_parts_are_on_top(self):
        for ref, fp in self.parts.items():
            self.assertFalse(fp.IsFlipped(), ref)

    def test_mechanical_json_is_exported_from_the_board(self):
        with tempfile.TemporaryDirectory() as folder:
            out = Path(folder) / "mechanical.json"
            self.export.write_json(out, self.exported)
            self.assertEqual(out.read_text(encoding="utf-8"),
                             (MAIN / "mechanical.json").read_text(encoding="utf-8"))

    def test_every_part_has_a_known_height(self):
        for ref, fp in self.parts.items():
            name = fp.GetFPIDAsString()
            if "MountingHole" not in name:
                with self.subTest(ref):
                    self.assertTrue(any(re.search(p, name) for p, _ in self.export.HEIGHTS), name)


class Case(BoardCase):
    def test_copper_free_circles(self):
        circles = [(x, y, HEAD_R + 1) for x, y in SCREWS] + [(x, y, r + 1) for x, y, _, r in POSTS]
        for layer in (pcbnew.F_Cu, pcbnew.B_Cu):
            for net, area in self.copper(layer):
                for x, y, r in circles:
                    if area.distance(Point(x, y)) < r - 0.005:
                        self.fail(f"{net} on {self.board.GetLayerName(layer)} at the hole {x}, {y}")

    def test_parts_clear_the_holes(self):
        """1 mm around the posts, and room for the heads and a 6 mm screwdriver."""
        circles = [(x, y, 3.3) for x, y in SCREWS] + [(x, y, d / 2 + 1) for x, y, d, _ in POSTS]
        for ref, fp in self.parts.items():
            if not ref.startswith("H"):
                for x, y, r in circles:
                    with self.subTest(part=ref, hole=(x, y)):
                        self.assertGreaterEqual(self.courtyard(fp).distance(Point(x, y)), r)

    def test_heights_under_the_panel(self):
        """12.9 mm for the jacks at the rear, elsewhere 14.9 mm less what hangs from the panel."""
        panel = json.loads((ROOT / "hardware/panel/mechanical.json").read_text(encoding="utf-8"))["items"]
        hanging = []
        for ref, item in panel.items():
            w, h = item.get("size", self.export.DEFAULT_SIZE)
            low = item["height"] if item["side"] == "bottom" else \
                2.2 if re.match(r"RV|ENC|J", ref) else 0        # pins and nuts, case/README.md
            x, y = item["x"], item["y"] + PANEL_DY
            hanging.append((ref, low, box(x - w / 2, y - h / 2, x + w / 2, y + h / 2)))
        for ref, item in self.exported["items"].items():
            yard = self.courtyard(self.parts[ref])
            above = max([low for _, low, area in hanging if area.intersects(yard)], default=0)
            with self.subTest(ref):
                if re.fullmatch(r"J([3-9]|10|11)", ref):
                    self.assertLessEqual(item["height"], 12.9)
                else:
                    self.assertLessEqual(item["height"], CASE_SPACE - above - 2.2)      # 2.2 to spare everywhere
                    self.assertLessEqual(item["height"], 8.75)

    def test_tails_under_the_board(self):
        through = {ref for ref, fp in self.parts.items() for p in fp.Pads()
                   if p.HasHole() and p.GetNumber() and "ThermalVias" not in fp.GetFPIDAsString()}
        for ref, tail in TAILS.items():
            self.assertIn(ref, through)
            self.assertLessEqual(tail, 2.5)

    def test_debug_header_is_reachable(self):
        """Nothing taller than the header's posts within the width of the cable's socket."""
        socket = self.courtyard(self.parts["J200"]).buffer(1.5)
        for ref, item in self.exported["items"].items():
            if ref != "J200" and item["height"] > 3 and socket.intersects(self.courtyard(self.parts[ref])):
                self.fail(f"{ref} stands in the way of J200")


class Soldering(BoardCase):
    def test_room_for_the_iron(self):
        """0.5 mm between pads of neighbours, 1.2 mm from a small part to a tall body."""
        passive = {r: fp for r, fp in self.parts.items() if re.fullmatch(r"(R|C|FB)\d+", r)
                   and re.search(r"_0603_|_0805_", fp.GetFPIDAsString())}
        shapes = {r: [(p, self.pad_shape(p, pcbnew.F_Cu)) for p in fp.Pads() if p.IsOnLayer(pcbnew.F_Cu)]
                  for r, fp in self.parts.items()}
        for ref in passive:
            near = unary_union([s for _, s in shapes[ref]])
            for other, fp in self.parts.items():
                if other == ref or not shapes[other]:
                    continue
                gap = near.distance(unary_union([s for _, s in shapes[other]]))
                if gap < 0.5:
                    self.fail(f"{ref} and {other}: {gap:.2f} mm")
                if self.exported["items"].get(other, {"height": 0})["height"] > 3 and not other.startswith("H"):
                    body = next((self.of(fp, c) for name, c in METAL.items() if name in fp.GetFPIDAsString()), None)
                    if body and near.distance(body) < 1.2:
                        self.fail(f"{ref} is {near.distance(body):.2f} mm from the body of {other}")

    def test_vias_do_not_drink_solder(self):
        for via in self.vias:
            self.assertTrue(via.IsTented(pcbnew.F_Mask) and via.IsTented(pcbnew.B_Mask), via.GetNetname())
        pads = [(f"{ref}.{p.GetNumber()}", self.pad_shape(p, pcbnew.F_Cu)) for ref, fp in self.parts.items()
                for p in fp.Pads() if p.IsOnLayer(pcbnew.F_Cu) and not p.HasHole()]
        for via in self.vias:
            x, y = xy(via.GetPosition())
            hole = mm(via.GetDrillValue()) / 2
            for name, area in pads:
                b = area.bounds
                if b[0] - 1 < x < b[2] + 1 and b[1] - 1 < y < b[3] + 1 and name not in ("U1.129", "U403.33"):
                    if area.distance(Point(x, y)) - hole < 0.1 - 1e-4:
                        self.fail(f"via of {via.GetNetname()} at {x:.2f}, {y:.2f} is too close to {name}")

    def test_vias_and_tracks_are_not_too_fine(self):
        for via in self.vias:
            self.assertGreaterEqual(mm(via.GetWidth(pcbnew.F_Cu)), 0.45)
            self.assertGreaterEqual(mm(via.GetDrillValue()), 0.2)
        for track in self.tracks:
            self.assertGreaterEqual(mm(track.GetWidth()), 0.12)

    def silkscreen(self):
        items = [(ref, g) for ref, fp in self.parts.items() for g in [*fp.GraphicalItems(), *fp.GetFields()]]
        items += [("board", g) for g in self.board.GetDrawings()]
        for name, item in items:
            if item.GetLayer() == pcbnew.F_SilkS and (not hasattr(item, "IsVisible") or item.IsVisible()):
                out = pcbnew.SHAPE_POLY_SET()
                item.TransformShapeToPolygon(out, pcbnew.F_SilkS, 0, 5000, pcbnew.ERROR_INSIDE)
                if out.OutlineCount():
                    yield name, item, shape(out)

    def test_references_can_be_read(self):
        pads = unary_union([self.pad_shape(p, pcbnew.F_Cu) for fp in self.parts.values() for p in fp.Pads()
                            if p.IsOnLayer(pcbnew.F_Mask)])
        seen = {}
        for name, item, area in self.silkscreen():
            if name != "board" and item.GetClass() == "PCB_FIELD":
                seen[name] = area
                self.assertGreaterEqual(mm(item.GetTextHeight()), 0.8, name)
                self.assertFalse(area.intersects(pads), name)
        hidden = {r for r in self.parts if r not in seen and not r.startswith("H")}
        self.assertEqual(hidden - UNPRINTED, set())

    def numbered_pads(self):
        return {name: self.pad_shape(pads[0], pcbnew.F_Cu) for name, pads in self.pads.items()
                if not name.endswith(".") and pads[0].IsOnLayer(pcbnew.F_Cu)}

    def test_pin_1_marks(self):
        """A dot of our own at every pin 1, no other pin of any part clearly nearer to it."""
        dots = [xy(d.GetCenter()) for d in self.board.GetDrawings() if d.GetLayer() == pcbnew.F_SilkS
                and d.GetClass() == "PCB_SHAPE" and d.GetShape() == pcbnew.SHAPE_T_CIRCLE]
        pads = self.numbered_pads()
        for ref in self.parts:
            if re.fullmatch(r"U\d+|J200|J1", ref):
                own, dot = min((pads[f"{ref}.1"].distance(Point(d)), d) for d in dots)
                self.assertLess(own, 1.3, ref)
                self.assertLess(own, min(p.distance(Point(dot)) for n, p in pads.items() if n != f"{ref}.1") + 0.03, ref)

    def test_polarity_marks(self):
        pads = self.numbered_pads()
        texts = [(d.GetText(), xy(d.GetPosition())) for d in self.board.GetDrawings()
                 if d.GetLayer() == pcbnew.F_SilkS and d.GetClass() == "PCB_TEXT"]
        for ref, fp in self.parts.items():
            sign = "+" if re.fullmatch(r"C44[01]", ref) else "K" if re.fullmatch(r"D(100|102|407|501)", ref) else None
            if sign:
                self.assertTrue(any(t == sign and min(pads, key=lambda n: pads[n].distance(Point(p))) == f"{ref}.1"
                                    for t, p in texts), ref)

    def test_test_points_are_reachable(self):
        for ref, fp in self.parts.items():
            if ref.startswith("TP"):
                for other, item in self.exported["items"].items():
                    if item["height"] > 3 and other != ref:
                        self.assertGreater(self.courtyard(self.parts[other]).distance(self.courtyard(fp)), 0.5,
                                           f"{ref}, {other}")


class NearTheirPins(BoardCase):
    def capacitors(self, net):
        """[(reference, value in farad, supply pad)] between a net and ground."""
        unit = {"pF": 1e-12, "nF": 1e-9, "uF": 1e-6}
        for ref, fp in self.parts.items():
            if re.fullmatch(r"C\d+", ref):
                nets = {p.GetNetname(): p for p in fp.Pads()}
                if set(nets) == {net, "GND"}:
                    value = fp.GetValue()
                    yield ref, float(value[:-2]) * unit[value[-2:]], self.pad_shape(nets[net])

    def test_xu316_has_100nf_at_every_supply_pin(self):
        """One capacitor for each pin, all within 3 mm: a matching, not only the nearest."""
        with (MAIN / "xu316_pins.csv").open(newline="", encoding="ascii") as handle:
            supply = {f"U1.{r['pin']}": r["name"] for r in csv.DictReader(handle) if r["type"] == "PWR"}
        supply = {pin: name for pin, name in supply.items() if not name.startswith(("MIPI", "PLL"))}
        self.assertEqual(len(supply), 25)
        near = {pin: [ref for ref, value, area in self.capacitors(self.pad(pin).GetNetname())
                      if math.isclose(value, 100e-9) and area.distance(self.pad_shape(self.pad(pin))) <= 3]
                for pin in supply}
        taken = {}

        def give(pin, tried):
            for ref in near[pin]:
                if ref not in tried:
                    tried.add(ref)
                    if ref not in taken or give(taken[ref], tried):
                        taken[ref] = pin
                        return True
            return False
        for pin in supply:
            with self.subTest(pin=pin, name=supply[pin]):
                self.assertTrue(give(pin, set()), f"in reach: {near[pin]}")

    def test_bypass_capacitors(self):
        for pin, _ in BYPASS:
            net = self.pad(pin).GetNetname()
            gaps = [area.distance(self.pad_shape(self.pad(pin))) for _, value, area in self.capacitors(net)
                    if value >= 99e-9]
            with self.subTest(pin):
                self.assertLessEqual(min(gaps), 3.0)

    def test_critical_parts(self):
        for part, pin, limit in (
                ("Y200.1", "U1.34", 8), ("R201.1", "U1.33", 8), ("Y200.2", "R201.2", 4), ("C250.1", "Y200.1", 3),
                ("C251.1", "Y200.2", 3), ("C243.1", "U1.41", 3), ("FB200.2", "C243.1", 3),
                ("U107.3", "J2.A6", 4), ("U107.1", "J2.A7", 4), ("D101.1", "J2.A5", 8), ("D101.2", "J2.B5", 8),
                ("D100.1", "U100.4", 7), ("C102.1", "U100.2", 4), ("R110.1", "U100.7", 4), ("R112.1", "U100.8", 4),
                ("R311.1", "U304.5", 4), ("C400.1", "U400.2", 4.5), ("C400.2", "U400.4", 5),
                ("C471.1", "U405.5", 3), ("C471.2", "U405.3", 3), ("R300.1", "U1.107", 8),
                ("R131.1", "U102.6", 3), ("R151.1", "U103.6", 3), ("R483.1", "U406.6", 5), ("R482.2", "U406.6", 5),
                ("R152.1", "C240.1", 3), ("R402.1", "U1.22", 16), ("R406.1", "U403.5", 8), ("C260.1", "U2.8", 3)):
            with self.subTest(part=part, pin=pin):
                self.assertLessEqual(self.gap(part, pin), limit)

    def test_supervisor_measures_at_the_output_capacitor(self):
        """docs/power-budget.md: R150 and R164 meet +0V9 at C131, to keep the 6 mV of margin."""
        self.assertLessEqual(self.gap("R164.1", "C131.1"), 6)
        self.assertLessEqual(self.gap("R150.1", "C131.1"), 6)

    def test_protection_is_at_the_connector(self):
        for diode, pin in (("D400.1", "J11.T"), ("D401.1", "J10.T"), ("D404.1", "J9.T"), ("D405.1", "J8.T"),
                           ("D406.1", "J7.T"), ("D402.1", "J6.T"), ("D500.2", "J3.T"), ("U502.1", "J4.T"),
                           ("U305.6", "J12.5"), ("U306.1", "J12.7")):
            with self.subTest(diode):
                self.assertLessEqual(self.gap(diode, pin), 13)      # J6 to J11: their bodies are 7 mm deeper than T


class MakersLayouts(BoardCase):
    """Turned as a whole a layout stays the same; mirrored it does not. So each test first
    reads the way the chip lies from two of its own pins, then compares the parts around it."""

    def frame(self, origin, right_from, right_to):
        """Coordinates as in the maker's figure: x along right_from to right_to, y upwards, top view."""
        (x0, y0), a, b = self.at(origin), self.at(right_from), self.at(right_to)
        length = math.dist(a, b)
        c, s = (b[0] - a[0]) / length, (b[1] - a[1]) / length

        def place(name):
            x, y = self.at(name)
            dx, dy = x - x0, y - y0
            return dx * c + dy * s, dx * s - dy * c
        return place

    @staticmethod
    def turning(points):
        """Area of a loop, positive if it runs anticlockwise in the figure."""
        return sum(a[0] * b[1] - b[0] * a[1] for a, b in zip(points, points[1:] + points[:1])) / 2

    def test_bucks(self):
        """TPS62A02A, SLUSEG9E page 18, figure 8-25: VIN top left, SW top right, L1 above SW,
        C1 left with ground above, C2 right with VOUT above, R2 and R1 below."""
        for chip, choke, c_in, c_out, r_top, r_low in (("U102", "L100", "C110", "C111", "R130", "R131"),
                                                      ("U103", "L101", "C130", "C131", "R150", "R151")):
            f = self.frame(f"{chip}.5", f"{chip}.5", f"{chip}.2")
            vin, sw, fb, en, gnd = (f(f"{chip}.{n}") for n in (4, 3, 6, 1, 2))
            with self.subTest(chip):
                self.assertTrue(vin[1] > 0 > fb[1] and sw[1] > 0 > en[1] and sw[0] > vin[0])
                coil_sw, out = f(f"{choke}.1"), f(f"{choke}.2")
                self.assertTrue(abs(coil_sw[0] - sw[0]) < 1 and 0 < coil_sw[1] - sw[1] < 5)
                self.assertTrue(out[0] > coil_sw[0] + 2 and abs(out[1] - coil_sw[1]) < 0.1)
                cin, cin_gnd = f(f"{c_in}.1"), f(f"{c_in}.2")
                self.assertTrue(vin[0] - 3.5 < cin[0] < vin[0] and cin_gnd[1] > cin[1] and abs(cin[1] - vin[1]) < 1.2)
                vout, vout_gnd = f(f"{c_out}.1"), f(f"{c_out}.2")
                self.assertTrue(vout[0] > gnd[0] + 1 and vout[1] > vout_gnd[1] and vout[1] < out[1])
                self.assertLess(abs(vout_gnd[1] - gnd[1]), 2)
                low, top = f(f"{r_low}.1"), f(f"{r_top}.2")
                self.assertTrue(top[1] < low[1] < fb[1] and abs(low[0] - fb[0]) < 1)
                self.assertGreater(f(f"{r_low}.2")[0], low[0])
                self.assertLess(self.turning([sw, coil_sw, out, vout, vout_gnd, gnd]), -5)       # clockwise
                self.assertGreater(self.turning([vin, cin_gnd, cin]), 0)                         # C1 as drawn
                self.assertLess(self.gap(f"{choke}.1", f"{chip}.3"), 3)

    def test_input_switch(self):
        """TPS25921A, SLVSCE1C page 30, figure 52: IN bottom left, its capacitor and clamp at the left
        between ground above and IN below; OUT bottom right; CSS, RILIM and ROVP at their pins."""
        f = self.frame("U100.4", "U100.4", "U100.5")
        self.assertGreater(f("U100.1")[1], 3)
        for part in ("C100", "C101"):
            hot, gnd = f(f"{part}.1"), f(f"{part}.2")
            self.assertTrue(hot[0] < -1 and gnd[1] > hot[1] and abs(hot[1]) < 2, part)
        self.assertLess(f("D100.1")[0], -1)
        self.assertLess(f("C102.1")[0], 0)
        self.assertGreater(f("R110.1")[0], 4)

    def test_charge_pump(self):
        """TPS60403, SLVS324C page 21, figure 11-1: OUT, IN, CFLY- at the top from right to left,
        CFLY above them, CIN left, COUT right, with their grounds below."""
        f = self.frame("U405.2", "U405.3", "U405.1")
        self.assertLess(f("U405.4")[1], -1)
        fly_n, fly_p = f("C471.2"), f("C471.1")
        self.assertTrue(fly_n[1] > 1 and fly_p[1] > 1 and fly_n[0] < fly_p[0])
        supply, supply_gnd, out, out_gnd = (f(n) for n in ("C470.1", "C470.2", "C472.1", "C472.2"))
        self.assertTrue(supply[0] < f("U405.3")[0] and supply_gnd[1] < supply[1])
        self.assertTrue(out[0] > f("U405.1")[0] and out_gnd[1] < out[1])

    def test_dac(self):
        """PCM5102A, SLAS859C page 34, figure 43: seen with pin 1 top left, the flying capacitor above
        the chip with CAPP at the left, CPVDD, VNEG and AVDD capacitors left, DVDD and LDOO right."""
        f = self.frame("U400.1", "U400.1", "U400.20")
        self.assertLess(f("U400.10")[1], -5)
        self.assertTrue(f("C400.1")[1] > 0.5 and f("C400.2")[1] > 0.5 and f("C400.1")[0] < f("C400.2")[0])
        for name in ("C403.1", "C401.1", "C405.1", "R420.1", "R425.1"):
            self.assertLess(f(name)[0], -0.5, name)
        for name in ("C407.1", "C402.1"):
            self.assertGreater(f(name)[0], f("U400.20")[0] + 0.5, name)
        self.assertLess(self.gap("C401.1", "U400.5"), 2.5)
        self.assertLess(self.gap("C403.1", "U400.1"), 2.5)

    def test_codec(self):
        """TLV320AIC3204, SLOS602E page 45, figure 26: with pins 1 to 8 at the top, the supply capacitors
        are outside their own side of the chip, and headphones and inputs lie on opposite sides."""
        f = self.frame("U403.33", "U403.8", "U403.1")
        self.assertGreater(f("U403.4")[1], 2)
        for part, side in (("C438", (0, 1)), ("C435", (1, 0)), ("C431", (1, 0)), ("C433", (0, -1)), ("C436", (0, -1))):
            x, y = f(f"{part}.1")
            self.assertGreater(x * side[0] + y * side[1], 2.6, part)
        self.assertGreater(f("C440.1")[0], 2.5)
        self.assertLess(f("C486.2")[0], -2.5)

    def test_usb_protection(self):
        """USBLC6-2, DS4260 page 6, figures 6 and 7: the lines pass through the part, connector side at
        pins 1 to 3, and keep their order, so that the pair needs no crossing behind it."""
        self.assertLess(self.at("U107.2")[1], self.at("U107.5")[1])
        self.assertLess(self.at("U107.2")[1] - self.at("J2.A6")[1], 5)
        chip = self.at("U1.60")[0] < self.at("U1.59")[0]
        dp, dm = (next(p for p in self.parts["U107"].Pads() if p.GetNetname() == n) for n in ("USB_DP", "USB_DM"))
        self.assertEqual(xy(dp.GetPosition())[0] < xy(dm.GetPosition())[0], chip)
        self.assertLess(self.at("J2.A6")[0], self.at("J2.B7")[0])


class Copper(BoardCase):
    def layer(self, name):
        return {"F": pcbnew.F_Cu, "In1": pcbnew.In1_Cu, "In2": pcbnew.In2_Cu, "B": pcbnew.B_Cu}[name]

    def test_ground_layer_is_whole(self):
        layer = self.layer("In1")
        self.assertEqual([t.GetNetname() for t in self.tracks if t.GetLayer() == layer], [])
        zones = [z for z in self.zones if z.IsOnLayer(layer)]
        self.assertEqual([z.GetNetname() for z in zones], ["GND"])
        plane = shape(zones[0].GetFilledPolysList(layer))
        self.assertEqual(plane.geom_type, "Polygon")
        self.assertGreater(Polygon(plane.exterior).area, 171 * 74 * 0.99)
        pins = [xy(p.GetPosition()) for ref, fp in self.parts.items()
                if ref not in ("U1", "U403") for p in fp.Pads() if p.HasHole()]
        for hole in plane.interiors:                # no slot: a row of vias must not cut the plane
            x0, y0, x1, y1 = hole.bounds
            area = Polygon(hole)
            post = any(area.contains(Point(h["x"], h["y"])) for h in self.exported["holes"])
            jack = any(area.contains(Point(p)) for p in pins)
            self.assertLess(max(x1 - x0, y1 - y0), 9 if post else 6.5 if jack else 3.0, f"at {x0:.1f}, {y0:.1f}")

    def test_power_layer_has_no_signals(self):
        rails = {"+5V", "+3V3", "+1V8", "+0V9", "+3V3A", "GND"}
        layer = self.layer("In2")
        self.assertEqual([t.GetNetname() for t in self.tracks if t.GetLayer() == layer], [])
        self.assertEqual({z.GetNetname() for z in self.zones if z.IsOnLayer(layer)}, rails)

    def test_fast_tracks_do_not_cross_a_split(self):
        """The layer under the front is whole; under the back are the supply areas."""
        areas = [shape(z.GetFilledPolysList(pcbnew.In2_Cu)).buffer(0.5).buffer(-0.5)      # a via at the border
                 for z in self.zones if z.IsOnLayer(pcbnew.In2_Cu)]                         # leaves a notch
        solid = [unary_union([Polygon(p.exterior) for p in getattr(a, "geoms", [a])]) for a in areas]
        for track in self.tracks:
            if track.GetLayer() == pcbnew.B_Cu and FAST.fullmatch(track.GetNetname()):
                line = LineString([xy(track.GetStart()), xy(track.GetEnd())])
                for via in self.vias:                   # a via has a hole of its own in the layer
                    if via.GetNetname() == track.GetNetname():
                        line = line.difference(Point(xy(via.GetPosition())).buffer(0.5))
                self.assertTrue(line.is_empty or any(a.contains(line) for a in solid), f"{track.GetNetname()} at {line.bounds}")

    def stackup(self):
        rows = re.findall(r'^\t\t\t\(layer "([^"]+)" \(type(.*)$', BOARD.read_text(encoding="utf-8"), re.M)
        return {name: {k: float(v) for k, v in re.findall(r"\((thickness|epsilon_r) ([\d.]+)\)", rest)}
                for name, rest in rows}

    def test_stackup_is_1_6_mm(self):
        stack = self.stackup()
        self.assertAlmostEqual(sum(v.get("thickness", 0) for v in stack.values()), 1.6, delta=0.05)

    def test_solder_mask_is_green(self):
        """As fab/README.md orders it: green holds the narrowest strips between pins."""
        text = BOARD.read_text(encoding="utf-8")
        self.assertEqual(re.findall(r'Solder Mask"\)\s*\(color "(\w+)"\)', text), ["Green", "Green"])

    def pair(self):
        return {net: [t for t in self.tracks if t.GetNetname() == net] for net in ("USB_DP", "USB_DM")}

    def test_usb_pair(self):
        pair = self.pair()
        for net, tracks in pair.items():
            self.assertTrue(tracks, net)
            self.assertEqual({t.GetLayer() for t in tracks}, {pcbnew.F_Cu})
            self.assertFalse([v for v in self.vias if v.GetNetname() == net])
        lengths = [sum(mm(t.GetLength()) for t in tracks) for tracks in pair.values()]
        self.assertLess(abs(lengths[0] - lengths[1]), 1)
        lines = [unary_union([LineString([xy(t.GetStart()), xy(t.GetEnd())]) for t in ts]) for ts in pair.values()]
        widths = {round(mm(t.GetWidth()), 3) for ts in pair.values() for t in ts if mm(t.GetLength()) > 1}
        self.assertEqual(len(widths), 1)
        (width,) = widths
        coupled, total = 0, 0
        gaps = []
        for n in range(int(lines[0].length / 0.25)):
            d = lines[1].distance(lines[0].interpolate(n * 0.25)) if lines[0].geom_type == "LineString" else None
            if d is None:
                break
            total += 1
            coupled += d < 0.5
            gaps.append(d)
        dp = pair["USB_DP"]
        longest = max(dp, key=lambda t: t.GetLength())
        middle = Point((xy(longest.GetStart())[0] + xy(longest.GetEnd())[0]) / 2,
                       (xy(longest.GetStart())[1] + xy(longest.GetEnd())[1]) / 2)
        gap = middle.distance(lines[1]) - width
        stack = self.stackup()
        ohm = pair_impedance(width, gap, stack["dielectric 1"]["thickness"], stack["dielectric 1"]["epsilon_r"])
        self.assertAlmostEqual(ohm, 90, delta=4)
        far = sum(mm(t.GetLength()) for t in dp
                  if Point((xy(t.GetStart())[0] + xy(t.GetEnd())[0]) / 2,
                           (xy(t.GetStart())[1] + xy(t.GetEnd())[1]) / 2).distance(lines[1]) > width + gap + 0.05)
        self.assertLess(far, 6)                             # only where it spreads to the pads

    def test_usb_pair_keeps_its_distance(self):
        """XU316 datasheet page 30 (PDF 31), figures 29 and 30: 0.51 mm to slow, 1.27 mm to fast signals."""
        area = unary_union([self.track_shape(t) for ts in self.pair().values() for t in ts])
        ends = unary_union([self.courtyard(self.parts[ref]).buffer(0.6) for ref in ("U1", "U107")])
        area = area.difference(ends)
        for net, other in self.copper(pcbnew.F_Cu, lambda n: n not in ("GND", "") and not n.startswith("USB_")):
            other = other.difference(ends)
            self.assertGreater(9 if other.is_empty else area.distance(other),
                               1.27 if NOISY.fullmatch(net) and not SLOW.fullmatch(net) else 0.51, net)

    def test_no_live_copper_under_metal(self):
        """Under the USB shell, the jacks, the card socket, the crystal and the chokes, on their side.
        A part's own tracks may leave its pads, 1 mm at most."""
        layer = pcbnew.F_Cu
        live = [(net, area) for net, area in self.copper(layer, lambda n: n != "GND", pads=False)]
        for ref, fp in self.parts.items():
            corners = next((c for name, c in METAL.items() if name in fp.GetFPIDAsString()), None)
            if not corners:
                continue
            body = self.of(fp, corners)
            own = {}
            for p in fp.Pads():
                own.setdefault(p.GetNetname(), []).append(self.pad_shape(p, layer).buffer(1.0))
            for net, area in live:
                part = area.intersection(body)
                if net in own:
                    part = part.difference(unary_union(own[net]))
                self.assertLess(part.area, 0.01, f"{net} under {ref} at {[round(v, 1) for v in part.bounds]}")

    def test_exposed_pads_have_ground_vias(self):
        area = self.pad_shape(self.pad("U1.129"))
        inside = [v for v in self.vias if area.contains(Point(xy(v.GetPosition())))]
        holes = [p for p in self.pads["U1.129"] if p.HasHole()]
        self.assertGreaterEqual(len(inside) + len(holes), 16)       # XU316 datasheet, PDF page 33
        self.assertGreaterEqual(len([p for p in self.pads["U403.33"] if p.HasHole()]), 9)

    def carried(self, net, width, start):
        """Pads that a pad reaches on the outer layers through tracks of a width and areas, and the holes used."""
        pieces = [((t.GetLayer(),), self.track_shape(t), None) for t in self.tracks
                  if t.GetNetname() == net and mm(t.GetWidth()) >= width - 1e-6]
        pieces += [((layer,), part, None) for layer in (pcbnew.F_Cu, pcbnew.B_Cu) for z in self.zones
                   if z.GetNetname() == net and z.IsOnLayer(layer)
                   for part in getattr(shape(z.GetFilledPolysList(layer)), "geoms", [shape(z.GetFilledPolysList(layer))])]
        pieces += [((pcbnew.F_Cu, pcbnew.B_Cu), self.via_shape(v), v) for v in self.vias if v.GetNetname() == net]
        pieces += [((pcbnew.F_Cu,), self.pad_shape(p, pcbnew.F_Cu), name) for name, pads in self.pads.items() for p in pads
                   if p.GetNetname() == net and p.IsOnLayer(pcbnew.F_Cu)]
        found = [p for p in pieces if p[2] == start]
        rest = [p for p in pieces if p[2] != start]
        for one in found:                           # grows while it runs
            near = [p for p in rest if set(p[0]) & set(one[0]) and p[1].intersects(one[1])]
            found += near
            rest = [p for p in rest if not any(p is n for n in near)]
        return {p[2] for p in found if isinstance(p[2], str)}, [p[2] for p in found if p[2] and not isinstance(p[2], str)]

    def test_supplies_have_wide_copper(self):
        """The card draws up to 0.57 A, FB100 feeds the whole analogue part, the core 0.84 A, VBUS up to 1.57 A."""
        pads, vias = self.carried("+3V3_CARD", 0.5, "U304.6")
        self.assertLessEqual({"C311.1", "C312.1", "J12.4"}, pads)
        self.assertGreaterEqual(len(vias), 4)
        pads, vias = self.carried("+5V", 0.8, "FB100.1")
        supplied = [v for v in vias if mm(v.GetDrillValue()) >= 0.3 and any(
            z.GetNetname() == "+5V" and z.IsOnLayer(pcbnew.In2_Cu)
            and shape(z.GetFilledPolysList(pcbnew.In2_Cu)).distance(Point(xy(v.GetPosition()))) < 0.35 for z in self.zones)]
        self.assertGreaterEqual((len(vias), len(supplied)), (4, 2))
        self.assertLessEqual({"C140.1", "U105.1"}, self.carried("+5V_A", 0.8, "FB100.2")[0])
        for net, necks in NECKS.items():
            areas = [shape(z.GetFilledPolysList(pcbnew.In2_Cu)) for z in self.zones
                     if z.GetNetname() == net and z.IsOnLayer(pcbnew.In2_Cu)]
            mine = {name for name, pads in self.pads.items() if pads[0].GetNetname() == net}
            self.assertLessEqual(set(necks), mine)
            for name in sorted(mine):
                width = necks.get(name, 0.5)
                down = [v for v in self.carried(net, width, name)[1]
                        if any(a.distance(Point(xy(v.GetPosition()))) < 0.35 for a in areas)]
                with self.subTest(net=net, pad=name, width=width):
                    self.assertGreaterEqual(len(down), {"U105.5": 2, "L101.2": 6}.get(name, 1))
        users = {name for name, pads in self.pads.items() if pads[0].GetNetname() == "VBUS"} - VBUS_SENSE
        pads, vias = self.carried("VBUS", 0.5, "U100.4")
        self.assertEqual(pads, users)
        self.assertGreaterEqual(len([v for v in vias if mm(v.GetDrillValue()) >= 0.3]), 4)

    def test_nothing_between_crystal_and_processor(self):
        """No signal on the front and no via of one between the crystal, its parts and pins 33 and 34."""
        nets = {"XIN", "XOUT", "XTAL_OUT"}
        area = unary_union([self.track_shape(t) for t in self.tracks if t.GetNetname() in nets]
                           + [self.pad_shape(p, pcbnew.F_Cu) for ref, fp in self.parts.items() if ref != "U1"
                              for p in fp.Pads() if p.GetNetname() in nets]).convex_hull.buffer(0.35)
        for net, other in self.copper(pcbnew.F_Cu, lambda n: n not in nets and n != "GND" and n[:1] != "+", pads=False):
            self.assertFalse(other.intersects(area), f"{net} at {[round(v, 1) for v in other.bounds]}")

    def test_surge_clamp_has_a_solid_way_to_ground(self):
        pad = self.pad("D100.2")
        self.assertEqual(pad.GetLocalZoneConnection(), pcbnew.ZONE_CONNECTION_FULL)
        near = [v for v in self.vias if v.GetNetname() == "GND" and mm(v.GetDrillValue()) >= 0.3
                and self.pad_shape(pad).distance(Point(xy(v.GetPosition()))) < 1]
        self.assertGreaterEqual(len(near), 3)

    def test_holes_keep_0_2_mm_from_copper(self):
        """0.2 mm for the maker; only the pegs of J2 are nearer to pads, as GCT draws them."""
        rules = json.loads((MAIN / "main.kicad_pro").read_text(encoding="utf-8"))["board"]["design_settings"]["rules"]
        self.assertGreaterEqual(rules["min_hole_clearance"], 0.2)
        own = re.findall(r"\(condition (.*)\)\)", (MAIN / "main.kicad_dru").read_text(encoding="utf-8"))
        self.assertEqual(own, ["\"A.memberOfFootprint('J2') && B.memberOfFootprint('J2')\""])

    def test_no_live_track_along_the_edge(self):
        """1 mm at least, so that a rough or chipped edge cannot cut one. The ground pour may come nearer."""
        inside = box(1, 1, 171, 74)
        for track in self.tracks:
            if track.GetNetname() != "GND":
                area = self.track_shape(track)
                self.assertTrue(inside.contains(area), f"{track.GetNetname()} at {[round(v, 2) for v in area.bounds]}")

    def test_few_other_vias_under_the_processor(self):
        """XU316 datasheet, PDF page 97, checklist: ground plane under the chip stays whole."""
        x, y = xy(self.parts["U1"].GetPosition())
        body = box(x - 7, y - 7, x + 7, y + 7)
        others = [v for v in self.vias if v.GetNetname() != "GND" and body.contains(Point(xy(v.GetPosition())))]
        self.assertLessEqual(len(others), 24)

    def test_quiet_and_noisy_nets_are_apart(self):
        """Tracks, vias, areas and pads."""
        near = []
        for layer in (pcbnew.F_Cu, pcbnew.B_Cu):
            quiet = self.copper(layer, lambda n: bool(ANALOG.fullmatch(n)))
            noisy = self.copper(layer, lambda n: bool(NOISY.fullmatch(n)))
            for a, one in quiet:
                for b, two in noisy:
                    if one.distance(two) > QUIET_GAP:
                        continue
                    for chip, *pins in SAME_CHIP:
                        pins = [self.pad(f"{chip}.{n}") for n in pins]
                        if [p.GetNetname() for p in pins] == [a, b]:
                            one, two = (s.difference(Point(xy(p.GetPosition())).buffer(1)) for p, s in zip(pins, (one, two)))
                    if one.is_empty or two.is_empty or one.distance(two) > QUIET_GAP:
                        continue
                    x, y = nearest_points(one, two)[0].coords[0]
                    near.append(f"{a} and {b}: {one.distance(two):.2f} mm at ({x:.1f}, {y:.1f}) "
                                f"{self.board.GetLayerName(layer)}")
        self.assertFalse(near, "\n" + "\n".join(sorted(set(near))))

    def test_analogue_regulator_output_is_whole(self):
        """NCP164/D page 7: U105's output and its two capacitors on one piece of top copper, no plane needed."""
        joined = unary_union([s for n, s in self.copper(pcbnew.F_Cu, lambda n: n == "+3V3A")])
        pads = [next(self.pad_shape(p, pcbnew.F_Cu) for p in self.parts[ref].Pads() if p.GetNumber() == pin)
                for ref, pin in (("U105", "5"), ("C141", "1"), ("C142", "1"))]
        self.assertTrue(any(all(piece.buffer(0.001).contains(pad) for pad in pads) for piece in joined.geoms))

    def lengths(self, nets):
        """Copper length of whole nets, vias not counted."""
        return {n: sum(mm(t.GetLength()) for t in self.tracks if t.GetNetname() == n) for n in nets}

    def assert_matched(self, nets, limit=5):
        lengths = self.lengths(nets)
        self.assertGreater(min(lengths.values()), 0, lengths)
        self.assertLessEqual(max(lengths.values()) - min(lengths.values()), limit, lengths)

    def test_psram_group_is_matched(self):
        self.assert_matched([f"PSRAM_D{n}" for n in range(8)])

    def test_card_group_is_matched(self):
        self.assert_matched([f"CARD_{n}" for n in ("D0", "D1", "D2", "D3", "CMD", "CLK")])

    # --- KiCad's own check

    @classmethod
    def report(cls):
        if not hasattr(Copper, "drc"):
            with tempfile.TemporaryDirectory() as folder:
                out = Path(folder) / "drc.json"
                subprocess.run([KCLI, "pcb", "drc", "--format", "json", "--severity-all", "--schematic-parity",
                                "-o", str(out), str(BOARD)], check=True, capture_output=True)
                Copper.drc = json.loads(out.read_text(encoding="utf-8"))
        return Copper.drc

    def test_drc_has_no_violations(self):
        found = [f"{v['type']}: {', '.join(i['description'] for i in v['items'])}" for v in self.report()["violations"]]
        self.assertEqual(found, [])

    def test_board_matches_the_schematic(self):
        self.assertEqual([v["type"] for v in self.report()["schematic_parity"]], [])

    def test_everything_is_connected(self):
        self.assertEqual(len(self.report()["unconnected_items"]), 0)


if __name__ == "__main__":
    unittest.main()
