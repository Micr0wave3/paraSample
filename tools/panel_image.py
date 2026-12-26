"""Makes the panel's image files from linked programs.

    python tools/panel_image.py application IN.bin OUT.uf2 [OUT.img]
    python tools/panel_image.py bootloader  IN.bin OUT.uf2
    python tools/panel_image.py flash       IN.bin OUT.uf2

application  OUT.uf2 fills image slot 0, marked as good, and writes an empty
             record for slot 1, so that an older image there cannot start.
             OUT.img is what the main board sends in an update: the slot's record
             (28 bytes: magic, format, board, size, CRC-32, number, CRC-32 of the
             record), then the application. The number is the firmware version from
             firmware/panel/core/version.h, major * 256 + minor; the record is not
             sent to the panel
bootloader   the start of flash, at most 64 KB
flash        any other program that starts at the beginning of the RP2350's flash

The layout is that of firmware/panel/core/flash_dev.h and boot/slots.h;
tools/tests/test_panel_image.py compares them.
"""
import re
import struct
import sys
import zlib
from pathlib import Path

FLASH = 0x10000000
RAM = 0x20000000
SECTOR, PAGE = 4096, 256
BOOT_BYTES = 0x10000
SLOTS = (0x40000, 0xC0000)
IMAGE_MAX = 0x70000
CONFIRMED_PAGE = 4
MAGIC, FORMAT, BOARD = 0x49535350, 1, 1
CONFIRMED = 0x4B4F4B4F
UF2_FAMILY = 0xE48BFF59  # RP2350, Arm, secure
VERSION_H = Path(__file__).resolve().parents[1] / "firmware/panel/core/version.h"


def version():
    """major * 256 + minor of the panel firmware."""
    text = VERSION_H.read_text(encoding="utf-8")
    major, minor = (int(re.search(rf"#define PANEL_VERSION_{part} (\d+)", text)[1])
                    for part in ("MAJOR", "MINOR"))
    assert major < 256 and minor < 256
    return major << 8 | minor


def record(image, number=1):
    head = struct.pack("<6I", MAGIC, FORMAT, BOARD, len(image), zlib.crc32(image), number)
    return head + struct.pack("<I", zlib.crc32(head))


def slot(image):
    """The slot's content, from its start."""
    pages = [b"\xff" * PAGE for _ in range(SECTOR // PAGE)]
    pages[0] = record(image).ljust(PAGE, b"\xff")
    pages[CONFIRMED_PAGE] = struct.pack("<I", CONFIRMED).ljust(PAGE, b"\xff")
    return b"".join(pages) + image


def uf2(parts):
    """parts: (address, bytes) on page borders."""
    pages = []
    for address, data in parts:
        assert address % PAGE == 0
        for at in range(0, len(data), PAGE):
            pages.append((address + at, data[at:at + PAGE].ljust(PAGE, b"\xff")))
    return b"".join(
        struct.pack("<8I", 0x0A324655, 0x9E5D5157, 0x2000, address, PAGE, n, len(pages),
                    UF2_FAMILY) + data.ljust(476, b"\0") + struct.pack("<I", 0x0AB16F30)
        for n, (address, data) in enumerate(pages))


def check_application(image):
    stack, entry = struct.unpack_from("<2I", image)
    if not (len(image) <= IMAGE_MAX and RAM < stack <= RAM + 0x82000 and entry & 1
            and RAM < entry < RAM + len(image)):
        raise SystemExit(f"not a RAM program that fits a slot: {len(image)} bytes, "
                         f"stack {stack:08x}, entry {entry:08x}")


def check_bootloader(image):
    stack, entry = struct.unpack_from("<2I", image)
    if len(image) > BOOT_BYTES or not (entry & 1 and FLASH < entry < FLASH + len(image)):
        raise SystemExit(f"not a bootloader that fits: {len(image)} bytes, entry {entry:08x}")


def main(kind, source, uf2_file, img_file=None):
    program = Path(source).read_bytes()
    if kind == "application":
        check_application(program)
        parts = [(FLASH + SLOTS[0], slot(program)), (FLASH + SLOTS[1], b"\xff" * SECTOR)]
        limit = IMAGE_MAX
    elif kind == "bootloader":
        check_bootloader(program)
        parts, limit = [(FLASH, program)], BOOT_BYTES
    elif kind == "flash":
        parts, limit = [(FLASH, program)], None
    else:
        raise SystemExit(__doc__)
    Path(uf2_file).write_bytes(uf2(parts))
    if img_file:
        Path(img_file).write_bytes(record(program, version()) + program)
    print(f"{uf2_file}: {len(program)} bytes" + (f" of {limit}" if limit else ""))


if __name__ == "__main__":
    main(*sys.argv[1:])
