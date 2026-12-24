import json
import os
import re
import subprocess
import tempfile
import unittest
import xml.etree.ElementTree as ET
from pathlib import Path

from tools.kisch import Sheet

KCLI = os.environ.get("KCLI", "C:/Program Files/KiCad/10.0/bin/kicad-cli.exe")
R_FP = "Resistor_SMD:R_0402_1005Metric"
C_FP = "Capacitor_SMD:C_0402_1005Metric"


def pin(kind, number, name, x, y, angle, hidden=False):
    hide = "(hide yes)" if hidden else ""
    return (f'(pin {kind} line (at {x} {y} {angle}) (length 2.54) {hide} '
            f'(name "{name}") (number "{number}"))')


# A project library: a stack of supply pins (one visible, two hidden) and a
# lone hidden supply pin whose name differs from the net it is wired to.
PROJECT_LIB = f"""(kicad_symbol_lib (version 20251024) (generator "test")
  (symbol "Stacked"
    (property "Reference" "U" (at 0 7.62 0))
    (property "Value" "Stacked" (at 0 -7.62 0))
    (symbol "Stacked_1_1"
      (rectangle (start -5.08 5.08) (end 5.08 -5.08) (fill (type none)))
      {pin("power_in", 1, "VDD", 0, 7.62, 270)}
      {pin("passive", 2, "VDD", 0, 7.62, 270, True)}
      {pin("passive", 3, "VDD", 0, 7.62, 270, True)}
      {pin("power_in", 4, "GND", 0, -7.62, 90, True)}
      {pin("passive", 5, "IO", -7.62, 0, 0)}
    )
  )
)
"""


# The same hidden supply pin as written by KiCad 6 to 8: a bare `hide` keyword.
OLD_LIB = """(kicad_symbol_lib (version 20211014) (generator kicad_symbol_editor)
  (symbol "Old" (in_bom yes) (on_board yes)
    (property "Reference" "U" (id 0) (at 0 7.62 0))
    (property "Value" "Old" (id 1) (at 0 -7.62 0))
    (symbol "Old_1_1"
      (rectangle (start -5.08 5.08) (end 5.08 -5.08) (fill (type none)))
      (pin power_in line (at 0 -7.62 90) (length 2.54) hide (name "GND") (number "4"))
      (pin passive line (at -7.62 0 0) (length 2.54) (name "IO") (number "5"))
    )
  )
)
"""


def export_netlist(sch):
    out = sch.with_suffix(".xml")
    subprocess.run([KCLI, "sch", "export", "netlist", "--format", "kicadxml",
                    "-o", str(out), str(sch)], check=True, capture_output=True)
    return ET.parse(out).getroot()


def nets_of(root):
    return {net.get("name"): {(n.get("ref"), n.get("pin")) for n in net}
            for net in root.find("nets")}


def erc(sch):
    out = sch.with_suffix(".erc.json")
    subprocess.run([KCLI, "sch", "erc", "--severity-all", "--format", "json",
                    "-o", str(out), str(sch)], check=True, capture_output=True)
    report = json.loads(out.read_text(encoding="utf-8"))
    return [v["type"] + ": " + v["description"]
            for s in report["sheets"] for v in s["violations"]]


