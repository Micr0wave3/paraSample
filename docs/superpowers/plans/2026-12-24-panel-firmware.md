# Panel Firmware Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** RP2350B firmware that reads the pads and controls, drives the LEDs and screen, and talks to the XU316.

**Architecture:** Everything that decides something lives in portable C under `firmware/panel/core` and is tested on a PC with recorded or simulated input. `firmware/panel/hw` is a thin layer of RP2350 drivers. The XU316 owns all state; the panel reports events and draws what it is told.

**Tech Stack:** C11, the installed Pico SDK (`~/pico-sdk`) and `arm-none-eabi-gcc` from MSYS2, CMake, Ninja, host GCC for tests.

**Spec:** `docs/superpowers/specs/2026-12-24-parasample-design.md` (sections 6 and 8). GPIO map and J1: `docs/superpowers/plans/2026-12-24-panel-and-case.md`.

## Global Constraints

- Pad hit to link message in at most 2.1 ms: scan 0.5 ms, velocity window 1.5 ms, link 0.1 ms.
- All 17 pads scanned at 2 kHz; no pad event ever waits for drawing, LEDs or knobs.
- Total LED current capped at 0.4 A in every state, including start-up and after a crash.
- `core` has no heap use, no SDK calls and no double.
- UART 2 Mbaud; message formats only from `firmware/protocol`.
- Original names and graphics only.
- Everything here is labelled "not proven on hardware" until boards exist.

## Review Focus

1. Pads differ and the sheet ages: thresholds adapt per pad and never go below the noise. Task 2.
2. Hard hit on one pad shaking its neighbours: no false triggers. Task 2.
3. Power lost during a firmware update: the panel still starts. Task 5.
4. XU316 silent or restarting: the panel shows it and recovers by itself. Task 5.
5. Weak USB source: LEDs drop to minimum before the supply sags. Task 3.

---

### Task 1: Board link protocol

This is Task 11 of `2026-12-24-audio-core.md`, moved here unchanged so it can run in parallel. That plan's Task 11 is then done.

### Task 2: Pads

**Files:** Create `firmware/panel/CMakeLists.txt`, `firmware/panel/core/{pads.h,pads.c}`, `firmware/panel/tests/test_pads.c`, `tools/test_panel.sh`

**Interfaces:** Produces `void pads_init(pads *, const pad_cal cal[17])`; `int pads_scan(pads *, const uint16_t raw[17], pad_event out[17])`, called every 500 us with 12-bit readings; `pad_event { uint8_t pad, type, value; }` with types hit, pressure and release; `void pads_calibrate(pads *, const uint16_t raw[17])`.

- [ ] **Step 1:** Tests with simulated hits (rise 0.3 to 3 ms, bounce, noise of 8 counts): one hit gives exactly one event within 2.0 ms of crossing the threshold; velocity rises steadily with force and spans 1 to 127; 20 hits a second on one pad all register; 17 pads at once all register; 15% crosstalk from a full-force neighbour gives nothing, but a real soft hit 5 ms later does; slow drift of the resting level gives nothing; pressure is sent at most 100 times a second; release always follows a hit; a stuck or disconnected pad does not flood the link.
- [ ] **Step 2:** Run, expect FAIL; implement; run, expect PASS. Commit.

### Task 3: Buttons, knobs, encoder and LEDs

**Files:** Create `core/{controls,leds,power}.{h,c}`, `tests/{test_controls,test_leds}.c`

**Interfaces:** Produces `controls_scan`, giving button, knob and encoder events; `leds_render(leds *, uint32_t out[49])` from a 49-entry colour and effect table (steady, blink, pulse, flash on hit); `power_level(uint16_t cc1_mv, uint16_t cc2_mv)` giving default, 1.5 A or 3 A at the USB-C limits of 0.66 V and 1.23 V.

- [ ] **Step 1:** Tests: 5 ms debounce with no added delay on press; all 32 buttons held together report correctly; knobs send only real movement, reach both 0 and 127, and stay silent at rest with 8 counts of noise; every encoder detent counts once, at up to 20 detents a second, with bounce; at 12 mA per colour channel plus 1 mA idle per LED, the computed total never exceeds 0.4 A for any table; default-current sources get minimum brightness.
- [ ] **Step 2:** Run, expect FAIL; implement; run, expect PASS. Commit.

### Task 4: Screen

**Files:** Create `core/{gfx,screen,font}.{h,c}`, `tests/test_screen.c`, `docs/screens/`

**Interfaces:** Produces `void screen_apply(screen *, const ps_link_msg *)` and `bool screen_draw(screen *, uint16_t fb[320 * 240], screen_rect *changed)`, RGB565, false when nothing changed; only the changed rectangle is sent. Pages: play, sample edit with waveform, effect, pattern, step, mixer, DJ, files, settings, message.

- [ ] **Step 1:** Tests: every page drawn to a PPM image and compared with an approved copy; text never runs past its box with the longest allowed names; out-of-range values from the link cannot write outside the buffer; drawing takes no more than a fixed operation count.
- [ ] **Step 2:** Run, expect FAIL; implement; look at every page image at 4x; run, expect PASS. Commit the images as PNG for the manual.

### Task 5: Drivers, application and updates

**Files:** Create `firmware/panel/hw/{pins.h,adc,uart,leds_pio,oled,matrix,main}.c`, `firmware/panel/boot/`, `tests/{test_app,test_update}.c`

**Interfaces:** Consumes everything above. Produces `panel.uf2` and `panel_boot.uf2`.

Core 0 runs pads and link; core 1 runs screen, LEDs, knobs and buttons. The LED cap is applied in the last step before output. A watchdog restarts a hung core.

- [ ] **Step 1:** Tests: `pins.h` equals the GPIO table; link lost for 500 ms shows a waiting page, and state is requested again on return; an update interrupted at any block still boots the old image; an image with a bad CRC or for another board is refused.
- [ ] **Step 2:** Run, expect FAIL; implement; run, expect PASS.
- [ ] **Step 3:** Build both images with no warnings; record flash and RAM use. Commit.
