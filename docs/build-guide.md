# Building paraSample

For one unit, built for the first time, with a soldering iron, hot air, a multimeter, a bench
supply with a current limit and a 3D printer.

> **Nothing described here has ever been built.** No board has been ordered or powered, and no part
> of the case has been printed. Sizes come from drawings and from the models, voltages and forces
> are calculated. Expect to find mistakes, and write down what you measure.

**The finished unit will not play sound yet:** the firmware of the XU316, the audio processor on
the main board, does not exist.

This guide gives the order of the whole project and covers what has no page of its own. The other
pages are linked where you need them:

| Page | For |
|---|---|
| [Panel board order files](../hardware/panel/fab/README.md) | ordering the panel board, the pad test, which way round its parts go |
| [Main board order files](../hardware/main/fab/README.md) | ordering the main board |
| [Building and starting the main board](bring-up-main-board.md) | soldering and testing the main board |
| [Panel firmware](../firmware/panel/README.md) | building, loading and testing the panel's firmware (being finished; the page may not be there yet) |
| [Case](../case/README.md) | the printed parts and what to measure for them |

![The unit taken apart](../case/renders/exploded.png)

*From the model, from the top: knobs, top, pads and button caps, panel board, main board with the
rear plate, base.*

## Safety

- **Solder fumes:** air the room and do not breathe the smoke. Wash your hands afterwards.
- **Iron and hot air** burn skin and start fires. Work on a surface that does not burn and never
  leave them on alone. Parts stay hot for some minutes.
- **Trimming pins and cutting:** wear safety glasses; cut pins fly. Cut Velostat away from your fingers.
- **Supply:** use the bench supply with its current limit for every first power. Stop at once if it
  reaches the limit, or if something smells, smokes or gets too hot to touch. Never raise the limit
  "to see what happens". Solder only with everything disconnected.
- **One source at a time:** never the bench supply and USB together.
- **No headphones on your ears** and no good speakers at any first power. Pops can be loud.

## 1. Order of work

The point of this order: each cheap test comes before the money it could save.

