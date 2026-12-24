"""XU316 with its decoupling, crystal, boot flash and JTAG header.

Each signal of portmap.json becomes a net of the same name. References 200-299.
"""
import csv
from pathlib import Path

from hardware.main.blocks.parts import capacitor, ferrite, resistor, test_point

PINS = Path(__file__).resolve().parents[1] / "xu316_pins.csv"

RAILS = {"VDD": "+0V9", "PLL_AVDD": "+0V9_PLL", "PLL_AGND": "GND", "GND": "GND",
         "VDDIOL": "+3V3", "VDDIOR": "+3V3", "VDDIOT": "+3V3", "USB_VDD33": "+3V3",
         "VDDIOB18": "+1V8", "USB_VDD18": "+1V8",
         "MIPI_VDD09": "GND", "MIPI_VDD18": "GND"}       # MIPI is not used
SIGNALS = ("USB_DP", "USB_DM", "XIN", "XOUT", "TCK", "TMS", "TDI", "TDO", "RST_N")


def add(sheet, ports):
    with PINS.open(newline="", encoding="ascii") as handle:
        rows = list(csv.DictReader(handle))
    _processor(sheet, ports, rows)
    _decoupling(sheet, rows)
    _crystal(sheet)
    _flash(sheet)
    _debug(sheet)
    test_point(sheet, "TP200", "MCLK_OUT")
    sheet.power_flag("+0V9_PLL")


def _processor(sheet, ports, rows):
    signal_of = {entry["gpio"]: signal for signal, entry in ports.items()}
    nets = {}
    for row in rows:
        name = row["name"]
        nets[row["pin"]] = (RAILS.get(name) or (name if name in SIGNALS else None)
                            or signal_of.get(name))
    # LV_L_N, LV_R_N, LV_T_N open selects 3.3 V IO. NC, USB_ID, the MIPI inputs and
    # unused GPIOs stay open too.
    sheet.add("U1", "parasample_main:XU316-1024-TQ128", "XU316-1024-TQ128",
              "parasample_main:TQFP-128-1EP_14x14mm_P0.4mm_EP4.7mm", nets,
              Manufacturer="XMOS", MPN="XU316-1024-TQ128-C24")


def _decoupling(sheet, rows):
    """100 nF for each supply pin, bulk for each rail."""
    ref = 200
    for row in rows:
        rail = RAILS.get(row["name"])
        if rail in ("+0V9", "+3V3", "+1V8"):
            capacitor(sheet, f"C{ref}", "100nF", rail)
            ref += 1
    capacitor(sheet, "C240", "22uF", "+0V9")
    capacitor(sheet, "C241", "10uF", "+3V3")
    capacitor(sheet, "C242", "10uF", "+1V8")
    ferrite(sheet, "FB200", "+0V9", "+0V9_PLL")
    capacitor(sheet, "C243", "1uF", "+0V9_PLL")


def _crystal(sheet):
    sheet.add("Y200", "Device:Crystal", "24MHz", "Crystal:Crystal_SMD_HC49-SD_HandSoldering",
              {"1": "XIN", "2": "XTAL_OUT"}, Manufacturer="ECS", MPN="ECS-240-12-5PX-TR")
    resistor(sheet, "R200", "1M", "XIN", "XOUT")
    resistor(sheet, "R201", "680R", "XOUT", "XTAL_OUT")
    capacitor(sheet, "C250", "22pF", "XIN")
    capacitor(sheet, "C251", "22pF", "XTAL_OUT")


def _flash(sheet):
    """No pull-ups on the data lines: IO0 to IO2 select the boot source at reset."""
    sheet.add("U2", "Memory_Flash:W25Q128JVS", "W25Q128JVSIQ",
              "Package_SO:SOIC-8_5.3x5.3mm_P1.27mm",
              {"1": "FLASH_CS_N", "6": "FLASH_SCLK", "5": "FLASH_IO0", "2": "FLASH_IO1",
               "3": "FLASH_IO2", "7": "FLASH_IO3", "8": "+3V3", "4": "GND"},
              Manufacturer="Winbond", MPN="W25Q128JVSIQ")
    capacitor(sheet, "C260", "100nF", "+3V3")
    resistor(sheet, "R210", "4.7k", "+3V3", "FLASH_CS_N")


def _debug(sheet):
    """XMOS xSYS2 JTAG header. All signals are 1.8 V."""
    sheet.add("J200", "Connector_Generic:Conn_02x05_Odd_Even", "JTAG 1.8V",
              "Connector_PinHeader_1.27mm:PinHeader_2x05_P1.27mm_Vertical_SMD",
              {"1": "+1V8", "2": "TMS", "4": "TCK", "6": "TDO", "8": "TDI", "10": "RST_N",
               **dict.fromkeys(("3", "5", "7", "9"), "GND")},
              Manufacturer="Samtec", MPN="FTSH-105-01-L-DV-K-P-TR")
    capacitor(sheet, "C261", "100nF", "+1V8")
