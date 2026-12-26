"""Checks the fabrication files of both boards: hardware/panel/fab and hardware/main/fab.

Needs pcbnew, which only KiCad's own Python has. Any other Python runs this file
again with that one, so `python -m unittest` covers it as well. Whole, it takes some
minutes; each of these is a part of about a minute or less:

    python -m unittest tools.tests.test_fab.WithKicadsPython.test_main_files

and test_main_again, test_panel_files, test_panel_again, test_panel_unfinished_refused,
test_panel_unfinished_marked.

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
MAIN = ROOT / "hardware/main"

try:
    import pcbnew
except ImportError:
    pcbnew = None

SUFFIXES = {"F_Cu": "gtl", "In1_Cu": "g1", "In2_Cu": "g2", "B_Cu": "gbl",
            "F_Paste": "gtp", "B_Paste": "gbp", "F_Silkscreen": "gto",
            "B_Silkscreen": "gbo", "F_Mask": "gts", "B_Mask": "gbs", "Edge_Cuts": "gm1"}
OTHERS = ["{}-job.gbrjob", "{}-PTH.drl", "{}-NPTH.drl", "{}-PTH-drl_map.pdf",
          "{}-NPTH-drl_map.pdf", "{}-pos-top.csv", "{}-pos-bottom.csv", "{}-bom.csv",
          "{}-schematic.pdf", "{}-assembly.pdf", "{}.step", "manifest.json"]


@unittest.skipIf(pcbnew, "already KiCad's Python")
class WithKicadsPython(unittest.TestCase):
    def run_part(self, name):
        run = subprocess.run([KICAD_PYTHON, "-m", "unittest", f"tools.tests.test_fab.{name}"],
                             cwd=ROOT, capture_output=True, text=True)
        self.assertEqual(run.returncode, 0, run.stderr)
        self.assertNotIn("skipped", run.stderr)

    def test_main_files(self):
        self.run_part("MainFab")

    def test_main_again(self):
        self.run_part("MainAgain")

    def test_panel_files(self):
        self.run_part("PanelFab")

    def test_panel_again(self):
        self.run_part("PanelAgain")

    def test_panel_unfinished_refused(self):
        self.run_part("PanelUnfinished."
                         "test_an_unfinished_board_is_not_exported_without_being_told")

    def test_panel_unfinished_marked(self):
        self.run_part("PanelUnfinished.test_an_unfinished_board_is_marked_when_exported")


class Files:
    """The committed files of one board."""

    def read(self, name):
        return (self.FAB / name).read_text(encoding="utf-8-sig")

    def drill_hits(self, name):
        """Holes and slots in an Excellon file."""
        return sum(line.startswith("X") for line in self.read(name).splitlines())

    def flashes(self, name):
        """Where a Gerber file flashes an aperture, in mm."""
        return [(int(x) / 1e6, int(y) / 1e6)
                for x, y in re.findall(r"^X(-?\d+)Y(-?\d+)D03\*", self.read(name), re.M)]


class Fab(Files):
    """What holds for both boards. The classes below name the board."""

    @classmethod
    def setUpClass(cls):
        cls.board = pcbnew.LoadBoard(str(cls.PROJECT / f"{cls.NAME}.kicad_pcb"))
        cls.parts = {fp.GetReference(): fp for fp in cls.board.GetFootprints()}
        # Copper-only footprints: force pads, mounting holes, test points.
        cls.fitted = {ref for ref, fp in cls.parts.items()
                      if not (fp.IsDNP() or fp.IsExcludedFromBOM()
                              or str(fp.GetFPID().GetLibNickname()) == "TestPoint")}
        cls.vias = [t for t in cls.board.GetTracks() if t.GetClass() == "PCB_VIA"]
        cls.gerbers = [f"{cls.NAME}-{layer}.{ext}" for layer, ext in SUFFIXES.items()]
        cls.expected = cls.gerbers + [name.format(cls.NAME) for name in OTHERS]

    def bom(self):
        return list(csv.DictReader(self.read(f"{self.NAME}-bom.csv").splitlines()))

    def test_every_file_exists_and_is_not_empty(self):
        """Every file of the list, and nothing else: old files of another export mislead."""
        manifest = json.loads(self.read("manifest.json"))
        self.assertEqual(manifest["step_left_out_as_too_large"], self.STEP_TOO_LARGE)
        expected = set(self.expected) - ({f"{self.NAME}.step"} if self.STEP_TOO_LARGE else set())
        self.assertEqual({p.name for p in self.FAB.iterdir()}, expected | {"README.md"})
        for name in expected - self.HEADER_ONLY:
            self.assertGreater((self.FAB / name).stat().st_size, 200, name)

    def test_four_copper_layers_in_order(self):
        copper = {}
        for path in self.FAB.iterdir():
            found = path.suffix != ".gbrjob" and re.search(
                rb"%TF\.FileFunction,Copper,L(\d),", path.read_bytes()[:1000])
            if found:
                copper[int(found[1])] = path.suffix
        self.assertEqual(copper, {1: ".gtl", 2: ".g1", 3: ".g2", 4: ".gbl"})
        for n, name in enumerate(self.gerbers[:4]):
            self.assertGreater(len(re.findall(r"D0[13]\*", self.read(name))), 500, name)

    def test_outline_is_the_one_the_case_is_drawn_around(self):
        points = [(int(x) / 1e6, int(y) / 1e6) for x, y in
                  re.findall(r"^X(-?\d+)Y(-?\d+).*D0[12]\*", self.read(f"{self.NAME}-Edge_Cuts.gm1"), re.M)]
        xs, ys = zip(*points)
        outline = json.loads((self.PROJECT / "mechanical.json").read_text())["outline"]
        self.assertEqual([max(xs) - min(xs), max(ys) - min(ys)], outline)
        self.assertEqual(outline, self.OUTLINE)

    def test_every_hole_and_via_is_drilled(self):
        pads = [p for fp in self.parts.values() for p in fp.Pads() if p.HasHole()]
        unplated = sum(p.GetAttribute() == pcbnew.PAD_ATTRIB_NPTH for p in pads)
        self.assertEqual(self.drill_hits(f"{self.NAME}-PTH.drl"), len(pads) - unplated + len(self.vias))
        self.assertEqual(self.drill_hits(f"{self.NAME}-NPTH.drl"), unplated)

    def test_vias_are_tented(self):
        """Except those inside a soldering pad, as under the chip's centre."""
        origin = self.board.GetDesignSettings().GetAuxOrigin()
        pads = [p for fp in self.parts.values() for p in fp.Pads()]
        vias = {(round(pcbnew.ToMM(v.GetPosition().x - origin.x), 3),
                 round(pcbnew.ToMM(origin.y - v.GetPosition().y), 3)) for v in self.vias
                if not any(p.HitTest(v.GetPosition()) for p in pads)}
        self.assertGreater(len(vias), self.MANY_VIAS)
        for name in (f"{self.NAME}-F_Mask.gts", f"{self.NAME}-B_Mask.gbs"):
            opened = {(round(x, 3), round(y, 3)) for x, y in self.flashes(name)}
            self.assertGreater(len(opened), 20)
            self.assertFalse(vias & opened, name)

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

    def test_position_files_have_every_fitted_part(self):
        for side, flipped in (("top", False), ("bottom", True)):
            placed = {row["Ref"] for row in
                      csv.DictReader(self.read(f"{self.NAME}-pos-{side}.csv").splitlines())}
            self.assertEqual(placed, {r for r in self.fitted
                                      if self.parts[r].IsFlipped() == flipped}, side)

    def test_assembly_drawing_shows_every_reference_on_its_side(self):
        pdf = (self.FAB / f"{self.NAME}-assembly.pdf").read_bytes()
        pages = re.findall(rb"stream\n(.*?)endstream", pdf, re.S)
        for flipped, title in ((False, b"(FRONT"), (True, b"(BACK")):
            text = {m.decode() for page in pages if title in page
                    for m in re.findall(rb"\(([A-Z]+\d+)\) Tj", page)}
            expected = {r for r, fp in self.parts.items() if fp.IsFlipped() == flipped}
            self.assertEqual(expected - text, set(), title)
            self.assertFalse(text - expected, title)

    def test_manifest_matches_the_board(self):
        manifest = json.loads(self.read("manifest.json"))
        board = (self.PROJECT / f"{self.NAME}.kicad_pcb").read_bytes().replace(b"\r\n", b"\n")
        self.assertEqual(manifest["board_sha256"], hashlib.sha256(board).hexdigest())
        self.assertNotIn("not_for_ordering", manifest)

    def test_no_private_paths(self):
        home = Path.home().name.lower().encode()
        for path in self.FAB.iterdir():
            self.assertNotIn(home, path.read_bytes().lower(), path.name)


