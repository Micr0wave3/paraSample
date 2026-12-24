# Main board power budget

Figures marked **(e)** are estimates, to be replaced when the memory, audio and io blocks
exist and by measurement on the first board. The others come from the datasheets listed in
`hardware/main/README.md`. Voltage limits are checked by `tools/tests/test_main_power.py`.

## Load on each rail

| Rail | Loads at maximum | Maximum | Typical | Regulator can give | Headroom |
|---|---|---|---|---|---|
| +0V9 | XU316 core 830 mA, USB 9 mA, PLL 5 mA | 844 mA | 225 mA | 2 A | 58% |
| +1V8 | USB 36 mA, XU316 bank B18, oscillator and JTAG 24 mA (e), codec 60 mA (e) | 120 mA | 60 mA (e) | 300 mA | 60% |
| +3V3 | +1V8 regulator 120 mA, card 200 mA (e), PSRAM 100 mA (e), flash 25 mA, XU316 IO 50 mA (e), MIDI and rest 50 mA (e) | 545 mA | 200 mA (e) | 2 A | 73% |
| +3V3A | Converters, codec, headphones 150 mA (e) | 150 mA | 80 mA (e) | 300 mA | 50% |

## +5V and the USB source

| Load on +5V | Maximum | Typical |
|---|---|---|
| +3V3 converter, 90% efficient (e) | 401 mA | 147 mA |
| +0V9 converter, 80% efficient (e) | 193 mA | 51 mA |
| +3V3A regulator | 150 mA | 80 mA |
| Supervisors and dividers | 5 mA | 5 mA |
| **Main board** | **749 mA** | **283 mA** |
| Panel: 3.2 inch screen with backlight | 100 mA | 100 mA |
| Panel: processor and logic (e) | 80 mA | 50 mA |
| Panel: 49 LEDs, firmware cap, idle current included | 400 mA | 400 mA |
| **Total** | **1.33 A** | **0.83 A** |

- **3 A or 1.5 A USB-C source:** everything fits. The input switch limits at 1.43 A at the
  lowest, 1.57 A typical, so the LED cap must not be raised.
- **Default source, 500 mA:** typical draw without LEDs is 283 + 50 + 100 = 433 mA. That leaves
  67 mA. On this source the panel must hold the LEDs, idle current included, to **40 mA**
  and dim the backlight to about half, which gives about 425 mA.
  - This holds for typical draw only. The worst case of the main board alone is 749 mA,
    so a 500 mA port cannot be guaranteed. Measure the real draw on the first board.
  - If it is above 500 mA, the next things to switch off are the card (CARD_POWER_EN) and
    the headphone output.
  - The input switch does not protect such a port. Its limit is far above 500 mA.
  - The panel tells the sources apart from CC1_SENSE and CC2_SENSE.

## Inrush

The switch ramps +5V at 4.86 x 1.04 uA / 47 nF = 107 V/s (typical), so 0 to 5 V takes 47 ms.

| Capacitance on +5V | Value |
|---|---|
| Panel board | 250 uF |
| Main board, power block | 30 uF |
| Allowance for the other main board blocks | 10 uF |

| | Slope | Charging current |
|---|---|---|
| Typical | 107 V/s | **31 mA** |
| Worst: switch at its limits, timing capacitor -10%, bulk +20% | 139 V/s | **49 mA** |

The main board's own rails start only after +5V has arrived. Before the switch there is
4.8 uF, within the 10 uF USB allows.

## Voltages

