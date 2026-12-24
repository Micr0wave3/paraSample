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
- **State is idempotent.** Every message except PAD_HIT can be applied twice
  with the same result. PAD_HIT carries a hit number so it is never played
  twice. Lost hits are not resent: late is worse than lost.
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
- **Priority.** Pad events go to the front of the panel's send queue. They can
  still wait for the frame already being sent; panel frames are at most 11
  bytes (55 us) in normal use, so a pad hit is on the main board within about
  100 us.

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
| 0x20 | LEDS | M to P | 5 to 50 | 11 to 56 | up to 280 us |
| 0x21 | PAGE | M to P | 1 | 7 | 35 us |
| 0x22 | PARAM | M to P | 3 | 9 | 45 us |
| 0x23 | TEXT | M to P | 2 to 26 | 8 to 32 | up to 160 us |
| 0x24 | WAVE | M to P | 4 to 64 | 10 to 70 | up to 350 us |
| 0x25 | PAD_SETTINGS | M to P | 5 | 11 | 55 us |
| 0x30 | ENTER_BOOTLOADER | M to P | 4 | 10 | 50 us |
| 0x31 | UPDATE_BEGIN | M to P | 10 | 16 | 80 us |
| 0x32 | UPDATE_BLOCK | M to P | 5 to 64 | 11 to 70 | up to 350 us |
| 0x33 | UPDATE_END | M to P | 0 | 6 | 30 us |
| 0x34 | UPDATE_STATUS | P to M | 5 | 11 | 55 us |

Numbering: pads 0 to 16 (16 is the sub pad), buttons 0 to 31, LEDs 0 to 48
(pads 0 to 16, then buttons), knobs 0 to 3 (3 is volume).

## Both directions

### 0x01 HELLO (5 bytes)

| Byte | Field | Values |
|---|---|---|
| 0 | protocol version | 1 |
| 1 | role | 0 main, 1 panel application, 2 panel bootloader |
| 2 | firmware major | |
| 3 | firmware minor | |
| 4 | reply wanted | 0 or 1 |

Sent at start-up with reply wanted = 1, repeated until the other side answers;
the answer has 0. After that each side sends one every 200 ms with 0, so that
silence for 500 ms means the link is lost.

On receiving reply wanted = 1 the other side has just started: answer, and
forget what was remembered about it (`ps_link_hits_init`, encoder position).
The main board then sends LEDs, screen and pad settings; the panel sends its
controls.

A different protocol version gives `PS_LINK_VERSION_MISMATCH` with the
version filled in (and the other fields, if five bytes arrived).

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
7 files, 8 settings, 9 message. Sent on page change, followed by that page's
PARAM, TEXT and WAVE, and on resend.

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

## Firmware update

The main board sends ENTER_BOOTLOADER; the panel restarts into its bootloader,
which says HELLO with role 2. The main board then sends UPDATE_BEGIN,
UPDATE_BLOCK for the whole image in order, and UPDATE_END. It waits for an
UPDATE_STATUS after BEGIN, after each BLOCK and after END before going on, and
repeats a message if none arrives. A repeated block has the same offset, so
writing it again changes nothing.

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

### 0x34 UPDATE_STATUS (5 bytes, panel to main)

| Byte | Field | Values |
|---|---|---|
| 0 | code | 0 OK, 1 wrong board, 2 bad size, 3 bad offset, 4 bad CRC, 5 flash error, 6 not started |
| 1-4 | offset | next image byte expected |
