# Case

Nine printed parts, about 180 x 208 x 36 mm without feet and knobs. **Not proven on hardware:** nothing
has been printed yet, and the boards were not finished when this was drawn.

    python tools/build_case.py                              # rebuild the STLs whose sources changed
    python tools/build_case.py renders                      # pictures in case/renders
    python -m unittest tools.tests.test_mechanical tools.tests.test_case tools.tests.test_pad_spring

Positions come from the two `mechanical.json` files through `case/params.scad`, which is generated.
Everything else is a named dimension in `common.scad`; the sizes of bought parts are in `mock.scad`.
A full rebuild takes several minutes. The STLs are committed, and a test fails if they are out of date.

When a board layout changes, export it first, with KiCad's Python:

    "C:/Program Files/KiCad/10.0/bin/python.exe" tools/export_mech.py board hardware/panel/panel.kicad_pcb hardware/panel/mechanical.json

A part with an off-centre axis needs an entry in `AXES` there; a rear connector without one stops the export.

![Section through the pads](renders/section-pad.png)

Cut through a pad row: sand = pad, purple = Velostat and yellow = electrode (both drawn thicker than they
are), pink = LED, green = panel board, blue-grey = base with its posts. In
[section-button.png](renders/section-button.png) also grey = cap, light blue = light guide, black and
red = switch.

## Print

| STL | Copies | Material | Notes |
|---|---|---|---|
| `top` | 1 | PLA or PETG | Face down. Fill the engraved text with paint if you like. |
| `base` | 1 | PLA or PETG | |
| `rear` | 1 | PLA or PETG | Outer face down |
| `pad` | 16 | Translucent TPU, about 95A | Face down, no supports. **Print one first: see below.** |
| `pad_sub` | 1 | Same | |
| `cap` | 32 | Any colour | Face down |
| `lightguide` | 32 | Clear PETG | Lying down, 100 % infill |
| `knob_pot` | 4 | Any | Face down |
| `knob_encoder` | 1 | Any | Face down |

All parts print without supports: slopes are 45 degrees, level roofs are bridges or stick out 0.5 mm at
most. Use layers of 0.2 mm. The STLs are already in printing position.

- **Set the slicer's elephant-foot compensation to about 0.2 mm.** The visible edges of the top, pads and caps lie
  on the bed, and a squashed first layer uses up the 0.3 mm gap around them.
- The legs of the pads are 0.65 mm thick. Print them slowly, and check in the preview that both strips are solid.

**Required before printing all 17 pads:** print one, lay it with its Velostat on the real panel board (solder mask
and gold electrodes, not paper), and hold it in the printed top. It must rest without pressing, react to a light
tap, come back each time and feel the same after a hundred hits. Too stiff or too soft: change `leg_t` in `common.scad`. The force grows with
its third power, so go in steps of 0.05 mm.

## Buy

| Item | Count |
|---|---|
| Heat-set insert M3 x 5.7, 4.6 mm outside, for a 4.0 mm hole | 8 |
| Heat-set insert M3 x 4, for a 4.0 mm hole | 5 |
| M3 button head screw (ISO 7380) x 30 / x 8 / x 6 | 5 / 3 / 5 |
| For the screen: M3 x 8 button head, small washer 6 x 0.5 mm (DIN 433), 2.5 mm nylon spacer, 1.8 mm thin nut (DIN 439) | 4 each |
| 16-way ribbon cable, 2 x 8 sockets, about 150 mm | 1 |
| Velostat, 25 x 25 mm (sub pad 20 x 20) with an 8 mm hole and 2 mm rounded corners | 17 |
| Foam strip, 1 mm, for the dark border of the screen | |
| Rubber feet, 10 to 12 mm, at least 3 mm high | 5: corners and centre |

Cap screws are too tall: use button heads everywhere.

## Measure before printing

These could not be confirmed from a drawing, or differ between sellers. Check the part you bought, change
the named value in `common.scad` and rebuild. A test checks that each name changes the parts listed.