| Quantity | Lowest | Nominal | Highest | Requirement |
|---|---|---|---|---|
| +3V3 | 3.260 | 3.315 | 3.370 | 2.97 to 3.63, USB 3.0 to 3.6 |
| +1V8 | 1.764 | 1.800 | 1.836 | 1.62 to 1.98 |
| +0V9 | 0.8995 | 0.914 | 0.928 | 0.855 to 0.945 |
| +5V cut-off for too high a source | 5.51 | 5.68 | 5.85 | above 5.5 (USB), below 6.0 (NCP164) |
| +5V monitor trips, falling | 3.61 | 3.75 | 3.89 | above 3.47, what the +3V3 converter needs at 1 A |
| +5V monitor releases, rising | 3.66 | 3.82 | 4.01 | below 4.07, see below |
| Reset at +3V3 below | 3.024 | 3.060 | 3.096 | at least 2.97 |
| Reset at +1V8 below | 1.645 | 1.664 | 1.683 | at least 1.62 |
| Reset at +0V9 below | 0.856 | 0.866 | 0.876 | at least 0.855 |

### Weak USB supply

4.50 V at the source, less 0.25 V in the cable, is 4.25 V at the connector. The switch drops
1.33 A x 0.135 ohm = 0.18 V, which leaves **4.07 V on +5V**.

| Regulator | Needs at its input | Has | Spare |
|---|---|---|---|
| +3V3 converter, 1 A (0.12 ohm at full duty) | 3.49 V | 4.07 V | 0.58 V |
| +0V9 converter | 2.5 V | 4.07 V | 1.57 V |
| +1V8 LDO, from +3V3 | 2.09 V | 3.26 V | 1.17 V |
| +3V3A LDO, after its ferrite (0.06 V) | 3.54 V | 4.01 V | 0.47 V |

The switch turns off below 4.23 V at the connector at worst, 20 mV under this case, and
needs 4.40 V at worst to turn on. A cable that loses more than 0.25 V can therefore make the
sampler switch off under full load. It does so cleanly, through the reset path below.

## Heat

At maximum load, on a standard JEDEC board. Copper around the parts lowers these figures.

| Part | Loss | Rise |
|---|---|---|
| U100 input switch, 1.33 A, highest resistance | 0.24 W | 29 K |
| U102 +3V3 converter | 0.20 W | 27 K |
| U103 +0V9 converter | 0.19 W | 25 K |
| U104 +1V8 LDO | 0.18 W | 29 K |
| U105 +3V3A LDO, at 5.0 V | 0.26 W | 40 K |
| **Total** | **1.07 W** | |

- At 50 C inside the case the hottest part, U105, reaches 90 C; its limit is 125 C.
- Layout: give U105 and U100 ground copper, and keep them apart and away from the converters.
- The bleed resistor R118 takes 0.30 W at 5.5 V, for a moment at switch-off (rated 0.66 W).

## Order of events

**On.** The switch ramps +5V. 12 to 28 ms after +5V is good EN_3V3 rises and +3V3 starts.
Its power-good enables +1V8 and +3V3A; the power-good of +1V8 enables +0V9. RST_N rises 30 to
70 ms after all three rails are good.

**Off, unplugged, or +5V sagging.** At 3.75 V EN_3V3 falls. In the same instant:

1. RST_N goes low, through the supervisor's MR input, before any rail has moved.
2. +3V3 stops, and its power-good drops, which stops +1V8, +3V3A and (through D103) +0V9.
3. Each regulator empties its own output: +3V3 and +0V9 in about 2 ms, +1V8 in about 10 ms.

D102 lets +1V8 empty into +3V3, so +1V8 never stands above it. +0V9 leaves its valid range
within about 0.1 ms, before +1V8 has fallen to 1.62 V. The state the XU316 forbids (core
powered, 1.8 V missing, more than 1.98 V on the 3.3 V banks) does not occur.

**Fast off and on.** With SW1 off, Q100 and R118 empty +5V, in about 0.1 s from 5 V to
0.2 V. If power returns sooner there are two cases:

- +5V never fell below 3.75 V: nothing happened, the sampler keeps running.
- It did: the monitor holds every rail off for at least 12 ms after +5V is good again, in which
  they empty to under 0.1 V. The normal start then follows.

**One rail fails alone.** RST_N goes low at the limits above. If +3V3 fails, +1V8 and +0V9
stop too; if +1V8 fails, +0V9 stops.
