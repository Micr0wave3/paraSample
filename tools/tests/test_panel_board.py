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

QUIET = re.compile(r"PAD\d+_(SENSE|MUX|ADC)|PAD_MUX|PAD_ADC")
NOISY = re.compile(r"LED\d+_DIN|LED_DATA.*|SCREEN_BL|SCREEN_SCK|VREG_LX")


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
        cls.layers = {"F": pcbnew.F_Cu, "B": pcbnew.B_Cu}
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
        self.assertEqual(self.exported["thickness"], 1.6)
        self.assertEqual(self.board.GetCopperLayerCount(), 2)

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
                                 ("L1.2", "U1.63", 2), ("C22.1", "U1.64", 2), ("C23.1", "L1.1", 1),
                                 ("C24.1", "U1.61", 3), ("C93.1", "U1.32", 1.5),
                                 ("U2.1", "U1.75", 8), ("U2.6", "U1.71", 14), ("D34.2", "J1.1", 6)):
            with self.subTest(part):
                gap = self.pad_shape(self.pad(part)).distance(self.pad_shape(self.pad(pin)))
                self.assertLessEqual(gap, limit)

    # --- Copper

    def test_minimum_sizes(self):
        self.assertGreaterEqual(min(mm(t.GetWidth()) for t in self.tracks), 0.15)
        self.assertGreaterEqual(min(mm(v.GetWidth(pcbnew.F_Cu)) for v in self.vias), 0.6)
        self.assertGreaterEqual(min(mm(v.GetDrillValue()) for v in self.vias), 0.3)

    def test_ground_vias_under_the_processor(self):
        paddle = self.pad_shape(self.pad("U1.81"))
        inside = [v for v in self.vias if v.GetNetname() == "GND"
                  and paddle.contains(Point(xy(v.GetPosition())))]
        self.assertGreaterEqual(len(inside), 9)

    def wide_path(self, net, start, ends, width=1.0, vias=3):
        """Names in `ends` that copper at least `width` wide reaches from the pads `start`.

        Copper narrower than that is worn away first. A change of layer counts only
        where at least `vias` vias, or a pin's own plated hole, join the two pieces.
        """
        pieces = []
        for layer in self.layers.values():
            copper = unary_union([s for _, s in self.copper(layer, lambda n: n == net)])
            worn = copper.buffer(-width / 2 + 0.005).buffer(width / 2 - 0.005 + 0.01)
            pieces += [(layer, p) for p in getattr(worn, "geoms", [worn]) if not p.is_empty]
        links = {i: set() for i in range(len(pieces))}
        for i, (layer, a) in enumerate(pieces):
            for j, (other, b) in enumerate(pieces):
                if i < j and layer != other:
                    both = a.intersection(b)
                    count = sum(both.intersects(Point(xy(v.GetPosition()))) for v in self.vias
                                if v.GetNetname() == net)
                    if count >= vias:
                        links[i].add(j)
                        links[j].add(i)

        def touching(name):
            pad = self.pad(name)
            return {i for i, (layer, p) in enumerate(pieces)
                    if pad.IsOnLayer(layer) and p.intersects(self.pad_shape(pad, layer))}
        reached = set().union(*(touching(s) for s in start))
        todo = list(reached)
        while todo:
            for other in links[todo.pop()] - reached:
                reached.add(other)
                todo.append(other)
        return {e for e in ends if touching(e) & reached}

    def test_5v_width(self):
        """Copper of 1.0 mm or more from J1 to the feeds of the first and last LED."""
        self.assertEqual(self.wide_path("+5V", ["J1.1", "J1.2"], ["D34.2"]), {"D34.2"})
        ends = {"C40.1", "C89.1", "C88.1", "C92.1"}        # at LED1 and LED49
        self.assertEqual(self.wide_path("+5V_LED", ["D34.1"], ends), ends)

    def test_led_supply_reaches_every_group(self):
        """The same for the capacitor at every LED, so no thin link carries a group."""
        ends = {f"C{39 + n}.1" for n in range(1, 50)}
        reached = self.wide_path("+5V_LED", ["D34.1"], ends)
        self.assertGreaterEqual(len(reached), 16, sorted(ends - reached))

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

    # --- Generator

    def test_board_matches_generator(self):
        with tempfile.TemporaryDirectory() as folder:
            out = Path(folder) / "panel.kicad_pcb"
            subprocess.run([sys.executable, str(PANEL / "gen_board.py"), "--output", str(out)],
                           check=True, capture_output=True, text=True)
            self.assertEqual(out.read_bytes(), BOARD.read_bytes(),
                             "panel.kicad_pcb is not what gen_board.py writes")


def body_cache(make, ref, seen={}):
    if ref not in seen:
        seen[ref] = make(ref)
    return seen[ref]


if __name__ == "__main__":
    unittest.main()
