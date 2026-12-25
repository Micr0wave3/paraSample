"""MIDI in and out, and the link to the panel board. References 500-599, J1, J3, J4."""
from hardware.main.blocks.parts import (
    capacitor, jack_35, jack_esd, nfet, resistor, schmitt_buffer, test_point)

R1206 = "Resistor_SMD:R_1206_3216Metric"


def add(sheet, ports):
    _midi_in(sheet)
    _midi_out(sheet)
    _panel(sheet)
    for n, net in enumerate(("SPARE_OUT0", "SPARE_OUT1", "SPARE_IN1")):
        test_point(sheet, f"TP{500 + n}", net)


def _midi_in(sheet):
    """MIDI Association CA-033. TRS type A: ring is DIN pin 4, tip is DIN pin 5.

    Nothing here touches ground except through C500, the capacitor that CA-033 allows
    from the shield. Static goes through D500 to the shield and on through C500."""
    jack_35(sheet, "J3", "MIDI IN", T="MIDI_IN_SINK", R="MIDI_IN_SOURCE", S="MIDI_IN_SHIELD")
    jack_esd(sheet, "D500", "MIDI_IN_SOURCE", "MIDI_IN_SINK", common="MIDI_IN_SHIELD")
    capacitor(sheet, "C500", "100nF", "MIDI_IN_SHIELD")
    resistor(sheet, "R500", "220R", "MIDI_IN_SOURCE", "MIDI_IN_LED")
    sheet.add("D501", "Diode:1N4148W", "1N4148W", "Diode_SMD:D_SOD-123",
              {"1": "MIDI_IN_LED", "2": "MIDI_IN_SINK"},
              Manufacturer="Diodes Incorporated", MPN="1N4148W-7-F")
    sheet.add("U500", "Isolator:H11L1", "H11L1", "Package_DIP:SMDIP-6_W9.53mm",
              {"1": "MIDI_IN_LED", "2": "MIDI_IN_SINK", "3": None, "4": "MIDI_RX",
               "5": "GND", "6": "+3V3"}, Manufacturer="onsemi", MPN="H11L1SR2M")
    resistor(sheet, "R501", "1k", "+3V3", "MIDI_RX")
    capacitor(sheet, "C501", "100nF", "+3V3")


def _midi_out(sheet):
    """CA-033 values for 3.3 V: 33R in the source line, 10R in the sink line.

    The buffer is open drain, as CA-033 assumes: when idle it drives nothing into a tip
    that a wrong plug shorts to ground. A mono plug shorts the ring: 0.36 W in R511."""
    resistor(sheet, "R510", "4.7k", "+3V3", "MIDI_TX")       # idle is high, also in reset
    sheet.add("U501", "74xGxx:74LVC1G07", "SN74LVC1G07", "Package_TO_SOT_SMD:SOT-23-5",
              {"1": None, "2": "MIDI_TX", "3": "GND", "4": "MIDI_OUT_DRIVE", "5": "+3V3"},
              Manufacturer="Texas Instruments", MPN="SN74LVC1G07DBVR")
    capacitor(sheet, "C510", "100nF", "+3V3")
    sheet.add("R511", "Device:R", "33R", R1206, {"1": "+3V3", "2": "MIDI_OUT_SOURCE"},
              Manufacturer="Panasonic", MPN="ERJ-P08J330V", Tolerance="5%", Rating="0.66W")
    sheet.add("R512", "Device:R", "10R", R1206, {"1": "MIDI_OUT_DRIVE", "2": "MIDI_OUT_SINK"},
              Manufacturer="Yageo", MPN="RC1206FR-0710RL", Tolerance="1%", Rating="0.25W")
    jack_35(sheet, "J4", "MIDI OUT", T="MIDI_OUT_SINK", R="MIDI_OUT_SOURCE", S="GND")
    sheet.add("U502", "Power_Protection:USBLC6-2SC6", "USBLC6-2SC6",
              "Package_TO_SOT_SMD:SOT-23-6",
              {"1": "MIDI_OUT_SINK", "6": "MIDI_OUT_SINK", "3": "MIDI_OUT_SOURCE",
               "4": "MIDI_OUT_SOURCE", "2": "GND", "5": "+5V"},
              Manufacturer="STMicroelectronics", MPN="USBLC6-2SC6")


def _panel(sheet):
    """J1 mates pin for pin with J1 of the panel board."""
    sheet.add("J1", "Connector_Generic:Conn_02x08_Odd_Even", "PANEL",
              "Connector_PinHeader_2.54mm:PinHeader_2x08_P2.54mm_Horizontal",
              {**dict.fromkeys(("1", "2"), "+5V"),
               **dict.fromkeys(("3", "4", "7", "11", "15", "16"), "GND"),
               "5": "UART_M2P", "6": "PANEL_UART_TX", "8": "PANEL_RUN_N",
               "9": "SWCLK", "10": "SWDIO", "12": "CC1_SENSE", "13": "CC2_SENSE",
               "14": "PANEL_BOOT_N"},
              Manufacturer="Würth Elektronik", MPN="61301621021")
    # The panel has its own regulator and may drive this line while +3V3 is off.
    schmitt_buffer(sheet, "U503", "PANEL_UART_TX", "UART_P2M")
    capacitor(sheet, "C520", "100nF", "+3V3")
    resistor(sheet, "R520", "100k", "+3V3", "PANEL_UART_TX")      # idle without a panel
    # Open drain, so the XU316's signals are active high: 1 holds the panel in reset.
    for n, signal in enumerate(("PANEL_RUN", "PANEL_BOOT")):
        nfet(sheet, f"Q{500 + n}", gate=signal, source="GND", drain=f"{signal}_N")
        resistor(sheet, f"R{521 + n}", "100k", signal, "GND")
    test_point(sheet, "TP504", "SWCLK")
    test_point(sheet, "TP505", "SWDIO")
