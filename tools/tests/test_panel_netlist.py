"""Checks the panel schematic through the netlist that kicad-cli exports."""
import json
import math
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
KICAD_PYTHON = os.environ.get("KICAD_PYTHON", str(Path(KCLI).with_name("python.exe")))

J1 = {1: "+5V", 2: "+5V", 3: "GND", 4: "GND", 5: "UART_M2P", 6: "UART_P2M",
      7: "GND", 8: "PANEL_RUN", 9: "SWCLK", 10: "SWDIO", 11: "GND",
      12: "CC1_SENSE", 13: "CC2_SENSE", 14: "PANEL_BOOT", 15: "GND", 16: "GND"}

# What each used GPIO must reach. Pins behind a resistor have their own tests.
GPIO = {0: "J1.6", 2: "J2.7", 3: "J2.6", 4: "J2.5", 5: "J2.3", 6: "J2.4", 28: "J2.8",
        7: "U5.2", 8: "U3.10", 9: "U3.11", 10: "U3.14", 11: "U3.13",
        24: "ENC1.A", 25: "ENC1.B", 26: "ENC1.S1",
        42: "RV1.2", 43: "RV2.2", 44: "RV3.2", 45: "RV4.2"}

# Footprint of every part number, from the makers' package names.
PACKAGES = {
    "61301621121": "Connector_PinHeader_2.54mm:PinHeader_2x08_P2.54mm_Vertical",
    "SM03B-SRSS-TB(LF)(SN)": "Connector_JST:JST_SH_SM03B-SRSS-TB_1x03-1MP_P1.00mm_Horizontal",
    "MSP3222": "parasample:LCDwiki_MSP3222_90.5x55.04mm",
    "SC1510-A4": "Package_DFN_QFN:QFN-80-1EP_10x10mm_P0.4mm_EP3.4x3.4mm",
    "W25Q32JVSSIQ": "Package_SO:SOIC-8_5.3x5.3mm_P1.27mm",              # 208 mil body
    "CD74HC4067M96": "Package_SO:SOIC-24W_7.5x15.4mm_P1.27mm",
    "TLV1117LV33DCYR": "Package_TO_SOT_SMD:SOT-223-3_TabPin2",
    "SN74LV1T125DBVR": "Package_TO_SOT_SMD:SOT-23-5",
    "ABM8-272-T3": "Crystal:Crystal_SMD_Abracon_ABM8G-4Pin_3.2x2.5mm",
    "AOTA-B201610S3R3-101-T": "parasample:L_Abracon_AOTA-B201610S",
    "PTS645SM43SMTR92 LFS": "Button_Switch_SMD:SW_SPST_PTS645Sx43SMTR92",
    "1N4148W-7-F": "Diode_SMD:D_SOD-123",
    "SS26-E3/52T": "Diode_SMD:D_SMB",                                   # DO-214AA
    "150060VS75000": "LED_SMD:LED_0603_1608Metric",
    "SK6812mini-012": "LED_SMD:LED_SK6812MINI_PLCC4_3.5x3.5mm_P1.75mm",
    "WS2812B-2020": "LED_SMD:LED_WS2812B-2020_PLCC4_2.0x2.0mm",
    "RK09D1130C1B": "Potentiometer_THT:Potentiometer_Alps_RK09K_Single_Vertical",
    "EC11E15244G1": "Rotary_Encoder:RotaryEncoder_Alps_EC11E-Switch_Vertical_H20mm",
    "EEE-FK1C101P": "Capacitor_SMD:CP_Elec_6.3x5.8",
    "GRM155R60J475ME47D": "Capacitor_SMD:C_0402_1005Metric",             # GRM15 = 0402
    "GRM188R71H103KA01D": "Capacitor_SMD:C_0603_1608Metric",             # GRM18 = 0603
    "GRM188R71H104KA93D": "Capacitor_SMD:C_0603_1608Metric",
    "GRM1885C1H150JA01D": "Capacitor_SMD:C_0603_1608Metric",
    "GRM21BR61C106KE15L": "Capacitor_SMD:C_0805_2012Metric",             # GRM21 = 0805
    "RC0402FR-0733RL": "Resistor_SMD:R_0402_1005Metric",
    **{f"RC0603FR-07{value}L": "Resistor_SMD:R_0603_1608Metric"
       for value in ("10R", "27R", "100R", "330R", "1K", "10K")},
}

