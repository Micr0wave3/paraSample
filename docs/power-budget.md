# Main board power budget

Figures marked **(e)** are estimates, to be replaced by measurement on the first board. The
others come from the datasheets listed in
`hardware/main/README.md`. Voltage limits are checked by `tools/tests/test_main_power.py`.

## Load on each rail

| Rail | Loads at maximum | Maximum | Typical | Regulator can give | Headroom |
|---|---|---|---|---|---|
| +0V9 | XU316 core 830 mA, USB 9 mA, PLL 5 mA, R152 94 mA | 938 mA | 317 mA | 2 A | 53% |
| +1V8 | USB 36 mA, XU316 bank B18, oscillator and JTAG 24 mA (e) | 60 mA | 35 mA (e) | 300 mA | 80% |
| +3V3 | +1V8 regulator 60 mA, card 200 mA (e), its pull-ups 5 mA, PSRAM 30 mA, flash 25 mA, XU316 IO 50 mA (e), audio and MIDI 70 mA | 440 mA | 200 mA (e) | 2 A | 78% |
| +3V3A | Main DAC 32 mA, codec with headphones 170 mA | 202 mA | 60 mA (e) | 300 mA | 33% |

- **R152:** 10 ohm from +0V9 to ground, always on. It is there for the switch-off, see "Order of events". It takes
  92 mA at 0.918 V, 94 mA at most, and turns that into 84 to 88 mW of heat; it is rated 125 mW.
- **Codec:** the datasheet asks for a source of 150 mA for all analog blocks and about 20 mA for
  the digital core. Its own regulators make both from +3V3A, so it takes nothing from +1V8.
- **PSRAM:** only one pair is selected at a time: 2 x 7 mA, 2 x 0.25 mA standby, and about 16 mA
  to charge the eight data lines at 50 MHz.
- **Audio and MIDI on +3V3:** main DAC 16 mA, relay LEDs 27 mA, MIDI 16 mA, negative supply of the
  amplifier 6 mA, codec IO and pull-ups 5 mA.
- **Card:** 200 mA is what the SD specification allows at 50 MHz. U304 limits a faulty card to
  475 to 565 mA, which the +3V3 converter can also give.
- **Wrong plug in MIDI out:** a mono plug shorts R511 to ground and draws 107 mA more from +3V3, about
  80 mA from +5V. At full load that is 1.41 A, only 20 mA below the input switch's lowest limit.

## +5V and the USB source

| Load on +5V | Maximum | Typical |
|---|---|---|
| +3V3 converter, 90% efficient (e) | 324 mA | 147 mA |
| +0V9 converter, 80% efficient (e), 21 mA of it for R152 | 215 mA | 73 mA |
| +3V3A regulator | 202 mA | 60 mA |
| Instrument amplifier, U406 | 5 mA | 4 mA |
| Supervisors and dividers | 5 mA | 5 mA |
| **Main board** | **751 mA** | **289 mA** |
| Panel: 3.2 inch screen with backlight | 100 mA | 100 mA |
| Panel: processor and logic (e) | 80 mA | 50 mA |
| Panel: 49 LEDs, firmware cap, idle current included | 400 mA | 400 mA |
| **Total** | **1.33 A** | **0.84 A** |

- **3 A or 1.5 A USB-C source:** everything fits. The input switch limits at 1.43 A at the
  lowest, 1.57 A typical, so the LED cap must not be raised.
- **Default source, 500 mA:** typical draw without LEDs is 289 + 50 + 100 = 439 mA. That leaves
  61 mA. On this source the panel must hold the LEDs, idle current included, to **40 mA**
  and dim the backlight to about half, which gives about 430 mA. The 40 mA hold with R152 too.
  - This holds for typical draw only. The worst case of the main board alone is 751 mA,
    so a 500 mA port cannot be guaranteed. Measure the real draw on the first board.
  - If it is above 500 mA, the next things to switch off are the card (CARD_POWER_EN) and
    the headphone output.
  - The input switch does not protect such a port. Its limit is far above 500 mA.
  - The panel tells the sources apart from CC1_SENSE and CC2_SENSE.
- **Firmware requirement, panel:** start with the LEDs off and the backlight off or dimmed.
  Raise them only after reading CC1_SENSE and CC2_SENSE, and only as far as that source allows.

## Inrush

The switch ramps +5V at 4.86 x 1.04 uA / 47 nF = 107 V/s (typical), so 0 to 5 V takes 47 ms.

| Capacitance on +5V | Value |
|---|---|
| Panel board: 230 uF directly, 45 uF behind its LED diode | 275 uF |
| Main board, power block | 30 uF |
| Main board, instrument amplifier | 10 uF |

| | Slope | Charging current |
|---|---|---|
| Typical | 107 V/s | **34 mA** |
| Worst: switch at its limits, timing capacitor -10%, bulk +20% | 139 V/s | **53 mA** |

The limit is 100 mA, one USB unit load. The main board's own rails start only after +5V has
arrived. Before the switch there is 4.8 uF, within the 10 uF USB allows.