| What | Value used | Name | Changes |
|---|---|---|---|
| Screen: lit area, and its distance from the end without the header | 64.8 x 48.6 mm, 9.89 | `screen_lit`, `screen_lit_x0` | `top` |
| Screen: glass, and its distance from that end | 77.7 x 55.04 mm, 6.39 | `screen_glass`, `screen_glass_x0` | `top` |
| Collar of the knobs and encoder, diameter | 7.0 mm | `collar_d` | `top`, `knob_pot`, `knob_encoder` |
| USB-C socket: height of its axis | 1.7 mm | `usb_c_axis` | `rear` |
| USB-C cable: plug shell. The largest the USB standard allows, from memory | 12.35 x 6.5 mm | `usb_plug` | `rear` |
| Opening for fingers at the card slot | 18 x 11 mm | `sd_window` | `base` |
| Velostat | 0.1 mm | `velostat_t` | `pad`, `pad_sub` |

## Assumed for the collision test

No printed part depends on these. If yours differs, change the value in `mock.scad` or `common.scad` and run the tests:
they tell you whether it still fits.

| What | Value used | Name | Stand-in |
|---|---|---|---|
| 3.5 mm plug | 10.5 mm diameter | `trs35_plug_d` | `plugs` |
| Nut of the 6.35 mm jacks | 14.5 x 2.5 mm | `jack635_nut` | `main_board` |
| 6.35 mm plug | 14.5 mm diameter | `jack635_plug_d` | `plugs` |
| Ribbon socket on its header, with strain relief | 25.5 x 6.3 x 16.1 mm | `ribbon` | `panel_board` |
| Card sticking out of its slot | 1.5 mm | `sd_card` | `main_board` |
| Holes of the screen module | 84.5 x 49.04 mm | `screen_holes` | `panel_board` |

Heights of parts on the boards (jacks 12.7 and 12.9 mm, screen 7.04 mm, LEDs 1.9 and 0.9 mm) are in the `mechanical.json` files. The screen may be
up to 7.5 mm high; the foam takes up the rest.

## Sources

Read online in December 2026. No drawing is stored here.

| Part | Dimensions used | Source |
|---|---|---|
| RK09D1130C3W | Body 9.8 wide, 6.8 high; collar to 11.8; shaft 6.0 with 4.5 flat over 7, end at 20.0; flat at 30 degrees when fully anticlockwise | Alps Alpine product page, drawing 421 |
| EC11E15244G1 | Body 11.7 wide, 4.5 high; collar 7 long, to 11.5; shaft 6.0 with 4.5 flat over 10, end at 24.5; push 0.5 | Alps Alpine product page, drawing 82 |
| PTS645SM43SMTR92 | Body 6 x 6, 9.0 over the leads, housing 3.45, top 4.3, plunger 3.5 | KiCad 10 3D model; C&K's datasheet could not be opened |
| Screen MSP3222 | Board 90.50 x 55.04 x 1.6; holes 84.50 x 49.04, 3.2; glass 77.70 x 2.4, 6.39 from the end without the header; lit area 64.80 x 48.60, 9.89 from that end, centred the other way; header 2.00 from its end, plastic 2.54 | LCD wiki size drawing V1.0. Its digits came out scrambled and were decoded; every chain of dimensions adds up. |
| NRJ6HF, 6.35 mm | Body 15.75 x 24.3 x 12.7 (up to 12.9); axis 6.5 up and 6.43 / 9.32 from the sides; nose 8.9; hole 11.2 | Neutrik drawing ST-NRJ6HF |
| SJ1-3535NG, 3.5 mm | Body 8.2 wide, 14 deep, 12.5 high (+-0.2); axis 7.0 up, 4.9 from the side towards -x and 3.3 from the other, seen from above with the rear edge away; nose 4.0 long, 6.0 across; body 0.8 behind the board edge | Same Sky drawing SJ1-353XNG as noted in `hardware/main/README.md`; the sides checked against KiCad 10's footprint |
| EG1224 power switch | Body 13.8 x 6.5 x 8.5; axis 5.5 up; lever 5 x 4, tip 9 in front of the body, travel 4 | E-Switch drawing, as passed on by the main board design |
| USB4105 | 8.94 x 7.35 x 3.3; mouth at the board edge | KiCad 10 3D model; footprint `USB_C_Receptacle_GCT_USB4105`, its PCB Edge line |
| DM3AT | 15.7 x 14 x 1.8 | KiCad 10 footprint and 3D model |
| M3 insert | 4.0 hole, 4.6 outside, 1.6 wall | Distrelec data sheet 2040616 |

The jacks, USB-C socket, switch and card slot are the parts named in `hardware/main/README.md`. None has been held in the hand.

## Height

36.0 mm from the underside of the base to the top surface. The feet add their own height.

