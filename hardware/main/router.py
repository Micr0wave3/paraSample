"""Lay the signals that gen_board.py does not script, and write routes.json.

    gcc -O3 -o router hardware/main/router.c -lm
    KPY hardware/main/router.py path/to/router critical      # the groups of CRITICAL, from nothing
    KPY hardware/main/router.py path/to/router only REGEX    # the open nets that match, around the others
    KPY hardware/main/router.py path/to/router all           # every open net, around the others
    KPY hardware/main/router.py path/to/router again REGEX   # the nets of CRITICAL that match, once more
    ... --routes PATH --from PATH                            # write, read another file than routes.json

router.c lays nets together on a 0.05 mm grid, on both outer layers; the supplies and the
ground have the inner ones. This file gives it the real shapes of all copper. The board needs
only routes.json, not this program, and KiCad's DRC has the last word. Same method as
hardware/panel/router.py.
"""
import json
import math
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
from gen_board import B, F, FAST, GND

GAP = 0.125                 # 0.12 mm and a little for the grid
QUIET = re.compile(r"LINE_.*|INST_.*|GUITAR_.*|MIC_.*|CODEC_(IN|HP|REF).*|DAC_OUT.*|PHONES_[LR].*|SWITCH_BIAS"
                   r"|\+3V3A|\+5V_A|CODEC_AVDD|RST_N|SENSE_.*|OVP|ILIM|SOFT_START")
# Nets of FAST keep the same plane below them: on the back they do not cross a border of the supply areas.
NOISY = re.compile(r"SW_\dV\d|PSRAM_S?CLK|.*MCLK.*|SD_CLK|CARD_CLK|XTAL_OUT|XOUT|XIN|.*_FLY_[PN]|AUDIO_.*|I2S_.*"
                   r"|I2C_.*|.*UART_.*|MIDI_[RT]X")
CRITICAL = re.compile(r"PSRAM_(D\d|S?CLK|CS._N)|CARD_(CLK|CMD|D\d)|SD_.*|FLASH_.*|MCLK_.*|I2S_.*|AUDIO_.*|LINE_.*|INST_.*"
                      r"|GUITAR_.*|MIC_.*|CODEC_(IN|HP|REF|.VDD).*|DAC_(OUT|FLY|VNEG|LDO).*|PHONES_[LR](_AC)?|SWITCH_BIAS|AMP_.*")
STRONG = re.compile(r"\+.*|AMP_.*|VBUS|PHONES_[LR](_AC)?|CODEC_HP.|MIDI_OUT_SOURCE")
SIDES = (F, B)
STEP, WIDTH, VIA, DRILL = 0.05, 0.12, 0.45, 0.2      # of router.c
WIDE, HIGH = round(gen.WIDTH / STEP) + 1, round(gen.HEIGHT / STEP) + 1


USB = re.compile(r"USB_D[PM]")
USB_GAP = 0.53              # XU316 datasheet page 30, 0.51 mm to slow signals, and a little


def gap_between(a, b):
    if USB.fullmatch(a) or USB.fullmatch(b):
        return USB_GAP
    if QUIET.fullmatch(a) and NOISY.fullmatch(b) or QUIET.fullmatch(b) and NOISY.fullmatch(a):
        return 0.52
    return GAP


def kind_of(net):
    return 1 if QUIET.fullmatch(net) else 2 if NOISY.fullmatch(net) else 0


class Item:
    def __init__(self, net, sides, shape, hole=None, row=None, pad=False, fine=False):
        self.net, self.sides, self.shape = net, sides, shape
        self.hole, self.row, self.pad = hole, row, pad
        self.fine = fine            # a pad so close to its neighbours that quiet and noisy ones meet there


def from_row(row):
    net, layer, width, *at = row
    if layer == "via":
        return Item(net, SIDES, Point(at).buffer(width / 2), Point(at).buffer(0.1 if width < 0.6 else 0.15), tuple(row))
    side = F if layer == "F" else B
    return Item(net, (side,), LineString([at[:2], at[2:]]).buffer(width / 2), None, tuple(row))


def joined(net, a, b):
    """Touching, or both joined to the net's area on the second inner layer."""
    if set(a.sides) & set(b.sides) and a.shape.intersects(b.shape):
        return True
    return all(i.hole and on_plane(i.hole.centroid) == net for i in (a, b))


def on_plane(at):
    """The net of the second inner layer at a point. gen.plane_at asks for room round a new via as well."""
    return next((net for net, area in reversed(gen.PLANES) if area.contains(at)), GND)


