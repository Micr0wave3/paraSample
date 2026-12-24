# Audio Core Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** All of paraSample's sound, sequencing, storage-format and board-link logic as portable C, tested on a PC.

**Architecture:** `firmware/dsp` is a hardware-free library working in 32-sample blocks. Storage and time come in through small interfaces, so the PC tests can simulate card stalls and clocks. `firmware/protocol` is shared by both chips.

**Tech Stack:** C11, CMake 3.21+, Ninja, GCC 16 from MSYS2 (`C:/msys64/ucrt64/bin`).

**Spec:** `docs/superpowers/specs/2026-12-24-parasample-design.md` (sections 3, 6, 7, 8)

## Global Constraints

- 48 kHz; 16-bit samples on the card; 32-bit internal mixing; blocks of 32 samples.
- 32 voices and 32.0 stream units; mono 0.5, stereo 1.0, multiplied by playback rate.
- Up to 8 stretched voices; five effects at once, at most two marked heavy.
- 480 PPQN; patterns 1 to 64 bars; 16 projects x 10 banks x 16 pads.
- No heap allocation, no file or OS calls, and no recursion in `firmware/dsp`. All state is passed in by the caller.
- Audio is `int32_t` Q4.27. Single-precision float is allowed; double is not.
- Compile with `-std=c11 -Wall -Wextra -Werror -Wdouble-promotion`; tests also run with undefined-behaviour trapping on.
- Original effect names, as listed in spec section 3.4.

## Review Focus

1. Zero-length sample, or start equal to end: silent voice, no hang. Task 2.
2. Pad mashing beyond 32 voices: oldest fades over 5 ms, no click. Task 3.
3. Damaged or truncated WAV or project file: clear error, never a crash. Tasks 8 and 9.
4. Tempo or pattern changed during playback: no stuck or doubled notes. Task 7.
5. Extreme effect settings and feedback: output stays bounded and recovers. Tasks 5 and 6.

---

### Task 1: Build, types and test harness

**Files:** Create `firmware/dsp/CMakeLists.txt`, `firmware/dsp/include/ps_types.h`, `firmware/dsp/tests/test.h`, `firmware/dsp/tests/test_types.c`, `tools/test_dsp.sh`

**Interfaces:** Produces `PS_FS 48000`, `PS_BLOCK 32`, `PS_VOICES 32`, `PS_PADS 16`, `PS_BANKS 10`, `PS_PPQN 480`; `typedef int32_t ps_q27`; `typedef struct { ps_q27 l[PS_BLOCK], r[PS_BLOCK]; } ps_block`; saturating `ps_add`, and `ps_mul(ps_q27, ps_q27)`; `ps_status` with `PS_OK`, `PS_ERR_FORMAT`, `PS_ERR_CRC`, `PS_ERR_RANGE`, `PS_ERR_IO`, `PS_ERR_FULL`.

- [ ] **Step 1:** Test `ps_mul(1.0, x) == x`, and that `ps_add` saturates at both ends. Run; expect a build failure.
- [ ] **Step 2:** Implement; `tools/test_dsp.sh` builds and runs all test programs in parallel. Expect PASS. Commit.

### Task 2: Voice

**Files:** Create `include/ps_voice.h`, `src/voice.c`, `tests/test_voice.c`

**Interfaces:** Produces
- `typedef struct { bool (*read)(void *ctx, uint32_t frame, int16_t out[2]); void *ctx; } ps_source`, false meaning data not ready
- `ps_voice_params { uint32_t start, end, loop; float rate, level, pan, attack_s, release_s; uint8_t mode, gate, reverse, channels, bus; }` with modes `PS_ONESHOT`, `PS_LOOP`, `PS_PINGPONG`
- `void ps_voice_start(ps_voice *, const ps_source *, const ps_voice_params *, float velocity)`, `ps_voice_release(ps_voice *)`, `ps_voice_steal(ps_voice *)`, `bool ps_voice_render(ps_voice *, ps_block *mix)` returning false when finished

- [ ] **Step 1:** Tests: `unity_rate_is_bit_exact`; `octave_up_1k_gives_2k` within 1 Hz; `reverse_mirrors_forward`; `loop_has_no_discontinuity`; `pingpong_turns_at_both_ends`; `gate_off_releases`; `steal_is_silent_within_5ms`; `underrun_fades_and_counts`; `empty_range_finishes_at_once`.
- [ ] **Step 2:** Run, expect FAIL; implement with four-point Hermite interpolation and a 32.32 position; run, expect PASS. Commit.

### Task 3: Voice pool and streaming scheduler

**Files:** Create `include/ps_pool.h`, `include/ps_stream.h`, `src/pool.c`, `src/stream.c`, `tests/test_pool.c`, `tests/test_stream.c`