| From | To | What |
|---|---|---|
| 0 | 2.4 | Floor |
| 2.4 | 6.0 | Air and solder tails under the main board |
| 6.0 | 7.6 | Main board |
| 7.6 | 20.5 | 6.35 mm jacks at 12.9, the most their drawing allows; 3.5 mm jacks end at 20.3 |
| 20.5 | 24.0 | Free; panel parts may use 2.2 of it above the jacks |
| 24.0 | 25.6 | Panel board |
| 25.6 | 33.6 | Switches, screen (to 32.6), pot bodies |
| 33.6 | 36.0 | Plate |

**The 6.35 mm jacks set the height**, together with the 2.2 mm of tails and nuts above them and
1.3 mm of clearance. Above the board there are 16.4 mm to the panel board and 14.2 mm to its lowest tail,
where the 6.35 mm jacks need 13.2. The 3.5 mm jacks have 1.65 mm to the shelf of the rear plate and 1.5 mm to
the tails. Pads stand 2.0 mm proud and caps 1.6 mm.

### Tallest main board parts

At least 1.3 mm below whatever hangs from the panel board. Board coordinates of the main board.

| Area | Limit above the board |
|---|---|
| Rear, y 0 to 24, x 66 to 169 (6.35 mm jacks) | 12.9 mm, if the panel carries nothing taller than 2.2 mm underneath |
| Rear, y 0 to 3, x 8 to 64 | 12.8 mm, under the shelf that holds the panel board |
| Everywhere else | 14.9 mm less the height of the panel part above it |
| Under the board | 2.5 mm of tails |

## Rules for the boards

**Around each of the eight panel mounting holes keep 3.5 mm radius free of copper on both outer layers**: the
screw head presses on one side and the printed boss on the other.

Panel board, underside. Keep these circles free of parts. Tracks may pass, except inside the 3.5 mm around
a mounting hole.

| Where | Radius |
|---|---|
| Pad corners: x 6, 36, 66, 96, 126 with y 78, 108, 138, 168, 198 | 4.0 |
| Half way along each pad side | 3.0 |
| Sub pad: (139.5, 32.5), (139.5, 59.5), (166.5, 59.5) | 3.5 |
| The eight mounting holes | 4.0 |
| Rear edge, x 8 to 64 | 2.0 mm strip |

- Nothing taller than 2.2 mm underneath in the jack area (y below 24). Up to 13 mm in front of the
  main board (y above 75), but 9 mm over the ribbon socket (x 136 to 162, y up to 90).
- Top side: 4.0 mm around the mounting holes, 3.5 mm around the inner pad corners, and for the pad's legs a flat patch
  4 mm wide in the middle of every pad side, 13.0 to 14.7 mm from the pad's centre (sub pad: 10.5 to 12.2). No parts, open copper or silkscreen there.
  The legs widen above their feet, so parts right beside a patch may be at most 0.8 mm high.
- Button LEDs sit 4.6 mm behind the switch centre.
- Pots have their terminals towards the front, or the knob pointers will be wrong.
- `J2` in `mechanical.json` is the centre of the screen module, not of its pin row, `rot` 0 has the header at
  the right. All angles are KiCad's footprint angles as placed.

Main board: the right-angle `J1` needs its mating face at the front edge, x 136 to 162. Five 3.2 mm
holes take screws; the 6.6 and 7.6 mm holes let posts through and need 1 mm of space around them. The
rear edge sits 0.4 mm inside the rear plate. `J3` to `J5` lie with the wider side of the body towards -x, and the front faces of their bodies
sit 0.8 mm behind the board edge. For them y in `mechanical.json` is that front face, as `tools/export_mech.py`
gives it: 0.8, with y = 0 the board's rear edge. For `J6` to
`J11` it is -0.4: their body faces touch the inner face of the rear plate, 0.4 mm outside the edge. Placed at 0, tightening
their nuts would strain the solder joints. The mouth of `J2` is at the edge, y 0. `SW1` is given by the middle of its body, (8, 6.95): its front is 3.7 mm
from the edge, so the lever stands 2.5 mm out of the case. The case takes only x from the rear parts other than `SW1`.

## How it works

