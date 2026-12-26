"""Checks docs/bring-up-main-board.md against the main board.

Every part is soldered in one stage, every test point has its net and its voltage, the
resistances are those of the netlist, and every part the guide names exists.

Needs pcbnew, which only KiCad's own Python has. Any other Python runs this file again
with that one.
"""
import os
import re
import subprocess
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
KCLI = os.environ.get("KCLI", "C:/Program Files/KiCad/10.0/bin/kicad-cli.exe")
KICAD_PYTHON = os.environ.get("KICAD_PYTHON", str(Path(KCLI).with_name("python.exe")))
GUIDE = ROOT / "docs/bring-up-main-board.md"
UNIT = {"": 1, "R": 1, "k": 1e3, "M": 1e6}

try:
    import numpy as np
    import pcbnew
except ImportError:
    pcbnew = None


@unittest.skipIf(pcbnew, "already KiCad's Python")
class WithKicadsPython(unittest.TestCase):
    def test_guide(self):
        run = subprocess.run([KICAD_PYTHON, "-m", "unittest", "tools.tests.test_bring_up"],
                             cwd=ROOT, capture_output=True, text=True)
        self.assertEqual(run.returncode, 0, run.stderr)


def ohms(text):
    number, unit = re.match(r"([\d.]+) ?([kMR]?)", text).groups()
    return float(number) * UNIT[unit]


