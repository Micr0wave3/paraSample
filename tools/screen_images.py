"""Compares the screen pictures of test_screen with docs/screens, pixel for pixel.

    python tools/screen_images.py check   <build folder>
    python tools/screen_images.py approve <build folder>

The test program writes PPM files into <build folder>/screens. "approve" makes
them the approved PNG files, and all.png, a sheet of all of them; look at every
changed picture before committing it. Standard library only.
"""

import shutil
import struct
import subprocess
import sys
import zlib
from pathlib import Path

APPROVED = Path(__file__).resolve().parent.parent / "docs" / "screens"
SHEET = "all"
SHEET_COLUMNS = 4
GAP = 8
# The order on the sheet: by the first word of a picture's name.
ORDER = ["play", "edit", "sample", "looper", "effect", "pattern", "step",
         "mixer", "dj", "files", "settings", "message", "starting"]


def read_ppm(path):
    data = path.read_bytes()
    magic, size, _, pixels = data.split(b"\n", 3)
    width, height = map(int, size.split())
    assert magic == b"P6" and len(pixels) == width * height * 3, path
    return width, height, pixels


def chunk(kind, body):
    return (struct.pack(">I", len(body)) + kind + body
            + struct.pack(">I", zlib.crc32(kind + body)))


def write_png(path, width, height, pixels):
    rows = b"".join(b"\0" + pixels[y * width * 3:(y + 1) * width * 3]
                    for y in range(height))
    header = struct.pack(">IIBBBBB", width, height, 8, 2, 0, 0, 0)
    path.write_bytes(b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", header)
                     + chunk(b"IDAT", zlib.compress(rows, 9)) + chunk(b"IEND", b""))


def read_png(path):
    """8-bit RGB without interlace, with any of the row filters."""
    data = path.read_bytes()
    at, idat, header = 8, b"", None
    while at < len(data):
        length, kind = struct.unpack(">I4s", data[at:at + 8])
        body = data[at + 8:at + 8 + length]
        if kind == b"IHDR":
            header = struct.unpack(">IIBBBBB", body)
        elif kind == b"IDAT":
            idat += body
        at += 12 + length
    width, height, depth, colour, _, _, interlace = header
    assert (depth, colour, interlace) == (8, 2, 0), f"{path}: not 8-bit RGB"
    raw = zlib.decompress(idat)
    stride = width * 3
    out = bytearray()
    above = bytearray(stride)
    for y in range(height):
        kind = raw[y * (stride + 1)]
        row = bytearray(raw[y * (stride + 1) + 1:(y + 1) * (stride + 1)])
        for i in range(stride if kind else 0):
            a = row[i - 3] if i >= 3 else 0
            b = above[i]
            c = above[i - 3] if i >= 3 else 0
            p = a + b - c
            nearest = min((abs(p - a), 0, a), (abs(p - b), 1, b), (abs(p - c), 2, c))[2]
            row[i] = (row[i] + (0, a, b, (a + b) // 2, nearest)[kind]) & 255
        out += row
        above = row
    return width, height, bytes(out)


def sheet(pictures):
    """All pictures in a grid, in the order given, on grey."""
    width, height = pictures[0][0], pictures[0][1]
    rows = (len(pictures) + SHEET_COLUMNS - 1) // SHEET_COLUMNS
    total_w = SHEET_COLUMNS * (width + GAP) + GAP
    total_h = rows * (height + GAP) + GAP
    out = bytearray([96]) * (total_w * total_h * 3)
    for n, (_, _, pixels) in enumerate(pictures):
        x = GAP + n % SHEET_COLUMNS * (width + GAP)
        y = GAP + n // SHEET_COLUMNS * (height + GAP)
        for row in range(height):
            to = ((y + row) * total_w + x) * 3
            out[to:to + width * 3] = pixels[row * width * 3:(row + 1) * width * 3]
    return total_w, total_h, bytes(out)


def main(mode, build):
    build = Path(build).resolve()
    drawn = build / "screens"
    shutil.rmtree(drawn, ignore_errors=True)
    drawn.mkdir(parents=True)
    program = next(p for p in (build / "test_screen.exe", build / "test_screen")
                   if p.exists())
    if subprocess.run([str(program), str(drawn)], capture_output=True).returncode:
        print("FAIL screen pictures: test_screen failed")
        return 1
    files = sorted(drawn.glob("*.ppm"),
                   key=lambda p: (ORDER.index(p.stem.split("-")[0]), p.stem))
    made = {p.stem: read_ppm(p) for p in files}
    made_sheet = sheet(list(made.values()))

    if mode == "approve":
        APPROVED.mkdir(parents=True, exist_ok=True)
        for old in APPROVED.glob("*.png"):
            old.unlink()
        for name, picture in made.items():
            write_png(APPROVED / f"{name}.png", *picture)
        write_png(APPROVED / f"{SHEET}.png", *made_sheet)
        print(f"approved {len(made)} pictures in {APPROVED}")
        return 0

    wanted = dict(made, **{SHEET: made_sheet})
    wrong = []
    for name, picture in wanted.items():
        path = APPROVED / f"{name}.png"
        if not path.exists():
            wrong.append(f"{name}: not approved yet")
        elif read_png(path) != picture:
            wrong.append(f"{name}: differs, new picture in {drawn}")
    wrong += [f"{p.stem}: approved but no longer drawn"
              for p in APPROVED.glob("*.png") if p.stem not in wanted]
    for line in wrong:
        print("FAIL screen picture", line)
    if not wrong:
        print(f"PASS screen pictures ({len(made)} and the sheet)")
    return 1 if wrong else 0


if __name__ == "__main__":
    if len(sys.argv) != 3 or sys.argv[1] not in ("check", "approve"):
        sys.exit(__doc__)
    sys.exit(main(sys.argv[1], sys.argv[2]))
