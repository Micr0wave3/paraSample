"""Checks the power and processor blocks of the main board schematic.

Connections are read from the netlist that KiCad exports from the committed
main.kicad_sch, never from the generator. Limits and pin functions below are
typed from the datasheets listed in hardware/main/README.md.
"""
import csv
import json
import math
import os
import re
import subprocess
import tempfile
import unittest
import xml.etree.ElementTree as ET
from collections import Counter
from pathlib import Path

from hardware.main import gen_schematic
from tools.kisch import KICAD_SYMBOLS, _find, _parse

ROOT = Path(__file__).resolve().parents[2]
MAIN = ROOT / "hardware" / "main"
SCH = MAIN / "main.kicad_sch"
KCLI = os.environ.get("KCLI", "C:/Program Files/KiCad/10.0/bin/kicad-cli.exe")
KICAD_FOOTPRINTS = KICAD_SYMBOLS.parent / "footprints"

# Capacitance on +5V of the panel board, from the panel board's design.
PANEL_BULK = 275e-6
# Largest total current on +5V, from docs/power-budget.md.
MAX_LOAD = 1.35

# Pin functions, typed from the datasheets: {pin number: function}.
IC_PINS = {
    "TPS25921ADR": {"1": "GND", "2": "SS", "3": "ENUV", "4": "IN", "5": "OUT",
                    "6": "~{FLT}", "7": "ILIM", "8": "OVP"},
    "TPS3808G01DBVR": {"1": "~{RESET}", "2": "GND", "3": "~{MR}", "4": "CT",
                       "5": "SENSE", "6": "VDD"},
    "TPS62A02APDDCR": {"1": "EN", "2": "GND", "3": "SW", "4": "VIN", "5": "PG",
                       "6": "FB"},
    "NCP164ASN180T1G": {"1": "IN", "2": "GND", "3": "EN", "4": "PG", "5": "OUT"},
    "NCP164ASN330T1G": {"1": "IN", "2": "GND", "3": "EN", "4": "PG", "5": "OUT"},
    "TPS386596L33DGKR": {"1": "SENSE4", "2": "SENSE3", "3": "SENSE2", "4": "SENSE1",
                         "5": "GND", "6": "~{RESET}", "7": "~{MR}", "8": "VDD"},
    "USBLC6-2SC6": {"1": "I/O1", "2": "GND", "3": "I/O2", "4": "I/O2", "5": "VBUS",
                    "6": "I/O1"},
    "BSS138": {"1": "G", "2": "S", "3": "D"},
    "SM24T1G": {"1": "K", "2": "K", "3": "A"},
    "SMAJ12A": {"1": "K", "2": "A"},
    "MBR0520LT1G": {"1": "K", "2": "A"},
    "BAT54LT1G": {"1": "A", "2": "NC", "3": "K"},
    "W25Q128JVSIQ": {"1": "~{CS}", "2": "DO/IO_{1}", "3": "~{WP}/IO_{2}", "4": "GND",
                     "5": "DI/IO_{0}", "6": "CLK", "7": "~{HOLD}/~{RESET}/IO_{3}",
                     "8": "VCC"},
}

_PREFIX = {"p": 1e-12, "n": 1e-9, "u": 1e-6, "m": 1e-3, "": 1, "k": 1e3, "M": 1e6}


def number(value):
    """'2.21k' -> 2210.0, '100nF' -> 1e-7."""
    match = re.fullmatch(r"([\d.]+)\s*([pnumkM]?)(?:F|H|R)?", value)
    if not match:
        raise ValueError(f"cannot read value {value!r}")
    return float(f"{float(match[1]) * _PREFIX[match[2]]:.9g}")     # 10u is exactly 1e-05


class Part:
    def __init__(self, node):
        self.ref = node.get("ref")
        self.value = node.findtext("value")
        self.footprint = node.findtext("footprint") or ""
        self.fields = {f.get("name"): f.text or "" for f in node.iter("field")}
        source = node.find("libsource")
        self.symbol = (source.get("lib"), source.get("part"))
        self.mpn = self.fields.get("MPN", "")
        self.nets = {}

    def range(self):
        """(lowest, highest) value of a resistor, from its Tolerance field."""
        tolerance = float(self.fields["Tolerance"].rstrip("%")) / 100
        return number(self.value) * (1 - tolerance), number(self.value) * (1 + tolerance)


