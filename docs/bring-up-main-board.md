# Building and starting the main board

For the first board, soldered by hand. **Nobody has built this board before.** Voltages and resistances
below are calculated from the schematic and the makers' datasheets; figures marked **(e)** are estimates.
Write down what you really measure: it is the first real data on this design.

Build in stages, and check after each one. A mistake then costs one stage, not the board.

**The firmware of the XU316 does not exist yet.** Each check says what it needs:

| Mark | Needs |
|---|---|
| **[M]** | only a multimeter and the supply: do these now |
| **[S]** | an oscilloscope as well; skip it if you have none, but read what it is for |
| **[J]** | an XMOS debug adapter and the XTC Tools on a computer, no firmware of ours |
| **[F]** | firmware or a test program that has yet to be written: cannot be done today |

## Safety, and when to stop

- **Stop and switch off at once** if the supply reaches its current limit, if anything smells, smokes or gets too hot
  to keep a finger near, or if a voltage is outside its range. Look for the cause with the power **off**.
  Never raise the current limit "to see what happens".
- Solder only with the board disconnected from everything: supply, USB, debug adapter, panel board.
- **One source at a time.** Never connect the bench supply and USB together.
- A soldering iron, hot air and a hot plate burn skin and start fires. Work on a surface that does not burn, do not leave
  them alone, and give the board some minutes to cool. Air the room; do not breathe the smoke.
- Wear safety glasses when you cut leads. Wash your hands after soldering.
- The board runs at 5 V or less. That is harmless to touch, but a short circuit can burn you and the board. Take off
  rings and metal bracelets, and keep tools and wire ends off the powered board.
- Touch grounded metal before you touch chips, or better wear a wrist strap.
- **Never wear headphones, and never connect good speakers, in a first test.** Unknown pops can be loud.

## What you need

- Multimeter with fine probe tips. **Bench supply with adjustable current limit**, 0 to 6 V and 1 A or more. It is what
  protects the board from your mistakes; do not start with a USB charger instead.
- Soldering iron with a fine and a broad tip, solder wire 0.5 mm or thinner, plenty of flux, desoldering braid,
  tweezers, magnifier or microscope, isopropyl alcohol, a brush.
- **Hot air or a hot plate** for U1 and U403, which have a ground pad underneath. Solder paste. Heat-proof tape.
- `../hardware/main/fab/main-bom.csv`: how each part goes on the board.
  `../hardware/main/fab/main-assembly.pdf`: where. **21 small parts, mostly around U1, have no name on the board**: find them in
  that drawing or in `../hardware/main/renders/assembly.png`.
- Later: an oscilloscope of 100 MHz or more, an XMOS XTAG4 debug adapter (1.8 V), a USB-C charger of 1.5 A or 3 A.

**Damp chips burst when heated.** U1 may lie open for 168 hours at most before it is heated. Keep it in its sealed bag until the day you
solder it. If the bag has been open longer, ask the seller how to dry it.

"Rear" is the edge with the sockets, "front" the edge with J1, seen from the part side with the rear away from you.

## Before you solder

1. **[M] Look at the bare board.** Measure from each of these pads to TP107 (ground): TP100, TP101, TP102, TP103, TP104, TP105.
   All must read open. If one does not, the board is faulty: do not build it.
2. Sort the parts by the stages below, and leave each in its tape or bag until you place it. Resistors carry
   no name you can trust under a magnifier: **R111, R130, R161, R163** are 0.1 % parts and must not be mixed up with the ordinary 100k and 10k.
3. Note what your meter shows with its probes held together, often 0.1 to 0.5 ohm. "Near zero" below means that.

**With a stencil and a hot plate** you can solder all surface-mounted parts of stages 1 to 5 in one go; SW1 and stage 6 follow by hand. That is
easier, but it loses the protection of the stages: U1 is on the board when the supplies start
for the first time. For the **first** board use the stages, and put paste on by hand. If you do solder all at once, do every
check below in the same order, with the resistances of the later stages and the current limit of stage 1 first.

## Stage 1: supplies

**Solder:** all parts numbered **100 to 199**, then **C240, C241, C242**, then **J2** and last **SW1**.

