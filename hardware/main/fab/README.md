# Main board: fabrication files

**No board has been built.** The design passes KiCad's checks and our own calculations, and nothing
more. What that leaves open is listed under "Not proven" below.

## Do this before ordering

1. **Send the maker the questions** under "Ask the maker" below, and wait for the answers.
2. **Check that XMOS still lists the flash chip** W25Q128JV as supported by its tools. We saw that page
   only as a search result (`../README.md`, "Flash").
3. **Check the stock of every line** of `main-bom.csv`. The stock figures in `../README.md` are from
   December 2026. Do not replace a part by a similar one without reading its note there.
4. If you already have the sockets, print page 1 of `main-assembly.pdf` at 91 %. That is life size (check:
   172 mm wide). Lay them on it.

You can order this board before the panel board, but the panel's own order has open points
(`../../panel/fab/README.md`).

## Order settings

| Setting | Value |
|---|---|
| Size | 172 x 75 mm (the job file says 172.1 x 75.1: it counts the outline's width) |
| Layers | 4 |
| Thickness | 1.6 mm |
| Copper | outer 35 um (1 oz), inner 15 um (0.5 oz) |
| Stack-up | **as in the table below, prepreg 7628, 0.21 mm** |
| Surface finish | **ENIG (gold).** U1's pins are 0.4 mm apart and need flat pads. Not HASL. |
| Smallest track / gap | **0.12 mm / 0.12 mm** |
| Smallest drill | **0.2 mm** (962 vias, 0.45 mm across), others 0.3 mm; through vias only |
| Other holes | plated 0.9, 1.0, 1.2 and 1.5 mm, slots 0.6 x 1.4, 0.6 x 1.7 and 2.0 x 1.0 mm; unplated 0.65, 2.0, 3.0, 3.2, 6.6 and 7.6 mm |
| Vias | **tented on both sides**, not filled |
| Edges | **routed (milled), not V-cut.** If the maker panelises, tabs only, and not at the sockets of the rear edge |
| Solder mask | **green**, see below. No order file carries the colour: choose it in the form |
| Silkscreen | white, top |
| Impedance control | **USB pair, 90 ohm differential**, see below |
| Stencil | **recommended**, top side only, 0.10 to 0.12 mm thick (our choice, not a maker's figure) |

| Layer | File | Thickness |
|---|---|---|
| F.Cu | `main-F_Cu.gtl` | 35 um |
| prepreg 7628, er 4.4 | | 0.21 mm |
| In1.Cu, ground | `main-In1_Cu.g1` | 15 um |
| core, er 4.6 | | 1.065 mm |
| In2.Cu, supplies | `main-In2_Cu.g2` | 15 um |
| prepreg 7628, er 4.4 | | 0.21 mm |
| B.Cu | `main-B_Cu.gbl` | 35 um |

**The files do not carry these thicknesses.** Choose the stack-up in the order form, or write it in the notes.

### Ask the maker

- **0.12 mm tracks and gaps, 0.2 mm holes in 0.45 mm pads:** is that within the service you are ordering?
  It may cost extra. Do not let them enlarge the holes: the copper ring is 0.125 mm.
- **Solder mask between pins:** at U1 and U106 only 0.15 mm of mask stands between two pads. Can they
  hold that, and in which colour? Green usually allows the narrowest strips, so choose green unless they
  confirm another colour. Without these strips the pins bridge easily when you solder.
- **The stack-up:** is it theirs, with 0.21 mm between the top copper and the ground layer?

### The USB pair

`USB_DP` and `USB_DM`, on the top from J2 to U1: 0.25 mm wide, 0.15 mm apart, 40 mm long, over the ground
of In1. With the stack-up above that is 89 ohm by our own field calculation. The gap to the ground sets it:

| Prepreg under the top copper | USB pair | |
|---|---|---|
| 0.24 mm | 92 ohm | fine |
| **0.21 mm** | **89 ohm** | this design |
| 0.18 mm | 85 ohm | fine |
| 0.11 mm (er 4.2) | 72 ohm | wrong: do not order like this |

If the maker's standard stack-up is another one, in this order:

1. Choose another of their stack-ups with a 7628 prepreg of about 0.2 mm on both outer sides.
2. Or order "impedance control, 90 ohm differential, F.Cu over In1" and name the two tracks. The maker then
   corrects their width. Allow a change of these two tracks only.
3. Or change the width in `../gen_board.py`, run its test and export again. For 0.11 mm the calculation
   gives 91 ohm with tracks of 0.15 mm and the same gap.

The inner layers must stay in the order above. Everything else on the board works with any of these.

## What to upload

All Gerber files (`.gtl .g1 .g2 .gbl .gts .gbs .gto .gbo .gtp .gbp .gm1`), `main-job.gbrjob`
and the two drill files `main-PTH.drl` and `main-NPTH.drl`. This makes the zip in the
repository's `build` folder (PowerShell, from the repository's root):

    New-Item -ItemType Directory -Force build | Out-Null; Compress-Archive -Force -Path hardware\main\fab\*.g??, hardware\main\fab\*.g?, hardware\main\fab\*.drl, hardware\main\fab\*.gbrjob -DestinationPath build\main-gerbers.zip

Check the maker's preview: four copper layers in the order above, the outline, the holes, and that the
vias are covered by the mask. The bottom paste and bottom print files are empty: all parts are on the top.

## The other files

| File | What it is |
|---|---|
| `main-bom.csv` | parts list: what to buy, how each part that can be turned goes on, what is only copper |
| `main-assembly.pdf` | where every part goes, enlarged, with pin 1 and polarity in red. Print at 100 % on A4. "Top" is the rear edge with the sockets. On L100, L101, Y200 and the ferrites the red pad has no meaning |
| `main-schematic.pdf` | schematic |
| `main-pos-top.csv` | part positions in mm from the bottom left corner, KiCad's angles. For an assembly service, check its preview part by part. `main-pos-bottom.csv` is empty |
| `main-*-drl_map.pdf` | drill maps |
| `manifest.json` | hashes of the board, the schematic and every file, to show what they were made from |

There is no 3D model here: `main.step` would be larger than the 10 MB we allow in this folder. The case uses
`../mechanical.json` instead. To make one: `kicad-cli pcb export step hardware/main/main.kicad_pcb`.

## Soldering by hand

The order of work, with a check after each stage, is in `../../../docs/bring-up-main-board.md`. Read it
before you solder the first part.

- **Check orientation on the real part before soldering.** The board has a dot beside pin 1 of every chip,
  of J1 and of J200, a K at the cathode of four diodes, and a + at two capacitors. The note of each part in `main-bom.csv` says
  what the part itself shows, read from its maker's drawing. "Rear" is the edge with the sockets.
- **Traps:**
  - **U1** has two round marks in its drawing: the **small** one is pin 1. It goes to the dot, U1 front right, so its
    print stands upside down. The corner at pin 1 is also cut off more than the others.
  - **U401 and U402** are the same part, turned differently: U401 rear right, U402 rear left.
  - **C440 and C441:** the dark part of the can is **minus**, the board's print is **plus**.
  - **Look-alikes:** U104 (AJ, 1.8 V) and U105 (AL, 3.3 V); U107, U502 (UL26) and U305, U306 (UL46); U501 (C07) and
    U404, U503 (C17); D101, D103, D403 and the six BSS138. Take one kind out of its bag at a time.
  - **J200:** the slot of its shroud faces the left edge (Samtec's drawing of the FTSH series, sheet 2, figure 2).
- **No dot is drawn for these, but their direction is settled.** U100 and U406: the body is bevelled along the side of pins 1 to 4.
  U101, U304 and U407: with the print upright, pin 1 is lower left, as TI shows for this package.
- **Not confirmed from a drawing:** what the pin 1 mark looks like on U102, U103 and U403. Go by how they lie in their
  tape; the notes describe it. So keep each in its tape until you place it.
- **An iron is not enough for U1 and U403.** They have a ground pad underneath: hot air. A hot plate works only while SW1
  is not on yet, because its pins stand 1.9 mm out below the board.
  The holes in these pads are covered on the back only, so a little solder runs into them.
- **Solid ground pads:** C110, C130 and D100 join the ground copper without gaps. Preheat the board or use hot air.
- 21 names had no room on the board, mostly capacitors around U1. Find them in `main-assembly.pdf` or in
  `../renders/assembly.png`; the latter lacks only U401 and U402, which are printed on the board.

## Not proven

- Nothing has been built, powered or measured. Supply currents, noise and heat are calculated.
- The firmware does not exist yet, so nothing that needs it has been tried, not even on a development board.
- The USB pair is calculated, not measured, and depends on the maker's stack-up.
- The memory chips U300 to U303 share data lines and load them more than their datasheet's timing assumes.
- At switch-off +0V9 must fall before +1V8. R152 sees to that, by calculation with 7 us to spare in the worst case
  (`docs/power-budget.md`, "Order of events"). Do not leave R152 out.
- The heights and positions of the sockets are from the makers' drawings, not from real parts.

So order the smallest number of boards the maker sells, and build **one** first.

## Making the files again

    python tools/export_fab.py hardware/main
    python -m unittest tools.tests.test_fab

The export runs KiCad's DRC first and refuses an unfinished board. Run it after any change to the board, the
schematic or `../fab_notes.json` (the notes in the parts list). Dates in the files are fixed to 2000-01-01, so the
same board gives the same files; the test fails if they do not belong to the board. This README is written by hand.