# Header of the screen module, from its size drawing and schematic.
SCREEN_PINS = ["VCC", "GND", "LCD_CS", "LCD_RST", "LCD_RS", "SDI(MOSI)", "SCK", "LED",
               "SDO(MISO)", "CTP_SCL", "CTP_RST", "CTP_SDA", "CTP_INT", "SD_CS"]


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
        for number in range(29, 40):
            with self.subTest(gpio=number):
                pin = self.gpio(number)
                self.assertEqual(self.nodes[self.net[pin]], {pin})
        used = [self.net[self.gpio(n)] for n in range(48) if not 29 <= n < 40]
        self.assertEqual(len(set(used)), 37, "two GPIO share a net")

    def test_series_resistors_at_the_chips(self):
        """Pads, UART input and SWD reach the chips only through a resistor."""
        gpio = {n: self.net[self.gpio(n)] for n in (1, 40, 41)}
        multiplexer = {name: self.net[pin] for pin, name in self.function.items()
                       if pin.startswith("U3.")}
        for value, chip, chip_pins, outside in (
                ("330", gpio[1], {self.gpio(1)}, self.net["J1.5"]),
                ("1k", gpio[40], {self.gpio(40)}, multiplexer["COM"]),
                ("1k", gpio[41], {self.gpio(41)}, self.net["PAD17.2"]),
                ("100", self.u1("SWCLK"), {"U1.33"}, self.net["J1.9"]),
                ("100", self.u1("SWDIO"), {"U1.34"}, self.net["J1.10"])):
            with self.subTest(net=chip):
                self.assertEqual(self.through("R", value, chip), outside)
                resistor, = self.two_pin("R", value, chip, outside)
                own = {p for p in self.nodes[chip] if p.startswith(f"{resistor}.")}
                self.assertEqual(self.nodes[chip], chip_pins | own)
                self.assertIn(self.parts[resistor]["fields"].get("Near"), chip_pins)

    def test_cc_sense_through_10k(self):
        self.assertEqual(self.through("R", "10k", self.net[self.gpio(46)]), "CC1_SENSE")
        self.assertEqual(self.through("R", "10k", self.net[self.gpio(47)]), "CC2_SENSE")

    def test_status_led(self):
        anode = self.through("R", "1k", self.net[self.gpio(27)])
        led = [p for p in self.nodes[anode] if p.startswith("D")]
        self.assertEqual(len(led), 1)
        ref = led[0].split(".")[0]
        self.assertEqual((self.net[f"{ref}.2"], self.net[f"{ref}.1"]), (anode, "GND"))

    def test_screen_header(self):
        self.assertEqual([self.function[f"J2.{n}"] for n in range(1, 15)], SCREEN_PINS)
        self.assertEqual((self.net["J2.1"], self.net["J2.2"]), ("+5V", "GND"))
        # SDO and the touch pins; the module pulls touch SCL and SDA up to 5 V.
        for pin in ("J2.9", "J2.10", "J2.11", "J2.12", "J2.13"):
            self.assertEqual(self.nodes[self.net[pin]], {pin})

    def test_screen_is_off_until_firmware_starts_it(self):
        # The module pulls LED up to 3.3 V through 10k into a BSS138 gate. Off needs
        # less than its lowest threshold, 0.5 V: 1k gives 0.30 V.
        backlight = self.net[self.gpio(28)]
        self.assertEqual(len(self.two_pin("R", "1k", backlight, "GND")), 1)
        self.assertEqual(len(self.nodes[backlight]), 3, "GPIO28, module and pull-down")
        reset = self.net[self.gpio(6)]
        self.assertEqual(len(self.two_pin("R", "10k", reset, "GND")), 1)
        self.assertEqual(len(self.nodes[reset]), 3)

    def test_screen_card_slot_is_deselected(self):
        self.assertEqual(self.through("R", "10k", self.net["J2.14"]), "+3V3")
        self.assertEqual(len(self.nodes[self.net["J2.14"]]), 2)

    def test_screen_supply_capacitors(self):
        for value, count in (("10uF", 2), ("100nF", 1)):
            near = [ref for ref in self.two_pin("C", value, "+5V", "GND")
                    if self.parts[ref]["fields"].get("Near") == "J2.1"]
            self.assertEqual(len(near), count, value)

    def test_swd_header(self):
        self.assertEqual([self.net[f"J3.{n}"] for n in (1, 2, 3)], ["SWCLK", "GND", "SWDIO"])

    def test_usb_to_test_pads(self):
        # RP2350 datasheet, QFN-80: 66 is USB_DM and 67 USB_DP.
        for pin, name in (("U1.67", "USB_DP"), ("U1.66", "USB_DM")):
            self.assertEqual((self.function[pin], self.net[pin]), (name, name))
            self.assertEqual(len(self.nodes[name]), 2, "only the chip and its resistor")
            far = self.through("R", "27", name)
            self.assertEqual(far, f"{name}_PAD")
            point = [p.split(".")[0] for p in self.nodes[far] if p.startswith("TP")]
            self.assertEqual([self.parts[ref]["value"] for ref in point], [far])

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
            with self.subTest(pad=n):
                pin = pins[f"I{n - 1}"]
                resistor, = self.two_pin("R", "1k", self.net[pin], self.net[f"PAD{n}.2"])
                self.assertEqual(len(self.nodes[self.net[pin]]), 2, "only U3 and the 1k")
                self.assertEqual(self.parts[resistor]["fields"].get("Near"), pin)
                # Pad, pull-down and the 1k: the bare electrode touches no chip.
                self.assertEqual({p[0] for p in self.nodes[self.net[f"PAD{n}.2"]]}, {"P", "R"})
                self.assertEqual(len(self.nodes[self.net[f"PAD{n}.2"]]), 3)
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
            self.assertEqual(len(self.two_pin("C", "10nF", self.net[f"ENC1.{pin}"], "GND")), 1)

    # --- LEDs ---------------------------------------------------------------

    def test_led_chain_order(self):
        self.assertEqual([self.net[f"U5.{n}"] for n in (1, 3, 5)], ["GND", "GND", "+5V_LED"])
        self.assertEqual(self.through("R", "330", self.net["U5.4"]), self.net["LED1.3"])
        for n in range(1, 50):
            with self.subTest(led=n):
                names = [self.function[f"LED{n}.{p}"] for p in range(1, 5)]
                self.assertEqual(names, ["DOUT", "VSS", "DIN", "VDD"])
                self.assertEqual((self.net[f"LED{n}.2"], self.net[f"LED{n}.4"]),
                                 ("GND", "+5V_LED"))
                self.assertIn("SK6812MINI" if n <= 17 else "WS2812B-2020",
                              self.parts[f"LED{n}"]["footprint"])
                if n < 49:
                    self.assertEqual(self.nodes[self.net[f"LED{n}.1"]],
                                     {f"LED{n}.1", f"LED{n + 1}.3"})
        self.assertEqual(self.nodes[self.net["LED49.1"]], {"LED49.1"})

    def test_led_supply_is_behind_the_diode(self):
        """+5V can reach 5.55 V, the LEDs stand 5.3 V: everything of theirs is on +5V_LED."""
        loads = {"U5.5"} | {f"LED{n}.4" for n in range(1, 50)}
        capacitors = {f"{ref}.{pin}" for ref, part in self.parts.items() for pin in (1, 2)
                      if ref[0] == "C" and self.net[f"{ref}.{pin}"] != "GND" and loads
                      & set((part["fields"].get("Decouples", "") + " "
                             + part["fields"].get("Near", "")).split())}
        self.assertEqual(sorted(self.parts[pin.split(".")[0]]["value"] for pin in capacitors),
                         ["100nF"] * 50 + ["10uF"] * 4)
        diode, = [pin for pin in self.nodes["+5V_LED"] if pin.startswith("D")]
        probe, = [pin for pin in self.nodes["+5V_LED"] if pin.startswith("TP")]
        self.assertEqual(self.nodes["+5V_LED"], loads | capacitors | {diode, probe})

    def test_led_supply_parts(self):
        """SS24 would leave the LEDs above 5.3 V; the AHCT buffer needs 4.5 V."""
        for ref, value, mpn, maker in (
                ("D34", "SS26", "SS26-E3/52T", "Vishay"),
                ("U5", "74LV1T125", "SN74LV1T125DBVR", "Texas Instruments")):
            part = self.parts[ref]
            self.assertEqual((part["value"], part["fields"].get("MPN"),
                              part["fields"].get("Manufacturer")), (value, mpn, maker))
        # DBV package, TI SCLS745D table 5-1: 1 /OE, 2 A, 3 GND, 4 Y, 5 VCC
        self.assertEqual([self.kind[f"U5.{n}"] for n in range(1, 6)],
                         ["input", "input", "power_in", "tri_state", "power_in"])
        self.assertEqual((self.function["U5.3"], self.function["U5.5"]), ("GND", "VCC"))
        self.assertEqual((self.net["U5.1"], self.net["U5.2"]), ("GND", self.net[self.gpio(7)]))

    def test_one_diode_feeds_the_leds(self):
        self.assertEqual((self.function["D34.2"], self.net["D34.2"]), ("A", "+5V"))
        self.assertEqual((self.function["D34.1"], self.net["D34.1"]), ("K", "+5V_LED"))
        # Every other part on the net ends at ground or is a load, so there is no way round.
        reach = defaultdict(set)
        for pin, net in self.net.items():
            reach[pin.split(".")[0]].add(net)
        bridges = {ref for ref, nets in reach.items() if "+5V_LED" in nets
                   and not re.match(r"(LED|U)\d", ref) and nets - {"+5V_LED", "GND"}}
        self.assertEqual(bridges, {"D34"})
        self.assertEqual([ref for ref, nets in reach.items() if {"+5V", "+5V_LED"} <= nets],
                         ["D34"])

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
        # Figures 3 and 4 of Raspberry Pi's guide: the dot, at pad 1, is on +1V1.
        self.assertEqual((self.net["L1.1"], self.net["L1.2"]), (core, self.u1("VREG_LX")))
        self.assertEqual((core, self.function["U1.63"]), ("+1V1", "VREG_LX"))
        self.assertEqual(self.u1("VREG_FB"), core)
        self.assertEqual(self.u1("VREG_VIN"), "+3V3")
        self.assertEqual(self.u1("VREG_PGND"), "GND")
        avdd = self.u1("VREG_AVDD")
        self.assertEqual(self.through("R", "33", avdd), "+3V3")
        for net in (avdd, "+3V3"):
            self.assertEqual(len(self.two_pin("C", "4.7uF", net, "GND")), 1, net)
        # RP2350 datasheet 6.3.8.1: one at the inductor, one at the DVDD pin on the
        # opposite edge of the package, away from the inductor.
        near = [self.parts[ref]["fields"].get("Near")
                for ref in self.two_pin("C", "4.7uF", core, "GND")]
        self.assertEqual(sorted(near), ["L1.1", "U1.32"])
        self.assertEqual(self.function["U1.32"], "DVDD")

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
            ("J", 3), ("Y", 1), ("L", 1), ("H", 8), ("D", 34)) for n in range(1, count + 1)}
        others = {r for r in self.parts if not re.match(r"(R|C|TP)\d", r)}
        self.assertEqual(others, expected)
        self.assertIn("RP2350B", self.parts["U1"]["value"])
        for n in range(1, 18):
            size = 24 if n < 17 else 19
            self.assertEqual(self.parts[f"PAD{n}"]["footprint"], f"parasample:ForcePad_{size}mm")
        for n in range(1, 9):
            self.assertIn("3.2mm_M3", self.parts[f"H{n}"]["footprint"])

    def test_test_points(self):
        for net in ("+5V", "+5V_LED", "+3V3", self.u1("ADC_AVDD"), self.u1("DVDD"), "GND",
                    "UART_M2P", "UART_P2M", self.net["LED1.3"]):
            self.assertTrue(any(p.startswith("TP") for p in self.nodes[net]), net)

    def test_fitted_parts_have_part_numbers(self):
        for ref, part in self.parts.items():
            if not re.match(r"(PAD|TP|H)\d", ref):
                with self.subTest(ref=ref):
                    self.assertTrue(part["fields"].get("MPN"))
                    self.assertTrue(part["fields"].get("Manufacturer"))

    def test_footprint_belongs_to_part_number(self):
        for ref, part in self.parts.items():
            if part["fields"].get("MPN"):
                with self.subTest(ref=ref):
                    lands = PACKAGES[part["fields"]["MPN"]]
                    if ref in ("C22", "C23"):       # 0402 with room for VREG_LX between the lands
                        self.assertEqual(lands, "Capacitor_SMD:C_0402_1005Metric")
                        lands = "parasample:C_0402_RP2350_Regulator"
                    self.assertEqual(part["footprint"], lands)
        self.assertEqual({p["fields"]["MPN"] for p in self.parts.values()
                          if p["fields"].get("MPN")}, set(PACKAGES))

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


