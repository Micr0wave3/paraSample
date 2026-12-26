# Panel board: fabrication files

**No board has been built.** The design passes KiCad's checks and nothing more.

## Do this before ordering

1. **Measure your screen module** (LCD wiki MSP3222) against the table in `../README.md`,
   "Measure before ordering". The footprint follows the maker's drawing only.
2. **Try one printed pad** on a stand-in electrode, as below. Here "pad" means the 3D-printed
   cap (`../../../case/stl/pad.stl`, printed in TPU).
3. Read the open points under "Parts" in `../README.md`, and check stock.

**Do not order yet:** neither the board nor its parts until the first two are done. Do not
print all 17 pads until one has also worked on the real board (`../../../case/README.md`). This
folder is the panel board only; the main board has its own, `../../main/fab/README.md`.

**Those two are what this board needs technically.** The design also waits until the main board has
passed a streaming test from a real card. That test cannot be run until XU316 firmware can be built.
Waiting limits the money at risk if the main board has to change; whether to wait is your choice
(`../../../docs/build-guide.md`, "Order of work").

## A pad test without a board

You need copper tape, card (at least 40 x 60 mm), two thin bare wires, a soldering iron, the
printed pad, one 25 x 25 mm Velostat piece with its 8 mm hole, a ruler and a multimeter.

The strips make two "combs". Strips 1, 3, 5, 7 reach far out at the top, strips 2, 4, 6, 8 far out
at the bottom, so each wire meets only its own strips:

     wire ===o=====o=====o=====o        22 mm above the centre
             1     3     5     7
             | 2   | 4   | 6   | 8      12 mm above
             | |   | |   | |   | |
             | |   | |   | |   | |      Velostat lies here
             | |   | |   | |   | |
             | |   | |   | |   | |      12 mm below
               2     4     6     8
     wire =====o=====o=====o=====o      22 mm below

