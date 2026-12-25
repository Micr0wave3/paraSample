"""Assembly drawings for soldering by hand: every reference, pin 1 and polarity.

Each side gets one page with the whole board and enlarged pages with its quarters.
A side with a chip of many pins also gets a page around that chip. The back is
drawn as it is seen from the back. Needs pcbnew.

The PDF is written here because KiCad's own plot prints only the texts that fit
the silkscreen, and it stays byte for byte the same from run to run.
"""
import math

import pcbnew

PAGE = (210.0, 297.0)                       # A4, mm
MARGIN, HEADER = 10.0, 20.0
OVERLAP = 5.0                               # of neighbouring enlarged pages
MANY_PINS, AROUND = 40, 8.0                 # a chip that gets its own page, and its margin
# Footprints that may be soldered either way round, by the start of their name.
SYMMETRIC = ("R_", "C_", "SW_SPST", "TestPoint", "MountingHole")

PIN1, DIN, PALE = (1.0, 0.6, 0.6), (0.55, 0.75, 1.0), (0.87, 0.87, 0.87)
BLACK, GREY = (0.0, 0.0, 0.0), (0.45, 0.45, 0.45)


def mm(value):
    return pcbnew.ToMM(value)


def box_of(rect):
    return mm(rect.GetLeft()), mm(rect.GetTop()), mm(rect.GetRight()), mm(rect.GetBottom())


def outline_of(fp, layer):
    """The part's body on the fabrication layer, as lists of points."""
    lines = []
    for item in fp.GraphicalItems():
        if item.GetLayer() != layer or item.GetClass() != "PCB_SHAPE":
            continue
        kind = item.GetShape()
        ends = [item.GetStart(), item.GetEnd()]
        if kind == pcbnew.SHAPE_T_SEGMENT:
            points = ends
        elif kind == pcbnew.SHAPE_T_RECT:
            points = list(item.GetRectCorners())
            points.append(points[0])
        elif kind == pcbnew.SHAPE_T_ARC:
            points = [ends[0], item.GetArcMid(), ends[1]]
        elif kind == pcbnew.SHAPE_T_CIRCLE:
            centre, radius = item.GetCenter(), item.GetRadius()
            points = [pcbnew.VECTOR2I(int(centre.x + radius * math.cos(n * math.pi / 16)),
                                      int(centre.y + radius * math.sin(n * math.pi / 16)))
                      for n in range(33)]
        elif kind == pcbnew.SHAPE_T_POLY:
            chain = item.GetPolyShape().Outline(0)
            points = [chain.CPoint(n) for n in range(chain.PointCount())]
            points.append(points[0])
        else:
            continue
        lines.append([(mm(p.x), mm(p.y)) for p in points])
    return lines


def pad_mark(fp, pad):
    """The colour that says which way round the part goes."""
    name = str(fp.GetFPID().GetLibItemName())
    functions = [p.GetPinFunction() for p in fp.Pads()]
    if name.startswith("LED_") and any(f.startswith("DIN") for f in functions):
        return DIN if pad.GetPinFunction().startswith("DIN") else None
    if name.startswith(SYMMETRIC):
        return None
    return PIN1 if pad.GetNumber() == "1" else None


class Part:
    def __init__(self, fp):
        self.ref = fp.GetReference()
        self.back = fp.IsFlipped()
        layer = pcbnew.B_Fab if self.back else pcbnew.F_Fab
        courtyard = fp.GetCourtyard(pcbnew.B_CrtYd if self.back else pcbnew.F_CrtYd)
        self.lines = outline_of(fp, layer)
        pads = [(box_of(p.GetBoundingBox()), p.GetShape() == pcbnew.PAD_SHAPE_CIRCLE,
                 pad_mark(fp, p), p.GetNumber()) for p in fp.Pads()]
        # What is part of the board itself, as a force pad, has nothing to solder.
        self.copper_only = fp.IsExcludedFromBOM()
        self.pads = [] if self.copper_only else pads
        self.marked = any(p[2] for p in self.pads)
        if courtyard.OutlineCount():
            self.box = box_of(courtyard.BBox())
        else:
            boxes = [p[0] for p in pads]
            self.box = (min(b[0] for b in boxes), min(b[1] for b in boxes),
                        max(b[2] for b in boxes), max(b[3] for b in boxes))
        # An addressable LED is too small to carry its name and show its DIN corner.
        # So is a marked chip part under 2 mm wide, as an 0603 LED.
        x0, y0, x1, y1 = self.box
        small = self.marked and len(self.pads) == 2 and min(x1 - x0, y1 - y0) < 2.0
        self.name_above = small or any(p[2] == DIN for p in self.pads)
        if not self.lines:
            x0, y0, x1, y1 = self.box
            self.lines = [[(x0, y0), (x1, y0), (x1, y1), (x0, y1), (x0, y0)]]
        self.polarised_capacitor = str(fp.GetFPID().GetLibItemName()).startswith("CP_")

    @property
    def centre(self):
        x0, y0, x1, y1 = self.box
        return (x0 + x1) / 2, (y0 + y1) / 2


