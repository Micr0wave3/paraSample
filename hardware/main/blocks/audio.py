"""Main DAC with line outputs, codec with headphones and inputs, input amplifier.

    PCM5102A  -> filter -> PhotoMOS -> J11, J10           line outputs
    AIC3204   -> 220 uF -> PhotoMOS -> J5, J6             headphones
    J9, J8    -> divider -> AIC3204 input 1               line inputs
    J7        -> OPA1678 -> switch -> AIC3204 input 2     microphone or guitar

References 400-499, J5-J11. README.md has the levels and the firmware's part.
"""
from hardware.main.blocks.parts import (
    capacitor, jack_35, jack_esd, nfet, resistor, schmitt_buffer, schottky, test_point)


def add(sheet, ports):
    _clocks(sheet)
    _main_dac(sheet)
    _output_relays(sheet)
    _line_outputs(sheet)
    _codec(sheet)
    _headphones(sheet)
    _headphone_detection(sheet)
    _line_inputs(sheet)
    _amplifier_supplies(sheet)
    _instrument_input(sheet)


def _clocks(sheet):
    """33R at the driver of every clock and data line."""
    for n, (driver, line) in enumerate((
            ("MCLK_OUT", "MCLK_IN"), ("MCLK_OUT", "AUDIO_MCLK"), ("I2S_BCLK", "AUDIO_BCLK"),
            ("I2S_LRCLK", "AUDIO_LRCLK"), ("I2S_DAC_MAIN", "AUDIO_DAC_MAIN"),
            ("I2S_DAC_PHONES", "AUDIO_DAC_PHONES"), ("AUDIO_ADC", "I2S_ADC"))):
        resistor(sheet, f"R{400 + n}", "33R", driver, line)


def _main_dac(sheet):
    sheet.add("U400", "Audio:PCM5102A", "PCM5102A", "Package_SO:TSSOP-20_4.4x6.5mm_P0.65mm",
              {"1": "+3V3A", "2": "DAC_FLY_P", "3": "GND", "4": "DAC_FLY_N", "5": "DAC_VNEG",
               "6": "DAC_OUT_L", "7": "DAC_OUT_R", "8": "+3V3A", "9": "GND",
               "10": "GND", "11": "GND", "16": "GND",     # no de-emphasis, normal filter, I2S
               "12": "AUDIO_MCLK", "13": "AUDIO_BCLK", "14": "AUDIO_DAC_MAIN",
               "15": "AUDIO_LRCLK", "17": "DAC_UNMUTE", "18": "DAC_LDO", "19": "GND",
               "20": "+3V3"},
              Manufacturer="Texas Instruments", MPN="PCM5102APWR")
    capacitor(sheet, "C400", "2.2uF", "DAC_FLY_P", "DAC_FLY_N")
    capacitor(sheet, "C401", "2.2uF", "DAC_VNEG")
    capacitor(sheet, "C402", "100nF", "DAC_LDO")
    for n, (rail, bulk) in enumerate((("+3V3A", "10uF"), ("+3V3A", "10uF"), ("+3V3", "1uF"))):
        capacitor(sheet, f"C{403 + 2 * n}", "100nF", rail)      # CPVDD, AVDD, DVDD
        capacitor(sheet, f"C{404 + 2 * n}", bulk, rail)


def _output_relays(sheet):
    """Normally open contacts in every output. They open within 0.2 ms when
    DAC_UNMUTE falls, which RST_N causes before any supply has moved."""
    resistor(sheet, "R410", "10k", "DAC_UNMUTE", "GND")        # muted by default
    nfet(sheet, "Q400", gate="DAC_UNMUTE", source="GND", drain="RELAY_LEDS")
    for ref, led_resistors, first, second in (
            ("U401", ("R411", "R412"), ("LINE_L_SRC", "LINE_OUT_L"), ("LINE_R_SRC", "LINE_OUT_R")),
            ("U402", ("R413", "R414"), ("PHONES_L_AC", "PHONES_L"), ("PHONES_R_AC", "PHONES_R"))):
        for channel, resistor_ref in enumerate(led_resistors, 1):       # 6 mA each
            resistor(sheet, resistor_ref, "330R", "+3V3", f"{ref}_LED{channel}")
        sheet.add(ref, "parasample_main:AQW212S", "AQW212S",
                  "parasample_main:Panasonic_SOP-8_4.4x9.37mm_P2.54mm",
                  {"1": f"{ref}_LED1", "2": "RELAY_LEDS", "3": f"{ref}_LED2", "4": "RELAY_LEDS",
                   "8": first[0], "7": first[1], "6": second[0], "5": second[1]},
                  Manufacturer="Panasonic", MPN="AQW212S")


