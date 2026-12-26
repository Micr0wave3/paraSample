"""The panel firmware's pins.h, the table in its README and the board agree."""
import re
import unittest
from pathlib import Path

from tools.tests import test_panel_netlist

ROOT = Path(__file__).resolve().parents[2]
PANEL = ROOT / "firmware" / "panel"

# Several GPIOs behind one name in pins.h.
GROUPS = {"PIN_MUX_S0": 4, "PIN_ROW0": 4, "PIN_COL0": 8, "PIN_ADC_KNOB1": 4}
UNUSED = range(29, 40)


def header():
    """{GPIO: name}, groups as NAME + n."""
    text = (PANEL / "hw" / "pins.h").read_text(encoding="utf-8")
    pins = {}
    for name, number in re.findall(r"^#define (PIN_\w+) (\d+)", text, re.M):
        for n in range(GROUPS.get(name, 1)):
            assert int(number) + n not in pins, name
            pins[int(number) + n] = f"{name} + {n}" if n else name
    return pins


def table():
    """{GPIO: (net, name)} from the README."""
    text = (PANEL / "README.md").read_text(encoding="utf-8")
    rows = re.findall(r"^\| (\d+) \| `(\w+)` \| `([\w +]+)` \|", text, re.M)
    assert len({r[0] for r in rows}) == len(rows)
    return {int(number): (net, name) for number, net, name in rows}


class PanelPins(unittest.TestCase):
    def test_header_and_readme(self):
        self.assertEqual(header(), {n: name for n, (_, name) in table().items()})
        self.assertEqual(sorted(table()), [n for n in range(48) if n not in UNUSED])

    def test_readme_and_board(self):
        board = test_panel_netlist.PanelNetlist
        board.setUpClass()
        netlist = board()
        self.assertEqual({n: netlist.net[netlist.gpio(n)] for n in table()},
                         {n: net for n, (net, _) in table().items()})


if __name__ == "__main__":
    unittest.main()