class Page:
    """Drawing commands in mm from the top left of an A4 page."""

    def __init__(self):
        self.ops = []

    def point(self, x, y):
        return f"{x * 72 / 25.4:.2f} {(PAGE[1] - y) * 72 / 25.4:.2f}"

    def path(self, points, width, colour=BLACK):
        self.ops.append("%.3g %.3g %.3g RG %.3f w" % (*colour, width * 72 / 25.4))
        self.ops.append(" ".join(f"{self.point(*p)} {'m' if n == 0 else 'l'}"
                                 for n, p in enumerate(points)) + " S")

    def shape(self, x0, y0, x1, y1, round_, fill):
        if round_:
            cx, cy, r = (x0 + x1) / 2, (y0 + y1) / 2, (x1 - x0) / 2
            points = [(cx + r * math.cos(n * math.pi / 12), cy + r * math.sin(n * math.pi / 12))
                      for n in range(24)]
        else:
            points = [(x0, y0), (x1, y0), (x1, y1), (x0, y1)]
        self.ops.append("%.3g %.3g %.3g rg 0.45 0.45 0.45 RG 0.15 w" % fill)
        self.ops.append(" ".join(f"{self.point(*p)} {'m' if n == 0 else 'l'}"
                                 for n, p in enumerate(points)) + " h B")

    def text(self, x, y, size, string, upright=False):
        """`string` with its baseline starting at x, y. `size` is in mm."""
        points = size * 72 / 25.4
        turn = "0 1 -1 0" if upright else "1 0 0 1"
        string = string.replace("\\", "\\\\").replace("(", "\\(").replace(")", "\\)")
        self.ops.append(f"0 0 0 rg BT /F1 {points:.2f} Tf {turn} {self.point(x, y)} Tm "
                        f"({string}) Tj ET")


def draw_part(page, part, to_page, scale, crowded):
    def rect(box):
        a, b = to_page(box[0], box[1]), to_page(box[2], box[3])
        return min(a[0], b[0]), min(a[1], b[1]), max(a[0], b[0]), max(a[1], b[1])

    for box, round_, mark, number in part.pads:
        page.shape(*rect(box), round_, mark or PALE)
        if part.polarised_capacitor and number == "1":
            x0, y0, x1, y1 = rect(box)
            cx, cy, arm = (x0 + x1) / 2, (y0 + y1) / 2, min(x1 - x0, y1 - y0) / 3
            page.path([(cx - arm, cy), (cx + arm, cy)], 0.3)
            page.path([(cx, cy - arm), (cx, cy + arm)], 0.3)
    for line in part.lines:
        page.path([to_page(*p) for p in line], 0.1, GREY)

    x0, y0, x1, y1 = rect(part.box)
    width, height = x1 - x0, y1 - y0
    upright = height > 1.3 * width
    if upright:
        width, height = height, width
    letters = 0.62 * len(part.ref)          # width of the text at size 1
    share = 0.75 if part.marked else 0.95   # leave the marked pads in view
    size = min(2.2 * scale, share * width / letters, 0.85 * height)
    cx, cy = (x0 + x1) / 2, (y0 + y1) / 2
    if part.name_above:                     # not bound by the body: large enough to read
        upright, size = False, 1.1 * scale
        cy = y0 - 0.45 * size
    elif crowded:                           # other parts inside: write along the top
        cy = y0 + 0.9 * size
    if upright:
        page.text(cx + 0.36 * size, cy + size * letters / 2, size, part.ref, True)
    else:
        page.text(cx - size * letters / 2, cy + 0.36 * size, size, part.ref)


