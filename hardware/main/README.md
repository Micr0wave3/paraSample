# Main board sources

| File | Content | Written by |
|---|---|---|
| `xu316_pins.csv` | XU316 pin table | hand, from the datasheet |
| `portmap.json` | signal on each XU316 port bit; direction seen from the XU316 | `gen_portmap.py` |
| `../lib/parasample_main.kicad_sym` | symbols that KiCad does not have | `gen_symbols.py` |
| `../lib/parasample_main.pretty/` | XU316 and AQW212S footprints, holes for screws and posts | `gen_footprint.py` |
| `main.kicad_sch`, `sym-lib-table`, `fp-lib-table` | schematic | `gen_schematic.py`, from `blocks/` |
| `routes.json` | tracks and vias that no script describes | `router.py` with `router.c` |
| `main.kicad_pcb`, `main.kicad_pro`, `main.kicad_dru` | board and its rules | `gen_board.py`, needs KiCad's Python |
| `mechanical.json` | hole, connector and part positions for the case | `tools/export_mech.py`, from the board |
| `fab_notes.json` | how each part that can be turned goes on the board, from the makers' drawings | hand |
| `fab/` | order files, parts list and assembly drawing; start with `fab/README.md` | `tools/export_fab.py`, except its README |

Edit the generators, not their output; `tools/tests/test_portmap.py`,
`test_main_power.py` and `test_main_io.py` fail if a file is stale. `docs/power-budget.md` explains the power values.

| Block | References | Content |
|---|---|---|
| `blocks/power.py` | 100-199, J2, SW1 | USB-C, power switch, rails, reset |
| `blocks/core.py` | 200-299, U1, U2 | XU316, crystal, flash, JTAG |
| `blocks/memory.py` | 300-399, J12 | PSRAM, microSD card and its supply switch |
| `blocks/audio.py` | 400-499, J5-J11 | main DAC, codec, headphones, inputs |
| `blocks/io.py` | 500-599, J1, J3, J4 | MIDI, panel link, spare signals |

## What the firmware must do

**Panel reset and boot are active high at the XU316.** PANEL_RUN = 1 holds the panel's processor
in reset; PANEL_BOOT = 1 pulls its boot select pin low. Each drives a transistor whose drain is on
J1. Both are 0 during the XU316's own reset, so the panel runs.

| To load the panel's boot ROM | PANEL_RUN | PANEL_BOOT |
|---|---|---|
| Hold in reset, select boot | 1 | 1 |
| Release reset | 0 | 1 |
| Normal | 0 | 0 |

**Audio outputs.** DAC_UNMUTE = 1 unmutes the main DAC and closes the relays of the line *and*
headphone outputs. It is 0 after reset. To start without a click:

1. Start MCLK (24.576 MHz), BCLK and LRCLK, with silence on both data lines.
2. Set CODEC_RESET_N to 1 and set up the codec (I2C address 0x18). It runs on its internal
   regulators: switch on the AVDD regulator, and off the weak AVDD to DVDD link.
   Do not feed 24.576 MHz to its PLL, which takes 20 MHz at most; divide MCLK instead.
3. Switch on the headphone drivers with a common mode of 1.65 V, muted. Wait 1.2 s: C440 and C441
   charge through R440 and R441.
4. Set DAC_UNMUTE to 1, wait 10 ms, then fade in.

At switch-off the hardware mutes by itself, as `docs/power-budget.md` describes.

**Card.** CARD_POWER_EN is 0 after reset, and the card has no supply. While it is 0, drive CARD_CLK,
CARD_CMD and CARD_D0 to CARD_D3 **low**, or they feed the card through its inputs. CARD_DETECT_N is 0 with
a card in. After a card goes in, wait 50 ms and then switch the supply on; it is up after about 1 ms.
To restart a card switch it off for at least 50 ms. When CARD_DETECT_N rises, switch off at once.
CARD_FAULT_N is 0 when the card has drawn too much current for about 7.5 ms, or U304 is too hot: switch
off, and tell the user. It is an input with its own pull-up (R313).

**Inputs.** INPUT_SELECT = 0 is guitar, 1 is microphone. Mute the codec's input for 0.5 s after a change.