## Voltages

| Quantity | Lowest | Nominal | Highest | Requirement |
|---|---|---|---|---|
| +3V3 | 3.260 | 3.315 | 3.370 | 2.97 to 3.63, USB 3.0 to 3.6 |
| +1V8 | 1.764 | 1.800 | 1.836 | 1.62 to 1.98 |
| +0V9 | 0.903 | 0.918 | 0.932 | 0.855 to 0.945 |
| +5V cut-off for too high a source, rising | 5.212 | 5.384 | 5.557 | at least 5.20, at most 5.60, see below |
| +5V returns after a cut-off, falling | 5.018 | 5.19 | 5.32 | |
| +5V monitor trips, falling | 3.61 | 3.75 | 3.89 | above 3.47, what the +3V3 converter needs at 1 A |
| +5V monitor releases, rising | 3.66 | 3.82 | 4.01 | below 4.07, see below |
| Reset at +3V3 below | 3.024 | 3.060 | 3.096 | at least 2.97 |
| Reset at +1V8 below | 1.645 | 1.664 | 1.683 | at least 1.62 |
| Reset at +0V9 below | 0.856 | 0.866 | 0.876 | at least 0.855 |
| +0V9 high enough to release reset | | | 0.897 | below 0.903, the lowest +0V9 |

The two cut-off rows include 100 nA into the OVP pin through R111, which moves them by 10 mV.

**+0V9 reset margin.** Only 6 mV separate the lowest +0V9 from the highest release level.
Layout: connect R150 (feedback) and R164 (supervisor) to the same point, at the +0V9 output
capacitors. A drop in the copper between two separate points would use up the margin.

### Source voltage too high

The panel's LEDs set the cut-off. Their absolute maximum is 5.3 V (WS2812B-2020) or 5.5 V
(SK6812MINI), and the panel board feeds them through a Schottky diode of about 0.3 V. At the
highest cut-off, 5.56 V, they get about 5.26 V.

- A source above **5.21 V** may be refused: the sampler then does not start, or switches off.
  USB-C allows up to 5.5 V, so this can happen with a correct charger. It harms nothing; use
  another charger. After a cut-off the source must fall to 5.02 V at worst before +5V returns.
- The switch cuts off at 5.212 / 5.384 / 5.557 V rising (lowest / typical / highest part), but comes
  back only below 5.018 / 5.191 / 5.325 V. Plugging in a live cable can ring above the cut-off for a
  moment (calculated 6.5 to 7.6 V at 5.10 V, cable 0.5 to 1 uH assumed, not measured). A source
  between the two limits then stays refused: from about 5.02 V with the worst part, 5.19 V with a
  typical one. Nothing is damaged. The board stays dead on one charger and works on another. Put the
  cable into the board first, then the charger into the wall, or use another source, and measure VBUS.
  R112 can be changed on the same pads, only after recalculating: it raises the voltage the LEDs see.
- The diode must drop at least 0.26 V to keep a 5.3 V LED within its limit at 5.56 V. A
  Schottky diode drops less at small currents, so check this with the LEDs idle.
- At the weakest supply below, 4.07 V on +5V, the LEDs get about **3.7 V**.

### Weak USB supply

4.50 V at the source, less 0.25 V in the cable, is 4.25 V at the connector. The switch drops
1.33 A x 0.135 ohm = 0.18 V, which leaves **4.07 V on +5V**.

| Regulator | Needs at its input | Has | Spare |
|---|---|---|---|
| +3V3 converter, 1 A (0.12 ohm at full duty) | 3.49 V | 4.07 V | 0.58 V |
| +0V9 converter | 2.5 V | 4.07 V | 1.57 V |
| +1V8 LDO, from +3V3 | 2.09 V | 3.26 V | 1.17 V |
| +3V3A LDO, after its ferrite (0.08 V) | 3.54 V | 3.99 V | 0.45 V |

**The input switch has its own undervoltage cut-off**, fixed inside U100. At the connector:

| | Lowest | Typical | Highest |
|---|---|---|---|
| Turns on, rising | 4.10 | 4.26 | 4.40 |
| Turns off, falling | 3.82 | 4.04 | 4.23 |

At worst it turns off 20 mV below the 4.25 V of this case. A cable that loses more than
0.25 V can therefore make the sampler switch off under full load, cleanly, through the reset
path below.

**A weak source causes repeated restarts.** When the switch turns off, the load disappears
and the source recovers. Above 4.10 to 4.40 V the switch turns on again, ramps +5V in about
47 ms, the load returns and the voltage sags again. This repeats until the load is reduced
or the source is changed. The firmware requirement above (LEDs and backlight down until CC is
read) keeps the load small during a start, so the cycle can end by itself.

## Heat

At maximum load, on a standard JEDEC board. Copper around the parts lowers these figures.