class Router:
    def __init__(self, board, rows):
        """board: with scripted copper only. rows: the contents of routes.json."""
        self.items, self.metal = [], []
        self.chips = []         # U1 and U107, where the USB pair spreads to the pads
        self.screws = [Point(h["x"], h["y"]).buffer(gen.CLEAR[h["d"]] + WIDTH / 2 + 0.01) for h in gen.HOLES]
        for fp in board.board.GetFootprints():
            for pad in fp.Pads():
                if not pad.IsOnCopperLayer() and not pad.HasHole():
                    continue
                drill = max(gen.ToMM(pad.GetDrillSize().x), gen.ToMM(pad.GetDrillSize().y))
                at = Point(gen.ToMM(pad.GetPosition().x), gen.ToMM(pad.GetPosition().y))
                sides = SIDES if drill else tuple(s for s in SIDES if pad.IsOnLayer(s))
                self.items.append(Item(pad.GetNetname() or f"none {fp.GetReference()}.{pad.GetNumber()}",
                                       sides, unary_union([gen.pad_shape(pad, s) for s in sides]),
                                       at.buffer(drill / 2) if drill else None, pad=True,
                                       fine=fp.GetReference() in ("U1", "U400", "U403")))
            for zone in fp.Zones():                     # the card socket forbids tracks below its contacts
                line = zone.Outline().Outline(0)
                self.screws.append(Polygon([(gen.ToMM(line.CPoint(n).x), gen.ToMM(line.CPoint(n).y))
                                            for n in range(line.PointCount())]).buffer(WIDTH / 2 + 0.01))
            if fp.GetReference() in ("U1", "U107"):
                yard = gen.Silkscreen.box_of(fp.GetCourtyard(F))
                self.chips.append(yard.buffer(0.55, join_style=2))
                if fp.GetReference() == "U1":
                    self.under = yard
            corners = next((c for name, c in gen.METAL.items() if name in fp.GetFPIDAsString()), None)
            if corners:
                self.metal.append(board.of(fp, corners))
        for track in board.board.GetTracks():
            item = from_row(gen.key(track))
            item.row = None
            self.items.append(item)
        for zone in board.board.Zones():
            if zone.GetLayer() in (F, B) and not zone.GetIsRuleArea():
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
        if shape.is_empty:
            return np.zeros(0, dtype=np.int64)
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
        split = np.zeros(2 * size, np.uint8)            # borders of the supply areas, seen from the back
        for _, area in gen.PLANES:
            for part in getattr(area, "geoms", [area]):
                split[self.cells(part.exterior.buffer(0.2 + WIDTH / 2)) + size] = 1

        def take(where, cells, owner):
            old = where[cells]
            where[cells] = np.where((old == 0) | (old == owner), owner, -1)
        for item in self.items:
            owner = ids.get(item.net, -1)
            around = self.cells(item.shape.buffer(0.12 + WIDTH / 2 + (-0.0005 if item.row else 0.004)))
            for side in item.sides:
                take(tracks, around + SIDES.index(side) * size, owner)
            take(vias, self.cells(item.shape.buffer(0.12 + VIA / 2 + (-0.0005 if item.row else 0.004))), owner)
            if item.hole:
                vias[self.cells(item.hole.buffer(max(DRILL / 2 + 0.255, VIA / 2 + 0.205)))] = -1
                cells = self.cells(item.hole.buffer(0.205 + WIDTH / 2))
                for k in (0, size):
                    take(tracks, cells + k, owner)
            if item.pad and len(item.sides) == 1:       # no via in a pad: it would drink the solder
                vias[self.cells(item.shape.buffer(DRILL / 2 + 0.11))] = -1
            kind = kind_of(item.net)
            if kind:
                for side in item.sides:
                    zones[3 - kind][self.cells(item.shape.buffer(0.5 + WIDTH / 2 + 0.01)) + SIDES.index(side) * size] = 1
            if USB.fullmatch(item.net) and not item.pad:
                pair = item.shape.difference(unary_union(self.chips))
                tracks[self.cells(pair.buffer(USB_GAP + WIDTH / 2))] = -1
                vias[self.cells(pair.buffer(USB_GAP + VIA / 2))] = -1
        for item in self.items:                         # let a net out of its own pads
            kind = kind_of(item.net)
            if kind and item.fine:
                cells = self.cells(item.shape.buffer(0.8))
                for side in item.sides:
                    zones[kind][cells + SIDES.index(side) * size] = 0
        for area in self.metal:                         # nothing under metal but a way out of a pad
            free = [i.shape.buffer(0.8) for i in self.items if i.pad and not i.net.startswith("none ") and i.shape.distance(area) < 1]
            tracks[self.cells(area.buffer(WIDTH / 2).difference(unary_union(free)))] = -1
            vias[self.cells(area.buffer(VIA / 2))] = -1
        for area in self.screws:
            for k in (0, size):
                tracks[self.cells(area) + k] = -1
            vias[self.cells(area.buffer((VIA - WIDTH) / 2))] = -1
        for where, edge in ((tracks[:size], 0.35 + WIDTH / 2), (tracks[size:], 0.35 + WIDTH / 2), (vias, 0.6)):
            n = math.ceil(edge / STEP)
            grid = where.reshape(HIGH, WIDE)
            grid[:n], grid[-n:], grid[:, :n], grid[:, -n:] = -1, -1, -1, -1
        for item in self.items:                         # no signal under the switching areas either
            if item.net.startswith("SW_") and not item.net.startswith("SW_OFF"):
                tracks[self.cells(item.shape.buffer(0.5 + WIDTH / 2)) + size] = -1
        # Nothing between the crystal and U1.
        crystal = unary_union([i.shape for i in self.items if i.net in ("XIN", "XOUT", "XTAL_OUT") and not i.fine]).convex_hull
        tracks[self.cells(crystal.buffer(0.4 + WIDTH / 2))] = -1
        vias[self.cells(crystal.buffer(0.4 + VIA / 2))] = -1
        # Vias close together tear one large hole into the ground layer, and U1 wants whole ground below.
        dear = np.ones(size, np.uint8)
        for item in self.items:
            if item.hole:
                dear[self.cells(item.hole.centroid.buffer(1.05))] = 2
        dear[self.cells(self.under)] = 4
        for area in self.torn():
            vias[self.cells(area)] = -1
        return tracks, vias, zones[1], zones[2], split, dear

    def torn(self):
        """Where another via would join the holes of its neighbours in the ground layer into one of 3 mm."""
        space, most = 0.2, 2.85             # round a via in the plane; how far its hole may reach
        new = VIA / 2 + space
        groups = []
        for hole in [i.shape.buffer(space) for i in self.items if i.hole and not i.pad and i.net != GND]:
            near = [g for g in groups if any(h.distance(hole) < 0.2 for h in g)]       # thinner copper is left out
            groups = [g for g in groups if g not in near] + [sum(near, []) + [hole]]
        groups = [unary_union(g) for g in groups]
        around = [g.buffer(new + 0.2) for g in groups]
        for n, (holes, area) in enumerate(zip(groups, around)):
            x0, y0, x1, y1 = holes.bounds
            yield area.difference(box(x1 - most + new, y1 - most + new, x0 + most - new, y0 + most - new))
            for more, other in zip(groups[:n], around[:n]):
                if other.intersects(area):
                    x0, y0, x1, y1 = holes.union(more).bounds
                    if max(x1 - x0, y1 - y0) > most:
                        yield area.intersection(other)

    def route_all(self, program, folder, rounds, wanted):
        """Lay every open net. Gives the nets that still share room."""
        open_nets = {net: self.groups(net) for net in self.open_nets() if wanted(net)}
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
                out.write(np.array([kind_of(net), int(bool(FAST.fullmatch(net))), len(open_nets[net]), len(pins)], np.int32).tobytes())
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
                rows.append((net, "via", VIA, *at[1:]))
            if len(run) > 1 and abs((run[-1][1] - run[-2][1]) * (at[2] - run[-1][2])
                                    - (run[-1][2] - run[-2][2]) * (at[1] - run[-1][1])) < 1e-9:
                run.pop()
            run.append(at)
        finish()
        return rows

    def widen(self):
        """Signals up to 0.2 mm, supplies and headphones up to 0.5 mm wide, where the surroundings allow it."""
        for item in [i for i in self.items if i.row and i.row[1] != "via"]:
            line = LineString([item.row[3:5], item.row[5:7]])
            near = [i for i in self.items if i.net != item.net and set(i.sides) & set(item.sides)
                    and i.shape.distance(line) < 0.9]
            holes = [i.hole for i in self.items if i.hole and i.net != item.net and i.hole.distance(line) < 0.8]
            closed = self.screws + (self.metal if F in item.sides else [])
            for width in (0.5, 0.4, 0.3, 0.2, 0.15) if STRONG.fullmatch(item.net) else (0.2, 0.15):
                if width <= item.row[2]:
                    break
                if all(i.shape.distance(line) > width / 2 + gap_between(item.net, i.net) for i in near) \
                        and all(x.distance(line) > width / 2 + 0.2 for x in holes) \
                        and not any(0 < c.distance(line) < width / 2 for c in closed):
                    self.items.remove(item)
                    self.items.append(from_row((*item.row[:2], width, *item.row[3:])))
                    break


    # --- Equal lengths

    def length(self, net):
        return sum(math.dist(i.row[3:5], i.row[5:7]) for i in self.items if i.net == net and i.row and i.row[1] != "via")

    def bump(self, net, more):
        """Lead one straight piece of a net round a small detour, `more` longer at most.
        Gives what it gained."""
        others = [i for i in self.items if i.net != net]
        own = [i for i in self.items if i.net == net]
        pieces = sorted((i for i in own if i.row and i.row[1] != "via"), key=lambda i: -math.dist(i.row[3:5], i.row[5:7]))
        for high in np.arange(min(more / 2, 1.5), 0.29, -0.1):
            for item in pieces:
                _, layer, width, *at = item.row
                a, b = at[:2], at[2:]
                long, wide = math.dist(a, b), 2 * width + 0.3
                if long < wide + 0.4:
                    continue
                ux, uy = (b[0] - a[0]) / long, (b[1] - a[1]) / long
                for start in np.arange(0.2, long - wide - 0.19, 0.1):
                    for side in (1, -1):
                        def spot(along, up):
                            return (round(a[0] + ux * along - uy * up * side, 3), round(a[1] + uy * along + ux * up * side, 3))
                        path = [spot(start, 0), spot(start, high), spot(start + wide, high), spot(start + wide, 0)]
                        line = LineString(path)
                        near = [i for i in others if layer in "FB" and (F if layer == "F" else B) in i.sides]
                        if any(i.shape.distance(line) < width / 2 + gap_between(net, i.net) for i in near) \
                                or any(i.hole and i.hole.distance(line) < width / 2 + 0.2 for i in others) \
                                or any(i is not item and i.shape.distance(line) < width / 2 + 0.2 for i in own) \
                                or any(c.distance(line) < width / 2 for c in self.screws + (self.metal if layer == "F" else [])):
                            continue
                        if layer == "B" and FAST.fullmatch(net) and any(
                                part.exterior.distance(line) < 0.25 for _, area in gen.PLANES
                                for part in getattr(area, "geoms", [area])):
                            continue
                        self.items.remove(item)
                        points = [tuple(a), *path, tuple(b)]
                        for p, q in zip(points, points[1:]):
                            self.items.append(from_row((net, layer, width, *sorted((p, q))[0], *sorted((p, q))[1])))
                        return 2 * high
        return 0

    def match(self, nets, limit):
        """Lengthen the short ones of a group until all are within the limit."""
        goal = max(self.length(n) for n in nets) - limit
        for net in nets:
            while goal - self.length(net) > 0:
                if not self.bump(net, max(0.7, goal - self.length(net) + 0.1)):
                    print(f"no room to lengthen {net}: {self.length(net):.1f} mm of {goal:.1f}")
                    break