- Start with the chips, then resistors and capacitors, then the coils L100 and L101.
- C110, C130 and D100 sit in solid copper that carries the heat away. Preheat the board to about 100 C, or use hot air with
  the iron. If the solder does not flow onto the pad within some seconds, stop and use more heat, not more force.
- U104 and U105 look the same and give 1.8 V and 3.3 V: **AJ goes to U104, AL to U105.**
- J2 has pins 0.5 mm apart. Flux, a little solder, then look for bridges with the magnifier.
- Clean off the flux. **Photograph the board, sharp and close, before every first power.** The picture shows later what was there.

### Check 1a: resistances, power off [M]

Nothing connected. Black probe on TP107, red probe on the pad. Capacitors charge from the meter: wait until
the value stands still. The calculated value counts the resistors only. Chips lie in parallel and make
it lower, by an amount that depends on your meter, so only the last column decides.

| Pad | Calculated | Stop if |
|---|---|---|
| TP100 VBUS, SW1 at ON | 8.9k | below 1k |
| TP100 VBUS, SW1 at OFF | 25k | below 1k |
| TP101 +5V | 92k | below 1k |
| TP102 +3V3 | 10.5k | below 500 ohm |
| TP103 +1V8 | 42k | below 500 ohm |
| TP104 +0V9 | 2.9k | below 500 ohm |
| TP105 +3V3A | open | below 1k |
| TP106 RST_N | 52k | below 1k |

**The two VBUS values tell you which end of SW1 is ON.** OFF is with the lever toward terminal 1, left when you look at the lever from
behind the sampler. Mark it.

Then measure between neighbours: TP100 to TP101, TP101 to TP102, TP102 to TP103, TP103 to TP104, TP101 to TP105. None may
be near zero. And from the CC contacts of J2 to ground, at R101 and R102: 5.1k each. Without them a USB-C charger gives no voltage.

| Wrong | Means | Look at |
|---|---|---|
| near zero | a solder bridge, or a part turned round | the chips of that supply; D100 (band at the K); lift parts one by one, the last soldered first |
| much too high | a resistor is missing or not soldered | R111 to R117, R120 and R121, R130 and R131, R150 and R151 |
| +0V9 reads a few ohm | bridge at U103 or L101 | little else is on +0V9 yet |

### Check 1b: first power [M]

1. Solder a red wire to TP100 and a black one to TP107. Nothing in J2.
2. **Before connecting:** set the supply to **5.00 V** and the current limit to **200 mA**. Check the 5.00 V with your meter.
   Switch the supply off, then connect, **red to TP100, black to TP107**. Check the two again: reversed, D100
   conducts and the supply goes to its limit.
3. SW1 at **OFF**. Switch the supply on. The current must be below 5 mA. TP100 shows 5.0 V, all others less than 0.1 V.
4. SW1 to **ON**. The current must be **below 50 mA (e)**. Measure within a minute:

| Point | Net | Good | |
|---|---|---|---|
| TP100 | VBUS | 4.95 to 5.05 V | your supply |
| TP101 | +5V | up to 0.05 V below TP100 | after the input switch |
| TP102 | +3V3 | **3.26 to 3.37 V** | |
| TP103 | +1V8 | **1.76 to 1.84 V** | |
| TP104 | +0V9 | **0.90 to 0.93 V** | **above 0.95 V: never fit U1** |
| TP105 | +3V3A | 3.23 to 3.37 V | |
| TP106 | RST_N | as TP103 | high = all supplies good |
| TP107, TP108 | GND | 0 V | |

5. Wait five minutes. Hold a finger close to U100 to U105, L100 and L101: nothing may be more than hand-warm.
6. SW1 to OFF. TP101 must be below 0.2 V after about a second, and all other supplies too.

The supplies start one after the other: +5V rises in about 47 ms; 12 to 28 ms later +3V3; that allows +1V8 and
+3V3A; +1V8 allows +0V9; RST_N rises 30 to 70 ms after the last. **So look at the first one that is missing:**