| Input | Codec input | Codec full scale at the jack | Before the codec |
|---|---|---|---|
| Line in left J9, right J8 | IN1_L, IN1_R | 2.35 Vrms | 0.213 |
| Guitar | IN2_L | 1.56 Vrms, 1 Mohm | 0.32 |
| Microphone | IN2_L | 33 mVrms; more gain in the codec | 15.3 |

There is no phantom power. PHONES_DETECT is 1 with a plug in J5 or J6.

**PSRAM.** Pair A is U300 (D0, D1, D6, D7: port 4E) and U301 (D2 to D5: port 4F); pair B is U302 and
U303 in the same way. Bit n of the 4-bit port is SIOn of the chip.
Each data line reaches two chips, which load it with up to 16 pF plus the track; the datasheet's timing
is for 15 pF. Start at 25 MHz, and measure before going to 50 MHz.

**At 25 MHz use bursts of 64 bytes or more.** The voices need about 14 MB/s. A pair moves one byte per
clock, but each read first spends about 16 clocks on command, address, waiting and chip select:

| Bytes per read, 25 MHz, quad (QPI) mode | MB/s |
|---|---|
| 16 | 12.5, too slow |
| 32 | 16.7, no room for the firmware's own gaps |
| 64 | 20 |
| 128 | 22 |

The chip select may stay low for 8 us, 200 clocks at 25 MHz, so about 180 bytes is the longest read.

## Board

**State: every connection is laid**, and KiCad's design rule check finds nothing. No board has been
built and measured yet.

    KPY hardware/main/gen_board.py            # the board, from the scripts and routes.json
    KPY tools/export_mech.py board hardware/main/main.kicad_pcb hardware/main/mechanical.json
    python tools/build_case.py                # the case follows mechanical.json
    python -m unittest tools.tests.test_main_board
    python tools/export_fab.py hardware/main  # the order files, after every change

172 x 75 mm, 1.6 mm, all parts on the top. Smallest track and gap 0.12 mm, smallest via 0.45 mm with a
0.2 mm hole, no filled or buried vias.

| Layer | Thickness | Use |
|---|---|---|
| F.Cu | 35 um | parts, signals, ground pour |
| prepreg 7628 | 0.21 mm, er 4.4 | |
| In1.Cu | 15 um | ground, whole; no tracks |
| core | 1.065 mm, er 4.6 | |
| In2.Cu | 15 um | areas of +5V, +3V3, +1V8, +0V9, +3V3A, ground elsewhere; no tracks |
| prepreg 7628 | 0.21 mm, er 4.4 | |
| B.Cu | 35 um | signals, ground pour |

**Order this stack-up, or recalculate the USB pair.** `USB_DP` and `USB_DM` are 0.25 mm wide with a
0.15 mm gap. A field calculation in `test_main_board.py` gives 89 ohm for the layers above. A prepreg of
another thickness changes that.

**Fast signals on the back** run above the supply areas of In2 and never cross a border between two of them.
Their return current passes through the 100 nF capacitors.

**Ground vias** join the ground areas of all layers about every 4 mm, and stand beside the vias of fast
signals. Three vias of the PSRAM data (D5, D6, D7) have none within 2.5 mm, for lack of room; the nearest is 2.7 mm
away at most, which does no harm at 25 to 50 MHz.

**Tracks from the router.** `routes.json` holds most signals, and the ends of some supplies. The USB pair, the
regulators and the supply feeds are in `gen_board.py`.
A new run gives another valid result. `gen_board.py` alone rebuilds the committed board exactly.
How to run the router stands in `router.py`.

**Building it** is described in `docs/bring-up-main-board.md`, ordering it in `fab/README.md`.

**Soldering.** U1 and U403 have an exposed pad under the body that an iron cannot reach. It is U1's
main ground, so use hot air for these two, before the parts around them; a hot plate works only while SW1 is not on yet. 21 references had no room
on the board, mostly the capacitors around U1; `renders/assembly.png` shows every part except the names
of U401 and U402, which are printed on the board.

## Connectors