def _jack_635(sheet, ref, name, **contacts):
    """6.35 mm TRS jack. Contacts not named stay open."""
    sheet.add(ref, "Connector_Audio:NRJ6HF", name,
              "Connector_Audio:Jack_6.35mm_Neutrik_NRJ6HF_Horizontal",
              {pin: contacts.get(pin) for pin in ("S", "SN", "T", "TN", "R", "RN")},
              Manufacturer="Neutrik", MPN="NRJ6HF")


def _line_outputs(sheet):
    """2.1 Vrms, centred on ground. The ring has the impedance of the tip."""
    for n, (side, jack) in enumerate((("L", "J11"), ("R", "J10"))):
        ref = 420 + 5 * n
        source, tip, ring = f"LINE_{side}_SRC", f"LINE_OUT_{side}", f"LINE_OUT_{side}_COLD"
        resistor(sheet, f"R{ref}", "470R", f"DAC_OUT_{side}", source)
        capacitor(sheet, f"C{ref}", "2.2nF", source)
        resistor(sheet, f"R{ref + 1}", "470R", ring, "GND")
        capacitor(sheet, f"C{ref + 1}", "2.2nF", ring)
        resistor(sheet, f"R{ref + 2}", "100k", tip, "GND")
        jack_esd(sheet, f"D{400 + n}", tip, ring)
        _jack_635(sheet, jack, f"LINE OUT {side}", T=tip, R=ring, S="GND")


def _codec(sheet):
    """I2C address 0x18. Its own regulators make AVDD and DVDD from +3V3A.

    LDO_SELECT (pin 30) is a digital input, so it goes to IOVDD: at switch-off +3V3A
    outlasts +3V3, and 0.3 V above IOVDD is the limit."""
    sheet.add("U403", "parasample_main:TLV320AIC3204", "TLV320AIC3204",
              "Package_DFN_QFN:Texas_RHB0032E_VQFN-32-1EP_5x5mm_P0.5mm_EP3.45x3.45mm_ThermalVias",
              {"1": "AUDIO_MCLK", "2": "AUDIO_BCLK", "3": "AUDIO_LRCLK",
               "4": "AUDIO_DAC_PHONES", "5": "AUDIO_ADC",
               "6": "+3V3", "7": "GND", "28": "GND", "17": "GND", "33": "GND",
               "8": "GND", "12": "GND", "9": "I2C_SCL", "10": "I2C_SDA", "11": None,
               "13": "CODEC_IN1_L", "14": "CODEC_IN1_R", "15": "CODEC_IN2_L",
               "16": "CODEC_IN_UNUSED", "20": "CODEC_IN_UNUSED", "21": "CODEC_IN_UNUSED",
               "18": "CODEC_REF", "19": None, "22": None, "23": None, "32": None,
               "24": "CODEC_AVDD", "29": "CODEC_DVDD", "26": "+3V3A", "30": "+3V3",
               "25": "CODEC_HPL", "27": "CODEC_HPR", "31": "CODEC_RESET_N"},
              Manufacturer="Texas Instruments", MPN="TLV320AIC3204IRHBR")
    for n, net in enumerate(("+3V3A", "CODEC_AVDD", "CODEC_DVDD")):
        capacitor(sheet, f"C{430 + 2 * n}", "10uF", net)
        capacitor(sheet, f"C{431 + 2 * n}", "100nF", net)
    for net in ("CODEC_AVDD", "CODEC_DVDD"):
        sheet.power_flag(net)
    capacitor(sheet, "C436", "10uF", "CODEC_REF")
    capacitor(sheet, "C437", "1uF", "+3V3")
    capacitor(sheet, "C438", "100nF", "+3V3")
    capacitor(sheet, "C439", "100nF", "CODEC_IN_UNUSED")
    resistor(sheet, "R430", "10k", "CODEC_RESET_N", "GND")
    resistor(sheet, "R431", "4.7k", "+3V3", "I2C_SCL")
    resistor(sheet, "R432", "4.7k", "+3V3", "I2C_SDA")