class Netlist:
    def __init__(self, sch):
        with tempfile.TemporaryDirectory() as tmp:
            out = Path(tmp) / "main.xml"
            subprocess.run([KCLI, "sch", "export", "netlist", "--format", "kicadxml",
                            "-o", str(out), str(sch)], check=True, capture_output=True)
            root = ET.parse(out).getroot()
        self.parts = {c.get("ref"): Part(c) for c in root.find("components")}
        self.nets = {}
        for net in root.find("nets"):
            nodes = {(n.get("ref"), n.get("pin")) for n in net}
            self.nets[net.get("name")] = nodes
            for ref, pin in nodes:
                self.parts[ref].nets[pin] = net.get("name")
        self.pin_names = {
            (p.get("lib"), p.get("part")): {n.get("num"): n.get("name") for n in p.iter("pin")}
            for p in root.find("libparts")}

    def by_mpn(self, mpn):
        return sorted((p for p in self.parts.values() if p.mpn == mpn), key=lambda p: p.ref)

    def between(self, prefix, a, b):
        """Two-pin parts with this reference prefix whose pins are on nets a and b."""
        return [p for p in self.parts.values()
                if re.fullmatch(prefix + r"\d+", p.ref)
                and sorted(p.nets.values()) == sorted((a, b))]

    def one(self, prefix, a, b):
        found = self.between(prefix, a, b)
        if len(found) != 1:
            raise AssertionError(f"expected one {prefix} between {a} and {b}, found "
                                 f"{[p.ref for p in found]}")
        return found[0]

    def farads(self, net, other="GND"):
        return sum(number(c.value) for c in self.between("C", net, other))

    def pin(self, part, function):
        """Net on the pin of `part` with this name in the datasheet."""
        (pin,) = [n for n, name in IC_PINS[part.mpn].items() if name == function]
        return part.nets[pin]

    def divider(self, top_net, sense_net):
        """(lowest, nominal, highest) of (Rtop + Rbottom) / Rbottom."""
        top = self.one("R", top_net, sense_net)
        bottom = self.one("R", sense_net, "GND")
        if len(self.nets[sense_net]) != 3:
            raise AssertionError(f"unexpected parts on {sense_net}: {self.nets[sense_net]}")
        (tl, th), (bl, bh) = top.range(), bottom.range()
        return 1 + tl / bh, 1 + number(top.value) / number(bottom.value), 1 + th / bl


def xu316_pins():
    with (MAIN / "xu316_pins.csv").open(newline="", encoding="ascii") as handle:
        return {row["pin"]: row for row in csv.DictReader(handle)}


