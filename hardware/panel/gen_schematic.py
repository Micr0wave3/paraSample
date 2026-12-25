"""Write the panel board schematic.

    python hardware/panel/gen_schematic.py [output.kicad_sch]

The interfaces (J1 pinout, GPIO use, references) are fixed by the plan in
docs/superpowers/plans/2026-12-24-panel-and-case.md. The RP2350B circuit
follows Raspberry Pi's "Hardware design with RP2350". Part choices are
explained in README.md beside this file.

Two extra fields help the layout: `Decouples` names the supply pins a 100 nF
capacitor belongs to, `Near` the part or pin that any other part must be close to.
"""
import os
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT))

from tools.kisch import Sheet  # noqa: E402

OUTPUT = Path(__file__).resolve().parent / "panel.kicad_sch"

V5, V5_LED, V3, V3A, V1, GND = "+5V", "+5V_LED", "+3V3", "+3V3A", "+1V1", "GND"

ROWS, COLUMNS = 4, 8
PADS, BUTTONS = 17, ROWS * COLUMNS
# SW1-SW24 are the 3 x 8 block on the right, row by row; SW25-SW32 the FX row.
LABELS = """REC RSMP SKIP S/E PTCH BPM GATE LOOP REV A/F B/G C/H D/I E/J LINK
            HOLD ROLL STEP PATT PLAY CHOP SHFT EXIT C/D
            FX1 FX2 FX3 FX4 FX5 MFX BUS INPUT""".split()

R0603 = "Resistor_SMD:R_0603_1608Metric"
R0402 = "Resistor_SMD:R_0402_1005Metric"
C0603 = "Capacitor_SMD:C_0603_1608Metric"
C0402 = "Capacitor_SMD:C_0402_1005Metric"
C0805 = "Capacitor_SMD:C_0805_2012Metric"

RESISTORS = {                       # value -> footprint, Yageo part number
    "10": (R0603, "RC0603FR-0710RL"),
    "27": (R0603, "RC0603FR-0727RL"),
    "33": (R0402, "RC0402FR-0733RL"),
    "100": (R0603, "RC0603FR-07100RL"),
    "330": (R0603, "RC0603FR-07330RL"),
    "1k": (R0603, "RC0603FR-071KL"),
    "10k": (R0603, "RC0603FR-0710KL"),
}
CAPACITORS = {                      # value -> footprint, Murata part number
    "15pF": (C0603, "GRM1885C1H150JA01D"),
    "10nF": (C0603, "GRM188R71H103KA01D"),
    "100nF": (C0603, "GRM188R71H104KA93D"),
    "4.7uF": (C0402, "GRM155R60J475ME47D"),
    "10uF": (C0805, "GRM21BR61C106KE15L"),
}


