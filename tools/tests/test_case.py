"""Checks the printed parts themselves: every test reads the STL files in case/stl.

    python -m unittest tools.tests.test_case

Boards, screws, plugs and screwdrivers are stand-ins built from case/mock.scad (cached in build/).
"""
import json
import math
import os
import re
import unittest
from collections import defaultdict
from concurrent.futures import ProcessPoolExecutor
from functools import cache

from tools import build_case, export_mech
from tools.build_case import CASE, PARTS, STL
from tools.stl_rays import columns, place, read_stl, shoot, solid_spans

WORKERS = max(1, (os.cpu_count() or 2) // 2)
PITCH = 0.25
TOUCH = 0.04                # less than this is contact, not overlap
MOVING = {"pad", "pad_sub", "cap", "lightguide", "knob_pot", "knob_encoder"}
STATES = {"rest": {}, "pressed": {"pad": "pad_rest_gap", "cap": "cap_travel", "encoder": "enc_travel"}}
EXTENT = {"x": (-260.0, 60.0), "y": (-50.0, 100.0), "z": (-20.0, 190.0)}   # of u for each ray axis


@cache
def layout():
    found = build_case.layout()
    found["facts"] = dict(found["facts"])
    return found


@cache
def fact(name):
    return layout()["facts"][name]


@cache
def stl(part):
    return read_stl(STL / f"{part}.stl")


@cache
def mocks():
    return {name: str(path) for name, path in build_case.build_mocks().items()}


@cache
def part_columns(part, pitch=0.4):
    return columns(stl(part), pitch)


def placed_bodies(state, extra=()):
    """(part, control, file, translation, turn) for everything in the case."""
    travel = {mover: fact(f) for mover, f in STATES[state].items()}
    bodies = []
    for part, control, (x, y, z), turn, mover in layout()["placements"]:
        bodies.append((part, control, str(STL / f"{part}.stl"), (x, y, z - travel.get(mover, 0)), turn))
    for name, mover in (("panel_board", None), ("main_board", None), ("plugs", None), ("screws", None),
                        ("actuators", "cap"), ("encoder_shaft", "encoder"), *((e, None) for e in extra)):
        bodies.append((name, name, mocks()[name], (0, 0, -travel.get(mover, 0)), 0))
    return bodies


def compare_strip(job):
    """Largest overlap and smallest gap between each pair of bodies along one set of rays."""
    bodies, axis, u_range = job
    hits, files = {}, {}
    for tag, (_, _, path, move, turn) in enumerate(bodies):
        if path not in files:
            files[path] = read_stl(path)
        shoot(place(files[path], move, turn), axis, PITCH, u_range, hits, tag)
    overlaps, gaps = {}, {}
    for (i, j), ray in hits.items():
        spans = solid_spans(ray)
        for n, (_, end, tag) in enumerate(spans):
            for start2, end2, tag2 in spans[n + 1:]:
                pair = (min(tag, tag2), max(tag, tag2))
                size = min(end, end2) - start2
                where = (round(i * PITCH, 2), round(j * PITCH, 2), round(start2, 2))
                if size > 0 and size > overlaps.get(pair, (0,))[0]:
                    overlaps[pair] = (size, where)
                if size <= 0:
                    if tag != tag2 and -size < gaps.get(pair, (1e9,))[0]:
                        gaps[pair] = (-size, where)
                    break
    return axis, overlaps, gaps


@cache
def compare(state):
    """Every pair of bodies, along x, y and z. Returns {(body, body, axis): (mm, where)} twice."""
    bodies = placed_bodies(state)
    jobs = []
    for axis, (low, high) in EXTENT.items():
        count = 2 * WORKERS
        step = (high - low) / count
        jobs += [(bodies, axis, (low + n * step, low + (n + 1) * step)) for n in range(count)]
    overlaps, gaps = {}, {}
    with ProcessPoolExecutor(WORKERS) as pool:
        for axis, strip_overlaps, strip_gaps in pool.map(compare_strip, jobs):
            for (a, b), found in strip_overlaps.items():
                key = (bodies[a][:2], bodies[b][:2], axis)
                overlaps[key] = max(overlaps.get(key, (0,)), found)
            for (a, b), found in strip_gaps.items():
                key = (bodies[a][:2], bodies[b][:2], axis)
                gaps[key] = min(gaps.get(key, (1e9,)), found)
    return overlaps, gaps


BRIDGE = 10.4                   # longest roof held at both ends
LEDGE = 0.5                     # longest roof held on one side only


def overhangs(part):
    """Roofs that cannot be printed without supports, as (height, x, y, mm from support).

    A printer bridges a region with parallel lines in one direction, so one direction has to
    serve the whole region. Whatever those lines do not carry at both ends is a ledge.
    Slopes up to 45 degrees need nothing: each step lies half on the one below.
    """
    pitch = 0.25 if part in ("top", "base", "rear") else 0.1
    small = 0.6 * pitch                             # a 45 degree slope climbs more than this per cell
    around = [(a, b) for a in (-1, 0, 1) for b in (-1, 0, 1) if a or b]
    solid = {(round(x / pitch), round(y / pitch)): s for (x, y), s in part_columns(part, pitch).items()}
    held = {}                                       # (i, j, z) of every roof cell -> lies on something
    roofs = defaultdict(list)
    for (i, j), spans in solid.items():
        for z, end in spans:
            if z > 0.2 and end - z > 0.05:          # above the first layer
                held[i, j, z] = any(s < z - small < e for a, b in [(0, 0), *around]
                                    for s, e in solid.get((i + a, j + b), ()))
                roofs[i, j].append(z)

    def beside(cell, a, b):
        """The same roof one cell further."""
        i, j, z = cell
        return next(((i + a, j + b, s) for s in roofs.get((i + a, j + b), ()) if abs(s - z) <= small), None)

    found, todo = [], {c for c, h in held.items() if not h}
    while todo:
        first = todo.pop()
        region, queue = {first}, [first]
        while queue:
            cell = queue.pop()
            for a, b in around:
                n = beside(cell, a, b)
                if n in todo:
                    todo.remove(n)
                    region.add(n)
                    queue.append(n)
        near = {c: [n for n in (beside(c, a, b) for a, b in around) if n] for c in region}
        depth, distance = 1, {}
        ring = {c for c in region if any(held[n] for n in near[c])}
        while ring:                                 # cells between each cell and its support
            depth += 1
            distance.update(dict.fromkeys(ring, depth))
            ring = {n for c in ring for n in near[c] if n in region and n not in distance}

        def bridged(c, a, b):
            steps = 1
            for sign in (1, -1):
                n = c
                while n in region:
                    n = beside(n, sign * a, sign * b)
                    steps += 1
                if n is None:
                    return False
            return steps * pitch * math.hypot(a, b) <= BRIDGE
        ledge = [c for c in region if distance.get(c, 999) * pitch > LEDGE + pitch * 1.01]
        if ledge:
            worst = min((max(((distance.get(c, 999) * pitch, c) for c in ledge if not bridged(c, a, b)),
                             default=(0, None)) for a, b in ((1, 0), (0, 1), (1, 1), (1, -1))),
                        key=lambda w: w[0])
            if worst[0]:
                i, j, z = worst[1]
                found.append((round(z, 2), round(i * pitch, 2), round(j * pitch, 2), round(worst[0], 2)))
    return sorted(found)


def controls():
    """(kind, control, x, y) of every pad, button, knob and the encoder."""
    return [(part, control, x, y) for part, control, (x, y, _), _, _ in layout()["placements"]
            if part in MOVING and part != "lightguide"]


class Files(unittest.TestCase):
    def test_params_match_boards(self):
        self.assertEqual((CASE / "params.scad").read_text(encoding="utf-8"), export_mech.params_text(),
                         "run: python tools/build_case.py")

    def test_stls_are_current(self):
        for part in PARTS:
            with self.subTest(part):
                self.assertTrue(build_case.is_current(part), "run: python tools/build_case.py")

    def test_no_forgotten_stls(self):
        self.assertEqual({p.stem for p in STL.glob("*.stl")}, set(PARTS))

    def test_openscad_warnings_stop_the_build(self):
        build_case.CACHE.mkdir(parents=True, exist_ok=True)
        source = build_case.CACHE / f"warning-{os.getpid()}.scad"
        source.write_text("cube(missing);\n", encoding="utf-8")
        self.addCleanup(source.unlink)
        with self.assertRaises(RuntimeError):
            build_case.openscad(source, source.with_suffix(".csg"))

    def test_no_foreign_brand_on_the_case(self):
        for path in CASE.glob("*.scad"):
            self.assertIsNone(re.search(r"roland|sp-?404", path.read_text(encoding="utf-8"), re.I), path.name)


def readme_table(heading):
    """Rows of the first table below a heading of case/README.md, as lists of cells."""
    text = (CASE / "README.md").read_text(encoding="utf-8").split(f"## {heading}\n", 1)[1]
    rows = re.search(r"(?:^\|.*\n)+", text, re.M).group().splitlines()[2:]
    return [[c.strip() for c in row.strip("|").split("|")] for row in rows]


def scad_value(name):
    """A dimension as the case's sources give it."""
    for path in sorted(CASE.glob("*.scad")):
        found = re.search(rf"^\s*(?:.*;)?\s*{name} = ([^;]+);", path.read_text(encoding="utf-8"), re.M)
        if found:
            return json.loads(found.group(1))
    raise KeyError(name)


def changes(job):
    """Whether another value for a dimension changes what OpenSCAD builds."""
    name, source, defines = job
    value = re.search(rf"\b{name} = ([^;]+);", "\n".join(build_case.sources(source).values())).group(1)
    value = [v + 0.1 for v in json.loads(value)] if value.startswith("[") else float(value) + 0.1
    results = []
    for extra in ({}, {name: value}):
        out = build_case.CACHE / f"{name}-{os.getpid()}.csg"
        build_case.openscad(source, out, {**defines, **extra})
        results.append(out.read_text(encoding="utf-8"))
        out.unlink()
    return results[0] != results[1]


class Measured(unittest.TestCase):
    """The names the README tells you to change have the effect it promises."""

    def check(self, heading, source_of):
        build_case.CACHE.mkdir(parents=True, exist_ok=True)
        jobs = [(name, target, (name, *source_of[target])) for row in readme_table(heading)
                for name in re.findall(r"`(\w+)`", row[2]) for target in re.findall(r"`(\w+)`", row[3])]
        self.assertGreater(len(jobs), 5)
        with ProcessPoolExecutor(WORKERS) as pool:
            for (name, target, _), changed in zip(jobs, pool.map(changes, [j[2] for j in jobs])):
                with self.subTest(name=name, target=target):
                    self.assertTrue(changed)

    def test_measured_values_change_the_part(self):
        self.check("Measure before printing", PARTS)

    def test_assumed_values_reach_the_collision_test(self):
        self.check("Assumed for the collision test", build_case.MOCKS)


class Solids(unittest.TestCase):
    def test_parts_are_closed(self):
        for part in PARTS:
            edges = defaultdict(int)
            for t in stl(part):
                p = (t[0:3], t[3:6], t[6:9])
                for a, b in ((0, 1), (1, 2), (2, 0)):
                    edges[p[a], p[b]] += 1
            with self.subTest(part):
                self.assertTrue(edges)
                self.assertEqual([e for e, n in edges.items() if n != 1 or edges.get(e[::-1]) != 1], [])

    def test_each_part_is_one_body(self):
        for part in PARTS:
            parent = {}

            def root(p):
                while parent.setdefault(p, p) != p:
                    parent[p] = parent[parent[p]]
                    p = parent[p]
                return p
            for t in stl(part):
                parent[root(t[0:3])] = root(t[3:6])
                parent[root(t[3:6])] = root(t[6:9])
            with self.subTest(part):
                self.assertEqual(len({root(p) for p in list(parent)}), 1)

    def test_parts_fit_bed(self):
        for part in PARTS:
            size = [max(t[k + n] for t in stl(part) for n in (0, 3, 6))
                    - min(t[k + n] for t in stl(part) for n in (0, 3, 6)) for k in range(3)]
            low = min(t[n] for t in stl(part) for n in (2, 5, 8))
            with self.subTest(part):
                self.assertLessEqual(max(size[:2]), 220)
                self.assertAlmostEqual(low, 0, places=3, msg="not resting on the bed")

    def test_height(self):
        self.assertLessEqual(fact("z_top"), 36)

    def test_nothing_is_printed_in_mid_air(self):
        with ProcessPoolExecutor(WORKERS) as pool:
            for part, found in zip(PARTS, pool.map(overhangs, PARTS)):
                with self.subTest(part):
                    self.assertEqual(found, [])


class Fit(unittest.TestCase):
    def check_collisions(self, state):
        overlaps, _ = compare(state)
        for (a, b, axis), (size, where) in overlaps.items():
            if size <= TOUCH:
                continue
            if state == "pressed" and {a[0], b[0]} in (
                    {"pad", "panel_board"}, {"pad_sub", "panel_board"}, {"actuators", "panel_board"}):
                continue                # legs bend (see the next test); buttons sink into their switch
            self.fail(f"{state}: {a} and {b} overlap by {size:.2f} mm along {axis} at {where}")

    def test_no_collision_at_rest(self):
        self.check_collisions("rest")

    def test_no_collision_pressed(self):
        self.check_collisions("pressed")

    def test_pressed_plunger_lands_on_the_sheet(self):
        for part, sheet in (("pad", fact("electrode_w")), ("pad_sub", fact("sub_electrode_w"))):
            face = fact("z_top") + next(p[2][2] for p in layout()["placements"] if p[0] == part) - fact("z_top")
            above_board = {c: face - s[-1][1] - fact("z_panel_top") for c, s in part_columns(part).items()}
            ring = {c: h for c, h in above_board.items()
                    if max(abs(c[0]), abs(c[1])) < sheet / 2 - 1.5 and math.hypot(*c) > 4.2}
            legs = [h for c, h in above_board.items() if max(abs(c[0]), abs(c[1])) > sheet / 2 + 0.5]
            with self.subTest(part):
                self.assertGreater(len(ring), 1000)
                for h in ring.values():         # flat, and it closes exactly the resting gap
                    self.assertAlmostEqual(h - fact("pad_rest_gap"), fact("velostat_t"), delta=0.02)
                self.assertAlmostEqual(min(legs), 0, delta=0.05)

    def test_moving_parts_have_clearance(self):
        for state in STATES:
            _, gaps = compare(state)
            for (a, b, axis), (size, where) in gaps.items():
                kinds = {a[0], b[0]}
                if not kinds & MOVING or a[1] == b[1]:
                    continue
                if kinds & {"actuators", "encoder_shaft"} or (
                        "panel_board" in kinds and kinds & {"pad", "pad_sub", "knob_pot"}):
                    continue            # these are meant to touch
                with self.subTest(state=state, a=a, b=b, axis=axis, where=where):
                    self.assertGreaterEqual(size, fact("gap") - 0.012)

    def test_pads_and_caps_stay_in(self):
        """Even pushed fully to one side, every tab still lies under the plate."""
        plate = {(round(x / 0.4), round(-y / 0.4)): s for (x, y), s in part_columns("top").items()}
        for part, control, size, least in (("pad", "PAD6", fact("pad_w"), 6), ("pad_sub", "PAD17", fact("sub_w"), 5),
                                           ("cap", "SW11", fact("cap_w"), 1.2)):
            x, y = next(p[2][:2] for p in layout()["placements"] if p[:2] == [part, control])
            reach = size / 2 + 2 * fact("gap")
            sides = {"right": 0, "left": 0, "front": 0, "rear": 0}
            for (u, v), spans in part_columns(part, 0.2).items():
                v = -v                                                      # printed upside down
                if max(abs(u), abs(v)) < reach or sum(e - s for s, e in spans) < 0.6:
                    continue
                side = ("right" if u > 0 else "left") if abs(u) > abs(v) else ("rear" if v > 0 else "front")
                shift = -fact("gap") if side in ("right", "rear") else fact("gap")
                above = (x + u + (shift if side in ("right", "left") else 0),
                         y + v + (shift if side in ("rear", "front") else 0))
                if (round(above[0] / 0.4), round(above[1] / 0.4)) in plate:
                    sides[side] += 0.04
            if part == "cap":
                sides.pop("rear")                               # held by the light guide's tab
                self.assertGreater(fact("tab_out"), 2 * fact("gap") + 0.3)
            with self.subTest(part):
                self.assertGreater(min(sides.values()), least, sides)

    def test_caps_do_not_rock(self):
        # It pivots on the far edge of the switch's 3.5 mm plunger until the flat part of a tab,
        # cap_tab_flat wide, meets the collar.
        arm = fact("cap_w") / 2 + scad_value("cap_tab_flat") + scad_value("switch_plunger_d") / 2
        tilt = math.degrees(math.atan(fact("gap") / arm))
        self.assertLess(tilt, 3)

    def test_boards_stay_apart(self):
        """At least 1.3 mm between any main board part and the panel board above it."""
        _, gaps = compare("rest")
        size, where = gaps[("panel_board",) * 2, ("main_board",) * 2, "z"]
        # The 6.35 mm jacks are modelled at their tallest, 0.2 above nominal, under the pot tails.
        self.assertGreaterEqual(size, 1.3 - 0.001, where)

    def test_screwdrivers_reach(self):
        """Main board screws before the panel goes in, top screws from behind, case screws from below."""
        stages = {"drivers_main": {"base", "rear", "main_board"},
                  "drivers_panel": {"top", "panel_board"},
                  "drivers_case": {"base", "rear", "main_board", "panel_board", "top"}}
        jobs = []
        for driver, present in stages.items():
            bodies = [b for b in placed_bodies("rest", stages) if b[0] in present | {driver}]
            jobs += [(bodies, "z", (n * 45.0 - 5, n * 45.0 + 40)) for n in range(4)]
        with ProcessPoolExecutor(WORKERS) as pool:
            for (bodies, *_), (_, overlaps, _) in zip(jobs, pool.map(compare_strip, jobs)):
                for (a, b), (size, where) in overlaps.items():
                    if any(bodies[n][0].startswith("drivers") for n in (a, b)):
                        self.assertLess(size, TOUCH, f"{bodies[a][0]} and {bodies[b][0]} at {where}")


class Function(unittest.TestCase):
    def test_every_control_has_opening(self):
        plate = {c for c, spans in part_columns("top").items()}       # the top is upside down: y = -y
        half = {"pad": fact("pad_w") / 2, "pad_sub": fact("sub_w") / 2, "cap": fact("cap_w") / 2}
        found = controls()
        self.assertEqual(len(found), 17 + 32 + 5)
        for part, control, x, y in found:
            r = half.get(part, 3)
            blocked = [c for c in plate if abs(c[0] - x) < r and abs(-c[1] - y) < r
                       and (part not in ("knob_pot", "knob_encoder") or math.dist((c[0], -c[1]), (x, y)) < 3.5)
                       and abs(c[0] - x) + abs(-c[1] - y) < 1.6 * r]
            with self.subTest(control):
                self.assertEqual(blocked, [])

    def test_window_shows_the_lit_area_and_covers_the_glass_edge(self):
        x, y, w, h = layout()["screen_lit"]
        self.assertAlmostEqual(layout()["screen_header"], 91.75, delta=0.3)
        for found, expected in zip((x - w / 2, x + w / 2, y - h / 2, y + h / 2), (13.14, 77.94, 7.20, 55.80)):
            self.assertAlmostEqual(found, expected, delta=0.3)
        inside = [c for c in part_columns("top") if abs(c[0] - x) < w / 2 and abs(c[1] - y) < h / 2]
        self.assertEqual(inside, [])
        plate = part_columns("top")
        for dx, dy in ((w / 2 + 2, 0), (-w / 2 - 2, 0), (0, h / 2 + 2), (0, -h / 2 - 2)):
            near = [c for c in plate if math.dist(c, (x + dx, y + dy)) < 0.6]
            self.assertTrue(near, "no border around the lit area")

    def supports(self):
        """Points where the base is solid from its floor up to the panel board."""
        return [c for c, spans in part_columns("base").items()
                if any(s < 2.5 and fact("z_panel") - 0.1 <= e <= fact("z_panel") + 0.001 for s, e in spans)]

    def test_rib_under_every_pad(self):
        supports = self.supports()
        for part, control, x, y in controls():
            if part not in ("pad", "pad_sub"):
                continue
            reach = 18 if part == "pad" else 17.5
            near = [(c[0] - x, c[1] - y) for c in supports if max(abs(c[0] - x), abs(c[1] - y)) < reach]
            with self.subTest(control):
                for sx in (-1, 1):
                    for sy in (-1, 1):
                        area = sum(0.16 for a, b in near if a * sx > 0 and b * sy > 0)
                        self.assertGreater(area, 10, "a corner of the pad is not supported")
                self.assertLess(min(math.hypot(*c) for c in near), 13 if part == "pad" else 16.5)

    def test_pads_pass_light(self):
        for part in ("pad", "pad_sub"):
            for (x, y), spans in part_columns(part).items():
                if math.hypot(x, y) < 3.5:
                    self.assertEqual(len(spans), 1)
                    self.assertLessEqual(spans[0][1], 3.05)     # printing position: the face is at 0

    def test_buttons_pass_light(self):
        """A light guide runs straight from above each LED to the top of its cap."""
        panel = json.loads(export_mech.PANEL_JSON.read_text(encoding="utf-8"))["items"]
        places = {p[1]: p for p in layout()["placements"] if p[0] == "lightguide"}
        guide = columns(place(stl("lightguide"), (0, 0, 0), -90), 0.2)
        for n in range(1, 33):
            led, (_, _, (x, y, z), _, _) = panel[f"LED{n + 17}"], places[f"SW{n}"]
            above = [s for c, s in guide.items()
                     if abs(c[0] + x - led["x"]) < 0.5 and -0.2 < c[1] + y + led["y"] < 0.3]
            with self.subTest(n):
                self.assertTrue(above)
                for spans in above:
                    self.assertEqual(len(spans), 1)
                    self.assertGreater(spans[0][0], led["height"] + fact("cap_travel"))
                    self.assertLess(spans[0][0], led["height"] + 1.2)
                    self.assertGreater(spans[0][1] + z, fact("z_top") + 1)


# The rear jacks, from their makers' drawings (hardware/main/README.md). Heights include tolerance.
JACKS_35 = {"J3": 36, "J4": 48, "J5": 60}
JACKS_635 = {"J6": 75, "J7": 93, "J8": 111, "J9": 128, "J10": 145, "J11": 162}
TRS35 = {"height": 12.7, "left": 4.9, "right": 3.3, "axis": 7.0, "nose": 6.0, "reach": 3.2}
JACK635_HEIGHT = 12.9
HEADROOM = {**dict.fromkeys(JACKS_35, TRS35["height"] + 0.3), **dict.fromkeys(JACKS_635, 13.2)}
ALL_JACKS = {**JACKS_35, **JACKS_635}


@cache
def placed(part, dy=0.0):
    """A printed part where it sits, moved forwards or back by dy."""
    _, _, (x, y, z), turn, _ = next(p for p in layout()["placements"] if p[0] == part)
    return place(stl(part), (x, y + dy, z), turn)


def placed_move(part):
    _, _, move, turn, _ = next(p for p in layout()["placements"] if p[0] == part)
    return tuple(move), turn


def tilted(triangles, raised, forwards):
    """The front lifted by raised mm about the catches, then the whole moved forwards."""
    pivot_y = scad_value("margin")                  # it rests on the rear lower edge of its skirt
    pivot_z = min(t[n + 2] for t in placed("top") for n in (0, 3, 6)
                  if t[n + 1] > pivot_y - 0.1)
    front = -200 - scad_value("margin")
    a = math.asin(raised / (pivot_y - front))
    c, s = math.cos(a), math.sin(a)
    return [tuple(v for k in (0, 3, 6) for v in (
        t[k],
        pivot_y + c * (t[k + 1] - pivot_y) + s * (t[k + 2] - pivot_z) - forwards,
        pivot_z - s * (t[k + 1] - pivot_y) + c * (t[k + 2] - pivot_z))) for t in triangles]


def overlap(moving, still, pitch, u_range=(-10, 185), where=False):
    """Deepest overlap, along z, of a moving solid with a still one."""
    hits = {}
    for tag, triangles in enumerate([*moving, *still]):
        shoot(triangles, "z", pitch, u_range, hits, tag)
    worst = (0, None)
    for (i, j), ray in hits.items():
        spans = solid_spans(ray)
        for n, (_, end, tag) in enumerate(spans):
            for start, end2, tag2 in spans[n + 1:]:
                if (tag < len(moving)) != (tag2 < len(moving)) and min(end, end2) - start > worst[0]:
                    worst = (min(end, end2) - start,
                             (tag, tag2, round(i * pitch, 1), round(j * pitch, 1), round(start, 1)))
    return worst if where else worst[0]


def assembly_pose(job):
    (raised, forwards), paths, still, top = job
    meshes = [read_stl(p) for p in paths]
    move, turn = top
    meshes[0] = place(meshes[0], move, turn)        # the mocks are already in place
    return overlap([tilted(m, raised, forwards) for m in meshes], still, 0.4, where=True)


@cache
def mock(name):
    return read_stl(mocks()[name])


def near_x(triangles, x0, x1):
    return [t for t in triangles if max(t[0::3]) > x0 and min(t[0::3]) < x1]


def along_y(triangles, x, z, reach, pitch=0.2):
    """Rays from front to rear around (x, z): {(x, z): [(y0, y1), ...]}, empty where nothing is."""
    hits = {}
    shoot(near_x(triangles, x - reach, x + reach), "y", pitch, (z - reach, z + reach), hits)
    found = {}
    for i in range(int((z - reach) / pitch), int((z + reach) / pitch) + 1):
        for j in range(int((x - reach) / pitch), int((x + reach) / pitch) + 1):
            w, u = i * pitch + 0.01373, j * pitch + 0.00719                 # as in stl_rays
            found[u, w] = [(s, e) for s, e, _ in solid_spans(hits.get((i, j), []))]
    return found


class Jacks(unittest.TestCase):
    def board_edge(self):
        return -scad_value("main_dy")               # y of the main board's rear edge

    def body(self, x):
        """Columns of one jack behind the board edge: {(x, y): highest point above the board}."""
        edge, top = self.board_edge(), fact("z_main_top")
        found = columns(near_x(mock("main_board"), x - 9.5, x + 6.6), 0.2, (x - 9.5, x + 6.6))
        return {c: s[-1][1] - top for c, s in found.items() if edge - 12 < c[1] < edge - 1.5}

    def test_stand_ins_are_as_the_drawings_say(self):
        for ref, x in JACKS_35.items():
            with self.subTest(ref):
                tall = {c: h for c, h in self.body(x).items() if h > 4 and x - 5.5 < c[0] < x + 5.5}
                self.assertAlmostEqual(max(tall.values()), TRS35["height"], delta=0.01)
                self.assertAlmostEqual(x - min(c[0] for c in tall), TRS35["left"], delta=0.2)
                self.assertAlmostEqual(max(c[0] for c in tall) - x, TRS35["right"], delta=0.2)
                edge, axis = self.board_edge(), fact("z_main_top") + TRS35["axis"]
                nose = {c: s for c, s in along_y(mock("main_board"), x, axis, 4).items()
                        if s and s[-1][1] > edge + 1}
                self.assertAlmostEqual(max(s[-1][1] for s in nose.values()) - edge, TRS35["reach"], delta=0.01)
                for k, centre in ((0, x), (1, axis)):
                    values = [c[k] for c in nose]
                    self.assertAlmostEqual((min(values) + max(values)) / 2, centre, delta=0.2)
                    self.assertAlmostEqual(max(values) - min(values), TRS35["nose"], delta=0.4)
        for ref, x in JACKS_635.items():
            with self.subTest(ref):
                self.assertAlmostEqual(max(self.body(x).values()), JACK635_HEIGHT, delta=0.01)

    def test_board_data_has_the_body_setback(self):
        """y of a 3.5 mm jack is its body's front face, from the board's rear edge, as export_mech gives it."""
        items = json.loads(export_mech.MAIN_JSON.read_text(encoding="utf-8"))["items"]
        for ref in JACKS_35:
            with self.subTest(ref):
                self.assertEqual(items[ref]["y"], scad_value("trs35_setback"))

    def test_board_data_has_the_635_faces(self):
        """The body face of a 6.35 mm jack touches the inner face of the rear plate, beyond the board edge."""
        items = json.loads(export_mech.MAIN_JSON.read_text(encoding="utf-8"))["items"]
        face = -(scad_value("margin") - scad_value("wall")) - scad_value("main_dy")
        for ref in JACKS_635:
            with self.subTest(ref):
                self.assertAlmostEqual(items[ref]["y"], face)

    def test_usb_mouth_is_at_the_board_edge(self):
        """As the footprint has it, and the cable's plug gets to it through the rear plate."""
        items = json.loads(export_mech.MAIN_JSON.read_text(encoding="utf-8"))["items"]
        self.assertEqual(items["J2"]["y"], 0)
        x, z = items["J2"]["x"], fact("z_main_top") + scad_value("usb_c_axis")
        mouth = max(s[-1][1] for s in along_y(mock("main_board"), x, z, 1).values() if s)
        self.assertAlmostEqual(mouth, self.board_edge(), delta=0.001)
        width, height = scad_value("usb_plug")
        for (u, w), spans in along_y(placed("rear"), x, z, width / 2).items():
            dx, dz = abs(u - x) - (width / 2 - 3), abs(w - z) - (height / 2 - 3)      # corners of radius 3
            if math.hypot(max(dx, 0), max(dz, 0)) + min(max(dx, dz), 0) < 3:
                self.assertEqual(spans, [], f"the plug meets the plate at {u:.1f}, {w:.1f}")

    def test_rear_holes_are_on_the_axes(self):
        for ref, x in JACKS_35.items():
            axis = fact("z_main_top") + TRS35["axis"]
            rays = along_y(placed("rear"), x, axis, 4.6)
            with self.subTest(ref):
                for (u, w), spans in rays.items():
                    r = math.hypot(u - x, w - axis)
                    if r < TRS35["nose"] / 2 + 0.2:
                        self.assertEqual(spans, [], "the nose does not fit")
                    elif 3.6 < r < 4.4:
                        self.assertTrue(spans, "the hole is too large or off the axis")

    def test_headroom_above_the_jacks(self):
        """Room above the board for the tallest jack of the drawing, over its whole body."""
        edge, top = self.board_edge(), fact("z_main_top")
        others = [placed("rear"), placed("top"), placed("base"), mock("panel_board"), mock("screws")]
        for ref, x in ALL_JACKS.items():
            left, right = scad_value("trs35_body" if ref in JACKS_35 else "jack635_body")
            x0, x1 = x - left, x + right
            depth = scad_value("trs35_depth" if ref in JACKS_35 else "jack635_depth")
            lowest = 1e9
            for triangles in others:
                for (u, v), spans in columns(near_x(triangles, x0, x1), 0.4, (x0, x1)).items():
                    if edge - depth < v < edge - 1.2:
                        lowest = min([lowest] + [s for s, _ in spans if s > top + 1])
            with self.subTest(ref):
                self.assertGreaterEqual(lowest - top, HEADROOM[ref] - 0.001)

    def test_plugs_go_fully_in(self):
        """A 3.5 mm plug body meets no label, no printed part and no neighbouring plug."""
        plug = scad_value("trs35_plug_d") / 2
        face = max(max(t[1::3]) for t in placed("rear"))
        for ref, x in JACKS_35.items():
            axis = fact("z_main_top") + TRS35["axis"]
            with self.subTest(ref):
                self.assertGreaterEqual(self.board_edge() + TRS35["reach"], face, "the face of the jack is buried")
                for (u, w), spans in along_y(placed("rear"), x, axis, plug).items():
                    r = math.hypot(u - x, w - axis)
                    if 3.6 < r <= plug:                                     # engraving is a recess
                        self.assertTrue(spans, f"a hole off the axis at {u:.1f}, {w:.1f}")
                        self.assertAlmostEqual(spans[-1][1], face, delta=0.01, msg=f"at {u:.1f}, {w:.1f}")
        big = scad_value("jack635_plug_d") / 2
        round_plugs = [(x, TRS35["axis"], plug) for x in JACKS_35.values()]
        round_plugs += [(x, scad_value("jack635_axis"), big) for x in JACKS_635.values()]
        for n, (x, z, r) in enumerate(round_plugs[:len(JACKS_35)]):
            for x2, z2, r2 in round_plugs[n + 1:]:
                self.assertGreater(math.hypot(x2 - x, z2 - z) - r - r2, 1)


class Catches(unittest.TestCase):
    """The rear left is held by the rear plate alone."""

    def catch(self, x, forwards):
        """Front to rear length over which the plate lies flat above the top, at x."""
        pitch = 0.1
        sides = [columns(near_x(t, x - 0.3, x + 0.3), pitch, (x - 0.3, x + 0.3))
                 for t in (placed("top", -forwards), placed("rear"))]
        under = defaultdict(list)                       # x of the column -> (gap, y)
        for c, spans in sides[0].items():
            gaps = [s - end for _, end in spans for s, _ in sides[1].get(c, ()) if 0 <= s - end <= 0.7]
            if gaps:
                under[c[0]].append((min(gaps), c[1]))
        if not under:
            return 0
        least = min(g for found in under.values() for g, _ in found)
        return min(sum(pitch for g, _ in found if g < least + 0.02) for found in under.values())

    def test_catches_overlap(self):
        for x in scad_value("hook_x"):
            for u in (2.5, scad_value("hook_w") / 2, scad_value("hook_w") - 2.5):
                with self.subTest(x=x + u):             # with the top pushed forwards as far as it goes
                    self.assertGreaterEqual(self.catch(x + u, scad_value("fit")), 0.7 - 0.001)

    def rib_underside(self, x, y):
        """Lowest point of the rear plate at (x, y), among what is above the shelf."""
        spans = columns(near_x(placed("rear"), x - 0.3, x + 0.3), 0.05, (x - 0.3, x + 0.3))
        near = [c for c in spans if abs(c[0] - x) < 0.05 and abs(c[1] - y) < 0.05]
        found = [s for c in near for s, _ in spans[c] if s > fact("z_panel_top")]
        return min(found, default=None)

    def test_ribs_have_a_lead_in(self):
        """The tip is narrower than the rib, from below and from both sides."""
        back = -scad_value("wall") - scad_value("fit") + scad_value("margin") - scad_value("tongue_t")
        width, lead = scad_value("latch_w") - 2 * scad_value("latch_play"), scad_value("latch_lead")
        for x in scad_value("hook_x"):
            middle = x + scad_value("hook_w") / 2
            tip = back - lead + 0.06
            with self.subTest(x=x):
                flat, low = self.rib_underside(middle, back + 0.5), self.rib_underside(middle, tip)
                self.assertIsNotNone(low, "no lead-in beyond the tongue")
                self.assertGreater(low - flat, lead - 0.15)     # sampled just short of the tip
                for side in (-1, 1):
                    edge = middle + side * (width / 2 - 0.15)
                    self.assertIsNotNone(self.rib_underside(edge, back + 0.5))
                    self.assertIsNone(self.rib_underside(edge, tip))

    def test_ribs_enter_with_print_errors(self):
        """The rear plate sits 0.2 mm low and the windows' bridged faces sag 0.2 mm up into them."""
        error = 0.2 + 0.2
        for x in scad_value("hook_x"):
            x0, x1 = x + 1.2, x + scad_value("hook_w") - 1.2
            top, rear = near_x(placed("top"), x0, x1), near_x(placed("rear"), x0, x1)
            rear = place(rear, (0, 0, -error))
            for forwards in (3, 2.4, 2, 1.5, 1, 0.5, 0):
                with self.subTest(x=x, forwards=forwards):
                    worst = overlap([place(top, (0, -forwards, 0))], [rear], 0.2, (x0, x1))
                    self.assertLess(worst, TOUCH)


# How the top goes on: (front raised, pushed forwards) in mm, from free of the ribs to seated.
ASSEMBLY = [(10, 3), (8, 3), (6, 2), (6, 1), (6, 0), (4, 0), (2, 0), (0, 0)]


class Assembly(unittest.TestCase):
    def test_top_goes_on(self):
        """The top with its board and the three screws that hold it, against the base with the rear plate and the main board in it."""
        moving = [str(STL / "top.stl"), mocks()["panel_board"], mocks()["actuators"], mocks()["encoder_shaft"],
                  mocks()["screws_panel"]]
        still = [placed("base"), placed("rear"), mock("main_board")]
        jobs = [(pose, moving, still, placed_move("top")) for pose in ASSEMBLY]
        with ProcessPoolExecutor(WORKERS) as pool:
            for (raised, forwards), worst in zip(ASSEMBLY, pool.map(assembly_pose, jobs)):
                with self.subTest(front_raised=raised, forwards=forwards):
                    self.assertLess(worst[0], TOUCH, f"at {worst[1]}")


class StatusLed(unittest.TestCase):
    def test_light_hole(self):
        x, y = scad_value("status_led")
        hole = scad_value("status_hole") / 2
        for (u, v), spans in part_columns("top", 0.2).items():     # printed upside down: v is the board's y
            r = math.hypot(u - x, v - y)
            if r < hole - 0.1:
                self.assertEqual(spans, [])
            elif hole + 0.1 < r < hole + 0.5:
                self.assertEqual(len(spans), 1)
                self.assertLess(spans[0][0], 0.01, "the hole runs into a label")


if __name__ == "__main__":
    unittest.main()
