"""USB-C input, power switch, rails in sequence, and the reset supervisor.

    VBUS -> eFuse -> +5V -> buck -> +3V3 -> LDO -> +1V8
                      |                              | enables
                      +-> ferrite -> LDO -> +3V3A    v
                      +-----------------> buck -> +0V9

docs/power-budget.md explains the values. References 100-199.
"""
from hardware.main.blocks.parts import (
    capacitor, ferrite, ground_point, nfet, resistor, schottky, test_point)

SOT23 = "Package_TO_SOT_SMD:SOT-23"
SOT23_6 = "Package_TO_SOT_SMD:SOT-23-6"


def add(sheet, ports):
    _usb_connector(sheet)
    _cc_sense(sheet)
    _input_switch(sheet)
    _monitor(sheet)
    _rail_3v3(sheet)
    _rail_1v8(sheet)
    _rail_0v9(sheet)
    _rail_3v3a(sheet)
    _reset(sheet)
    for n, net in enumerate(("VBUS", "+5V", "+3V3", "+1V8", "+0V9", "+3V3A", "RST_N")):
        test_point(sheet, f"TP{100 + n}", net)
    ground_point(sheet, "TP107")
    ground_point(sheet, "TP108")
    # Rails that reach their loads through a connector, an inductor or a ferrite.
    for net in ("VBUS", "GND", "+3V3", "+0V9", "+5V_A"):
        sheet.power_flag(net)


def _usb_connector(sheet):
    sheet.add("J2", "Connector:USB_C_Receptacle_USB2.0_16P", "USB-C",
              "Connector_USB:USB_C_Receptacle_GCT_USB4105-xx-A_16P_TopMnt_Horizontal",
              {**dict.fromkeys(("A4", "A9", "B4", "B9"), "VBUS"),
               **dict.fromkeys(("A1", "A12", "B1", "B12", "SH"), "GND"),
               "A5": "CC1", "B5": "CC2",
               "A6": "USB_CONN_DP", "B6": "USB_CONN_DP",
               "A7": "USB_CONN_DM", "B7": "USB_CONN_DM",
               "A8": None, "B8": None},
              Manufacturer="GCT", MPN="USB4105-GF-A")
    # Pin 5 goes to the switched +5V: a faulty charger's voltage on VBUS would
    # exceed the 5 V the array stands.
    # Its two channels are alike. DM on the first keeps the pair from crossing on its way to U1.
    sheet.add("U107", "Power_Protection:USBLC6-2SC6", "USBLC6-2SC6", SOT23_6,
              {"1": "USB_CONN_DM", "6": "USB_DM", "3": "USB_CONN_DP", "4": "USB_DP",
               "2": "GND", "5": "+5V"},
              Manufacturer="STMicroelectronics", MPN="USBLC6-2SC6")


def _cc_sense(sheet):
    """5.1k on each CC pin, and their voltage to the panel. The transistor passes
    at most +3V3 minus its threshold, and nothing while +3V3 is off."""
    sheet.add("D101", "Device:D_Zener_Dual_CommonAnode_KKA", "SM24", SOT23,
              {"1": "CC1", "2": "CC2", "3": "GND"},
              Manufacturer="onsemi", MPN="SM24T1G")
    for n in (1, 2):
        cc, joint, sense = f"CC{n}", f"CC{n}_FET", f"CC{n}_SENSE"
        resistor(sheet, f"R{100 + n}", "5.1k", cc, "GND")
        resistor(sheet, f"R{102 + n}", "1k", cc, joint)
        nfet(sheet, f"Q{100 + n}", gate="+3V3", source=sense, drain=joint)
        resistor(sheet, f"R{104 + n}", "1M", sense, "GND")


