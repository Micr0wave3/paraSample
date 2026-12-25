"""Rules for the mounting holes in both mechanical.json files.

Positions come from the "Fixed interfaces" tables of the panel plan. All sizes
are in mm. The case screws into a printed boss of BOSS_R around each hole of the
panel board, so the boss, not just the screw head, must clear every control.
"""
import json
import math
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
PANEL = json.loads((ROOT / "hardware/panel/mechanical.json").read_text(encoding="utf-8"))
MAIN = json.loads((ROOT / "hardware/main/mechanical.json").read_text(encoding="utf-8"))

BOSS_R = 3.6         # printed boss around a heat-set insert: 4.0 hole, 1.6 wall
HEAD_R = 2.75        # M3 cap screw head
GAP = 0.3
EDGE = 3.5

PADS = [(x, y) for y in (93, 123, 153, 183) for x in (21, 51, 81, 111)] + [(153, 46)]
BUTTONS = [(x, 85.5 + 15 * n) for n in range(8) for x in (135, 149, 163)]
BUTTONS += [(15 + 20.3 * n, 70) for n in range(8)]
KNOBS = {"RV1": (103, 18), "RV2": (128, 18), "RV3": (153, 18), "RV4": (103, 46), "ENC1": (128, 46)}
SCREEN = (48.5, 31.5)
REAR = {"SW1": 8, "J2": 22, "J3": 36, "J4": 48, "J5": 60, "J6": 75, "J7": 93,
        "J8": 111, "J9": 128, "J10": 145, "J11": 162}


def rect_distance(p, centre, w, h, r=0.0):
    """Distance from a point to a w x h rectangle with corner radius r; negative inside."""
    dx = abs(p[0] - centre[0]) - (w / 2 - r)
    dy = abs(p[1] - centre[1]) - (h / 2 - r)
    return math.hypot(max(dx, 0), max(dy, 0)) + min(max(dx, dy), 0) - r


def panel_obstacles(p):
    """(name, distance) from p to everything a boss may not touch."""
    for n, c in enumerate(PADS, 1):
        sub = n == 17
        yield f"PAD{n} opening", rect_distance(p, c, *(2 * [22.6 if sub else 27.6]), 4.3 if sub else 5.3)
        yield f"PAD{n} electrode", rect_distance(p, c, *(2 * [19 if sub else 24]))
    for n, c in enumerate(BUTTONS, 1):
        yield f"SW{n} opening", rect_distance(p, c, 10.6, 10.6, 2.8)
        yield f"SW{n} body and leads", rect_distance(p, c, 9, 6)
        yield f"LED{n + 17}", rect_distance(p, (c[0], c[1] - 4.6), 2.2, 2.0)
    for ref, c in KNOBS.items():
        yield f"{ref} knob", math.dist(p, c) - 7.5
    yield "screen module", rect_distance(p, SCREEN, 90.5, 55.04)


def at(board, ref):
    return board["items"][ref]["x"], board["items"][ref]["y"]


class PanelBoard(unittest.TestCase):
    def test_outline(self):
        self.assertEqual(PANEL["outline"], [172, 200])
        self.assertEqual(PANEL["thickness"], 1.6)

    def test_controls_are_where_the_plan_puts_them(self):
        expected = {f"PAD{n}": c for n, c in enumerate(PADS, 1)}
        expected.update({f"SW{n}": c for n, c in enumerate(BUTTONS, 1)})
        expected.update(KNOBS)
        expected["J2"] = SCREEN
        for ref, c in expected.items():
            with self.subTest(ref):
                self.assertLess(math.dist(at(PANEL, ref), c), 0.011)

    def test_screen_lies_the_right_way_round(self):
        """J2 is the module's centre. In its footprint, at 0 degrees, the header is at x +43.25
        and the middle of the lit area at x -2.96."""
        (x, y), turn = at(PANEL, "J2"), math.radians(PANEL["items"]["J2"]["rot"])
        lit = x - 2.96 * math.cos(turn), y + 2.96 * math.sin(turn)
        self.assertLess(math.dist(lit, ((13.14 + 77.94) / 2, (7.20 + 55.80) / 2)), 0.011)
        self.assertAlmostEqual(x + 43.25 * math.cos(turn), 91.75, places=2)

    def test_pot_terminals_face_the_front(self):
        for ref in ("RV1", "RV2", "RV3", "RV4", "ENC1"):       # or the knob pointers would be wrong
            self.assertEqual(PANEL["items"][ref]["rot"], 90, ref)

    def test_every_led_is_present(self):
        self.assertEqual({r for r in PANEL["items"] if r.startswith("LED")},
                         {f"LED{n}" for n in range(1, 50)})

    def test_eight_m3_holes(self):
        self.assertEqual(len(PANEL["holes"]), 8)
        for h in PANEL["holes"]:
            self.assertEqual(h["d"], 3.2)

    def test_holes_clear_the_edge(self):
        for h in PANEL["holes"]:
            with self.subTest(h):
                self.assertGreaterEqual(min(h["x"], h["y"], 172 - h["x"], 200 - h["y"]), EDGE)

    def test_bosses_clear_every_control(self):
        for h in PANEL["holes"]:
            for name, distance in panel_obstacles((h["x"], h["y"])):
                with self.subTest(hole=(h["x"], h["y"]), obstacle=name):
                    self.assertGreaterEqual(distance, BOSS_R)

    def test_j1_clears_the_holes(self):
        j1 = at(PANEL, "J1")
        for h in PANEL["holes"]:
            self.assertGreaterEqual(rect_distance((h["x"], h["y"]), j1, 25.5, 6.3), HEAD_R + GAP)

    def test_j1_tails_fit_between_the_buttons(self):
        x, y = at(PANEL, "J1")
        for n, c in enumerate(BUTTONS, 1):
            for name, cx, cy, w, h in ((f"SW{n}", *c, 9, 6), (f"LED{n + 17}", c[0], c[1] - 4.6, 2.2, 2)):
                with self.subTest(name):
                    apart = max(abs(x - cx) - (20.3 + w) / 2, abs(y - cy) - (5 + h) / 2)
                    self.assertGreaterEqual(apart, 0.3)


