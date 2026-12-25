"""Checks the XU316 port map and the main board's symbol and footprint libraries.

PLAN and CODEC_PINS are transcriptions made independently of the generators:
PLAN from the port map table of the main board plan, CODEC_PINS from the Pin
Functions table of TI datasheet SLOS602E.
"""
import csv
import json
import os
import subprocess
import tempfile
import unittest
from collections import defaultdict
from pathlib import Path

from hardware.main import gen_footprint, gen_portmap, gen_symbols
from tools.kisch import KICAD_SYMBOLS, _find, _first, _parse

ROOT = Path(__file__).resolve().parents[2]
MAIN = ROOT / "hardware" / "main"
LIB = ROOT / "hardware" / "lib"
SYMBOLS = LIB / "parasample_main.kicad_sym"
PRETTY = LIB / "parasample_main.pretty"
FOOTPRINT = "TQFP-128-1EP_14x14mm_P0.4mm_EP4.7mm"
KCLI = os.environ.get("KCLI", "C:/Program Files/KiCad/10.0/bin/kicad-cli.exe")

# (tile, port): signals from bit 0 upwards, and their direction seen from the XU316.
PLAN = {
    (0, "1B"): (["FLASH_CS_N"], "out"),
    (0, "1C"): (["FLASH_SCLK"], "out"),
    (0, "4B"): (["FLASH_IO0", "FLASH_IO1", "FLASH_IO2", "FLASH_IO3"], "bidir"),
    (0, "1D"): (["MCLK_IN"], "in"),
    (0, "1L"): (["I2C_SCL"], "bidir"),
    (0, "1M"): (["I2C_SDA"], "bidir"),
    (0, "1N"): (["UART_M2P"], "out"),
    (0, "1O"): (["UART_P2M"], "in"),
    (0, "1A"): (["MIDI_RX"], "in"),
    (0, "1P"): (["MIDI_TX"], "out"),
    (0, "4E"): (["PANEL_RUN", "PANEL_BOOT", "SPARE_OUT0", "SPARE_OUT1"], "out"),
    (0, "4F"): (["CARD_DETECT_N", "PHONES_DETECT", "CARD_FAULT_N", "SPARE_IN1"], "in"),
    (1, "1B"): (["I2S_LRCLK"], "out"),
    (1, "1C"): (["I2S_BCLK"], "out"),
    (1, "1D"): (["MCLK_OUT"], "out"),
    (1, "1P"): (["I2S_DAC_MAIN"], "out"),
    (1, "1O"): (["I2S_DAC_PHONES"], "out"),
    (1, "1N"): (["I2S_ADC"], "in"),
    (1, "1G"): (["CARD_CLK"], "out"),
    (1, "1F"): (["CARD_CMD"], "bidir"),
    (1, "4C"): (["CARD_D0", "CARD_D1", "CARD_D2", "CARD_D3"], "bidir"),
    (1, "1I"): (["PSRAM_CLK"], "out"),
    (1, "1K"): (["PSRAM_CSA_N"], "out"),
    (1, "1L"): (["PSRAM_CSB_N"], "out"),
    (1, "8C"): ([f"PSRAM_D{n}" for n in range(8)], "bidir"),
    (1, "4D"): (["DAC_UNMUTE", "CODEC_RESET_N", "CARD_POWER_EN", "INPUT_SELECT"], "out"),
}

# Ports the USB PHY takes on its tile (datasheet PDF page 26).
USB_PORTS = {"1E", "1F", "1H", "1I", "1J", "1K", "8A", "8B"}

CODEC_PINS = dict(enumerate((
    "MCLK BCLK WCLK DIN/MFP1 DOUT/MFP2 IOVDD IOVSS SCLK/MFP3 SCL/SS SDA/MOSI "
    "MISO/MFP4 SPI_SELECT IN1_L IN1_R IN2_L IN2_R AVSS REF MICBIAS IN3_L IN3_R "
    "LOL LOR AVDD HPL LDOIN/HPVDD HPR DVSS DVDD LDO_SELECT ~{RESET} GPIO/MFP5 "
    "EP").split(), 1))