def _input_switch(sheet):
    sheet.add("D100", "Device:D_Zener", "SMAJ12A", "Diode_SMD:D_SMA",
              {"1": "VBUS", "2": "GND"}, Manufacturer="Bourns", MPN="SMAJ12A")
    capacitor(sheet, "C100", "4.7uF", "VBUS")
    capacitor(sheet, "C101", "100nF", "VBUS")
    sheet.add("U100", "parasample_main:TPS25921AD", "TPS25921A",
              "Package_SO:SOIC-8_3.9x4.9mm_P1.27mm",
              {"4": "VBUS", "5": "+5V", "3": "PWR_EN", "8": "OVP", "7": "ILIM",
               "2": "SOFT_START", "6": None, "1": "GND"},
              Manufacturer="Texas Instruments", MPN="TPS25921ADR")
    resistor(sheet, "R110", "150k", "ILIM", "GND")            # 1.57 A
    capacitor(sheet, "C102", "47nF", "SOFT_START")            # 0 to 5 V in 47 ms
    # Off at 5.38 V: the panel's LEDs stand 5.3 V, behind a diode of about 0.3 V.
    resistor(sheet, "R111", "100k", "VBUS", "OVP", precise=True)
    resistor(sheet, "R112", "34.8k", "OVP", "GND", precise=True)
    resistor(sheet, "R113", "100k", "VBUS", "PWR_EN")
    resistor(sheet, "R114", "100k", "PWR_EN", "GND")
    capacitor(sheet, "C103", "100nF", "PWR_EN")
    # SW1 only switches control signals. Off, lever at the pin 1 end: pin 1 to
    # common, the eFuse is held off and Q100 empties +5V. On, lever at the pin 3
    # end: pin 3 to common, Q100 is held off.
    sheet.add("SW1", "Switch:SW_SPDT", "POWER",
              "Button_Switch_THT:SW_E-Switch_EG1224_SPDT_Angled",
              {"1": "SW_OFF", "2": "GND", "3": "BLEED"},
              Manufacturer="E-Switch", MPN="EG1224")
    resistor(sheet, "R115", "1k", "PWR_EN", "SW_OFF")
    resistor(sheet, "R116", "10k", "VBUS", "BLEED")
    resistor(sheet, "R117", "33k", "BLEED", "GND")
    nfet(sheet, "Q100", gate="BLEED", source="GND", drain="BLEED_R")
    sheet.add("R118", "Device:R", "100R", "Resistor_SMD:R_1206_3216Metric",
              {"1": "+5V", "2": "BLEED_R"}, Manufacturer="Panasonic",
              MPN="ERJ-P08J101V", Tolerance="5%", Rating="0.66W")


def _monitor(sheet):
    """EN_3V3 is high only 12 to 28 ms after +5V is good, and falls first."""
    sheet.add("U101", "Power_Supervisor:TPS3808DBV", "TPS3808G01", SOT23_6,
              {"6": "+5V", "5": "SENSE_5V", "1": "EN_3V3", "3": None, "4": None, "2": "GND"},
              Manufacturer="Texas Instruments", MPN="TPS3808G01DBVR")
    capacitor(sheet, "C104", "100nF", "+5V")
    resistor(sheet, "R120", "82.5k", "+5V", "SENSE_5V")      # trips at 3.75 V
    resistor(sheet, "R121", "10k", "SENSE_5V", "GND")
    resistor(sheet, "R122", "100k", "+5V", "EN_3V3")


def _buck(sheet, ref, enable, switch, feedback, good, inductor, rail):
    sheet.add(ref, "Regulator_Switching:TPS62A02APDDC", "TPS62A02A", SOT23_6,
              {"4": "+5V", "1": enable, "2": "GND", "3": switch, "6": feedback, "5": good},
              Manufacturer="Texas Instruments", MPN="TPS62A02APDDCR")
    sheet.add(inductor, "Device:L", "1uH", "Inductor_SMD:L_Vishay_IHLP-2020",
              {"1": switch, "2": rail}, Manufacturer="Vishay", MPN="IHLP2020BZER1R0M01")


def _rail_3v3(sheet):
    capacitor(sheet, "C110", "10uF", "+5V")
    _buck(sheet, "U102", "EN_3V3", "SW_3V3", "FB_3V3", "PG_3V3", "L100", "+3V3")
    resistor(sheet, "R130", "10k", "+3V3", "FB_3V3", precise=True)     # 3.315 V
    resistor(sheet, "R131", "2.21k", "FB_3V3", "GND", precise=True)
    capacitor(sheet, "C111", "22uF", "+3V3")
    resistor(sheet, "R132", "100k", "+3V3", "PG_3V3")


