"""Writes hardware/lib/parasample_main.kicad_sym.

XU316-1024-TQ128 comes from xu316_pins.csv. TLV320AIC3204 is typed from the Pin
Functions table of TI datasheet SLOS602E, the small power parts from the pin tables
of their datasheets (see README.md in this folder).

    python hardware/main/gen_symbols.py
"""
import csv
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT))

from tools.kisch import Q, _dump  # noqa: E402

PINS = Path(__file__).resolve().parent / "xu316_pins.csv"
OUTPUT = ROOT / "hardware" / "lib" / "parasample_main.kicad_sym"

STEP = 2.54      # pin spacing
LENGTH = 2.54    # pin length
TYPES = {"PWR": "power_in", "GND": "power_in", "NC": "no_connect",
         "Input": "input", "Output": "output", "I/O": "bidirectional"}

JTAG = ("TCK", "TMS", "TDI", "TDO", "RST_N")
CLOCK_AND_CONFIG = ("XIN", "XOUT", "LV_L_N", "LV_R_N", "LV_T_N", "NC")


def _font(*extra):
    return ["effects", ["font", ["size", "1.27", "1.27"]], *extra]


def _property(key, value, y, hide=True):
    hidden = [["hide", "yes"]] if hide else []
    return ["property", Q(key), Q(value), ["at", 0.0, y, "0"], _font(*hidden)]


