"""Writes main.kicad_sch, one flat sheet built from the modules in blocks/.

Each block has add(sheet, ports), where ports is portmap.json by signal name, and
its own range of reference numbers, so adding a block renames nothing.

    python hardware/main/gen_schematic.py
"""
import json
import sys
from pathlib import Path

HERE = Path(__file__).resolve().parent
ROOT = HERE.parents[1]
sys.path.insert(0, str(ROOT))

from hardware.main.blocks import audio, core, io, memory, power  # noqa: E402
from tools.kisch import Q, Sheet, _dump  # noqa: E402

BLOCKS = (power, core, memory, audio, io)
OUTPUT = HERE / "main.kicad_sch"


def build():
    entries = json.loads((HERE / "portmap.json").read_text(encoding="utf-8"))
    ports = {entry["signal"]: entry for entry in entries}
    sheet = Sheet("paraSample main board")
    for block in BLOCKS:
        block.add(sheet, ports)
    return sheet


def footprint_table():
    """Lets KiCad find the project footprints next to the board."""
    return _dump(["fp_lib_table", ["version", "7"],
                  ["lib", ["name", Q("parasample_main")], ["type", Q("KiCad")],
                   ["uri", Q("${KIPRJMOD}/../lib/parasample_main.pretty")],
                   ["options", Q("")], ["descr", Q("")]]]) + "\n"


if __name__ == "__main__":
    build().write(OUTPUT)
    (HERE / "fp-lib-table").write_text(footprint_table(), encoding="utf-8", newline="\n")