| Ref | Contact | Signal |
|---|---|---|
| J3 MIDI in, TRS type A | ring, tip | DIN pin 4 (source), DIN pin 5 (sink); the sleeve reaches ground only through C500 |
| J4 MIDI out, TRS type A (note 10) | ring, tip, sleeve | DIN pin 4 (33R to +3V3), DIN pin 5 (data, open drain), ground |
| J5, J6 phones | tip, ring, sleeve | left, right, ground; both jacks are in parallel |
| J7 mic or guitar, J8, J9 line in | tip | signal; ring and sleeve are ground |
| J10, J11 line out | tip, ring | signal, impedance balanced return |

J1 mates pin for pin with J1 of the panel board; the test reads the panel's own schematic.

## Sources

**TLV320AIC3204** symbol and package: Texas Instruments datasheet SLOS602E
(September 2008, revised September 2019),
<https://www.ti.com/lit/ds/symlink/tlv320aic3204.pdf>.

- Pin numbers, names and types: section 6, Pin Functions (pages 5-7).
- Package RHB0032E (drawing 4223442/B): VQFN-32, 5 x 5 mm, exposed pad 3.45 +/- 0.1 mm,
  to be connected to ground. It is pin 33 of the symbol.
- Footprint: KiCad's `Package_DFN_QFN:Texas_RHB0032E_VQFN-32-1EP_5x5mm_P0.5mm_EP3.45x3.45mm_ThermalVias`.

**XU316** symbol and footprint: `xu316_pins.csv` and `docs/xu316-hardware-notes.md`.

## Parts of the power and core blocks

Pins, limits and ratings were read from these datasheets. No part except the XU316 has a pad
hidden underneath. Stock was seen in December 2026 and changes daily.

| Ref | Part | Datasheet, revision | Height (mm) | Stock seen |
|---|---|---|---|---|
| U100 | TI TPS25921ADR, input switch | SLVSCE1C, Nov 2015 | 1.75 | DigiKey, over 4,000 |
| U101 | TI TPS3808G01DBVR, +5V monitor | SBVS050N, Aug 2026 | 1.45 | Mouser, over 11,000 |
| U102, U103 | TI TPS62A02APDDCR, converter | SLUSEG9E, June 2024 | 1.1 | Mouser, 2,997 |
| U104 | onsemi NCP164ASN180T1G, 1.8 V LDO | NCP164/D Rev 2, Feb 2025 | 1.1 | DigiKey |
| U105 | onsemi NCP164ASN330T1G, 3.3 V LDO | same | 1.1 | DigiKey |
| U106 | TI TPS386596L33DGKR, reset supervisor | SLVSA75A, Aug 2015 | 1.1 | Mouser, 4,400 |
| U107 | ST USBLC6-2SC6, USB data protection | DS4260 Rev 7, Dec 2021 | 1.45 | TME, 143,000 |
| D100 | Bourns SMAJ12A, VBUS clamp (note 1) | Bourns SMAJ series sheet | 2.29 | DigiKey, 22,013 |
| D101 | onsemi SM24T1G, CC clamp | SM05T1/D Rev 12, Sept 2026 | 1.11 | Farnell, 39,960 |
| D102 | onsemi MBR0520LT1G | MBR0520LT1/D Rev 7, Oct 2024 | 1.35 | Future, 210,000 |
| D103 | onsemi BAT54LT1G | Rev 18, Nov 2024 | 1.11 | Future, 1.8 million |
| Q100-Q102 | onsemi BSS138 | Rev 7, Apr 2024 | 1.11 | RS, 122,000 |
| L100, L101 | Vishay IHLP2020BZER1R0M01, 7 A, 20 mohm | 34253, 30 Sep 2026 | 2.0 | DigiKey, 22,921 |
| FB100, FB200 | Murata BLM18AG601SN1D, 600 ohm, 0.38 ohm DC | Murata BLM18A series sheet, 12 May 2011 (note 2) | 0.95 | DigiKey, 1.9 million |
| J2 | GCT USB4105-GF-A | drawing Rev B4, Dec 2023 | 3.31 | DigiKey, 17,729 |
| SW1 | E-Switch EG1224, terminal 2 is the common | P040042 Rev C, May 2024 | 8.75 (note 3) | DigiKey, 4,976 |
| Y200 | ECS-240-12-5PX-TR, 24 MHz, 12 pF, 30 ohm | CSM-7X series sheet, Rev 2017 | 4.3 | DigiKey, 6,006 |
| U2 | Winbond W25Q128JVSIQ | Rev M, 24 Dec 2024 | 2.16 | DigiKey, 27,461; 0 on some of its sites |
| J200 | Samtec FTSH-105-01-L-DV-K-P-TR | FTSH series, land pattern Rev H | 5.97 (note 4) | Farnell, 5,626 |