# Types from the same table. The two DI pins that also drive (I2C data, clock
# and interrupt outputs) are bidirectional; the exposed pad is a ground pin.
CODEC_TYPES = {
    "input": {1, 4, 8, 9, 12, 13, 14, 15, 16, 20, 21, 30, 31},
    "output": {5, 11, 19, 22, 23, 25, 27},
    "bidirectional": {2, 3, 10, 32},
    "power_in": {6, 7, 17, 24, 26, 28, 29, 33},
    "passive": {18},
}

# GPIOs on the 1.8 V domain (docs/xu316-hardware-notes.md, section 0).
GPIO_1V8 = {"X0D12", "X0D13", "X0D22", "X0D23", "X1D12", "X1D23"}


def csv_rows():
    with (MAIN / "xu316_pins.csv").open(newline="", encoding="ascii") as handle:
        return {int(row["pin"]): row for row in csv.DictReader(handle)}


def portmap():
    return json.loads((MAIN / "portmap.json").read_text(encoding="utf-8"))


def port_names(row):
    """Ports of a CSV row without the bit: {"4B", "8A", ...}."""
    return {row[c][:2] for c in ("port1", "port4", "port8", "port16", "port32") if row[c]}


class PortMapTest(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.rows = csv_rows()
        cls.entries = portmap()

    def test_json_is_current(self):
        self.assertEqual((MAIN / "portmap.json").read_text(encoding="utf-8"),
                         gen_portmap.render())

    def test_matches_the_plan(self):
        expected = {(tile, port, bit): (signal, direction)
                    for (tile, port), (signals, direction) in PLAN.items()
                    for bit, signal in enumerate(signals)}
        got = {(e["tile"], e["port"], e["bit"]): (e["signal"], e["dir"])
               for e in self.entries}
        self.assertEqual(got, expected)
        self.assertEqual(len(got), len(self.entries))

    def test_every_pin_agrees_with_the_csv(self):
        for e in self.entries:
            row = self.rows[e["pin"]]
            self.assertEqual(row["name"], e["gpio"], e["signal"])
            self.assertEqual(row["name"][:2], f"X{e['tile']}", e["signal"])
            self.assertEqual(row["port" + e["port"][0]], f"{e['port']}{e['bit']}",
                             e["signal"])

    def test_no_pin_or_signal_used_twice(self):
        for key in ("pin", "gpio", "signal"):
            values = [e[key] for e in self.entries]
            self.assertEqual(len(values), len(set(values)), key)

    def test_only_3v3_banks(self):
        for e in self.entries:
            self.assertIn(self.rows[e["pin"]]["bank"], ("L", "R", "T"), e["signal"])

    def test_usb_ports_on_tile_0_are_left_alone(self):
        for e in self.entries:
            if e["tile"] == 0 and e["port"] != "4B":
                self.assertEqual(port_names(self.rows[e["pin"]]) & USB_PORTS, set(),
                                 e["signal"])

    def test_one_direction_per_port(self):
        directions = defaultdict(set)
        for e in self.entries:
            directions[e["tile"], e["port"]].add(e["dir"])
        for port, found in directions.items():
            self.assertEqual(len(found), 1, port)


class SymbolTest(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.rows = csv_rows()
        tree = _parse(SYMBOLS.read_text(encoding="utf-8"))
        cls.symbols = {str(s[1]): s for s in _find(tree, "symbol")}

    def pins(self, name):
        """{number: (name, electrical type, unit)}, failing on repeated numbers."""
        pins = {}
        for unit in _find(self.symbols[name], "symbol"):
            for pin in _find(unit, "pin"):
                number = int(_first(pin, "number")[1])
                self.assertNotIn(number, pins)
                pins[number] = (str(_first(pin, "name")[1]), str(pin[1]),
                                int(unit[1].rsplit("_", 2)[1]))
        return pins

    def test_library_is_current(self):
        self.assertEqual(SYMBOLS.read_text(encoding="utf-8"), gen_symbols.render())

    def test_xu316_pins_equal_the_csv(self):
        pins = self.pins("XU316-1024-TQ128")
        self.assertEqual(sorted(pins), list(range(1, 130)))
        for number, row in self.rows.items():
            name, kind, _ = pins[number]
            self.assertEqual(name.split("/")[0], row["name"])
            expected = {"PWR": "power_in", "GND": "power_in", "NC": "no_connect",
                        "Input": "input", "Output": "output",
                        "I/O": "bidirectional"}[row["type"]]
            self.assertEqual(kind, expected, row["name"])

    def test_xu316_names_carry_the_ports(self):
        pins = self.pins("XU316-1024-TQ128")
        self.assertEqual(pins[23][0], "X1D11/1D")
        self.assertEqual(pins[127][0], "X0D04/4B0/8A2")
        self.assertEqual(pins[5][0], "VDD")

    def test_xu316_names_mark_the_1v8_gpios(self):
        names = [name for name, _, _ in self.pins("XU316-1024-TQ128").values()]
        marked = {name.split("/")[0] for name in names if name.endswith("/1V8")}
        self.assertEqual(marked, GPIO_1V8)

    def test_xu316_units_group_the_pins(self):
        pins = self.pins("XU316-1024-TQ128")
        units = defaultdict(set)
        for name, _, unit in pins.values():
            units[unit].add(name.split("/")[0])
        self.assertEqual(len(units), 6)
        self.assertTrue({"VDD", "GND", "VDDIOL", "PLL_AVDD"} <= units[1])
        self.assertTrue(all(n.startswith("X0D") for n in units[2]))
        self.assertTrue(all(n.startswith("X1D") for n in units[3]))
        self.assertTrue({"USB_DP", "USB_DM"} <= units[4])
        self.assertEqual(units[5], {"TCK", "TMS", "TDI", "TDO", "RST_N"})
        self.assertTrue({"XIN", "XOUT"} <= units[6])

    def test_codec_pins_equal_the_datasheet(self):
        pins = self.pins("TLV320AIC3204")
        self.assertEqual({n: p[0] for n, p in pins.items()}, CODEC_PINS)

    def test_codec_pin_types(self):
        types = defaultdict(set)
        for number, (_, kind, _) in self.pins("TLV320AIC3204").items():
            types[kind].add(number)
        self.assertEqual(types, CODEC_TYPES)

    def test_footprints_named_by_the_symbols_exist(self):
        stock = KICAD_SYMBOLS.parent / "footprints"
        for symbol in self.symbols.values():
            value = next(p[2] for p in _find(symbol, "property") if p[1] == "Footprint")
            library, name = value.split(":")
            folder = PRETTY if library == PRETTY.stem else stock / f"{library}.pretty"
            self.assertTrue((folder / f"{name}.kicad_mod").is_file(), value)

    def test_kicad_opens_the_libraries(self):
        with tempfile.TemporaryDirectory() as tmp:
            for kind, source in (("sym", SYMBOLS), ("fp", PRETTY)):
                out = Path(tmp) / kind
                out.mkdir()
                subprocess.run([KCLI, kind, "export", "svg", "-o", str(out),
                                str(source)], check=True, capture_output=True)
                self.assertTrue(list(out.glob("*.svg")), kind)


class FootprintTest(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.path = PRETTY / f"{FOOTPRINT}.kicad_mod"
        cls.pads = _find(_parse(cls.path.read_text(encoding="utf-8")), "pad")

    @staticmethod
    def box(pad):
        x, y = map(float, _first(pad, "at")[1:3])
        w, h = map(float, _first(pad, "size")[1:3])
        return x - w / 2, y - h / 2, x + w / 2, y + h / 2

    def numbered(self, number, kind):
        return [p for p in self.pads if p[1] == number and p[2] == kind]

    def test_footprint_is_current(self):
        self.assertEqual(self.path.read_text(encoding="utf-8"), gen_footprint.render())

    def test_holes_are_current(self):
        for drill in gen_footprint.HOLES:
            self.assertEqual(gen_footprint.hole_output(drill).read_text(encoding="utf-8"),
                             gen_footprint.render_hole(drill))

    def test_relay_footprint(self):
        """Panasonic ASCTB141E page 4: pads 1.2 x 0.8, rows 6 apart, pitch 2.54."""
        text = gen_footprint.RELAY_OUTPUT.read_text(encoding="utf-8")
        self.assertEqual(text, gen_footprint.render_relay())
        pads = {str(p[1]): tuple(float(v) for key in ("at", "size") for v in _first(p, key)[1:3])
                for p in _find(_parse(text), "pad")}
        left = {str(n): (-3.0, -3.81 + 2.54 * (n - 1), 1.2, 0.8) for n in range(1, 5)}
        right = {str(n): (3.0, 3.81 - 2.54 * (n - 5), 1.2, 0.8) for n in range(5, 9)}
        self.assertEqual({n: tuple(round(v, 6) for v in p) for n, p in pads.items()},
                         {n: tuple(round(v, 6) for v in p) for n, p in {**left, **right}.items()})

    def test_has_129_pads(self):
        self.assertEqual({p[1] for p in self.pads} - {""},
                         {str(n) for n in range(1, 130)})

    def test_signal_pads_are_kicads(self):
        stock = _parse(gen_footprint.STOCK.read_text(encoding="utf-8"))
        ours = [p for p in self.pads if p[1] not in ("", "129")]
        self.assertEqual(ours, _find(stock, "pad"))

    def test_exposed_pad(self):
        (pad,) = self.numbered("129", "smd")
        self.assertEqual(self.box(pad), (-2.35, -2.35, 2.35, 2.35))
        self.assertEqual([str(layer) for layer in _first(pad, "layers")[1:]],
                         ["F.Cu", "F.Mask"])

    def test_sixteen_thermal_vias_in_an_even_grid(self):
        vias = self.numbered("129", "thru_hole")
        grid = (-1.65, -0.55, 0.55, 1.65)
        self.assertEqual(
            sorted(tuple(map(float, _first(v, "at")[1:3])) for v in vias),
            [(x, y) for x in grid for y in grid])
        for via in vias:
            drill = float(_first(via, "drill")[1])
            self.assertEqual(drill, 0.3)
            self.assertGreaterEqual(float(_first(via, "size")[1]), 0.45)

    def test_paste_is_windowed_and_misses_the_holes(self):
        windows = [p for p in self.pads if p[1] == ""]
        self.assertGreater(len(windows), 1)
        area = 0
        for window in windows:
            self.assertEqual([str(v) for v in _first(window, "layers")[1:]], ["F.Paste"])
            x0, y0, x1, y1 = self.box(window)
            self.assertTrue(min(x0, y0) >= -2.35 and max(x1, y1) <= 2.35)
            area += (x1 - x0) * (y1 - y0)
            for via in self.numbered("129", "thru_hole"):
                vx, vy = map(float, _first(via, "at")[1:3])
                gap = max(x0 - vx, vx - x1, 0) ** 2 + max(y0 - vy, vy - y1, 0) ** 2
                hole = float(_first(via, "drill")[1]) / 2
                self.assertGreaterEqual(gap ** 0.5 - hole, 0.04)
        self.assertTrue(0.5 <= area / 4.7 ** 2 <= 0.7, area / 4.7 ** 2)


if __name__ == "__main__":
    unittest.main()
