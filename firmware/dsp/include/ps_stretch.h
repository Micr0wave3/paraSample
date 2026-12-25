#ifndef PS_STRETCH_H
#define PS_STRETCH_H

#include <stdbool.h>
#include <stdint.h>

#include "ps_types.h"
#include "ps_voice.h"

/* Time-stretch and pitch-shift.
 *
 * time_ratio is the length of the result over the length of the sample: 2 is
 * half speed, twice as long. pitch_ratio is the frequency out over the
 * frequency in. Both are limited to PS_STRETCH_MIN..PS_STRETCH_MAX.
 *
 * Method (WSOLA). The sample is first stretched by time_ratio * pitch_ratio
 * without changing its pitch, then a voice plays that at pitch_ratio. The
 * stretch is built from segments, each cross-faded into the next. A segment
 * starts near where the time ratio puts it, at the place whose waveform best
 * continues the one before.
 *
 * Attacks are found as the sample is read. A segment boundary is placed just
 * before each one, at its time, and the sample carries on straight from
 * there, so an attack is not faded, skipped or repeated. With both ratios 1
 * the result is the sample itself.
 *
 * The mode says what the sample is, see ps_stretch_mode:
 *
 *                              TONAL             BEATS
 *   segment                    8 ms              4 ms
 *   searched either side       13 ms             2.7 ms
 *   lowest note held           about 40 Hz       about 200 Hz
 *   attacks told apart from    85 ms             21 ms
 *
 * A wrong pitch is worse than a few ms, so TONAL is the default. A note whose
 * period is longer than twice the search is not held: it changes pitch with
 * the time ratio, as tape does.
 *
 * Timing, measured on synthetic breaks at 90 to 174 bpm and time ratios 0.5
 * to 2, with the pitch unchanged:
 *   BEATS  16ths: none doubled or lost, within 0.5 ms of their times.
 *          With 32nds and flams: at most 1 of 38 doubled and 1 lost, 3 ms.
 *   TONAL  16ths: at most 1 of 32 doubled and 2 lost, 14 ms.
 *          With 32nds and flams: up to 10 of 38 doubled and 4 lost.
 * An attack is missed, and may then be smeared, doubled or dropped, if it is
 * too soft against what precedes it, or closer to the one before than the
 * table says. At the extreme ratios (time times pitch below 0.4) TONAL may
 * find an attack late and place it up to a segment late.
 *
 * Stereo. Both channels always use the same places. The search looks at
 * (L + R) / 2, or at L alone while the two channels are so far out of phase
 * that the sum loses more than half of them. Material that is only partly
 * anti-phase is matched on what the sum keeps, and its anti-phase part may
 * warble.
 *
 * The end of a one-shot is always faded, over PS_STRETCH_FADE frames.
 *
 * The source is read forward in playing order, each frame once, as a voice
 * reads it, at 1 / time_ratio frames per output sample (times the voice's own
 * rate). It is read up to about 40 ms ahead. If a read fails, the voice
 * playing the result fades out and counts an underrun.
 *
 * Frames read for one voice, rate times pitch up to 2, however many voices
 * start together:
 *   in the call that starts it (a pool trigger)     at most 96
 *   in any block after that                         at most 1024
 * ps_stretch_render starts its voice in its first call, which may do both.
 * A note's first hop is played as it is read, so starting adds no delay.
 *
 * Search cost. The work of a segment is spread over the one before it. A term
 * is one subtraction and one multiply-accumulate on mono int16 data. Measured
 * in a block for one voice: up to 2640 terms on tones and breaks, and 3600 on
 * synthetic worst material (loops of a few ms full of clicks); 20736 for
 * eight voices. Budget it as scalar code until it is measured on the XU316:
 * the search steps every 8th and then every 2nd sample (4th and every one in
 * BEATS) through a ring mask, which does not suit contiguous vector loads.
 * Per output sample the cross-fade adds 8 multiply-accumulates and the voice
 * 12; reading each frame and the attack detector come on top.
 *
 * Fixed memory, no floating point for each sample. One stretched voice takes
 * 17.4 KB (sizeof(ps_stretch)), 157 KB for the nine states of a pool. */

