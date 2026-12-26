# paraSample: design

Status: revised after independent review; awaiting owner approval, 2026-12-24.

## 1. Intent

A standalone hardware sampler in the spirit of the Roland SP-404 MK2, designed from
scratch: PCBs, case and firmware. It is a single working unit for the owner's own music.

**Success:** you can sit down with it and no computer, sample something, chop it, play it
with velocity, sequence it, resample it through effects, and trust it not to glitch or
lose work.

### What the owner decided

| Decision | Choice |
|---|---|
| Audience | One unit, for the owner |
| Audio processor | XMOS XU316, 128-pin TQFP (`XU316-1024-TQ128-C24`) |
| Sample memory | Streamed from microSD, with a small PSRAM |
| Feature target | Full SP-404 MK2 feature match |
| Power and case | USB-C power, 3D-printed case |
| Structure | Two boards: XU316 main board, RP2350 panel board |

Everything else here is a design call made for the owner, open to correction.

### Goals

- Feature match as itemised in section 3.
- Pad hit to sound in under 6 ms.
- Cheap to prototype, hand-reworkable, and debuggable at every stage.

### Non-goals

- Battery power, manufacturing at volume, certification.
- Serato, Koala, Melodics, the Roland desktop app and SP-404 project file compatibility.
- USB mass storage: files move by taking out the card. The XMOS USB audio library does
  not mention a mass storage class, so this would be a separate project.

### Anti-goals

- Copying Roland's name, logos, artwork, panel graphics, effect trademarks, presets or
  firmware. Functions are matched; names, look and code are original.
- Audio dropouts caused by the panel, the display or saving.
- Claiming hardware works before it has been built and measured.

## 2. Approaches considered

| Approach | Trade-off |
|---|---|
| A. XU316 does everything | One firmware, but pads, knobs, LEDs and screen compete with audio for threads and pins. Most likely to force feature cuts. |
| **B. XU316 + RP2350 panel chip (chosen)** | Audio timing is isolated and each board can be respun alone. Costs a second firmware and a link protocol. |
| C. XMOS audio dev board first | Lowest risk, but bulkier, with no finished unit until a second round. |

The owner picked B.

## 3. Features

The reference is Roland's published MK2 specification. Its reference manual could not be
fetched, so the effects list in 3.4 is our own, matched on count and type.

### 3.1 Sampling and playback

- 48 kHz, 16-bit storage; 32-bit internal mixing.
- 32 voices. The voice budget is counted in stream units: one stereo voice at original
  pitch is 1 unit, mono is 0.5, and an octave up doubles it. The total is 32 units.
  Above that, the oldest voice fades out over 5 ms.
- Up to 16 minutes per sample. Import WAV, AIFF and MP3 (converted to WAV at import).
- 16 velocity pads plus a sub pad. 10 banks of 16 per project, 16 projects per card.
- Per sample: start, end, loop point, gate, loop, reverse, ping-pong, level, pan, pitch,
  speed, envelope, BPM, mute group, bus.
- Time-stretch and pitch-shift independent of each other, on up to 8 voices at once.
- Sampling from line, mic/guitar or USB; resampling with effects; skip-back of the last
  40 seconds of the main output.
- Manual, equal-division and transient-detected chop. Normalise, truncate, fade.
- At most 64 slices per sample (our choice: the reference states no limit).
- Auto BPM detection.

### 3.2 Sequencer

- 480 PPQN; patterns of 1 to 64 bars; 160 patterns per project.
- Real-time loop recording and step recording. Quantise, shuffle, roll.
- Motion recording of effect parameters, pitch and velocity.
- Pattern chain, pad link (up to 4 samples per press), per-bank BPM.
- MIDI clock in and out, over TRS and USB.
- Export of a pattern as one WAV per pad.

### 3.3 Performance modes

- DJ mode: two decks, 8 cue points per sample, crossfade curves, tempo sync, and headphone
  cue. The line and headphone outputs have separate converters to allow this.
- Looper: record, loop and overdub through effects.
- Sound generator: simple mono synth (sine, triangle, saw, square, noise) rendered to a pad.

### 3.4 Effects

Two pad buses and two master slots run in series, plus one input slot: five effects at
once. The heaviest effects (marked *) are limited to two at once.

