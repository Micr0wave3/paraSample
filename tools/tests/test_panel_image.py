"""Checks tools/panel_image.py against the C headers and its own output."""
import contextlib
import io
import re
import struct
import tempfile
import unittest
import zlib
from pathlib import Path

from tools import panel_image as pi

ROOT = Path(__file__).resolve().parents[2]
PANEL = ROOT / "firmware" / "panel"

# The record of the 16 bytes 0 to 15 as image number 7. test_record in
# firmware/panel/tests/test_update.c has the same bytes.
RECORD = bytes.fromhex("50535349 01000000 01000000 10000000 88e2cece 07000000 8b95c5af")


def defined(header, name):
    text = (PANEL / header).read_text(encoding="utf-8")
    return re.search(rf"#define {name}(?:\(i\))? (.+?) *(?:/\*.*)?$", text, re.M)[1]


def unpack_uf2(data):
    """{address: page}; checks every block."""
    pages = {}
    for n in range(len(data) // 512):
        block = data[512 * n:512 * n + 512]
        magic0, magic1, flags, address, size, number, total, family = struct.unpack_from("<8I", block)
        assert (magic0, magic1, flags) == (0x0A324655, 0x9E5D5157, 0x2000)
        assert (size, number, total) == (256, n, len(data) // 512)
        assert family == 0xE48BFF59 and block[-4:] == struct.pack("<I", 0x0AB16F30)
        assert address not in pages
        pages[address] = block[32:288]
    return pages


class PanelImage(unittest.TestCase):
    def test_constants(self):
        value = lambda header, name: int(defined(header, name).rstrip("u"), 0)
        self.assertEqual(value("core/flash_dev.h", "FLASH_SECTOR"), pi.SECTOR)
        self.assertEqual(value("core/flash_dev.h", "FLASH_PAGE"), pi.PAGE)
        self.assertEqual(value("core/flash_dev.h", "FLASH_BOOT_BYTES"), pi.BOOT_BYTES)
        self.assertEqual(defined("core/flash_dev.h", "FLASH_SLOT_AT"),
                         "(0x40000u + (uint32_t)(i) * 0x80000u)")
        self.assertEqual(pi.SLOTS, (0x40000, 0x40000 + 0x80000))
        self.assertEqual(value("boot/slots.h", "SLOT_IMAGE_MAX"), pi.IMAGE_MAX)
        self.assertEqual(value("boot/slots.h", "SLOT_RAM_BASE"), pi.RAM)
        self.assertEqual(value("boot/slots.h", "SLOT_MAGIC"), pi.MAGIC)
        self.assertEqual(value("boot/slots.h", "SLOT_FORMAT"), pi.FORMAT)
        self.assertEqual(value("boot/slots.h", "SLOT_TRIES") + 1, pi.CONFIRMED_PAGE)
        self.assertEqual(value("boot/slots.c", "CONFIRMED_WORD"), pi.CONFIRMED)

    def test_record(self):
        self.assertEqual(pi.record(bytes(range(16)), 7), RECORD)

    def test_slot_and_uf2(self):
        image = bytes(i * 7 & 0xFF for i in range(5000))
        slot = pi.slot(image)
        self.assertEqual(slot[pi.SECTOR:], image)
        self.assertEqual(slot[:28], pi.record(image))
        self.assertEqual(set(slot[256:1024]), {0xFF})  # no start counted yet
        self.assertEqual(struct.unpack_from("<I", slot, 16)[0], zlib.crc32(image))
        pages = unpack_uf2(pi.uf2([(0x10040000, slot), (0x100C0000, b"\xff" * 4096)]))
        got = b"".join(pages[a] for a in sorted(pages) if a < 0x100C0000)
        self.assertEqual(got[:len(slot)], slot)
        self.assertEqual({a >> 12 for a in pages}, {0x10040, 0x10041, 0x10042, 0x100C0})
        # the bootloader and the calibration are not in it
        self.assertGreaterEqual(min(pages), 0x10040000)

    def test_files(self):
        ram = struct.pack("<2I", 0x20082000, 0x20000009) + bytes(range(200))
        rom = struct.pack("<2I", 0x20082000, 0x10000009) + bytes(range(200))
        with tempfile.TemporaryDirectory() as folder, contextlib.redirect_stdout(io.StringIO()):
            source, uf2, img = (Path(folder) / n for n in ("a.bin", "a.uf2", "a.img"))
            source.write_bytes(ram)
            pi.main("application", source, uf2)
            self.assertFalse(img.exists())
            pi.main("application", source, uf2, img)
            # the record's number is the firmware version, for the main board
            version = (int(defined("core/version.h", "PANEL_VERSION_MAJOR")) * 256
                       + int(defined("core/version.h", "PANEL_VERSION_MINOR")))
            self.assertEqual(img.read_bytes(), pi.record(ram, version) + ram)
            self.assertEqual(pi.version(), version)
            self.assertEqual({a >> 12 for a in unpack_uf2(uf2.read_bytes())},
                             {0x10040, 0x10041, 0x100C0})
            source.write_bytes(rom)
            for kind in "bootloader", "flash":
                pi.main(kind, source, uf2)
                self.assertEqual(list(unpack_uf2(uf2.read_bytes())), [0x10000000])
            for kind in "application", "other":
                with self.assertRaises(SystemExit):
                    pi.main(kind, source, uf2)

    def test_refuses_other_programs(self):
        good = struct.pack("<2I", 0x20082000, 0x20000005) + bytes(100)
        pi.check_application(good)
        for bad in (struct.pack("<2I", 0x20082000, 0x10000005) + bytes(100),
                    good + bytes(pi.IMAGE_MAX)):
            with self.assertRaises(SystemExit):
                pi.check_application(bad)
        with self.assertRaises(SystemExit):
            pi.check_bootloader(good)


if __name__ == "__main__":
    unittest.main()
