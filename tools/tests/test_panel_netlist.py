"""Checks the panel schematic through the netlist that kicad-cli exports."""
import os
import re
import subprocess
import sys
import tempfile
import unittest
import xml.etree.ElementTree as ET
from collections import defaultdict
from pathlib import Path

from tools.kisch import _find, _first, _parse

ROOT = Path(__file__).resolve().parents[2]
PANEL = ROOT / "hardware" / "panel"
SCHEMATIC = PANEL / "panel.kicad_sch"
KCLI = os.environ.get("KCLI", "C:/Program Files/KiCad/10.0/bin/kicad-cli.exe")
FOOTPRINTS = Path(os.environ.get(
    "KICAD10_FOOTPRINT_DIR", "C:/Program Files/KiCad/10.0/share/kicad/footprints"))

J1 = {1: "+5V", 2: "+5V", 3: "GND", 4: "GND", 5: "UART_M2P", 6: "UART_P2M",
      7: "GND", 8: "PANEL_RUN", 9: "SWCLK", 10: "SWDIO", 11: "GND",
      12: "CC1_SENSE", 13: "CC2_SENSE", 14: "PANEL_BOOT", 15: "GND", 16: "GND"}

# What each used GPIO must reach. Pins behind a resistor have their own tests.
GPIO = {0: "J1.6", 1: "J1.5", 2: "J2.3", 3: "J2.4", 4: "J2.6", 5: "J2.7", 6: "J2.5",
        7: "U5.2", 8: "U3.10", 9: "U3.11", 10: "U3.14", 11: "U3.13",
        24: "ENC1.A", 25: "ENC1.B", 26: "ENC1.S1",
        40: "U3.1", 41: "PAD17.2", 42: "RV1.2", 43: "RV2.2", 44: "RV3.2", 45: "RV4.2"}


def footprint_file(footprint):
    library, name = footprint.split(":")
    folder = ROOT / "hardware" / "lib" if library == "parasample" else FOOTPRINTS
    return folder / f"{library}.pretty" / f"{name}.kicad_mod"