**Pads.** Each pad is one piece of TPU. Four legs stand on the board and hold
the plunger 0.3 mm above the Velostat: no preload, so the sheet is not squeezed at rest. A hit bends the legs,
and the plunger lands flat on the electrode ring. Each leg is a diamond of two thin mirrored strips on one flat foot. Their
sideways forces cancel, so the foot has nothing to slide for and the force is the same on any surface: 0.37 to 0.92 N
for the full stroke, for TPU of 20 to 50 MPa, at 3 % strain (`tools/tests/test_pad_spring.py`). Tabs under the plate keep the pad in. An 8 mm bore over the LED ends 3 mm below the face, so
light passes and nothing touches the LED. Force and feel are calculated, not measured.

**Buttons.** The cap rests on the switch, guided 4.5 mm deep. Its tabs meet the guide after 0.3 mm, so it
cannot tilt more than about 2.5 degrees. A clear bar at its rear edge carries the light from the LED up.

**Hits.** Posts under the corners and sides of every pad carry a hit to the floor. The sub pad has four posts
of its own that pass through the main board without touching it.

**Screen.** The module stands on its header and four spacers. The plate covers the dark border of the glass and
stays 1 mm away from it; soft foam fills the gap. A low rim keeps the glass from shifting.

**Rear left.** No case screw fits there. Three ribs of the rear plate pass through windows in the tongue of
the top and hold it down over 1.8 mm, 1.6 mm with the top pushed fully forwards. The face that rests on a rib is
printed as a 10 mm bridge, so there is 0.5 mm of play under each rib for its sag and other print errors: the top
can lift that far at the rear left. The rib tips are chamfered to find their windows.

**Status light.** A 1.5 mm hole in the top, between REC and RSMP, lies above `D33`. The LED sits 8 mm below the
surface, so it is bright only seen from nearly above.

**Plugs.** 3.5 mm plug bodies up to 10.5 mm go fully in with their neighbours plugged in.

**Air.** Slots in the floor under the main board and in both sides. Keep the feet: they feed the floor slots.

## Assembly

Work on a soft cloth. You need a 2 mm hex screwdriver with a blade of at least 30 mm.

1. Press the inserts in with a soldering iron: eight M3 x 5.7 into the top, five M3 x 4 into the base.
2. Glue a light guide into each cap with one small drop, tops level.
3. **Solder the screen, then cut its header pins to 2.0 mm or less behind the panel board. This is
   required:** untrimmed they stick out 4.2 mm and touch the MIC/GTR jack. Fit its spacers, and its screws with
   washer and thin nut (nothing may stand out more than 2.2 mm behind the board), and stick foam on the dark border of the glass.
   Behind K1, K2 and K3 cut the pots' pins and lugs to 2.0 mm: the jacks are close under them, and 2.2 mm is the limit there.
4. Lay the Velostat pieces on the electrodes, holes over the LEDs, each held by small pieces of tape at two opposite
   corners, so that it cannot hang or fold when the board is turned face down (not tested). The tape reaches at most 1 mm onto
   the sheet and 1 mm past it, and never lies where a pad's leg stands, in the middle of a side.
5. Put the top face down. Drop in the caps (light bar to the rear) and the pads. Lower the panel board on
   top, face down, and fix it with three M3 x 8 screws: (98, 3.8), (168.5, 76), (3.5, 196.5).
6. Fix the jacks to the rear plate with their nuts. Lower plate and main board together into the base: the plate slides
   down its grooves and the board over the posts. Fix it with five M3 x 6 screws.
7. Plug the ribbon into the main board from the front, then into the panel board. The headers have no key: pin 1 is at the right end
   on both boards, seen from the front with the case upright.
8. Hold the top with its front raised about 1 cm and about 3 mm forward, push it straight back so that the three ribs
   of the rear plate enter its windows, and lower the front. Lay the
   slack of the ribbon in one flat fold towards the front, in the free space under the right-hand buttons (x 136 to 162, 21 mm high),
   not over the main board, where it would block the air.
9. Turn it over and drive five M3 x 30 screws from below: (25.15, 66), (166.5, 32.5), (96, 108), (36, 168), (156, 183).
10. Stick on the feet, clear of the screw holes. Push on the knobs.

To open it, pull off the knobs if you want to work on the top, undo the five screws from below, lift the front about
1 cm and pull the top forward off the ribs. Nothing is glued except the light guides.

## Changes for the real 3.5 mm jacks

The jacks J3 to J5 are 12.7 mm high with their axis 7.0 mm above the board; the case had assumed 5 and 2.5. **Print
`top` and `rear` again** if you printed them before: `rear` has new holes, higher labels, ribs instead of hook
pockets; `top` has windows instead of hooks, and the hole for the status light. The other seven parts are the same.