| Missing | Measure | Should be | Then suspect |
|---|---|---|---|
| +5V | R113 and R114 where they meet | about 2.5 V; 0.05 V with SW1 at OFF | SW1, R113 to R115, U100 |
| +5V | R111 and R112 where they meet | 1.29 V | R111 and R112 swapped or wrong: U100 believes the voltage is too high |
| +3V3 | R120 and R121 where they meet | 0.54 V | R120, R121 |
| +3V3 | pin 1 of U101 | about 5 V | U101, R122; if it is good: U102, L100 |
| +3V3 wrong value | R130 and R131 where they meet | 0.60 V | R130, R131 |
| +1V8 or +3V3A | R132, the end that is not +3V3 | about 3.3 V | U102; if it is good: U104 or U105 |
| +0V9 | R140, the end that is not +1V8 | about 1.8 V | U104, D103; if it is good: U103, L101 |
| +0V9 wrong value | R150 and R151 where they meet | 0.60 V | R150, R151 |
| RST_N stays low | R160 and R161; R162 and R163; R164 and R165 | 0.43, 0.43 and 0.42 V | the pair that is lower; then U106 |

### Check 1c: too high a voltage [M]

Do this now, while no expensive part is on the board. SW1 at ON, meter on TP101. Raise the supply slowly from 5.0 V, **never above 5.6 V**.
Between **5.21 and 5.56 V** the +5V must disappear. If it is still there at 5.6 V go back to 5.0 V at once and check R111 and R112. Then lower
the supply: +5V returns between 5.32 and 5.02 V.

### Check 1d: switch-off [S]

At switch-off +0V9 must be gone before +1V8 is, or U1 sees a forbidden state (`power-budget.md`, "Order of events"). Our calculation
leaves up to 70 us of overlap in the worst case, so measure it before U1 is on the board. Three probes: TP102, TP103,
TP104, ground clips on TP107 or TP108; trigger on TP102 falling. Switch SW1 off, and also pull the supply wire.

**Good:** when TP103 falls through 1.62 V, TP104 is already below 0.855 V or TP102 already below 1.98 V. If not, do not fit
U1 yet and report the picture: +0V9 then needs an extra load.

**Do not go on** until 1b and 1c are right.

## Stage 2: processor, flash, crystal, debug connector

**Solder U1 first, alone**, with hot air or the hot plate, before the other parts of this stage take away the room.

1. Cover the parts around it with heat-proof tape. A thin layer of paste on the centre pad, not a heap: too much lifts the chip and
   bridges the pins. Flux on the pins' pads.
2. **The small round mark is pin 1 and goes to the dot: U1 front right.** Its print then stands upside down. Look twice; after
   soldering, a wrong U1 is lost.
3. Heat evenly until the solder under the chip melts; it then pulls itself straight. Do not press it down.
4. Solder the pins with flux and little solder. Remove bridges with braid. Look along every row with the magnifier.
5. Measure TP102, TP103 and TP104 to ground. Compare with your own values of stage 1, see check 2a.

Then all other parts numbered **200 to 299** and **U2**. The names of most capacitors here are only in the drawing. Do **not** apply
power before all of them are on.

J200: look up in the parts list how to find its pin 1; the maker's drawing does not settle it.

### Check 2a: resistances, power off [M]

| Pad | Compared with stage 1 | Stop if |
|---|---|---|
| TP102 +3V3, TP103 +1V8 | lower, U1 lies in parallel | below 100 ohm |
| TP104 +0V9 | **much lower is normal**: the core alone may look like some hundred ohm or less (e) | below 5 ohm |
| J200 pin 1 | near zero to TP103 | not connected |
| J200 pins 2, 4, 6, 8, 10 | no two near zero to each other or to ground | near zero |

### Check 2b: power [M]

5.00 V, limit **400 mA**. Expected **30 to 150 mA (e)**; switch off above **250 mA**. Measure the table of check 1b
again: the same limits hold. Then:

| Point | Good | Means |
|---|---|---|
| TP106 | as TP103 | U1 is out of reset |
| U2 pin 1 | 3.2 to 3.4 V, or lower while U1 reads the empty flash | R210 |
| TP200 | any steady value | no clock without firmware |
| U1, after five minutes | not more than warm | hotter: switch off, look for bridges |