class PanelNetlist(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        if not SCHEMATIC.is_file():
            raise AssertionError(f"no schematic: {SCHEMATIC}")
        with tempfile.TemporaryDirectory() as folder:
            out = Path(folder) / "panel.xml"
            subprocess.run([KCLI, "sch", "export", "netlist", "--format", "kicadxml",
                            "-o", str(out), str(SCHEMATIC)],
                           check=True, capture_output=True, text=True)
            tree = ET.parse(out)
        cls.parts = {}
        for comp in tree.iter("comp"):
            cls.parts[comp.get("ref")] = {
                "value": comp.findtext("value"),
                "footprint": comp.findtext("footprint") or "",
                "fields": {f.get("name"): f.text or "" for f in comp.iter("field")}}
        cls.net = {}                       # "U1.5" -> net name
        cls.nodes = defaultdict(set)       # net name -> {"U1.5", ...}
        cls.function, cls.kind = {}, {}
        for net in tree.iter("net"):
            for node in net.iter("node"):
                pin = f"{node.get('ref')}.{node.get('pin')}"
                cls.net[pin] = net.get("name")
                cls.nodes[net.get("name")].add(pin)
                # KiCad appends the pin number to names used more than once.
                name = node.get("pinfunction") or ""
                cls.function[pin] = re.sub(rf"_{re.escape(node.get('pin'))}$", "", name)
                cls.kind[pin] = node.get("pintype") or ""

    def gpio(self, number):
        found = [p for p, name in self.function.items()
                 if p.startswith("U1.") and name.split("/")[0] == f"GPIO{number}"]
        self.assertEqual(len(found), 1, f"GPIO{number}")
        return found[0]

    def u1(self, name):
        """Nets of the RP2350 pins called `name`."""
        nets = {self.net[p] for p, n in self.function.items()
                if p.startswith("U1.") and n == name}
        self.assertEqual(len(nets), 1, name)
        return nets.pop()

    def two_pin(self, prefix, value, net_a, net_b):
        """References of the two-pin parts of this value between two nets."""
        return {ref for ref, part in self.parts.items()
                if re.fullmatch(prefix + r"\d+", ref) and part["value"] == value
                and {self.net.get(f"{ref}.1"), self.net.get(f"{ref}.2")} == {net_a, net_b}}

    def through(self, prefix, value, net):
        """The net on the far side of the only such part on `net`."""
        far = [self.net[f"{ref}.{3 - pin}"]
               for ref, part in self.parts.items() for pin in (1, 2)
               if re.fullmatch(prefix + r"\d+", ref) and part["value"] == value
               and self.net.get(f"{ref}.{pin}") == net]
        self.assertEqual(len(far), 1, f"{prefix} {value} on {net}")
        return far[0]

    # --- Interfaces ---------------------------------------------------------

    def test_j1_pinout(self):
        self.assertEqual({n: self.net[f"J1.{n}"] for n in J1}, J1)

    def test_gpio_map(self):
        for number, target in GPIO.items():
            with self.subTest(gpio=number):
                self.assertEqual(self.net[self.gpio(number)], self.net[target])
        for number in range(28, 40):
            with self.subTest(gpio=number):
                pin = self.gpio(number)
                self.assertEqual(self.nodes[self.net[pin]], {pin})
        used = [self.net[self.gpio(n)] for n in range(48) if not 28 <= n < 40]
        self.assertEqual(len(set(used)), 36, "two GPIO share a net")

    def test_cc_sense_through_10k(self):
        self.assertEqual(self.through("R", "10k", self.net[self.gpio(46)]), "CC1_SENSE")
        self.assertEqual(self.through("R", "10k", self.net[self.gpio(47)]), "CC2_SENSE")

    def test_status_led(self):
        anode = self.through("R", "1k", self.net[self.gpio(27)])
        led = [p for p in self.nodes[anode] if p.startswith("D")]
        self.assertEqual(len(led), 1)
        ref = led[0].split(".")[0]
        self.assertEqual((self.net[f"{ref}.2"], self.net[f"{ref}.1"]), (anode, "GND"))

    def test_oled_header(self):
        names = [self.function[f"J2.{n}"] for n in range(1, 8)]
        self.assertEqual(names, ["GND", "VCC", "SCL", "SDA", "RES", "DC", "CS"])
        self.assertEqual((self.net["J2.1"], self.net["J2.2"]), ("GND", "+3V3"))

    def test_swd_header(self):
        self.assertEqual([self.net[f"J3.{n}"] for n in (1, 2, 3)],
                         [self.u1("SWCLK"), "GND", self.u1("SWDIO")])
        self.assertEqual((self.u1("SWCLK"), self.u1("SWDIO")), ("SWCLK", "SWDIO"))

    def test_usb_to_test_pads(self):
        for name in ("USB_DP", "USB_DM"):
            far = self.through("R", "27", self.u1(name))
            self.assertTrue(any(p.startswith("TP") for p in self.nodes[far]), name)

    # --- Controls -----------------------------------------------------------

    def test_every_switch_has_diode(self):
        rows = [self.net[self.gpio(12 + r)] for r in range(4)]
        columns = [self.net[self.gpio(16 + c)] for c in range(8)]
        for n in range(1, 33):
            with self.subTest(switch=n):
                row, column = divmod(n - 1, 8)
                self.assertEqual(self.net[f"SW{n}.1"], columns[column])
                self.assertEqual(self.nodes[self.net[f"SW{n}.2"]], {f"SW{n}.2", f"D{n}.2"})
                self.assertEqual(self.function[f"D{n}.1"], "K")
                self.assertEqual(self.net[f"D{n}.1"], rows[row])
        for column in columns:
            self.assertEqual(len(self.two_pin("R", "10k", column, "+3V3")), 1, column)

    def test_pad_pulldowns(self):
        for n in range(1, 18):
            with self.subTest(pad=n):
                self.assertEqual(self.net[f"PAD{n}.1"], self.net["U1.59"])
                self.assertEqual(len(self.two_pin("R", "10k", self.net[f"PAD{n}.2"], "GND")), 1)
        self.assertEqual(len({self.net[f"PAD{n}.2"] for n in range(1, 18)}), 17)

    def test_pad_multiplexer(self):
        pins = {name: pin for pin, name in self.function.items() if pin.startswith("U3.")}
        for n in range(1, 17):
            self.assertEqual(self.net[pins[f"I{n - 1}"]], self.net[f"PAD{n}.2"], n)
        self.assertEqual([self.net[pins[f"S{n}"]] for n in range(4)],
                         [self.net[self.gpio(8 + n)] for n in range(4)])
        self.assertEqual(self.net[pins["~{E}"]], "GND")

    def test_knobs(self):
        analogue = self.net["U1.59"]
        for n in range(1, 5):
            self.assertEqual((self.net[f"RV{n}.1"], self.net[f"RV{n}.3"]), ("GND", analogue))
            self.assertEqual(len(self.two_pin("C", "100nF", self.net[f"RV{n}.2"], "GND")), 1)

    def test_encoder(self):
        self.assertEqual((self.net["ENC1.C"], self.net["ENC1.S2"]), ("GND", "GND"))
        for pin in ("A", "B", "S1"):
            self.assertEqual(len(self.two_pin("R", "10k", self.net[f"ENC1.{pin}"], "+3V3")), 1)

    # --- LEDs ---------------------------------------------------------------

    def test_led_chain_order(self):
        self.assertEqual([self.net[f"U5.{n}"] for n in (1, 3, 5)], ["GND", "GND", "+5V"])
        self.assertEqual(self.through("R", "330", self.net["U5.4"]), self.net["LED1.3"])
        for n in range(1, 50):
            with self.subTest(led=n):
                names = [self.function[f"LED{n}.{p}"] for p in range(1, 5)]
                self.assertEqual(names, ["DOUT", "VSS", "DIN", "VDD"])
                self.assertEqual((self.net[f"LED{n}.2"], self.net[f"LED{n}.4"]), ("GND", "+5V"))
                self.assertIn("SK6812MINI" if n <= 17 else "WS2812B-2020",
                              self.parts[f"LED{n}"]["footprint"])
                if n < 49:
                    self.assertEqual(self.nodes[self.net[f"LED{n}.1"]],
                                     {f"LED{n}.1", f"LED{n + 1}.3"})
        self.assertEqual(self.nodes[self.net["LED49.1"]], {"LED49.1"})

    # --- RP2350 circuit -----------------------------------------------------

    def test_run_and_boot_pullups(self):
        self.assertEqual(self.u1("RUN"), "PANEL_RUN")
        select = self.u1("~{QSPI_SS}")
        self.assertEqual(self.net["U2.1"], select)
        for net in ("PANEL_RUN", select):
            self.assertEqual(len(self.two_pin("R", "10k", net, "+3V3")), 1, net)
        self.assertEqual(self.through("R", "1k", select), "PANEL_BOOT")

    def test_flash_wiring(self):
        for pin, name in ((2, "QSPI_SD1"), (3, "QSPI_SD2"), (5, "QSPI_SD0"),
                          (6, "QSPI_SCLK"), (7, "QSPI_SD3")):
            self.assertEqual(self.net[f"U2.{pin}"], self.u1(name))

    def test_crystal(self):
        far = self.through("R", "1k", self.u1("XOUT"))
        self.assertEqual({self.net["Y1.1"], self.net["Y1.3"]}, {self.u1("XIN"), far})
        self.assertEqual({self.net["Y1.2"], self.net["Y1.4"]}, {"GND"})
        for net in (self.u1("XIN"), far):
            self.assertEqual(len(self.two_pin("C", "15pF", net, "GND")), 1, net)

    def test_core_regulator(self):
        core = self.u1("DVDD")
        self.assertEqual({self.net["L1.1"], self.net["L1.2"]}, {self.u1("VREG_LX"), core})
        self.assertEqual(self.u1("VREG_FB"), core)
        self.assertEqual(self.u1("VREG_VIN"), "+3V3")
        self.assertEqual(self.u1("VREG_PGND"), "GND")
        avdd = self.u1("VREG_AVDD")
        self.assertEqual(self.through("R", "33", avdd), "+3V3")
        for net in (core, avdd, "+3V3"):
            self.assertEqual(len(self.two_pin("C", "4.7uF", net, "GND")), 1, net)

    def test_analogue_supply_is_filtered(self):
        analogue = self.u1("ADC_AVDD")
        self.assertNotIn(analogue, ("+3V3", "GND"))
        self.assertEqual(self.through("R", "10", analogue), "+3V3")
        self.assertTrue(self.two_pin("C", "10uF", analogue, "GND"))

    def test_3v3_regulator(self):
        self.assertEqual([self.net[f"U4.{n}"] for n in (1, 2, 3)], ["GND", "+3V3", "+5V"])
        for net in ("+3V3", "+5V"):
            self.assertTrue(self.two_pin("C", "10uF", net, "GND"), net)
        self.assertTrue(self.two_pin("C", "100uF", "+5V", "GND"))

    def test_every_ic_supply_pin_has_100nF(self):
        supply = {pin for pin, name in self.function.items()
                  if re.match(r"(U|LED)\d", pin) and self.net[pin] != "GND"
                  and (self.kind[pin].startswith("power_in") or name in ("IOVDD", "DVDD"))}
        self.assertEqual(sum(p.startswith("U1.") for p in supply), 16)
        served = defaultdict(set)          # capacitor -> supply pins
        for ref, part in self.parts.items():
            pins = part["fields"].get("Decouples", "").split()
            if pins and part["value"] == "100nF":
                for pin in pins:
                    self.assertIn(ref, self.two_pin("C", "100nF", self.net[pin], "GND"))
                served[ref] = set(pins)
        self.assertEqual(sorted(p for pins in served.values() for p in pins), sorted(supply))
        # Raspberry Pi's guide lets USB_OTP_VDD and QSPI_IOVDD share one.
        self.assertEqual([pins for pins in served.values() if len(pins) > 1],
                         [{"U1.68", "U1.69"}])

    # --- Parts --------------------------------------------------------------

    def test_expected_parts(self):
        expected = {f"{prefix}{n}" for prefix, count in (
            ("U", 5), ("PAD", 17), ("SW", 32), ("LED", 49), ("RV", 4), ("ENC", 1),
            ("J", 3), ("Y", 1), ("L", 1), ("H", 8), ("D", 33)) for n in range(1, count + 1)}
        others = {r for r in self.parts if not re.match(r"(R|C|TP)\d", r)}
        self.assertEqual(others, expected)
        self.assertIn("RP2350B", self.parts["U1"]["value"])
        for n in range(1, 18):
            size = 24 if n < 17 else 19
            self.assertEqual(self.parts[f"PAD{n}"]["footprint"], f"parasample:ForcePad_{size}mm")
        for n in range(1, 9):
            self.assertIn("3.2mm_M3", self.parts[f"H{n}"]["footprint"])

    def test_test_points(self):
        for net in ("+5V", "+3V3", self.u1("ADC_AVDD"), self.u1("DVDD"), "GND",
                    "UART_M2P", "UART_P2M", self.net["LED1.3"]):
            self.assertTrue(any(p.startswith("TP") for p in self.nodes[net]), net)

    def test_fitted_parts_have_part_numbers(self):
        for ref, part in self.parts.items():
            if not re.match(r"(PAD|TP|H)\d", ref):
                with self.subTest(ref=ref):
                    self.assertTrue(part["fields"].get("MPN"))
                    self.assertTrue(part["fields"].get("Manufacturer"))

    def test_footprint_pads_match_symbol_pins(self):
        pins = defaultdict(set)
        for pin in self.net:
            ref, number = pin.split(".")
            pins[ref].add(number)
        for ref, part in self.parts.items():
            with self.subTest(ref=ref):
                tree = _parse(footprint_file(part["footprint"]).read_text(encoding="utf-8"))
                pads = {str(pad[1]) for pad in _find(tree, "pad")} - {""}
                self.assertEqual(pads, pins[ref])

    # --- Files --------------------------------------------------------------

    def test_schematic_matches_generator(self):
        with tempfile.TemporaryDirectory(dir=PANEL) as folder:
            out = Path(folder) / SCHEMATIC.name
            subprocess.run([sys.executable, str(PANEL / "gen_schematic.py"), str(out)],
                           check=True, capture_output=True, text=True, cwd=ROOT)
            # As text: Git may have changed the line endings of the checked-out file.
            self.assertTrue(out.read_text(encoding="utf-8") == SCHEMATIC.read_text(encoding="utf-8"),
                            "panel.kicad_sch is out of date: run gen_schematic.py")

    def test_erc_is_clean(self):
        with tempfile.TemporaryDirectory() as folder:
            run = subprocess.run(
                [KCLI, "sch", "erc", "--severity-all", "--exit-code-violations",
                 "-o", str(Path(folder) / "erc.rpt"), str(SCHEMATIC)],
                capture_output=True, text=True)
            self.assertEqual(run.returncode, 0, run.stdout + run.stderr)


class ForcePadFootprint(unittest.TestCase):
    def test_electrodes(self):
        for size in (24, 19):
            with self.subTest(size=size):
                path = footprint_file(f"parasample:ForcePad_{size}mm")
                tree = _parse(path.read_text(encoding="utf-8"))
                self.assertNotIn("Paste", path.read_text(encoding="utf-8"))
                combs = {}
                for pad in _find(tree, "pad"):
                    x, y = (float(v) for v in _first(pad, "at")[1:3])
                    combs[str(pad[1])] = [
                        tuple(o + float(v) for o, v in zip(
                            (x, y, x, y), _first(r, "start")[1:3] + _first(r, "end")[1:3]))
                        for r in _find(_first(pad, "primitives"), "gr_rect")]
                boxes = combs["1"] + combs["2"]
                self.assertEqual((min(b[0] for b in boxes), min(b[1] for b in boxes),
                                  max(b[2] for b in boxes), max(b[3] for b in boxes)),
                                 (-size / 2, -size / 2, size / 2, size / 2))
                gap = min(distance(a, b) for a in combs["1"] for b in combs["2"])
                self.assertAlmostEqual(gap, 0.5)
                for b in boxes:            # nothing reaches into the LED's square
                    self.assertFalse(b[0] < 3.5 and b[2] > -3.5 and b[1] < 3.5 and b[3] > -3.5)
                for comb in combs.values():
                    self.assertEqual(connected(comb), len(comb))


def distance(a, b):
    dx = max(a[0] - b[2], b[0] - a[2], 0)
    dy = max(a[1] - b[3], b[1] - a[3], 0)
    return (dx * dx + dy * dy) ** 0.5


def connected(boxes):
    """How many rectangles hang together with the first one."""
    reached, queue = {0}, [0]
    while queue:
        here = boxes[queue.pop()]
        for i, other in enumerate(boxes):
            if i not in reached and distance(here, other) < 1e-6:
                reached.add(i)
                queue.append(i)
    return len(reached)


if __name__ == "__main__":
    unittest.main()