def _ldo(sheet, ref, value, code, source, enable, good, rail):
    sheet.add(ref, "parasample_main:NCP164ASN", value, "Package_TO_SOT_SMD:SOT-23-5",
              {"1": source, "3": enable, "2": "GND", "5": rail, "4": good},
              Manufacturer="onsemi", MPN=code)


def _rail_1v8(sheet):
    capacitor(sheet, "C120", "1uF", "+3V3")
    _ldo(sheet, "U104", "NCP164 1.8V", "NCP164ASN180T1G", "+3V3", "PG_3V3", "PG_1V8", "+1V8")
    capacitor(sheet, "C121", "1uF", "+1V8")
    # To +1V8 itself: the datasheet does not say what PG does with the part off.
    resistor(sheet, "R140", "47k", "+1V8", "PG_1V8")
    # +1V8 empties into +3V3 when that falls, never standing above it.
    schottky(sheet, "D102", anode="+1V8", cathode="+3V3")


def _rail_0v9(sheet):
    capacitor(sheet, "C130", "10uF", "+5V")
    _buck(sheet, "U103", "PG_1V8", "SW_0V9", "FB_0V9", None, "L101", "+0V9")
    # 0.918 V: its lowest, 0.903 V, must stay above U106's highest release, 0.897 V.
    resistor(sheet, "R150", "1.8k", "+0V9", "FB_0V9", precise=True)
    resistor(sheet, "R151", "3.4k", "FB_0V9", "GND", precise=True)
    capacitor(sheet, "C131", "22uF", "+0V9")
    # Empties +0V9 before +1V8 has fallen at switch-off, which the XU316 needs. 92 mA, 84 mW.
    sheet.add("R152", "Device:R", "10R", "Resistor_SMD:R_0805_2012Metric",
              {"1": "+0V9", "2": "GND"}, Manufacturer="Yageo",
              MPN="RC0805FR-0710RL", Tolerance="1%", Rating="0.125W")
    # A failing +3V3 stops +0V9 at the same moment as +1V8.
    sheet.add("D103", "Diode:BAT54W", "BAT54L", SOT23,
              {"1": "PG_1V8", "2": None, "3": "PG_3V3"},
              Manufacturer="onsemi", MPN="BAT54LT1G")


def _rail_3v3a(sheet):
    ferrite(sheet, "FB100", "+5V", "+5V_A")
    capacitor(sheet, "C140", "10uF", "+5V_A")
    _ldo(sheet, "U105", "NCP164 3.3V", "NCP164ASN330T1G", "+5V_A", "PG_3V3", None, "+3V3A")
    capacitor(sheet, "C141", "10uF", "+3V3A")
    capacitor(sheet, "C142", "100nF", "+3V3A")


def _reset(sheet):
    sheet.add("U106", "parasample_main:TPS386596L33", "TPS386596L33",
              "Package_SO:VSSOP-8_3x3mm_P0.65mm",
              {"8": "+5V", "4": "+3V3", "3": "SENSE_3V3", "2": "SENSE_1V8", "1": "SENSE_0V9",
               "7": "EN_3V3", "6": "RST_N", "5": "GND"},
              Manufacturer="Texas Instruments", MPN="TPS386596L33DGKR")
    capacitor(sheet, "C150", "100nF", "+5V")
    for ref, top, bottom, rail, net in (
            (160, "66.5k", "10k", "+3V3", "SENSE_3V3"),        # 3.06 V
            (162, "31.6k", "10k", "+1V8", "SENSE_1V8"),        # 1.66 V
            (164, "3.6k", "3.09k", "+0V9", "SENSE_0V9")):      # 0.866 V
        resistor(sheet, f"R{ref}", top, rail, net, precise=True)
        resistor(sheet, f"R{ref + 1}", bottom, net, "GND", precise=True)
    resistor(sheet, "R166", "10k", "+1V8", "RST_N")
