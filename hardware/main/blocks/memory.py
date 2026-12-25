"""Four PSRAM chips in two pairs, and the microSD card with its own supply switch.

References 300-399, J12.
"""
from hardware.main.blocks.parts import capacitor, resistor, test_point

# XU316 port 8C seen as its two 4-bit ports. A chip holds one of them whole, port
# bit n on SIOn, so that the firmware can also drive one chip alone.
NIBBLES = ((0, 1, 6, 7),     # port 4E
           (2, 3, 4, 5))     # port 4F

# Contacts of the socket, and the ESD array channel of each: (reference, pin).
CARD_LINES = {
    "CARD_D2": ("1", "U305", "1"), "CARD_D3": ("2", "U305", "3"),
    "CARD_CMD": ("3", "U305", "4"), "CARD_CLK": ("5", "U305", "6"),
    "CARD_D0": ("7", "U306", "1"), "CARD_D1": ("8", "U306", "3")}


def add(sheet, ports):
    _psram(sheet)
    _card_supply(sheet)
    _card(sheet)


def _psram(sheet):
    resistor(sheet, "R300", "33R", "PSRAM_CLK", "PSRAM_SCLK")
    for pair, select in enumerate(("PSRAM_CSA_N", "PSRAM_CSB_N")):
        # The XU316 pulls its pins down in reset, with up to 54 uA. The chips want
        # CE within 0.2 V of their supply then: 2.2k drops 0.12 V.
        resistor(sheet, f"R{301 + pair}", "2.2k", "+3V3", select)
        for half, bits in enumerate(NIBBLES):
            n = 2 * pair + half
            sio = dict(zip(("5", "2", "3", "7"), (f"PSRAM_D{bit}" for bit in bits)))
            sheet.add(f"U{300 + n}", "Memory_RAM:APS6404L-3SQRx-SN", "APS6404L-3SQR",
                      "Package_SO:SOIC-8_3.9x4.9mm_P1.27mm",
                      {"1": select, "6": "PSRAM_SCLK", **sio, "8": "+3V3", "4": "GND"},
                      Manufacturer="AP Memory", MPN="APS6404L-3SQR-SN")
            capacitor(sheet, f"C{300 + 2 * n}", "1uF", "+3V3")
            capacitor(sheet, f"C{301 + 2 * n}", "100nF", "+3V3")


def _card_supply(sheet):
    """Off until the firmware asks. Rises in about 1 ms and limits at 0.52 A, so
    neither a card going in nor a shorted one pulls +3V3 down."""
    sheet.add("U304", "parasample_main:TPS2553DBV", "TPS2553",
              "Package_TO_SOT_SMD:SOT-23-6",
              {"1": "+3V3", "2": "GND", "3": "CARD_POWER_EN", "4": "CARD_FAULT_N", "5": "CARD_ILIM",
               "6": "+3V3_CARD"},
              Manufacturer="Texas Instruments", MPN="TPS2553DBVR")
    capacitor(sheet, "C310", "100nF", "+3V3")
    resistor(sheet, "R310", "100k", "CARD_POWER_EN", "GND")
    resistor(sheet, "R313", "10k", "+3V3", "CARD_FAULT_N")     # open drain
    resistor(sheet, "R311", "49.9k", "CARD_ILIM", "GND")
    capacitor(sheet, "C311", "10uF", "+3V3_CARD")
    capacitor(sheet, "C312", "100nF", "+3V3_CARD")
    resistor(sheet, "R312", "1k", "+3V3_CARD", "GND")       # empties it in about 25 ms
    test_point(sheet, "TP300", "+3V3_CARD")


def _card(sheet):
    contacts, arrays = {}, {"U305": {}, "U306": {}}
    for n, (signal, (contact, array, channel)) in enumerate(CARD_LINES.items()):
        line = signal.replace("CARD", "SD")
        resistor(sheet, f"R{320 + n}", "33R", signal, line)
        if signal != "CARD_CLK":      # on the switched supply: none reaches a card that is off
            resistor(sheet, f"R{330 + n}", "10k", "+3V3_CARD", line)
        contacts[contact] = arrays[array][channel] = line
    arrays["U306"].update({"4": "CARD_DETECT_N", "6": None})
    # The detect switch closes with a card in. +3V3 because it must work with the card off.
    resistor(sheet, "R340", "10k", "+3V3", "CARD_DETECT_N")
    sheet.add("J12", "Connector:Micro_SD_Card_Det_Hirose_DM3AT", "microSD",
              "Connector_Card:microSD_HC_Hirose_DM3AT-SF-PEJM5",
              {**contacts, "4": "+3V3_CARD", "6": "GND", "9": "GND", "10": "CARD_DETECT_N",
               "SH": "GND"},
              Manufacturer="Hirose", MPN="DM3AT-SF-PEJM5")
    for ref, channels in arrays.items():
        # Pin 5 on +5V, which is there whenever +3V3 is.
        sheet.add(ref, "Power_Protection:USBLC6-4SC6", "USBLC6-4SC6",
                  "Package_TO_SOT_SMD:SOT-23-6", {**channels, "2": "GND", "5": "+5V"},
                  Manufacturer="STMicroelectronics", MPN="USBLC6-4SC6")