| Part | Loss | Rise |
|---|---|---|
| U100 input switch, 1.33 A, highest resistance | 0.24 W | 29 K |
| U102 +3V3 converter | 0.16 W | 22 K |
| U103 +0V9 converter | 0.22 W | 28 K |
| U104 +1V8 LDO | 0.09 W | 15 K |
| U105 +3V3A LDO, at 5.0 V | 0.34 W | 53 K |
| R152, load on +0V9 | 0.09 W | not calculated |
| **Total** | **1.14 W** | |

- At 50 C inside the case the hottest part, U105, reaches 103 C; its limit is 125 C.
  That is with the headphones at full power.
- Layout: give U105 and U100 ground copper, and keep them apart and away from the converters.
- The bleed resistor R118 takes 0.30 W at 5.5 V, for a moment at switch-off (rated 0.66 W).

## Order of events

**On.** The switch ramps +5V. 12 to 28 ms after +5V is good EN_3V3 rises and +3V3 starts.
Its power-good enables +1V8 and +3V3A; the power-good of +1V8 enables +0V9. RST_N rises 30 to
70 ms after all three rails are good.

**Off, unplugged, or +5V sagging.** At 3.75 V EN_3V3 falls. In the same instant:

1. RST_N goes low, through the supervisor's MR input, before any rail has moved. The XU316 lets
   go of DAC_UNMUTE, and the relays in the audio outputs open within 0.2 ms.
2. +3V3 stops, and its power-good drops, which stops +1V8, +3V3A and (through D103) +0V9.
3. Each regulator empties its own output: +3V3 in about 2 ms, +0V9, with the help of R152, in about 0.3 ms,
   +1V8 in about 18 ms to 0.1 V by its own discharge alone (260 ohm typical, 23.4 uF).

D102 lets +1V8 empty into +3V3, so +1V8 stands at most a diode drop above it.

**+5V and +3V3A outlast +3V3.** +3V3A takes about 10 ms to empty, +5V about 0.1 s, and +5V also comes
12 to 28 ms before +3V3. Two parts would suffer from that:

- U406 runs from +5V while its negative supply, U405, has no input. Its 5 mA would lift U405's output
  above the +0.3 V it stands. D407 holds it: at most 0.30 V at 100 mA and 25 C, less at 5 mA.
- The codec's digital inputs stand 0.3 V above IOVDD (+3V3). LDO_SELECT is therefore on +3V3, not +3V3A.
  The I2C pull-ups are on +3V3 too, and every other digital input comes from the XU316 or is at ground.

**The state the XU316 forbids** is: core still valid (+0V9 above 0.855 V), +1V8 below 1.62 V,
and more than 1.98 V on the 3.3 V banks. +3V3 needs some 0.3 ms or more to fall to 1.98 V, so
+0V9 must become invalid before +1V8 does. Calculated from the moment the regulators stop:

| Case | +0V9 falls to 0.855 V | +1V8 falls to 1.62 V | Forbidden state lasts |
|---|---|---|---|
| Typical: 35 mA on +1V8 | 17 us | 101 us | never, 84 us to spare |
| Worst: +0V9 at 0.932 V and +20% capacitance; +1V8 at 1.764 V, -20%, 60 mA | 26 us | 41 us | never, 15 us to spare |
| Worst, and U103 discharges at half its typical current | 33 us | 41 us | never, 7 us to spare |

- **R152 does this.** Without it the three +0V9 times would be 38, 55 and 111 us, and the forbidden state could last
  up to 70 us. **Do not leave it out**, and do not fit U1 before R152 has been measured (`bring-up-main-board.md`, check 1a).
- The +0V9 times count R152 (+1%) and U103's discharge, 76 mA typical. Its datasheet gives no minimum. If U103 did
  not discharge at all, R152 alone would need 48 us in the worst case, 7 us too long.
  Any current the core still draws shortens all of them.
- C242 is 22 uF for the same reason: with 10 uF +1V8 would fall in less than half the time.
- RST_N is low throughout. These times are calculated, not measured; an oscilloscope can show them
  (`bring-up-main-board.md`, check 1d).

**What R152 does to the rest.** U103 (TPS62A02A) switches at a fixed rate at every load, so it needs no minimum load
and does not mind this one. It starts by its own ramp of about 1 ms; the capacitors take about 42 mA in that time and R152
up to 92 mA, far below its limit of 2.7 A. So the order and the times at switch-on stay as above. U106 and U103 both measure
at C131, where 92 mA drop nothing that matters: the reset levels and their 6 mV of margin do not change.

**Fast off and on.** With SW1 off, Q100 and R118 empty +5V, in about 0.1 s from 5 V to
0.2 V. If power returns sooner there are two cases:

- +5V never fell below 3.75 V: nothing happened, the sampler keeps running.
- It did: the monitor holds every rail off for at least 12 ms after +5V is good again, in which
  +3V3 and +0V9 empty to under 0.1 V. +1V8 falls to about 0.25 V, 0.35 V with capacitance 20%
  high, by its own discharge; D102 helps while +3V3 is lower. The normal start then
  follows, and the core stays off until +1V8 is good again.

**One rail fails alone.** RST_N goes low at the limits above. If +3V3 fails, +1V8 and +0V9
stop too; if +1V8 fails, +0V9 stops.
