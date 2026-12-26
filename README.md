# paraSample

A standalone hardware sampler designed from scratch: circuit boards, 3D-printed case and
firmware. It is inspired by the Roland SP-404 MK2 and built around an XMOS XU316 audio
processor.

> **Work in progress. Nothing here has been built or tested on real hardware yet.**
> The boards' order files are checked, but only by calculation and by comparing them with the design:
> whoever orders them takes the risk of a first build. Don't print the whole case yet.
>
> Before the panel board, technically only the screen module has to be measured and one pad tested.
> The design also waits for a card streaming test on the main board, which cannot be run until XU316
> firmware can be built. Waiting limits the money at risk; whoever builds it chooses
> ([build guide](docs/build-guide.md)).

![Preview of the case: 16 pads, a sub pad, a colour screen, knobs and buttons](docs/images/case-preview.png)

*Preview of the case, 36 mm high. It has not been printed yet.*

## What it is meant to do

- Play 32 voices at 48 kHz, streamed from a microSD card
- 16 velocity-sensitive pads and a sub pad, with 10 banks of 16 samples per project
- Sample from line, mic/guitar or USB, resample through effects, and skip back 40 seconds
- Chop samples by hand, into equal parts or at detected hits
- Time-stretch and pitch-shift independently of each other
- 41 bus effects and 17 input effects
- Pattern sequencer with step and real-time recording
- DJ mode with a separate headphone cue, and a looper
- USB audio and MIDI, plus MIDI in and out on 3.5 mm jacks

These are goals. The table below shows what exists today.

## Status, 26 December 2026

| Part | State |
|---|---|
| Design and work plans | Done |
| Panel board schematic | Done and reviewed |
| Panel board layout | Done and reviewed, four layers ([front](hardware/panel/renders/top.png), [back](hardware/panel/renders/bottom.png)); [order files](hardware/panel/fab/README.md) checked, but measure the screen and test one pad before ordering |
| Main board schematic: power, processor, boot and debug | Done and reviewed |
| Main board schematic: memory, audio, MIDI and panel link | Done and reviewed |
| Main board layout | Done and reviewed, four layers ([front](hardware/main/renders/top.png), [back](hardware/main/renders/bottom.png)); [order files](hardware/main/fab/README.md) made and checked, ask the board maker the three questions there before ordering; [how to build and test it](docs/bring-up-main-board.md) |
| Case | Designed and reviewed; not printed yet |
| Guide for ordering, printing, soldering and assembly | [Written and reviewed](docs/build-guide.md); nobody has followed it yet |
| Sample playback, voices and card streaming | Done, tested on a PC with a simulated card |
| Time-stretch and pitch-shift | Done, tested on a PC; the load on the XU316 is only estimated |
| Effects: all 41 for the pads | Done, tested on a PC |
| Effects: 17 for the input, mixer | In progress |
| Sequencer | In progress |
| Files, chopping, projects, performance features | Not started |
| Link between the two boards | Done, tested on a PC |
| Panel firmware: pads, buttons, knobs, lights | Done, tested on a PC |
| Panel firmware: [screen pages](docs/screens/all.png) | Done, tested on a PC |
| Panel firmware: [drivers, updates, self-test](firmware/panel/README.md) | Done, tested on a PC; never run on a board |
| XU316 firmware | Not started; it needs the XMOS XTC Tools |

"Reviewed" means checked against the makers' datasheets in a separate AI review. No engineer has
signed the circuits off, and nothing has been measured.

## How it works

Two boards share the work, so drawing the screen or scanning the pads can't disturb the sound.

| Board | Main parts | Job |
|---|---|---|
| Main, about 172 x 75 mm | XU316, 32 MB of PSRAM, microSD, PCM5102A, TLV320AIC3204 | Audio, effects, sequencer, card, USB, MIDI |
| Panel, 172 x 200 mm | RP2350B, 17 force pads, 32 buttons, 49 RGB LEDs, 3.2" 320 x 240 colour screen | Controls, lights and display |

The first 400 ms of every sample in the loaded project is kept in memory, so a pad can sound at
once while the card supplies the rest.

**Power:** USB-C, 5 V at 1.5 A or more. A 500 mA computer port may not be enough.

## What is in the repository

| Folder | Contents |
|---|---|
| [`hardware/panel`](hardware/panel) | Panel board schematic, layout, order files and [design notes](hardware/panel/README.md) |
| [`hardware/main`](hardware/main) | Main board schematic, layout, XU316 pin map and [design notes](hardware/main/README.md) |
| [`case`](case) | OpenSCAD source, STL files and [build notes](case/README.md) |
| [`firmware/dsp`](firmware/dsp) | Portable C audio code with no hardware access |
| [`firmware/protocol`](firmware/protocol) | Messages between the boards, [described here](firmware/protocol/messages.md) |
| [`firmware/panel`](firmware/panel) | Panel firmware: how to build, load and test it |
| [`tools`](tools) | Schematic writer and automatic checks |
| [`docs`](docs) | [Design](docs/superpowers/specs/2026-12-24-parasample-design.md), [work plans](docs/superpowers/plans), [build guide](docs/build-guide.md), [power budget](docs/power-budget.md), [XU316 notes](docs/xu316-hardware-notes.md) |

The schematics are written by Python scripts (`gen_schematic.py` in each board's folder). Change
the script rather than the `.kicad_sch` file, or the next run will overwrite your edit.

## Running the checks

You need Python 3.12 and KiCad 10 for the board checks, OpenSCAD 2021.01 for the case, and Bash, CMake, Ninja and GCC for the
C code. So far they have only been run on Windows. If KiCad is not in its default Windows folder,
set `KCLI` to the path of `kicad-cli` and `KICAD10_FOOTPRINT_DIR` to KiCad's footprint folder.

```bash
python -m unittest discover -s tools/tests -t .   # boards, case and documents; about 11 minutes
bash tools/test_dsp.sh                            # playback and streaming
bash tools/test_protocol.sh                       # link between the boards
bash tools/test_panel.sh                          # panel firmware and screen pictures
```

## Still to be proven

- **Card and memory speed.** The XU316 datasheet gives no timing figures for its ports. The main
  board will be built first to test streaming from a real card.
- **Pad feel.** The pads are home-made: printed rubber over a pressure-sensitive sheet. Their
  firmness is only calculated, so one pad has to be printed and tried first.
- **Everything electrical.** Start-up order, heat, noise and current draw come from datasheets,
  not measurements.

## Notes

paraSample is a personal project. It is not affiliated with or endorsed by Roland or XMOS, and it
uses no Roland code, artwork or logos. Product names belong to their owners.

No licence has been chosen yet.