def draw_page(title, parts, size, window, mirrored):
    """One page showing `window` of the board, in mm as seen from that side."""
    page = Page()
    left, top, right, bottom = window
    scale = min((PAGE[0] - 2 * MARGIN) / (right - left),
                (PAGE[1] - 2 * MARGIN - HEADER) / (bottom - top))
    x_board, y_board, width, height = size

    def to_page(x, y):
        x, y = x - x_board, y - y_board
        if mirrored:
            x = width - x
        return MARGIN + (x - left) * scale, MARGIN + HEADER + (y - top) * scale

    page.text(MARGIN, MARGIN + 4, 4.0, title)
    page.text(MARGIN, MARGIN + 9.5, 2.6, f"Enlarged {scale:.2f} times when printed at 100 %.  "
              "Red pad: pin 1 (on a diode or LED 0603: the cathode).")
    page.text(MARGIN, MARGIN + 13.5, 2.6, "Blue pad: DIN (data in) of an addressable LED; for its "
              "mark see the parts list.  Plus sign: positive lead.")
    x0, y0 = MARGIN - 1, MARGIN + HEADER - 1
    x1 = MARGIN + (right - left) * scale + 1
    y1 = MARGIN + HEADER + (bottom - top) * scale + 1
    page.ops.append("q %s m %s l %s l %s l h W n" % tuple(
        page.point(*p) for p in ((x0, y0), (x1, y0), (x1, y1), (x0, y1))))
    board = [(x_board, y_board), (x_board + width, y_board),
             (x_board + width, y_board + height), (x_board, y_board + height), (x_board, y_board)]
    page.path([to_page(*p) for p in board], 0.3)
    for part in sorted(parts, key=lambda p: not p.copper_only):      # those underneath
        bx0, by0, bx1, by1 = part.box
        crowded = any(o is not part and bx0 < o.centre[0] < bx1 and by0 < o.centre[1] < by1
                      and (o.box[2] - o.box[0]) < (bx1 - bx0) / 2 for o in parts)
        draw_part(page, part, to_page, scale, crowded)
    page.ops.append("Q")
    return "\n".join(page.ops)


def write_pdf(path, streams):
    kids = " ".join(f"{4 + 2 * n} 0 R" for n in range(len(streams)))
    objects = ["<< /Type /Catalog /Pages 2 0 R >>",
               f"<< /Type /Pages /Kids [{kids}] /Count {len(streams)} >>",
               "<< /Type /Font /Subtype /Type1 /BaseFont /Helvetica >>"]
    size = " ".join(f"{v * 72 / 25.4:.2f}" for v in PAGE)
    for n, stream in enumerate(streams):
        objects.append(f"<< /Type /Page /Parent 2 0 R /MediaBox [0 0 {size}] "
                       f"/Resources << /Font << /F1 3 0 R >> >> /Contents {5 + 2 * n} 0 R >>")
        objects.append(f"<< /Length {len(stream) + 1} >>\nstream\n{stream}\nendstream")
    data, offsets = b"%PDF-1.4\n", []
    for number, body in enumerate(objects, 1):
        offsets.append(len(data))
        data += f"{number} 0 obj\n{body}\nendobj\n".encode("latin-1")
    table = "".join(f"{offset:010d} 00000 n \n" for offset in offsets)
    data += (f"xref\n0 {len(objects) + 1}\n0000000000 65535 f \n{table}trailer\n"
             f"<< /Size {len(objects) + 1} /Root 1 0 R >>\n"
             f"startxref\n{len(data)}\n%%EOF\n").encode("latin-1")
    path.write_bytes(data)


def draw(board, name, path):
    outline = board.GetBoardEdgesBoundingBox()
    line = board.GetDesignSettings().GetLineThickness(pcbnew.Edge_Cuts)
    outline.Inflate(-line // 2)             # the box includes the drawn line's width
    size = (mm(outline.GetLeft()), mm(outline.GetTop()),
            mm(outline.GetWidth()), mm(outline.GetHeight()))
    width, height = size[2], size[3]
    parts = sorted((Part(fp) for fp in board.GetFootprints()), key=lambda p: p.ref)
    pages = []
    for back, side in ((False, "FRONT, seen from the front"),
                       (True, "BACK, seen from the back (mirrored)")):
        mine = [p for p in parts if p.back == back]
        if not mine:
            continue
        pages.append(draw_page(f"{side}: {name}, whole board", mine, size,
                               (0, 0, width, height), back))
        across, down = 2, 2
        for row in range(down):
            for column in range(across):
                window = (max(0, column * width / across - OVERLAP),
                          max(0, row * height / down - OVERLAP),
                          min(width, (column + 1) * width / across + OVERLAP),
                          min(height, (row + 1) * height / down + OVERLAP))
                corner = f"{('top', 'bottom')[row]} {('left', 'right')[column]}"
                pages.append(draw_page(f"{side}: {name}, {corner} quarter", mine, size,
                                       window, back))
        for chip in (p for p in mine if len(p.pads) > MANY_PINS):
            x0, y0, x1, y1 = chip.box
            x0, x1 = x0 - size[0], x1 - size[0]
            if back:
                x0, x1 = width - x1, width - x0
            window = (x0 - AROUND, y0 - size[1] - AROUND, x1 + AROUND, y1 - size[1] + AROUND)
            pages.append(draw_page(f"{side}: {name}, around {chip.ref}", mine, size,
                                   window, back))
    write_pdf(path, pages)
