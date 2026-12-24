"""Write KiCad 10 schematics from Python.

Every pin of every part gets a global label (or a no-connect flag) at its
connection point, so the netlist follows from the `nets` dictionaries alone and
no wires have to be drawn.

    sheet = Sheet("divider")
    sheet.add("R1", "Device:R", "10k", footprint, {"1": "VIN", "2": "MID"})
    sheet.write("divider.kicad_sch")

Symbols come from the installed KiCad libraries and from project libraries in
hardware/lib (lib_id "parasample:Name").
"""
import copy
import math
import os
import re
import uuid
from pathlib import Path

KICAD_SYMBOLS = Path(os.environ.get(
    "KICAD10_SYMBOL_DIR", "C:/Program Files/KiCad/10.0/share/kicad/symbols"))
PROJECT_SYMBOLS = Path(__file__).resolve().parent.parent / "hardware" / "lib"

GRID = 1.27          # pin connection grid, mm
MARGIN = 12.7        # page border
TITLE_BLOCK = 35.56  # height kept free at the bottom of the page
CHAR_WIDTH = 1.2     # generous width of one character of 1.27 mm text
PAPERS = (("A4", 297, 210), ("A3", 420, 297), ("A2", 594, 420),
          ("A1", 841, 594), ("A0", 1189, 841))


# --- S-expressions ----------------------------------------------------------

class Q(str):
    """A string that is quoted in the file, as opposed to a bare keyword."""


_TOKEN = re.compile(r'[()]|"(?:[^"\\]|\\.)*"|[^\s()"]+')
_ESCAPES = {"n": "\n", "t": "\t", "r": "\r"}


def _parse(text):
    stack = [[]]
    for token in _TOKEN.findall(text):
        if token == "(":
            stack.append([])
        elif token == ")":
            done = stack.pop()
            stack[-1].append(done)
        elif token.startswith('"'):
            stack[-1].append(Q(re.sub(
                r"\\(.)", lambda m: _ESCAPES.get(m[1], m[1]), token[1:-1])))
        else:
            stack[-1].append(token)
    return stack[0][0]


def _dump(node, depth=0):
    if isinstance(node, Q):
        return '"%s"' % node.replace("\\", "\\\\").replace('"', '\\"').replace("\n", "\\n")
    if isinstance(node, float):
        return format(round(node, 4) + 0.0, "g")
    if not isinstance(node, list):
        return str(node)
    if not any(isinstance(item, list) for item in node):
        return "(%s)" % " ".join(_dump(item) for item in node)
    pad = "\t" * (depth + 1)
    body = "".join("\n" + pad + _dump(item, depth + 1) for item in node[1:])
    return "(%s%s\n%s)" % (_dump(node[0]), body, "\t" * depth)


def _find(node, key):
    return [c for c in node if isinstance(c, list) and c and c[0] == key]


def _first(node, key):
    return next(iter(_find(node, key)), None)


# --- Symbol libraries -------------------------------------------------------

_libraries = {}


def _library(path):
    """{symbol name: definition} of one .kicad_sym file, cached."""
    key = (path, path.stat().st_mtime_ns)
    if key not in _libraries:
        tree = _parse(path.read_text(encoding="utf-8"))
        _libraries[key] = {str(s[1]): s for s in _find(tree, "symbol")}
    return _libraries[key]


def _flatten(symbols, name):
    """Definition of `name` with its `extends` chain merged into one symbol.

    A schematic's embedded symbols cannot use `extends`: the result is the root
    parent's body, renamed, with the derived symbol's properties on top.
    """
    symbol = symbols[name]
    extends = _first(symbol, "extends")
    if extends is None:
        return copy.deepcopy(symbol)
    parent = str(extends[1])
    merged = _flatten(symbols, parent)
    merged[1] = Q(name)
    for unit in _find(merged, "symbol"):
        unit[1] = Q(name + unit[1][len(parent):])
    for item in symbol[2:]:
        if item[0] == "extends":
            continue
        for i, old in enumerate(merged):
            if (isinstance(old, list) and old[0] == item[0]
                    and (item[0] != "property" or old[1] == item[1])):
                merged[i] = copy.deepcopy(item)
                break
        else:
            merged.append(copy.deepcopy(item))
    return merged


