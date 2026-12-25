"""Checks the finished panel board: placement, room for the case, and copper.

Needs pcbnew and shapely, which only KiCad's own Python has. Any other Python runs
this file again with that one, so `python -m unittest` covers it as well.

Set PANEL_BOARD to check another copy of the board.
"""
import json
import math
import os
import re
import subprocess
import sys
import tempfile
import unittest
from itertools import product
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
KCLI = os.environ.get("KCLI", "C:/Program Files/KiCad/10.0/bin/kicad-cli.exe")
KICAD_PYTHON = os.environ.get("KICAD_PYTHON", str(Path(KCLI).with_name("python.exe")))
PANEL = ROOT / "hardware/panel"
BOARD = Path(os.environ.get("PANEL_BOARD", PANEL / "panel.kicad_pcb"))

try:
    import pcbnew
    from shapely.geometry import LineString, Point, Polygon, box
    from shapely.ops import unary_union
except ImportError:
    pcbnew = None

# From the plan's "Control centres" table.
PADS = [(x, y) for y in (93, 123, 153, 183) for x in (21, 51, 81, 111)] + [(153, 46)]
BUTTONS = [(x, 85.5 + 15 * n) for n in range(8) for x in (135, 149, 163)]
BUTTONS += [(15 + 20.3 * n, 70) for n in range(8)]
CENTRES = {f"PAD{n}": c for n, c in enumerate(PADS, 1)}
CENTRES.update({f"SW{n}": c for n, c in enumerate(BUTTONS, 1)})
CENTRES.update({f"LED{n}": c for n, c in enumerate(PADS, 1)})
CENTRES.update({f"LED{n + 17}": (x, y - 4.6) for n, (x, y) in enumerate(BUTTONS, 1)})
CENTRES.update({"RV1": (103, 18), "RV2": (128, 18), "RV3": (153, 18), "RV4": (103, 46),
                "ENC1": (128, 46), "J2": (48.5, 31.5), "J1": (149, 106.7)})
SHAFTS = {"RV1", "RV2", "RV3", "RV4", "ENC1"}       # 7.5, 2.5 in the footprint's own frame

# From the case README, "Rules for the boards": posts under the board (x, y, radius).
CORNERS = list(product((6, 36, 66, 96, 126), (78, 108, 138, 168, 198)))
SIDES = list(product((21, 51, 81, 111), (78, 108, 138, 168, 198)))
SIDES += list(product((6, 36, 66, 96, 126), (93, 123, 153, 183)))
POSTS = [(x, y, 4.0) for x, y in CORNERS] + [(x, y, 3.0) for x, y in SIDES]
POSTS += [(139.5, 32.5, 3.5), (139.5, 59.5, 3.5), (166.5, 59.5, 3.5)]

QUIET = re.compile(r"PAD\d+_(SENSE|MUX|ADC)|PAD_MUX|PAD_ADC|VREG_AVDD")
NOISY = re.compile(r"LED\d+_DIN|LED_DATA.*|SCREEN_(BL|SCK|MOSI)|VREG_LX")
SCAN = re.compile(r"MUX_S\d|ROW\d|COL\d")         # still while the firmware converts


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


@unittest.skipIf(pcbnew, "already KiCad's Python")
class WithKicadsPython(unittest.TestCase):
    def test_board(self):
        run = subprocess.run([KICAD_PYTHON, "-m", "unittest", "tools.tests.test_panel_board"],
                             cwd=ROOT, capture_output=True, text=True)
        self.assertEqual(run.returncode, 0, run.stderr)