| Wrong | Look at |
|---|---|
| +0V9 below 0.90 V | current above 250 mA? Bridge at U1. Otherwise U103, L101 |
| RST_N low, supplies good | bridge at U1 pin 38 or J200 pin 10 |
| +1V8 low | bridge at U1 pins 33 to 38 or 51, or at J200: all of these are 1.8 V pins |

**These pins stand 1.8 V only.** Never touch U1's row of pins 33 to 64 (the rear one), Y200 or J200 with a probe that lies on 3.3 V or 5 V as well.

**[S]** Repeat the switch-off measurement of check 1d now: U1 and its capacitors change the times.

### Check 2c: clock [S]

Probe set to 10x on the end of R201 that faces U1 (XOUT), ground clip short. **Good:** a steady wave of **24.00 MHz**. Its height is not specified.
Probing the crystal itself can stop it. No wave: Y200, R200, R201, C250, C251, and U1 pins 33 and 34. Without an oscilloscope
go on: a program that runs in check 2e proves the clock too.

### Check 2d: debug adapter finds the chip [J]

- The adapter must work at **1.8 V**: XTAG4 or later. An older one puts 3.3 V on U1 and can destroy it.
- Plug it into J200 with the power off, wire 1 at the printed dot. Then switch the board on, then connect the adapter to the computer.
- The XTC Tools come from XMOS. Their site was down when this was written, so we could not try any command. As far as we know `xrun -l` lists the adapters and
  the chips behind them; check it in the tools' own help.

**Good:** the list shows one adapter with an XU316 behind it. **If the adapter is there but no chip:** TP106 high? J200 turned round?
Then the solder of U1 pins 36, 37, 38, 44 and 51. **If it comes and goes:** choose a slower debug clock. RST_N runs beside TDO on the board.

### Check 2e: a program runs, and the flash answers [F]

| Check | Good | If not |
|---|---|---|
| Smallest test program, loaded through the adapter | it reports back | clock (2c); +0V9 under load |
| Flash identity (command 9F) | EF 40 18 | EF 70 18 is the "IM" type, which cannot boot: replace U2. FF or 00: solder of U2 and of U1 pins 1 to 4, 127, 128 |
| Flash written and read back, board started from it | the program starts without the adapter | R210; quad mode of U2 |
| MCLK at TP200 [S] | 24.576 MHz, 0 to 3.3 V | solder of U1 pin 23 |

## Stage 3: memory and card

**Solder:** all parts numbered **300 to 399** and **J12**. A flat iron tip and flux are enough. Do not let solder run into J12.

**[M]** Power off: TP102 to ground as in stage 2, not near zero. TP300 to ground: about **1k** (R312). Pins 1, 2, 3, 5 and 6 of U300, U301, U302 and U303: no two neighbours
near zero, none near zero to ground.

**[M]** Power on, limit **400 mA**, no card. The current rises by less than 10 mA (e).

| Point | Good | If not |
|---|---|---|
| TP102, TP103, TP104, TP106 | as before | the parts just soldered |
| TP300 | below 0.1 V: the card is off until the firmware asks | U304, R310 |
| R301 and R302, the ends that are not +3V3 | 3.2 to 3.4 V | bridge at pin 1 of a memory chip |
| R340, the end that is not +3V3 | 3.3 V; near 0 with a card in J12 | J12, U306 |

**PSRAM [F].** Start at **25 MHz with bursts of 64 bytes or more**, and one pair at a time.

| Step | Good |
|---|---|
| Wait 150 us after power, send the reset commands 66, 99, read the identity (9F) of each chip | 0D 5D, four times. 0D 55 is a chip its maker marked as bad |
| Write and read back patterns: every address, all 0, all 1, alternating, random | no error in a full pass, both pairs |
| The same for an hour, warm | no error |
| 50 MHz, only after looking at the data and the clock with an oscilloscope [S] | no error; otherwise stay at 25 MHz |

One chip wrong: its own pins. Two in the same column wrong: the data lines they share. All wrong: R300 and the clock.

**Card [F].** Switch its supply on 50 ms after it goes in: TP300 rises to 3.2 to 3.4 V in about 1 ms. Use a card without anything of value on it. Good: identity, then
a file of 100 MB written and read back without an error. CARD_FAULT_N low, or TP300 collapsing: switch it off, look for a bridge at J12.

## Stage 4: audio