| Group | Effects | Count |
|---|---|---|
| Filter and tone | Filter + drive, morphing filter, isolator, 3-band EQ, wah | 5 |
| Drive and lo-fi | Overdrive, distortion, saturator, bit crusher, lo-fi, vinyl A, vinyl B, cassette | 8 |
| Dynamics | Compressor, sidechain ducker, transient shaper | 3 |
| Modulation | Chorus, vintage chorus, flanger, phaser, tremolo/pan, slicer, ring modulator | 7 |
| Delay | Sync delay, tape echo, time-control delay, pattern delay, reverse delay, cloud delay* | 6 |
| Reverb | Room, plate, shimmer* | 3 |
| Pitch and resonance | Resonator, chord resonator, chromatic pitch shifter* | 3 |
| Performance | Loop roll, scatter, tape stop, downer, back spin, gate stutter | 6 |
| **Bus effects** | | **41** |
| **Input effects** | Vocoder*, auto pitch*, harmony*, guitar amp, anti-feedback, noise gate, de-esser, input compressor, input EQ, plus input versions of overdrive, chorus, flanger, phaser, tremolo, sync delay, room reverb and pitch shifter* | **17** |

### 3.5 USB

Class-compliant USB Audio 2.0, stereo in and out at 48 kHz, plus USB MIDI.

## 4. System

```
             microSD   PSRAM 4x8 MB   QSPI flash
                 \         |          /
 Line in L/R ->+------------------------+-> PCM5102A -> Line out L/R
 Mic/guitar  ->| codec ->    XU316      |-> TLV320AIC3204 -> Phones (cue mix)
 MIDI in/out <>| tile 0: USB, control,  |<> USB-C (audio, MIDI, power)
               |   sequencer, panel     |
               | tile 1: I2S, voices,   |
               |   effects, card, PSRAM |
               +-----------+------------+
          MAIN BOARD       | UART 2 Mbaud, 5 V, reset, SWD, USB CC sense
          -----------------+------------------------------
          PANEL BOARD      |
               +-----------+------------+
               |        RP2350B         |-> 3.2" 320x240 IPS (SPI)
               | pads, knobs, buttons,  |-> 49 addressable RGB LEDs
               | encoder, drawing       |
               +------------------------+
```

The XU316 owns all state: project, sequencer, parameters. The RP2350 reports events and
draws what it is told. It never sits in the audio path.

## 5. Main board

4 layers, about 172 x 75 mm, along the rear of the case.

| Block | Part | Notes |
|---|---|---|
| Processor | XU316-1024-TQ128-C24 | 24 MHz crystal, 600 MHz core, 16 threads, 2 x 512 KB |
| Boot flash | 16 MB QSPI NOR | Ports as on XMOS's reference board: 1B, 1C, 4B on tile 0 |
| PSRAM | 4 x APS6404L (8 MB, QSPI) | Two side-by-side pairs on 8-bit port 8C, one chip select per pair |
| Card | Push-push microSD | 4-bit, 3.3 V, up to 50 MHz, card detect |
| Main DAC | PCM5102A | 2.1 Vrms, impedance-balanced line out |
| Codec | TLV320AIC3204 | Line and mic/guitar ADC, headphone amplifier for cue |
| Input buffer | OPA1678 | High-impedance guitar path and mic gain, switched |
| MIDI | H11L1 optocoupler in, buffered out | 3.5 mm TRS, type A |
| USB-C | High-speed data + 5 V sink | ESD protection; 5.1k CC resistors |
| Power | 5 V input protection and power switch; bucks for 3.3 V and core; low-noise LDOs for 1.8 V and analogue | |
| Debug | XMOS xSYS2-compatible JTAG header | Test points on every rail, clock and bus |

Audio master clock is 24.576 MHz from the XU316's application PLL, so no separate audio
oscillator is needed. USB runs asynchronously from that clock.

**Rear jacks:** line in L and R, line out L and R, mic/guitar, phones (all 6.35 mm);
phones (3.5 mm); MIDI in and out (3.5 mm); USB-C; power switch. These need about 160 mm, so the
microSD slot is on the left side instead. One 6.35 mm jack
serves both mic and guitar, selected in the menu, where the MK2 has two. The mic input is
for dynamic mics; there is no phantom power.

**Power budget:** the unit requires a USB-C source offering 5 V at 1.5 A or more, as the MK2
does. Estimated typical draw is 0.7 A. All 49 LEDs at full white could draw well over 1.5 A,
so firmware caps total LED current at 0.4 A. The panel chip reads the USB-C CC pins; on a
weaker source it turns the LEDs to minimum and shows a warning.

### Port and thread allocation

XMOS's USB library reserves X0D02-09, X0D12-21, X0D23-25 and X0D34 on tile 0, and allows at
most seven running threads there at 600 MHz. So the card and PSRAM move to tile 1.

