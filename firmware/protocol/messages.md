# Board link messages

Link between the XU316 main board (**M**) and the RP2350 panel board (**P**):
full-duplex UART, 2 Mbaud, 8N1. The code is `include/ps_link.h` and
`src/link.c`; protocol version 1.

## Frame

    COBS( type | seq | payload (0 to 64 bytes) | CRC-16 ) | 0x00

- CRC-16/CCITT-FALSE (polynomial 0x1021, start 0xFFFF, no reflection, check
  value 0x29B1) over type, seq and payload, sent little-endian.
- COBS removes every zero from the body, so 0x00 only ever ends a frame.
- All multi-byte fields are little-endian. Signed fields are two's complement.
  Booleans are 0 or 1.
- A frame is payload + 6 bytes on the wire (COBS 1, type 1, seq 1, CRC 2,
  delimiter 1), at most 70. One byte takes 10 bit times = 5 us.

## Rules

- **Sequence numbers.** Each direction has its own 8-bit counter, up by one for
  every frame sent. The receiver adds up the gaps in `ps_link_rx.missing`; when
  it grows, the application sends RESEND. A lost frame shows up when the next
  one arrives, at latest the next HELLO. A peer restart can also look like a
  gap, which costs one harmless resend.
- **State is idempotent.** State messages can be applied twice with the same
  result (PAGE clears the page's slots, so they are sent again after it).
  PAD_HIT carries a hit number so it is never played twice. Lost hits are not
  resent: late is worse than lost.
- **Damage.** A damaged frame is dropped and counted in `ps_link_rx.errors`.
  The next frame is received normally. If the damage hits the 0x00 itself, the
  following frame is lost with it.
- **Bad data.** Each message has a `ps_link_unpack_*` function that checks
  length and every range and gives no result on failure. `ps_link_check` does
  the same for any message.
- **Growth.** An unknown type gives `PS_LINK_UNKNOWN_TYPE` and is ignored. New
  fields go in new types; lengths of existing messages are fixed. The first five
  bytes of HELLO and the update messages (0x30 to 0x34) must keep their layout
  in every version, so that a panel with an old version can still be updated.

## Sending

Pad latency depends on these rules. The library has no queue; each board's
sender must follow them.

**Both boards**

- Keep messages in the queue as messages, not as bytes.
- Commit only one frame to the hardware at a time. Write the next one when the
  UART FIFO has drained.
- Assign the sequence number and encode at that moment, not when queueing, so
  that reordering never looks like loss.
- Never block on sending or receiving.

**Panel: three priorities**, first in, first out within each:

1. PAD_HIT.
2. PAD_RELEASE and PAD_PRESSURE.
3. Everything else.

A release must never overtake its own hit; priority 1 above 2 ensures this. A
later hit of the same pad may overtake an earlier release, which the main board
then ignores as older. Queueing a hit also drops any pressure still queued for
that pad.

A single pad hit waits for at most the frame already being sent. In normal use
that is at most 11 bytes (55 us), so with its own 45 us it is on the main board
within about 100 us. All 17 pads hit at once take 55 + 17 x 45 = 820 us for the
last one.

**Main board** frames are up to 70 bytes (350 us). Priorities:

1. HELLO and RESEND.
2. LEDS, so that a pad lights while it is still held.
3. Everything else, never reordered: PAGE must arrive before its slots.

When a page changes, PARAM, TEXT, WAVE and MARKS still queued for the old page are
dropped. A queued value may be replaced in place by a newer one for the same
slot.

## Summary

| Type | Name | Direction | Payload | On the wire | Time |
|---|---|---|---|---|---|
| 0x01 | HELLO | both | 5 | 11 | 55 us |
| 0x02 | RESEND | both | 1 | 7 | 35 us |
| 0x10 | PAD_HIT | P to M | 3 | 9 | 45 us |
| 0x11 | PAD_PRESSURE | P to M | 2 | 8 | 40 us |
| 0x12 | PAD_RELEASE | P to M | 2 | 8 | 40 us |
| 0x13 | BUTTON | P to M | 2 | 8 | 40 us |
| 0x14 | KNOB | P to M | 2 | 8 | 40 us |
| 0x15 | ENCODER | P to M | 3 | 9 | 45 us |
| 0x16 | POWER | P to M | 1 | 7 | 35 us |
| 0x17 | CALIBRATE_STATUS | P to M | 2 | 8 | 40 us |
| 0x20 | LEDS | M to P | 5 to 50 | 11 to 56 | up to 280 us |
| 0x21 | PAGE | M to P | 1 | 7 | 35 us |
| 0x22 | PARAM | M to P | 3 | 9 | 45 us |
| 0x23 | TEXT | M to P | 2 to 26 | 8 to 32 | up to 160 us |
| 0x24 | WAVE | M to P | 4 to 64 | 10 to 70 | up to 350 us |
| 0x25 | PAD_SETTINGS | M to P | 5 | 11 | 55 us |
| 0x26 | CALIBRATE | M to P | 2 | 8 | 40 us |
| 0x27 | MARKS | M to P | 2 to 64 | 8 to 70 | up to 350 us |
| 0x30 | ENTER_BOOTLOADER | M to P | 4 | 10 | 50 us |
| 0x31 | UPDATE_BEGIN | M to P | 10 | 16 | 80 us |
| 0x32 | UPDATE_BLOCK | M to P | 5 to 64 | 11 to 70 | up to 350 us |
| 0x33 | UPDATE_END | M to P | 0 | 6 | 30 us |
| 0x34 | UPDATE_STATUS | P to M | 6 | 12 | 60 us |

Numbering: pads 0 to 16 (16 is the sub pad), buttons 0 to 31, LEDs 0 to 48
(pads 0 to 16, then buttons), knobs 0 to 3 (3 is volume). Where they are, as
the player sees the panel:

| Number | Control |
|---|---|
| pads 0-15 | the 4 x 4 grid, row by row, left to right: 0-3 the back row, 12-15 the row nearest the player |
| pad 16 | the sub pad, at the back right |
| buttons 0-23 (`SW1`-`SW24`) | the right-hand block of 8 rows of 3, row by row from the back left: 0, 1, 2 the back row |
| buttons 24-31 (`SW25`-`SW32`) | the FX row of eight behind the grid, left to right |
| knobs 0-2 | K1 to K3, at the back, left to right |
| knob 3 | volume |
| LED n | pad n for 0-16, button n - 17 for 17-48 |

## Both directions

### 0x01 HELLO (5 bytes)

| Byte | Field | Values |
|---|---|---|
| 0 | protocol version | 1 |
| 1 | role | 0 main, 1 panel application, 2 panel bootloader |
| 2 | firmware major | |
| 3 | firmware minor | |
| 4 | kind | 0 heartbeat, 1 reply wanted, 2 answer |

Each side sends one every 200 ms, so that silence for 500 ms means the link is
lost. From start-up its kind is 1, repeated until a kind 2 arrives; a heartbeat
does not count, nor does a kind 2 that arrives before this run has sent its
own kind 1. After that it is 0. `ps_link_greet_*` keeps this state.

- **Send a lone 0x00 before every HELLO of kind 1**, which includes the first
  frame after start-up. It ends whatever the other side had half received, so
  that the HELLO is not swallowed by it.
- **Send no PAD_HIT, PAD_PRESSURE or PAD_RELEASE until answered.** The main
  board may still hold the hit numbers from before the restart and would drop
  new hits as repeats. Frames arrive in order, so once the answer is here the
  main board has forgotten them. Pad events made before that are dropped, not
  queued: a late hit is worse than a lost one. A release sent later for a
  dropped hit does no harm.
- On receiving kind 1 the other side has just started: forget what was
  remembered about it (`ps_link_hits_init`, encoder position; the main board
  also lets go of all pads, see "What the main board has to do") and send a
  kind 2 at once. The main board then sends LEDs, screen and pad settings; the panel
  sends its controls.

A side that is not yet answered itself sends its own kind 1 straight after that
kind 2, without waiting for its next 200 ms tick, so one question brings up both
directions. If both sides start together, each answers the other's kind 1, and
each keeps asking until its own answer arrives. A side may then see two kind 1
in a row and send its state twice, which is harmless.

A different protocol version gives `PS_LINK_VERSION_MISMATCH` with the
version filled in (and the other fields, if five bytes arrived). "Another
protocol version" below says what happens then.

### 0x02 RESEND (1 byte)

| Byte | Field | Values |
|---|---|---|
| 0 | what | bit mask, at least one bit: 0x01 LEDs, 0x02 screen, 0x04 pad settings, 0x08 controls |

Sent when `missing` has grown, or when the link comes back. The main board asks
for 0x08; the panel asks for the others. For controls the panel sends every
button, knob, the encoder and the power level, and PAD_RELEASE for the last hit
of every pad that is not held, so a lost release cannot leave a note hanging.

## Panel to main

### 0x10 PAD_HIT (3 bytes)

| Byte | Field | Values |
|---|---|---|
| 0 | pad | 0 to 16 |
| 1 | velocity | 1 to 127 |
| 2 | hit number | 0 to 255, rolls over |

Sent once, as soon as the velocity window closes. The hit number counts up per
pad. The main board passes each hit through `ps_link_hit_is_new`, which drops
one with the same number as the pad's last.

### 0x11 PAD_PRESSURE (2 bytes)

pad (0 to 16), pressure (0 to 127). Sent while a pad is held and the pressure
changes, at most 100 times a second per pad, if the pad's settings ask for it.

### 0x12 PAD_RELEASE (2 bytes)

pad (0 to 16), hit number of the hit being released. Sent when the pad is let
go, and again on a controls resend.

The main board releases the pad on any PAD_RELEASE, whatever its hit number,
except one older than a newer hit already received
(`ps_link_release_applies`). "Older" means 1 to 127 behind the last hit's
number, counting modulo 256. A release whose hit was lost therefore still lets
the pad go.

### 0x13 BUTTON (2 bytes)

button (0 to 31), down (0 or 1). Sent on each change.

### 0x14 KNOB (2 bytes)

knob (0 to 3), value (0 to 127). Sent when the knob moves.

### 0x15 ENCODER (3 bytes)

| Byte | Field | Values |
|---|---|---|
| 0-1 | position | detents turned since the panel started, rolls over |
| 2 | pushed | 0 or 1 |

Sent on each detent and each change of the push switch. The position is a
running total, so a lost frame loses no steps: the main board takes the
difference from the last one as a signed 16-bit number.

### 0x16 POWER (1 byte)

level: 0 USB default, 1 is 1.5 A, 2 is 3 A. Sent at start and on change.

### 0x17 CALIBRATE_STATUS (2 bytes)

pad (0 to 16), state (0 running, 1 done, 2 failed, 3 done but weak, 4 not
stored). Sent for each pad being calibrated or reset, when its state changes.
Calibrating all pads reports each one.

State 3 means that the pad was pressed far more weakly than the other pads. Its
new calibration is in use, but the pad is probably too sensitive now, so the
screen should ask for that pad to be calibrated again. When all pads are
calibrated it can follow a state 1 of the same pad, once the last pad is done.

State 4 follows a state 1 or 3 when the panel could not write the calibration to
its flash. It is in use, but the pad goes back to its old one at the next start.
The screen should say so and offer to calibrate again, which also tries to store
everything again. The panel does not repeat the attempt by itself.

## Main to panel

### 0x20 LEDS (2 + 3n bytes)

| Byte | Field | Values |
|---|---|---|
| 0 | first LED | 0 to 48 |
| 1 | count n | 1 to 16, first + n at most 49 |
| 2 + 3i | colour | RGB565: red bits 15-11, green 10-5, blue 4-0 |
| 4 + 3i | effect | 0 steady, 1 blink, 2 pulse, 3 flash on hit |

Sent when colours or effects change, and on resend.

**Link time.** A block of n LEDs is 2 + 3n payload, so 8 + 3n on the wire. All
49 take four blocks (16, 16, 16, 1): 4 x 8 + 3 x 49 = 179 bytes = 895 us,
within 1 ms. Three colour bytes and an effect byte would need at least
4 x 49 = 196 bytes before any overhead, too many, hence RGB565.

### 0x21 PAGE (1 byte)

page: 0 play, 1 sample edit, 2 effect, 3 pattern, 4 step, 5 mixer, 6 DJ,
7 files, 8 settings, 9 message, 10 sample, 11 looper.

PAGE clears every PARAM, TEXT and WAVE slot and the chop marks, even if the page number is the
same. Sent on page change and on a screen resend: always PAGE first, then every
slot that page uses.

### 0x22 PARAM (3 bytes)

slot (0 to 31), value (signed 16-bit). The page decides what each slot means.
Sent when the value changes.

### 0x23 TEXT (2 + n bytes)

slot (0 to 15), length n (0 to 24), then n printable ASCII characters (0x20 to
0x7E), no terminator. The page decides what each slot means. Sent when the text
changes.

### 0x24 WAVE (2 + 2n bytes)

| Byte | Field | Values |
|---|---|---|
| 0 | first column | 0 to 127 |
| 1 | count n | 1 to 31, first + n at most 128 |
| 2 + 2i | minimum | -128 to 127 |
| 3 + 2i | maximum | -128 to 127, not below the minimum |

Sent when the waveform on screen changes. All 128 columns take five messages,
296 bytes, 1.48 ms.

### 0x25 PAD_SETTINGS (5 bytes)

| Byte | Field | Values |
|---|---|---|
| 0 | pad | 0 to 16 |
| 1 | sensitivity | 0 to 127 |
| 2 | velocity curve | 0 linear, 1 soft, 2 hard |
| 3 | fixed velocity | 0 velocity sensitive, else 1 to 127 |
| 4 | send pressure | 0 or 1 |

Sent at start, on change and on resend.

### 0x26 CALIBRATE (2 bytes)

pad (0 to 16, or 255 for all), action (0 start, 1 reset to defaults). Sent when
the user asks on the settings page. The panel answers with CALIBRATE_STATUS; if
none arrives, the main board sends it again.

### 0x27 MARKS (2 + 2n bytes)

The chop marks of the sample on screen: where the slices begin, as far as they
are in view.

| Byte | Field | Values |
|---|---|---|
| 0 | marks in all | 0 to 64; 0 removes them |
| 1 | index of the first one here | first + n at most the total |
| 2 + 2i | position | 0 to 1000 of the view |

n is 0 to 31, and follows from the length. All 64 take three messages.

## Screen slots

PAGE empties every slot, so all a page shows is sent again after it. An empty
slot is shown as "--" or left out. A value outside its range is held at the
range's end. Numbers that need a unit are formatted by the main board, as text.
"Max" is the number of characters the screen shows whole; a longer text ends in
an ellipsis. The values with names are in `ps_link.h`.

### Every page

| Slot | Meaning | Max |
|---|---|---|
| TEXT 0 | project | 10 |
| TEXT 1 | subject: sample, pattern or folder name, message headline; not drawn on the effect, mixer, DJ, sample and looper pages | 24 |
| TEXT 2-4 | labels of K1 to K3 | 8 |
| TEXT 5-7 | values of K1 to K3; without one the position is shown | 8 |
| PARAM 0-2 | positions of K1 to K3, 0-127 | |
| PARAM 3 | volume, 0-127 (shown on the mixer page) | |
| PARAM 4 | tempo in 0.1 BPM | |
| PARAM 5 | card: `ps_link_card` | |
| PARAM 6 | flags: `PS_LINK_PLAYING`, `PS_LINK_RECORDING` | |
| PARAM 7 | bank, 0-9 (A to J) | |

The message page has no knob fields.

### Play (page 0)

| Slot | Meaning | Max |
|---|---|---|
| PARAM 8, 9 | output level left and right, 0-127 | |
| PARAM 10 | last pad, 0-16 (16 is the sub pad) | |
| PARAM 11, 12 | pads with a sample, pads sounding: bit n is pad n | |
| PARAM 13 | sub pad: bit 0 has a sample, bit 1 sounding | |
| PARAM 14-17 | play position, start, end, loop point: 0-1000 of the waveform, below 0 none | |
| TEXT 8 | play position, large | 9 |
| TEXT 9 | modes, such as GATE LOOP | 18 |
| TEXT 10 | sample length | 9 |

### Sample edit (page 1)

| Slot | Meaning | Max |
|---|---|---|
| PARAM 8 | selected mark: 0 start, 1 end, 2 loop | |
| PARAM 14-17 | as on the play page | |
| TEXT 1 | sample name, shorter here | 18 |
| PARAM 9 | selected slice, 0-63, below 0 none | |
| PARAM 10, 11 | where the selected slice begins and ends, 0-1000 of the view | |
| PARAM 12 | slices in all, 0-64 | |
| TEXT 8, 9, 10 | start, end and loop time | 9 |
| TEXT 11 | zoom, such as FULL or x4 | 4 |
| TEXT 12, 13 | time where the view begins and ends | 9 |

The chop marks themselves come as MARKS. Positions on this page, the waveform
included, are positions in the view.

### Effect (page 2)

| Slot | Meaning | Max |
|---|---|---|
| PARAM 8 | selected slot: `ps_link_fx_slot` | |
| PARAM 9 | which slots are on: bit n is slot n | |
| TEXT 8-12 | effect in each slot | 23 |

### Pattern (page 3)

| Slot | Meaning | Max |
|---|---|---|
| PARAM 8 | pattern, 1-160 | |
| PARAM 9 | bars, 1-64 | |
| PARAM 10 | shown bar, from 0 | |
| PARAM 11 | playing step, 0-15, below 0 none | |
| PARAM 12 | steps with notes: bit n is step n | |
| PARAM 13 | pattern chained next, 1-160; 0 none | |
| PARAM 14 | motion recording, 0 or 1 | |
| TEXT 1 | pattern name, shorter here | 17 |

### Step (page 4)

| Slot | Meaning | Max |
|---|---|---|
| PARAM 8 | selected step, 0-15 | |
| PARAM 10, 11 | shown bar and playing step | |
| PARAM 16-31 | velocity of each step, 0 is no note | |
| TEXT 8 | note length of the selected step | 13 |

### Mixer (page 5)

| Slot | Meaning | Max |
|---|---|---|
| PARAM 8-12 | faders of the five strips, 0-127 | |
| PARAM 13 | selected strip, 0-4 | |
| PARAM 16-20 | meters, 0-127 | |
| TEXT 8-12 | strip names | 4 |
| PARAM 14 | muted strips: bit n is strip n | |
| TEXT 13 | level of the selected strip | 6 |

### DJ (page 6)

| Slot | Meaning | Max |
|---|---|---|
| PARAM 8, 9 | tempo of deck A and B in 0.1 BPM | |
| PARAM 10, 11 | position of deck A and B, 0-1000 | |
| PARAM 12 | bit 0 A playing, 1 B playing, 2 A in the phones, 3 B in the phones | |
| PARAM 13 | crossfader, 0-127 | |
| PARAM 14 | synced, 0 or 1 | |
| PARAM 15, 16 | cue points set on deck A and B: bit n is point n | |
| TEXT 8, 9 | track of deck A and B | 24 |
| TEXT 10, 11 | time left on deck A and B, such as -3:12 | 6 |

### Files (page 7)

| Slot | Meaning | Max |
|---|---|---|
| PARAM 8 | selected row, 0-5 | |
| PARAM 9 | which rows are folders: bit n is row n | |
| PARAM 10, 11 | entries in the folder, the first one shown | |
| TEXT 8-13 | six entries | 24 |

### Settings (page 8)

| Slot | Meaning | Max |
|---|---|---|
| PARAM 8 | selected row, 0-3 | |
| PARAM 10, 11 | number of settings, the first one shown | |
| TEXT 8-11 | names of four rows | 13 |
| TEXT 12-15 | their values | 11 |

### Message (page 9)

| Slot | Meaning | Max |
|---|---|---|
| PARAM 8 | kind: `ps_link_message_kind` | |
| PARAM 9 | progress, 0-1000, below 0 none | |
| TEXT 8-11 | lines | 24 |

### Sample (page 10)

| Slot | Meaning | Max |
|---|---|---|
| PARAM 8 | source: `ps_link_source` | |
| PARAM 9 | 0 mono, 1 stereo | |
| PARAM 10, 11 | input level left (or mono) and right, 0-127 | |
| PARAM 12, 13 | held peaks, 0-127, 0 none | |
| PARAM 14 | clipped: bit 0 left, bit 1 right | |
| PARAM 15 | threshold marker on the meters, 0-127, below 0 none; its value in dB is a knob's value text | |
| PARAM 16 | state: `ps_link_sampling` | |
| PARAM 17 | target pad, 0-16, in the bank of PARAM 7 | |
| TEXT 8 | time recorded; for skip-back, the seconds on hand | 7 |
| TEXT 9 | time left | 7 |

### Looper (page 11)

The loop's level is shown by a knob field.

| Slot | Meaning | Max |
|---|---|---|
| PARAM 8 | state: `ps_link_looper` | |
| PARAM 9 | length in bars, 0-64 | |
| PARAM 10 | position, 0-1000, below 0 none | |
| PARAM 11 | layers, 0-99 | |
| PARAM 12 | `ps_link_undo` | |
| TEXT 8 | position as bar and beat | 7 |

## What the main board has to do

### Held pads

A release can be missing for good: a panel that restarts (watchdog,
`PANEL_RUN`, power) has forgotten which pads were held. So the main board
**lets go of all pads**

- when the link is lost (nothing from the panel for 500 ms), and
- on every HELLO of kind 1 from the panel.

It **keeps the button states**: the panel sends every button again after its
own start, and on a controls resend. A pad still held when the link returns
stays let go; its pressure messages are then ignored.

The panel itself releases held pads before it writes flash and before it leaves
for the bootloader.

### Controls

- **BUTTON and KNOB** carry states, and a resend cannot be told from a change.
  A value equal to the one remembered means nothing. The first value of a
  control after the main board's start, or after a HELLO of kind 1, is only its
  state: a button that is down then has not just been pressed, and a knob has
  not been turned.
- **ENCODER:** likewise, the first one is only the reference from which turns
  are counted, and its push state is no press.

### Screen and LEDs

- **PAGE must come within 300 ms** after the link comes up and after a RESEND
  from the panel. Without it the panel sends RESEND (0x07) again, every 300 ms.
- **No gaps within a page.** After a PAGE the panel draws once no screen message
  has arrived for 4 ms, or 60 ms after the PAGE at the latest. Send PAGE and its
  slots back to back, or a half-filled page is shown.
- **No floods.** A queue of 128 messages leads to the screen and the LEDs. All
  49 LEDs and a full page are about 60. What does not fit is dropped, and the
  panel sends RESEND.
- **Rate.** A change to another page takes 131 ms to reach the screen, so more
  than about 7 changes a second cannot all be shown. Within a page, about 30
  updates a second are useful.
- **LED effects** run in the panel. Blink: period 512 ms, lit for the first
  half. Pulse: period 1024 ms, between 1/8 and full. Flash on hit: 1/4 bright;
  when the LED's own pad or button is hit, full, fading back within 256 ms. LEDs
  with the same effect are in step, and no message is needed for a flash.

### Pad settings

**Sensitivity** 64 is neutral; 32 more doubles it, 32 less halves it
(2^((value - 64) / 32), about 0.25 to 3.9). With more, a softer strike counts
and velocities are higher.

### Calibrating

The screen should tell the user, before CALIBRATE is sent:

- **Hands off for 2 s.** The panel first measures the pads at rest.
- Then **press each pad being calibrated three times, hard, and every time
  equally hard**; with all pads, in any order. The middle one of the three
  counts, and it is what velocity 127 means afterwards. Presses that read
  below 1200 of the ADC's 4096 counts are not counted.
- **30 s limit:** if no press counts for that long, the pads not done answer 2
  (failed) and keep their old calibration.
- **Do not play other pads meanwhile:** crosstalk can spoil the result. While
  one pad is calibrated the others still send hits; while all are, none does.

### Silent times of the panel

It sends nothing

- while it writes flash after a calibration: usually 45 ms, at most 0.4 s, with
  a HELLO just before and after. What arrives meanwhile is lost, and the panel
  then sends RESEND;
- in the bootloader while it erases flash, up to 0.4 s, at UPDATE_BEGIN and at
  some blocks;
- while it restarts: after ENTER_BOOTLOADER, after an update and after
  `PANEL_RUN`; after a hang, also for the watchdog's 1 s before that. The start
  times have not been measured.

A silence in the bootloader or at a restart can exceed the 500 ms after which
the link counts as lost. During an update, judge by the status messages and
their time limits, not by that.

### Another protocol version

A panel application whose version differs from the main board's ignores the
main board's HELLO. The main board sees HELLO with role 1 and the other version
every 200 ms: of kind 1, and never a kind 2, if the panel started with this main
board (its screen stays at STARTING); of kind 0 if it was already running, and
then it may also send pads and controls. The main board ignores all but the
HELLO, sends no screen, LEDs or settings, and updates the panel: the
application takes ENTER_BOOTLOADER whatever the version.

The bootloader is only ever loaded over USB and keeps the version it was built
with. So the main board accepts a HELLO with role 2 and UPDATE_STATUS **of any
version**, and updates as described below.

## Firmware update

**When.** The panel application's HELLO (role 1) carries its firmware version,
major and minor. `panel.img` carries the version of its image (see below). If
they differ, the main board updates the panel, at a time when nothing plays,
and **at most once per start of the main board**: a new image that is never
confirmed gives way to the old one, which would otherwise be replaced again and
again. The version in a HELLO with role 2 is the bootloader's own and says
nothing about the image.

**Getting there.** The main board sends ENTER_BOOTLOADER **every 200 ms, for at
most 2 s**, until a HELLO with role 2 arrives; repeats do no harm. The panel
releases held pads, restarts into its bootloader, which says HELLO with role 2.
If pads were just calibrated or reset, the panel
first sends the CALIBRATE_STATUS messages and stores the result. This delays the
restart by up to 0.5 s. A calibration that is still running ends: pads that are
not done answer 2 (failed). The main board then sends UPDATE_BEGIN,
UPDATE_BLOCK for the whole image in order, and UPDATE_END. It waits for an
UPDATE_STATUS after BEGIN, after each BLOCK and after END before going on. A
status counts only if it names the type being waited for.

- **Code 0 (OK) after a BLOCK** counts only if its offset is that block's end,
  so a late answer to a repeated block is not taken for the next one or for
  END. A repeated block has the same offset, so writing it again changes
  nothing.
- **Any other code** is always acted on, whatever its offset. After 3 (bad
  offset) the main board goes on from the offset in the status. After the
  others it stops the attempt.
- **Retry limit.** If no status that counts arrives within 1 s, the main board
  sends the message again. In one attempt it sends BEGIN, END and the block at
  any one offset at most 5 times each; going back after a bad offset counts too.
  Then it stops the attempt.
- **After a stopped attempt** it starts again from UPDATE_BEGIN, at most 3
  attempts in all. Wrong board and bad size are not retried: they cannot
  improve.
- **An update that failed for good** leaves the panel in its bootloader, where
  the screen is dark and the buttons do nothing. The main board **pulses
  `PANEL_RUN`**, sends no more ENTER_BOOTLOADER, and the old image starts. Then
  it shows that the update failed; the user can try again from there.
- **A HELLO with role 2 that nobody asked for** (for example after the main
  board restarted during an update): pulse `PANEL_RUN` too. If role 2 comes
  again, the panel has no image that can start, and the main board updates it.
- If the answer to END is lost, a HELLO with role 1 also means success: the
  bootloader only starts an image whose CRC-32 is right.

If the panel's application is broken and does not take ENTER_BOOTLOADER (no role
2 within the 2 s), the main board restarts the panel with `PANEL_RUN` and sends
ENTER_BOOTLOADER every 10 ms until HELLO with role 2 arrives, for at most 1 s.
The bootloader listens for 50 ms at every start before it starts an image.