**Solder U403 first**, with hot air or the hot plate, pin 1 to the dot: U403 front left. Cover U1 and J12. Then the other parts numbered **400 to 499**,
C440 and C441 last.

- U401 and U402 are turned differently: U401 rear right, U402 rear left.
- C440 and C441: the dark side is **minus** and goes **away** from the printed +.
- D407: the band to the K. Turned round, the negative supply is lost.

**[M]** Power off: TP105 to ground about **20k** or lower through the chips, stop below 500 ohm. TP400 and TP401 to ground: not below 500 ohm. TP400 to TP401: not near zero.

**[M]** Power on, limit **500 mA**, nothing in the sockets' pads. The current rises by 10 to 60 mA (e).

| Point | Good | If not |
|---|---|---|
| TP105 +3V3A | 3.23 to 3.37 V | bridge at U400, U403 |
| TP400 AMP_POS | 0.02 to 0.1 V below TP101 | R470, U406; more than 0.2 V below: U406 draws too much |
| TP401 AMP_NEG | **-3.0 to -3.35 V** | U405, C471, D407 turned round |
| U406 pins 1 and 7 | within 0.02 V of ground | R481, R482, solder of U406 |
| R490 and R491 where they meet | half of TP105, about 1.65 V | R490, R491, C484 |
| R410, the end that is not ground | 0 V: outputs muted | bridge near Q400 |

U406 pin 7 is the microphone amplifier with a gain of 48. It picks up hum from your hand; that is normal.

## Stage 5: MIDI and panel link

**Solder:** all parts numbered **500 to 599**. U500: the round dent to the dot, U500 rear left.

**[M]** Power on, limit **500 mA**. All supplies as before. R501, the end that is not +3V3: 3.2 to 3.4 V. R510, the end that is not +3V3:
3.2 to 3.4 V. R521 and R522, the ends that are not ground: 0 V, so the panel is neither held in reset nor in boot mode.

**TP500, TP501, TP502, TP504 and TP505** have no value to check: the first three are spare pins of U1, the last two are the panel's debug
lines, which come from J1. Only make sure that none is near zero ohm to TP102 or TP107.

## Stage 6: sockets

**Solder last:** J3 to J11 and J1. They are tall and their plastic does not like hot air. Press each flat on the board. Put the board and
the rear plate of the case together loosely before you solder the sockets, so that they line up. Solder one pin of each, check, then the rest.

### Check 6a: resistances at the sockets, power off [M]

Use a plug with open ends, or a cable. Ground is TP107.

| Socket | Contact to ground | Good |
|---|---|---|
| J11, J10 line out | tip | 100k: the relays are open |
| | ring | 470 ohm |
| J5, J6 phones | tip, ring | 10k |
| J9, J8 line in | tip, plug in | 12.7k |
| | tip, no plug | near zero: the empty socket is silent |
| J7 mic or guitar | tip, plug in | open |
| J4 MIDI out | sleeve | near zero |
| | ring | about 10k; near zero is a bridge |
| J3 MIDI in | tip, ring, sleeve | **open**: this input must not touch ground |

### Check 6b: sockets with power [M]

Limit **500 mA**.

| Point | Good |
|---|---|
| J4, ring to sleeve | 3.2 to 3.4 V |
| J10, J11, tip and ring to ground | within 0.01 V of zero |
| J5, tip and ring to ground, through a plug in J5 | within 0.01 V of zero |
| J6, tip to ground, **nothing in J5** | about 0.3 V. That is normal: the empty J5 joins its plug detection to the tip |
| U404 pin 4 (plug detection) | 0 V with nothing in J5 and J6, 3.2 to 3.4 V with a plug in either |

**J4 is not proof against every wrong plug.** A **mono** plug shorts the ring: R511 then takes 107 mA and gets hot. That is allowed, but pull it
out. A cable that joins **tip and ring** makes U501 carry **65 to 82 mA** while data is sent; its maker allows 50 mA, so it can be damaged. Check a home-made cable
with the meter before you plug it in.

## Changing to USB power [M]

Only when all checks so far are good. Remove the two wires, or at least the bench supply. Repeat the resistance checks of TP100 and TP101.

