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
 * stretch is built from segments of PS_STRETCH_HOP frames, each cross-faded
 * into the next. A segment starts within PS_STRETCH_SEARCH frames of where
 * the time ratio puts it, at the place whose waveform best continues the one
 * before; both channels of a stereo sample use the same place. A sharp
 * attack is never faded, skipped or repeated: the segments are placed so that
 * it plays straight through, up to 16 ms from its ideal time. Attacks closer
 * than PS_STRETCH_REARM frames to the one before get no such care. With both
 * ratios 1 the result is the sample itself.
 *
 * The end of a one-shot is always faded, over PS_STRETCH_FADE frames. A
 * segment is 8 ms, and the search reaches periods down to about 100 Hz.
 *
 * The source is read forward in playing order, each frame once, as a voice
 * reads it, at 1 / time_ratio frames per output sample (times the voice's own
 * rate). It is read in bursts, up to about 30 ms ahead. If a read fails, the
 * voice playing the result fades out and counts an underrun.
 *
 * Cost for one voice, worst case (both channels, rate times pitch of 2), in
 * multiply-accumulates per output sample: search 10368 per segment of 192
 * output samples = 54, cross-fade 8, the voice 12; 74 in all, and 592 for
 * eight voices (28 million a second). A search term is also one subtraction.
 * The attack detector adds one absolute difference per frame read, at most 4
 * per output sample. The search is not spread out: a voice does its 10368 in
 * one block.
 *
 * Fixed memory, no floating point for each sample. One stretched voice takes
 * about 10 KB (sizeof(ps_stretch)). */

#define PS_STRETCH_MIN 0.5f
#define PS_STRETCH_MAX 2.0f
#define PS_STRETCH_HOP 384    /* frames in a segment */
#define PS_STRETCH_SEARCH 256 /* either side of the ideal place */
#define PS_STRETCH_MATCH 256  /* frames compared */
#define PS_STRETCH_RING 2048  /* frames of the sample kept */
#define PS_STRETCH_REARM 4096
#define PS_STRETCH_FADE 96

/* The caller owns the storage. It must not move while in use. */
typedef struct {
    ps_source input;
    ps_voice_params order;   /* range, mode, reverse and channels */
    uint32_t total;          /* frames of a one-shot, else UINT32_MAX */
    uint32_t next;           /* next frame to read from the input */
    int8_t dir;
    bool exhausted, starved;

    uint64_t ideal;          /* frame the time ratio is at, 32.32 */
    uint64_t pace;           /* advance of ideal per frame made, 32.32 */
    float pitch;

    /* Frames are numbered in playing order, modulo 2^32. */
    uint32_t head;           /* frames read */
    uint32_t kept;           /* of those, how many are in the ring */
    uint32_t start;          /* first frame of the current segment */
    uint32_t n, length;      /* position in and length of the segment */
    uint8_t segment;         /* how the segment is made */

    /* Attack detector. */
    int32_t previous, energy, average;
    uint32_t loud, onset, rearm;
    bool has_loud, has_onset, fired;

    uint8_t fade_left, silent;
    bool fading;

    int16_t ring[PS_STRETCH_RING][2];
    int16_t tail[PS_STRETCH_HOP][2]; /* what the last segment leads on to */

    ps_voice voice;          /* used by ps_stretch_render only */
    bool rendering;
} ps_stretch;

/* Sets the ratios, and a stereo source read from frame 0 with no end. */
void ps_stretch_init(ps_stretch *s, float time_ratio, float pitch_ratio);

/* Sets what to play instead: start, end, loop, mode, reverse and channels of
 * params. Call it between ps_stretch_init and the first frame. The range must
 * be playable, see ps_voice_playable. */
void ps_stretch_range(ps_stretch *s, const ps_voice_params *params);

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