def scripted():
    routes, gen.ROUTES = gen.ROUTES, Path("none")
    board = gen.Board()
    board.outline()
    board.place()
    gen.Copper(board).lay()
    gen.ROUTES = routes
    return board


def main(argv):
    program, mode = Path(argv[0]).resolve(), argv[1]
    target = Path(argv[argv.index("--routes") + 1]) if "--routes" in argv else gen.ROUTES
    rounds = argv[argv.index("--rounds") + 1] if "--rounds" in argv else "60"
    source = Path(argv[argv.index("--from") + 1]) if "--from" in argv else gen.ROUTES
    board = scripted()
    rows = [] if mode == "critical" else [tuple(r) for r in json.loads(source.read_text(encoding="utf-8"))]
    wanted = CRITICAL.fullmatch if mode != "all" else lambda net: True
    if mode == "only":
        wanted = re.compile(argv[2]).fullmatch
    if mode == "again":
        rows = [row for row in rows if not re.fullmatch(argv[2], row[0])]
    work = Router(board, rows)
    with tempfile.TemporaryDirectory() as folder:
        new, bad = work.route_all(program, Path(folder), [rounds, "1.3", "0.6", "100"],
                                  wanted)
    work = Router(board, rows + [row for row in new if row[0] not in bad])
    work.drop_stubs()
    work.widen()
    if mode not in ("all", "only"):
        work.match([f"PSRAM_D{n}" for n in range(8)], 4.5)
        work.match([f"CARD_{n}" for n in ("CLK", "CMD", "D0", "D1", "D2", "D3")], 4.5)
    gen.ROUTES = target
    gen.write_routes(work.rows())
    print(f"still open: {', '.join(bad) or 'none'}")


if __name__ == "__main__":
    main(sys.argv[1:])