@unittest.skipUnless(pcbnew, "needs KiCad's Python")
class PanelBoard(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.board = pcbnew.LoadBoard(str(BOARD))
        cls.parts = {fp.GetReference(): fp for fp in cls.board.GetFootprints()}
        cls.tracks = [t for t in cls.board.GetTracks() if t.GetClass() != "PCB_VIA"]
        cls.vias = [t for t in cls.board.GetTracks() if t.GetClass() == "PCB_VIA"]
        cls.layers = {"F": pcbnew.F_Cu, "In1": pcbnew.In1_Cu, "In2": pcbnew.In2_Cu, "B": pcbnew.B_Cu}
        sys.path.insert(0, str(ROOT))
        from tools import export_mech
        cls.export = export_mech
        cls.exported = export_mech.board_json(BOARD)

    # --- Helpers

    def pad(self, name):
        ref, number = name.split(".")
        return next(p for p in self.parts[ref].Pads() if p.GetNumber() == number)

    @staticmethod
    def pad_shape(pad, layer=None):
        layer = pad.GetPrincipalLayer() if layer is None else layer
        out = pcbnew.SHAPE_POLY_SET()
        pad.TransformShapeToPolygon(out, layer, 0, 2000, pcbnew.ERROR_INSIDE)
        return shape(out)

    @staticmethod
    def track_shape(track):
        line = LineString([xy(track.GetStart()), xy(track.GetEnd())])
        return line.buffer(mm(track.GetWidth()) / 2)

    @staticmethod
    def via_shape(via):
        return Point(xy(via.GetPosition())).buffer(mm(via.GetWidth(pcbnew.F_Cu)) / 2)

    def courtyard(self, fp):
        layer = pcbnew.B_CrtYd if fp.IsFlipped() else pcbnew.F_CrtYd
        yard = fp.GetCourtyard(layer)
        return shape(yard) if yard.OutlineCount() else unary_union(
            [self.pad_shape(p) for p in fp.Pads()])

    def copper(self, layer, keep=lambda net: True, pads=True, zones=True):
        """[(net, shape)] of all copper on one layer."""
        items = [(t.GetNetname(), self.track_shape(t)) for t in self.tracks
                 if t.GetLayer() == layer and keep(t.GetNetname())]
        items += [(v.GetNetname(), self.via_shape(v)) for v in self.vias if keep(v.GetNetname())]
        if pads:
            items += [(p.GetNetname(), self.pad_shape(p, layer)) for fp in self.parts.values()
                      for p in fp.Pads() if p.IsOnLayer(layer) and keep(p.GetNetname())]
        if zones:
            items += [(z.GetNetname(), shape(z.GetFilledPolysList(layer)))
                      for z in self.board.Zones()
                      if not z.GetIsRuleArea() and z.IsOnLayer(layer) and keep(z.GetNetname())]
        return items

    # --- Placement

    def test_outline_172x200(self):
        self.assertEqual(self.exported["outline"], [172, 200])
        (edge,) = [d for d in self.board.GetDrawings() if d.GetLayer() == pcbnew.Edge_Cuts]
        self.assertEqual((edge.GetShape(), xy(edge.GetStart()), xy(edge.GetEnd())),
                         (pcbnew.SHAPE_T_RECT, (0, 0), (172, 200)))     # all positions count from here
        self.assertEqual(self.exported["thickness"], 1.6)
        self.assertEqual(self.board.GetCopperLayerCount(), 4)

    def test_control_positions(self):
        for ref, centre in CENTRES.items():
            fp = self.parts[ref]
            if ref in SHAFTS:
                turn = math.radians(fp.GetOrientationDegrees())
                x, y = xy(fp.GetPosition())
                at = (x + 7.5 * math.cos(turn) + 2.5 * math.sin(turn),
                      y + 2.5 * math.cos(turn) - 7.5 * math.sin(turn))
            elif ref == "J1":
                xs, ys = zip(*(xy(p.GetPosition()) for p in fp.Pads()))
                at = (min(xs) + max(xs)) / 2, (min(ys) + max(ys)) / 2
            else:
                at = xy(fp.GetPosition())
            with self.subTest(ref):
                self.assertLess(math.dist(at, centre), 0.01)

    def test_orientation_of_controls(self):
        x, y = CENTRES["J2"]
        for n in range(1, 15):                      # header at the right, pin 1 at the bottom
            px, py = xy(self.pad(f"J2.{n}").GetPosition())
            self.assertLess(math.dist((px, py), (x + 43.25, y + 16.51 - 2.54 * (n - 1))), 0.01)
        for ref in SHAFTS:                          # terminals towards the front
            for number in ("A", "B", "C") if ref == "ENC1" else ("1", "2", "3"):
                self.assertAlmostEqual(xy(self.pad(f"{ref}.{number}").GetPosition())[1],
                                       CENTRES[ref][1] + 7.5, 2)
        x, y = CENTRES["J1"]                        # odd pins towards the front, 1 at the right
        for n in range(1, 17):
            at = (x + 8.89 - 2.54 * ((n - 1) // 2), y + (1.27 if n % 2 else -1.27))
            self.assertLess(math.dist(xy(self.pad(f"J1.{n}").GetPosition()), at), 0.01)

    def test_eight_m3_holes(self):
        mechanical = json.loads((PANEL / "mechanical.json").read_text(encoding="utf-8"))
        self.assertEqual(len(self.exported["holes"]), 8)
        self.assertEqual({h["d"] for h in self.exported["holes"]}, {3.2})
        key = sorted((h["x"], h["y"], h["d"]) for h in self.exported["holes"])
        self.assertEqual(key, sorted((h["x"], h["y"], h["d"]) for h in mechanical["holes"]))

    def test_sides(self):
        """Controls, LEDs and holes on the front, everything else on the back."""
        front = set(CENTRES) - {"J1"} | {"D33"} | {f"H{n}" for n in range(1, 9)}
        for ref, fp in self.parts.items():
            with self.subTest(ref):
                self.assertEqual(fp.IsFlipped(), ref not in front)

    def test_mechanical_json_is_exported_from_the_board(self):
        with tempfile.TemporaryDirectory() as folder:
            out = Path(folder) / "mechanical.json"
            self.export.write_json(out, self.exported)
            self.assertEqual(out.read_text(encoding="utf-8"),
                             (PANEL / "mechanical.json").read_text(encoding="utf-8"))

    def test_every_part_has_a_known_height(self):
        for ref, fp in self.parts.items():
            name = fp.GetFPIDAsString()
            if "MountingHole" not in name:
                with self.subTest(ref):
                    self.assertTrue(any(re.search(p, name) for p, _ in self.export.HEIGHTS), name)

    # --- Room for the case

    def test_underside_is_clear_for_the_posts(self):
        circles = POSTS + [(h["x"], h["y"], 4.0) for h in self.exported["holes"]]
        areas = [(f"post {x}, {y}", Point(x, y).buffer(r, 64)) for x, y, r in circles]
        areas.append(("rear strip", box(8, 0, 64, 2)))
        for ref, fp in self.parts.items():
            if ref.startswith("H"):
                continue
            if fp.IsFlipped():
                part = self.courtyard(fp)
            else:                                   # only pins that come out behind
                pins = [self.pad_shape(p, pcbnew.B_Cu) for p in fp.Pads() if p.HasHole()]
                part = unary_union(pins)
            for name, area in areas:
                with self.subTest(part=ref, area=name):
                    self.assertLess(part.intersection(area).area, 1e-3)

    def test_underside_heights(self):
        for ref, item in self.exported["items"].items():
            if item["side"] == "bottom":
                yard = self.courtyard(self.parts[ref]).bounds
                with self.subTest(ref):
                    if yard[1] < 24:
                        self.assertLessEqual(item["height"], 2.2)
                    if ref != "J1" and yard[1] < 90 and yard[2] > 136 and yard[0] < 162:
                        self.assertLessEqual(item["height"], 9)

    def test_front_patches_for_the_case(self):
        """No parts, open copper or silkscreen where the top part of the case touches."""
        areas = [Point(h["x"], h["y"]).buffer(4.0, 64) for h in self.exported["holes"]]
        areas += [Point(x, y).buffer(3.5, 64) for x, y in product((36, 66, 96), (108, 138, 168))]
        for n, (x, y) in enumerate(PADS, 1):
            near, far = (10.5, 12.2) if n == 17 else (13.0, 14.7)
            for side in (1, -1):
                areas.append(box(*sorted((x + side * near, x + side * far))[:1], y - 2,
                                 *sorted((x + side * near, x + side * far))[1:], y + 2))
                areas.append(box(x - 2, min(y + side * near, y + side * far),
                                 x + 2, max(y + side * near, y + side * far)))
        area = unary_union(areas)
        for ref, fp in self.parts.items():
            if not fp.IsFlipped() and not ref.startswith("H"):
                for p in fp.Pads():
                    with self.subTest(ref):
                        self.assertFalse(self.pad_shape(p).intersects(area))
        for name, silk in self.silkscreen(pcbnew.F_SilkS):
            with self.subTest(silk=name):
                self.assertFalse(silk.intersects(area))
        for zone in self.board.Zones():
            self.assertFalse(zone.IsOnLayer(pcbnew.F_Mask))
        for via in self.vias:
            self.assertTrue(via.IsTented(pcbnew.F_Mask) and via.IsTented(pcbnew.B_Mask))

    def test_front_parts_beside_the_pad_legs_are_low(self):
        """The legs of a pad widen above their feet: 0.8 mm is left within 3.9 mm of each."""
        areas = []
        for n, (x, y) in enumerate(PADS, 1):
            near, far = (10.5, 12.2) if n == 17 else (13.0, 14.7)
            areas += [box(x - far, y - 3.9, x - near, y + 3.9), box(x + near, y - 3.9, x + far, y + 3.9),
                      box(x - 3.9, y - far, x + 3.9, y - near), box(x - 3.9, y + near, x + 3.9, y + far)]
        area = unary_union(areas)
        for ref, item in self.exported["items"].items():
            if item["side"] == "top" and item["height"] > 0.8:
                with self.subTest(ref):
                    self.assertFalse(self.courtyard(self.parts[ref]).intersects(area))

    def silkscreen(self, layer):
        items = [(fp.GetReference(), g) for fp in self.parts.values()
                 for g in [*fp.GraphicalItems(), *fp.GetFields()]]
        items += [("board", g) for g in self.board.GetDrawings()]
        for name, item in items:
            if item.GetLayer() != layer or not item.IsVisible() if hasattr(item, "IsVisible") \
                    else item.GetLayer() != layer:
                continue
            out = pcbnew.SHAPE_POLY_SET()
            item.TransformShapeToPolygon(out, layer, 0, 5000, pcbnew.ERROR_INSIDE)
            if out.OutlineCount():
                yield name, shape(out)

    def test_nothing_under_the_screen_on_the_front(self):
        x, y = CENTRES["J2"]
        module = box(x - 45.25, y - 27.52, x + 45.25, y + 27.52)
        for ref, fp in self.parts.items():
            if not fp.IsFlipped() and ref != "J2":
                with self.subTest(ref):
                    self.assertFalse(self.courtyard(fp).intersects(module))

    def test_button_leds_clear_their_switches(self):
        """panel.kicad_dru lets these two courtyards meet, so check the bodies here."""
        def body(ref):
            boxes = [g.GetBoundingBox() for g in self.parts[ref].GraphicalItems()
                     if g.GetLayer() == pcbnew.F_Fab and g.GetClass() != "PCB_TEXT"]
            return unary_union([box(*map(mm, (b.GetLeft(), b.GetTop(), b.GetRight(), b.GetBottom())))
                                for b in boxes] + [self.pad_shape(p) for p in self.parts[ref].Pads()])
        for led, switch in product(range(18, 50), range(1, 33)):
            self.assertGreater(body_cache(body, f"LED{led}").distance(body_cache(body, f"SW{switch}")),
                               0.4, f"LED{led}, SW{switch}")

    # --- Parts that must be close

    def test_bypass_capacitors_are_near_their_pins(self):
        checked = 0
        for ref, fp in self.parts.items():
            if fp.HasField("Decouples"):
                for pin in fp.GetFieldText("Decouples").split():
                    supply = self.pad(pin)
                    own = next(p for p in fp.Pads() if p.GetNetname() == supply.GetNetname())
                    with self.subTest(capacitor=ref, pin=pin):
                        self.assertLessEqual(self.pad_shape(supply).distance(self.pad_shape(own)), 3.0)
                        checked += 1
        self.assertGreaterEqual(checked, 60)

    def test_critical_parts_are_near_the_chip(self):
        for part, pin, limit in (("Y1.1", "U1.30", 5), ("R3.1", "U1.31", 5), ("Y1.3", "R3.2", 5),
                                 ("L1.2", "U1.63", 2.7), ("C22.1", "U1.64", 1), ("C23.1", "L1.1", 1),   # L1: 2.5 in the guide
                                 ("C24.1", "U1.61", 3), ("C93.1", "U1.32", 1.5),
                                 ("U2.1", "U1.75", 8), ("U2.6", "U1.71", 14), ("D34.2", "J1.1", 6)):
            with self.subTest(part):
                gap = self.pad_shape(self.pad(part)).distance(self.pad_shape(self.pad(pin)))
                self.assertLessEqual(gap, limit)

    # --- Core regulator: RP2350 datasheet 6.3.8.1, figures 26 and 27; hardware guide, figure 4

    def from_the_back(self, name):
        """A pad in the frame of those figures: seen from the parts' side with the chip
        below, x to the right from VREG_LX, y up from the outer end of the pins."""
        x, y = xy(self.pad(name).GetPosition())
        x0, _ = xy(self.pad("U1.63").GetPosition())
        return x0 - x, self.pad_shape(self.pad("U1.63")).bounds[1] - y

    def test_regulator_is_laid_out_as_in_the_guide(self):
        at = {n: self.from_the_back(n) for n in ("L1.1", "L1.2", "C22.1", "C22.2", "C23.1", "C23.2")}
        for part in ("C22", "C23", "L1"):           # parallel to the chip's edge, supply at the left
            (x1, y1), (x2, y2) = at[f"{part}.1"], at[f"{part}.2"]
            with self.subTest(part):
                self.assertAlmostEqual(y1, y2, delta=0.05)
                self.assertLess(x1, -0.3)
                self.assertGreater(x2, 0.3)
        self.assertLess(at["C22.1"][1], at["C23.1"][1])     # chip, input, output, inductor
        self.assertLess(at["C23.1"][1], at["L1.1"][1])
        for cap, pin, most in (("C22.1", "U1.64", 1.4), ("C22.2", "U1.62", 1.4),
                               ("C23.1", "U1.64", 2.3), ("C23.2", "U1.62", 2.3)):
            with self.subTest(cap):
                self.assertLess(math.dist(*(xy(self.pad(n).GetPosition()) for n in (cap, pin))), most)

    def test_regulator_output_loop_runs_anticlockwise(self):
        """VREG_LX, L1, C23, ground, seen from the back: the other way round equals an
        inductor fitted the wrong way."""
        loop = [self.from_the_back(n) for n in ("U1.63", "L1.2", "L1.1", "C23.1", "C23.2")]
        area = sum(a[0] * b[1] - b[0] * a[1] for a, b in zip(loop, loop[1:] + loop[:1])) / 2
        self.assertGreater(area, 1)

    def test_inductor_dot_is_at_the_output(self):
        """Figure 4: the dot is at +1V1, the left end seen from the back with the chip below."""
        dots = [g for g in self.parts["L1"].GraphicalItems() if g.GetClass() == "PCB_SHAPE"
                and g.GetShape() == pcbnew.SHAPE_T_CIRCLE and g.GetLayer() == pcbnew.B_SilkS]
        self.assertEqual(len(dots), 1)
        dot = xy(dots[0].GetCenter())
        self.assertEqual(self.pad("L1.1").GetNetname(), "+1V1")
        self.assertLess(self.from_the_back("L1.1")[0], 0)
        self.assertLess(*(math.dist(dot, xy(self.pad(n).GetPosition())) for n in ("L1.1", "L1.2")))

    def test_no_copper_under_the_inductor(self):
        """None between the pads of L1 on its own layer, none under L1 and VREG_LX on the next."""
        pads = [self.pad_shape(self.pad(f"L1.{n}")) for n in (1, 2)]
        body = unary_union(pads).envelope
        between = body.difference(unary_union(pads).buffer(0.2))
        for net, item in self.copper(pcbnew.B_Cu):
            with self.subTest(net=net, layer="B"):
                self.assertLess(item.intersection(between).area, 1e-3)
        node = unary_union([body] + [s for _, s in self.copper(pcbnew.B_Cu, lambda n: n == "VREG_LX")])
        for net, item in self.copper(pcbnew.In2_Cu, lambda n: n != "VREG_LX"):
            with self.subTest(net=net, layer="In2"):
                self.assertFalse(item.intersects(node.buffer(-0.01)))

    def test_regulator_ground_meets_the_board_at_one_point(self):
        """Pin 62, C22 and C23 share one piece of copper with two adjacent vias and nothing
        else. The filter of VREG_AVDD has a via of its own."""
        ground = unary_union([s.buffer(0.005) for _, s in self.copper(pcbnew.B_Cu, lambda n: n == "GND")])
        pieces = list(getattr(ground, "geoms", [ground]))

        def piece(name):
            return next(p for p in pieces if p.intersects(self.pad_shape(self.pad(name)).buffer(-0.02)))

        def vias(copper):
            return {xy(v.GetPosition()) for v in self.vias
                    if v.GetNetname() == "GND" and copper.contains(Point(xy(v.GetPosition())).buffer(0.2))}
        power = piece("C23.2")
        found = {f"{ref}.{p.GetNumber()}" for ref, fp in self.parts.items() for p in fp.Pads()
                 if p.GetNetname() == "GND" and p.IsOnLayer(pcbnew.B_Cu)
                 and power.intersects(self.pad_shape(p, pcbnew.B_Cu).buffer(-0.02))}
        self.assertEqual(found, {"U1.62", "C22.2", "C23.2"})
        self.assertEqual(len(vias(power)), 2)
        self.assertLess(math.dist(*vias(power)), 0.75)
        for name in ("C24.2", "C18.2"):
            with self.subTest(name):
                near = [v for v in vias(piece(name)) if math.dist(v, xy(self.pad(name).GetPosition())) < 1.5]
                self.assertTrue(near)
                self.assertFalse(set(near) & vias(power))

    # --- Copper

    def test_no_copper_under_screw_heads_and_inserts(self):
        """An M3 head is 5.7 mm wide and the black mask over live copper is no insulation."""
        self.assertEqual(len(self.exported["holes"]), 8)
        for layer in (pcbnew.F_Cu, pcbnew.B_Cu):
            copper = self.copper(layer, pads=False)
            copper += [(p.GetNetname() or ref, self.pad_shape(p, layer)) for ref, fp in self.parts.items()
                       if not ref.startswith("H") for p in fp.Pads() if p.IsOnLayer(layer)]
            for hole in self.exported["holes"]:
                at = Point(hole["x"], hole["y"])
                for net, item in copper:
                    with self.subTest(hole=(hole["x"], hole["y"]), layer=layer, net=net):
                        self.assertGreaterEqual(item.distance(at), 3.49)

    def test_screen_supply_is_wide(self):
        """0.15 A over 80 mm: a strip on the second inner layer from the 3.3 V regulator's
        input to the spokes of the screen's pin."""
        reached = self.wide_path("+5V", ["U4.3"], width=0.6, vias=2)
        self.assertTrue(any(layer == pcbnew.In2_Cu and item.distance(self.pad_shape(self.pad("J2.1"), layer)) < 0.6
                            for layer, item in reached))

    def test_minimum_sizes(self):
        self.assertGreaterEqual(min(mm(t.GetWidth()) for t in self.tracks), 0.15)
        self.assertGreaterEqual(min(mm(v.GetWidth(pcbnew.F_Cu)) for v in self.vias), 0.6)
        self.assertGreaterEqual(min(mm(v.GetDrillValue()) for v in self.vias), 0.3)

    def test_via_holes_are_away_from_solder_pads(self):
        """A hole in or at a pad drinks its solder: at least 0.1 mm from the hole's edge.
        Under the chip and in force pads it does no harm."""
        holes = [(v, Point(xy(v.GetPosition())).buffer(mm(v.GetDrillValue()) / 2)) for v in self.vias]
        for ref, fp in self.parts.items():
            for pad in fp.Pads():
                if ref.startswith("PAD") or pad.HasHole() or (ref, pad.GetNumber()) in (("U1", "81"), ("U1", "")):
                    continue
                area = self.pad_shape(pad)
                with self.subTest(pad=f"{ref}.{pad.GetNumber()}"):
                    self.assertEqual([(xy(v.GetPosition()), round(hole.distance(area), 3)) for v, hole in holes
                                      if hole.distance(area) < 0.099], [])

    def test_ground_vias_under_the_processor(self):
        paddle = self.pad_shape(self.pad("U1.81"))
        inside = [v for v in self.vias if v.GetNetname() == "GND"
                  and paddle.contains(Point(xy(v.GetPosition())))]
        self.assertGreaterEqual(len(inside), 9)

    def wide_path(self, net, start, width=1.0, vias=3):
        """[(layer, shape)] of the copper at least `width` wide that starts at the pads `start`.

        Copper narrower than that is worn away first. A change of layer counts only
        where at least `vias` vias, or a pin's own plated hole, join the two pieces.
        """
        pieces = []
        for layer in self.layers.values():
            copper = unary_union([s for _, s in self.copper(layer, lambda n: n == net)])
            worn = copper.buffer(-width / 2 + 0.005).buffer(width / 2 - 0.005 + 0.01)
            pieces += [(layer, p) for p in getattr(worn, "geoms", [worn]) if not p.is_empty]
        own = [Point(xy(v.GetPosition())) for v in self.vias if v.GetNetname() == net]
        pins = [Point(xy(p.GetPosition())) for fp in self.parts.values() for p in fp.Pads()
                if p.GetNetname() == net and p.GetDrillSize().x]
        reached = {i for i, (layer, p) in enumerate(pieces) for name in start
                   if self.pad(name).IsOnLayer(layer) and p.intersects(self.pad_shape(self.pad(name), layer))}
        todo = list(reached)
        while todo:
            layer, here = pieces[todo.pop()]
            for j, (other, there) in enumerate(pieces):
                if j not in reached and other != layer:
                    both = here.intersection(there)
                    if sum(both.intersects(v) for v in own) >= vias or any(both.intersects(p) for p in pins):
                        reached.add(j)
                        todo.append(j)
        return [pieces[i] for i in reached]

    def test_5v_width(self):
        """Copper of 1.0 mm or more from J1 to the diode and both big capacitors."""
        wide = self.wide_path("+5V", ["J1.1", "J1.2"])
        for name in ("D34.2", "C1.1", "C2.1"):
            pad = self.pad(name)
            with self.subTest(name):
                self.assertTrue(any(pad.IsOnLayer(layer) and p.intersects(self.pad_shape(pad))
                                    for layer, p in wide))

    def test_led_supply_width(self):
        """The same from the diode to a point at most 4 mm from every LED."""
        wide = self.wide_path("+5V_LED", ["D34.1"])
        for n in range(1, 50):
            near = self.pad_shape(self.pad(f"LED{n}.4")).buffer(4)
            with self.subTest(led=n):
                self.assertTrue(any(p.intersects(near) for _, p in wide))

    def test_stackup(self):
        """Four copper layers, 1.6 mm with the mask, 0.5 oz or less taken for the inner ones."""
        words = BOARD.read_text(encoding="utf-8")
        rows = re.findall(r'\(layer "([^"]+)"\s*\(type "([^"]+)"\)(?:\s*\(color "[^"]+"\))?'
                          r'\s*\(thickness ([\d.]+)\)', words)
        self.assertEqual([name for name, kind, _ in rows if kind == "copper"],
                         ["F.Cu", "In1.Cu", "In2.Cu", "B.Cu"])
        self.assertAlmostEqual(sum(float(t) for *_, t in rows), 1.6, places=3)
        self.assertIn('(copper_finish "ENIG")', words)
        for via in self.vias:
            self.assertEqual(via.GetViaType(), pcbnew.VIATYPE_THROUGH)

    def inner_ground(self):
        """Fill of the first inner layer with the ground pins and vias that stand in it."""
        fills = [shape(z.GetFilledPolysList(pcbnew.In1_Cu)) for z in self.board.Zones()
                 if z.IsOnLayer(pcbnew.In1_Cu) and not z.GetIsRuleArea()]
        self.assertEqual(len(fills), 1)
        pins = [self.pad_shape(p, pcbnew.In1_Cu) for fp in self.parts.values() for p in fp.Pads()
                if p.GetNetname() == "GND" and p.GetDrillSize().x]
        return unary_union(fills + pins)

    def test_inner_layers(self):
        """The ground on the first inner layer is one piece without slots, and no track runs
        on either inner layer."""
        for track in self.tracks:
            self.assertIn(track.GetLayer(), (pcbnew.F_Cu, pcbnew.B_Cu))
        ground = self.inner_ground()
        self.assertEqual(ground.geom_type, "Polygon")
        self.assertGreater(ground.area, 0.95 * 172 * 200)
        for hole in ground.interiors:               # the largest are around screws and pot lugs
            x0, y0, x1, y1 = hole.bounds
            with self.subTest(at=(round(x0), round(y0))):
                self.assertLess(math.hypot(x1 - x0, y1 - y0), 7)

    def test_sense_lines_run_over_ground(self):
        """No pad line crosses a gap of 1.5 mm or more in the inner ground."""
        plane = self.inner_ground()
        for track in self.tracks:
            if QUIET.fullmatch(track.GetNetname()):
                bare = self.track_shape(track).difference(plane)
                for part in getattr(bare, "geoms", [bare]):
                    if not part.is_empty:
                        x0, y0, x1, y1 = part.bounds
                        with self.subTest(net=track.GetNetname(), at=(round(x0), round(y0))):
                            self.assertLess(max(x1 - x0, y1 - y0), 1.5)

    def test_no_foreign_copper_between_the_fingers(self):
        """The mask is open there: only the pad's two nets may touch it, at their own side."""
        copper = self.copper(pcbnew.F_Cu, zones=True)
        for n, (x, y) in enumerate(PADS, 1):
            edge = 9.5 if n == 17 else 12.0
            opening = box(x - edge - 0.1, y - edge - 0.1, x + edge + 0.1, y + edge + 0.1).difference(
                box(x - 3.75, y - 3.75, x + 3.75, y + 3.75))
            fp = self.parts[f"PAD{n}"]
            own = {p.GetNetname(): self.pad_shape(p) for p in fp.Pads()}
            combs = unary_union(list(own.values()))
            buses = {fp_pad.GetNetname(): box(x - edge - 1, y - edge, x - edge + 0.5, y + edge)
                     if fp_pad.GetNumber() == "1" else box(x + edge - 0.5, y - edge, x + edge + 1, y + edge)
                     for fp_pad in fp.Pads()}
            for net, item in copper:
                inside = item.intersection(opening)
                if inside.is_empty:
                    continue
                with self.subTest(pad=n, net=net):
                    self.assertIn(net, own)
                    stray = inside.difference(own[net].buffer(0.01)).difference(buses[net])
                    self.assertLess(stray.area, 1e-3)
                    others = combs.difference(own[net].buffer(0.01))
                    self.assertFalse(inside.intersects(others.buffer(-0.01)))
            for via in self.vias:
                self.assertFalse(self.via_shape(via).intersects(opening), f"via in PAD{n}")

    def test_pad_sense_lines_are_away_from_noise(self):
        for layer in self.layers.values():
            quiet = self.copper(layer, lambda n: bool(QUIET.fullmatch(n)), pads=False)
            noisy = unary_union([s for _, s in self.copper(
                layer, lambda n: bool(NOISY.fullmatch(n)), pads=False)])
            for net, item in quiet:
                with self.subTest(net=net, layer=layer):
                    self.assertGreaterEqual(item.distance(noisy), 0.5)

    def test_pad_sense_lines_do_not_run_beside_scan_lines(self):
        """These may cross at a via, but not run closer than 0.5 mm for more than 2 mm."""
        for layer in (pcbnew.F_Cu, pcbnew.B_Cu):
            quiet, scan = {}, {}
            for net, item in self.copper(layer, pads=False, zones=False):
                for kind, found in ((QUIET, quiet), (SCAN, scan)):
                    if kind.fullmatch(net):
                        found.setdefault(net, []).append(item)
            scan = {net: unary_union(items).buffer(0.499) for net, items in scan.items()}
            for net, items in quiet.items():
                line = unary_union(items)
                for other, near in scan.items():
                    close = line.intersection(near)
                    for part in getattr(close, "geoms", [close]):
                        with self.subTest(net=net, scan=other, layer=layer):
                            x0, y0, x1, y1 = part.bounds if part.area else (0, 0, 0, 0)
                            self.assertLess(math.hypot(x1 - x0, y1 - y0), 2,
                                            f"at {x0:.1f}, {y0:.1f}")

    def test_all_nets_routed(self):
        self.board.BuildConnectivity()
        self.assertEqual(self.board.GetConnectivity().GetUnconnectedCount(False), 0)

    def test_drc_is_clean(self):
        with tempfile.TemporaryDirectory() as folder:
            out = Path(folder) / "drc.json"
            run = subprocess.run([KCLI, "pcb", "drc", "--schematic-parity", "--severity-all",
                                  "--exit-code-violations", "--format", "json", "-o", str(out),
                                  str(BOARD)], capture_output=True, text=True)
            report = json.loads(out.read_text(encoding="utf-8"))
        for kind in ("violations", "unconnected_items", "schematic_parity"):
            found = [f"{v['type']}: {', '.join(i['description'] for i in v['items'])}"
                     for v in report[kind]]
            self.assertEqual(found, [], kind)
        self.assertEqual(run.returncode, 0)

    def test_no_drc_exclusions(self):
        project = json.loads((PANEL / "panel.kicad_pro").read_text(encoding="utf-8"))
        settings = project["board"]["design_settings"]
        self.assertFalse(settings.get("drc_exclusions"))
        self.assertFalse(settings.get("rule_severities"))
        self.assertEqual(settings["rules"]["min_clearance"], 0.15)
        self.assertEqual(settings["rules"]["min_track_width"], 0.15)

    # --- Silkscreen

    def test_silkscreen_texts(self):
        texts = [d.GetText() for d in self.board.GetDrawings() if d.GetClass() == "PCB_TEXT"]
        for text in ("paraSample panel", "rev A"):
            self.assertTrue(any(text in t for t in texts), text)
        for ref in ("J1", "J3"):
            self.assertIn(f"{ref} pin 1", [t.replace("\n", " ") for t in texts])

    def test_mark_of_the_pad_leds_is_at_din(self):
        """The part's own mark is at DIN, KiCad's pad 3; its library prints a 1 at DOUT."""
        dots = [xy(d.GetCenter()) for d in self.board.GetDrawings() if d.GetClass() == "PCB_SHAPE"
                and d.GetLayer() == pcbnew.F_SilkS and d.GetShape() == pcbnew.SHAPE_T_CIRCLE]
        for n in range(1, 18):
            led = self.parts[f"LED{n}"]
            with self.subTest(led=n):
                self.assertEqual([g.GetText() for g in led.GraphicalItems() if g.GetClass() == "PCB_TEXT"
                                  and g.GetLayer() == pcbnew.F_SilkS], [])
                ends = {p.GetNumber(): xy(p.GetPosition()) for p in led.Pads()}
                near = [d for d in dots if math.dist(d, xy(led.GetPosition())) < 5]
                self.assertEqual(len(near), 1)
                self.assertEqual(min(ends, key=lambda k: math.dist(ends[k], near[0])), "3")
                self.assertEqual(self.pad(f"LED{n}.3").GetNetname(), f"LED{n}_DIN")

    # --- Generator

    def test_board_matches_generator(self):
        with tempfile.TemporaryDirectory() as folder:
            out = Path(folder) / "panel.kicad_pcb"
            subprocess.run([sys.executable, str(PANEL / "gen_board.py"), "--output", str(out)],
                           check=True, capture_output=True, text=True)
            self.assertTrue(out.read_text(encoding="utf-8") == BOARD.read_text(encoding="utf-8"),
                            "panel.kicad_pcb is not what gen_board.py and routes.json give")


def body_cache(make, ref, seen={}):
    if ref not in seen:
        seen[ref] = make(ref)
    return seen[ref]


if __name__ == "__main__":
    unittest.main()