class MainPowerTest(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.net = Netlist(SCH)
        cls.xu316 = cls.net.parts["U1"]
        cls.pins = xu316_pins()

    def connected(self, net):
        return {f"{ref}.{pin}" for ref, pin in self.net.nets[net]}

    def unconnected(self, part, pin):
        return part.nets[pin].startswith("unconnected-")

    def xu316_nets(self, name):
        return {self.xu316.nets[p] for p, row in self.pins.items() if row["name"] == name}

    def buck(self, rail):
        """The buck converter whose inductor feeds this rail."""
        found = [(b, l) for b in self.net.by_mpn("TPS62A02APDDCR")
                 for l in self.net.between("L", self.net.pin(b, "SW"), rail)]
        self.assertEqual(len(found), 1, rail)
        return found[0]

    def ldo(self, rail):
        found = [p for m in ("NCP164ASN180T1G", "NCP164ASN330T1G") for p in self.net.by_mpn(m)
                 if self.net.pin(p, "OUT") == rail]
        self.assertEqual(len(found), 1, rail)
        return found[0]

    def only(self, mpn):
        found = self.net.by_mpn(mpn)
        self.assertEqual(len(found), 1, mpn)
        return found[0]

    # --- Files ---------------------------------------------------------------

    def test_schematic_is_up_to_date(self):
        with tempfile.TemporaryDirectory() as tmp:
            fresh = Path(tmp) / "main.kicad_sch"
            gen_schematic.build().write(fresh)
            self.assertEqual(fresh.read_text(encoding="utf-8"),
                             SCH.read_text(encoding="utf-8"),
                             "run python hardware/main/gen_schematic.py")

    def test_project_tables_point_at_the_libraries(self):
        self.assertTrue((MAIN / "main.kicad_pro").is_file())
        for table, target in (("sym-lib-table", "parasample_main.kicad_sym"),
                              ("fp-lib-table", "parasample_main.pretty")):
            tree = _parse((MAIN / table).read_text(encoding="utf-8"))
            libs = {str(_find(lib, "name")[0][1]): str(_find(lib, "uri")[0][1])
                    for lib in _find(tree, "lib")}
            self.assertEqual(set(libs), {"parasample_main"}, table)
            path = Path(libs["parasample_main"].replace("${KIPRJMOD}", str(MAIN)))
            self.assertEqual(path.name, target)
            self.assertTrue(path.exists(), path)

    def test_footprints_exist_and_have_every_connected_pad(self):
        for part in self.net.parts.values():
            library, _, name = part.footprint.partition(":")
            folder = (ROOT / "hardware" / "lib" if library.startswith("parasample")
                      else KICAD_FOOTPRINTS)
            file = folder / f"{library}.pretty" / f"{name}.kicad_mod"
            self.assertTrue(file.is_file(), f"{part.ref}: {part.footprint}")
            pads = {str(pad[1]) for pad in _find(_parse(file.read_text(encoding="utf-8")), "pad")}
            self.assertLessEqual(set(part.nets), pads, f"{part.ref}: {part.footprint}")
            self.assertLessEqual(pads - {""}, set(part.nets), f"{part.ref}: {part.footprint}")

    def test_every_fitted_part_has_an_order_code(self):
        for part in self.net.parts.values():
            if part.ref.startswith("TP") and "TestPoint:" in part.footprint:
                continue                        # bare copper, nothing to buy
            self.assertTrue(part.mpn, part.ref)
            self.assertTrue(part.fields.get("Manufacturer"), part.ref)

    def test_same_order_code_means_same_part(self):
        seen = {}
        for part in self.net.parts.values():
            if part.mpn:
                # The value of a connector is its label on the case.
                key = (part.ref[0] == "J" or part.value, part.footprint)
                self.assertEqual(seen.setdefault(part.mpn, key), key, part.mpn)

    def test_reference_numbers_stay_in_their_block(self):
        fixed = {"U1", "U2", "SW1", *(f"J{n}" for n in range(1, 13))}
        for ref in set(self.net.parts) - fixed:
            self.assertRegex(ref, r"^[A-Z]+[1-5]\d\d$")

    def test_ic_pins_match_the_datasheets(self):
        # The other blocks are in test_main_io.py.
        fitted = {p.mpn for p in self.net.parts.values()
                  if re.fullmatch(r"U2|[UQD][12]\d\d", p.ref)}
        self.assertEqual(fitted, set(IC_PINS))
        for part in self.net.parts.values():
            if part.mpn in IC_PINS:
                self.assertEqual(self.net.pin_names[part.symbol], IC_PINS[part.mpn], part.ref)

    def test_erc_finds_nothing(self):
        with tempfile.TemporaryDirectory() as tmp:
            out = Path(tmp) / "erc.json"
            subprocess.run([KCLI, "sch", "erc", "--severity-all", "--format", "json",
                            "-o", str(out), str(SCH)], check=True, capture_output=True)
            report = json.loads(out.read_text(encoding="utf-8"))
        self.assertEqual([(v["type"], v["description"], [i["description"] for i in v["items"]])
                          for sheet in report["sheets"] for v in sheet["violations"]], [])

    # --- XU316 supplies ------------------------------------------------------

    def test_xu316_supply_pins(self):
        rails = {"VDD": "+0V9", "VDDIOL": "+3V3", "VDDIOR": "+3V3", "VDDIOT": "+3V3",
                 "VDDIOB18": "+1V8", "USB_VDD33": "+3V3", "USB_VDD18": "+1V8",
                 "GND": "GND", "PLL_AGND": "GND", "MIPI_VDD09": "GND", "MIPI_VDD18": "GND"}
        for name, rail in rails.items():
            self.assertEqual(self.xu316_nets(name), {rail}, name)
        counts = Counter(row["name"] for row in self.pins.values())
        self.assertEqual((counts["VDD"], counts["VDDIOB18"]), (15, 2))

    def test_xu316_pins_that_must_stay_open(self):
        used = {str(entry["pin"]) for entry in json.loads((MAIN / "portmap.json").read_text())}
        for pin, row in self.pins.items():
            name = row["name"]
            if (name in ("LV_L_N", "LV_R_N", "LV_T_N", "NC", "USB_ID")
                    or name.startswith(("MIPI_DP", "MIPI_DN"))
                    or row["type"] == "I/O" and name[0] == "X" and pin not in used):
                self.assertTrue(self.unconnected(self.xu316, pin), f"{pin} {name}")
        self.assertTrue(self.unconnected(self.xu316, "55"))

    def test_port_signals_are_on_the_mapped_pins(self):
        for entry in json.loads((MAIN / "portmap.json").read_text()):
            self.assertEqual(self.xu316.nets[str(entry["pin"])], entry["signal"])

    def test_one_100n_per_supply_pin_and_bulk_on_every_rail(self):
        # Supply pins that need their own 100 nF, counted from the netlist.
        for rail in ("+3V3", "+1V8", "+0V9"):
            names = {"+3V3": ("VDDIOL", "VDDIOR", "VDDIOT", "USB_VDD33"),
                     "+1V8": ("VDDIOB18", "USB_VDD18"), "+0V9": ("VDD",)}[rail]
            pins = sum(row["name"] in names for row in self.pins.values())
            if rail == "+3V3":
                pins += 1                                       # flash
            if rail == "+1V8":
                pins += 1                                       # JTAG reference
            small = [c for c in self.net.between("C", rail, "GND") if c.value == "100nF"]
            core = [c for c in small if c.ref.startswith("C2")]
            self.assertEqual(len(core), pins, rail)
            self.assertGreaterEqual(
                sum(number(c.value) for c in self.net.between("C", rail, "GND")
                    if c.ref.startswith("C2") and number(c.value) >= 10e-6), 10e-6, rail)
        for rail in ("+5V", "+3V3A"):
            self.assertTrue(any(number(c.value) >= 10e-6
                                for c in self.net.between("C", rail, "GND")), rail)

    def test_pll_supply_filter(self):
        (net,) = self.xu316_nets("PLL_AVDD")
        ferrite = self.net.one("FB", "+0V9", net)
        self.assertEqual(ferrite.mpn, "BLM18AG601SN1D")      # 600 ohm, 0.38 ohm DC
        self.assertEqual(self.net.one("C", net, "GND").value, "1uF")
        self.assertEqual(len(self.net.nets[net]), 3)

    # --- Clock, boot, debug, USB ---------------------------------------------

    def test_crystal(self):
        (xin,), (xout,) = self.xu316_nets("XIN"), self.xu316_nets("XOUT")
        (crystal,) = [p for p in self.net.parts.values() if p.ref.startswith("Y")]
        self.assertIn(xin, crystal.nets.values())
        (far,) = set(crystal.nets.values()) - {xin}
        self.assertEqual(self.net.one("R", xin, xout).value, "1M")
        self.assertEqual(self.net.one("R", xout, far).value, "680R")
        self.assertEqual(self.net.one("C", xin, "GND").value, "22pF")
        self.assertEqual(self.net.one("C", far, "GND").value, "22pF")
        self.assertEqual([len(self.net.nets[n]) for n in (xin, xout, far)], [4, 3, 3])
        self.assertEqual(crystal.value, "24MHz")

    def test_flash(self):
        flash = self.net.parts["U2"]
        self.assertEqual(flash.mpn, "W25Q128JVSIQ")   # "IQ": quad enable set at the factory
        self.assertEqual(flash.nets, {
            "1": "FLASH_CS_N", "2": "FLASH_IO1", "3": "FLASH_IO2", "4": "GND",
            "5": "FLASH_IO0", "6": "FLASH_SCLK", "7": "FLASH_IO3", "8": "+3V3"})
        self.assertEqual(self.net.one("R", "+3V3", "FLASH_CS_N").value, "4.7k")
        self.assertEqual(len(self.net.nets["FLASH_CS_N"]), 3)
        # No pull-ups on the boot mode pins: only the XU316 and the flash.
        for name in ("FLASH_IO0", "FLASH_IO1", "FLASH_IO2", "FLASH_IO3", "FLASH_SCLK"):
            self.assertEqual({ref for ref, _ in self.net.nets[name]}, {"U1", "U2"}, name)

    def test_jtag_header(self):
        (header,) = [p for p in self.net.parts.values() if p.ref == "J200"]
        self.assertEqual(header.nets, {
            "1": "+1V8", "2": "TMS", "3": "GND", "4": "TCK", "5": "GND",
            "6": "TDO", "7": "GND", "8": "TDI", "9": "GND", "10": "RST_N"})
        for name in ("TMS", "TCK", "TDO", "TDI"):
            self.assertEqual({ref for ref, _ in self.net.nets[name]}, {"U1", "J200"}, name)
            self.assertEqual(self.xu316_nets(name), {name})

    def test_no_3v3_part_touches_a_1v8_pin(self):
        for pin, row in self.pins.items():
            if row["bank"] != "B18" or row["type"] == "PWR":
                continue
            for ref, _ in self.net.nets[self.xu316.nets[pin]]:
                if ref not in ("U1",) and not ref.startswith("U"):
                    self.assertFalse(set(self.net.parts[ref].nets.values())
                                     & {"+3V3", "+3V3A", "+5V", "VBUS"}, f"{row['name']}: {ref}")

    def test_usb_data_goes_through_the_esd_part(self):
        esd, usb = self.net.parts["U107"], self.net.parts["J2"]
        (dp,), (dm,) = self.xu316_nets("USB_DP"), self.xu316_nets("USB_DM")
        self.assertEqual((usb.nets["A6"], usb.nets["A7"]), (usb.nets["B6"], usb.nets["B7"]))
        # Each pair of USBLC6 pins (1-6 and 3-4) is one node inside the part.
        through = {esd.nets["1"]: esd.nets["6"], esd.nets["6"]: esd.nets["1"],
                   esd.nets["3"]: esd.nets["4"], esd.nets["4"]: esd.nets["3"]}
        self.assertEqual(len(through), 4)
        self.assertEqual((through[usb.nets["A6"]], through[usb.nets["A7"]]), (dp, dm))
        self.assertEqual({ref for ref, _ in self.net.nets[dp]}, {"U1", esd.ref})
        self.assertEqual({ref for ref, _ in self.net.nets[dm]}, {"U1", esd.ref})
        for pin in ("A6", "A7"):
            self.assertEqual({ref for ref, _ in self.net.nets[usb.nets[pin]]}, {"J2", esd.ref})
        self.assertEqual((esd.nets["2"], esd.nets["5"]), ("GND", "+5V"))

    def test_usb_connector_power_pins(self):
        usb = self.net.parts["J2"]
        for pin in ("A4", "A9", "B4", "B9"):
            self.assertEqual(usb.nets[pin], "VBUS")
        for pin in ("A1", "A12", "B1", "B12", "SH"):
            self.assertEqual(usb.nets[pin], "GND")
        for pin in ("A8", "B8"):
            self.assertTrue(self.unconnected(usb, pin))

    def test_cc_pins(self):
        """5.1k each; a pass transistor with its gate on +3V3 limits what a faulty
        cable can put on the panel's inputs, and isolates them with +3V3 off."""
        usb, clamp = self.net.parts["J2"], self.only("SM24T1G")
        self.assertEqual(clamp.nets["3"], "GND")
        channels = {(q.nets["1"], q.nets["2"]): q for q in self.net.by_mpn("BSS138")}
        self.assertNotEqual(usb.nets["A5"], usb.nets["B5"])
        for pin, clamp_pin, sense in (("A5", "1", "CC1_SENSE"), ("B5", "2", "CC2_SENSE")):
            cc = usb.nets[pin]
            pulldown = self.net.one("R", cc, "GND")
            self.assertEqual((pulldown.value, pulldown.fields["Tolerance"]), ("5.1k", "1%"))
            self.assertEqual(clamp.nets[clamp_pin], cc)
            pass_fet = channels["+3V3", sense]
            self.net.one("R", cc, pass_fet.nets["3"])
            self.net.one("R", sense, "GND")
            self.assertEqual(len(self.net.nets[cc]), 4)
            self.assertEqual({ref[0] for ref, _ in self.net.nets[sense]}, {"Q", "R", "J"})

    # --- Orientation ---------------------------------------------------------

    def test_every_diode_and_transistor_is_the_right_way_round(self):
        """A reversed D100 shorts USB power; a reversed D102 joins +3V3 to +1V8."""
        diodes = {
            "D100": ("SMAJ12A", {"K": "VBUS", "A": "GND"}),
            "D102": ("MBR0520LT1G", {"K": "+3V3", "A": "+1V8"}),
            "D103": ("BAT54LT1G", {"K": "PG_3V3", "A": "PG_1V8"}),
        }
        fitted = {ref for ref in self.net.parts if re.fullmatch(r"D[12]\d\d", ref)}
        self.assertEqual(fitted, {*diodes, "D101"})
        for ref, (mpn, nets) in diodes.items():
            part = self.net.parts[ref]
            self.assertEqual(part.mpn, mpn)
            self.assertEqual({f: self.net.pin(part, f) for f in nets}, nets, ref)
        # Two cathodes on the CC lines, common anode to ground.
        self.assertEqual(self.net.parts["D101"].nets, {"1": "CC1", "2": "CC2", "3": "GND"})
        transistors = {"Q100": ("BLEED", "GND", "BLEED_R"),
                       "Q101": ("+3V3", "CC1_SENSE", "CC1_FET"),
                       "Q102": ("+3V3", "CC2_SENSE", "CC2_FET")}
        self.assertEqual({p.ref for p in self.net.by_mpn("BSS138") if p.ref[1] == "1"},
                         set(transistors))
        for ref, gate_source_drain in transistors.items():
            part = self.net.parts[ref]
            self.assertEqual(tuple(self.net.pin(part, f) for f in "GSD"), gate_source_drain, ref)

    def test_pad_1_of_two_pin_diodes_is_at_the_cathode_band(self):
        for ref in ("D100", "D102", "D407", "D501"):
            library, _, name = self.net.parts[ref].footprint.partition(":")
            tree = _parse((KICAD_FOOTPRINTS / f"{library}.pretty" / f"{name}.kicad_mod")
                          .read_text(encoding="utf-8"))
            pads = {str(p[1]): float(_find(p, "at")[0][1]) for p in _find(tree, "pad")}
            self.assertLess(pads["1"], pads["2"])
            # The band is an upright silkscreen line beyond pad 1, with none beyond pad 2.
            bars = [float(_find(line, "start")[0][1]) for line in _find(tree, "fp_line")
                    if _find(line, "layer")[0][1] == "F.SilkS"
                    and _find(line, "start")[0][1] == _find(line, "end")[0][1]]
            self.assertTrue(any(x < pads["1"] for x in bars), ref)
            self.assertFalse(any(x > pads["2"] for x in bars), ref)

    def test_clamp_is_the_part_whose_datasheet_was_read(self):
        clamp = self.net.parts["D100"]
        self.assertEqual((clamp.mpn, clamp.fields["Manufacturer"]), ("SMAJ12A", "Bourns"))

    # --- Power input ---------------------------------------------------------

    def test_input_capacitance_and_inrush(self):
        self.assertLessEqual(self.net.farads("VBUS") * 1.2, 10e-6)
        self.assertGreaterEqual(self.net.farads("VBUS"), 1e-6)
        switch = self.only("TPS25921ADR")
        self.assertEqual((self.net.pin(switch, "IN"), self.net.pin(switch, "OUT")),
                         ("VBUS", "+5V"))
        # Only the switch, the clamp and high resistances may load VBUS.
        for ref, _ in self.net.nets["VBUS"]:
            part = self.net.parts[ref]
            if ref.startswith("R"):
                self.assertGreaterEqual(number(part.value), 10e3, ref)
            else:
                self.assertTrue(ref in ("J2", switch.ref) or ref[0] in "CD" or ref[:2] == "TP", ref)
        # dV/dt = gain x Iss / (Css + 70 pF), datasheet maxima; Css -10%, bulk +20%.
        (soft,) = self.net.between("C", self.net.pin(switch, "SS"), "GND")
        slope = 4.92 * 1.2e-6 / (number(soft.value) * 0.9 + 70e-12)
        # Everything that charges with +5V: also behind a ferrite or a few ohms.
        nets, grew = {"+5V"}, True
        while grew:
            more = {n for p in self.net.parts.values() if len(p.nets) == 2
                    and (p.ref.startswith("FB")
                         or p.ref.startswith("R") and number(p.value) <= 47)
                    and nets & set(p.nets.values()) for n in p.nets.values()}
            grew = not more <= nets
            nets |= more
        self.assertEqual(nets, {"+5V", "+5V_A", "AMP_POS"})
        own = sum(self.net.farads(net) for net in nets)
        self.assertLessEqual(own, 45e-6)
        self.assertLess(slope * (own + PANEL_BULK) * 1.2, 0.100)      # one USB unit load

    def test_current_limit(self):
        switch = self.only("TPS25921ADR")
        limit = self.net.one("R", self.net.pin(switch, "ILIM"), "GND")
        self.assertEqual(limit.value, "150k")       # datasheet: 1.43 / 1.57 / 1.70 A
        self.assertLess(MAX_LOAD, 1.43)
        self.assertTrue(self.unconnected(switch, "6"))

    def test_overvoltage_cutoff(self):
        switch = self.only("TPS25921ADR")
        low, _, high = self.net.divider("VBUS", self.net.pin(switch, "OVP"))
        # Above ordinary USB voltages, yet low enough for the panel's LEDs, whose
        # absolute maximum is 5.3 V behind a diode that drops about 0.3 V.
        # The pin may draw or give 100 nA, which shifts the level through the top resistor.
        shift = 100e-9 * 100e3
        self.assertGreaterEqual(1.35 * low - shift, 5.20)
        self.assertLessEqual(1.43 * high + shift, 5.60)

    def test_power_switch_carries_only_control_signals(self):
        switch, efuse = self.net.parts["SW1"], self.only("TPS25921ADR")
        self.assertEqual(switch.mpn, "EG1224")
        self.assertEqual(switch.nets["2"], "GND")   # terminal 2 is the common
        off, on = switch.nets["1"], switch.nets["3"]
        enable = self.net.pin(efuse, "ENUV")
        self.net.one("R", off, enable)
        top, bottom = self.net.one("R", "VBUS", enable), self.net.one("R", enable, "GND")
        series = number(self.net.one("R", off, enable).value)
        # Off: well below the falling threshold even at 20 V. On: above the rising one.
        low = series * number(bottom.value) / (series + number(bottom.value))
        self.assertLess(20 * low / (low + number(top.value)), 1.30)
        self.assertGreater(4.25 * number(bottom.value)
                           / (number(bottom.value) + number(top.value)) * 0.98, 1.42)
        # The other throw releases the +5V discharge transistor.
        (bleed,) = [q for q in self.net.by_mpn("BSS138") if q.nets["1"] == on]
        self.assertEqual(bleed.nets["2"], "GND")
        load = self.net.one("R", "+5V", bleed.nets["3"])
        self.assertEqual(load.value, "100R")
        self.assertLess(5.5 ** 2 / number(load.value), 0.66)         # its power rating
        # Its gate: fully on from 4.5 V, below the 20 V limit even at 20 V.
        pull, hold = self.net.one("R", "VBUS", on), self.net.one("R", on, "GND")
        ratio = number(hold.value) / (number(hold.value) + number(pull.value))
        self.assertGreater(4.5 * ratio * 0.99, 3.0)
        self.assertLess(20 * ratio, 20 * 0.8)

    # --- Regulators ----------------------------------------------------------

    def test_buck_output_voltages(self):
        # XU316 operating limits; feedback reference 0.6 V +/-1.5% over temperature.
        for rail, low_limit, high_limit in (("+3V3", 2.97, 3.60), ("+0V9", 0.855, 0.945)):
            buck, inductor = self.buck(rail)
            low, _, high = self.net.divider(rail, self.net.pin(buck, "FB"))
            self.assertGreater(0.591 * low, low_limit * 1.04, rail)
            self.assertLess(0.609 * high, high_limit * 0.99, rail)
            self.assertEqual(inductor.value, "1uH")
            self.assertEqual((self.net.pin(buck, "VIN"), self.net.pin(buck, "GND")),
                             ("+5V", "GND"))
        self.assertLessEqual(self.net.farads("+3V3"), 47e-6)        # datasheet maximum
        self.assertGreaterEqual(self.net.farads("+0V9"), 44e-6)     # 2 x 22 uF below 1.2 V

    def test_ldos(self):
        one_eight, analog = self.ldo("+1V8"), self.ldo("+3V3A")
        self.assertEqual((one_eight.mpn, analog.mpn), ("NCP164ASN180T1G", "NCP164ASN330T1G"))
        self.assertEqual(self.net.pin(one_eight, "IN"), "+3V3")
        ferrite = self.net.one("FB", "+5V", self.net.pin(analog, "IN"))
        self.assertEqual(ferrite.mpn, "BLM18AG601SN1D")
        self.assertGreaterEqual(self.net.farads(self.net.pin(analog, "IN")), 1e-6)
        # Enough on +1V8 to outlast +0V9 for longer at switch-off (power-budget.md).
        self.assertGreaterEqual(self.net.farads("+1V8"), 23e-6)

    def test_0v9_is_gone_before_1v8_at_switch_off(self):
        """docs/power-budget.md, "Order of events": +0V9 below 0.855 V before +1V8 is below 1.62 V,
        at the worst values of every part, with U103 at half its typical discharge of 76 mA."""
        load = self.net.one("R", "+0V9", "GND")
        self.assertEqual((load.ref, load.value, load.mpn), ("R152", "10R", "RC0805FR-0710RL"))
        self.assertIn("R_0805", load.footprint)
        low, high = load.range()
        top = 0.609 * self.net.divider("+0V9", self.net.pin(self.buck("+0V9")[0], "FB"))[2]
        self.assertLess(top ** 2 / low, 0.75 * float(load.fields["Rating"].rstrip("W")))
        core = high * self.net.farads("+0V9") * 1.2 * math.log((top + 0.038 * high) / (0.855 + 0.038 * high))
        # +1V8: its lowest value, 60 mA of load and the discharge of its own regulator, 260 ohm.
        io = self.net.farads("+1V8") * 0.8 * (1.8 * 0.98 - 1.62) / (0.060 + 1.7 / 260)
        self.assertLess(core * 1.15, io)

    def test_rails_come_up_in_order(self):
        """+5V good -> +3V3 -> +1V8 -> +0V9, each enabled by the one before."""
        monitor = self.only("TPS3808G01DBVR")
        first, _ = self.buck("+3V3")
        last, _ = self.buck("+0V9")
        middle, analog = self.ldo("+1V8"), self.ldo("+3V3A")
        self.assertEqual(self.net.pin(first, "EN"), self.net.pin(monitor, "~{RESET}"))
        self.net.one("R", "+5V", self.net.pin(first, "EN"))
        good_3v3 = self.net.pin(first, "PG")
        self.assertEqual({self.net.pin(middle, "EN"), self.net.pin(analog, "EN")}, {good_3v3})
        self.net.one("R", "+3V3", good_3v3)
        good_1v8 = self.net.pin(middle, "PG")
        self.assertEqual(self.net.pin(last, "EN"), good_1v8)
        self.net.one("R", "+1V8", good_1v8)
        # +3V3 failing also stops +0V9 directly, through a diode from its enable.
        diode = self.only("BAT54LT1G")
        self.assertEqual((diode.nets["1"], diode.nets["3"]), (good_1v8, good_3v3))
        # +1V8 can never stand above +3V3 by more than a Schottky drop.
        clamp = self.net.parts["D102"]
        self.assertEqual((clamp.nets["2"], clamp.nets["1"]), ("+1V8", "+3V3"))

    def test_5v_monitor(self):
        monitor = self.only("TPS3808G01DBVR")
        self.assertEqual(self.net.pin(monitor, "VDD"), "+5V")
        self.assertTrue(self.unconnected(monitor, "4"))              # CT open: 12 to 28 ms
        low, _, high = self.net.divider("+5V", self.net.pin(monitor, "SENSE"))
        # Worst +5V: 4.5 V USB, 0.25 V cable, full load through the 0.135 ohm switch.
        self.assertLess(0.405 * 1.02 * 1.03 * high, 4.5 - 0.25 - MAX_LOAD * 0.135)
        # Trips while the 3.3 V buck can still regulate: 3.35 V plus 1 A x 0.12 ohm.
        self.assertGreater(0.405 * 0.98 * low, 3.35 + 0.12)

    # --- Reset ---------------------------------------------------------------

    def test_reset_is_driven_only_open_drain(self):
        supervisor = self.only("TPS386596L33DGKR")
        self.assertEqual(self.net.pin(supervisor, "~{RESET}"), "RST_N")
        self.assertEqual(self.xu316_nets("RST_N"), {"RST_N"})
        pull = self.net.one("R", "+1V8", "RST_N")
        self.assertGreaterEqual(number(pull.value), 6.5e3)           # datasheet minimum
        others = {ref for ref, _ in self.net.nets["RST_N"]} - {pull.ref, supervisor.ref}
        self.assertEqual({r for r in others if not r.startswith("TP")}, {"U1", "J200"})

    def test_supervisor_watches_every_rail(self):
        supervisor = self.only("TPS386596L33DGKR")
        self.assertEqual(self.net.pin(supervisor, "VDD"), "+5V")
        self.assertEqual(self.net.pin(supervisor, "SENSE1"), "+3V3")
        # Losing +5V resets at once, before any rail has fallen.
        self.assertEqual(self.net.pin(supervisor, "~{MR}"),
                         self.net.pin(self.only("TPS3808G01DBVR"), "~{RESET}"))
        buck_low = {rail: 0.591 * self.net.divider(rail, self.net.pin(self.buck(rail)[0], "FB"))[0]
                    for rail in ("+3V3", "+0V9")}
        rails = {"+3V3": (2.97, buck_low["+3V3"]), "+1V8": (1.62, 1.8 * 0.98),
                 "+0V9": (0.855, buck_low["+0V9"])}
        seen = set()
        for function in ("SENSE2", "SENSE3", "SENSE4"):
            net = self.net.pin(supervisor, function)
            (rail,) = [r for r in rails if self.net.between("R", r, net)]
            seen.add(rail)
            low, _, high = self.net.divider(rail, net)
            minimum, lowest_output = rails[rail]
            # 25 nA of input current through the top resistor shifts the trip point.
            shift = 25e-9 * number(self.net.one("R", rail, net).value)
            self.assertGreaterEqual(0.396 * low - shift, minimum, f"{rail} trips too late")
            self.assertLess(0.414 * high + shift, lowest_output - 0.005,
                            f"{rail} may never release")
        self.assertEqual(seen, set(rails))

    # --- Test points ---------------------------------------------------------

    def test_test_points(self):
        points = Counter(p.nets["1"] for p in self.net.parts.values() if p.ref.startswith("TP"))
        for net in ("VBUS", "+5V", "+3V3", "+1V8", "+0V9", "+3V3A", "RST_N", "MCLK_OUT", "GND"):
            self.assertGreaterEqual(points[net], 1, net)


if __name__ == "__main__":
    unittest.main()
