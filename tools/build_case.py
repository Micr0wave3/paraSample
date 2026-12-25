"""Builds the case from the OpenSCAD sources.

    python tools/build_case.py            # rebuild the STLs in case/stl whose sources changed
    python tools/build_case.py renders    # the pictures in case/renders

case/stl/manifest.json records which sources and settings each STL came from.
Set OPENSCAD to use another OpenSCAD binary, KPY for KiCad's Python (renders only).
"""
import hashlib
import json
import os
import re
import subprocess
import sys
import threading
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
if str(ROOT) not in sys.path:
    sys.path.insert(0, str(ROOT))
from tools import export_mech  # noqa: E402

CASE = ROOT / "case"
STL = CASE / "stl"
MANIFEST = STL / "manifest.json"
CACHE = ROOT / "build" / "case"
OPENSCAD = os.environ.get("OPENSCAD", "C:/Program Files/OpenSCAD/openscad.com")
WORKERS = max(1, (os.cpu_count() or 2) // 2)

# Printed parts: STL name -> source, definitions.
PARTS = {
    "top": ("top.scad", {"$fn": 40}),
    "base": ("base.scad", {"$fn": 40}),
    "rear": ("rear.scad", {"$fn": 40}),
    "pad": ("pad.scad", {"part": "pad", "$fn": 64}),
    "pad_sub": ("pad.scad", {"part": "pad_sub", "$fn": 64}),
    "cap": ("caps.scad", {"$fn": 64}),
    "lightguide": ("lightguide.scad", {"$fn": 64}),
    "knob_pot": ("knobs.scad", {"part": "knob_pot", "$fn": 96}),
    "knob_encoder": ("knobs.scad", {"part": "knob_encoder", "$fn": 96}),
}
MOCKS = {name: ("mock.scad", {"part": name}) for name in (
    "panel_board", "actuators", "encoder_shaft", "main_board", "plugs", "screws", "screws_panel",
    "drivers_main", "drivers_panel", "drivers_case")}
# Separate pieces of the panel board, to colour them in the section pictures.
PICTURE_MOCKS = {name: ("mock.scad", {"part": name}) for name in (
    "bare_panel", "sheets_thick", "leds", "switches", "electrodes")}


def sources(name, seen=None):
    """The file and everything it includes or uses."""
    seen = {} if seen is None else seen
    if name not in seen:
        text = (CASE / name).read_text(encoding="utf-8")
        seen[name] = text
        for other in re.findall(r"^\s*(?:include|use)\s*<([^>]+)>", text, re.M):
            sources(other, seen)
    return seen


def input_hash(source, defines):
    files = sources(source)
    blob = json.dumps([sorted(files.items()), sorted(defines.items())])
    return hashlib.sha256(blob.encode()).hexdigest()


def file_hash(path):
    return hashlib.sha256(Path(path).read_bytes()).hexdigest()


def openscad(source, output, defines=(), *options):
    command = [OPENSCAD, "-o", str(output), *options]
    for key, value in dict(defines).items():
        command += ["-D", f"{key}={json.dumps(value)}"]
    # openscad.com writes its warnings to standard output
    run = subprocess.run([*command, str(CASE / source)], stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True)
    if run.returncode or re.search(r"WARNING|ERROR", run.stdout):
        raise RuntimeError(f"OpenSCAD failed on {source}:\n{run.stdout[:2000]}")


def make_stl(source, defines, output):
    partial = output.with_name(f"{output.name}.{os.getpid()}.part")
    openscad(source, partial, defines, "--export-format", "binstl")
    partial.replace(output)


def manifest():
    return json.loads(MANIFEST.read_text(encoding="utf-8")) if MANIFEST.exists() else {}


def is_current(name):
    entry, path = manifest().get(name), STL / f"{name}.stl"
    return bool(entry and path.exists() and entry["inputs"] == input_hash(*PARTS[name])
                and entry["stl"] == file_hash(path))


def build_parts(names=PARTS):
    STL.mkdir(exist_ok=True)
    stale = [n for n in names if not is_current(n)]
    inputs = {n: input_hash(*PARTS[n]) for n in stale}      # before building: a source may change meanwhile
    with ThreadPoolExecutor(WORKERS) as pool:
        list(pool.map(lambda n: make_stl(*PARTS[n], STL / f"{n}.stl"), stale))
    record = manifest()
    for n in stale:
        record[n] = {"inputs": inputs[n], "stl": file_hash(STL / f"{n}.stl")}
    MANIFEST.write_text(json.dumps(record, indent=2, sort_keys=True) + "\n",
                        encoding="utf-8", newline="\n")
    return stale


def build_mocks(wanted=MOCKS):
    """Boards, screws, plugs and screwdriver paths, cached outside the repository."""
    CACHE.mkdir(parents=True, exist_ok=True)

    def one(name):
        path = CACHE / f"{name}-{input_hash(*wanted[name])[:16]}.stl"
        if not path.exists():
            for old in CACHE.glob(f"{name}-*.stl"):
                old.unlink()
            make_stl(*wanted[name], path)
        return name, path
    with ThreadPoolExecutor(WORKERS) as pool:
        return dict(pool.map(one, wanted))


def layout():
    """Placements and dimensions as OpenSCAD computes them."""
    CACHE.mkdir(parents=True, exist_ok=True)
    out = CACHE / f"layout-{os.getpid()}-{threading.get_ident()}.echo"
    try:
        openscad("placements.scad", out, (), "--export-format", "echo")
        found = {}
        for line in out.read_text(encoding="utf-8").splitlines():
            key, _, value = line.removeprefix("ECHO: ").partition(" = ")
            found[key] = json.loads(value)
        return found
    finally:
        out.unlink(missing_ok=True)


def main(argv):
    if argv == ["renders"]:
        from tools import render_case
        render_case.main()
    elif not argv:
        export_mech.main(["params"])
        print("rebuilt:", ", ".join(build_parts()) or "nothing")
    else:
        sys.exit(__doc__)


if __name__ == "__main__":
    main(sys.argv[1:])
