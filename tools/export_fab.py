"""Export the files a board maker and whoever solders the board need.

    python tools/export_fab.py hardware/panel [output folder] [--allow-unfinished]

The folder must hold one KiCad board and the schematic of the same name. The
files go to its `fab` subfolder. A `fab_notes.json` beside the board, if there
is one, adds what the board cannot say: parts bought elsewhere, things to check
before soldering, and hand-made items.

KiCad's DRC, with the check against the schematic, runs first. A board with
violations or unconnected items is not exported; --allow-unfinished exports it
anyway, marked as not for ordering.

The same board gives the same bytes: dates are replaced by a fixed one, and
manifest.json names the board and schematic the files were made from.
"""
import csv
import hashlib
import json
import os
import re
import shutil
import subprocess
import sys
import tempfile
from pathlib import Path

KCLI = os.environ.get("KCLI", "C:/Program Files/KiCad/10.0/bin/kicad-cli.exe")
KICAD_PYTHON = os.environ.get("KICAD_PYTHON", str(Path(KCLI).with_name("python.exe")))
STEP_LIMIT = 10_000_000                     # a larger 3D model stays out of the folder
TEXT = re.compile(r"\.(g\w\w|g\d|gbrjob|drl|csv|json)$")
DATES = (                                   # (pattern, fixed value of the same length)
    (rb"D:\d{4}:\d\d:\d\d:\d\d:\d\d:\d\d", b"D:2000:01:01:00:00:00"),
    (rb"\d{4}-\d\d-\d\d[T ]\d\d:\d\d:\d\d[+-]\d\d:\d\d", b"2000-01-01T00:00:00+00:00"),
    (rb"\d{4}-\d\d-\d\d[T ]\d\d:\d\d:\d\d", b"2000-01-01T00:00:00"),
)
BOM_COLUMNS = ["References", "Value", "Footprint", "Quantity", "Manufacturer", "MPN",
               "Fitted", "Note"]


def kicad(*args):
    run = subprocess.run([KCLI, *map(str, args)], capture_output=True, text=True)
    if run.returncode:
        raise RuntimeError(f"kicad-cli {' '.join(map(str, args))}\n{run.stdout}{run.stderr}")


def drc_problems(board_file):
    """What DRC still finds, as "3 unconnected items"; empty for a finished board."""
    with tempfile.TemporaryDirectory() as folder:
        report = Path(folder) / "drc.json"
        kicad("pcb", "drc", "--schematic-parity", "--format", "json", "--output", report,
              board_file)
        found = json.loads(report.read_text(encoding="utf-8"))
    kinds = (("violations", "violations"), ("unconnected_items", "unconnected items"),
             ("schematic_parity", "differences from the schematic"))
    return ", ".join(f"{len(found[key])} {name}" for key, name in kinds if found.get(key))


def sha256(path):
    """Of the file as git stores it: the sources are text with either line ending."""
    return hashlib.sha256(path.read_bytes().replace(b"\r\n", b"\n")).hexdigest()


def natural(ref):
    return [int(t) if t.isdigit() else t for t in re.split(r"(\d+)", ref)]


def write_csv(path, rows):
    with open(path, "w", newline="", encoding="utf-8-sig") as handle:
        writer = csv.DictWriter(handle, BOM_COLUMNS, lineterminator="\n")
        writer.writeheader()
        writer.writerows(rows)


def bom_rows(board, notes):
    """One line per part to buy, then what needs no buying or is made by hand."""
    groups = {}
    for fp in board.GetFootprints():
        ref = fp.GetReference()
        fields = fp.GetFieldsText()
        maker, mpn = fields.get("Manufacturer", ""), fields.get("MPN", "")
        note = notes.get("parts", {}).get(mpn, {})
        if fp.IsDNP():
            fitted, text = "no", "Do not fit."
        elif fp.IsExcludedFromBOM() or str(fp.GetFPID().GetLibNickname()) == "TestPoint":
            fitted, text = "no", "Part of the board itself: nothing to buy or solder."
        else:
            if not (maker and mpn):
                raise ValueError(f"{ref} has no manufacturer or part number")
            fitted, text = note.get("fitted", "yes"), note.get("note", "")
        footprint = str(fp.GetFPID().GetLibItemName())
        # One line per part to buy; what is not bought is listed by footprint.
        key = (fitted, maker, mpn, "" if fitted != "no" else footprint, text)
        groups.setdefault(key, []).append((ref, fp.GetValue(), footprint))
    rows = []
    for (fitted, maker, mpn, _, text), members in groups.items():
        members.sort(key=lambda m: natural(m[0]))
        values = list(dict.fromkeys(value for _, value, _ in members))
        footprints = list(dict.fromkeys(footprint for _, _, footprint in members))
        rows.append(dict(zip(BOM_COLUMNS, (
            ", ".join(m[0] for m in members), "; ".join(values), "; ".join(footprints),
            len(members),
            maker, mpn, fitted, text))))
    order = ["yes", "bought separately", "no"]
    rows.sort(key=lambda r: (order.index(r["Fitted"]), natural(r["References"])))
    for extra in notes.get("extra", []):
        rows.append(dict(zip(BOM_COLUMNS, (
            "-", extra["value"], "-", extra["quantity"], "", "", "hand-made", extra["note"]))))
    return rows