Notes:

1. **Do not substitute SMAJ13A for SMAJ12A.** It clamps at 21.5 V, above the 20 V absolute
   maximum of U100; SMAJ12A clamps at 19.9 V. The band is the cathode and goes to VBUS. The CA
   suffix is a different, bidirectional part.
2. An older issue, read from a copy on a university site: 600 ohm +/-25% at 100 MHz, 500 mA,
   0.38 ohm at most. The last letter of the order code is the packaging.
3. SW1 sits on the rear edge and is the only part here above 8 mm. From the drawing,
   tolerance 0.25 mm:

   | SW1 | mm |
   |---|---|
   | Body: wide x deep x high | 13.80 x 6.50 x 8.50 |
   | Lever: wide x high | 5.00 x 4.00 |
   | Lever axis above the board | 5.50 |
   | Lever tip in front of the body | 9.00 |
   | Lever travel | 4.00 |
   | Pins below the body; below a 1.6 mm board | 3.50; 1.9 |

   Lever toward terminal 1 (left when looking at the lever) is **OFF**, toward terminal 3 is **ON**.
   Check ON and OFF of a real switch with a meter before engraving the case.
4. Samtec's FTSH series sheet: body 2.92 mm plus posts 3.05 mm. The pick-and-place cap (-P)
   stands slightly higher; remove it after soldering.

## Parts of the memory, audio and io blocks

Stock is from distributor pages found by web search in December 2026. Those pages differ
between countries and age quickly, so check every line before ordering.

| Ref | Part | Datasheet, revision | Height (mm) | Stock seen |
|---|---|---|---|---|
| U300-U303 | AP Memory APS6404L-3SQR-SN | Rev 2.3, Apr 2020 (note 5) | 1.75 | LCSC, 980 |
| U304 | TI TPS2553DBVR, card supply switch | SLVS841G, Oct 2026 | 1.45 | LCSC, 25,140; DigiKey 0 |
| U305, U306 | ST USBLC6-4SC6 | DocID11068 Rev 7, Nov 2015 | 1.45 | DigiKey, 298,000 |
| J12 | Hirose DM3AT-SF-PEJM5, microSD | DM3 catalog, Dec 2024 | 1.68 | DigiKey, 79,490 |
| U400 | TI PCM5102APWR, main DAC (note 6) | SLAS859C, May 2015 | 1.2 | DigiKey, 372 |
| U401, U402 | Panasonic AQW212S, two relays | ASCTB141E, Dec 2019 | 2.2 | Mouser, 411 |
| U403 | TI TLV320AIC3204IRHBR | SLOS602E, Sept 2019 | 1.0 | DigiKey, 4,878; 0 on its UK site |
| U404, U503 | TI SN74LVC1G17DBVR | SCES351Y, Oct 2025 | 1.45 | DigiKey 0, 3,000 due Jan 2027 (note 7) |
| U501 | TI SN74LVC1G07DBVR, open drain | SCES296AG, Oct 2025 | 1.45 | DigiKey, 74,275; 0 on some of its sites |
| U405 | TI TPS60403DBVR, -3.3 V | SLVS324C, Oct 2020 | 1.45 | DigiKey, 24,166 |
| U406 | TI OPA1678IDR | SBOS855E, Dec 2022 | 1.75 | DigiKey, 34,722; 0 on another page |
| U407 | TI TS5A3159DBVR | SCDS174D, Nov 2015 | 1.45 | DigiKey UK, 11,287; 0 in the US |
| U500 | onsemi H11L1SR2M, optocoupler | H11L3M/D Rev 4, Sept 2024 | 4.8 | DigiKey, 35,428 |
| U502 | ST USBLC6-2SC6 | as U107 | 1.45 | TME, 143,000 |
| D400-D402, D404-D406, D500 | TI TPD2E007DCKR, +/-13 V clamp | SLVS796I, Mar 2016 | 1.1 | DigiKey, 51,778 |
| D403 | onsemi BAT54CLT1G | BAT54CLT1/D Rev 13, Oct 2024 | 1.11 | DigiKey, 915,417 |
| D407 | onsemi MBR0520LT1G | as D102 | 1.35 | Future, 210,000 |
| D501 | Diodes 1N4148W-7-F | DS30086 Rev 32, Oct 2026 | 1.35 | DigiKey 0 (note 7) |
| Q400, Q500, Q501 | onsemi BSS138 | as Q100 | 1.11 | RS, 122,000 |
| C440, C441 | Panasonic EEE-FK0J221P, 220 uF 6.3 V | FK series sheet (note 8) | 6.1 | DigiKey, 705 |
| J1 | Würth 61301621021, 2 x 8, right angle | Rev 002.000, Nov 2025 | 5.3 | Bürklin, 4,240 |
| J3-J5 | Same Sky SJ1-3535NG, 3.5 mm TRS (note 9) | SJ1-353XNG, 10 Mar 2025 | 12.7 | DigiKey, 21,063 |
| J6-J11 | Neutrik NRJ6HF, 6.35 mm TRS | ST-NRJ6HF, Feb 2021 | 12.9 | Master Electronics, 5,068 |

