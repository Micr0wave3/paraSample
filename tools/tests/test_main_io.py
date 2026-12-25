"""Checks the memory, audio, MIDI and panel link blocks of the main board schematic.

Connections are read from the netlist that KiCad exports from the committed
main.kicad_sch, never from the generator. ERC cannot see two swapped bidirectional
pins, so every pin of these blocks is compared with its datasheet function here.
"""
import json
import re
import unittest
from collections import Counter

from tools.kisch import _find, _parse
from tools.tests import test_main_power as power
from tools.tests.test_main_power import KICAD_FOOTPRINTS, MAIN, ROOT, Netlist, number

PANEL = ROOT / "hardware" / "panel" / "panel.kicad_sch"

PULL_DOWN = 54e-6        # XU316: highest current of a pin's own pull-down, in reset
CODEC_FULL_SCALE = 0.5   # Vrms at an input of the TLV320AIC3204, common mode 0.9 V

# Pin functions, typed from the datasheets: {order code: {pin number: function}}.
IC_PINS = {
    "APS6404L-3SQR-SN": {"1": "CE", "2": "SIO1", "3": "SIO2", "4": "VSS", "5": "SIO0",
                         "6": "SCLK", "7": "SIO3", "8": "VDD"},
    "TPS2553DBVR": {"1": "IN", "2": "GND", "3": "EN", "4": "FAULT", "5": "ILIM", "6": "OUT"},
    "USBLC6-4SC6": {"1": "I/O1", "2": "GND", "3": "I/O2", "4": "I/O3", "5": "VBUS",
                    "6": "I/O4"},
    "USBLC6-2SC6": {"1": "I/O1", "2": "GND", "3": "I/O2", "4": "I/O2", "5": "VBUS",
                    "6": "I/O1"},
    "PCM5102APWR": {"1": "CPVDD", "2": "CAPP", "3": "CPGND", "4": "CAPM", "5": "VNEG",
                    "6": "OUTL", "7": "OUTR", "8": "AVDD", "9": "AGND", "10": "DEMP",
                    "11": "FLT", "12": "SCK", "13": "BCK", "14": "DIN", "15": "LRCK",
                    "16": "FMT", "17": "XSMT", "18": "LDOO", "19": "DGND", "20": "DVDD"},
    "TLV320AIC3204IRHBR": {
        "1": "MCLK", "2": "BCLK", "3": "WCLK", "4": "DIN/MFP1", "5": "DOUT/MFP2",
        "6": "IOVDD", "7": "IOVSS", "8": "SCLK/MFP3", "9": "SCL/SS", "10": "SDA/MOSI",
        "11": "MISO/MFP4", "12": "SPI_SELECT", "13": "IN1_L", "14": "IN1_R", "15": "IN2_L",
        "16": "IN2_R", "17": "AVSS", "18": "REF", "19": "MICBIAS", "20": "IN3_L",
        "21": "IN3_R", "22": "LOL", "23": "LOR", "24": "AVDD", "25": "HPL",
        "26": "LDOIN/HPVDD", "27": "HPR", "28": "DVSS", "29": "DVDD", "30": "LDO_SELECT",
        "31": "RESET", "32": "GPIO/MFP5", "33": "EP"},
    "AQW212S": {"1": "A1", "2": "K1", "3": "A2", "4": "K2", "5": "OUT2B", "6": "OUT2A",
                "7": "OUT1B", "8": "OUT1A"},
    "OPA1678IDR": {"1": "OUT A", "2": "-IN A", "3": "+IN A", "4": "V-", "5": "+IN B",
                   "6": "-IN B", "7": "OUT B", "8": "V+"},
    "TPS60403DBVR": {"1": "OUT", "2": "IN", "3": "CFLY-", "4": "GND", "5": "CFLY+"},
    "TS5A3159DBVR": {"1": "NO", "2": "GND", "3": "NC", "4": "COM", "5": "V+", "6": "IN"},
    "SN74LVC1G17DBVR": {"1": "N.C.", "2": "A", "3": "GND", "4": "Y", "5": "VCC"},
    "SN74LVC1G07DBVR": {"1": "N.C.", "2": "A", "3": "GND", "4": "Y", "5": "VCC"},
    "H11L1SR2M": {"1": "ANODE", "2": "CATHODE", "3": "N.C.", "4": "VO", "5": "GND",
                  "6": "VCC"},
    "BSS138": {"1": "G", "2": "S", "3": "D"},
    "TPD2E007DCKR": {"1": "IO1", "2": "IO2", "3": "GND"},
    "BAT54CLT1G": {"1": "A1", "2": "A2", "3": "K"},
    "1N4148W-7-F": {"1": "K", "2": "A"},
    "MBR0520LT1G": {"1": "K", "2": "A"},
}
# KiCad's names for the same functions, where they are spelled differently.
KICAD_NAMES = {
    "SO/SIO1": "SIO1", "SI/SIO0": "SIO0", "C_{FLY-}": "CFLY-", "C_{FLY+}": "CFLY+",
    "NC": "N.C.",
}
# Contacts of J12 by card signal, from the Hirose DM3AT drawing.
CARD_PINS = {"CARD_D2": "1", "CARD_D3": "2", "CARD_CMD": "3", "CARD_CLK": "5",
             "CARD_D0": "7", "CARD_D1": "8"}
