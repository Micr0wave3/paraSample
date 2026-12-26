"""Checks the READMEs and docs/*.md: their links and anchors, and the counts in docs/build-guide.md.

The counts are compared with case/params.scad (written from both boards) and with the
panel board's parts list.
"""
import csv
import json
import re
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
GUIDE = ROOT / "docs/build-guide.md"
# Written on the branch of the panel firmware; drop this once it is merged.
NOT_YET = {ROOT / "firmware/panel/README.md"}
LINK = re.compile(r"\]\(\s*<?([^)>\s]+)>?\s*\)")


def documents():
    skip = {".git", ".worktrees", ".superpowers", "build"}
    readmes = [p for p in ROOT.rglob("README.md") if not skip & set(p.relative_to(ROOT).parts)]
    return sorted(set(readmes) | set((ROOT / "docs").glob("*.md")))


def prose(path):
    """The text without its code blocks."""
    return re.sub(r"^(```|~~~).*?^\1", "", path.read_text(encoding="utf-8"), flags=re.M | re.S)


def targets(path):
    """(file, anchor) of every link that stays in the repository."""
    for link in LINK.findall(prose(path)):
        name, _, anchor = link.partition("#")
        if not re.match(r"[a-z]+:", name):
            yield (path.parent / name).resolve() if name else path, anchor


def anchors(path):
    """The anchors GitHub gives the headings of a page."""
    found = []
    for heading in re.findall(r"^#+ +(.*?) *$", prose(path), re.M):
        slug = re.sub(r"[^\w\- ]", "", re.sub(r"\]\([^)]*\)", "", heading).lower()).replace(" ", "-")
        found.append(f"{slug}-{found.count(slug)}" if slug in found else slug)
    return set(found)


def scad(name):
    text = (ROOT / "case/params.scad").read_text(encoding="utf-8")
    return json.loads(re.search(rf"^{name} = (.*);$", text, re.M)[1])


class Links(unittest.TestCase):
    def test_links_lead_to_files(self):
        broken = [f"{doc.relative_to(ROOT)} -> {target}" for doc in documents()
                  for target, _ in targets(doc) if not target.exists() and target not in NOT_YET]
        self.assertEqual(broken, [])

    def test_anchors_lead_to_headings(self):
        broken = [f"{doc.relative_to(ROOT)} -> {target.name}#{anchor}" for doc in documents()
                  for target, anchor in targets(doc)
                  if anchor and target.suffix == ".md" and target.exists() and anchor not in anchors(target)]
        self.assertEqual(broken, [])

    def test_guide_is_linked_from_the_readme(self):
        self.assertIn(GUIDE, {target for target, _ in targets(ROOT / "README.md")})


class Counts(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.text = GUIDE.read_text(encoding="utf-8")

    def count(self, item):
        """The number in the second column of the table row that begins with `item`."""
        row = re.search(rf"^ *\| {re.escape(item)}[^|]*\| (\d+) \|", self.text, re.M)
        self.assertIsNotNone(row, f"no table row for {item}")
        return int(row[1])

    def holes(self):
        """Short and long case screws, main board screws, screen screws."""
        width, height = scad("panel_size")
        near = [h for h in scad("panel_holes") if min(h[0], h[1], width - h[0], height - h[1]) < 4]
        long = len(scad("panel_holes")) - len(near)
        main = len([h for h in scad("main_holes") if h[2] < 5])
        return near, long, main, 4

    def test_screws_in_the_steps(self):
        """Every "three M3 x 8" in the prose of the steps, not only the shopping table."""
        near, long, main, screen = self.holes()
        sizes = {"30": long, "8": len(near), "6": main, "5.7": len(scad("panel_holes")), "4": main}
        words = "one two three four five six seven eight nine ten".split()
        for start, end, expected in (("### Stage D", "## 6.", {"8": screen}),
                                     ("### Assembly", "### Taking it apart", sizes),
                                     ("### Taking it apart", "## 8.", {s: sizes[s] for s in ("30", "8", "6")})):
            part = self.text[self.text.index(start):self.text.index(end)]
            said = re.findall(r"(\w+)\s+M3\s+x\s+([\d.]+)", part)
            self.assertEqual({size for _, size in said}, set(expected), start)
            for word, size in said:
                number = words.index(word.lower()) + 1 if word.lower() in words else word
                self.assertEqual(str(number), str(expected[size]), f"{start}: {word} M3 x {size}")

    def test_screws_and_inserts(self):
        near, long, main, screen = self.holes()
        self.assertEqual(self.count("M3 x 30 button head screw"), long)
        self.assertEqual(self.count("M3 x 8 button head screw"), len(near) + screen)
        self.assertEqual(self.count("M3 x 6 button head screw"), main)
        self.assertEqual(self.count("Heat-set insert M3 x 5.7"), len(scad("panel_holes")))
        self.assertEqual(self.count("Heat-set insert M3 x 4"), main)
        for item in ("Flat washer", "Nylon spacer", "Thin nut M3"):
            self.assertEqual(self.count(item), screen)

    def test_printed_parts(self):
        buttons = len(scad("buttons"))
        for part, copies in (("top", 1), ("base", 1), ("rear", 1), ("pad", len(scad("pads"))),
                             ("pad_sub", 1), ("cap", buttons), ("lightguide", buttons),
                             ("knob_pot", len(scad("pots"))), ("knob_encoder", 1)):
            self.assertEqual(self.count(f"`{part}.stl`"), copies, part)
        self.assertEqual({p.name for p in (ROOT / "case/stl").glob("*.stl")},
                         set(re.findall(r"^\| `(\w+\.stl)`", self.text, re.M)))

    def test_velostat_and_board_parts(self):
        self.assertEqual(self.count("Velostat piece 25 x 25 mm"), len(scad("pads")))
        self.assertEqual(self.count("Velostat piece 20 x 20 mm"), 1)
        with open(ROOT / "hardware/panel/fab/panel-bom.csv", encoding="utf-8-sig", newline="") as f:
            quantity = {row["MPN"]: int(row["Quantity"]) for row in csv.DictReader(f) if row["MPN"]}
        for part, mpn in (("SK6812MINI", "SK6812mini-012"), ("WS2812B-2020", "WS2812B-2020")):
            self.assertEqual(self.count(part), quantity[mpn])


if __name__ == "__main__":
    unittest.main()