class ProjectFootprints(unittest.TestCase):
    def tree(self, name):
        return _parse(footprint_file(f"parasample:{name}").read_text(encoding="utf-8"))

    def test_library_matches_generator(self):
        library = ROOT / "hardware" / "lib" / "parasample.pretty"
        with tempfile.TemporaryDirectory() as folder:
            subprocess.run([sys.executable, str(library.parent / "gen_footprints.py"), folder],
                           check=True, capture_output=True, text=True, cwd=ROOT)
            fresh, kept = ({p.name: p.read_text(encoding="utf-8") for p in Path(d).iterdir()}
                           for d in (folder, library))
        self.assertEqual(sorted(fresh), sorted(kept))
        for name in fresh:
            self.assertTrue(fresh[name] == kept[name], f"{name}: run gen_footprints.py")

    def test_screen_position(self):
        """LCD wiki's MSP3222 size drawing V1.0, turned so that its lower edge is right.

        The drawing measures from the module's left (or right) and top edges, seen
        from the front. Turning it left puts its left edge at the bottom.
        """
        def turned(from_left, from_top):
            return round(from_top - 90.5 / 2, 4), round(55.04 / 2 - from_left, 4)

        tree = self.tree("LCDwiki_MSP3222_90.5x55.04mm")
        self.assertEqual(symbol_pins("LCDwiki_MSP3222"),
                         {str(n): name for n, name in enumerate(SCREEN_PINS, 1)})
        pads, holes = {}, {}
        for pad in _find(tree, "pad"):
            place = tuple(float(v) for v in _first(pad, "at")[1:3])
            if str(pad[1]):
                pads[str(pad[1])] = place
            else:
                holes[place] = float(_first(pad, "drill")[1])
        self.assertEqual(pads, {str(n): turned(11.01 + 2.54 * (n - 1), 90.5 - 2)
                                for n in range(1, 15)})
        self.assertEqual((pads["1"], pads["14"]), ((43.25, 16.51), (43.25, -16.51)))
        self.assertEqual(holes, {turned(x, y): 3.2 for x in (3, 3 + 49.04) for y in (3, 3 + 84.5)})
        boxes = set()
        for box in _find(tree, "fp_rect"):
            if str(_first(box, "layer")[1]) == "F.Fab":
                boxes.add(tuple(float(v) for v in
                                _first(box, "start")[1:3] + _first(box, "end")[1:3]))
        self.assertIn((-45.25, -27.52, 45.25, 27.52), boxes)
        (x0, y1), (x1, y0) = turned(3.22, 9.89), turned(3.22 + 48.6, 9.89 + 64.8)
        self.assertIn((x0, y0, x1, y1), boxes, "lit area")

    def test_screen_holes_are_kept_clear(self):
        """Room on both sides for a 7 mm washer, screw head or spacer at each screen hole."""
        radius = 3.5
        tree = self.tree("LCDwiki_MSP3222_90.5x55.04mm")
        areas = defaultdict(list)          # (layer, banned thing) -> polygons
        for zone in _find(tree, "zone"):
            layers = _first(zone, "layer") or _first(zone, "layers")
            points = [tuple(float(v) for v in p[1:3])
                      for p in _find(_first(_first(zone, "polygon"), "pts"), "xy")]
            for rule in _first(zone, "keepout")[1:]:
                if str(rule[1]) == "not_allowed":
                    for layer in layers[1:]:
                        areas[str(layer), str(rule[0])].append(points)
        self.assertEqual(set(areas), {("B.Cu", "footprints")} | {
            (layer, thing) for layer in ("F.Cu", "B.Cu")
            for thing in ("tracks", "vias", "copperpour")})
        pads, holes = [], []
        for pad in _find(tree, "pad"):
            place = tuple(float(v) for v in _first(pad, "at")[1:3])
            (pads if str(pad[1]) else holes).append(place)
        self.assertEqual((len(pads), len(holes)), (14, 4))
        turns = [2 * math.pi * n / 90 for n in range(90)]
        for key, polygons in areas.items():
            for x, y in holes:
                for reach in (1.7, 2.6, radius - 0.01):
                    for a in turns:
                        spot = (x + reach * math.cos(a), y + reach * math.sin(a))
                        self.assertTrue(any(inside(spot, p) for p in polygons), (key, spot))
            for x, y in pads:              # the header keeps its pads and room for tracks
                for a in turns:
                    spot = (x + 2 * math.cos(a), y + 2 * math.sin(a))
                    self.assertFalse(any(inside(spot, p) for p in polygons), (key, spot))

    def test_inductor_dot_is_beside_pad_1(self):
        tree = self.tree("L_Abracon_AOTA-B201610S")
        pads = {str(p[1]): float(_first(p, "at")[1]) for p in _find(tree, "pad")}
        self.assertEqual(pads, {"1": -0.8, "2": 0.8})
        dots = [c for c in _find(tree, "fp_circle") if str(_first(c, "layer")[1]) == "F.SilkS"]
        self.assertEqual(len(dots), 1)
        self.assertLess(float(_first(dots[0], "center")[1]), -1.2)      # clear of the pad

    def test_electrodes(self):
        for size in (24, 19):
            with self.subTest(size=size):
                path = footprint_file(f"parasample:ForcePad_{size}mm")
                self.assertNotIn("Paste", path.read_text(encoding="utf-8"))
                combs = electrode_boxes(self.tree(f"ForcePad_{size}mm"))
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

    def test_rule_areas_cover_the_bare_fingers(self):
        """No foreign copper where the solder mask is open; only the buses take a track."""
        for size in (24, 19):
            edge = size / 2
            tree = self.tree(f"ForcePad_{size}mm")
            banned = defaultdict(list)     # "tracks" -> rectangles
            for zone in _find(tree, "zone"):
                self.assertEqual(str(_first(zone, "layer")[1]), "F.Cu")
                points = [tuple(float(v) for v in p[1:3])
                          for p in _find(_first(_first(zone, "polygon"), "pts"), "xy")]
                xs, ys = zip(*points)
                self.assertEqual(len(set(points)), 4)
                self.assertEqual((len(set(xs)), len(set(ys))), (2, 2), "not a rectangle")
                for rule in _first(zone, "keepout")[1:]:
                    if str(rule[1]) == "not_allowed":
                        banned[str(rule[0])].append((min(xs), min(ys), max(xs), max(ys)))
            self.assertEqual(set(banned), {"tracks", "vias", "copperpour"})
            buses = [max((b for b in boxes if b[2] - b[0] < 0.6), key=lambda b: abs(b[0] + b[2]))
                     for boxes in electrode_boxes(tree).values()]
            self.assertEqual(sorted(b[0] for b in buses), [-edge, edge - 0.5])
            steps = [n / 5 + 0.01 for n in range(-5 * size, 5 * size)]
            for x in steps:
                for y in steps:
                    reach = max(abs(x), abs(y))
                    bare = 3.75 < reach < edge + 0.1
                    outside = reach < 3.75 or reach > edge + 0.25
                    beside_bus = any(b[1] < y < b[3] and (x < b[2] if b[0] < 0 else x > b[0])
                                     for b in buses)
                    found = {rule for rule, boxes in banned.items()
                             if any(b[0] < x < b[2] and b[1] < y < b[3] for b in boxes)}
                    if bare:
                        want = {"vias", "copperpour"} | (set() if beside_bus else {"tracks"})
                        self.assertEqual(found, want, (size, x, y))
                    elif outside:
                        self.assertEqual(found, set(), (size, x, y))

    def test_drc_enforces_the_rule_areas(self):
        with tempfile.TemporaryDirectory() as folder:
            board, report = Path(folder) / "pads.kicad_pcb", Path(folder) / "drc.json"
            made = subprocess.run(
                [KICAD_PYTHON, str(Path(__file__).with_name("pad_board.py")), str(board),
                 str(FOOTPRINTS)], check=True, capture_output=True, text=True)
            ids = json.loads(made.stdout.splitlines()[-1])
            subprocess.run([KCLI, "pcb", "drc", "--format", "json", "--severity-all",
                            "-o", str(report), str(board)],
                           check=True, capture_output=True, text=True)
            violations = json.loads(report.read_text(encoding="utf-8"))["violations"]
        found = defaultdict(set)           # item id -> violation types
        for violation in violations:
            for item in violation["items"]:
                found[item["uuid"]].add(violation["type"])
        for name, item in ids["bad"].items():
            with self.subTest(bad=name):
                self.assertIn("items_not_allowed", found[item])
        for name, item in ids["good"].items():
            with self.subTest(good=name):  # loose ends are the scratch board's own
                self.assertLessEqual(found[item], {"track_dangling", "via_dangling"})