def _headphones(sheet):
    for n, side in enumerate("LR"):
        ac, end = f"PHONES_{side}_AC", f"PHONES_{side}"
        sheet.add(f"C{440 + n}", "Device:C_Polarized", "220uF", "Capacitor_SMD:CP_Elec_6.3x5.8",
                  {"1": f"CODEC_HP{side}", "2": ac},
                  Manufacturer="Panasonic", MPN="EEE-FK0J221P", Rating="6.3V")
        resistor(sheet, f"R{440 + n}", "1k", ac, "GND")        # charges it behind the relay
        resistor(sheet, f"R{442 + n}", "10k", end, "GND")
    jack_esd(sheet, "D402", "PHONES_L", "PHONES_R")
    jack_35(sheet, "J5", "PHONES", T="PHONES_L", R="PHONES_R", S="GND", TN="PHONES_SMALL_NC")
    _jack_635(sheet, "J6", "PHONES", T="PHONES_L", R="PHONES_R", S="GND", SN="PHONES_LARGE_IN")


def _headphone_detection(sheet):
    """High with a plug in either jack. An empty 3.5 mm jack ties its extra contact to
    the tip, so R451 and C450 take the music out; an empty 6.35 mm jack grounds it."""
    resistor(sheet, "R450", "100k", "+3V3", "PHONES_SMALL_NC")
    resistor(sheet, "R451", "100k", "PHONES_SMALL_NC", "PHONES_SMALL_IN")
    capacitor(sheet, "C450", "1uF", "PHONES_SMALL_IN")
    resistor(sheet, "R452", "100k", "+3V3", "PHONES_LARGE_IN")
    sheet.add("D403", "Diode:BAT54C", "BAT54C", "Package_TO_SOT_SMD:SOT-23",
              {"1": "PHONES_SMALL_IN", "2": "PHONES_LARGE_IN", "3": "PHONES_EITHER"},
              Manufacturer="onsemi", MPN="BAT54CLT1G")
    resistor(sheet, "R453", "1M", "PHONES_EITHER", "GND")
    schmitt_buffer(sheet, "U404", "PHONES_EITHER", "PHONES_DETECT")
    capacitor(sheet, "C451", "100nF", "+3V3")


def _line_inputs(sheet):
    """2 Vrms becomes 0.43 Vrms; the codec takes 0.5."""
    for n, (side, jack) in enumerate((("L", "J9"), ("R", "J8"))):
        ref = 460 + 5 * n
        tip, node = f"LINE_IN_{side}", f"LINE_IN_{side}_DIV"
        jack_esd(sheet, f"D{404 + n}", tip, tip)
        resistor(sheet, f"R{ref}", "10k", tip, node)
        resistor(sheet, f"R{ref + 1}", "2.7k", node, "GND")
        capacitor(sheet, f"C{ref}", "1nF", node)            # radio frequencies
        capacitor(sheet, f"C{ref + 1}", "1uF", node, f"CODEC_IN1_{side}")
        _jack_635(sheet, jack, f"LINE IN {side}", T=tip, TN="GND", R="GND", S="GND")