#define PS_STRETCH_MIN 0.5f
#define PS_STRETCH_MAX 2.0f
#define PS_STRETCH_HOP 384    /* most frames in a segment */
#define PS_STRETCH_MATCH 256  /* most frames compared */
#define PS_STRETCH_RING 2048  /* frames of the sample kept */
#define PS_STRETCH_ONSETS 8   /* attacks known of and not yet played */
#define PS_STRETCH_FADE 96

typedef enum { PS_STRETCH_TONAL = 0, PS_STRETCH_BEATS } ps_stretch_mode;

/* The caller owns the storage. It must not move while in use. */
typedef struct {
    ps_source input;
    ps_voice_params order;   /* range, mode, reverse and channels */
    uint32_t total;          /* frames of a one-shot, else UINT32_MAX */
    uint32_t next;           /* next frame to read from the input */
    int8_t dir;
    bool exhausted, starved;
    uint8_t mode;            /* ps_stretch_mode */

    uint64_t ideal;          /* frame the time ratio is at, 32.32 */
    uint64_t pace;           /* advance of ideal per frame made, 32.32 */
    float pitch;

    /* Frames are numbered in playing order, modulo 2^32. */
    uint32_t head;           /* frames read */
    uint32_t kept;           /* of those, how many are in the ring */

    /* The segment being made. */
    uint32_t start;          /* its first frame */
    uint32_t n, length;      /* position in and length of it */
    uint32_t blend;          /* frames cross-faded from the one before */
    uint8_t tail, current, onward; /* which of the buffers is which */
    bool begun;
    bool priming;            /* the first buffers are not filled yet */

    /* The work of choosing the segment after it. */
    uint8_t phase;
    uint32_t target;         /* read up to here before choosing */
    uint32_t read_rate, budget, credit;
    uint32_t next_start, next_length, next_blend;
    uint32_t low, high, at, best;
    uint64_t least;

    /* Attack detector. */
    int32_t previous, energy, average;
    int32_t mixed, apart;    /* level of L + R, and of L and R */
    uint32_t loud, rearm, floor;
    uint32_t onsets[PS_STRETCH_ONSETS];
    uint8_t onset_count;
    bool has_loud, fired, has_floor;
    bool left_only, want_left; /* what the search looks at */

    uint8_t fade_left, silent;
    bool fading;

    uint32_t terms;          /* compared by the search, ever; for tests */

    int16_t ring[PS_STRETCH_RING][2];
    int16_t mono[PS_STRETCH_RING];       /* what the search looks at */
    int16_t match[PS_STRETCH_MATCH];     /* what it looks for */
    int16_t buffer[3][PS_STRETCH_HOP][2];

    ps_voice voice;          /* used by ps_stretch_render only */
    bool rendering;
} ps_stretch;

/* Sets the ratios, and a stereo source read from frame 0 with no end. */
void ps_stretch_init(ps_stretch *s, float time_ratio, float pitch_ratio);

/* Sets what to play instead: start, end, loop, mode, reverse and channels of
 * params. Call it between ps_stretch_init and the first frame. The range must
 * be playable, see ps_voice_playable. */
void ps_stretch_range(ps_stretch *s, const ps_voice_params *params);

/* TONAL after ps_stretch_init. Call it before the first frame. */
void ps_stretch_set_mode(ps_stretch *s, ps_stretch_mode mode);

/* Changes the ratios of a stretch that is playing. */
void ps_stretch_set(ps_stretch *s, float time_ratio, float pitch_ratio);

/* Adds one block of the result into out, at full level. Returns false once it
 * has finished. Pass the same source every time; its done() is not called. */
bool ps_stretch_render(ps_stretch *s, const ps_source *source, ps_block *out);

/* For a voice that does the pitch shift itself, at pitch_ratio times its own
 * rate: the stretched frames, one for each read, whatever frame is asked for.
 * done() passes on to the input's. After the end of a one-shot the frames are
 * silent, and ps_stretch_ended then turns true. */
ps_source ps_stretch_source(ps_stretch *s, const ps_source *input);
bool ps_stretch_ended(const ps_stretch *s);

#endif
