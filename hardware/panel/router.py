"""Lay every signal that gen_board.py does not script, and write routes.json.

    gcc -O3 -o router hardware/panel/router.c -lm
    KPY hardware/panel/router.py path/to/router          # what is open in routes.json
    KPY hardware/panel/router.py path/to/router fresh    # everything from nothing
    ... --routes PATH                                    # another file than routes.json

router.c lays nets together on a 0.1 mm grid, on both outer layers; the supplies and the
ground have the inner ones. This file gives it the real shapes of all copper. If nets are
still open, those near a trouble spot are taken up and laid again, up to 30 times. The
board needs only routes.json, not this program, and KiCad's DRC has the last word.
"""
import contextlib
import io
import json
import math
import random
import re
import subprocess
import sys
import tempfile
from pathlib import Path

import numpy as np
import shapely
from shapely.geometry import LineString, Point, Polygon, box
from shapely.ops import nearest_points, unary_union

import gen_board as gen
from gen_board import B, F, GND

GAP = 0.165                 # 0.15 mm and a little for the grid
QUIET = re.compile(r"PAD\d+_(SENSE|MUX|ADC)|PAD_MUX|PAD_ADC|VREG_AVDD")
NOISY = re.compile(r"LED\d+_DIN|LED_DATA.*|SCREEN_(BL|SCK|MOSI)|VREG_LX|MUX_S\d|ROW\d|COL\d")
SIDES = (F, B)
STEP, WIDTH = 0.1, 0.15      # of router.c
WIDE, HIGH = round(gen.WIDTH / STEP) + 1, round(gen.HEIGHT / STEP) + 1


def gap_between(a, b):
    if QUIET.fullmatch(a) and NOISY.fullmatch(b) or QUIET.fullmatch(b) and NOISY.fullmatch(a):
        return 0.52
    return GAP


def kind_of(net):
    return 1 if QUIET.fullmatch(net) else 2 if NOISY.fullmatch(net) else 0


class Item:
    def __init__(self, net, sides, shape, hole=None, row=None, pad=False):
        self.net, self.sides, self.shape = net, sides, shape
        self.hole, self.row, self.pad = hole, row, pad


def from_row(row):
    net, layer, width, *at = row
    if layer == "via":
        return Item(net, SIDES, Point(at).buffer(0.3), Point(at).buffer(0.15), tuple(row))
    side = F if layer == "F" else B
    return Item(net, (side,), LineString([at[:2], at[2:]]).buffer(width / 2), None, tuple(row))


def joined(net, a, b):
    """Touching, or both joined to the net's area on the second inner layer."""
    if set(a.sides) & set(b.sides) and a.shape.intersects(b.shape):
        return True
    return all(i.hole and gen.plane_at(i.hole.centroid.x, i.hole.centroid.y) == net for i in (a, b))


