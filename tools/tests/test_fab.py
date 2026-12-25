"""Checks the panel board's fabrication files in hardware/panel/fab.

Needs pcbnew, which only KiCad's own Python has. Any other Python runs this file
again with that one, so `python -m unittest` covers it as well.

The files are exported once more into a temporary folder. The committed ones must
be byte for byte the same, so they belong to the committed board and schematic.
"""
import csv
import hashlib
import json
import os
import re
import shutil
import subprocess
import tempfile
import unittest
from collections import Counter
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
KCLI = os.environ.get("KCLI", "C:/Program Files/KiCad/10.0/bin/kicad-cli.exe")
KICAD_PYTHON = os.environ.get("KICAD_PYTHON", str(Path(KCLI).with_name("python.exe")))
PANEL = ROOT / "hardware/panel"
FAB = PANEL / "fab"

try:
    import pcbnew
except ImportError:
    pcbnew = None

SUFFIXES = {"F_Cu": "gtl", "In1_Cu": "g1", "In2_Cu": "g2", "B_Cu": "gbl",
            "F_Paste": "gtp", "B_Paste": "gbp", "F_Silkscreen": "gto",
            "B_Silkscreen": "gbo", "F_Mask": "gts", "B_Mask": "gbs", "Edge_Cuts": "gm1"}
GERBERS = [f"panel-{layer}.{ext}" for layer, ext in SUFFIXES.items()]
EXPECTED = GERBERS + [
    "panel-job.gbrjob", "panel-PTH.drl", "panel-NPTH.drl", "panel-PTH-drl_map.pdf",
    "panel-NPTH-drl_map.pdf", "panel-pos-top.csv", "panel-pos-bottom.csv", "panel-bom.csv",
    "panel-schematic.pdf", "panel-assembly.pdf", "panel.step", "manifest.json"]


@unittest.skipIf(pcbnew, "already KiCad's Python")
class WithKicadsPython(unittest.TestCase):
    def test_fab(self):
        run = subprocess.run([KICAD_PYTHON, "-m", "unittest", "tools.tests.test_fab"],
                             cwd=ROOT, capture_output=True, text=True)
        self.assertEqual(run.returncode, 0, run.stderr)


def read(name):
    return (FAB / name).read_text(encoding="utf-8-sig")


def drill_hits(name):
    """Holes and slots in an Excellon file."""
    return sum(line.startswith("X") for line in read(name).splitlines())


def flashes(name):
    """Where a Gerber file flashes an aperture, in mm."""
    return [(int(x) / 1e6, int(y) / 1e6)
            for x, y in re.findall(r"^X(-?\d+)Y(-?\d+)D03\*", read(name), re.M)]