class MainBoard(unittest.TestCase):
    # Item y = 0 is the rear board edge; rear parts are placed by x alone.
    MOUNTING = [h for h in MAIN["holes"] if h["d"] < 5]
    PASSAGES = [h for h in MAIN["holes"] if h["d"] >= 5]

    def rear_bodies(self):
        """Body rectangles x0, x1, depth: see case/README.md for the sources."""
        for ref, x in REAR.items():
            n = 0 if ref == "SW1" else int(ref[1:])
            if n >= 6:
                yield ref, x - 9.32, x + 6.43, 23.0      # Neutrik NRJ6HF, asymmetric body
            elif ref == "SW1":
                yield ref, x - 6.9, x + 6.9, 10.2           # E-Switch EG1224, 3.7 mm from the edge
            else:
                yield ref, x - 4.9, x + 3.3, 14.8        # Same Sky SJ1-3535NG, asymmetric body

    def test_outline(self):
        self.assertEqual(MAIN["outline"], [172, 75])

    def test_rear_connectors(self):
        for ref, x in REAR.items():
            self.assertEqual(MAIN["items"][ref]["x"], x, ref)
        self.assertEqual(at(MAIN, "J12")[1], 40)

    def test_power_switch(self):
        """Clear of the edges and the USB plug, with the lever 2 to 3 mm outside the case."""
        (x, y), tolerance = at(MAIN, "SW1"), 0.25
        self.assertGreater(x - 6.9 - tolerance, 0.5)
        self.assertGreater(MAIN["items"]["J2"]["x"] - 12.35 / 2 - (x + 6.9 + tolerance), 0.5)
        tip = y - 3.25 - 9                      # E-Switch EG1224: body 6.5 deep, lever tip 9 in front
        outer_face = -4 + 1.2                   # the main board starts 1.2 mm behind the panel board
        self.assertTrue(2 <= outer_face - tip <= 3, outer_face - tip)

    def test_there_are_enough_mounting_holes(self):
        self.assertGreaterEqual(len(self.MOUNTING), 4)

    def test_holes_clear_connectors(self):
        for h in MAIN["holes"]:
            p, r = (h["x"], h["y"]), max(h["d"] / 2, HEAD_R)
            boxes = [(ref, (x0 + x1) / 2, d / 2, x1 - x0, d) for ref, x0, x1, d in self.rear_bodies()]
            boxes.append(("J12", 8, 40, 16, 17))
            boxes.append(("J1", at(MAIN, "J1")[0], 71, 25.5, 8))     # right-angle, at the front edge
            for ref, x, y, w, d in boxes:
                with self.subTest(hole=p, part=ref):
                    self.assertGreaterEqual(rect_distance(p, (x, y), w, d), r + GAP)

    def test_holes_clear_the_edge_and_each_other(self):
        for n, h in enumerate(MAIN["holes"]):
            edge = min(h["x"], h["y"], 172 - h["x"], 75 - h["y"])
            self.assertGreaterEqual(edge - h["d"] / 2, 1.5, h)
            for other in MAIN["holes"][:n]:
                self.assertGreaterEqual(math.dist((h["x"], h["y"]), (other["x"], other["y"])), 9)


if __name__ == "__main__":
    unittest.main()