| Step | Do | Why now |
|---|---|---|
| 1 | Buy the screen module and [measure it](../hardware/panel/README.md#measure-before-ordering-screen-module) against the drawing | The panel board and the case window follow the drawing only |
| 2 | Measure the Velostat's thickness (fold it to four layers and divide by 4). If it is not 0.1 mm, change `velostat_t` in `case/common.scad` and rebuild (`python tools/build_case.py`, needs OpenSCAD). Then print **one** pad, [`case/stl/pad.stl`](../case/stl/pad.stl), do the [copper tape test](../hardware/panel/fab/README.md#a-pad-test-without-a-board) and [record strikes on it](#recording-strikes-on-the-stand-in) | If sheet and pad do not work together, the panel board needs other resistors |
| 3 | Order the [main board](../hardware/main/fab/README.md) and its parts. Solder and test it [up to and including stage 5](bring-up-main-board.md) | No printed part is needed so far |
| 4 | **Before stage 6** of the main board (sockets): measure your USB-C plug and socket, your other sockets and the card slot ([section 3](#3-printing)), then print `rear` and `base` | The rear plate lines up the sockets while you solder them |
| 5 | Solder the sockets (stage 6) and finish the main board's checks | |
| 6 | Order the panel board and its parts (see below) | |
| 7 | Measure the pots' collar, then print `top`, knobs, caps and light guides. No more pads yet | The openings depend on the parts you really got |
| 8 | [Make the Velostat pieces](#4-the-pads), [solder the panel board](#5-solder-the-panel-board), [power it alone](#6-first-power-of-the-panel-alone) | A fault is easiest to find on one board |
| 9 | Try the one pad on the real panel board inside the printed top. Only if it works, print the other 15 pads and the sub pad | A change of the pad then costs one print |
| 10 | [Join the boards and close the case](#7-join-the-boards-and-close-the-case) | |

**When to order the panel board (step 6): your choice.**

- **Technically** it needs only two things first: the measured screen module (step 1) and one
  tested pad (step 2).
- **The [design](superpowers/specs/2026-12-24-parasample-design.md) also waits** until the main
  board has passed a streaming test from a real card. That test needs XU316 firmware. It cannot be
  done until such firmware can be built, which needs the XMOS XTC Tools, and nobody knows yet when.
- **What waiting buys:** it limits the money at risk. If the main board cannot stream fast enough,
  the project may have to change, and you have not yet paid for the panel board and its parts.
- Ordering without waiting means accepting that risk.

### Recording strikes on the stand-in

The [panel firmware page](../firmware/panel/README.md#measuring-the-first-test-pad) records strikes
with a Raspberry Pi Pico 2, so that the velocity code does not rest on guesses. It is written for
the real board. Before the board is ordered you only have the copper tape stand-in, which is
expected to read about **three times** the board's resistance (an estimate, not measured). So do
not use its 10k resistor:

- **Start with 30k** (three 10k in series, or 33k) from GP26 to AGND. The Pico then shows about the
  counts the board is expected to show with its 10k.
- The counts are 4096 x R / (R + S), where R is your resistor and S the stand-in's resistance that
  the meter reads. Example with R = 30k: S = 12k when pressed hard gives about 2900 counts; S =
  300k at rest gives about 370.
- **If the page's limits are missed** (rest above about 400 counts, or a hard strike far below
  3000), your two meter readings decide the resistor: R must be **at least 2.7 x S pressed hard**
  and **at most S at rest / 9**. A third of that R is then what `R12` to `R28` would need.
- **If no value fits both** (S at rest is less than about 25 times S pressed hard): this does not
  stop the order. The [copper tape test](../hardware/panel/fab/README.md#a-pad-test-without-a-board)
  decides that. The recording is an extra that only improves the first settings. Either take the
  resistor that fits the hard press (at least 2.7 x S pressed hard) and accept that light touches
  are recorded badly, or try another sheet.
- **What holds on the stand-in:** the two count limits, only as far as the factor of three is right.
  The times (rise above 3 ms, bounce within 20 ms) give a first idea only: the pad stands on card
  and has no top holding it. On the soldered board you cannot record them. The panel's
  [self-test](../firmware/panel/README.md#first-power-up) shows each hit: the pad's number and a
  velocity from 1 to 127.

## 2. What to buy

The boards' parts are in two lists: [panel](../hardware/panel/fab/panel-bom.csv) (with the screen
module, LCD wiki **MSP3222**, not the touch version MSP3223) and
[main](../hardware/main/fab/main-bom.csv). Check stock before you order either board, and check that
your six 6.35 mm jacks come with their nuts. Buy a few spare LEDs and small parts.

Everything else:

| Item | Count | For |
|---|---|---|
| Heat-set insert M3 x 5.7, 4.6 mm outside, for a 4.0 mm hole | 8 | top |
| Heat-set insert M3 x 4, for a 4.0 mm hole | 5 | base |
| M3 x 30 button head screw (ISO 7380) | 5 | through the base into the top |
| M3 x 8 button head screw (ISO 7380) | 7 | 3 panel board to top, 4 screen |
| M3 x 6 button head screw (ISO 7380) | 5 | main board to base |
| Flat washer M3, 6 x 0.5 mm (DIN 433) | 4 | screen |
| Nylon spacer, 2.5 mm long, for M3 | 4 | screen |
| Thin nut M3, 1.8 mm (DIN 439) | 4 | screen, behind the panel board |
| Velostat sheet, 0.1 mm | 1 | 17 pieces, plus one for the test |
| Foam strip, 1 mm | | dark border of the screen |
| Rubber feet, 10 to 12 mm, at least 3 mm high | 5 | corners and centre |
| Ribbon cable, 16-way, with two 2 x 8 sockets (2.54 mm), about 150 mm | 1 | between the boards |
| Jumper cap, 2.54 mm | 2 | the panel's self-test |
| USB cable with a USB-A plug, to be cut | 1 | loading the panel's firmware |
| Glue for clear plastic | | light guides in the caps |

Use button heads everywhere: cap screws are too tall. The case uses no magnets and no glue, except
one drop in each button cap.

**Filament:** PLA or PETG for the shell, translucent TPU of about 95A for the pads, clear PETG for
the light guides, any colour for caps and knobs.

**For the pad test:** copper tape, card of at least 40 x 60 mm, two thin wires; for the strike
recording a Raspberry Pi Pico 2 and three 10k resistors.

**Tools:** iron with fine tip, hot air, solder paste, thin solder wire, flux, braid, tweezers,
magnifier, isopropyl alcohol, heat-proof tape, flush cutter, multimeter, bench supply with
adjustable current limit, 2 mm hex key with at least 30 mm of blade, a small spanner or pliers for
the thin nuts, ruler or calipers, sharp knife, thin wire with female pin sockets for the panel's
header. What the main board needs on top is in
[its guide](bring-up-main-board.md#what-you-need).

## 3. Printing

Use 0.2 mm layers and **elephant-foot compensation of about 0.2 mm**. The STL files already lie in
printing position, so do not turn them. None needs supports, and each fits a 220 x 220 mm bed. The
project sets no wall count or infill except for the light guides, and no print has been timed.

**Our suggestion, not tested:** a 0.4 mm nozzle, 3 walls, 25 % infill for `top` and `base`; for
the pads turn on thin-wall detection and print the legs slowly. Check in the slicer's preview that
thin walls are solid.

| STL | Copies | Material | Lies | Size as printed, mm (check) |
|---|---|---|---|---|
| `top.stl` | 1 | PLA or PETG | top face down | 180 x 208 x 10.4 |
| `base.stl` | 1 | PLA or PETG | floor down | 180 x 208 x 29.2 |
| `rear.stl` | 1 | PLA or PETG | outer face down | 174.8 x 26.4 x 5.5 |
| `pad.stl` | 16 | TPU about 95A, translucent | face down | 29.4 x 29.4 x 12.4 (face 27 x 27) |
| `pad_sub.stl` | 1 | same | face down | 24.4 x 24.4 x 12.4 (face 22 x 22) |
| `cap.stl` | 32 | any | face down | 12.2 x 11.1 x 8.1 (face 10 x 10 with bevel) |
| `lightguide.stl` | 32 | clear PETG, 100 % infill | lying down | 7.6 x 10.4 x 2.7 |
| `knob_pot.stl` | 4 | any | face down | 14.9 across, 10.9 high |
| `knob_encoder.stl` | 1 | any | face down | 14.9 across, 15.2 high |

**The fits.** Moving parts have 0.3 mm of room all round, fixed parts that slide together 0.2 mm.

| Check after printing | Should be | If not |
|---|---|---|
| Cap in its opening in the top (10.6 mm square) | slides freely, barely rocks | elephant foot; clean the edges |
| Pad in its opening (27.6 mm; sub pad 22.6 mm) | 0.3 mm gap all round, does not stick | same |
| Pad on a flat table | stands on its four feet, the middle 0.4 mm clear | warped, or a leg is damaged |
| Pad legs (strips 0.65 mm thick) | both strips of every leg solid | print slower |
| Knob on its pot or encoder shaft | pushes on by hand, turns with the shaft | the hole is 6.1 mm for a 6 mm shaft |
| Inserts' holes in top and base | 4.0 mm | |
| Rear plate in the base | slides down its grooves | clean the grooves and the plate's edge |

**Print one pad first.** Before the other 16, lay it with its Velostat on the real panel board
inside the printed top. It must rest without pressing, react to a light tap, come back every time
and feel the same after a hundred hits. Too stiff or too soft: change `leg_t` in `case/common.scad`
in steps of 0.05 mm and rebuild (`python tools/build_case.py`, needs OpenSCAD).

**Measure before printing.** The [case page](../case/README.md#measure-before-printing) lists every
value that could not be confirmed: the screen (`top`), the collar of pot and encoder (`top`,
knobs), the USB-C socket and your cable's plug (`rear`), the card slot (`base`) and the Velostat
(pads, so already at step 2). If one differs, change it and rebuild.

## 4. The pads

From bottom to top, each pad is:

1. two gold electrodes on the panel board, with an LED in the middle,
2. one loose piece of Velostat,
3. the printed TPU pad: four legs stand on the board and hold its middle 0.3 mm above the sheet,
4. the top of the case, which keeps the pad in by its tabs.

**Cut the Velostat:**

| Piece | Count | Hole | Corners |
|---|---|---|---|
| Velostat piece 25 x 25 mm | 16 | 8 mm, in the middle | 2 mm radius |
| Velostat piece 20 x 20 mm (sub pad) | 1 | 8 mm, in the middle | 2 mm radius |

A card template and a sharp knife or punch are enough.

**Do not glue the sheet.** Lay each piece on its electrodes, hole over the LED, and tape **two
opposite corners** (not tested). The board is later lowered face down onto the pads, and a sheet
held at one corner could hang or fold onto a pad's legs.

- Use small pieces of thin tape across the corner only: at most 1 mm onto the sheet and at most
  1 mm past it. Further in, the pad presses on the tape; further out, a post of the top does.
- Never tape the middle of a side: the pad's legs stand there.
- Keep flux and fingers off the gold.

**What a meter should read.** These are estimates; nobody has measured this pad.

| Where | Released | Pressed |
|---|---|---|
| Copper tape test, ohms between its two wires | well above 30k | below about 30k when pressed hard, falling steadily as you press harder |
| Real board, powered, volts at the pad's resistor (below) against `TP5` | well below half of the voltage at `TP3` | above half when hit hard |

The pads' resistors are `R12` to `R27` for pads 1 to 16 and `R28` for the sub pad; measure at the
end that is not ground. They are on the back: stand the board on supports at its edges, press the
pad from above and hold the probe to the resistor from below. The firmware's self-test is the
easier check. If a pad rests too high or never gets
low enough, `R12` to `R28` may need another value.

## 5. Solder the panel board

Read [which way round the parts go](../hardware/panel/fab/README.md#soldering-by-hand) first. The
notes in the [parts list](../hardware/panel/fab/panel-bom.csv) (written from
[`fab_notes.json`](../hardware/panel/fab_notes.json)) are the authority for every polarised part.

- Print [`panel-assembly.pdf`](../hardware/panel/fab/panel-assembly.pdf) at 100 %. Small parts are
  on the back and many have **no name printed on the board**: find them in that drawing.
- Before soldering, measure the bare board: `TP1`, `TP2`, `TP3`, `TP4` and `TP13` must each read
  open to `TP5` (ground).
- A hot plate only works while one side is empty.
- Keep the 17 gold electrodes clean: cover them with heat-proof tape while you work on the front.

### Stage A: the processor and its parts (back)

1. **`U1` (RP2350B) first**, with hot air, alone. Its pins are 0.4 mm apart and it has a pad
   underneath. Pin 1 dot to pin 1. Little paste on the centre pad; flux; check every side with the
   magnifier.
2. `U2` (flash), `Y1`, `L1` (**its dot goes to pad 1, on +1V1**; turned round, the core supply
   does not work), then the small parts around them.

**Check:** no two neighbouring pins of `U1` bridged. `TP4` and `TP2` to `TP5`: not near zero.

### Stage B: the rest of the back

Regulator `U4`, `D34` (band = cathode), `U5`, the multiplexer `U3`, all remaining resistors and
capacitors, the diodes `D1` to `D32` (band = cathode), `C1` and `C2` (plus to pad 1). Test points
are bare copper.

**Check, power off:**

| Measure | Expected |
|---|---|
| `TP1`, `TP2`, `TP13` to `TP5` | not near zero (the reading climbs as capacitors charge) |
| Diode mode, red on `TP1`, black on `TP13` | conducts; the other way round it does not (`D34`) |
| Each pad: one of its two electrodes to `TP3` | near zero |
| The other electrode of the same pad to `TP5` | 10k |

Touch the electrodes lightly, at the edge.

### Stage C: LEDs, buttons, knobs (front)

1. **The LEDs.** The two types are marked differently, and one has no corner mark at all:

   | LEDs | Count | How it goes |
   |---|---|---|
   | SK6812MINI, `LED1` to `LED17` (pads) | 17 | the part's corner mark to the board's cut corner (pad 3, DIN) |
   | WS2812B-2020, `LED18` to `LED49` (buttons) | 32 | the **black stripe** under the part on the side of the board's cut corner (pad 1, DOUT, **not** DIN) |

   They are small plastic parts: use little hot air or a fine iron, and do not press on them.
2. `D33` (find its cathode mark in the maker's sheet; it goes to pad 1).
3. The 32 switches, flat on the board: the caps rest on them.
4. The four pots `RV1` to `RV4` and the encoder `ENC1`, flat on the board, pots with their three
   terminals towards the front. **Behind `K1`, `K2`, `K3`, cut pins and lugs to 2.0 mm:** the
   jacks of the main board are close underneath (2.2 mm is the limit there). It does no harm to
   cut all of them.

**Check, power off:**

| Measure | Expected |
|---|---|
| `TP13` to `TP5` | not near zero |
| `TP3` to `TP5` | about 2.5k (the four 10k pots; chips may lower it) |
| A switch, ohms across two diagonally opposite legs | open, near zero when pressed |
| `J1` hole of pin 8 to `TP2`; pin 14 to `TP2` | about 10k; about 11k |

### Stage D: connectors and the screen, last

1. `J1`, the 2 x 8 header, on the **back**, long pins away from the board. `J3` (SWD), back.
2. **Before soldering the screen,** check that the pin labels on its back match the board: VCC, GND,
   LCD_CS, LCD_RST, LCD_RS, SDI, SCK, LED, SDO, CTP_SCL, CTP_RST, CTP_SDA, CTP_INT, SD_CS.
3. Put the four spacers between module and board, then the four M3 x 8 screws, each with a washer
   on the module and a thin nut behind the panel board. Then solder the header pins.
4. **Cut the header pins to 2.0 mm behind the board. This is required:** as soldered they stick out
   about 4.2 mm and would touch the MIC/GTR jack. Nothing behind the screen, nuts included, may
   stand out more than 2.2 mm.
5. Stick 1 mm foam on the dark border of the glass.

![Side view: the screen's header pins above the MIC/GTR jack](images/screen-header.png)

*Seen from the right side of the unit, rear to the left.*

**Check:** no bridges on `J1` or the screen's header; `J1` pins 1 and 3 not near zero to each other.

## 6. First power of the panel alone

Set the bench supply to 5.0 V with a limit of **0.3 A**, check it with the meter, switch it off,
then connect: plus to `J1` pin 1, ground to pin 3. Pin 1 is labelled on the back of the board.
Pins 1 and 2 are +5 V, 3 and 4 ground; do not let the sockets touch other pins.

With an empty flash, measure against `TP5`:

| Point | Expected |
|---|---|
| Supply current | below 0.1 A |
| `TP1` (+5V) | 5.0 V |
| `TP13` (LED supply) | 0.3 to 0.4 V below `TP1` |
| `TP2` (+3V3) | 3.3 V |
| `TP3` (+3V3A) | at most 0.1 V below `TP2` |
| `TP4` (+1V1) | 1.1 V |
| `J1` pin 8 and pin 14 | 3.3 V |
| `J2` pin 8 (backlight) | about 0.3 V |
| `J2` pin 4 (screen reset) | 0 V |

`J2` is the screen's header. Pin 1 has the square pad and is the one nearest the front edge; count
from it.

The screen and all LEDs stay dark and nothing gets warm. If a value is wrong, switch off and find
out why before you go on.

**Then the firmware.** Follow [Panel firmware](../firmware/panel/README.md): how to load it (the
panel has no USB socket), its self-test, and the full list of first checks for pads, buttons, LEDs,
screen and knobs. The self-test asks for two jumper caps on `J1`; **take them off again before the
ribbon cable goes on.** If that page is not there yet, the panel stops here.

When the self-test is good, try your one pad on the real board inside the printed top, as in
[section 3](#3-printing), and only then print the other pads.

## 7. Join the boards and close the case

The main board must have passed every check marked **[M]** (multimeter and supply only) in
[its guide](bring-up-main-board.md): stages 1 to 6, "What you can test without XU316 firmware" and
"Changing to USB power". The checks marked [S] need an oscilloscope, [J] a debug adapter and the
XMOS tools, and [F] firmware that does not exist: do not wait for them. The panel board must have
passed section 6 and its self-test, **with both jumper caps taken off again.**

### The ribbon cable

**The headers have no key. A socket turned round puts 5 V on ground.** Every time you plug the
cable in, also later: pin 1 to pin 1, and measure before any power.

1. Mark pin 1 on both sockets (the coloured wire of the ribbon). With the meter, check that each pin
   of one socket goes to the same number on the other, and not to its neighbour.
2. **Pin 1 is at the right end on both boards, seen from the front with the case upright.** It is
   in the front row on the panel (marked "J1 pin 1") and in the rear row on the main board (at the
   printed dot).
3. **Before plugging in**, with no power, on each board's `J1`: pins 12 and 13 (CC1_SENSE,
   CC2_SENSE) must not be near zero to pin 1, to pin 3 or to each other.
4. Plug in, pin 1 to pin 1, still no power. Then:

| Measure | Expected |
|---|---|
| Main `TP101` to panel `TP1` (+5 V goes through) | near zero |
| Main `TP101` to panel `TP5` (a turned socket shows here) | **not** near zero |
| Main `TP107` to panel `TP5` (ground) | near zero |
| Main `TP101` to `TP107` (5 V to ground) | not near zero |
| Main `TP102` to panel `TP2` (the two 3.3 V supplies) | not near zero: they are not joined |
| Main `TP101` to `TP102`; panel `TP1` to `TP2` (5 V to 3.3 V) | not near zero |

If one is wrong, unplug the ribbon and look for the cause. Then power up as in
[Panel link](bring-up-main-board.md#panel-link), with its current limits.

### Assembly

Work on a soft cloth, everything unplugged. Coordinates below are millimetres on the panel board
from its rear left corner, seen from above.

1. Press the inserts in with the soldering iron: **eight M3 x 5.7 into the top, five M3 x 4 into the
   base**, straight and flush.
2. Glue a light guide into each cap with one small drop, tops level. Let it set.
3. Check that the screen is soldered, trimmed, screwed down with its thin nuts and has its foam
   (stage D).
4. Lay the Velostat pieces on the electrodes, each taped at two opposite corners (section 4).
5. Put the top face down. Drop in the caps (light bar to the rear) and the pads.
6. Lower the panel board on top, face down. Fix it with **three M3 x 8** screws: (98, 3.8) at the
   rear, (168.5, 76) at the right edge, (3.5, 196.5) at the front left.
7. Fix the 6.35 mm jacks to the rear plate with their nuts. Lower plate and main board together
   into the base: the plate slides down its grooves, the board goes over the posts. Fix the board
   with **five M3 x 6** screws.
8. Plug the ribbon into the main board from the front, then into the panel board: **pin 1 to
   pin 1, the marked wire at the right end on both boards, seen from the front with the case
   upright.** A turned socket puts 5 V on ground. Before you close the case, without power, measure
   main `TP101` to panel `TP1`: near zero; main `TP101` to panel `TP5`: not near zero.
9. Hold the top with its front raised about 1 cm and about 3 mm forward. Push it straight back so
   that the three ribs of the rear plate enter its windows, then lower the front. Lay the slack of
   the ribbon in one flat fold towards the front, under the right-hand buttons, not over the main
   board.
10. Turn the unit over and drive **five M3 x 30** screws from below: (25.15, 66), (166.5, 32.5),
    (96, 108), (36, 168), (156, 183). Do not force them.
11. Stick on the five feet, clear of the screw holes; they keep the floor's air slots open. Push on
    the knobs.

**Check:** every cap clicks and comes back, every pad moves and comes back, the knobs turn without
rubbing, the plugs go fully in. Then power on the bench supply or a USB-C charger as in the bring-up
guide.

### Taking it apart

Switch off and unplug everything. Pull off the knobs, turn the unit over on a cloth and undo the
five M3 x 30 screws. Turn it back, lift the front about 1 cm and pull the top forward off the ribs;
unplug the ribbon from the panel board. To take the panel board off the top, lay the top face down
and undo the three M3 x 8 screws: pads and caps are then loose. The main board and rear plate lift
out after the five M3 x 6 screws.

When you put it together again, follow steps 8 to 11: **pin 1 to pin 1** and the two meter readings
before any power.

## 8. What is not proven, and what to expect

- **Nothing has been built or measured.** Currents, heat, noise and voltages are calculated or from
  datasheets.
- **No XU316 firmware:** no sound, no card, no USB audio yet.
- **Panel firmware** is tested on a PC only; its drivers are checked against datasheets.
- **Pads:** sheet resistance and force (calculated 0.37 to 0.92 N for the full stroke) are unmeasured.
- **The case** is unprinted. The screen, the collar of the pots, the USB plug and the card slot
  opening rest on values to measure.
- **Power:** use a USB-C charger of 1.5 A or 3 A. A 500 mA computer port cannot be guaranteed. A
  charger above 5.21 V may be refused ([power budget](power-budget.md)).
- **LED colours** can be off on a weak supply or long cable, cold, at full brightness.
- The top can lift about 0.5 mm at the rear left, where no screw fits. The status light is bright
  only seen from nearly above.

## 9. Troubleshooting

Always switch off before you touch or solder.

| Symptom | Look at |
|---|---|
| Supply goes to its limit | a bridge or a turned part: `D34`, `C1`, `C2`, `U4`, the LEDs; the ribbon the wrong way round |
| `TP2` not 3.3 V | `U4`, its capacitors, a bridge at `U1` |
| `TP4` not 1.1 V | `L1` turned round, `C22`, `C23`, `U1`'s solder |
| Computer shows no drive | the cable on `TP11`, `TP12`, `TP5`; `PANEL_BOOT` as in the firmware page |
| No LED lights | `TP9` (data), `D34`, `U5`, `LED1` |
| LEDs light up to one point | the first dark LED or the one before it: orientation, solder |
| Screen dark or white | header solder and bridges, pin labels, `J2` pin 8 and pin 4 |
| A pad always reads pressed | Velostat too conductive, the pad presses at rest, a bridge between the electrodes |
| A pad never reads | the sheet or tape out of place; `R12` to `R28`, `U3` and its 1k resistor (`R41` to `R58`) |
| A button or a row of buttons dead | the switch, its diode (`D1` to `D32`) turned round, a row or column pin of `U1` |
| Knob jumps or does nothing | its solder, its capacitor, `TP3` |
| Encoder counts backwards | firmware page, first power-up |
| A cap or pad sticks | elephant foot, burrs; the top not seated on the ribs |
| Top does not go down at the rear | a rib missed its window; a pin longer than 2.2 mm over the jacks |
| Main board problems | [its guide](bring-up-main-board.md) |