class KischTest(unittest.TestCase):
    def setUp(self):
        tmp = tempfile.TemporaryDirectory()
        self.addCleanup(tmp.cleanup)
        self.dir = Path(tmp.name)
        self.sch = self.dir / "test.kicad_sch"

    def write(self, sheet):
        sheet.write(str(self.sch))
        return export_netlist(self.sch)

    def project_sheet(self):
        (self.dir / "lib").mkdir()
        (self.dir / "lib" / "parasample.kicad_sym").write_text(PROJECT_LIB, encoding="utf-8")
        return Sheet("project lib", lib_dirs=[str(self.dir / "lib")])

    def divider(self):
        s = Sheet("divider")
        s.add("R1", "Device:R", "10k", R_FP, {"1": "VIN", "2": "MID"}, MPN="X-1")
        s.add("R2", "Device:R", "10k", R_FP, {"1": "MID", "2": "GND"})
        return s

    def test_rc_divider_netlist(self):
        root = self.write(self.divider())
        nets = nets_of(root)
        self.assertEqual(nets["MID"], {("R1", "2"), ("R2", "1")})
        self.assertEqual(nets["VIN"], {("R1", "1")})
        self.assertEqual(nets["GND"], {("R2", "2")})
        r1 = root.find("components/comp[@ref='R1']")
        self.assertEqual(r1.findtext("value"), "10k")
        self.assertEqual(r1.findtext("footprint"), R_FP)
        self.assertEqual(r1.find("fields/field[@name='MPN']").text, "X-1")

    def test_output_is_reproducible(self):
        self.divider().write(str(self.sch))
        first = self.sch.read_bytes()
        self.divider().write(str(self.sch))
        self.assertEqual(self.sch.read_bytes(), first)

    def test_missing_pin_raises(self):
        with self.assertRaisesRegex(ValueError, r"R1.*pin 2"):
            Sheet("t").add("R1", "Device:R", "1k", R_FP, {"1": "A"})

    def test_unknown_pin_raises(self):
        with self.assertRaisesRegex(ValueError, r"R1.*pin 3"):
            Sheet("t").add("R1", "Device:R", "1k", R_FP, {"1": "A", "2": "B", "3": "C"})

    def test_duplicate_ref_and_unknown_symbol_raise(self):
        s = self.divider()
        with self.assertRaisesRegex(ValueError, "R1"):
            s.add("R1", "Device:R", "1k", R_FP, {"1": "A", "2": "B"})
        with self.assertRaisesRegex(ValueError, "Device:Nope"):
            s.add("R3", "Device:Nope", "1k", R_FP, {})

    def test_multi_unit_symbol(self):
        nets = {"1": "OUTA", "2": "OUTA", "3": "INA", "5": "INB", "6": "OUTB",
                "7": "OUTB", "4": "VSS", "8": "VDD"}
        s = Sheet("opamp")
        s.add("U1", "Amplifier_Operational:OPA1678", "OPA1678",
              "Package_SO:SOIC-8_3.9x4.9mm_P1.27mm", nets)
        got = nets_of(self.write(s))
        for number, net in nets.items():
            self.assertIn(("U1", number), got[net])
        text = self.sch.read_text(encoding="utf-8")
        self.assertEqual(sorted(re.findall(r"\(unit (\d)\)\s*\(exclude_from_sim", text)),
                         ["1", "2", "3"])

    def test_stacked_and_hidden_power_pins(self):
        s = self.project_sheet()
        s.add("U1", "parasample:Stacked", "x", R_FP,
              {"1": "+3V3", "2": "+3V3", "3": "+3V3", "4": "AGND", "5": "GND"})
        s.add("R1", "Device:R", "1k", R_FP, {"1": "GND", "2": "+3V3"})
        nets = nets_of(self.write(s))
        self.assertEqual(nets["+3V3"], {("U1", "1"), ("U1", "2"), ("U1", "3"), ("R1", "2")})
        self.assertEqual(nets["AGND"], {("U1", "4")})
        self.assertEqual(nets["GND"], {("U1", "5"), ("R1", "1")})

    def test_net_on_no_connect_pin_raises(self):
        with self.assertRaisesRegex(ValueError, r"U1.*pin 4"):
            Sheet("t").add("U1", "Regulator_Linear:AP2112K-3.3", "AP2112K-3.3", "",
                           {"1": "IN", "2": "GND", "3": "IN", "4": "X", "5": "OUT"})

    def test_old_format_hidden_power_pin_keeps_its_net(self):
        (self.dir / "parasample.kicad_sym").write_text(OLD_LIB, encoding="utf-8")
        s = Sheet("old", lib_dirs=[str(self.dir)])
        s.add("U1", "parasample:Old", "x", R_FP, {"4": "AGND", "5": "GND"})
        s.add("R1", "Device:R", "1k", R_FP, {"1": "GND", "2": "VCC"})
        nets = nets_of(self.write(s))
        self.assertEqual(nets["AGND"], {("U1", "4")})
        self.assertEqual(nets["GND"], {("U1", "5"), ("R1", "1")})

    def test_unusable_net_names_raise(self):
        for bad in ("", "  ", "${TITLE}", "A_${REV}"):
            with self.subTest(net=bad):
                with self.assertRaisesRegex(ValueError, r"R1.*pin 2"):
                    Sheet("t").add("R1", "Device:R", "1k", R_FP, {"1": "A", "2": bad})
                with self.assertRaisesRegex(ValueError, r"#FLG01.*pin 1"):
                    Sheet("t").power_flag(bad)
        with self.assertRaisesRegex(ValueError, r"#FLG01.*pin 1"):
            Sheet("t").power_flag(None)

    def test_power_symbol_must_be_on_the_net_it_names(self):
        for net in ("AGND", None):
            with self.subTest(net=net):
                with self.assertRaisesRegex(ValueError, r"#PWR01.*pin 1"):
                    Sheet("t").add("#PWR01", "power:GND", "GND", "", {"1": net})
        s = Sheet("power")
        s.add("#PWR01", "power:GND", "GND", "", {"1": "GND"})
        s.add("R1", "Device:R", "1k", R_FP, {"1": "GND", "2": "AGND"})
        s.add("R2", "Device:R", "1k", R_FP, {"1": "GND", "2": "AGND"})
        s.power_flag("GND")
        nets = nets_of(self.write(s))
        self.assertEqual(nets["GND"], {("R1", "1"), ("R2", "1")})
        self.assertEqual(nets["AGND"], {("R1", "2"), ("R2", "2")})
        self.assertEqual(erc(self.sch), [])

    def test_extended_symbol_puts_every_pin_on_its_net(self):
        # AP2112K-3.3 has no pins of its own: it `extends` AP2204K-1.5.
        s = Sheet("ldo")
        s.add("U1", "Regulator_Linear:AP2112K-3.3", "AP2112K-3.3",
              "Package_TO_SOT_SMD:SOT-23-5",
              {"1": "VIN", "2": "GND", "3": "EN", "4": None, "5": "VOUT"})
        nets = nets_of(self.write(s))
        unconnected = [name for name in nets if name.startswith("unconnected-")]
        self.assertEqual(len(unconnected), 1)
        self.assertEqual(nets.pop(unconnected[0]), {("U1", "4")})
        self.assertEqual(nets, {"VIN": {("U1", "1")}, "GND": {("U1", "2")},
                                "EN": {("U1", "3")}, "VOUT": {("U1", "5")}})

    def test_stacked_pins_on_different_nets_raise(self):
        with self.assertRaisesRegex(ValueError, r"U1.*pin 2"):
            self.project_sheet().add(
                "U1", "parasample:Stacked", "x", R_FP,
                {"1": "A", "2": "B", "3": "A", "4": "G", "5": "H"})

    def test_rp2350b_every_pin_lands_on_its_net(self):
        lib_id = "MCU_RaspberryPi:RP2350B"
        names = Sheet("probe").pins(lib_id)
        self.assertEqual(len(names), 81)
        # Supply pins share nets by name; everything else gets its own net.
        nets = {n: name if name in ("IOVDD", "DVDD", "GND") else f"N{n}"
                for n, name in names.items()}
        nets["2"] = None
        s = Sheet("mcu")
        s.add("U1", lib_id, "RP2350B", "Package_DFN_QFN:QFN-80-1EP_10x10mm_P0.4mm_EP3.4x3.4mm", nets)
        got = nets_of(self.write(s))
        where = {node[1]: name for name, nodes in got.items() for node in nodes}
        for number, net in nets.items():
            if net is None:
                self.assertTrue(where[number].startswith("unconnected-"), where[number])
            else:
                self.assertEqual(where[number], net, number)

    def test_erc_clean_with_power_flags_and_project_library(self):
        s = self.project_sheet()
        s.add("U1", "parasample:Stacked", "x", R_FP,
              {"1": "+3V3", "2": "+3V3", "3": "+3V3", "4": "GND", "5": "IO"})
        s.add("U2", "Amplifier_Operational:OPA1678", "OPA1678",
              "Package_SO:SOIC-8_3.9x4.9mm_P1.27mm",
              {"1": "IO", "2": "IO", "3": "MID", "5": "MID", "6": "B", "7": "B",
               "4": "GND", "8": "+3V3"})
        s.add("R1", "Device:R", "1k", R_FP, {"1": "+3V3", "2": "MID"})
        s.add("C1", "Device:C", "100n", C_FP, {"1": "MID", "2": "GND"})
        s.add("J1", "Connector_Generic:Conn_01x02", "PWR",
              "Connector_PinHeader_2.54mm:PinHeader_1x02_P2.54mm_Vertical",
              {"1": "+3V3", "2": None})
        s.add("U3", "Regulator_Linear:AP2112K-3.3", "AP2112K-3.3",
              "Package_TO_SOT_SMD:SOT-23-5",
              {"1": "+3V3", "2": "GND", "3": "+3V3", "4": None, "5": "REG"})
        s.add("C2", "Device:C", "1u", C_FP, {"1": "REG", "2": "GND"})
        s.power_flag("+3V3")
        s.power_flag("GND")
        s.write(str(self.sch))
        self.assertEqual(erc(self.sch), [])

    def test_many_parts_do_not_overlap_and_paper_grows(self):
        def sheet(count):
            s = Sheet("many")
            for i in range(1, count + 1):
                s.add(f"R{i}", "Device:R", "1k", R_FP,
                      {"1": f"A_LONG_NET_NAME_{i}", "2": "GND"})
            return s

        def paper(count):
            sheet(count).write(str(self.sch))
            return re.search(r'\(paper "(\w+)"', self.sch.read_text(encoding="utf-8")).group(1)

        self.assertEqual(paper(4), "A4")
        self.assertIn(paper(200), ("A3", "A2", "A1", "A0"))
        self.assertNotEqual(paper(400), paper(200))
        boxes = [box for _, _, box in sheet(200)._layout()[1]]
        for i, (ax0, ay0, ax1, ay1) in enumerate(boxes):
            for bx0, by0, bx1, by1 in boxes[i + 1:]:
                self.assertFalse(ax0 < bx1 and bx0 < ax1 and ay0 < by1 and by0 < ay1)
        nets = nets_of(export_netlist(self.sch))
        self.assertEqual(len(nets["GND"]), 200)


if __name__ == "__main__":
    unittest.main()
