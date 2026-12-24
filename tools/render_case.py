"""Pictures of the assembled case. Run through `python tools/build_case.py renders`."""
import os
import subprocess
from concurrent.futures import ThreadPoolExecutor

from tools.build_case import (CACHE, CASE, OPENSCAD, PICTURE_MOCKS, STL, MOCKS, build_mocks,
                              build_parts, layout)
from tools.stl_rays import place, read_stl

KPY = os.environ.get("KPY", "C:/Program Files/KiCad/10.0/bin/python.exe")   # for Pillow
SIZE = (1800, 1350)
# name -> camera: target x, y, z, rotation x, y, z, distance
VIEWS = {
    "closed": "86,-96,18,38,0,12,640",
    "exploded": "86,-90,105,66,0,28,1050",
    "section_pad": "51,-153,18,90,0,0,150",
    "section_button": "149,-168,18,90,0,90,150",
}
# Section -> axis across the cut, axes of the drawing, and how to stand the drawing up.
CUTS = {"section_pad": (1, 0, 2, "[90, 0, 0]"), "section_button": (0, 1, 2, "[90, 0, 90]")}
COLOURS = {"base": "#8fa6ba", "rear": "#d98a3d", "top": "#4d6070", "pad": "#e9cf9a", "pad_sub": "#e9cf9a",
           "cap": "#7f8f9b", "lightguide": "#19c3ff", "knob_pot": "#e2573b", "knob_encoder": "#e8b23a",
           "bare_panel": "#1f8a4c", "electrodes": "#ffc400", "sheets_thick": "#7a1fa2", "leds": "#ff2e93",
           "switches": "#1b1b1b", "actuators": "#c62828", "main_board": "#2a5d9f", "screws": "#b0b0b0"}
SHRINK = """
import sys
from PIL import Image
big = Image.open(sys.argv[1]).convert("RGB")
big.resize((big.width // 2, big.height // 2), Image.LANCZOS).save(sys.argv[2])
"""


def slice_loops(triangles, across, right, up, level):
    """Outlines of a solid where a plane cuts it, as lists of (right, up) points."""
    following = {}
    for t in triangles:
        corners = [(t[n + right], t[n + up], t[n + across] - level) for n in (0, 3, 6)]
        ends = {}
        for a, b in ((0, 1), (1, 2), (2, 0)):
            p, q = corners[a], corners[b]
            if (p[2] > 0) != (q[2] > 0):
                lo, hi = sorted((p, q))               # the same point from both neighbours
                f = lo[2] / (lo[2] - hi[2])
                ends[p[2] > 0] = (round(lo[0] + f * (hi[0] - lo[0]), 5), round(lo[1] + f * (hi[1] - lo[1]), 5))
        if len(ends) == 2 and ends[True] != ends[False]:
            following.setdefault(ends[True], []).append(ends[False])
    loops = []
    while following:
        start = point = next(iter(following))
        loop = []
        while point in following:
            loop.append(point)
            nexts = following[point]
            after = nexts.pop()
            if not nexts:
                del following[point]
            point = after
            if point == start:
                break
        if len(loop) > 2:
            loops.append(loop)
    return loops


def cross_sections(view):
    """OpenSCAD source that paints every cut face in the colour of its part."""
    across, right, up, stand = CUTS[view]
    placed = layout()["placements"]
    wanted = "PAD9" if view == "section_pad" else "SW2"
    level = next(p[2][across] for p in placed if p[1] == wanted) + 0.0137
    solids = [(p[0], place(read_stl(STL / f"{p[0]}.stl"), p[2], p[3])) for p in placed]
    mocks = {**build_mocks(PICTURE_MOCKS), **build_mocks({n: MOCKS[n] for n in ("actuators", "main_board", "screws")})}
    solids += [(name, read_stl(path)) for name, path in sorted(mocks.items(), key=lambda m: m[0] == "electrodes")]
    lines = []
    for name, triangles in solids:
        loops = slice_loops(triangles, across, right, up, level)
        if not loops:
            continue
        points = [list(p) for loop in loops for p in loop]
        paths, n = [], 0
        for loop in loops:
            paths.append(list(range(n, n + len(loop))))
            n += len(loop)
        move = [0, 0, 0]
        move[across] = level
        thick = 0.3 if name == "electrodes" else 0.2          # the electrode lies over the board
        lines.append(f'color("{COLOURS[name]}") translate({move}) rotate({stand}) '
                     f"linear_extrude({thick}) polygon({points}, {paths}, convexity = 20);")
    return "\n".join(lines)


def render(view):
    folder = CASE / "renders"
    folder.mkdir(exist_ok=True)
    big = CACHE / f"{view}-{os.getpid()}.png"
    name = view.replace("_", "-")
    done, partial = folder / f"{name}.png", CACHE / f"{name}-small.png"
    source = CASE / "assembly.scad"
    if view in CUTS:
        source = CACHE / f"{view}.scad"
        source.write_text(f'include <{(CASE / "assembly.scad").as_posix()}>\nmode = "{view}";\n'
                          f'stl = "{STL.as_posix()}/";\n'
                          + cross_sections(view), encoding="utf-8")
    run = subprocess.run(
        [OPENSCAD, "-o", str(big), "-D", f'mode="{view}"', "--preview", "--projection", "o" if "section" in view else "p",
         "--camera", VIEWS[view], "--imgsize", f"{SIZE[0] * 2},{SIZE[1] * 2}",
         "--colorscheme", "Tomorrow", str(source)], stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True)
    if run.returncode or "WARNING" in run.stdout:          # such as a part that was not found
        raise RuntimeError(run.stdout[:2000])
    subprocess.run([KPY, "-c", SHRINK, str(big), str(partial)], check=True)
    partial.replace(done)
    big.unlink()
    return done


def main(views=VIEWS):
    build_parts()
    build_mocks({**MOCKS, **PICTURE_MOCKS})                 # once, before the threads below need them
    with ThreadPoolExecutor(4) as pool:
        for path in pool.map(render, views):
            print(path)
