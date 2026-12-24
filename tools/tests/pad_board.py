"""Build a scratch board that routes good and bad copper around force pads.

    <KiCad's python> pad_board.py board.kicad_pcb

Prints the ids of the tracks and vias as JSON: {"good": {name: id}, "bad": {name: id}}.
Run by test_panel_netlist, because only KiCad's own Python has pcbnew.
"""
import json
import sys
from pathlib import Path

import pcbnew

ROOT = Path(__file__).resolve().parents[2]
LIBRARY = str(ROOT / "hardware" / "lib" / "parasample.pretty")

board = pcbnew.NewBoard(sys.argv[1])
rules = board.GetDesignSettings()
rules.m_TrackMinWidth = pcbnew.FromMM(0.15)
rules.m_NetSettings.GetDefaultNetclass().SetClearance(pcbnew.FromMM(0.15))
ids = {"good": {}, "bad": {}}


def net(name):
    if not board.FindNet(name):
        board.Add(pcbnew.NETINFO_ITEM(board, name))
    return board.FindNet(name)


def place(library, name, x, y, nets):
    footprint = pcbnew.FootprintLoad(library, name)
    footprint.SetReference(f"X{len(board.GetFootprints()) + 1}")
    footprint.SetPosition(pcbnew.VECTOR2I_MM(x, y))
    board.Add(footprint)
    for pad in footprint.Pads():
        pad.SetNet(net(nets + pad.GetNumber()))


def track(group, name, net_name, start, end, layer=pcbnew.F_Cu, width=0.15):
    item = pcbnew.PCB_TRACK(board)
    item.SetStart(pcbnew.VECTOR2I_MM(*start))
    item.SetEnd(pcbnew.VECTOR2I_MM(*end))
    item.SetWidth(pcbnew.FromMM(width))
    item.SetLayer(layer)
    item.SetNet(net(net_name))
    board.Add(item)
    ids[group][name] = item.m_Uuid.AsString()


def via(group, name, net_name, x, y):
    item = pcbnew.PCB_VIA(board)
    item.SetPosition(pcbnew.VECTOR2I_MM(x, y))
    item.SetWidth(pcbnew.FromMM(0.6))
    item.SetDrill(pcbnew.FromMM(0.3))
    item.SetNet(net(net_name))
    board.Add(item)
    ids[group][name] = item.m_Uuid.AsString()


def pads(size, x, y, nets):
    place(LIBRARY, f"ForcePad_{size}mm", x, y, nets + "pad")
    place(sys.argv[2] + "/LED_SMD.pretty", "LED_SK6812MINI_PLCC4_3.5x3.5mm_P1.75mm",
          x, y, nets + "led")


for size, x, corner in ((24, 30, 1), (19, 80, -1)):     # corner: side of the free top corner
    edge = size / 2
    y, nets = 30, f"g{size}"
    pads(size, x, y, nets)
    for number, side in (("1", -1), ("2", 1)):
        track("good", f"{size} bus {number}", nets + "pad" + number,
              (x + side * (edge + 3), y), (x + side * (edge - 0.25), y), width=0.3)
        via("good", f"{size} bus via {number}", nets + "pad" + number, x + side * (edge + 3), y)
    for number, dx, dy in (("1", -1, -1), ("2", -1, 1), ("3", 1, 1), ("4", 1, -1)):
        name = nets + "led" + number
        spot = (x + dx * 1.75, y + dy * 2.6)
        via("good", f"{size} LED via {number}", name, *spot)
        track("good", f"{size} LED {number}", name, spot, (spot[0], y + dy * 0.875), width=0.3)
        track("good", f"{size} LED back {number}", name, spot, (spot[0], y + dy * (edge + 3)),
              pcbnew.B_Cu, 0.3)
    track("good", f"{size} passing", "foreign", (x - 5, y - edge - 0.4), (x + 5, y - edge - 0.4))

    y, nets = 80, f"b{size}"
    pads(size, x, y, nets)
    track("bad", f"{size} foreign in gap", "foreign", (x - 3, y - 5), (x + 3, y - 5))
    track("bad", f"{size} foreign in corner", "foreign",
          (x + corner * (edge - 0.4), y - edge - 1), (x + corner * (edge - 0.4), y - edge + 0.5))
    track("bad", f"{size} LED across fingers", nets + "led1", (x, y - 3), (x, y - edge - 2))
    via("bad", f"{size} via in bus", nets + "pad1", x - edge + 0.25, y)

outline = pcbnew.PCB_SHAPE(board, pcbnew.SHAPE_T_RECT)
outline.SetStart(pcbnew.VECTOR2I_MM(5, 5))
outline.SetEnd(pcbnew.VECTOR2I_MM(105, 105))
outline.SetLayer(pcbnew.Edge_Cuts)
board.Add(outline)
board.Save(sys.argv[1])
print(json.dumps(ids))