def export_into(project, board_file, out, problems):
    """Write every file into the empty folder `out`."""
    import pcbnew
    from tools import assembly_pdf, step_order

    name = board_file.stem
    schematic = board_file.with_suffix(".kicad_sch")
    notes_file = project / "fab_notes.json"
    notes = json.loads(notes_file.read_text(encoding="utf-8")) if notes_file.exists() else {}
    board = pcbnew.LoadBoard(str(board_file))

    copper = [board.GetStandardLayerName(layer) for layer in board.GetEnabledLayers().CuStack()]
    layers = copper + [f"{side}.{kind}" for kind in ("Paste", "SilkS", "Mask")
                       for side in "FB"] + ["Edge.Cuts"]
    kicad("pcb", "export", "gerbers", "--use-drill-file-origin", "--check-zones",
          "--layers", ",".join(layers), "--output", f"{out}{os.sep}", board_file)
    kicad("pcb", "export", "drill", "--drill-origin", "plot", "--excellon-separate-th",
          "--generate-map", "--map-format", "pdf", "--output", f"{out}{os.sep}", board_file)
    for side, pos in (("front", "top"), ("back", "bottom")):
        kicad("pcb", "export", "pos", "--side", side, "--format", "csv", "--units", "mm",
              "--use-drill-file-origin", "--exclude-dnp", "--output", out / f"{name}-pos-{pos}.csv",
              board_file)
    kicad("sch", "export", "pdf", "--output", out / f"{name}-schematic.pdf", schematic)
    step = out / f"{name}.step"
    kicad("pcb", "export", "step", "--drill-origin", "--no-dnp", "--force", "--output", step,
          board_file)
    step_left_out = step.stat().st_size > STEP_LIMIT
    if step_left_out:
        step.unlink()
        print(f"{step.name} left out: larger than {STEP_LIMIT // 1_000_000} MB")
    else:
        text = step.read_text(encoding="utf-8", errors="surrogateescape")
        step.write_text(step_order.canonical(text), encoding="utf-8",
                        errors="surrogateescape", newline="\n")
    write_csv(out / f"{name}-bom.csv", bom_rows(board, notes))
    assembly_pdf.draw(board, name, out / f"{name}-assembly.pdf")

    if problems:
        (out / "NOT-FOR-ORDERING.txt").write_text(
            f"Do not order from these files: DRC finds {problems}.\n", encoding="utf-8")
    for path in out.iterdir():
        data = path.read_bytes()
        for pattern, fixed in DATES:
            data = re.sub(pattern, fixed, data)
        if TEXT.search(path.name):
            data = data.replace(b"\r\n", b"\n")
        path.write_bytes(data)

    sources = [board_file, schematic] + ([notes_file] if notes else [])
    manifest = {
        "board": board_file.name,
        "board_sha256": sha256(board_file),
        "sources_sha256": {p.name: sha256(p) for p in sources},
        "kicad": pcbnew.Version(),
        "step_left_out_as_too_large": step_left_out,
        "files_sha256": {p.name: hashlib.sha256(p.read_bytes()).hexdigest()
                         for p in sorted(out.iterdir())},
    }
    if problems:
        manifest["not_for_ordering"] = problems
    (out / "manifest.json").write_text(json.dumps(manifest, indent=1) + "\n",
                                       encoding="utf-8", newline="\n")


def export_fab(project_dir: str, output_dir: str = None,
               allow_unfinished: bool = False) -> None:
    project = Path(project_dir).resolve()
    out = Path(output_dir).resolve() if output_dir else project / "fab"
    try:
        import pcbnew  # noqa: F401
    except ImportError:                     # only KiCad's own Python has it
        flags = ["--allow-unfinished"] if allow_unfinished else []
        subprocess.run([KICAD_PYTHON, __file__, str(project), str(out), *flags], check=True)
        return
    boards = sorted(project.glob("*.kicad_pcb"))
    if len(boards) != 1:
        raise ValueError(f"expected one board in {project}, found {len(boards)}")
    problems = drc_problems(boards[0])
    if problems and not allow_unfinished:
        raise RuntimeError(f"{boards[0].name} is not finished: DRC finds {problems}. "
                           "Nothing was exported; --allow-unfinished overrides.")
    out.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory() as folder:
        work = Path(folder)
        export_into(project, boards[0], work, problems)
        old = out / "manifest.json"
        if old.exists():                    # remove what an earlier export left, nothing else
            for name in json.loads(old.read_text(encoding="utf-8"))["files_sha256"]:
                (out / name).unlink(missing_ok=True)
        for path in work.iterdir():
            shutil.copyfile(path, out / path.name)


if __name__ == "__main__":
    args = [a for a in sys.argv[1:] if a != "--allow-unfinished"]
    if not 1 <= len(args) <= 2:
        sys.exit(__doc__)
    sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
    try:
        export_fab(*args, allow_unfinished="--allow-unfinished" in sys.argv)
    except RuntimeError as error:
        sys.exit(str(error))