class _Pin:
    def __init__(self, node):
        at = _first(node, "at")
        self.x, self.y, self.angle = float(at[1]), float(at[2]), int(float(at[3]))
        self.number = str(_first(node, "number")[1])
        self.name = str(_first(node, "name")[1])
        self.no_connect = node[1] == "no_connect"


class _Symbol:
    def __init__(self, lib_id, definition):
        self.lib_id = lib_id
        self.definition = definition
        definition[1] = Q(lib_id)
        bodies = []                       # (unit, node); unit 0 is shared by all
        for sub in _find(definition, "symbol"):
            unit, style = map(int, sub[1].rsplit("_", 2)[1:])
            if style <= 1:                # skip De Morgan alternates
                bodies.append((unit, sub))
        self.units = {}                   # unit -> (pins, outline points)
        for n in range(1, max([u for u, _ in bodies] + [1]) + 1):
            pins, points = [], [(0.0, 0.0)]
            for unit, body in bodies:
                if unit in (0, n):
                    for node in _find(body, "pin"):
                        _show_power_pin(node)
                        pins.append(_Pin(node))
                    points += _outline(body)
            self.units[n] = (pins, points)
        self.pins = {p.number: p.name for pins, _ in self.units.values() for p in pins}
        self.is_power = _first(definition, "power") is not None

    def flag(self, key):
        node = _first(self.definition, key)
        return node[1] if node else ("no" if key == "exclude_from_sim" else "yes")


def _show_power_pin(node):
    """KiCad wires a hidden power input to the net named after the pin, which
    would silently join it to whatever net it is labelled with here. Shown
    pins have no such effect."""
    if node[1] == "power_in":
        # `(hide yes)`, or the bare `hide` of KiCad 6 to 8 libraries.
        node[:] = [child for child in node if not (
            child == "hide" and not isinstance(child, Q)
            or isinstance(child, list) and child[0] == "hide")]


def _outline(node):
    """All coordinates used by a symbol body, to size the space it needs."""
    points = []
    for child in node:
        if not isinstance(child, list) or not child:
            continue
        if child[0] in ("start", "mid", "end", "xy", "at"):
            points.append((float(child[1]), float(child[2])))
        elif child[0] == "circle":
            x, y = map(float, _first(child, "center")[1:3])
            r = float(_first(child, "radius")[1])
            points += [(x - r, y - r), (x + r, y + r)]
        else:
            points += _outline(child)
    return points


# --- Sheet ------------------------------------------------------------------

class _Part:
    def __init__(self, ref, symbol, value, footprint, nets, fields):
        self.ref, self.symbol, self.value = ref, symbol, value
        self.footprint, self.nets, self.fields = footprint, nets, fields


