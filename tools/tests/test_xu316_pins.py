"""Checks hardware/main/xu316_pins.csv against a second transcription.

DIAGRAM was typed straight from the pin configuration diagram (PDF page 6 of
the XU316-1024-TQ128 datasheet), independently of the CSV, which follows the
signal tables. If the two disagree, look at the datasheet again.
"""
import csv
import re
import unittest
from collections import Counter
from pathlib import Path

CSV_PATH = Path(__file__).resolve().parents[2] / "hardware" / "main" / "xu316_pins.csv"

DIAGRAM = {
    # left side, top to bottom
    1: "X0D06", 2: "X0D01", 3: "X0D07", 4: "X0D10", 5: "VDD", 6: "X0D00",
    7: "X0D11", 8: "X0D14", 9: "X0D16", 10: "VDDIOL", 11: "VDD", 12: "X1D36",
    13: "X1D37", 14: "VDD", 15: "X1D38", 16: "X1D39", 17: "VDDIOL", 18: "VDD",
    19: "X1D00", 20: "X1D01", 21: "X1D09", 22: "X1D10", 23: "X1D11",
    24: "MIPI_VDD18", 25: "MIPI_DN2", 26: "MIPI_DP2", 27: "MIPI_VDD09",
    28: "MIPI_DN1", 29: "MIPI_DP1", 30: "GND", 31: "MIPI_DN0", 32: "MIPI_DP0",
    # bottom side, left to right
    33: "XOUT", 34: "XIN", 35: "VDDIOB18", 36: "TDI", 37: "TDO", 38: "RST_N",
    39: "VDD", 40: "LV_L_N", 41: "PLL_AVDD", 42: "PLL_AGND", 43: "LV_T_N",
    44: "TMS", 45: "VDD", 46: "X0D12", 47: "X0D13", 48: "X0D22", 49: "X0D23",
    50: "VDD", 51: "TCK", 52: "LV_R_N", 53: "X1D12", 54: "VDD", 55: "NC",
    56: "VDDIOB18", 57: "X1D23", 58: "USB_ID", 59: "USB_DM", 60: "USB_DP",
    61: "USB_VDD33", 62: "USB_VDD18", 63: "X1D14", 64: "X1D13",
    # right side, bottom to top
    65: "X1D15", 66: "X1D16", 67: "X1D17", 68: "VDD", 69: "X1D18",
    70: "X1D19", 71: "X1D20", 72: "VDDIOR", 73: "X1D21", 74: "X1D22",
    75: "X1D49", 76: "X1D50", 77: "X1D51", 78: "X1D52", 79: "X1D53",
    80: "X1D54", 81: "X1D55", 82: "X1D56", 83: "X1D57", 84: "X1D58",
    85: "VDD", 86: "X0D24", 87: "X0D25", 88: "X0D26", 89: "VDDIOR",
    90: "X0D27", 91: "X0D28", 92: "X0D29", 93: "X0D35", 94: "X0D36",
    95: "VDD", 96: "X0D37",
    # top side, right to left
    97: "X0D38", 98: "X0D40", 99: "X0D39", 100: "X0D42", 101: "X0D41",
    102: "X1D43", 103: "X0D43", 104: "VDD", 105: "VDD", 106: "VDD",
    107: "X1D24", 108: "X1D25", 109: "VDDIOT", 110: "X1D26", 111: "X1D27",
    112: "X1D28", 113: "VDD", 114: "X1D29", 115: "X1D30", 116: "X1D31",
    117: "X1D32", 118: "X1D33", 119: "X1D34", 120: "X1D35", 121: "VDDIOT",
    122: "X0D30", 123: "X0D32", 124: "X0D31", 125: "X0D34", 126: "X0D33",
    127: "X0D04", 128: "X0D05",
    # exposed paddle
    129: "GND",
}

PORT_COLUMNS = ("port1", "port4", "port8", "port16", "port32")
IO_NAME = re.compile(r"X([01])D\d\d")


def load_rows():
    with CSV_PATH.open(newline="", encoding="ascii") as handle:
        return list(csv.DictReader(handle))


class Xu316PinTableTest(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.rows = load_rows()
        cls.io_rows = [r for r in cls.rows if IO_NAME.fullmatch(r["name"])]

    def test_every_pin_present_once(self):
        pins = [int(r["pin"]) for r in self.rows]
        self.assertEqual(sorted(pins), list(range(1, 130)))

    def test_names_match_diagram(self):
        self.assertEqual({int(r["pin"]): r["name"] for r in self.rows}, DIAGRAM)

    def test_exactly_78_io_pins(self):
        self.assertEqual(len(self.io_rows), 78)
        self.assertEqual(len({r["name"] for r in self.io_rows}), 78)
        # The datasheet also types the two USB data pins as I/O; they are not GPIO.
        self.assertEqual({r["name"] for r in self.rows if r["type"] == "I/O"},
                         {r["name"] for r in self.io_rows} | {"USB_DP", "USB_DM"})

    def test_port_bit_used_once_per_tile(self):
        uses = Counter()
        for row in self.io_rows:
            tile = IO_NAME.fullmatch(row["name"]).group(1)
            for column in PORT_COLUMNS:
                if row[column]:
                    uses[(tile, row[column])] += 1
        self.assertEqual([key for key, count in uses.items() if count > 1], [])

    def test_port_column_matches_width(self):
        for row in self.rows:
            for column in PORT_COLUMNS:
                if row[column]:
                    width = column[len("port"):]
                    self.assertRegex(row[column], rf"^{width}[A-P]\d+$", row["name"])

    def test_required_4bit_ports_complete(self):
        required = {"0": ["4B"], "1": ["4C", "4D", "4E", "4F"]}
        present = {(r["name"][1], r["port4"]) for r in self.io_rows if r["port4"]}
        for tile, ports in required.items():
            for port in ports:
                for bit in range(4):
                    self.assertIn((tile, f"{port}{bit}"), present)

    def test_bank_values(self):
        for row in self.rows:
            self.assertIn(row["bank"], ("L", "R", "T", "B18", ""), row["name"])
            if IO_NAME.fullmatch(row["name"]):
                self.assertNotEqual(row["bank"], "", row["name"])


if __name__ == "__main__":
    unittest.main()