@unittest.skipUnless(pcbnew, "needs KiCad's Python")
class Fab(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.board = pcbnew.LoadBoard(str(PANEL / "panel.kicad_pcb"))
        cls.parts = {fp.GetReference(): fp for fp in cls.board.GetFootprints()}
        # Copper-only footprints: force pads, mounting holes, test points.
        cls.fitted = {ref for ref, fp in cls.parts.items()
                      if not (fp.IsDNP() or fp.IsExcludedFromBOM()
                              or str(fp.GetFPID().GetLibNickname()) == "TestPoint")}
        cls.vias = [t for t in cls.board.GetTracks() if t.GetClass() == "PCB_VIA"]

    def bom(self):
        return list(csv.DictReader(read("panel-bom.csv").splitlines()))

    def test_every_file_exists_and_is_not_empty(self):
        for name in EXPECTED:
            self.assertTrue((FAB / name).is_file(), name)
            self.assertGreater((FAB / name).stat().st_size, 200, name)

    def test_four_copper_layers_in_order(self):
        copper = {}
        for path in FAB.iterdir():
            found = path.suffix != ".gbrjob" and re.search(
                rb"%TF\.FileFunction,Copper,L(\d),", path.read_bytes()[:1000])
            if found:
                copper[int(found[1])] = path.suffix
        self.assertEqual(copper, {1: ".gtl", 2: ".g1", 3: ".g2", 4: ".gbl"})
        for n, name in enumerate(GERBERS[:4]):
            self.assertGreater(len(re.findall(r"D0[13]\*", read(name))), 500, name)

    def test_outline_is_the_one_the_case_is_drawn_around(self):
        points = [(int(x) / 1e6, int(y) / 1e6) for x, y in
                  re.findall(r"^X(-?\d+)Y(-?\d+).*D0[12]\*", read("panel-Edge_Cuts.gm1"), re.M)]
        xs, ys = zip(*points)
        outline = json.loads((PANEL / "mechanical.json").read_text())["outline"]
        self.assertEqual([max(xs) - min(xs), max(ys) - min(ys)], outline)
        self.assertEqual(outline[0], 172.0)

    def test_every_hole_and_via_is_drilled(self):
        pads = [p for fp in self.parts.values() for p in fp.Pads() if p.HasHole()]
        unplated = sum(p.GetAttribute() == pcbnew.PAD_ATTRIB_NPTH for p in pads)
        self.assertEqual(drill_hits("panel-PTH.drl"), len(pads) - unplated + len(self.vias))
        self.assertEqual(drill_hits("panel-NPTH.drl"), unplated)

    def test_vias_are_tented(self):
        """Except those inside a soldering pad, as under the chip's centre."""
        origin = self.board.GetDesignSettings().GetAuxOrigin()
        pads = [p for fp in self.parts.values() for p in fp.Pads()]
        vias = {(round(pcbnew.ToMM(v.GetPosition().x - origin.x), 3),
                 round(pcbnew.ToMM(origin.y - v.GetPosition().y), 3)) for v in self.vias
                if not any(p.HitTest(v.GetPosition()) for p in pads)}
        self.assertGreater(len(vias), 1100)
        for name in ("panel-F_Mask.gts", "panel-B_Mask.gbs"):
            opened = {(round(x, 3), round(y, 3)) for x, y in flashes(name)}
            self.assertGreater(len(opened), 20)
            self.assertFalse(vias & opened, name)

    def test_led_marks_agree_with_the_notes(self):
        """The corner cut in the board's print, the pin there and what every text says.

        SK6812MINI (LED1) has its own mark at DIN. WS2812B-2020 (LED18) has no marked
        corner: Worldsemi's drawing shows a stripe under the DO and GND pins.
        """
        notes = {line["MPN"]: line["Note"] for line in self.bom()}
        texts = [(FAB / "README.md").read_text(encoding="utf-8"),
                 (PANEL / "README.md").read_text(encoding="utf-8")]
        expected = {"LED1": ("SK6812mini-012", ("3", "DIN")),
                    "LED18": ("WS2812B-2020", ("1", "DOUT"))}
        for ref, (mpn, at_mark) in expected.items():
            fp = self.parts[ref]
            pads = {p.GetNumber(): p for p in fp.Pads()}
            cuts = [g for g in fp.GraphicalItems() if g.GetClass() == "PCB_SHAPE"
                    and g.GetLayer() in (pcbnew.F_SilkS, pcbnew.F_Fab)
                    and g.GetShape() == pcbnew.SHAPE_T_SEGMENT
                    and g.GetStart().x != g.GetEnd().x and g.GetStart().y != g.GetEnd().y]
            self.assertTrue(cuts, ref)
            for cut in cuts:
                x = (cut.GetStart().x + cut.GetEnd().x) / 2
                y = (cut.GetStart().y + cut.GetEnd().y) / 2
                near = min(pads.values(), key=lambda p: (p.GetPosition().x - x) ** 2
                           + (p.GetPosition().y - y) ** 2)
                self.assertEqual((near.GetNumber(), near.GetPinFunction().split("_")[0]),
                                 at_mark, ref)
            said = "cut corner is at pad %s (%s)" % at_mark
            self.assertIn(said, notes[mpn], mpn)
            for text in texts:
                self.assertIn(said, " ".join(text.split()), mpn)
        # The pins the stripe lies under are the two on the side of the cut corner.
        pads = list(self.parts["LED18"].Pads())
        left = min(p.GetPosition().x for p in pads)
        self.assertEqual({p.GetPinFunction().split("_")[0] for p in pads
                          if p.GetPosition().x == left}, {"DOUT", "VSS"})
        self.assertIn("stripe", notes["WS2812B-2020"])
        self.assertNotIn(b"corner mark", (FAB / "panel-assembly.pdf").read_bytes())

    def test_bom_covers_every_fitted_part_once(self):
        counts = Counter()
        for line in self.bom():
            if line["Fitted"] in ("yes", "bought separately"):
                refs = line["References"].split(", ")
                counts.update(refs)
                self.assertEqual(int(line["Quantity"]), len(refs), line)
        self.assertEqual(counts, Counter(self.fitted))

    def test_every_bought_line_names_its_part(self):
        lines = [l for l in self.bom() if l["Fitted"] in ("yes", "bought separately")]
        for line in lines:
            self.assertTrue(line["Manufacturer"] and line["MPN"], line)
        keys = [(l["Manufacturer"], l["MPN"]) for l in lines]
        self.assertEqual(len(keys), len(set(keys)), "identical parts are on one line")

    def test_bom_lists_the_screen_and_the_pad_sheet(self):
        lines = self.bom()
        self.assertEqual([l["References"] for l in lines if l["Fitted"] == "bought separately"],
                         ["J2"])
        self.assertTrue(any(l["Fitted"] == "hand-made" and "Velostat" in l["Value"]
                            for l in lines))

    def test_position_files_have_every_fitted_part(self):
        for side, flipped in (("top", False), ("bottom", True)):
            placed = {row["Ref"] for row in
                      csv.DictReader(read(f"panel-pos-{side}.csv").splitlines())}
            self.assertEqual(placed, {r for r in self.fitted
                                      if self.parts[r].IsFlipped() == flipped}, side)

    def test_assembly_drawing_shows_every_reference_on_its_side(self):
        pdf = (FAB / "panel-assembly.pdf").read_bytes()
        pages = re.findall(rb"stream\n(.*?)endstream", pdf, re.S)
        for flipped, title in ((False, b"(FRONT"), (True, b"(BACK")):
            text = {m.decode() for page in pages if title in page
                    for m in re.findall(rb"\(([A-Z]+\d+)\) Tj", page)}
            expected = {r for r, fp in self.parts.items() if fp.IsFlipped() == flipped}
            self.assertEqual(expected - text, set(), title)
            self.assertFalse(text - expected, title)

    def test_manifest_matches_the_board(self):
        manifest = json.loads(read("manifest.json"))
        board = (PANEL / "panel.kicad_pcb").read_bytes().replace(b"\r\n", b"\n")
        self.assertEqual(manifest["board_sha256"], hashlib.sha256(board).hexdigest())

    def test_a_second_export_gives_the_same_files(self):
        from tools.export_fab import export_fab
        with tempfile.TemporaryDirectory() as folder:
            export_fab(str(PANEL), folder)
            fresh = {p.name: p.read_bytes() for p in Path(folder).iterdir()}
        committed = {p.name: p.read_bytes() for p in FAB.iterdir() if p.name != "README.md"}
        self.assertEqual(sorted(fresh), sorted(committed))
        self.assertEqual([n for n in fresh if fresh[n] != committed[n]], [])

    def test_the_stand_in_pad_wires_cannot_short_the_combs(self):
        """The joining wires must be clear of the other comb, the sheet and the pad's feet."""
        text = (FAB / "README.md").read_text(encoding="utf-8")
        scad = (ROOT / "case/common.scad").read_text(encoding="utf-8")
        foot_r, leg_w = (float(re.search(r"\b%s *= *([\d.]+)" % name, scad).group(1))
                         for name in ("foot_r", "leg_w"))
        short, long = map(float, re.search(
            r"lines \*\*(\d+) mm\*\* and \*\*(\d+) mm\*\*", text).groups())
        length = float(re.search(r"\*\*(\d+) mm\*\* long", text).group(1))
        wire = float(re.search(r"\*\*(\d+) to \d+ mm\*\* from the centre", text).group(1))
        sheet = float(re.search(r"(\d+) x \d+ mm Velostat", text).group(1))
        self.assertEqual(length, short + long)
        for edge in (short, sheet / 2, foot_r + leg_w / 2):
            self.assertGreater(wire, edge)
        self.assertLess(wire, long)

    def test_an_unfinished_board_is_not_exported_without_being_told(self):
        from tools.export_fab import export_fab
        with tempfile.TemporaryDirectory() as folder:
            project = Path(folder) / "hardware/panel"
            shutil.copytree(ROOT / "hardware/lib", Path(folder) / "hardware/lib")
            shutil.copytree(PANEL, project, ignore=shutil.ignore_patterns("fab", "renders"))
            board = project / "panel.kicad_pcb"
            text = board.read_text(encoding="utf-8")
            cut, count = re.subn(r"\n\t\(segment\n.*?\n\t\)", "", text, count=3, flags=re.S)
            self.assertEqual(count, 3)
            board.write_text(cut, encoding="utf-8", newline="\n")
            out = Path(folder) / "out"
            with self.assertRaisesRegex(RuntimeError, "unconnected items"):
                export_fab(str(project), str(out))
            self.assertFalse(out.exists())
            export_fab(str(project), str(out), allow_unfinished=True)
            manifest = json.loads((out / "manifest.json").read_text())
            self.assertIn("unconnected", manifest["not_for_ordering"])
            self.assertIn("Do not order", (out / "NOT-FOR-ORDERING.txt").read_text())
        self.assertNotIn("not_for_ordering", json.loads(read("manifest.json")))

    def test_no_private_paths(self):
        home = Path.home().name.lower().encode()
        for path in FAB.iterdir():
            self.assertNotIn(home, path.read_bytes().lower(), path.name)