def _amplifier_supplies(sheet):
    """+5 V and -3.3 V, so that the input can swing around ground."""
    sheet.add("U405", "Regulator_SwitchedCapacitor:TPS60403DBV", "TPS60403",
              "Package_TO_SOT_SMD:SOT-23-5",
              {"2": "+3V3", "1": "AMP_NEG_RAW", "3": "AMP_FLY_N", "5": "AMP_FLY_P", "4": "GND"},
              Manufacturer="Texas Instruments", MPN="TPS60403DBVR")
    capacitor(sheet, "C470", "1uF", "+3V3")
    capacitor(sheet, "C471", "1uF", "AMP_FLY_P", "AMP_FLY_N")
    capacitor(sheet, "C472", "1uF", "AMP_NEG_RAW")
    # +5V_A comes before +3V3 and goes after it. U406 then feeds its 5 mA into the
    # output of the idle pump, which stands +0.3 V at most.
    schottky(sheet, "D407", anode="AMP_NEG_RAW", cathode="GND")
    for n, (source, net) in enumerate((("+5V_A", "AMP_POS"), ("AMP_NEG_RAW", "AMP_NEG"))):
        resistor(sheet, f"R{470 + n}", "10R", source, net)
        capacitor(sheet, f"C{473 + 2 * n}", "10uF", net)
        capacitor(sheet, f"C{474 + 2 * n}", "100nF", net)
        sheet.power_flag(net)
        test_point(sheet, f"TP{400 + n}", net)


def _instrument_input(sheet):
    """Both amplifiers always run: unity for a guitar, 48 times for a microphone."""
    _jack_635(sheet, "J7", "MIC / GUITAR", T="INST_TIP", TN="GND", R="GND", S="GND")
    jack_esd(sheet, "D406", "INST_TIP", "INST_TIP")
    resistor(sheet, "R480", "470R", "INST_TIP", "INST_LIMITED")
    capacitor(sheet, "C480", "100nF", "INST_LIMITED", "INST_IN")
    resistor(sheet, "R481", "1M", "INST_IN", "GND")
    sheet.add("U406", "Amplifier_Operational:OPA1678", "OPA1678",
              "Package_SO:SOIC-8_3.9x4.9mm_P1.27mm",
              {"3": "INST_IN", "2": "GUITAR_OUT", "1": "GUITAR_OUT",
               "5": "INST_IN", "6": "MIC_FB", "7": "MIC_OUT", "8": "AMP_POS", "4": "AMP_NEG"},
              Manufacturer="Texas Instruments", MPN="OPA1678IDR")
    resistor(sheet, "R482", "22k", "MIC_OUT", "MIC_FB")
    resistor(sheet, "R483", "470R", "MIC_FB", "MIC_FB_AC")
    capacitor(sheet, "C481", "22uF", "MIC_FB_AC")             # gain 1 at DC
    # To about a third, which keeps the switch within its supply. An overdriven amplifier
    # still brings 1.6 V peak to IN2_L, more than the codec's 0.7 V: it clips, and the
    # divider keeps the current into its protection diodes below 1 mA.
    for n, source in enumerate(("GUITAR", "MIC")):
        ref = 484 + 3 * n
        resistor(sheet, f"R{ref}", "10k", f"{source}_OUT", f"{source}_DIV")
        resistor(sheet, f"R{ref + 1}", "4.7k", f"{source}_DIV", "GND")
        capacitor(sheet, f"C{482 + n}", "1uF", f"{source}_DIV", f"{source}_SW")
        resistor(sheet, f"R{ref + 2}", "100k", f"{source}_SW", "SWITCH_BIAS")
    resistor(sheet, "R490", "10k", "+3V3A", "SWITCH_BIAS")
    resistor(sheet, "R491", "10k", "SWITCH_BIAS", "GND")
    capacitor(sheet, "C484", "10uF", "SWITCH_BIAS")
    sheet.add("U407", "Analog_Switch:TS5A3159DBV", "TS5A3159", "Package_TO_SOT_SMD:SOT-23-6",
              {"3": "GUITAR_SW", "1": "MIC_SW", "4": "INST_SELECTED", "6": "INPUT_SELECT",
               "5": "+3V3A", "2": "GND"},
              Manufacturer="Texas Instruments", MPN="TS5A3159DBVR")
    resistor(sheet, "R492", "100k", "INPUT_SELECT", "GND")     # low: guitar
    capacitor(sheet, "C485", "100nF", "+3V3A")
    capacitor(sheet, "C486", "1uF", "INST_SELECTED", "CODEC_IN2_L")