1. SW1 at OFF. Connect a USB-C **charger** of 1.5 A or 3 A, not a computer. TP100: 4.75 to 5.2 V.
2. SW1 to ON. All supplies as in check 1b.
3. If it does not start: a source above **5.21 V** may be refused, and one that sags below 4.4 V too. That is protection, not damage. Try another charger and a short cable.
4. Turn the USB plug over. It must work both ways.

A computer sees nothing until there is firmware **[F]**. Then: it appears as a high-speed device, and stays connected for an hour of transfer. If it only
connects at the slower full speed, or comes and goes, suspect the solder of J2 and U107 and the impedance of the pair (`../hardware/main/fab/README.md`).

## Panel link

The panel board must have passed its own checks first, alone. **The ribbon has no key.** Turned round, it joins +5V to ground.

1. **[M]** Both boards without power. Ribbon in, pin 1 to pin 1: the printed dot, J1 rear right on this board. Measure from TP101 to pin 1 of the
   panel's J1: near zero. TP101 to TP107: not near zero. From TP101 to pin 16 of the panel's J1: not near zero. If one is wrong, take the ribbon out.
2. **[M]** Bench supply, 5.00 V, limit **500 mA**. The supply charges the panel's capacitors with 34 to 53 mA. It must stay out of its limit. The panel's own 3.3 V must be there.
   Only when the panel's firmware holds the LEDs and the backlight down may the limit go to **1.0 A**.
3. **[F]** The boards exchange messages in both directions for ten minutes without an error. PANEL_RUN = 1 resets the panel, and it comes back.
4. **[F]** The panel reads the charger's strength (CC1_SENSE, CC2_SENSE), and keeps the LEDs low on a weak one.
5. **[M]** Note the current with everything on. Expected 0.82 A typical, **1.31 A at most**; U100 cuts at 1.43 to 1.57 A. Feel U100 and U105 for heat again.

No data: UART_M2P is pin 5 of J1, UART_P2M goes from pin 6 through U503. Both rest at 3.3 V.

## Audio [F]

Needs firmware that starts the outputs in the order given in `../hardware/main/README.md`, "What the firmware must do". Connect a cheap
amplified speaker at low volume. **No headphones on your ears** until steps 1 to 3 are good.

| Step | Good | If not |
|---|---|---|
| 1. Switch on and off ten times, with SW1, and by pulling the USB plug; listen at J10, J11, J5 | **no pop**, at most a faint tick | the firmware's order; U401, U402; R410 |
| 2. Silence for a minute, relays closed | no hum, no whistle; tip to ground within 0.01 V at J10 and J11 | C440 and C441 for the phones |
| 3. A quiet 1 kHz tone, then louder | clean, left on J11, right on J10; 2.1 Vrms at full level | clocks and data at R400 to R406 |
| 4. Phones J5 and J6, volume from zero | both sides alike | C440, C441, U402 |
| 5. J9, J8 with a source of 1 Vrms, then 2 Vrms | recorded without distortion | C461, C466 |
| 6. Guitar in J7, INPUT_SELECT = 0 | clean, no loss of treble | U406, U407 |
| 7. Dynamic microphone in J7, INPUT_SELECT = 1 | clean, about 33 mVrms is full level. There is no phantom power | R482, R483 |

**Panel LEDs and the microphone.** The LEDs' return current shares the ground with the microphone input. We calculate up to
44 uV there, times 48, about **-64 dB** below full level, as a whistle at 1.2 or 2 kHz. So **the firmware should dim the LEDs while a microphone is recorded.** Measure it: a 150 ohm resistor or a silent
microphone in J7, record ten seconds each with all LEDs off, half and full, and compare the noise. Write the numbers down.

**MIDI.** Join J4 and J3 with a stereo cable you have checked. **Good:** every byte sent comes back, for ten minutes. If not: R501 falls to
near 0 V when data arrives? Then U500 works, and the fault lies behind it.

## Write down and keep

- Photos before each first power, both sides.
- Every resistance and voltage above, with the stage and the current at the supply.
- Current after each stage. The **(e)** figures here and in `power-budget.md` should be replaced by yours.
- The switch-off picture of check 1d.
- Everything that you had to repair. It may be a fault of the design: the next board should not have it.