@unittest.skipUnless(pcbnew, "needs KiCad's Python")
class Guide(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.text = GUIDE.read_text(encoding="utf-8")
        board = pcbnew.LoadBoard(str(ROOT / "hardware/main/main.kicad_pcb"))
        cls.parts = {fp.GetReference(): fp for fp in board.GetFootprints()}
        cls.nets = {ref: {p.GetNumber(): p.GetNetname() for p in fp.Pads()}
                    for ref, fp in cls.parts.items()}
        cls.fitted = {ref for ref, fp in cls.parts.items() if not fp.IsExcludedFromBOM()
                      and str(fp.GetFPID().GetLibNickname()) != "TestPoint"}

    def section(self, title):
        return re.search(rf"^#+ {re.escape(title)}.*?\n(.*?)(?=^#)", self.text, re.M | re.S)[1]

    def resistance(self, net, switch, block=lambda ref: True, ground="GND"):
        """From `net` to ground through resistors, coils and ferrites; chips left out."""
        edges = [("SW_OFF" if switch == "OFF" else "BLEED", "GND", 0.05)]
        for ref, pins in self.nets.items():
            if block(ref) and re.match(r"(R|L|FB)\d", ref):
                value = ohms(self.parts[ref].GetValue()) if ref[0] == "R" else 0.05
                edges.append((pins["1"], pins["2"], value))
        names = sorted({n for e in edges for n in e[:2]} | {net, ground})
        at = {name: n for n, name in enumerate(names)}
        matrix = np.eye(len(names)) * 1e-9          # 1 Gohm to nowhere: an open node
        for a, b, r in edges:
            a, b = at[a], at[b]
            matrix[[a, b], [a, b]] += 1 / r
            matrix[[a, b], [b, a]] -= 1 / r
        keep = [n for n in range(len(names)) if n != at[ground]]
        current = np.zeros(len(names))
        current[at[net]] = 1
        return np.linalg.solve(matrix[np.ix_(keep, keep)], current[keep])[keep.index(at[net])]

    def test_every_part_is_soldered_in_one_stage(self):
        """The guide sorts them by number; the exceptions are named there."""
        listed = {}
        stages = {"Stage 1: supplies": (100, "C240 C241 C242 J2 SW1"),
                  "Stage 2: processor": (200, "U1 U2"), "Stage 3: memory": (300, "J12"),
                  "Stage 4: audio": (400, ""), "Stage 5: MIDI": (500, ""),
                  "Stage 6: sockets": (None, "J1 J3 J4 J5 J6 J7 J8 J9 J10 J11")}
        for title, (hundred, extra) in stages.items():
            text = " ".join(self.section(title).split())
            if hundred:
                self.assertIn(f"numbered **{hundred} to {hundred + 99}**", text)
                for ref in self.fitted:
                    if hundred <= int(re.sub(r"\D", "", ref)) < hundred + 100:
                        listed.setdefault(ref, title)
            for ref in extra.split():
                listed.setdefault(ref, title)
        text = " ".join(self.section("Stage 1: supplies").split())
        for ref in ("C240, C241, C242", "**J2**", "**SW1**"):
            self.assertIn(ref, text)
        self.assertIn("**Solder U1 first", self.section("Stage 2: processor"))
        self.assertIn("**U2**", self.section("Stage 2: processor"))
        self.assertIn("**J12**", self.section("Stage 3: memory"))
        self.assertIn("J3 to J11 and J1", self.section("Stage 6: sockets"))
        self.assertEqual(set(listed), self.fitted)

    def test_every_named_part_exists(self):
        named = set(re.findall(r"\b(?:TP|FB|SW|[UDCJQRLY])\d+\b", self.text))
        self.assertEqual(named - set(self.parts), set())

    def test_every_test_point_is_described(self):
        for ref in (r for r in self.parts if r.startswith("TP")):
            if ref not in ("TP500", "TP501", "TP502", "TP504", "TP505"):
                self.assertIn(ref, self.text)
        self.assertIn("**TP500, TP501, TP502, TP504 and TP505**", self.text)
        for ref, net in re.findall(r"\b(TP\d+)(?: \|)? (\+\w+|VBUS|RST_N|AMP_\w+|GND)\b", self.text):
            self.assertEqual(self.nets[ref]["1"], net, ref)

    def test_resistances_are_those_of_the_netlist(self):
        rows = re.findall(r"^\| (TP\d+) \S+?(?:, SW1 at (ON|OFF))? \| ([\d.]+k|\d+ ohm|open) \|",
                          self.section("Check 1a"), re.M)
        self.assertEqual(len(rows), 8)
        for ref, switch, said in rows:
            found = self.resistance(self.nets[ref]["1"], switch,
                                    lambda r: re.match(r"(R1\d\d|L10|FB100)", r))
            if said == "open":
                self.assertGreater(found, 1e7, ref)
            else:
                self.assertAlmostEqual(found / ohms(said), 1, delta=0.05, msg=ref)
        table = self.section("Check 6a")
        for row, net, value in (
                ("| J11, J10 line out | tip | 100k", "LINE_OUT_L", 1e5),
                ("| | ring | 470 ohm", "LINE_OUT_R_COLD", 470),
                ("| J5, J6 phones | tip, ring | 10k", "PHONES_L", 1e4),
                ("| J9, J8 line in | tip, plug in | 12.7k", "LINE_IN_L", 12.7e3),
                ("| | ring | what TP102 reads to ground, and 33 ohm more", "MIDI_OUT_SOURCE",
                 self.resistance("+3V3", "ON") + 33)):
            self.assertIn(row, table)
            self.assertAlmostEqual(self.resistance(net, "ON") / value, 1, delta=0.07, msg=net)
        for net in ("MIDI_IN_SOURCE", "MIDI_IN_SINK", "MIDI_IN_SHIELD", "INST_TIP"):
            self.assertGreater(self.resistance(net, "ON"), 1e7, net)

    def test_divider_voltages(self):
        """Where two resistors meet, from the values on the board."""
        table = self.section("Check 1b")
        for pair, source, said in ((("R113", "R114"), 5.0, 2.5), (("R111", "R112"), 5.0, 1.29),
                                   (("R120", "R121"), 5.0, 0.54), (("R130", "R131"), 3.315, 0.60),
                                   (("R150", "R151"), 0.918, 0.60), (("R160", "R161"), 3.315, 0.43),
                                   (("R162", "R163"), 1.8, 0.43), (("R164", "R165"), 0.918, 0.42)):
            top, bottom = (ohms(self.parts[r].GetValue()) for r in pair)
            joint = set(self.nets[pair[0]].values()) & set(self.nets[pair[1]].values())
            self.assertEqual(len(joint), 1, pair)
            self.assertAlmostEqual(source * bottom / (top + bottom), said, delta=0.0101, msg=pair)
            self.assertIn(f"{pair[0]} and {pair[1]}", table)
            self.assertIn(f"{said:.2f}".rstrip("0") if said == 2.5 else f"{said:.2f}", table)

    def test_the_load_on_0v9_is_measured_before_u1_is_on(self):
        self.assertEqual(self.nets["R152"], {"1": "+0V9", "2": "GND"})
        low, high = re.search(r"TP104 \+0V9 \| 10 ohm \| \*\*below (\d+) or above (\d+) ohm", self.section("Check 1a")).groups()
        found = self.resistance("+0V9", "ON", lambda r: re.match(r"(R1\d\d|L10)", r))
        self.assertTrue(float(low) < found * 0.97 and found * 1.03 < float(high))
        self.assertIn("**Never leave out R152**", self.section("Stage 1: supplies"))
        self.assertIn("a resistor of **33 ohm, 1/4 W** from TP103", self.section("Check 1d"))

    def pulled(self, ref, to="+3V3"):
        """(net, lowest, highest) of a signal that `ref` holds at `to`, U1 pulling it down with 0 to 54 uA
        (XU316 datasheet, DC characteristics). Supply limits from docs/power-budget.md."""
        (net,) = set(self.nets[ref].values()) - {to}
        self.assertIn(net, self.nets["U1"].values(), ref)
        return net, 3.260 - 54e-6 * 1.01 * ohms(self.parts[ref].GetValue()), 3.370

    def test_signals_on_a_resistor_allow_for_the_pull_downs_of_u1(self):
        text = " ".join(self.text.split())
        for ref, row in (("R340", r"\| R340, the end that is not \+3V3 \|"), ("R210", r"\| U2 pin 1 \|"),
                         ("R301", r"\| R301 and R302, the ends that are not \+3V3 \|"),
                         ("R302", r"\| R301 and R302, the ends that are not \+3V3 \|"),
                         ("R501", r"R501, the end that is not \+3V3:"), ("R510", r"R510, the end that is not \+3V3:")):
            _, low, high = self.pulled(ref)
            said = re.search(row + r" ([\d.]+) to ([\d.]+) V", text)
            self.assertIsNotNone(said, ref)
            self.assertLessEqual(float(said[1]), low, ref)
            self.assertGreaterEqual(float(said[1]), low - 0.2, ref)
            self.assertGreaterEqual(float(said[2]), high, ref)
        self.assertEqual(self.nets["U2"]["1"], self.pulled("R210")[0])

    def end(self, ref, side):
        """Net at the left or right end of a part that lies along the board."""
        pads = sorted(self.parts[ref].Pads(), key=lambda p: p.GetPosition().x)
        self.assertGreater(pads[-1].GetPosition().x - pads[0].GetPosition().x, pcbnew.FromMM(1), ref)
        return pads[0 if side == "left" else -1].GetNetname()

    def test_the_tests_without_firmware(self):
        """A 1k resistor in place of U1: the point, the voltage there and what must answer."""
        text = " ".join(self.section("What you can test without XU316 firmware").split())
        for ref, net in (("R410", "DAC_UNMUTE"), ("R310", "CARD_POWER_EN"), ("R492", "INPUT_SELECT"),
                         ("R521", "PANEL_RUN"), ("R522", "PANEL_BOOT")):
            self.assertIn(net, self.nets["U1"].values())
            self.assertEqual((self.end(ref, "left"), self.end(ref, "right")), (net, "GND"))
            down = ohms(self.parts[ref].GetValue())
            low, high = (v * down / (down + 1e3 * k) for v, k in ((3.260, 1.02), (3.370, 0.98)))
            said = re.search(rf"\| left end of {ref} \| {ref}: ([\d.]+) to ([\d.]+) V", text)
            self.assertLessEqual(float(said[1]), low - 54e-6 * 1e3, ref)
            self.assertGreaterEqual(float(said[2]), high, ref)
            self.assertGreater(float(said[1]), 2.4)             # above every input's threshold
        for ref in ("U401", "U402"):                            # contacts, 60 V and 0.5 A types: 2.5 ohm at most
            pins = self.nets[ref]
            for a, b in (("7", "8"), ("5", "6")):
                self.assertRegex(pins[a] + " " + pins[b], r"^(LINE_OUT_(\w) LINE_\2_SRC|PHONES_(\w) PHONES_\3_AC)$")
        self.assertEqual((self.end("C486", "right"), self.end("R489", "left"), self.end("R486", "right")),
                         tuple(self.nets["U407"][n] for n in "413"))
        self.assertEqual((self.nets["J1"]["8"], self.nets["J1"]["14"]), ("PANEL_RUN_N", "PANEL_BOOT_N"))
        self.assertEqual({self.nets["J1"][n] for n in "12"}, {"+5V"})
        self.assertEqual((self.end("R510", "right"), self.end("R501", "right")), ("MIDI_TX", "MIDI_RX"))
        up = ohms(self.parts["R510"].GetValue())
        said = re.search(r"\| R510, right end \| ([\d.]+) to ([\d.]+) V \|", text)
        for supply, pull, limit in ((3.260, 54e-6, 1), (3.370, 0, 2)):
            level = (supply / up - pull) / (1 / up + 1 / 1e3)
            self.assertTrue(float(said[1]) < level < float(said[2]))
            self.assertLess(level, 0.8)                         # SN74LVC1G07: low at 3 to 3.6 V
        # What must never be touched: every 1.8 V and 0.9 V point with a name on the board.
        never = re.search(r"\*\*Never touch (.*?) or a pin of U1", text)[1]
        for ref, pins in self.nets.items():
            if re.match(r"(TP|J|R|Y)\d", ref) and ref not in ("R140", "R162", "R163", "R164", "R165", "R150", "R151", "R152", "R200", "R201") \
                    and set(pins.values()) & {"+1V8", "+0V9", "RST_N", "XIN"}:
                self.assertIn(ref, never)

    def test_pins_are_where_the_guide_says(self):
        text = " ".join(self.section("What you can test without XU316 firmware").split())
        where = {ref: {p.GetNumber(): (p.GetPosition().x, p.GetPosition().y) for p in self.parts[ref].Pads()}
                 for ref in ("J1", "U401", "U402")}
        front = max(y for x, y in where["J1"].values())
        row = sorted((n for n, (x, y) in where["J1"].items() if y == front), key=lambda n: -where["J1"][n][0])
        self.assertEqual(row, [str(n) for n in range(2, 17, 2)])
        self.assertIn(f"**Pin 8 is the {row.index('8') + 1}th and pin 14 the {row.index('14') + 1}th** of the front row", text)
        far = {ref: {n: where[ref][n] for n in "5678"} for ref in ("U401", "U402")}
        self.assertEqual(sorted("5678", key=lambda n: far["U401"][n][0]), list("5678"))         # left to right
        self.assertEqual(sorted("5678", key=lambda n: -far["U402"][n][1]), list("5678"))        # front to rear
        self.assertGreater(min(y for x, y in far["U401"].values()), where["U401"]["1"][1])
        self.assertGreater(min(x for x, y in far["U402"].values()), where["U402"]["1"][0])
        self.assertIn("On U401 that is the front row, from left to right 5, 6, 7, 8. On U402 it is the right row, "
                      "from front to rear 5, 6, 7, 8.", text)
        # R510 has no name on the board, so the guide says where it lies.
        self.assertFalse(self.parts["R510"].Reference().IsVisible())
        a, r, b = (self.parts[ref].GetPosition() for ref in ("TP103", "R510", "TP106"))
        self.assertLess(abs((a.x + b.x) / 2 - r.x) + abs((a.y + b.y) / 2 - r.y), pcbnew.FromMM(1))
        self.assertEqual(" ".join(self.text.split()).count("halfway between TP103 and TP106"), 2)
        # +5V beside TP102, where the test lead is soldered
        lead = self.parts["TP102"].GetPosition()
        plus = next(p.GetPosition() for p in self.parts["C110"].Pads() if p.GetNetname() == "+5V")
        self.assertAlmostEqual(pcbnew.ToMM(int((lead - plus).EuclideanNorm())), 5.4, delta=0.1)
        self.assertGreater(plus.y, self.parts["C110"].GetPosition().y)
        self.assertIn("**TP101 to TP102: not near zero**", text)

    def test_supply_limits_are_those_of_the_power_budget(self):
        budget = (ROOT / "docs/power-budget.md").read_text(encoding="utf-8")
        table = self.section("Check 1b")
        for rail in ("+3V3", "+1V8", "+0V9"):
            low, high = map(float, re.search(
                rf"^\| {re.escape(rail)} \| ([\d.]+) \| [\d.]+ \| ([\d.]+) \|", budget, re.M).groups())
            said = re.search(rf"\| {re.escape(rail)} \| \*\*([\d.]+) to ([\d.]+) V\*\*", table)
            self.assertAlmostEqual(float(said[1]), low, delta=0.0051, msg=rail)
            self.assertAlmostEqual(float(said[2]), high, delta=0.0051, msg=rail)
        for text in ("5.21 and 5.56 V", "5.32 and 5.02 V"):
            self.assertIn(text, self.section("Check 1c"))
        total = re.search(r"^\| \*\*Total\*\* \| \*\*([\d.]+) A\*\* \| \*\*([\d.]+) A\*\*", budget, re.M)
        self.assertIn(f"expected {total[2]} A typical, **{total[1]} A at most**", " ".join(self.text.split()))
        limits = [int(n) for n in re.findall(r"limit \*\*(\d+) mA\*\*", self.text)]
        self.assertTrue(limits and max(limits) <= 500)