def _unit(symbol, number, title, left, right, half_width, length):
    """One unit: a box with pins down both sides. A pin is (number, name, type);
    None leaves a gap."""
    rows = max(len(left), len(right))
    top = (rows // 2 + 1) * STEP
    bottom = top - (rows + 1) * STEP
    body = ["symbol", Q(f"{symbol}_{number}_1"), ["unit_name", Q(title)],
            ["rectangle", ["start", -half_width, top], ["end", half_width, bottom],
             ["stroke", ["width", 0.254], ["type", "default"]],
             ["fill", ["type", "background"]]]]
    for pins, x, angle in ((left, -half_width - length, "0"),
                           (right, half_width + length, "180")):
        for row, pin in enumerate(pins):
            if pin is None:
                continue
            pin_number, name, kind = pin
            body.append(["pin", kind, "line", ["at", x, top - (row + 1) * STEP, angle],
                         ["length", length], ["name", Q(name), _font()],
                         ["number", Q(str(pin_number)), _font()]])
    return body, top, bottom


def _symbol(name, reference, footprint, datasheet, description, units, half_width,
            length=LENGTH):
    built = [_unit(name, n, title, left, right, half_width, length)
             for n, (title, left, right) in enumerate(units, 1)]
    top = max(top for _, top, _ in built)
    bottom = min(bottom for _, _, bottom in built)
    return ["symbol", Q(name),
            ["exclude_from_sim", "no"], ["in_bom", "yes"], ["on_board", "yes"],
            _property("Reference", reference, top + STEP, hide=False),
            _property("Value", name, bottom - STEP, hide=False),
            _property("Footprint", footprint, 0.0),
            _property("Datasheet", datasheet, 0.0),
            _property("Description", description, 0.0),
            *(body for body, _, _ in built)]


# --- XU316 ------------------------------------------------------------------

def _pin_name(row):
    """GPIO name followed by its 1-, 4- and 8-bit ports: X0D04/4B0/8A2. GPIOs that
    are never 3.3 V tolerant, whatever the bank voltages, end in /1V8."""
    ports = [row["port1"][:2], row["port4"], row["port8"]]
    low = "1V8" if row["type"] == "I/O" and row["bank"] == "B18" else ""
    return "/".join([row["name"], *filter(None, [*ports, low])])


def _unit_of(name):
    if name.startswith("X0D"):
        return "Tile 0"
    if name.startswith("X1D"):
        return "Tile 1"
    if name.startswith(("USB_D", "USB_ID", "MIPI_D")):
        return "USB and MIPI"
    if name in JTAG:
        return "JTAG and reset"
    if name in CLOCK_AND_CONFIG:
        return "Clock and config"
    return "Power"


def xu316():
    with PINS.open(newline="", encoding="ascii") as handle:
        rows = list(csv.DictReader(handle))
    groups = {}
    for row in rows:
        pin = (int(row["pin"]), _pin_name(row), TYPES[row["type"]])
        groups.setdefault(_unit_of(row["name"]), []).append((row["name"], pin))

    def pins(group, *names):
        """Pins of a unit: all of them in name order, or the named ones in the
        order given (every pin of each name)."""
        if not names:
            return [pin for _, pin in sorted(groups[group])]
        return [pin for name in names for n, pin in sorted(groups[group]) if n == name]

    units = []
    units.append(("Power",
                  [*pins("Power", "VDD"), None, *pins("Power", "PLL_AVDD")],
                  [*pins("Power", "VDDIOL", "VDDIOR", "VDDIOT", "VDDIOB18"), None,
                   *pins("Power", "USB_VDD33", "USB_VDD18", "MIPI_VDD09", "MIPI_VDD18"),
                   None, *pins("Power", "GND", "PLL_AGND")]))
    for tile in ("Tile 0", "Tile 1"):
        io = pins(tile)
        half = (len(io) + 1) // 2
        units.append((tile, io[:half], io[half:]))
    units.append(("USB and MIPI",
                  pins("USB and MIPI", "USB_DP", "USB_DM", "USB_ID"),
                  pins("USB and MIPI", "MIPI_DP0", "MIPI_DN0", "MIPI_DP1", "MIPI_DN1",
                       "MIPI_DP2", "MIPI_DN2")))
    units.append(("JTAG and reset",
                  pins("JTAG and reset", "TCK", "TMS", "TDI", "RST_N"),
                  pins("JTAG and reset", "TDO")))
    units.append(("Clock and config",
                  pins("Clock and config", "XIN", "XOUT"),
                  pins("Clock and config", "LV_L_N", "LV_R_N", "LV_T_N", "NC")))

    placed = sorted(p[0] for _, left, right in units for p in left + right if p)
    assert placed == sorted(int(r["pin"]) for r in rows), "pins lost or repeated"
    return _symbol(
        "XU316-1024-TQ128", "U",
        "parasample_main:TQFP-128-1EP_14x14mm_P0.4mm_EP4.7mm", "",
        "XMOS xcore.ai, two tiles, 1 MB SRAM, USB, TQFP-128 with exposed pad",
        units, 17.78, length=2 * LENGTH)     # room for three-digit pin numbers


# --- TLV320AIC3204 ----------------------------------------------------------

def codec():
    digital = [
        (1, "MCLK", "input"), (2, "BCLK", "bidirectional"),
        (3, "WCLK", "bidirectional"), (4, "DIN/MFP1", "input"),
        (5, "DOUT/MFP2", "output"), None,
        (9, "SCL/SS", "input"), (10, "SDA/MOSI", "bidirectional"),
        (11, "MISO/MFP4", "output"), (8, "SCLK/MFP3", "input"),
        (12, "SPI_SELECT", "input"), None,
        (31, "~{RESET}", "input"), (30, "LDO_SELECT", "input"),
        # The datasheet types this DI, but it also drives clocks and interrupts.
        (32, "GPIO/MFP5", "bidirectional"), None,
        (6, "IOVDD", "power_in"), (29, "DVDD", "power_in"),
        (7, "IOVSS", "power_in"), (28, "DVSS", "power_in")]
    analog = [
        (13, "IN1_L", "input"), (14, "IN1_R", "input"),
        (15, "IN2_L", "input"), (16, "IN2_R", "input"),
        (20, "IN3_L", "input"), (21, "IN3_R", "input"), None,
        (19, "MICBIAS", "output"), (18, "REF", "passive"), None,
        (22, "LOL", "output"), (23, "LOR", "output"),
        (25, "HPL", "output"), (27, "HPR", "output"), None,
        (26, "LDOIN/HPVDD", "power_in"), (24, "AVDD", "power_in"),
        (17, "AVSS", "power_in"),
        (33, "EP", "power_in")]    # connect to ground
    return _symbol(
        "TLV320AIC3204", "U",
        "Package_DFN_QFN:Texas_RHB0032E_VQFN-32-1EP_5x5mm_P0.5mm_EP3.45x3.45mm_ThermalVias",
        "https://www.ti.com/lit/ds/symlink/tlv320aic3204.pdf",
        "Low power stereo audio codec, 6 inputs, headphone and line drivers, VQFN-32",
        [("", digital, analog)], 15.24)


# --- Power parts ------------------------------------------------------------

def efuse():
    return _symbol(
        "TPS25921AD", "U", "Package_SO:SOIC-8_3.9x4.9mm_P1.27mm",
        "https://www.ti.com/lit/ds/symlink/tps25921a.pdf",
        "4.5 to 18 V eFuse with adjustable current limit, soft start and "
        "overvoltage cut-off, automatic retry, SOIC-8",
        [("",
          [(4, "IN", "power_in"), (3, "ENUV", "input"), (8, "OVP", "input"),
           (1, "GND", "power_in")],
          [(5, "OUT", "power_out"), (6, "~{FLT}", "open_collector"),
           (7, "ILIM", "passive"), (2, "SS", "passive")])], 10.16)


def ldo():
    return _symbol(
        "NCP164ASN", "U", "Package_TO_SOT_SMD:SOT-23-5",
        "https://www.onsemi.com/pdf/datasheet/ncp164-d.pdf",
        "300 mA low noise fixed LDO with power good and output discharge, TSOP-5",
        [("",
          [(1, "IN", "power_in"), (3, "EN", "input"), (2, "GND", "power_in")],
          [(5, "OUT", "power_out"), (4, "PG", "open_collector")])], 7.62)


def supervisor():
    return _symbol(
        "TPS386596L33", "U", "Package_SO:VSSOP-8_3x3mm_P0.65mm",
        "https://www.ti.com/lit/ds/symlink/tps386596.pdf",
        "Four-rail supervisor, 3.3 V and three adjustable 0.4 V inputs, "
        "open-drain reset, 50 ms delay, VSSOP-8",
        [("",
          [(4, "SENSE1", "input"), (3, "SENSE2", "input"), (2, "SENSE3", "input"),
           (1, "SENSE4", "input"), (7, "~{MR}", "input")],
          [(8, "VDD", "power_in"), (6, "~{RESET}", "open_collector"), None, None,
           (5, "GND", "power_in")])], 10.16)


# --- Memory and audio parts ---------------------------------------------------

def card_switch():
    return _symbol(
        "TPS2553DBV", "U", "Package_TO_SOT_SMD:SOT-23-6",
        "https://www.ti.com/lit/ds/symlink/tps2553.pdf",
        "Current-limited switch for 2.5 to 6.5 V, adjustable limit, enabled by a high "
        "level, SOT-23-6",
        [("",
          [(1, "IN", "power_in"), (3, "EN", "input"), (2, "GND", "power_in")],
          [(6, "OUT", "power_out"), (5, "ILIM", "passive"),
           (4, "~{FAULT}", "open_collector")])], 10.16)


def photomos():
    return _symbol(
        "AQW212S", "U", "parasample_main:Panasonic_SOP-8_4.4x9.37mm_P2.54mm",
        "https://industry.panasonic.com/ap/en/products/control/relay/photomos/gu2a_aqw21_s",
        "Two normally open solid-state relays, 60 V, 0.4 A, 0.83 ohm, SOP-8",
        [("",
          [(1, "A1", "passive"), (2, "K1", "passive"),
           (3, "A2", "passive"), (4, "K2", "passive")],
          [(8, "OUT1A", "passive"), (7, "OUT1B", "passive"),
           (6, "OUT2A", "passive"), (5, "OUT2B", "passive")])], 10.16)


def render():
    return _dump(["kicad_symbol_lib", ["version", "20251024"],
                  ["generator", Q("gen_symbols")], ["generator_version", Q("10.0")],
                  xu316(), codec(), efuse(), ldo(), supervisor(),
                  card_switch(), photomos()]) + "\n"


if __name__ == "__main__":
    OUTPUT.parent.mkdir(parents=True, exist_ok=True)
    OUTPUT.write_text(render(), encoding="utf-8", newline="\n")