class Router:
    def __init__(self, board, rows):
        """board: with scripted copper only. rows: the contents of routes.json."""
        self.items, self.closed, self.screws = [], [], []
        for fp in board.board.GetFootprints():
            for pad in fp.Pads():
                drill = max(gen.ToMM(pad.GetDrillSize().x), gen.ToMM(pad.GetDrillSize().y))
                at = Point(gen.ToMM(pad.GetPosition().x), gen.ToMM(pad.GetPosition().y))
                self.items.append(Item(pad.GetNetname() or f"none {fp.GetReference()}.{pad.GetNumber()}",
                                       SIDES if drill else (B if fp.IsFlipped() else F,),
                                       gen.pad_shape(pad), at.buffer(drill / 2) if drill else None, pad=True))
            if fp.GetReference().startswith("PAD"):
                self.closed.append(board.electrodes(fp).buffer(0.35))
            if fp.GetReference().startswith("H"):
                at = Point(gen.ToMM(fp.GetPosition().x), gen.ToMM(fp.GetPosition().y))
                self.screws.append(at.buffer(gen.SCREW + 0.1))
            for zone in fp.Zones():
                b = zone.GetBoundingBox()
                self.closed.append(box(*(gen.ToMM(v) for v in (b.GetLeft(), b.GetTop(), b.GetRight(),
                                                              b.GetBottom()))).buffer(0.35))
        self.closed += self.screws
        for track in board.board.GetTracks():
            item = from_row(gen.key(track))
            item.row = None
            self.items.append(item)
        for zone in board.board.Zones():
            if zone.GetLayer() in (F, B) and not zone.GetIsRuleArea() and zone.GetNetname() != GND:
                line = zone.Outline().Outline(0)
                self.items.append(Item(zone.GetNetname(), (zone.GetLayer(),), Polygon(
                    [(gen.ToMM(line.CPoint(n).x), gen.ToMM(line.CPoint(n).y)) for n in range(line.PointCount())])))
        self.items += [from_row(row) for row in rows]

    def rows(self):
        return sorted(item.row for item in self.items if item.row)

    # --- What is connected

    def groups(self, net):
        items = [i for i in self.items if i.net == net]
        group = list(range(len(items)))

        def root(n):
            while group[n] != n:
                group[n] = group[group[n]]
                n = group[n]
            return n
        for a in range(len(items)):
            for b in range(a):
                if root(a) != root(b) and joined(net, items[a], items[b]):
                    group[root(a)] = root(b)
        found = {}
        for n, item in enumerate(items):
            found.setdefault(root(n), []).append(item)
        return list(found.values())

    def open_nets(self):
        names = sorted({i.net for i in self.items if not i.net.startswith("none ")} - {GND})
        return [n for n in names if len(self.groups(n)) > 1]

    def needed(self, item):
        """Whether the net falls apart without this track or via."""
        whole = len(self.groups(item.net))
        rest = Router.__new__(Router)
        rest.items = [i for i in self.items if i.net == item.net and i is not item]
        return len(rest.groups(item.net)) > whole

    def gaps(self, net):
        """The ends of the shortest gap between the parts of an open net."""
        shapes = [unary_union([i.shape for i in group]) for group in self.groups(net)]
        a, b = min(((a, b) for n, a in enumerate(shapes) for b in shapes[:n]), key=lambda s: s[0].distance(s[1]))
        return [(p.x, p.y) for p in nearest_points(a, b)]

    def drop_stubs(self):
        """Take away routed tracks and vias that lead nowhere."""
        while True:
            loose = []
            for net in {i.net for i in self.items if i.row}:
                items = [i for i in self.items if i.net == net]
                for item in items:
                    if not item.row:
                        continue
                    ends = [item.row[3:5], item.row[5:7]] if item.row[1] != "via" else [item.row[3:5]]
                    if item.row[1] == "via":
                        sides = {s for s in SIDES for o in items
                                 if o is not item and s in o.sides and o.shape.intersects(item.shape)}
                        if len(sides) < 2:
                            loose.append(item)
                    elif not all(any(o is not item and set(o.sides) & set(item.sides)
                                     and o.shape.distance(Point(end)) < 0.01 for o in items) for end in ends):
                        loose.append(item)
            loose = [i for i in loose if not self.needed(i)]
            if not loose:
                return
            for item in loose:
                if not self.needed(item):               # the one before may have changed that
                    self.items.remove(item)

    # --- All nets at once, through router.c

    def cells(self, shape):
        """Grid points inside a shape, as flat numbers."""
        x0, y0, x1, y1 = shape.bounds
        xs = np.arange(max(0, math.floor(x0 / STEP)), min(WIDE - 1, math.ceil(x1 / STEP)) + 1)
        ys = np.arange(max(0, math.floor(y0 / STEP)), min(HIGH - 1, math.ceil(y1 / STEP)) + 1)
        if not len(xs) or not len(ys):
            return np.zeros(0, dtype=np.int64)
        gx, gy = np.meshgrid(xs, ys)
        inside = shapely.contains_xy(shape, gx * STEP, gy * STEP)
        return (gy[inside] * WIDE + gx[inside]).astype(np.int64)

    def maps(self, ids):
        size = WIDE * HIGH
        tracks, vias = np.zeros(2 * size, np.int16), np.zeros(size, np.int16)
        zones = {1: np.zeros(2 * size, np.uint8), 2: np.zeros(2 * size, np.uint8)}
        dear = np.zeros(2 * size, np.uint8)

        def take(where, cells, owner):
            old = where[cells]
            where[cells] = np.where((old == 0) | (old == owner), owner, -1)
        for item in self.items:
            owner = ids.get(item.net, -1)
            around = self.cells(item.shape.buffer(0.15 + WIDTH / 2 + (-0.003 if item.row else 0.005)))
            for side in item.sides:
                take(tracks, around + SIDES.index(side) * size, owner)
            take(vias, self.cells(item.shape.buffer(0.15 + 0.3 + (-0.003 if item.row else 0.005))), owner)
            if item.hole:
                vias[self.cells(item.hole.buffer(0.15 + 0.26))] = -1
                cells = self.cells(item.hole.buffer(0.26 + WIDTH / 2))
                for k in (0, size):
                    take(tracks, cells + k, owner)
            if item.pad and len(item.sides) == 1:       # no via in a pad: it would drink the solder
                vias[self.cells(item.shape.buffer(0.32))] = -1
            kind = kind_of(item.net)
            if kind:
                for side in item.sides:
                    zones[3 - kind][self.cells(item.shape.buffer(0.5 + WIDTH / 2 + 0.01)) + SIDES.index(side) * size] = 1
        for item in self.items:                         # let a net out of its own pads
            kind = kind_of(item.net)
            if kind and item.pad:
                cells = self.cells(item.shape.buffer(1.0))
                for side in item.sides:
                    zones[kind][cells + SIDES.index(side) * size] = 0
        for area in self.closed:
            tracks[self.cells(area)] = -1
            if area.area < 100:                         # screws and keep-outs of the screen, on both sides
                tracks[self.cells(area) + size] = -1
            vias[self.cells(area.buffer(0.3))] = -1
        for where, edge in ((tracks[:size], 0.52 + WIDTH / 2), (tracks[size:], 0.52 + WIDTH / 2), (vias, 0.82)):
            n = math.ceil(edge / STEP)
            grid = where.reshape(HIGH, WIDE)
            grid[:n], grid[-n:], grid[:, :n], grid[:, -n:] = -1, -1, -1, -1
        return tracks, vias, zones[1], zones[2], dear

    def route_all(self, program, folder, rounds):
        """Lay every open net. Gives the nets that still share room."""
        open_nets = {net: self.groups(net) for net in self.open_nets()}
        size = WIDE * HIGH
        order = sorted(open_nets, key=lambda n: (sum(1 for g in open_nets[n] for _ in g), n))
        ids = {net: n for n, net in enumerate(order, 1)}
        maps = self.maps(ids)
        with open(folder / "in.bin", "wb") as out:
            out.write(np.array([WIDE, HIGH, len(ids)], np.int32).tobytes())
            for part in maps:
                out.write(part.tobytes())
            for net in order:
                pins = []
                for n, group in enumerate(open_nets[net]):
                    found = set()
                    for item in group:
                        cells = self.cells(item.shape.buffer(-0.02))
                        for side in item.sides:
                            k = cells + SIDES.index(side) * size
                            found |= set(k[(maps[0][k] == 0) | (maps[0][k] == ids[net])].tolist())
                    if not found:
                        sys.exit(f"{net}: no way out of a part of it")
                    pins += [(n, cell) for cell in sorted(found)]
                out.write(np.array([kind_of(net), len(open_nets[net]), len(pins)], np.int32).tobytes())
                out.write(np.array(pins, np.int32).tobytes())
        with subprocess.Popen([str(program), str(folder / "in.bin"), str(folder / "out.bin"), *rounds],
                              stdout=subprocess.PIPE, text=True) as run:
            for line in run.stdout:
                print(re.sub(r"^net (\d+)", lambda m: order[int(m[1]) - 1], line), end="", flush=True)
        data = np.fromfile(folder / "out.bin", np.int32).tolist()
        rows, bad, n = [], [], 0
        while n < len(data):
            number, length, state = data[n:n + 3]
            if state:
                bad.append(order[number - 1])
            rows += self.rows_of(order[number - 1], data[n + 3:n + 3 + length])
            n += 3 + length
        return rows, bad

    @staticmethod
    def rows_of(net, cells):
        size = WIDE * HIGH
        rows, run = [], []

        def finish():
            for a, b in zip(run, run[1:]):
                p, q = sorted((a[1:], b[1:]))
                rows.append((net, a[0], WIDTH, *p, *q))
            run.clear()
        for cell in cells:
            if cell < 0:
                finish()
                continue
            at = ("F" if cell < size else "B", round(cell % size % WIDE * STEP, 3), round(cell % size // WIDE * STEP, 3))
            if run and at[0] != run[-1][0]:
                finish()
                rows.append((net, "via", 0.6, *at[1:]))
            if len(run) > 1 and abs((run[-1][1] - run[-2][1]) * (at[2] - run[-1][2])
                                    - (run[-1][2] - run[-2][2]) * (at[1] - run[-1][1])) < 1e-9:
                run.pop()
            run.append(at)
        finish()
        return rows

    def widen(self):
        """Signals 0.2 mm and supplies up to 0.5 mm wide, where the surroundings allow it."""
        for item in [i for i in self.items if i.row and i.row[1] != "via"]:
            line = LineString([item.row[3:5], item.row[5:7]])
            near = [i for i in self.items if i.net != item.net and set(i.sides) & set(item.sides)
                    and i.shape.distance(line) < 0.9]
            holes = [i.hole for i in self.items if i.hole and i.net != item.net and i.hole.distance(line) < 0.8]
            for width in (0.5, 0.4, 0.3, 0.2) if item.net.startswith("+") else (0.2,):
                if all(i.shape.distance(line) > width / 2 + gap_between(item.net, i.net) for i in near) \
                        and all(x.distance(line) > width / 2 + 0.26 for x in holes) \
                        and not any(c.distance(line) < width / 2 for c in (self.closed if F in item.sides else self.screws)):
                    self.items.remove(item)
                    self.items.append(from_row((*item.row[:2], width, *item.row[3:])))
                    break


def scripted():
    board = gen.Board()
    board.outline()
    board.place()
    gen.Copper(board).lay()
    return board


def main(argv):
    program = Path(argv[0]).resolve()
    if "--routes" in argv:
        gen.ROUTES = Path(argv[argv.index("--routes") + 1])
    board = scripted()
    rows = [] if "fresh" in argv else [tuple(r) for r in json.loads(gen.ROUTES.read_text(encoding="utf-8"))]
    work = Router(board, rows)
    bad = work.open_nets()
    spots, first = [], True
    for turn in range(31):
        if not bad:
            break
        random.seed(turn)
        reach = random.uniform(1.8, 4.5)
        settings = ["40", *random.choice([("1.35", "0.6"), ("1.2", "1.0"), ("1.5", "0.4")]), "1000"]
        if first:                                   # all that is open, around what is there
            near, settings = set(bad), ["60", "1.35", "0.6", "100"]
        else:
            near = {i.net for i in work.items if i.row and random.random() < 0.95
                    and any(i.shape.distance(Point(p)) < reach for p in spots)} | set(bad)
        keep = [row for row in rows if row[0] not in near]
        log = io.StringIO()
        with tempfile.TemporaryDirectory() as folder, contextlib.redirect_stdout(log):
            new, left = Router(board, keep).route_all(program, Path(folder), settings)
        print(f"turn {turn}: {len(near)} nets taken up, {len(left)} still open", flush=True)
        if first or len(left) <= len(bad):
            rows, bad = keep + [row for row in new if row[0] not in left], left
            work = Router(board, rows)
            spots = [(float(x), float(y)) for x, y in re.findall(r" ([\d.]+),([\d.]+)[FB]", log.getvalue())]
            spots += [spot for net in bad for spot in work.gaps(net)]
        first = False
    work.drop_stubs()
    work.widen()
    gen.write_routes(work.rows())
    if bad:
        sys.exit(f"still open: {', '.join(bad)}")


if __name__ == "__main__":
    main(sys.argv[1:])