| Tile | 1-bit ports | 4-bit ports | Threads |
|---|---|---|---|
| 0 | Flash 2, panel UART 2, MIDI 2, codec I2C 2, master clock 1: all 9 free 3.3 V pins | 4E/4F: resets, card detect, input select | USB about 4, control and files 1, sequencer 1, panel and MIDI 1: 7 |
| 1 | I2S 6, card 2, PSRAM 3: 11 of 14 at 3.3 V | Card data on 4C, PSRAM data on 8C, control outputs on 4D | I2S and mixer 1, card 1, PSRAM 1, voices 3, effects 2: 8 |

Checked against the TQ128 datasheet; the exact map is in the main board plan. The flash data pins are among
those USB reserves, so flash is only used at boot and for firmware updates, which run from the
card with USB stopped. Settings live on the card.

## 6. Panel board

4 layers (signal, ground, supplies, signal), about 172 x 200 mm, directly under the case top.

| Block | Implementation |
|---|---|
| Processor | RP2350B (80-pin, 48 GPIO) with 4 MB flash, SWD header, USB boot pads |
| Pads | Interdigitated gold-plated electrodes under a piezoresistive sheet (Velostat) and a flexible translucent pad with an LED at its centre. 16 read through a 74HC4067 multiplexer, sub pad read directly. |
| Knobs | 3 effect knobs and 1 volume knob, all analogue |
| Encoder | 1, with push |
| Buttons | 32 tactile switches in a 4 x 8 matrix with diodes, each with an RGB LED |
| LEDs | 17 pad + 32 button addressable RGB on one 5 V chain through a level shifter |
| Display | 3.2" 320 x 240 colour IPS SPI module (ILI9341V, LCD wiki MSP3222 without touch), lit area 64.8 x 48.6 mm, 5 V, about 95 mA, backlight dimmed by the panel chip |

The eight analogue inputs are fully used: pad multiplexer, sub pad, four knobs, two CC pins.

Volume is applied digitally by the XU316, to both outputs.

### Panel layout

```
+--------------------------------------------------+
| +--------------------+   (K1)   (K2)   (K3)      |
| |  3.2" IPS 320x240  |                           |
| +--------------------+   (VOL)  (ENC)  [SUB PAD] |
| [FX1][FX2][FX3][FX4][FX5][MFX][BUS][INPUT]       |
| +------+------+------+------+  [REC][RSMP][SKIP] |
| |  1   |  2   |  3   |  4   |  [S/E][PTCH][BPM]  |
| +------+------+------+------+  [GATE][LOOP][REV] |
| |  5   |  6   |  7   |  8   |  [A/F][B/G][C/H]   |
| +------+------+------+------+  [D/I][E/J][LINK]  |
| |  9   |  10  |  11  |  12  |  [HOLD][ROLL][STEP]|
| +------+------+------+------+  [PATT][PLAY][CHOP]|
| |  13  |  14  |  15  |  16  |  [SHFT][EXIT][C/D] |
| +------+------+------+------+                    |
+--------------------------------------------------+
```

`C/D` is copy, or delete with SHIFT. Pads sit on a 30 mm pitch.

### Link between boards

Full-duplex UART at 2 Mbaud. Framed, sequence-numbered, CRC-checked messages. Pad events
have priority over everything else. The connector also carries 5 V, ground, panel reset, SWD
and the two USB-C CC signals. State messages are idempotent and re-sent on request,
so a lost frame repairs itself. The XU316 can reset the panel
chip and update it through a small permanent bootloader over the UART.

## 7. Memory and streaming

The four PSRAM chips form one 32 MiB (33.5 MB) space.

| Use | Size |
|---|---|
| First 400 ms of all 160 samples in the project | 12.3 MB |
| Skip-back ring, 40 s | 7.7 MB |
| Read-ahead: 288 blocks of 16 KB, shared out by stream units | 4.7 MB |
| 64 extra 400 ms heads: cue points on loaded decks, reverse starts, edited starts | 4.9 MB |
| Long delays and looper working buffers | about 3 MB |
| **Total** | **32.6 MB** |

A pad starts at once from PSRAM while the card supplies the rest. Longer loops go to the card.

**Why 400 ms and 500 ms.** SD cards may stall for up to 250 ms while writing. Refilling 32
stereo voices once takes another 60 ms (16 KB each at 12 MB/s plus 0.5 ms per read). A voice
therefore needs at least 310 ms in hand when a stall begins, so 250 ms buffers cannot work.
Each voice gets 6 blocks per stream unit (at least 3), which is about 500 ms at any pitch.
Writes are small and start only when every streaming voice has at least 320 ms in hand.
A sample pitched up an octave uses its head twice as fast, so one started during a
worst-case stall can still drop out.

32 stream units need 6.1 MB/s from the card and about 14 MB/s of PSRAM traffic. That should
fit a 4-bit card bus and the 8-bit PSRAM bus, which carries 50 MB/s raw at 50 MHz and 25 MB/s
at 25 MHz. The datasheet gives no port timing figures, so this is still the riskiest assumption.