class Again(Files):
    def test_a_second_export_gives_the_same_files(self):
        from tools.export_fab import export_fab
        with tempfile.TemporaryDirectory() as folder:
            export_fab(str(self.PROJECT), folder)
            fresh = {p.name: p.read_bytes() for p in Path(folder).iterdir()}
        committed = {p.name: p.read_bytes() for p in self.FAB.iterdir() if p.name != "README.md"}
        self.assertEqual(sorted(fresh), sorted(committed))
        self.assertEqual([n for n in fresh if fresh[n] != committed[n]], [])


@unittest.skipUnless(pcbnew, "needs KiCad's Python")
class PanelFab(Fab, unittest.TestCase):
    NAME, PROJECT, FAB = "panel", PANEL, PANEL / "fab"
    OUTLINE, MANY_VIAS = [172.0, 200.0], 1100
    STEP_TOO_LARGE, HEADER_ONLY = False, set()

    def test_led_marks_agree_with_the_notes(self):
        """The corner cut in the board's print, the pin there and what every text says.

        SK6812MINI (LED1) has its own mark at DIN. WS2812B-2020 (LED18) has no marked
        corner: Worldsemi's drawing shows a stripe under the DO and GND pins.
        """
        notes = {line["MPN"]: line["Note"] for line in self.bom()}
        texts = [(self.FAB / "README.md").read_text(encoding="utf-8"),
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
        self.assertNotIn(b"corner mark", (self.FAB / "panel-assembly.pdf").read_bytes())

    def test_bom_lists_the_screen_and_the_pad_sheet(self):
        lines = self.bom()
        self.assertEqual([l["References"] for l in lines if l["Fitted"] == "bought separately"],
                         ["J2"])
        self.assertTrue(any(l["Fitted"] == "hand-made" and "Velostat" in l["Value"]
                            for l in lines))

    def test_the_stand_in_pad_wires_cannot_short_the_combs(self):
        """The joining wires must be clear of the other comb, the sheet and the pad's feet."""
        text = (self.FAB / "README.md").read_text(encoding="utf-8")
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


@unittest.skipUnless(pcbnew, "needs KiCad's Python")
class PanelAgain(Again, unittest.TestCase):
    NAME, PROJECT, FAB = "panel", PANEL, PANEL / "fab"


@unittest.skipUnless(pcbnew, "needs KiCad's Python")
class PanelUnfinished(Files, unittest.TestCase):
    """The refusal is the tool's, the same for any board: tried on this one."""
    NAME, PROJECT, FAB = "panel", PANEL, PANEL / "fab"

    def setUp(self):
        """A copy of the board with three tracks missing."""
        folder = tempfile.TemporaryDirectory()
        self.addCleanup(folder.cleanup)
        self.project = Path(folder.name) / "hardware/panel"
        shutil.copytree(ROOT / "hardware/lib", Path(folder.name) / "hardware/lib")
        shutil.copytree(PANEL, self.project, ignore=shutil.ignore_patterns("fab", "renders"))
        board = self.project / "panel.kicad_pcb"
        text = board.read_text(encoding="utf-8")
        cut, count = re.subn(r"\n\t\(segment\n.*?\n\t\)", "", text, count=3, flags=re.S)
        self.assertEqual(count, 3)
        board.write_text(cut, encoding="utf-8", newline="\n")
        self.out = Path(folder.name) / "out"

    def test_an_unfinished_board_is_not_exported_without_being_told(self):
        from tools.export_fab import export_fab
        with self.assertRaisesRegex(RuntimeError, "unconnected items"):
            export_fab(str(self.project), str(self.out))
        self.assertFalse(self.out.exists())

    def test_an_unfinished_board_is_marked_when_exported(self):
        from tools.export_fab import export_fab
        export_fab(str(self.project), str(self.out), allow_unfinished=True)
        manifest = json.loads((self.out / "manifest.json").read_text())
        self.assertIn("unconnected", manifest["not_for_ordering"])
        self.assertIn("Do not order", (self.out / "NOT-FOR-ORDERING.txt").read_text())
        self.assertNotIn("not_for_ordering", json.loads(self.read("manifest.json")))


@unittest.skipUnless(pcbnew, "needs KiCad's Python")
class MainFab(Fab, unittest.TestCase):
    NAME, PROJECT, FAB = "main", MAIN, MAIN / "fab"
    OUTLINE, MANY_VIAS = [172.0, 75.0], 900
    STEP_TOO_LARGE = True
    HEADER_ONLY = {"main-pos-bottom.csv"}           # every part is on the top

    TEXTS = ("hardware/main/README.md", "hardware/main/fab/README.md",
             "docs/bring-up-main-board.md")

    def side(self, ref):
        """Where pad 1 lies from the middle of the part, the rear edge being y = 0."""
        fp = self.parts[ref]
        pads = [p.GetPosition() for p in fp.Pads() if p.GetNumber() != ""]
        first = next(p for p in fp.Pads() if p.GetNumber() == "1").GetPosition()
        dx = first.x - (min(p.x for p in pads) + max(p.x for p in pads)) / 2
        dy = first.y - (min(p.y for p in pads) + max(p.y for p in pads)) / 2
        words = [["rear", "front"][dy > 0]] * (abs(dy) > 1000)
        return " ".join(words + [["left", "right"][dx > 0]] * (abs(dx) > 1000))

    def printed(self):
        """The dots beside pin 1 and the K and + of the board's print, with their places."""
        found = {"dot": [], "K": [], "+": []}
        for item in self.board.GetDrawings():
            if item.GetLayer() == pcbnew.F_SilkS:
                if item.GetClass() == "PCB_SHAPE":
                    self.assertEqual(item.GetShape(), pcbnew.SHAPE_T_CIRCLE)
                    found["dot"].append(item.GetPosition())
                elif item.GetClass() == "PCB_TEXT" and item.GetText() in found:
                    found[item.GetText()].append(item.GetPosition())
        return found

    def owners(self, places, refs):
        """The part of each mark. The mark must be nearer to its pad 1 than to its other pads."""
        def gap(place, pad):
            return (pad.GetPosition().x - place.x) ** 2 + (pad.GetPosition().y - place.y) ** 2
        owned = []
        for place in places:
            distance, ref, number = min((gap(place, p), ref, p.GetNumber())
                                        for ref in refs for p in self.parts[ref].Pads())
            self.assertEqual(number, "1", ref)
            self.assertLess(distance ** 0.5, pcbnew.FromMM(3), ref)
            owned.append(ref)
        return sorted(owned)

    def test_marks_agree_with_the_notes(self):
        """The mark printed on the board, the pin there, and what the texts say of each part."""
        chips = [r for r in self.fitted if re.match(r"U\d", r)] + ["J1", "J200"]
        diodes = [r for r in self.fitted if r[0] == "D" and len(self.parts[r].Pads()) == 2]
        cans = [r for r in self.fitted
                if str(self.parts[r].GetFPID().GetLibItemName()).startswith("CP_")]
        marks = self.printed()
        self.assertEqual(self.owners(marks["dot"], chips), sorted(chips))
        self.assertEqual(self.owners(marks["K"], diodes), sorted(diodes))
        self.assertEqual(self.owners(marks["+"], cans), sorted(cans))
        self.assertEqual((len(chips), len(diodes), len(cans)), (31, 4, 2))
        for ref in diodes:                          # pad 1 is the cathode in the schematic too
            pins = {p.GetNumber(): p.GetPinFunction()[0] for p in self.parts[ref].Pads()}
            self.assertEqual(pins, {"1": "K", "2": "A"}, ref)

        notes = {ref: line["Note"] for line in self.bom()
                 for ref in line["References"].split(", ")}
        for ref in chips + diodes + cans:
            self.assertIn(f"{ref} {self.side(ref)}", notes[ref], ref)
        for ref in diodes:
            self.assertIn("The band is the cathode. To the printed K", notes[ref])
        for ref in cans:
            self.assertIn("minus side. It goes away from the printed +", notes[ref])
        said = [("the parts list", note) for note in set(notes.values())]
        said += [(name, (ROOT / name).read_text(encoding="utf-8")) for name in self.TEXTS]
        for name, text in said:
            for ref, side in re.findall(r"\b([UDCJ]\d+) ((?:rear|front)(?: left| right)?|left|right)\b",
                                        " ".join(text.split())):
                if ref in chips + diodes + cans:
                    self.assertEqual(side, self.side(ref), f"{ref} in {name}")

    def test_every_part_that_can_be_turned_has_a_note(self):
        """All but the two-ended parts without a direction: R, ceramic C and ferrites."""
        for line in self.bom():
            refs = line["References"].split(", ")
            if line["Fitted"] == "yes" and not re.match(r"(R|FB)\d", refs[0]) \
                    and "C_0" not in line["Footprint"]:
                self.assertTrue(line["Note"], line["References"])

    def test_open_points_are_the_same_in_every_text(self):
        """Parts whose pin 1 mark no drawing shows, and the slot of J200, which faces the odd pins."""
        notes = {ref: line["Note"] for line in self.bom() for ref in line["References"].split(", ")}
        unmarked = {ref for ref, note in notes.items() if "not confirmed" in note}
        self.assertEqual(unmarked, {"U102", "U103", "U403"})
        readme = " ".join((self.FAB / "README.md").read_text(encoding="utf-8").split())
        said = re.search(r"\*\*Not confirmed from a drawing:\*\*.*?\. ", readme)[0]
        self.assertEqual(set(re.findall(r"U\d+", said)), unmarked)
        guide = " ".join((ROOT / "docs/bring-up-main-board.md").read_text(encoding="utf-8").replace("*", "").split())
        for text in (notes["J200"], readme, guide):
            self.assertRegex(text, r"faces the left edge")
        odd = {p.GetPosition().x for p in self.parts["J200"].Pads() if int(p.GetNumber()) % 2}
        even = {p.GetPosition().x for p in self.parts["J200"].Pads() if not int(p.GetNumber()) % 2}
        self.assertLess(max(odd), min(even))

    def test_corner_of_pin_1_seen_by_the_print(self):
        """Read by eye from the makers' drawings: XU316 datasheet, chapter 16; TI D0008A; TI DBV0006A with SBOS323A, page 2."""
        notes = {ref: line["Note"] for line in self.bom() for ref in line["References"].split(", ")}
        corners = {ref: said[1] for ref, note in notes.items()
                   if (said := re.search(r"(?:the print upright|the bevel to the left), pin 1 is (?:its )?(\w+ \w+)", note))}
        expected = {"U1": "upper left", "U100": "upper left", "U406": "upper left",
                    "U101": "lower left", "U304": "lower left", "U407": "lower left"}
        self.assertEqual({ref: corners.get(ref) for ref in expected}, expected)
        readme = " ".join((self.FAB / "README.md").read_text(encoding="utf-8").split())
        self.assertIn("U101, U304 and U407: with the print upright, pin 1 is lower left", readme)

    def test_order_settings_are_those_of_the_board(self):
        text = (self.FAB / "README.md").read_text(encoding="utf-8")
        tracks = [t for t in self.board.GetTracks() if t.GetClass() != "PCB_VIA"]
        thinnest = pcbnew.ToMM(min(t.GetWidth() for t in tracks))
        self.assertIn(f"| Smallest track / gap | **{thinnest:.2f} mm / 0.12 mm** |", text)
        rules = json.loads(self.read("main-job.gbrjob"))["DesignRules"][0]
        self.assertEqual((rules["TrackToTrack"], rules["MinLineWidth"]), (0.12, 0.12))
        drills = Counter(pcbnew.ToMM(v.GetDrillValue()) for v in self.vias)
        self.assertEqual(set(drills), {0.2, 0.3})
        self.assertIn(f"**0.2 mm** ({drills[0.2]} vias, 0.45 mm across)", text)
        stack = (MAIN / "main.kicad_pcb").read_text(encoding="utf-8")
        sheets = re.findall(r'"dielectric \d"\s*\(type "\w+"\)(?:\s*\(color "\w+"\))?\s*\(thickness ([\d.]+)\)', stack)
        self.assertEqual(sheets, ["0.21", "1.065", "0.21"])
        self.assertEqual(re.findall(r"er 4\.\d \| \| ([\d.]+) mm \|", text), sheets)
        self.assertEqual({fp.IsFlipped() for fp in self.parts.values()}, {False})
        pair = {pcbnew.ToMM(t.GetWidth()) for t in tracks if t.GetNetname() in ("USB_DP", "USB_DM")
                and pcbnew.ToMM(t.GetLength()) > 5}
        self.assertEqual(pair, {0.25})

    def test_notes_belong_to_a_part_of_the_board(self):
        notes = json.loads((MAIN / "fab_notes.json").read_text(encoding="utf-8"))["parts"]
        self.assertEqual(set(notes) - {line["MPN"] for line in self.bom()}, set())
        for mpn, note in notes.items():
            text = re.sub(r"Print (starts with )?\w+( or is \w+)?", "", note["note"])
            for ref in re.findall(r"\b[UDCJQ]\d+\b", text):
                self.assertIn(ref, self.fitted, mpn)


@unittest.skipUnless(pcbnew, "needs KiCad's Python")
class MainAgain(Again, unittest.TestCase):
    NAME, PROJECT, FAB = "main", MAIN, MAIN / "fab"