1. On the card, mark the centre, and draw lines **12 mm** and **22 mm** above and below it.
2. Stick on **8 strips** of copper tape, each 2.5 mm wide and **34 mm** long, side by side with
   **0.5 mm** of bare card between neighbours (the board's finger gap). No two may touch. The
   eight together are 23.5 mm wide; centre them. Strips 1, 3, 5, 7 run from the upper 22 mm line
   to the lower 12 mm line. Strips 2, 4, 6, 8 run from the upper 12 mm line to the lower 22 mm
   line. The finished pattern is 23.5 x 44 mm.
3. Solder one wire across the top ends of strips 1, 3, 5, 7, and the other across the bottom ends
   of strips 2, 4, 6, 8. Keep each wire and its joints **18 to 22 mm** from the centre. There it
   is past the Velostat (12.5 mm), past the pad's feet (14.6 mm) and 6 mm from the other comb.
   Solder, because the glue on copper tape often conducts badly.
4. **Check before the Velostat goes on.** With the multimeter on ohms, the two wires must read
   open (`OL`). From one wire to each of its own four strips it must read near zero.
5. Lay the Velostat over the middle, its hole on the centre mark, and stand the pad over it, its
   four feet towards the top, bottom, left and right. It must not press on the sheet at rest.
6. Leave the multimeter on the two wires. Read it at rest; then press the middle of the pad with
   one finger, lightly, harder, hard; then let go.

**Good:** the reading falls steadily as you press harder, goes back up when you let go, and does
about the same every time. **Bad:** no change, jumps, a low reading at rest, or it stays low.

The board has about three times as much gap between its electrodes as these seven gaps, so expect
it to read very roughly **a third** of your values (an estimate, not measured). Against the 10k
resistor the board wants well above 10k at rest and below 10k or so when hit, which here means
well above 30k at rest and below about 30k pressed hard. If yours is far off, do not order:
`R12`-`R28` may need another value.

**This shows** that your sheet and printed pad work together and roughly in which range.
**It does not show** how the pad behaves on the gold electrodes, how it feels inside the printed
top, or what the firmware will read. Check the first pad again on the real board.

## Order settings

| Setting | Value |
|---|---|
| Size | 172 x 200 mm (the job file says 172.1 x 200.1: it counts the outline's width) |
| Layers | 4 |
| Thickness | 1.6 mm |
| Copper | outer 35 um (1 oz), inner 15 um (0.5 oz) |
| Surface finish | **ENIG (gold). Required:** the pads are bare contact surfaces. Not HASL. |
| Smallest track / gap | 0.15 mm / 0.15 mm |
| Smallest drill | 0.3 mm (vias, 0.6 mm across), through vias only |
| Other holes | 1.0 mm plated; plated slots 1.5 x 2.8 and 1.8 x 2.1 mm; 3.2 mm unplated |
| Vias | tented on both sides |
| Solder mask and silkscreen colour | your choice (the board file says black and white) |
| Impedance control | none |

Stack-up, a typical low-cost one. Nothing depends on the thicknesses, so the maker's standard
4-layer stack will do, as long as the order of the layers is kept.

| Layer | File | Thickness |
|---|---|---|
| F.Cu | `panel-F_Cu.gtl` | 35 um |
| prepreg | | 0.21 mm |
| In1.Cu, ground | `panel-In1_Cu.g1` | 15 um |
| core | | 1.06 mm |
| In2.Cu, supplies | `panel-In2_Cu.g2` | 15 um |
| prepreg | | 0.21 mm |
| B.Cu | `panel-B_Cu.gbl` | 35 um |

## What to upload

All Gerber files (`.gtl .g1 .g2 .gbl .gts .gbs .gto .gbo .gtp .gbp .gm1`), `panel-job.gbrjob`
and the two drill files `panel-PTH.drl` and `panel-NPTH.drl`. This makes the zip in the
repository's `build` folder (PowerShell, from the repository's root):

    New-Item -ItemType Directory -Force build | Out-Null; Compress-Archive -Force -Path hardware\panel\fab\*.g??, hardware\panel\fab\*.g?, hardware\panel\fab\*.drl, hardware\panel\fab\*.gbrjob -DestinationPath build\panel-gerbers.zip

Check the maker's preview: four copper layers in the order above, the outline, and the holes.
The paste layers (`.gtp`, `.gbp`) are only needed if you order a stencil.

## The other files

| File | What it is |
|---|---|
| `panel-bom.csv` | parts list: what to buy, the screen module, what is only copper, the hand-cut Velostat |
| `panel-assembly.pdf` | where every part goes, both sides, with pin 1 and polarity. Print at 100 % on A4 |
| `panel-schematic.pdf` | schematic |
| `panel-pos-top.csv`, `panel-pos-bottom.csv` | part positions in mm from the bottom left corner, seen from the top, KiCad's angles. For an assembly service, check its preview part by part |
| `panel-*-drl_map.pdf` | drill maps |
| `panel.step` | 3D model. The LEDs, the chip `U1`, the pots, the encoder and the screen are missing: KiCad's library has no model for them |
| `manifest.json` | hashes of the board, the schematic and every file, to show what they were made from |

## Soldering by hand

- **Check orientation on the real part before soldering.** The two LED types are marked
  differently:
  - **`LED1`-`LED17`** (pads, SK6812MINI): the board's cut corner is at pad 3 (DIN), blue in the
    assembly drawing. The part's own corner mark or dot goes there.
  - **`LED18`-`LED49`** (buttons, WS2812B-2020): the part has **no marked corner**, and the board's
    cut corner is at pad 1 (DOUT), not at DIN. Before placing it, look underneath: the **black
    stripe** goes on the side of the cut corner. From above, the small chip inside then lies
    towards the edge away from that corner (the GND and DIN pads).
  The other polarised parts are marked in the parts list.
- Small parts are on the back; many have no reference printed on the board. Use the drawing.
- `U1` has a pad under its centre that must be soldered, so it needs hot air or a hot plate. The
  nine ground vias in that pad are open on the back, so some solder runs into them; they are
  tented on the front.
- Trim the screen module's header pins to 2.0 mm after soldering, or they reach the jacks on the
  main board.
- Behind `RV1` to `RV3` (K1 to K3) cut the pots' pins and lugs to 2.0 mm: nothing there may stand
  out more than 2.2 mm, over the same jacks.
- Keep solder, flux and fingers off the gold pad electrodes.

## Making the files again

    python tools/export_fab.py hardware/panel
    python -m unittest tools.tests.test_fab

The export runs KiCad's DRC first and refuses an unfinished board (`--allow-unfinished` overrides
and marks the files as not for ordering).

Run the first after any change to the board, the schematic or `../fab_notes.json` (which holds
the notes in the parts list). Dates in the files are fixed to 2000-01-01, so the same board gives
the same files; the test fails if they do not belong to the board. This README is written by hand.