def symbol_pins(name):
    library = _parse((ROOT / "hardware/lib/parasample.kicad_sym").read_text(encoding="utf-8"))
    symbol, = [s for s in _find(library, "symbol") if str(s[1]) == name]
    return {str(_first(pin, "number")[1]): str(_first(pin, "name")[1])
            for unit in _find(symbol, "symbol") for pin in _find(unit, "pin")}


def electrode_boxes(tree):
    """Pad number -> copper rectangles (x0, y0, x1, y1) of a force pad."""
    combs = {}
    for pad in _find(tree, "pad"):
        x, y = (float(v) for v in _first(pad, "at")[1:3])
        combs[str(pad[1])] = [
            tuple(o + float(v) for o, v in zip(
                (x, y, x, y), _first(r, "start")[1:3] + _first(r, "end")[1:3]))
            for r in _find(_first(pad, "primitives"), "gr_rect")]
    return combs


def inside(point, polygon):
    """Even-odd test: is the point within the polygon?"""
    x, y = point
    hit = False
    for (x0, y0), (x1, y1) in zip(polygon, polygon[1:] + polygon[:1]):
        if (y0 > y) != (y1 > y) and x < x0 + (y - y0) * (x1 - x0) / (y1 - y0):
            hit = not hit
    return hit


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