The image file, `panel.img`, begins with 28 bytes that are not sent: magic
0x49535350, format 1, board id, size, CRC-32, number, and the CRC-32 of these 24
bytes, each 4 bytes. BEGIN takes board id, size and CRC-32 from there. The number
(bytes 20 to 23) is the image's firmware version, major x 256 + minor. An image
for the panel is at most 448 KB; a larger one is refused with code 2.

The panel goes back to its old image if a new one is not confirmed in any of its
first three starts. It is confirmed when the link has been up for 5 s, or, while
a pad is held or calibrated, for 15 s at the latest. Leave the panel on for that
long after an update.

The times and counts are not proven on hardware.

### 0x30 ENTER_BOOTLOADER (4 bytes)

The word 0x544F4F42 (bytes "BOOT"). Any other value is refused.

### 0x31 UPDATE_BEGIN (10 bytes)

| Byte | Field | Values |
|---|---|---|
| 0-3 | image size | 1 to 4 MiB |
| 4-7 | CRC-32 of the image | IEEE, as zlib; `ps_link_crc32` |
| 8-9 | board id | 0x0001 is the panel |

### 0x32 UPDATE_BLOCK (4 + n bytes)

offset (4 bytes), then n data bytes (1 to 60). Offset + n is at most 4 MiB.

### 0x33 UPDATE_END (0 bytes)

The image is complete: check the CRC-32 and use it.

### 0x34 UPDATE_STATUS (6 bytes, panel to main)

| Byte | Field | Values |
|---|---|---|
| 0 | answers | 0x31 BEGIN, 0x32 BLOCK or 0x33 END |
| 1 | code | 0 OK, 1 wrong board, 2 bad size, 3 bad offset, 4 bad CRC, 5 flash error, 6 not started |
| 2-5 | offset | next image byte expected |