class Sheet:
    def __init__(self, title, lib_dirs=()):
        """`lib_dirs` are searched before hardware/lib and the KiCad libraries."""
        self.title = title
        self.lib_dirs = [Path(d) for d in lib_dirs] + [PROJECT_SYMBOLS, KICAD_SYMBOLS]
        self._parts = {}
        self._symbols = {}    # lib_id -> _Symbol
        self._project = {}    # library nickname -> file, for non-KiCad libraries
        self._flags = 0

    def pins(self, lib_id):
        """{pin number: pin name} of a library symbol."""
        return dict(self._symbol(lib_id).pins)

    def add(self, ref, lib_id, value, footprint, nets, **fields):
        """Place a part. `nets` maps every pin number to a net name, or to
        None for a no-connect. Extra keywords become hidden symbol fields."""
        if ref in self._parts:
            raise ValueError(f"{ref}: reference used twice")
        symbol = self._symbol(lib_id)
        for number in nets:
            if number not in symbol.pins:
                raise ValueError(f"{ref}: unknown pin {number} of {lib_id}")
        for number in symbol.pins:
            if number not in nets:
                raise ValueError(f"{ref}: missing pin {number} of {lib_id}")
        for number, net in nets.items():
            # KiCad joins pins with empty names and expands ${...} variables,
            # either of which can merge nets.
            if net is not None and (not net.strip() or "${" in net):
                raise ValueError(f"{ref}: pin {number} has unusable net name {net!r}")
        # A power symbol also connects its pin to the net named by its value.
        if symbol.is_power and lib_id != "power:PWR_FLAG":
            for number, net in nets.items():
                if net != value:
                    raise ValueError(f"{ref}: pin {number} of power symbol {lib_id} "
                                     f"must be on net {value!r}, not {net!r}")
        # KiCad ignores a label on a no-connect pin, which would lose the net.
        for pins, _ in symbol.units.values():
            for pin in pins:
                if pin.no_connect and nets[pin.number] is not None:
                    raise ValueError(f"{ref}: pin {pin.number} of {lib_id} is a "
                                     f"no-connect pin, its net must be None")
        # Pins drawn on top of each other are connected by KiCad, so they must agree.
        for pins, _ in symbol.units.values():
            taken = {}
            for pin in pins:
                other = taken.setdefault((pin.x, pin.y), pin.number)
                if nets[other] != nets[pin.number]:
                    raise ValueError(
                        f"{ref}: pin {pin.number} is stacked on pin {other} "
                        f"but is on a different net")
        self._parts[ref] = _Part(ref, symbol, value, footprint, dict(nets), fields)

    def power_flag(self, net):
        """Tell ERC that `net` is driven, e.g. a supply fed through a connector."""
        self._flags += 1
        ref = f"#FLG{self._flags:02d}"
        if net is None:
            raise ValueError(f"{ref}: pin 1 needs a net name")
        self.add(ref, "power:PWR_FLAG", "PWR_FLAG", "", {"1": net})

    def write(self, path):
        path = Path(path)
        paper, placed = self._layout()
        root = _uuid("sheet", self.title)
        tree = ["kicad_sch",
                ["version", "20260306"],
                ["generator", Q("kisch")],
                ["generator_version", Q("10.0")],
                ["uuid", Q(root)],
                ["paper", *paper],
                ["title_block", ["title", Q(self.title)]],
                ["lib_symbols", *(s.definition for s in self._symbols.values())]]
        items = []
        for (part, unit), position, box in placed:
            items += _instance(part, unit, position, box, root, path.stem)
        tree += items
        tree += [["sheet_instances", ["path", Q("/"), ["page", Q("1")]]],
                 ["embedded_fonts", "no"]]
        path.write_text(_dump(tree) + "\n", encoding="utf-8", newline="\n")
        if self._project:
            _write_library_table(path.parent, self._project)
            # KiCad only reads that table for a schematic that has a project.
            project = path.with_suffix(".kicad_pro")
            if not project.exists():
                project.write_text("{}\n", encoding="utf-8", newline="\n")

    def _symbol(self, lib_id):
        if lib_id not in self._symbols:
            library, _, name = lib_id.partition(":")
            for directory in self.lib_dirs:
                file = directory / f"{library}.kicad_sym"
                if file.is_file() and name in _library(file):
                    break
            else:
                raise ValueError(f"symbol {lib_id} not found")
            self._symbols[lib_id] = _Symbol(lib_id, _flatten(_library(file), name))
            if directory != KICAD_SYMBOLS:
                self._project[library] = file
        return self._symbols[lib_id]

    def _layout(self):
        """Shelf-pack one cell per symbol unit, in the order the parts were added.

        Returns the paper (the smallest that fits) and, for each unit,
        ((part, unit), origin, (x0, y0, x1, y1)).
        """
        cells = []
        for part in self._parts.values():
            for unit in part.symbol.units:
                cells.append((part, unit, _extent(part, unit)))
        for name, width, height in PAPERS:
            placed, bottom = _pack(cells, width)
            if bottom <= height - TITLE_BLOCK:
                return [Q(name)], placed
        width = PAPERS[-1][1]
        placed, bottom = _pack(cells, width)
        return [Q("User"), float(width), float(math.ceil(bottom + TITLE_BLOCK))], placed


def _extent(part, unit):
    """(left, top, right, bottom) around the unit's origin in sheet coordinates,
    including net labels and the reference and value text above the symbol."""
    pins, points = part.symbol.units[unit]
    xs = [x for x, _ in points]
    ys = [-y for _, y in points]
    for pin in pins:
        net = part.nets[pin.number]
        reach = 2.54 if net is None else len(net) * CHAR_WIDTH + 3.81
        dx, dy = _outward(pin)
        xs += [pin.x, pin.x + dx * reach]
        ys += [-pin.y, -pin.y + dy * reach]
    half_text = max(len(part.ref), len(part.value)) * CHAR_WIDTH / 2
    xs += [-half_text, half_text]
    return min(xs) - GRID, min(ys) - 3 * 2.54, max(xs) + GRID, max(ys) + GRID