**Interfaces:**
- Consumes: Task 2 voices.
- Produces: `int ps_pool_trigger(ps_pool *, const ps_source *, const ps_voice_params *, float vel, uint8_t mute_group)`; `float ps_pool_units(const ps_pool *)`; `ps_stream_next(ps_stream *, ps_read_req *)` returning the most urgent card read; `ps_stream_complete(ps_stream *, const ps_read_req *)`; `bool ps_stream_may_write(const ps_stream *)`, false while any streaming voice has less than 320 ms in hand.

Heads are 400 ms. Read-ahead is 288 shared blocks of 16 KB, 6 per stream unit and at least 3 per voice. Reads are 16 KB. Design section 7 gives the reasoning.

- [ ] **Step 1:** Pool tests: 33rd stereo voice steals the oldest; 64 mono requests still stop at 32 voices; an octave-up stereo voice costs 2.0; mute group cuts its partner.
- [ ] **Step 2:** Simulator tests with a model card (12 MB/s, 0.5 ms per read): 32 units for 600 simulated seconds with no underruns; the same while recording, with random 250 ms write stalls; and one test recording what happens to an octave-up voice started during a stall, asserting a fade and a count, never a click.
- [ ] **Step 3:** Run, expect FAIL; implement earliest-deadline-first; run, expect PASS. The simulation runs faster than real time and must finish within 60 s. Commit.

### Task 4: Time-stretch and pitch-shift

**Files:** Create `include/ps_stretch.h`, `src/stretch.c`, `tests/test_stretch.c`

**Interfaces:** Produces `ps_stretch_init(ps_stretch *, float time_ratio, float pitch_ratio)`, `ps_stretch_render(ps_stretch *, const ps_source *, ps_block *)`. Time ratio 0.5 to 2.0; pitch ratio 0.5 to 2.0.

- [ ] **Step 1:** Tests: half speed doubles length within 1% and holds a 440 Hz tone within 2 Hz; pitch 1.5 holds length and gives 660 Hz; ratio 1/1 keeps level within 0.5 dB; click track keeps every transient.
- [ ] **Step 2:** Run, expect FAIL; implement overlap-add with waveform matching (WSOLA); run, expect PASS. Commit.

### Task 5: Effects framework and first 23 effects

**Files:** Create `include/ps_fx.h`, `src/fx/registry.c`, `src/fx/{filter,drive,dynamics,modulation}.c`, `tests/test_fx_common.c`, `tests/test_fx_a.c`

**Interfaces:** Produces `typedef struct { const char *name; uint8_t group, heavy, input_ok, bus_ok; uint32_t state_bytes, delay_frames; void (*init)(void *, ps_q27 *delay); void (*set)(void *, int param, float value01); void (*process)(void *, ps_block *, const ps_fx_ctx *); } ps_fx_desc`; `const ps_fx_desc *ps_fx_get(int id)`; `int ps_fx_count(bool input)`; `ps_fx_ctx { float bpm; const ps_block *sidechain; }`. Every effect has three main parameters, for K1 to K3.

- [ ] **Step 1:** Common tests, applied to every registered effect: silence in gives silence out within 10 s; full-scale noise at every corner of the three parameters stays bounded and recovers; parameter jumps make no step above -40 dBFS; state fits `state_bytes`.
- [ ] **Step 2:** Specific tests for filter and tone (5), drive and lo-fi (8), dynamics (3) and modulation (7), one measurable property each, such as cutoff at -3 dB within 5%, or compressor ratio within 0.5 dB.
- [ ] **Step 3:** Run, expect FAIL; implement; run, expect PASS. Commit per group.

### Task 6: Remaining effects and mixer

**Files:** Create `src/fx/{delay,reverb,pitch,performance,input}.c`, `include/ps_mixer.h`, `src/mixer.c`, `tests/test_fx_b.c`, `tests/test_mixer.c`

**Interfaces:**
- Consumes: `ps_fx_desc`.
- Produces: `ps_status ps_mixer_set_fx(ps_mixer *, int slot, int fx_id)`, slots 0 and 1 for pad buses, 2 and 3 for master, 4 for input, returning `PS_ERR_FULL` for a third heavy effect; `void ps_mixer_render(ps_mixer *, ps_pool *, const ps_block *input, ps_block *main_out, ps_block *phones_out)`.

- [ ] **Step 1:** Tests: `registry_has_41_bus_and_17_input`, names matching spec 3.4; delay time within 1 sample of tempo; reverb decay within 10%; vocoder and pitch effects reach their target pitch within 5 cents; loop roll repeats exactly; third heavy effect refused; cue reaches phones only; changing an effect makes no click.
- [ ] **Step 2:** Run, expect FAIL; implement; run, expect PASS. Commit per group.

### Task 7: Sequencer and clock

**Files:** Create `include/ps_seq.h`, `src/seq.c`, `src/clock.c`, `tests/test_seq.c`

