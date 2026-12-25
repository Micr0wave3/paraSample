"""Passive parts with their order codes, shared by the blocks of the main board.

Values are written as they appear on the schematic: "2.21k", "100nF".
"""

R0603 = "Resistor_SMD:R_0603_1608Metric"
C0603 = "Capacitor_SMD:C_0603_1608Metric"
C0805 = "Capacitor_SMD:C_0805_2012Metric"

CAPACITORS = {    # value: (manufacturer, order code, footprint, rating)
    "22pF": ("KEMET", "C0603C220J5GACTU", C0603, "50V C0G"),
    "1nF": ("KEMET", "C0603C102J5GACTU", C0603, "50V C0G"),
    "2.2nF": ("KEMET", "C0603C222J5GACTU", C0603, "50V C0G"),
    "47nF": ("Yageo", "CC0603KRX7R9BB473", C0603, "50V X7R"),
    "100nF": ("Yageo", "CC0603KRX7R9BB104", C0603, "50V X7R"),
    "1uF": ("Murata", "GRM188R71C105KA12D", C0603, "16V X7R"),
    "2.2uF": ("Murata", "GRM188R61E225KA12D", C0603, "25V X5R"),
    "4.7uF": ("Murata", "GRM21BZ71E475KE15L", C0805, "25V X7R"),
    "10uF": ("Yageo", "CC0805KRX5R7BB106", C0805, "16V X5R"),
    "22uF": ("Samsung", "CL21A226MAYNNNE", C0805, "25V X5R"),
}

# 0.1% values that Yageo has hardly or not in stock.
SUSUMU = {"1.8k": "RG1608P-182-B-T5", "31.6k": "RG1608P-3162-B-T5", "34.8k": "RG1608P-3482-B-T5"}


def _resistance_code(value):
    """Yageo's notation: 2.21k -> 2K21, 680R -> 680R, 1M -> 1M."""
    number, unit = value[:-1], value[-1].upper()
    whole, _, fraction = number.partition(".")
    return whole + unit + fraction


def resistor(sheet, ref, value, a, b, precise=False):
    """0603 resistor between nets a and b: 1%, or 0.1% thin film."""
    series, tolerance = ("RT0603BRD07", "0.1%") if precise else ("RC0603FR-07", "1%")
    manufacturer, code = "Yageo", f"{series}{_resistance_code(value)}L"
    if precise and value in SUSUMU:
        manufacturer, code = "Susumu", SUSUMU[value]
    sheet.add(ref, "Device:R", value, R0603, {"1": a, "2": b},
              Manufacturer=manufacturer, MPN=code, Tolerance=tolerance)


def capacitor(sheet, ref, value, net, other="GND"):
    manufacturer, code, footprint, rating = CAPACITORS[value]
    sheet.add(ref, "Device:C", value, footprint, {"1": net, "2": other},
              Manufacturer=manufacturer, MPN=code, Rating=rating)


def ferrite(sheet, ref, a, b):
    sheet.add(ref, "Device:FerriteBead", "600R@100MHz", "Inductor_SMD:L_0603_1608Metric",
              {"1": a, "2": b}, Manufacturer="Murata", MPN="BLM18AG601SN1D")


def nfet(sheet, ref, gate, source, drain):
    sheet.add(ref, "Transistor_FET:BSS138", "BSS138", "Package_TO_SOT_SMD:SOT-23",
              {"1": gate, "2": source, "3": drain}, Manufacturer="onsemi", MPN="BSS138")


def schmitt_buffer(sheet, ref, source, output):
    """On +3V3. Its input stands 5.5 V, also without supply."""
    sheet.add(ref, "74xGxx:74LVC1G17", "SN74LVC1G17", "Package_TO_SOT_SMD:SOT-23-5",
              {"1": None, "2": source, "3": "GND", "4": output, "5": "+3V3"},
              Manufacturer="Texas Instruments", MPN="SN74LVC1G17DBVR")


def jack_esd(sheet, ref, a, b, common="GND"):
    """Two clamps for signals of up to 13 V either way."""
    sheet.add(ref, "Device:D_TVS_Dual_AAC", "TPD2E007", "Package_TO_SOT_SMD:SOT-323_SC-70",
              {"1": a, "2": b, "3": common},
              Manufacturer="Texas Instruments", MPN="TPD2E007DCKR")


def jack_35(sheet, ref, name, **contacts):
    """3.5 mm TRS jack. Contacts not named stay open."""
    sheet.add(ref, "Connector_Audio:AudioJack3_SwitchTR", name,
              "Connector_Audio:Jack_3.5mm_CUI_SJ1-3535NG_Horizontal",
              {pin: contacts.pop(pin, None) for pin in ("S", "T", "TN", "R", "RN")},
              Manufacturer="Same Sky", MPN="SJ1-3535NG", **contacts)


def schottky(sheet, ref, anode, cathode):
    sheet.add(ref, "Device:D_Schottky", "MBR0520L", "Diode_SMD:D_SOD-123",
              {"1": cathode, "2": anode}, Manufacturer="onsemi", MPN="MBR0520LT1G")


def test_point(sheet, ref, net):
    sheet.add(ref, "Connector:TestPoint", net, "TestPoint:TestPoint_Pad_D1.5mm", {"1": net})


def ground_point(sheet, ref):
    """Plated hole: takes a probe tip, or a soldered wire for a scope ground clip."""
    sheet.add(ref, "Connector:TestPoint", "GND",
              "TestPoint:TestPoint_THTPad_D2.0mm_Drill1.0mm", {"1": "GND"})