def _pack(cells, page_width):
    placed, x, y, row = [], MARGIN, MARGIN, 0.0
    for part, unit, (left, top, right, bottom) in cells:
        # Origins stay on the connection grid, so round the offsets outwards.
        left, top = (math.floor(v / GRID) * GRID for v in (left, top))
        right, bottom = (math.ceil(v / GRID) * GRID for v in (right, bottom))
        width, height = right - left, bottom - top
        if x + width > page_width - MARGIN and x > MARGIN:
            x, y, row = MARGIN, y + row, 0.0
        position = (x - left, y - top)
        placed.append(((part, unit), position, (x, y, x + width, y + height)))
        x, row = x + width, max(row, height)
    return placed, y + row


def _outward(pin):
    """Unit vector, in sheet coordinates, pointing from a pin away from its body."""
    angle = math.radians(pin.angle + 180)
    return round(math.cos(angle)), -round(math.sin(angle))


def _uuid(*key):
    return str(uuid.uuid5(uuid.NAMESPACE_URL, "kisch/" + "/".join(map(str, key))))


def _effects(*justify, hide=False):
    node = ["effects", ["font", ["size", "1.27", "1.27"]]]
    if justify:
        node.append(["justify", *justify])
    if hide:
        node.append(["hide", "yes"])
    return node


def _instance(part, unit, position, box, root, project):
    """The schematic items for one symbol unit: the symbol and its pin labels."""
    ox, oy = position
    symbol = part.symbol
    centre, top = (box[0] + box[2]) / 2, box[1]
    node = ["symbol",
            ["lib_id", Q(symbol.lib_id)],
            ["at", ox, oy, "0"],
            ["unit", str(unit)],
            *([key, symbol.flag(key)] for key in ("exclude_from_sim", "in_bom", "on_board")),
            ["dnp", "no"],
            ["uuid", Q(_uuid(part.ref, unit))]]
    shown = [("Reference", part.ref, top + 2.54), ("Value", part.value, top + 5.08)]
    hidden = [("Footprint", part.footprint), *part.fields.items()]
    hidden += [(key, str(_property(symbol, key))) for key in ("Datasheet", "Description")
               if key not in part.fields]
    for key, text, y in shown:
        node.append(["property", Q(key), Q(text), ["at", centre, y, "0"],
                     _effects(hide=part.ref.startswith("#"))])
    for key, text in hidden:
        node.append(["property", Q(key), Q(text), ["at", ox, oy, "0"],
                     _effects(hide=True)])
    node.append(["instances", ["project", Q(project), [
        "path", Q("/" + root), ["reference", Q(part.ref)], ["unit", str(unit)]]]])
    items = [node]

    done = set()          # stacked pins need only one label
    for pin in symbol.units[unit][0]:
        x, y = ox + pin.x, oy - pin.y
        if (x, y) in done:
            continue
        done.add((x, y))
        key = _uuid(part.ref, unit, pin.number, pin.x, pin.y)
        net = part.nets[pin.number]
        if net is None:
            items.append(["no_connect", ["at", x, y], ["uuid", Q(key)]])
        else:
            angle = (pin.angle + 180) % 360
            items.append(["global_label", Q(net), ["shape", "passive"],
                          ["at", x, y, str(angle)],
                          _effects("left" if angle < 180 else "right"),
                          ["uuid", Q(key)]])
    return items


def _property(symbol, key):
    return next((p[2] for p in _find(symbol.definition, "property") if p[1] == key), "")


def _write_library_table(directory, libraries):
    """Let KiCad find the project libraries next to the schematic."""
    table = ["sym_lib_table", ["version", "7"]]
    for name, file in sorted(libraries.items()):
        try:
            uri = "${KIPRJMOD}/" + Path(os.path.relpath(file, directory)).as_posix()
        except ValueError:          # different drive
            uri = file.resolve().as_posix()
        table.append(["lib", ["name", Q(name)], ["type", Q("KiCad")],
                      ["uri", Q(uri)], ["options", Q("")], ["descr", Q("")]])
    (directory / "sym-lib-table").write_text(
        _dump(table) + "\n", encoding="utf-8", newline="\n")