**Interfaces:** Produces `ps_event { uint32_t tick; uint8_t type, pad, velocity, param; int16_t value; }`; `ps_pattern` with a caller-supplied event array; `ps_seq_record`, `ps_seq_step_toggle`, `ps_seq_quantise(ps_pattern *, uint32_t grid, float strength, float shuffle)`, `ps_seq_roll`, `ps_seq_chain`, `ps_seq_advance(ps_seq *, uint32_t frames, ps_event_cb, void *)` giving each event's exact frame; MIDI clock in and out at 24 PPQN.

- [ ] **Step 1:** Tests: one hour at 97.3 BPM drifts under 1 sample; loop boundary fires each event once; overdub keeps old events; quantise and 50 to 75% shuffle land on exact ticks; tempo change mid-bar and pattern change leave no stuck or doubled notes; MIDI clock with 2 ms jitter locks within 0.1 BPM; a full event array returns `PS_ERR_FULL`.
- [ ] **Step 2:** Run, expect FAIL; implement; run, expect PASS. Commit.

### Task 8: Audio files, chop and tempo detection

**Files:** Create `include/ps_audiofile.h`, `include/ps_analyse.h`, `src/audiofile.c`, `src/analyse.c`, `tests/test_audiofile.c`, `tests/test_analyse.c`

**Interfaces:** Produces `ps_io { int (*read)(void *, uint32_t off, void *, uint32_t n); int (*write)(void *, uint32_t off, const void *, uint32_t n); void *ctx; }`; `ps_wav_open`, `ps_aiff_open`, `ps_wav_write_header`; `ps_chop_equal`, `ps_chop_transients`, `float ps_detect_bpm(...)`; normalise, truncate, fade. Reads 8, 16, 24 and 32-bit and float at any rate from 8 to 96 kHz and converts to 48 kHz, 16-bit.

- [ ] **Step 1:** Tests: WAV round trip is bit exact; 44.1 to 48 kHz conversion keeps a 1 kHz tone within 0.1 Hz; 10,000 randomly damaged headers all return an error or valid data without trapping; transient chop finds 16 of 16 hits within 5 ms; tempo within 0.5 BPM from 70 to 180.
- [ ] **Step 2:** Run, expect FAIL; implement; run, expect PASS. Commit.

### Task 9: Project format

**Files:** Create `include/ps_project.h`, `src/project.c`, `tests/test_project.c`, `docs/project-format.md`

**Interfaces:** Consumes `ps_io`, pattern and voice parameters. Produces `ps_project_save(const ps_project *, const ps_io *)`, `ps_project_load(ps_project *, const ps_io *)`: tagged, versioned, little-endian chunks, each with a CRC-32; unknown chunks are skipped.

- [ ] **Step 1:** Tests: full project round trip; version 1 file with an unknown chunk loads; every truncation length and 10,000 random bit flips give an error and leave the loaded project unchanged; a save interrupted at any write leaves the previous file loadable.
- [ ] **Step 2:** Run, expect FAIL; implement; run, expect PASS. Commit.

### Task 10: Performance features

**Files:** Create `include/ps_perform.h`, `src/{looper,deck,skipback,synth}.c`, `tests/test_perform.c`

**Interfaces:** Produces looper record, overdub and undo; two decks with 8 cue points, tempo sync, three crossfade curves and phones cue; a 40 s skip-back ring over a memory interface; synth with 5 waveforms rendering to a sample.

- [ ] **Step 1:** Tests: loop length exact to the sample; overdub undo restores exactly; crossfade ends are silent on the far side; synced decks stay within 1 ms for 5 minutes; skip-back returns the last 40 s in order after wrapping; synth pitch within 1 cent.
- [ ] **Step 2:** Run, expect FAIL; implement; run, expect PASS. Commit.

### Task 11: Board link protocol

> Moved: built as Task 1 of `2026-12-24-panel-firmware.md` on branch `panel-firmware`.

**Files:** Create `firmware/protocol/include/ps_link.h`, `firmware/protocol/src/link.c`, `firmware/protocol/messages.md`, `firmware/protocol/tests/test_link.c`

**Interfaces:** Produces `size_t ps_link_encode(uint8_t *out, size_t cap, uint8_t type, uint8_t seq, const void *payload, size_t n)`; `bool ps_link_feed(ps_link_rx *, uint8_t byte, ps_link_msg *out)`. COBS framing, CRC-16, payload up to 64 bytes. Panel to main: pad hit, pad pressure, pad release, button, knob, encoder, power level. Main to panel: LED block, screen page, parameter, waveform columns, pad settings, reset to bootloader. Both: hello with version, resend request.

- [ ] **Step 1:** Tests: every message round trips; a pad hit is at most 12 bytes on the wire (60 us at 2 Mbaud); 1,000,000 random bytes yield no false message beyond the CRC's expected rate and never overrun; the receiver recovers on the next frame after damage; a version mismatch is reported.
- [ ] **Step 2:** Run, expect FAIL; implement; run, expect PASS. Commit.