RAILS = {"GND", "+5V", "+3V3", "+3V3A", "+1V8", "+0V9", "VBUS"}
JACK_35 = "SJ1-3535NG"
JACK_635 = "NRJ6HF"


class MainIoTest(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.net = Netlist(power.SCH)
        cls.xu316 = cls.net.parts["U1"]
        cls.pins = power.xu316_pins()
        entries = json.loads((MAIN / "portmap.json").read_text(encoding="utf-8"))
        cls.ports = {entry["signal"]: entry for entry in entries}

    # --- Reading the netlist --------------------------------------------------

    def pin(self, part, function):
        (found,) = [n for n, name in IC_PINS[part.mpn].items() if name == function]
        return part.nets[found]

    def pinned(self, part, **nets):
        """The named functions of `part` are on these nets."""
        self.assertEqual({f: self.pin(part, f) for f in nets}, nets, part.ref)

    def on(self, net):
        return [self.net.parts[ref] for ref in sorted({ref for ref, _ in self.net.nets[net]})]

    def is_open(self, part, function):
        self.assertTrue(self.pin(part, function).startswith("unconnected-"),
                        f"{part.ref} {function}")

    def owner(self, mpn, net):
        """The one part with this order code that touches `net`."""
        found = [p for p in self.net.by_mpn(mpn) if net in p.nets.values()]
        self.assertEqual(len(found), 1, f"{mpn} on {net}")
        return found[0]

    def far(self, prefix, net):
        """{net at the other end: part} of the two-pin parts on `net`."""
        found = {}
        for part in self.on(net):
            if re.fullmatch(prefix + r"\d+", part.ref) and len(part.nets) == 2:
                (other,) = set(part.nets.values()) - {net}
                self.assertNotIn(other, found, f"two {prefix} from {net} to {other}")
                found[other] = part
        return found

    def through(self, prefix, net):
        """(part, net behind it) of the only series part on `net`."""
        found = {n: p for n, p in self.far(prefix, net).items() if n not in RAILS}
        self.assertEqual(len(found), 1, f"series {prefix} on {net}: {found}")
        ((other, part),) = found.items()
        return part, other

    def ohms(self, a, b):
        return number(self.net.one("R", a, b).value)

    def jack(self, ref, mpn):
        part = self.net.parts[ref]
        self.assertEqual(part.mpn, mpn, ref)
        return part

    def only_on(self, net, *refs):
        """Nothing but these parts, and test points, on `net`."""
        self.assertEqual({p.ref for p in self.on(net) if not p.ref.startswith("TP")},
                         set(refs), net)

    # --- Parts ----------------------------------------------------------------

    def test_references_and_pin_tables(self):
        blocks = {p.ref: p for p in self.net.parts.values() if re.search(r"[345]\d\d$", p.ref)}
        connectors = {f"J{n}" for n in range(1, 13)}
        self.assertLessEqual(connectors, set(self.net.parts))
        fitted = {p.mpn for p in blocks.values() if p.ref[0] in "UQD"}
        self.assertEqual(fitted, set(IC_PINS))
        for part in blocks.values():
            if part.mpn in IC_PINS:
                expected = IC_PINS[part.mpn]
                names = self.net.pin_names[part.symbol]
                self.assertEqual(set(names), set(expected), part.ref)
                for pin, name in names.items():
                    name = KICAD_NAMES.get(name, name).replace("~{", "").replace("}", "")
                    if name and part.mpn not in ("OPA1678IDR", "TPD2E007DCKR"):
                        self.assertEqual(name, expected[pin], f"{part.ref} pin {pin}")

    def test_connectors(self):
        self.assertEqual({r: self.net.parts[r].mpn for r in ("J1", "J12")},
                         {"J1": "61301621021", "J12": "DM3AT-SF-PEJM5"})
        for n in range(3, 6):
            self.jack(f"J{n}", JACK_35)
        for n in range(6, 12):
            self.jack(f"J{n}", JACK_635)

    def test_small_jack_is_narrow_and_reaches_through_the_rear_wall(self):
        library, _, name = self.net.parts["J3"].footprint.partition(":")
        tree = _parse((KICAD_FOOTPRINTS / f"{library}.pretty" / f"{name}.kicad_mod")
                      .read_text(encoding="utf-8"))
        points = [tuple(map(float, _find(line, end)[0][1:3])) for line in _find(tree, "fp_line")
                  if _find(line, "layer")[0][1] == "F.Fab" for end in ("start", "end")]
        xs, ys = zip(*points)
        self.assertLess(max(xs) - min(xs), 12)
        nose, face = sorted(set(ys))[:2]
        self.assertGreaterEqual(face - nose, 2.8)

    def test_added_capacitance_on_the_supplies(self):
        for rail in ("+3V3", "+5V"):
            added = sum(number(c.value) for c in self.net.between("C", rail, "GND")
                        if c.ref[1] in "345")
            self.assertLessEqual(added, 10e-6, rail)

    # --- PSRAM ----------------------------------------------------------------

    def test_psram_data(self):
        """Each chip holds one whole 4-bit port, bit n of the port on SIOn."""
        chips = self.net.by_mpn("APS6404L-3SQR-SN")
        self.assertEqual(len(chips), 4)
        by_net = {net: pin for pin, net in self.xu316.nets.items()}
        selects = {}
        for chip in chips:
            ports = {self.pins[by_net[self.pin(chip, f"SIO{n}")]]["port4"] for n in range(4)}
            port = {p[:-1] for p in ports}
            self.assertEqual(len(port), 1, f"{chip.ref} spans two ports")
            for n in range(4):
                pin = self.pins[by_net[self.pin(chip, f"SIO{n}")]]
                self.assertEqual(pin["port4"][-1], str(n), f"{chip.ref} SIO{n}")
                self.assertTrue(pin["name"].startswith("X1D"))
            selects.setdefault(self.pin(chip, "CE"), set()).update(port)
        self.assertEqual(selects, {"PSRAM_CSA_N": {"4E", "4F"}, "PSRAM_CSB_N": {"4E", "4F"}})
        for bit in range(8):
            net = f"PSRAM_D{bit}"
            self.assertEqual(len(self.net.nets[net]), 3, net)      # XU316 and one chip a pair

    def test_psram_order_of_bits(self):
        first = [self.net.parts[r] for r in ("U300", "U302")]
        second = [self.net.parts[r] for r in ("U301", "U303")]
        for chip in first:
            self.pinned(chip, SIO0="PSRAM_D0", SIO1="PSRAM_D1", SIO2="PSRAM_D6",
                        SIO3="PSRAM_D7")
        for chip in second:
            self.pinned(chip, SIO0="PSRAM_D2", SIO1="PSRAM_D3", SIO2="PSRAM_D4",
                        SIO3="PSRAM_D5")

    def test_psram_clock_select_and_supply(self):
        chips = self.net.by_mpn("APS6404L-3SQR-SN")
        series, clock = self.through("R", "PSRAM_CLK")
        self.assertEqual(series.value, "33R")
        self.only_on("PSRAM_CLK", "U1", series.ref)
        self.only_on(clock, series.ref, *(c.ref for c in chips))
        for chip in chips:
            self.pinned(chip, SCLK=clock, VDD="+3V3", VSS="GND")
        for net in ("PSRAM_CSA_N", "PSRAM_CSB_N"):
            pull = self.net.one("R", "+3V3", net)
            # CE must follow VDD within 200 mV while the XU316 is in reset.
            self.assertLessEqual(number(pull.value) * 1.01 * PULL_DOWN, 0.2, net)
            self.only_on(net, "U1", pull.ref,
                         *(c.ref for c in chips if self.pin(c, "CE") == net))
        caps = Counter(c.value for c in self.net.between("C", "+3V3", "GND") if c.ref[1] == "3")
        self.assertEqual(caps, {"1uF": 4, "100nF": 5})     # one for the card switch

    # --- Card -----------------------------------------------------------------

    def test_card_lines(self):
        slot, supply = self.net.parts["J12"], self.net.parts["J12"].nets["4"]
        for signal, contact in CARD_PINS.items():
            series, line = self.through("R", signal)
            self.assertEqual((series.value, line), ("33R", slot.nets[contact]), signal)
            self.only_on(signal, "U1", series.ref)
            pulls = {series.ref}
            if signal != "CARD_CLK":
                # The specification asks for 10k to 100k. To the switched supply, so
                # that a card without power is not fed through its data lines.
                pull = self.net.one("R", supply, line)
                self.assertEqual(pull.value, "10k", signal)
                pulls.add(pull.ref)
            self.only_on(line, "J12", self.owner("USBLC6-4SC6", line).ref, *pulls)

    def test_card_detect(self):
        slot = self.net.parts["J12"]
        self.assertEqual({slot.nets["9"], slot.nets["10"]}, {"GND", "CARD_DETECT_N"})
        self.assertEqual(self.net.one("R", "+3V3", "CARD_DETECT_N").value, "10k")
        self.owner("USBLC6-4SC6", "CARD_DETECT_N")
        self.assertEqual((slot.nets["6"], slot.nets["SH"]), ("GND", "GND"))

    def test_card_supply(self):
        (switch,) = self.net.by_mpn("TPS2553DBVR")
        rail = self.net.parts["J12"].nets["4"]
        self.assertNotIn(rail, RAILS)
        self.pinned(switch, IN="+3V3", OUT=rail, GND="GND", EN="CARD_POWER_EN")
        # Off until the firmware asks for it.
        self.assertEqual(self.ohms("CARD_POWER_EN", "GND"), 100e3)
        self.only_on("CARD_POWER_EN", "U1", switch.ref,
                     self.net.one("R", "CARD_POWER_EN", "GND").ref)
        limit = self.net.one("R", self.pin(switch, "ILIM"), "GND")
        self.assertEqual(limit.value, "49.9k")        # datasheet: 475 / 520 / 565 mA
        self.assertGreaterEqual(self.net.farads(rail), 10e-6)
        self.assertEqual(self.ohms(rail, "GND"), 1e3)       # empties it for a restart
        # Fault output: open drain, low when active. On the XU316's own IO supply.
        self.pinned(switch, FAULT="CARD_FAULT_N")
        pull = self.net.one("R", "+3V3", "CARD_FAULT_N")
        self.assertGreater(3.26 - PULL_DOWN * number(pull.value) * 1.01, 2.2)
        self.assertLess(3.37 / number(pull.value), 1e-3)
        self.only_on("CARD_FAULT_N", "U1", switch.ref, pull.ref)
        # No other way from a board supply to the card.
        for part in self.on(rail):
            if len(part.nets) == 2:
                self.assertFalse(set(part.nets.values()) & (RAILS - {"GND"}), part.ref)

    # --- Clocks and I2S -------------------------------------------------------

    def test_master_clock(self):
        targets = self.far("R", "MCLK_OUT")
        self.assertEqual({r.value for r in targets.values()}, {"33R"})
        self.assertEqual(len(targets), 2)
        self.assertIn("MCLK_IN", targets)
        self.only_on("MCLK_IN", "U1", targets["MCLK_IN"].ref)
        (converters,) = set(targets) - {"MCLK_IN"}
        dac, codec = self.dac(), self.codec()
        self.pinned(dac, SCK=converters)
        self.pinned(codec, MCLK=converters)
        self.only_on(converters, targets[converters].ref, dac.ref, codec.ref)
        self.only_on("MCLK_OUT", "U1", *(r.ref for r in targets.values()))

    def test_i2s_lines(self):
        dac, codec = self.dac(), self.codec()
        for signal, ends in (
                ("I2S_BCLK", ((dac, "BCK"), (codec, "BCLK"))),
                ("I2S_LRCLK", ((dac, "LRCK"), (codec, "WCLK"))),
                ("I2S_DAC_MAIN", ((dac, "DIN"),)),
                ("I2S_DAC_PHONES", ((codec, "DIN/MFP1"),)),
                ("I2S_ADC", ((codec, "DOUT/MFP2"),))):
            series, line = self.through("R", signal)
            self.assertEqual(series.value, "33R", signal)
            for part, function in ends:
                self.assertEqual(self.pin(part, function), line, signal)
            self.only_on(line, series.ref, *(part.ref for part, _ in ends))
            self.only_on(signal, "U1", series.ref)

    # --- Main DAC and line outputs --------------------------------------------

    def dac(self):
        (part,) = self.net.by_mpn("PCM5102APWR")
        return part

    def codec(self):
        (part,) = self.net.by_mpn("TLV320AIC3204IRHBR")
        return part

    def test_main_dac(self):
        dac = self.dac()
        self.pinned(dac, CPVDD="+3V3A", AVDD="+3V3A", DVDD="+3V3", CPGND="GND", AGND="GND",
                    DGND="GND", FMT="GND", FLT="GND", DEMP="GND", XSMT="DAC_UNMUTE")
        self.assertEqual(self.net.one("C", self.pin(dac, "CAPP"), self.pin(dac, "CAPM")).value,
                         "2.2uF")
        self.assertEqual(self.net.one("C", self.pin(dac, "VNEG"), "GND").value, "2.2uF")
        self.assertGreaterEqual(self.net.farads(self.pin(dac, "LDOO")), 100e-9)

    def test_outputs_are_muted_until_the_firmware_says_so(self):
        pull = self.net.one("R", "DAC_UNMUTE", "GND")
        self.assertLessEqual(number(pull.value), 10e3)
        relays = self.net.by_mpn("AQW212S")
        self.assertEqual(len(relays), 2)
        sinks = {self.pin(r, k) for r in relays for k in ("K1", "K2")}
        self.assertEqual(len(sinks), 1)
        (sink,) = sinks
        driver = self.owner("BSS138", sink)
        self.pinned(driver, G="DAC_UNMUTE", S="GND", D=sink)
        self.only_on(sink, driver.ref, *(r.ref for r in relays))
        self.only_on("DAC_UNMUTE", "U1", pull.ref, driver.ref, self.dac().ref)
        for relay in relays:
            for anode in ("A1", "A2"):
                series = self.net.one("R", "+3V3", self.pin(relay, anode))
                self.assertEqual(series.fields["Tolerance"], "1%")
                # Highest LED voltage 1.5 V at 50 mA, transistor 0.1 V. It needs 3 mA.
                current = (3.26 - 1.5 - 0.1) / (number(series.value) * 1.01)
                self.assertGreater(current, 3.0e-3)
                self.assertLess((3.37 - 1.0) / (number(series.value) * 0.99), 25e-3)

    def switched(self, net):
        """(relay, net on the other side) of the output contact on `net`."""
        relay = self.owner("AQW212S", net)
        pairs = {}
        for a, b in (("OUT1A", "OUT1B"), ("OUT2A", "OUT2B")):
            a, b = self.pin(relay, a), self.pin(relay, b)
            pairs.update({a: b, b: a})
        self.assertEqual(len(pairs), 4)
        return pairs[net]

    def test_line_outputs(self):
        for ref, output in (("J11", "OUTL"), ("J10", "OUTR")):
            jack = self.jack(ref, JACK_635)
            source = self.pin(self.dac(), output)
            series, filtered = self.through("R", source)
            self.assertEqual(series.value, "470R")
            self.assertEqual(self.net.one("C", filtered, "GND").value, "2.2nF")
            tip = self.switched(filtered)
            self.assertEqual(jack.nets["T"], tip)
            # Impedance balanced: the ring sees the same parts, to ground.
            self.assertEqual(self.net.one("R", jack.nets["R"], "GND").value, "470R")
            self.assertEqual(self.net.one("C", jack.nets["R"], "GND").value, "2.2nF")
            self.assertEqual(jack.nets["S"], "GND")
            self.assertGreaterEqual(self.ohms(tip, "GND"), 47e3)      # holds the jack at 0 V

    # --- Supplies of both converters ------------------------------------------

    def test_digital_pins_never_outlast_their_io_supply(self):
        """+3V3A falls later than +3V3 at switch-off. The codec's digital inputs may
        stand 0.3 V above IOVDD at most, so nothing may hold one up from +3V3A."""
        for part, supply, functions in (
                (self.codec(), "IOVDD", ("MCLK", "BCLK", "WCLK", "DIN/MFP1", "DOUT/MFP2",
                                         "SCLK/MFP3", "SCL/SS", "SDA/MOSI", "MISO/MFP4",
                                         "SPI_SELECT", "LDO_SELECT", "RESET", "GPIO/MFP5")),
                (self.dac(), "DVDD", ("SCK", "BCK", "DIN", "LRCK", "XSMT", "FMT", "FLT",
                                      "DEMP"))):
            own = self.pin(part, supply)
            self.assertEqual(own, "+3V3")       # which also supplies the XU316's outputs
            for function in functions:
                seen, todo = set(), {self.pin(part, function)}
                while todo:
                    net = todo.pop()
                    seen.add(net)
                    if net not in RAILS and not net.startswith("unconnected-"):
                        todo |= set(self.far("R", net)) - seen
                self.assertLessEqual(seen & (RAILS | {"+5V_A"}), {own, "GND"},
                                     f"{part.ref} {function}")

    def test_bypass_capacitors(self):
        """100 nF and a larger one for each supply pin of the audio block."""
        dac, codec = self.dac(), self.codec()
        (switch,) = self.net.by_mpn("TS5A3159DBVR")
        (pump,) = self.net.by_mpn("TPS60403DBVR")
        buffer = self.owner("SN74LVC1G17DBVR", "PHONES_DETECT")
        needs = {}
        for part, function, *values in (
                (dac, "CPVDD", "100nF", "10uF"), (dac, "AVDD", "100nF", "10uF"),
                (dac, "DVDD", "100nF", "1uF"), (codec, "LDOIN/HPVDD", "100nF", "10uF"),
                (codec, "IOVDD", "100nF", "1uF"), (codec, "AVDD", "100nF", "10uF"),
                (codec, "DVDD", "100nF", "10uF"), (switch, "V+", "100nF"),
                (buffer, "VCC", "100nF"), (pump, "IN", "1uF")):
            needs.setdefault(self.pin(part, function), Counter()).update(values)
        for net, expected in needs.items():
            fitted = Counter(c.value for c in self.net.between("C", net, "GND")
                             if c.ref[1] == "4")
            self.assertEqual(fitted, expected, net)

    # --- Codec ----------------------------------------------------------------

    def test_codec_supplies_and_control(self):
        codec = self.codec()
        self.pinned(codec, **{
            "IOVDD": "+3V3", "LDOIN/HPVDD": "+3V3A", "LDO_SELECT": "+3V3", "IOVSS": "GND",
            "DVSS": "GND", "AVSS": "GND", "EP": "GND", "SPI_SELECT": "GND",
            "SCLK/MFP3": "GND", "SCL/SS": "I2C_SCL", "SDA/MOSI": "I2C_SDA",
            "RESET": "CODEC_RESET_N"})
        for function in ("MISO/MFP4", "MICBIAS", "LOL", "LOR", "GPIO/MFP5"):
            self.is_open(codec, function)
        # AVDD and DVDD come from regulators inside the codec: never a board supply.
        for function in ("AVDD", "DVDD"):
            net = self.pin(codec, function)
            self.assertNotIn(net, RAILS)
            self.assertGreaterEqual(self.net.farads(net), 10e-6, function)
        self.assertEqual(self.net.farads(self.pin(codec, "REF")), 10e-6)
        self.assertLessEqual(self.ohms("CODEC_RESET_N", "GND"), 100e3)
        for net in ("I2C_SCL", "I2C_SDA"):
            pull = self.net.one("R", "+3V3", net)
            self.assertLessEqual(number(pull.value), 4.7e3)
            self.only_on(net, "U1", codec.ref, pull.ref)

    def test_headphones(self):
        codec = self.codec()
        small, large = self.jack("J5", JACK_35), self.jack("J6", JACK_635)
        for function, contact in (("HPL", "T"), ("HPR", "R")):
            output = self.pin(codec, function)
            (cap,) = [p for p in self.on(output) if p.ref.startswith("C")]
            self.assertEqual((cap.symbol[1], cap.value), ("C_Polarized", "220uF"))
            self.assertEqual(cap.nets["1"], output)      # the codec side is 1.65 V higher
            after = cap.nets["2"]
            # Charges the capacitor before the relay closes.
            self.assertEqual(self.ohms(after, "GND"), 1e3)
            end = self.switched(after)
            self.assertEqual((small.nets[contact], large.nets[contact]), (end, end))
            self.assertEqual(self.ohms(end, "GND"), 10e3)
        self.assertEqual((small.nets["S"], large.nets["S"]), ("GND", "GND"))

    def test_headphone_detection(self):
        """Either jack in use drives PHONES_DETECT high."""
        small, large = self.net.parts["J5"], self.net.parts["J6"]
        buffer = self.owner("SN74LVC1G17DBVR", "PHONES_DETECT")
        self.pinned(buffer, Y="PHONES_DETECT", VCC="+3V3", GND="GND")
        either = self.pin(buffer, "A")
        diodes = self.owner("BAT54CLT1G", either)
        self.pinned(diodes, K=either)
        down = self.ohms(either, "GND")
        # 6.35 mm: the sleeve's own contact opens. 3.5 mm: the tip's own contact opens.
        self.assertEqual(self.ohms("+3V3", large.nets["SN"]), 100e3)
        self.assertEqual(self.ohms("+3V3", small.nets["TN"]), 100e3)
        series, filtered = self.through("R", small.nets["TN"])
        self.assertGreaterEqual(number(series.value) * self.net.farads(filtered), 0.05)
        self.assertEqual({self.pin(diodes, "A1"), self.pin(diodes, "A2")},
                         {filtered, large.nets["SN"]})
        source = 100e3 + number(series.value)
        # Schmitt thresholds at 3.0 V scaled to the highest +3V3: 1.92 V and 0.89 V.
        self.assertGreater((3.26 - 0.3) * down / (down + source), 1.92 * 3.37 / 3.0)
        self.assertLess(3.37 * 10e3 / 110e3 + 0.12, 0.89)

    # --- Inputs ---------------------------------------------------------------

    def codec_input(self, function):
        """The net behind the coupling capacitor of a codec input."""
        net = self.pin(self.codec(), function)
        cap, before = self.through("C", net)
        self.assertEqual(cap.value, "1uF")
        self.only_on(net, cap.ref, self.codec().ref)
        return before

    def test_line_inputs_take_two_volts(self):
        for ref, function in (("J9", "IN1_L"), ("J8", "IN1_R")):
            jack = self.jack(ref, JACK_635)
            node = self.codec_input(function)
            top, bottom = self.net.one("R", jack.nets["T"], node), self.net.one("R", node, "GND")
            (tl, _), (_, bh) = top.range(), bottom.range()
            level = 2.0 * bh / (bh + tl)
            self.assertLess(level, CODEC_FULL_SCALE * 0.95, ref)
            self.assertGreater(level, CODEC_FULL_SCALE * 0.7, ref)
            self.assertGreaterEqual(number(top.value), 10e3)
            self.assertEqual({jack.nets[c] for c in ("R", "S", "TN")}, {"GND"}, ref)

    def test_unused_codec_inputs(self):
        codec = self.codec()
        nets = {self.pin(codec, f) for f in ("IN2_R", "IN3_L", "IN3_R")}
        self.assertEqual(len(nets), 1)
        (net,) = nets
        self.assertEqual(self.net.one("C", net, "GND").value, "100nF")

    def test_mic_and_guitar_input(self):
        jack = self.jack("J7", JACK_635)
        self.assertEqual({jack.nets[c] for c in ("R", "S", "TN")}, {"GND"})
        (amp,) = self.net.by_mpn("OPA1678IDR")
        series, limited = self.through("R", jack.nets["T"])
        self.assertLessEqual(number(series.value), 1e3)
        coupling, high = self.through("C", limited)
        self.assertEqual((self.pin(amp, "+IN A"), self.pin(amp, "+IN B")), (high, high))
        self.assertEqual(self.ohms(high, "GND"), 1e6)           # load on the guitar
        self.assertLess(1 / (6.28 * 1e6 * number(coupling.value)), 5)
        # A: guitar, gain 1. B: microphone.
        guitar, mic = self.pin(amp, "OUT A"), self.pin(amp, "OUT B")
        self.assertEqual(self.pin(amp, "-IN A"), guitar)
        feedback = self.pin(amp, "-IN B")
        legs = {n: r for n, r in self.far("R", feedback).items() if n != mic}
        ((to_ground, ground_leg),) = legs.items()
        gain = 1 + self.ohms(mic, feedback) / number(ground_leg.value)
        self.assertTrue(40 < gain < 55, gain)
        self.assertLess(1 / (6.28 * number(ground_leg.value) * self.net.farads(to_ground)), 20)
        # Each output through a divider to its side of the switch.
        (switch,) = self.net.by_mpn("TS5A3159DBVR")
        self.pinned(switch, IN="INPUT_SELECT", **{"V+": "+3V3A"}, GND="GND")
        middle = set()
        for source, contact in ((guitar, "NC"), (mic, "NO")):
            leg = self.pin(switch, contact)
            cap, divided = self.through("C", leg)
            self.assertEqual(cap.value, "1uF")
            ratio = self.ohms(divided, "GND") / (
                self.ohms(divided, "GND") + self.ohms(source, divided))
            # The amplifier's 4.2 V stays within half the switch's supply.
            self.assertLess(4.4 * ratio, 1.6, contact)
            (bias,) = set(self.far("R", leg))
            middle.add(bias)
        self.assertEqual(len(middle), 1)
        (bias,) = middle
        self.assertEqual(self.ohms("+3V3A", bias), self.ohms(bias, "GND"))
        self.assertEqual(self.pin(switch, "COM"), self.codec_input("IN2_L"))
        # Guitar unless the firmware selects the microphone.
        self.assertLessEqual(self.ohms("INPUT_SELECT", "GND"), 100e3)

    def test_amplifier_supplies(self):
        (amp,) = self.net.by_mpn("OPA1678IDR")
        (pump,) = self.net.by_mpn("TPS60403DBVR")
        plus, minus = self.pin(amp, "V+"), self.pin(amp, "V-")
        self.pinned(pump, IN="+3V3", GND="GND")
        self.assertEqual(self.net.one("R", "+5V_A", plus).value, "10R")
        self.assertEqual(self.net.one("R", self.pin(pump, "OUT"), minus).value, "10R")
        self.assertEqual(self.net.one("C", self.pin(pump, "CFLY+"), self.pin(pump, "CFLY-"))
                         .value, "1uF")
        self.assertGreaterEqual(self.net.farads(self.pin(pump, "OUT")), 1e-6)
        for net in (plus, minus):
            self.assertGreaterEqual(self.net.farads(net), 10e-6)

    def test_negative_supply_is_held_at_ground_while_the_pump_is_off(self):
        """+5V is there before and after +3V3. The amplifier then pushes current into the
        pump's output, which stands 0.3 V above ground at most."""
        (pump,) = self.net.by_mpn("TPS60403DBVR")
        output = self.pin(pump, "OUT")
        self.pinned(self.owner("MBR0520LT1G", output), A=output, K="GND")

    def test_no_phantom_power(self):
        for ref in ("J7", "J8", "J9"):
            for net in set(self.net.parts[ref].nets.values()) - {"GND"}:
                self.assertFalse(set(self.far("R", net)) & (RAILS - {"GND"}), f"{ref} {net}")

    # --- MIDI -----------------------------------------------------------------

    def test_midi_in(self):
        """Type A: ring is DIN 4, the source; tip is DIN 5, the sink."""
        jack = self.jack("J3", JACK_35)
        opto = self.owner("H11L1SR2M", "MIDI_RX")
        self.assertEqual(self.net.one("R", jack.nets["R"], self.pin(opto, "ANODE")).value, "220R")
        self.assertEqual(self.pin(opto, "CATHODE"), jack.nets["T"])
        diode = self.owner("1N4148W-7-F", jack.nets["T"])
        self.pinned(diode, K=self.pin(opto, "ANODE"), A=self.pin(opto, "CATHODE"))
        self.pinned(opto, VCC="+3V3", GND="GND", VO="MIDI_RX")
        pull = self.net.one("R", "+3V3", "MIDI_RX")
        self.assertEqual(pull.value, "1k")
        self.only_on("MIDI_RX", "U1", opto.ref, pull.ref)

    def test_midi_in_is_isolated(self):
        """No part but the optocoupler joins the input to the board, except a
        capacitor from the shield to ground."""
        jack, (opto,) = self.net.parts["J3"], self.net.by_mpn("H11L1SR2M")
        shield = jack.nets["S"]
        self.assertNotEqual(shield, "GND")
        island, todo, crossing = set(), {n for n in jack.nets.values()
                                         if not n.startswith("unconnected-")}, []
        while todo:
            net = todo.pop()
            island.add(net)
            for part in self.on(net):
                if part is opto:
                    self.assertTrue({p for p, n in part.nets.items() if n == net} <= {"1", "2"})
                elif part.ref.startswith("C"):
                    crossing.append((part.value, set(part.nets.values())))
                else:
                    todo |= {n for n in part.nets.values()
                             if n not in island and not n.startswith("unconnected-")}
        self.assertFalse(island & (RAILS | set(self.xu316.nets.values())))
        self.assertEqual(crossing, [("100nF", {shield, "GND"})])

    def test_midi_out(self):
        jack = self.jack("J4", JACK_35)
        source = self.net.one("R", "+3V3", jack.nets["R"])
        self.assertEqual(source.value, "33R")
        # A mono plug shorts ring to sleeve for good. CA-033 asks for 0.5 W.
        rating = float(source.fields["Rating"].rstrip("W"))
        self.assertGreaterEqual(rating, 0.5)
        self.assertGreater(rating, 1.5 * 3.37 ** 2 / (33 * 0.95))
        sink, driven = [(r, n) for n, r in self.far("R", jack.nets["T"]).items()][0]
        self.assertEqual(sink.value, "10R")
        # Open drain: drives no current into a tip that a wrong plug shorts to ground.
        buffer = self.owner("SN74LVC1G07DBVR", "MIDI_TX")
        self.pinned(buffer, A="MIDI_TX", Y=driven, VCC="+3V3", GND="GND")
        self.only_on(driven, buffer.ref, sink.ref)
        self.assertEqual(jack.nets["S"], "GND")
        # High, which is idle, while the XU316 is in reset.
        pull = self.net.one("R", "+3V3", "MIDI_TX")
        self.assertGreater(3.26 - PULL_DOWN * number(pull.value) * 1.01, 2.2)

    # --- Panel link -----------------------------------------------------------

    def test_panel_connector_equals_the_panels(self):
        panel, main = Netlist(PANEL).parts["J1"], self.net.parts["J1"]
        self.assertEqual(set(panel.nets), {str(n) for n in range(1, 17)})
        # Nets that carry another name here, because a part stands between.
        renamed = {"UART_P2M": "PANEL_UART_TX", "PANEL_RUN": "PANEL_RUN_N",
                   "PANEL_BOOT": "PANEL_BOOT_N"}
        self.assertEqual({p: renamed.get(n, n) for p, n in panel.nets.items()}, main.nets)

    def test_panel_uart(self):
        self.only_on("UART_M2P", "U1", "J1")
        buffer = self.owner("SN74LVC1G17DBVR", "UART_P2M")      # input stands 5.5 V unpowered
        self.pinned(buffer, A=self.net.parts["J1"].nets["6"], Y="UART_P2M", VCC="+3V3",
                    GND="GND")
        pull = self.net.one("R", "+3V3", self.pin(buffer, "A"))
        self.assertGreaterEqual(number(pull.value), 47e3)
        self.only_on("UART_P2M", "U1", buffer.ref)

    def test_panel_reset_and_boot_are_open_drain(self):
        for signal, pin in (("PANEL_RUN", "8"), ("PANEL_BOOT", "14")):
            fet = self.owner("BSS138", signal)
            self.pinned(fet, G=signal, S="GND", D=self.net.parts["J1"].nets[pin])
            hold = self.net.one("R", signal, "GND")
            self.assertEqual(hold.value, "100k")
            self.only_on(signal, "U1", fet.ref, hold.ref)
            self.only_on(self.pin(fet, "D"), fet.ref, "J1")

    def test_spare_signals_reach_test_points(self):
        for net in ("SPARE_OUT0", "SPARE_OUT1", "SPARE_IN1", "SWCLK", "SWDIO"):
            self.assertTrue(any(p.ref.startswith("TP") for p in self.on(net)), net)

    # --- Static electricity ---------------------------------------------------

    def test_every_outside_contact_has_esd_protection(self):
        for n in range(3, 12):
            jack = self.net.parts[f"J{n}"]
            shield = jack.nets["S"]
            for contact in ("T", "R"):
                net = jack.nets[contact]
                if net == "GND":
                    continue
                if jack.ref == "J4":
                    esd = self.owner("USBLC6-2SC6", net)
                    self.pinned(esd, GND="GND", VBUS="+5V")
                    self.assertEqual((esd.nets["1"], esd.nets["3"]),
                                     (esd.nets["6"], esd.nets["4"]))
                else:
                    self.pinned(self.owner("TPD2E007DCKR", net), GND=shield)
        for esd in self.net.by_mpn("USBLC6-4SC6"):
            self.pinned(esd, GND="GND", VBUS="+5V")


if __name__ == "__main__":
    unittest.main()