**Gate:** the main board is ordered and built first, and the streaming test is the first real
firmware run on it, before the panel board is ordered. It passes with no underruns over 10
minutes at 32 units, on a named card, while recording, with some voices pitched up. If it
fails, stop and bring the owner the measured numbers. An XMOS dev board could run a similar
test earlier, but is optional.

If something has to give, limits shrink in this order: stretched voices, effects at once,
total voices. Pad latency and dropout-free playback are never traded away.

If a buffer runs dry, that voice fades out and a counter increments. It must never click or stall.

**Card layout:** FAT32 or exFAT; plain folders per project holding WAV files, plus a
versioned project file. Saves write a new file, then rename it, so losing power keeps the
last good project.

## 8. Firmware

| Part | Language | Contents |
|---|---|---|
| `firmware/dsp` | Portable C | Voices, stretch, effects, mixer, sequencer, project format. No hardware access; tested on a PC. |
| `firmware/xu316` | C and XC | Threads, USB audio, I2S, card and PSRAM drivers, panel link |
| `firmware/panel` | C, Pico SDK | Pad scan, controls, LEDs, screen drawing |
| `firmware/protocol` | C | Message definitions shared by both chips |

- Threads are split between the tiles as in section 5.
- Audio runs in blocks of 32 samples (0.67 ms).
- Latency budget: scan 0.5 ms, velocity window 1.5 ms, link 0.1 ms, audio blocks and
  converter about 2.5 ms; total about 4.6 ms.
- XMOS's `lib_xua`, `lib_i2s` and `lib_sw_pll` are used as dependencies under the XMOS Public
  Licence. No official XMOS card library was found, so the card driver is ours.
- XMOS's build needs XTC Tools 15.3.1.

## 9. Case

- About 180 wide x 208 deep x 36 mm high (at most 38), in two main printed parts: top with panel
  artwork, and base. Each prints flat on a 220 x 220 mm bed. The MK2 is 177.5 x 275.8 x 70.5.
- Also printed: 17 flexible pads (translucent TPU), button caps, knobs, light guides.
- M3 screws into heat-set inserts; rubber feet; ribs under the pad area so hits do not
  flex the board.
- Written in OpenSCAD, driven by one parameter file. Connector and control positions are
  exported from the KiCad boards, so the case cannot drift from them.

## 10. Repository

```
hardware/main/     KiCad project, custom symbols and footprints, fabrication outputs
hardware/panel/    KiCad project, fabrication outputs
case/              OpenSCAD source, STL files
firmware/          dsp, xu316, panel, protocol
tools/             Board generation, consistency checks
docs/              This design, build guide, bring-up guide, user manual
```

## 11. Build order and what "done" means

| Step | Done when |
|---|---|
| 1. Main board | Every XU316 pin checked against the datasheet; KiCad electrical and layout checks clean; fabrication files and parts list exported |
| 2. Panel board | Same checks clean; connector matches the main board pin for pin |
| 3. Case | All parts are valid solids; an automated check finds no collision with the boards |
| 4. DSP core | PC tests pass for voices, envelopes, mixer, sequencer timing and saving |
| 5. Streaming test | Compiles; its scheduler passes a PC simulation with card stalls; then the section 7 gate on hardware |
| 6. Device firmware | Both firmwares compile; protocol tests pass; pads play samples |
| 7. Full features | Every line of section 3 is implemented and, where possible, tested on a PC |

All seven steps can be designed and written before any hardware exists, and work does not wait
for boards. The gate controls what is ordered, not what is written. Until boards are built,
steps 5 to 7 are labelled "not proven on hardware" in the repository.

## 12. Known gaps and risks

| Item | Effect | Handling |
|---|---|---|
| XU316 datasheet gives no port timing figures or reset timing value | PSRAM and card speed, and reset margin, are unproven | 8-bit PSRAM bus with room to slow down; external reset supervisor; section 7 gate |
| Card or PSRAM too slow | Fewer voices | Section 7 gate |
| DSP load | Effects or stretch limits may shrink | Measure on the XMOS simulator before adding effects |
| Home-made velocity pads | Uneven feel | Per-pad calibration; print one test pad before the full board is ordered |
| Autorouted boards | Poor USB, clock or audio layout | USB, clocks, card, PSRAM and analogue routed deliberately; owner or an experienced reviewer checks before ordering |
| No physical testing here | Boards may need a respin | Staged bring-up guide, test points, separate boards |

## 13. Left to the builder

Exact regulators, passives, connector part numbers, port allocation, thread split, stretch
algorithm, screen graphics, cap and knob shapes, and test framework.
