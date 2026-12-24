"""Measures solids by shooting parallel rays through their triangles.

Along a ray the points where a closed solid begins and ends are exact, so overlaps
and gaps between solids are exact too. Only the spacing of the rays is a choice.
"""
import math
import struct
from pathlib import Path

# Offsets keep rays off edges that lie on round numbers.
SHIFT_U, SHIFT_V = 0.01373, 0.00719


def read_stl(path):
    """Triangles of a binary STL as (x1, y1, z1, x2, ..., z3)."""
    data = Path(path).read_bytes()
    count = struct.unpack_from("<I", data, 80)[0]
    if len(data) != 84 + 50 * count:
        raise ValueError(f"{path} is not a binary STL")
    return [struct.unpack_from("<9f", data, 96 + 50 * n) for n in range(count)]


def place(triangles, move, turn=0):
    """Turns the triangles about the x axis by a multiple of 90 degrees, then moves them."""
    c, s = {0: (1, 0), 90: (0, 1), -90: (0, -1), 180: (-1, 0)}[turn]
    dx, dy, dz = move
    return [tuple(v for k in (0, 3, 6) for v in
                  (t[k] + dx, c * t[k + 1] - s * t[k + 2] + dy, s * t[k + 1] + c * t[k + 2] + dz))
            for t in triangles]


def shoot(triangles, axis, pitch, u_range, hits, tag=0):
    """Adds (w, enters, tag) to hits[(i, j)] for every ray along axis with u in u_range.

    (u, v, w) is a cyclic permutation of (x, y, z) with w along the ray.
    """
    a, b, c = {"z": (0, 1, 2), "x": (1, 2, 0), "y": (2, 0, 1)}[axis]
    first = math.ceil((u_range[0] - SHIFT_U) / pitch)
    last = math.ceil((u_range[1] - SHIFT_U) / pitch)       # exclusive, so strips do not overlap
    for t in triangles:
        p = ((t[a], t[b], t[c]), (t[a + 3], t[b + 3], t[c + 3]), (t[a + 6], t[b + 6], t[c + 6]))
        low, high = min(q[0] for q in p), max(q[0] for q in p)
        i0 = max(first, math.ceil((low - SHIFT_U) / pitch))
        i1 = min(last, math.ceil((high - SHIFT_U) / pitch))
        if i0 >= i1:
            continue
        (u1, v1, w1), (u2, v2, w2), (u3, v3, w3) = p
        area = (u2 - u1) * (v3 - v1) - (u3 - u1) * (v2 - v1)
        if area == 0:
            continue
        gu = ((w2 - w1) * (v3 - v1) - (w3 - w1) * (v2 - v1)) / area
        gv = ((w3 - w1) * (u2 - u1) - (w2 - w1) * (u3 - u1)) / area
        enters = area < 0
        edges = [(min(p[m], p[n]), max(p[m], p[n])) for m, n in ((0, 1), (1, 2), (2, 0))]
        for i in range(i0, i1):
            u = i * pitch + SHIFT_U
            cuts = [e[0][1] + (e[1][1] - e[0][1]) * (u - e[0][0]) / (e[1][0] - e[0][0])
                    for e in edges if e[0][0] < u <= e[1][0]]
            if len(cuts) != 2:
                continue
            j0 = math.ceil((min(cuts) - SHIFT_V) / pitch)
            j1 = math.ceil((max(cuts) - SHIFT_V) / pitch)
            for j in range(j0, j1):
                w = w1 + gu * (u - u1) + gv * (j * pitch + SHIFT_V - v1)
                hits.setdefault((i, j), []).append((w, enters, tag))


def solid_spans(ray):
    """Turns the hits of one ray into (start, end, tag), sorted by start."""
    spans, depth, start = [], {}, {}
    for w, enters, tag in sorted(ray, key=lambda h: h[0]):
        now = depth.get(tag, 0)
        depth[tag] = now + (1 if enters else -1)
        if now == 0:
            start[tag] = w
        elif depth[tag] == 0:
            spans.append((min(start[tag], w), w, tag))
    spans.sort()
    return spans


def columns(triangles, pitch, u_range=(-1e3, 1e3)):
    """Vertical rays through one solid: {(x, y): [(z0, z1), ...]}."""
    hits = {}
    shoot(triangles, "z", pitch, u_range, hits)
    return {(i * pitch + SHIFT_U, j * pitch + SHIFT_V): [(s, e) for s, e, _ in solid_spans(r)]
            for (i, j), r in hits.items()}