class Panel:
    def __init__(self):
        self.sheet = Sheet("paraSample panel board")
        self.count = {"R": 0, "C": 0, "TP": 0}

    def _next(self, prefix):
        self.count[prefix] += 1
        return f"{prefix}{self.count[prefix]}"

    def part(self, ref, lib_id, value, footprint, nets, manufacturer, mpn, **fields):
        self.sheet.add(ref, lib_id, value, footprint, nets,
                       Manufacturer=manufacturer, MPN=mpn, **fields)

    def resistor(self, value, a, b, **fields):
        footprint, mpn = RESISTORS[value]
        self.part(self._next("R"), "Device:R", value, footprint, {"1": a, "2": b},
                  "Yageo", mpn, **fields)

    def capacitor(self, value, net, footprint=None, **fields):
        """A capacitor from `net` to ground."""
        usual, mpn = CAPACITORS[value]
        footprint = footprint or usual
        self.part(self._next("C"), "Device:C", value, footprint, {"1": net, "2": GND},
                  "Murata", mpn, **fields)

    def decouple(self, net, *pins):
        self.capacitor("100nF", net, Decouples=" ".join(pins))

    def test_point(self, net):
        self.sheet.add(self._next("TP"), "Connector:TestPoint", net,
                       "TestPoint:TestPoint_Pad_D1.5mm", {"1": net})

    # --- Blocks -------------------------------------------------------------

    def power(self):
        self.part("J1", "Connector_Generic:Conn_02x08_Odd_Even", "Board link",
                  "Connector_PinHeader_2.54mm:PinHeader_2x08_P2.54mm_Vertical",
                  {"1": V5, "2": V5, "3": GND, "4": GND,
                   "5": "UART_M2P", "6": "UART_P2M", "7": GND, "8": "PANEL_RUN",
                   "9": "SWCLK", "10": "SWDIO", "11": GND, "12": "CC1_SENSE",
                   "13": "CC2_SENSE", "14": "PANEL_BOOT", "15": GND, "16": GND},
                  "Würth Elektronik", "61301621121")
        for _ in range(2):
            self.part(self._next("C"), "Device:C_Polarized", "100uF",
                      "Capacitor_SMD:CP_Elec_6.3x5.8", {"1": V5, "2": GND},
                      "Panasonic", "EEE-FK1C101P", Near="J1.1")
        self.part("U4", "Regulator_Linear:TLV1117-33", "TLV1117LV33",
                  "Package_TO_SOT_SMD:SOT-223-3_TabPin2", {"1": GND, "2": V3, "3": V5},
                  "Texas Instruments", "TLV1117LV33DCYR",
                  Datasheet="https://www.ti.com/lit/ds/symlink/tlv1117lv.pdf")
        self.capacitor("10uF", V5, Near="U4.3")
        self.decouple(V5, "U4.3")
        self.capacitor("10uF", V3, Near="U4.2")
        # One filtered supply for the ADC, pads, multiplexer and knobs, so that
        # its small voltage drop cancels out of every reading.
        self.resistor("10", V3, V3A, Near="U1.59")
        self.capacitor("10uF", V3A, Near="U1.59")
        for net in (V5, V3A, V1, GND, V5_LED):       # +3V3 is driven by U4 itself
            self.sheet.power_flag(net)

    def processor(self):
        gpio = {0: "UART_P2M", 1: "UART_RX", 2: "SCREEN_SCK", 3: "SCREEN_MOSI", 4: "SCREEN_DC",
                5: "SCREEN_CS", 6: "SCREEN_RES", 7: "LED_DATA", 24: "ENC_A", 25: "ENC_B",
                26: "ENC_SW", 27: "STATUS_LED", 28: "SCREEN_BL", 40: "PAD_ADC", 41: "PAD17_ADC",
                42: "KNOB1", 43: "KNOB2", 44: "KNOB3", 45: "VOLUME",
                46: "CC1_ADC", 47: "CC2_ADC"}
        gpio.update({8 + n: f"MUX_S{n}" for n in range(4)})
        gpio.update({12 + n: f"ROW{n}" for n in range(ROWS)})
        gpio.update({16 + n: f"COL{n}" for n in range(COLUMNS)})
        gpio.update({n: None for n in range(29, 40)})
        nets = {"IOVDD": V3, "QSPI_IOVDD": V3, "USB_OTP_VDD": V3, "VREG_VIN": V3,
                "ADC_AVDD": V3A, "DVDD": V1, "VREG_FB": V1, "GND": GND, "VREG_PGND": GND,
                "VREG_AVDD": "VREG_AVDD", "VREG_LX": "VREG_LX", "XIN": "XIN", "XOUT": "XOUT",
                "SWCLK": "SWCLK_U1", "SWDIO": "SWDIO_U1", "RUN": "PANEL_RUN",
                "USB_DP": "USB_DP", "USB_DM": "USB_DM", "~{QSPI_SS}": "QSPI_SS",
                "QSPI_SCLK": "QSPI_SCLK", "QSPI_SD0": "QSPI_SD0", "QSPI_SD1": "QSPI_SD1",
                "QSPI_SD2": "QSPI_SD2", "QSPI_SD3": "QSPI_SD3"}
        nets.update({f"GPIO{n}/ADC{n - 40}" if n >= 40 else f"GPIO{n}": net
                     for n, net in gpio.items()})
        chip = "MCU_RaspberryPi:RP2350B"
        pins = self.sheet.pins(chip)
        self.part("U1", chip, "RP2350B", "Package_DFN_QFN:QFN-80-1EP_10x10mm_P0.4mm_EP3.4x3.4mm",
                  {number: nets[name] for number, name in pins.items()},
                  "Raspberry Pi", "SC1510-A4")
        for number, name in sorted(pins.items(), key=lambda pin: int(pin[0])):
            if name == "USB_OTP_VDD":       # shares with its neighbour, as in the guide
                self.decouple(V3, "U1.68", "U1.69")
            elif name in ("IOVDD", "DVDD", "ADC_AVDD", "VREG_VIN", "VREG_AVDD"):
                self.decouple(nets[name], f"U1.{number}")

        # Core regulator: the guide's parts and sizes. L1's polarity dot, at pad 1,
        # is on the 1.1 V side in the guide's figures 3 and 4.
        self.part("L1", "Device:L", "3.3uH", "parasample:L_Abracon_AOTA-B201610S",
                  {"1": V1, "2": "VREG_LX"}, "Abracon", "AOTA-B201610S3R3-101-T", Near="U1.63")
        # C22 and C23 have wider gaps between their lands, for the VREG_LX track.
        self.capacitor("4.7uF", V3, "parasample:C_0402_RP2350_Regulator", Near="U1.64")
        self.capacitor("4.7uF", V1, "parasample:C_0402_RP2350_Regulator", Near="L1.1")
        self.resistor("33", V3, "VREG_AVDD", Near="U1.61")
        self.capacitor("4.7uF", "VREG_AVDD", Near="U1.61")
        self.sheet.power_flag("VREG_AVDD")
        self.capacitor("10uF", V3, Near="U1.41")

        self.part("Y1", "Device:Crystal_GND24", "12MHz",
                  "Crystal:Crystal_SMD_Abracon_ABM8G-4Pin_3.2x2.5mm",
                  {"1": "XIN", "2": GND, "3": "XTAL_OUT", "4": GND},
                  "Abracon", "ABM8-272-T3", Near="U1.30")
        self.resistor("1k", "XOUT", "XTAL_OUT", Near="U1.31")
        self.capacitor("15pF", "XIN", Near="Y1.1")
        self.capacitor("15pF", "XTAL_OUT", Near="Y1.3")

        self.part("U2", "Memory_Flash:W25Q32JVSS", "W25Q32JVSS",
                  "Package_SO:SOIC-8_5.3x5.3mm_P1.27mm",
                  {"1": "QSPI_SS", "2": "QSPI_SD1", "3": "QSPI_SD2", "4": GND,
                   "5": "QSPI_SD0", "6": "QSPI_SCLK", "7": "QSPI_SD3", "8": V3},
                  "Winbond", "W25Q32JVSSIQ", Near="U1.71")
        self.decouple(V3, "U2.8")
        self.resistor("10k", "QSPI_SS", V3, Near="U2.1")
        self.resistor("1k", "QSPI_SS", "PANEL_BOOT", Near="U2.1")
        self.resistor("10k", "PANEL_RUN", V3, Near="U1.35")

        self.part("J3", "Connector_Generic_MountingPin:Conn_01x03_MountingPin", "SWD",
                  "Connector_JST:JST_SH_SM03B-SRSS-TB_1x03-1MP_P1.00mm_Horizontal",
                  {"1": "SWCLK", "2": GND, "3": "SWDIO", "MP": GND},
                  "JST", "SM03B-SRSS-TB(LF)(SN)")
        self.resistor("27", "USB_DP", "USB_DP_PAD", Near="U1.67")
        self.resistor("27", "USB_DM", "USB_DM_PAD", Near="U1.66")
        self.resistor("10k", "CC1_SENSE", "CC1_ADC", Near="U1.57")
        self.resistor("10k", "CC2_SENSE", "CC2_ADC", Near="U1.58")
        self.resistor("1k", "STATUS_LED", "STATUS_LED_A")
        self.part("D33", "Device:LED", "Status", "LED_SMD:LED_0603_1608Metric",
                  {"1": GND, "2": "STATUS_LED_A"}, "Würth Elektronik", "150060VS75000")

    def screen(self):
        # The module makes its own 3.3 V from +5V and buffers its inputs with a
        # 74LVC245 on that supply, so 3.3 V signals are right for it. SDO and the
        # touch pins stay open: the module pulls touch SCL and SDA up to 5 V.
        self.part("J2", "parasample:LCDwiki_MSP3222", "3.2in screen",
                  "parasample:LCDwiki_MSP3222_90.5x55.04mm",
                  {"1": V5, "2": GND, "3": "SCREEN_CS", "4": "SCREEN_RES", "5": "SCREEN_DC",
                   "6": "SCREEN_MOSI", "7": "SCREEN_SCK", "8": "SCREEN_BL", "9": None,
                   "10": None, "11": None, "12": None, "13": None, "14": "SCREEN_SD_CS"},
                  "QDtech", "MSP3222")
        self.capacitor("10uF", V5, Near="J2.1")
        self.capacitor("100nF", V5, Near="J2.1")

    def pads(self):
        select = {f"S{n}": f"MUX_S{n}" for n in range(4)}
        inputs = {f"I{n}": f"PAD{n + 1}_MUX" for n in range(16)}
        nets = {**select, **inputs, "COM": "PAD_MUX", "~{E}": GND, "VCC": V3A, "GND": GND}
        chip = "74xx:CD74HC4067M"
        self.part("U3", chip, "CD74HC4067", "Package_SO:SOIC-24W_7.5x15.4mm_P1.27mm",
                  {number: nets[name] for number, name in self.sheet.pins(chip).items()},
                  "Texas Instruments", "CD74HC4067M96")
        self.decouple(V3A, "U3.24")
        for n in range(1, PADS + 1):
            size = 24 if n < PADS else 19
            self.sheet.add(f"PAD{n}", "parasample:ForcePad", "Sub pad" if n == PADS else f"Pad {n}",
                           f"parasample:ForcePad_{size}mm", {"1": V3A, "2": f"PAD{n}_SENSE"})
            self.resistor("10k", f"PAD{n}_SENSE", GND)

    def buttons(self):
        for n in range(COLUMNS):
            self.resistor("10k", f"COL{n}", V3)
        for n in range(1, BUTTONS + 1):
            row, column = divmod(n - 1, COLUMNS)
            self.part(f"SW{n}", "Switch:SW_Push", LABELS[n - 1],
                      "Button_Switch_SMD:SW_SPST_PTS645Sx43SMTR92",
                      {"1": f"COL{column}", "2": f"SW{n}_D"}, "C&K", "PTS645SM43SMTR92 LFS")
            self.part(f"D{n}", "Device:D", "1N4148W", "Diode_SMD:D_SOD-123",
                      {"1": f"ROW{row}", "2": f"SW{n}_D"},
                      "Diodes Incorporated", "1N4148W-7-F", Near=f"SW{n}.2")

    def knobs(self):
        for n, (net, label) in enumerate((("KNOB1", "K1"), ("KNOB2", "K2"), ("KNOB3", "K3"),
                                          ("VOLUME", "VOL")), 1):
            self.part(f"RV{n}", "Device:R_Potentiometer_MountingPin", f"{label} 10k",
                      "Potentiometer_THT:Potentiometer_Alps_RK09K_Single_Vertical",
                      {"1": GND, "2": net, "3": V3A, "MP": GND}, "Alps Alpine", "RK09D1130C1B")
            self.capacitor("100nF", net, Near=f"RV{n}.2")
        self.part("ENC1", "Device:RotaryEncoder_Switch_MP", "Encoder",
                  "Rotary_Encoder:RotaryEncoder_Alps_EC11E-Switch_Vertical_H20mm",
                  {"A": "ENC_A", "B": "ENC_B", "C": GND, "S1": "ENC_SW", "S2": GND, "MP": GND},
                  "Alps Alpine", "EC11E15244G1")
        for net, pin in (("ENC_A", "A"), ("ENC_B", "B"), ("ENC_SW", "S1")):
            self.resistor("10k", net, V3, Near=f"ENC1.{pin}")
            self.capacitor("10nF", net, Near=f"ENC1.{pin}")

    def leds(self):
        # KiCad has no 74LV1T125; this symbol has the same pins.
        self.part("U5", "74xGxx:74AHCT1G125", "74LV1T125", "Package_TO_SOT_SMD:SOT-23-5",
                  {"1": GND, "2": "LED_DATA", "3": GND, "4": "LED_DATA_5V", "5": V5_LED},
                  "Texas Instruments", "SN74LV1T125DBVR",
                  Datasheet="https://www.ti.com/lit/ds/symlink/sn74lv1t125.pdf")
        self.decouple(V5_LED, "U5.5")
        self.resistor("330", "LED_DATA_5V", "LED1_DIN", Near="U5.4")
        last = PADS + BUTTONS
        for n in range(1, last + 1):
            nets = {"1": f"LED{n + 1}_DIN" if n < last else None, "2": GND,
                    "3": f"LED{n}_DIN", "4": V5_LED}
            if n <= PADS:
                self.part(f"LED{n}", "LED:SK6812MINI", "SK6812MINI",
                          "LED_SMD:LED_SK6812MINI_PLCC4_3.5x3.5mm_P1.75mm", nets,
                          "Opsco Optoelectronics", "SK6812mini-012", Near=f"PAD{n}")
            else:
                self.part(f"LED{n}", "LED:WS2812B-2020", "WS2812B-2020",
                          "LED_SMD:LED_WS2812B-2020_PLCC4_2.0x2.0mm", nets,
                          "Worldsemi", "WS2812B-2020", Near=f"SW{n - PADS}")
            self.decouple(V5_LED, f"LED{n}.4")
        for n in (1, 17, 33, 49):           # spread along the chain
            self.capacitor("10uF", V5_LED, Near=f"LED{n}.4")

    def protection(self):
        """Series resistors between the outside world and the chips.

        They limit static discharge from the bare pad electrodes, and the current
        a live main board or debug probe can push into an unpowered panel. Kept
        last so that the other resistors keep their numbers.
        """
        multiplexer = {name: f"U3.{pin}"
                       for pin, name in self.sheet.pins("74xx:CD74HC4067M").items()}
        for n in range(1, PADS):
            self.resistor("1k", f"PAD{n}_SENSE", f"PAD{n}_MUX", Near=multiplexer[f"I{n - 1}"])
        processor = {name: f"U1.{pin}"
                     for pin, name in self.sheet.pins("MCU_RaspberryPi:RP2350B").items()}
        self.resistor("1k", "PAD17_SENSE", "PAD17_ADC", Near=processor["GPIO41/ADC1"])
        self.resistor("1k", "PAD_MUX", "PAD_ADC", Near=processor["GPIO40/ADC0"])
        self.resistor("330", "UART_M2P", "UART_RX", Near=processor["GPIO1"])
        self.resistor("100", "SWCLK", "SWCLK_U1", Near=processor["SWCLK"])
        self.resistor("100", "SWDIO", "SWDIO_U1", Near=processor["SWDIO"])

    def additions(self):
        """Later additions, kept last so that older parts keep their numbers."""
        # Screen off until the firmware drives it. The module pulls LED up to 3.3 V
        # through 10k, and floating means full brightness, so this must be strong.
        self.resistor("1k", "SCREEN_BL", GND, Near="J2.8")
        self.resistor("10k", "SCREEN_RES", GND, Near="J2.4")
        self.resistor("10k", "SCREEN_SD_CS", V3, Near="J2.14")
        # RP2350 datasheet 6.3.8.1: a second one on the edge away from the inductor.
        self.capacitor("4.7uF", V1, Near="U1.32")
        self.capacitor("10uF", V5, Near="J2.1")
        # +5V can reach 5.55 V, more than the LEDs stand. The drop of this diode
        # brings them, their capacitors and U5 down; see README, "LED supply".
        self.part("D34", "Device:D_Schottky", "SS26", "Diode_SMD:D_SMB",
                  {"1": V5_LED, "2": V5}, "Vishay", "SS26-E3/52T",
                  Datasheet="https://www.vishay.com/docs/88748/ss22.pdf")
        self.test_point(V5_LED)

    def mechanical(self):
        for net in (V5, V3, V3A, V1, GND, GND, "UART_M2P", "UART_P2M", "LED1_DIN",
                    "PANEL_RUN", "USB_DP_PAD", "USB_DM_PAD"):
            self.test_point(net)
        for n in range(1, 9):
            self.sheet.add(f"H{n}", "Mechanical:MountingHole", "M3",
                           "MountingHole:MountingHole_3.2mm_M3", {})


def write_footprint_table(folder):
    """Let KiCad find the project footprints from the schematic's folder."""
    library = ROOT / "hardware" / "lib" / "parasample.pretty"
    uri = "${KIPRJMOD}/" + Path(os.path.relpath(library, folder)).as_posix()
    (folder / "fp-lib-table").write_text(
        '(fp_lib_table\n\t(version 7)\n\t(lib (name "parasample") (type "KiCad") '
        f'(uri "{uri}") (options "") (descr ""))\n)\n', encoding="utf-8", newline="\n")


def main(output=OUTPUT):
    output = Path(output).resolve()
    panel = Panel()
    for block in (panel.power, panel.processor, panel.screen, panel.pads, panel.knobs,
                  panel.buttons, panel.leds, panel.mechanical, panel.protection,
                  panel.additions):
        block()
    panel.sheet.write(output)
    write_footprint_table(output.parent)


if __name__ == "__main__":
    main(*sys.argv[1:2])