Notes, continued:

5. Rev 2.7 (January 2024) exists and was not read. A chip select may stay low for 8 us at most,
   which limits the length of one burst.
6. TI lists the PCM5102A as active; DigiKey marks this order code as not for new designs.
   Buy enough for the planned boards.
7. Common parts from several makers. Same pins and package: any SN74LVC1G17 in SOT-23-5 with
   inputs that stand 5.5 V without supply, and any 1N4148W in SOD-123.
8. Panasonic's sheet writes the order code without the hyphen: EEEFK0J221P. 0.36 ohm, 240 mA.
9. From the drawing, in mm. The case design assumed a body 5 high with the axis 2.5 up:

   | SJ1-3535NG | mm |
   |---|---|
   | Body: wide x deep x high | 8.20 x 14.00 x **12.50** (tolerance 0.2) |
   | Axis above the board | **7.00** |
   | Axis from the sides, seen from the front | 3.30 left, 4.90 right |
   | Nose: length, diameter | 4.00, 6.00 |
   | Pins below the body; below a 1.6 mm board, longest | 3.40; 2.1 |

   With the body 0.8 mm behind the board edge the nose reaches the 3.2 mm the case expects.
10. With a wrong plug in J4: a mono plug shorts the ring to ground, and R511 then takes 0.36 W for as
    long as it stays in. It is rated 0.66 W; CA-033 asks for 0.5 W. U501 (50 mA at most) carries 46 mA
    with 16 ohm headphones and nothing with the tip at ground. A cable that shorts **tip to ring**
    makes it carry about 80 mA while data is sent. The resistor values of CA-033 do not prevent that.

Heights are the highest in the maker's drawing, tolerance included. **The rear jacks need more than
12.7 mm.** That is the nominal height of the NRJ6HF; its drawing allows ISO 2768-m, 0.2 mm, so it can be
12.9 mm. The case must give at least **13.2 mm** above the board at J6 to J11, which leaves 0.3 mm for a
jack that does not sit flat. J3 to J5 reach 12.7 mm. Elsewhere 8 mm is enough; C440 and C441 are the tallest.
Below the board the longest pins are 2.1 mm, of 2.5 allowed.

**Flash.** The boot ROM needs quad mode on from the factory. In Winbond's order code the
letters "IQ" mean the quad enable bit is fixed at 1; "IM" is not suitable. Read command 0xEB takes
2 mode and 4 dummy clocks, the 6 the boot ROM sends. XMOS lists W25Q128JV as supported by
XTC Tools 15.2. That page was seen only as a search result, because xmos.com was down: check
it before ordering.

**Passives.** Order codes are in the schematic (field MPN) and in `blocks/parts.py`. Two 0.1%
values are scarce at Yageo. 1.8k: RT0603BRD071K8L was out of stock at DigiKey, so R150 is Susumu
RG1608P-182-B-T5 (64,427 in stock). 3.4k: RT0603BRD073K4L, about 1,500 in stock at DigiKey.
R152, the load on +0V9, is Yageo RC0805FR-0710RL: 10 ohm, 1 %, 0805, 1/8 W (695,063 at DigiKey).
