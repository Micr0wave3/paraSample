"""Writes portmap.json: which XU316 port bit carries which signal.

SIGNALS is the only thing to edit. GPIO names and package pins are looked up in
xu316_pins.csv. Directions are seen from the XU316.

    python hardware/main/gen_portmap.py
"""
import csv
import json
from pathlib import Path

HERE = Path(__file__).resolve().parent
PINS = HERE / "xu316_pins.csv"
OUTPUT = HERE / "portmap.json"


def port(tile, name, direction, *signals):
    """(signal, tile, port, bit, dir) for consecutive bits of a port, from bit 0."""
    return [(signal, tile, name, bit, direction) for bit, signal in enumerate(signals)]


# DAC_UNMUTE and CARD_POWER_EN are active high: every XU316 pin is pulled low
# during reset, which must mean muted and card off.
SIGNALS = [
    # Tile 0: flash (boot ROM pins), clock in, control, panel, MIDI
    *port(0, "1B", "out", "FLASH_CS_N"),
    *port(0, "1C", "out", "FLASH_SCLK"),
    *port(0, "4B", "bidir", "FLASH_IO0", "FLASH_IO1", "FLASH_IO2", "FLASH_IO3"),
    *port(0, "1D", "in", "MCLK_IN"),
    *port(0, "1L", "bidir", "I2C_SCL"),
    *port(0, "1M", "bidir", "I2C_SDA"),
    *port(0, "1N", "out", "UART_M2P"),
    *port(0, "1O", "in", "UART_P2M"),
    *port(0, "1A", "in", "MIDI_RX"),
    *port(0, "1P", "out", "MIDI_TX"),
    *port(0, "4E", "out", "PANEL_RUN", "PANEL_BOOT", "SPARE_OUT0", "SPARE_OUT1"),
    *port(0, "4F", "in", "CARD_DETECT_N", "PHONES_DETECT", "CARD_FAULT_N", "SPARE_IN1"),
    # Tile 1: audio, card, PSRAM, control outputs
    *port(1, "1B", "out", "I2S_LRCLK"),
    *port(1, "1C", "out", "I2S_BCLK"),
    *port(1, "1D", "out", "MCLK_OUT"),
    *port(1, "1P", "out", "I2S_DAC_MAIN"),
    *port(1, "1O", "out", "I2S_DAC_PHONES"),
    *port(1, "1N", "in", "I2S_ADC"),
    *port(1, "1G", "out", "CARD_CLK"),
    *port(1, "1F", "bidir", "CARD_CMD"),
    *port(1, "4C", "bidir", "CARD_D0", "CARD_D1", "CARD_D2", "CARD_D3"),
    *port(1, "1I", "out", "PSRAM_CLK"),
    *port(1, "1K", "out", "PSRAM_CSA_N"),
    *port(1, "1L", "out", "PSRAM_CSB_N"),
    *port(1, "8C", "bidir", *(f"PSRAM_D{n}" for n in range(8))),
    *port(1, "4D", "out", "DAC_UNMUTE", "CODEC_RESET_N", "CARD_POWER_EN", "INPUT_SELECT"),
]


def build():
    with PINS.open(newline="", encoding="ascii") as handle:
        rows = list(csv.DictReader(handle))
    entries = []
    for signal, tile, name, bit, direction in SIGNALS:
        column = f"port{name[0]}"
        (row,) = [r for r in rows
                  if r["name"].startswith(f"X{tile}D") and r[column] == f"{name}{bit}"]
        entries.append({"signal": signal, "tile": tile, "port": name, "bit": bit,
                        "gpio": row["name"], "pin": int(row["pin"]), "dir": direction})
    return entries


def render():
    """The file's content: one entry per line."""
    return "[\n%s\n]\n" % ",\n".join("  " + json.dumps(entry) for entry in build())


if __name__ == "__main__":
    OUTPUT.write_text(render(), encoding="utf-8", newline="\n")
