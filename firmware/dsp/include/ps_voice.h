#ifndef PS_VOICE_H
#define PS_VOICE_H

#include <stdbool.h>
#include <stdint.h>

#include "ps_types.h"

/* Sample playback voice: four-point Hermite interpolation on a 32.32
 * position, with an integer-only per-sample path.
 *
 * Gain is level * velocity, both linear. Pan is a balance law: at the centre
 * both sides have unity gain, and panning turns the other side down linearly.
 *
 * end is exclusive. PS_LOOP and PS_PINGPONG need start <= loop < end; a
 * one-shot ignores loop. PS_LOOP plays start..end-1 and
 * then repeats loop..end-1; PS_PINGPONG plays start..end-1 and then bounces
 * between end-1 and loop without repeating the turning frames. Reversed, both
 * begin at end-1 and stay within loop..end-1; a reversed one-shot runs down
 * to start. A range or rate that cannot be played gives a finished, silent
 * voice.
 *
 * With declick set, a one-shot fades linearly to zero over its last
 * PS_VOICE_DECLICK output samples, or over all of them if it is shorter. A
 * release or steal that would end sooner still does. With declick and a
 * non-zero attack, a one-shot of PS_VOICE_DECLICK output samples or fewer is
 * silent, because the end fade starts from the attack's zero gain.
 *
 * ps_voice_start reads ahead: the source must have the first three frames in
 * playing order ready (fewer if the range is shorter), or the note is dropped
 * and counted as an underrun. */

#define PS_VOICE_FADE 240        /* steal and underrun fade, samples (5 ms) */
#define PS_VOICE_MIN_RELEASE 48  /* shortest release, samples (1 ms) */
#define PS_VOICE_DECLICK 48      /* one-shot end fade, samples (1 ms) */
#define PS_VOICE_MAX_RATE 64.0f  /* faster rates are limited to this */

/* Sample data. read() stores one frame, out[1] only for stereo, and returns
 * false if the data is not ready. done() is optional (NULL for none): the
 * pool calls it when it no longer needs the source; the voice never does.
 * speed() is optional too: the pool calls it when frames will be taken at a
 * different rate per output sample from the one the source was opened with. */
typedef struct {
    bool (*read)(void *ctx, uint32_t frame, int16_t out[2]);
    void *ctx;
    void (*done)(void *ctx);
    void (*speed)(void *ctx, float rate);
} ps_source;

typedef enum { PS_ONESHOT = 0, PS_LOOP, PS_PINGPONG } ps_play_mode;

typedef struct {
    uint32_t start, end, loop;  /* frames */
    float rate;                 /* source frames per output sample */
    float level, pan;           /* pan is -1 (left) to 1 (right) */
    float attack_s, release_s;  /* linear ramps, seconds */
    uint8_t mode;               /* ps_play_mode */
    uint8_t gate;               /* a one-shot ignores release unless set */
    uint8_t reverse;
    uint8_t declick;            /* fade out the end of a one-shot */
    uint8_t channels;           /* 1 or 2 */
    uint8_t bus;                /* for the mixer; the voice does not use it */
} ps_voice_params;

static inline bool ps_voice_looping(const ps_voice_params *p) {
    return p->mode == PS_LOOP || p->mode == PS_PINGPONG;
}

/* Whether the range and rate of params can be played. */
static inline bool ps_voice_playable(const ps_voice_params *p) {
    return p->end > p->start && p->rate > 0.0f &&
           !(ps_voice_looping(p) && (p->loop < p->start || p->loop >= p->end));
}

/* Moves *frame on to the next one in playing order; *dir is +1 or -1. Returns
 * false if a one-shot has no further frames. */
static inline bool ps_order_next(const ps_voice_params *p, uint32_t *frame,
                                 int8_t *dir) {
    uint32_t low = ps_voice_looping(p) ? p->loop : p->start;
    if (*dir > 0 ? *frame + 1 < p->end : *frame > low) {
        *frame += (uint32_t)*dir;
    } else if (p->mode == PS_LOOP) {
        *frame = *dir > 0 ? p->loop : p->end - 1;
    } else if (p->mode == PS_PINGPONG) {
        if (p->end - p->loop > 1) {
            *dir = (int8_t)-*dir;
            *frame += (uint32_t)*dir;
        } else {
            *frame = p->loop;
        }
    } else {
        return false;
    }
    return true;
}

/* The caller owns the storage. A zeroed voice is finished. Only underruns is
 * meant to be read from outside. */
typedef struct {
    uint32_t underruns;     /* 1 if this note ran out of data */

    ps_source source;
    ps_voice_params params;
    uint64_t step;          /* rate, 32.32 */
    uint32_t frac;          /* position between window[1] and window[2] */
    int16_t window[4][2];   /* frames around the position, oldest first */
    uint32_t next;          /* next source frame to fetch */
    int8_t dir;             /* +1 or -1 */
    bool exhausted;         /* a one-shot has no further frames */
    bool starved;           /* read() failed; no more reads */
    bool active;
    uint8_t pads;           /* frames past the end now in the window */
    ps_q27 gain_l, gain_r;
    int32_t env;            /* Q2.30 */
    int32_t env_step;       /* added to env each sample while ramping */
    uint32_t ramp_left;     /* samples left in the ramp, 0 when holding */
    bool fading;            /* the ramp ends the voice */
    uint64_t declick_in;    /* samples until the end fade starts */
    uint32_t declick_len;
    int32_t declick_factor;
} ps_voice;

void ps_voice_start(ps_voice *v, const ps_source *source,
                    const ps_voice_params *params, float velocity);

/* Changes the rate of a playing voice, from its present position. */
void ps_voice_set_rate(ps_voice *v, float rate);

/* Note off: fades over release_s. Ignored by a one-shot without gate. */
void ps_voice_release(ps_voice *v);

/* Fades out over 5 ms from the current gain. */
void ps_voice_steal(ps_voice *v);

/* Adds one block into mix. Returns false once the voice has finished. */
bool ps_voice_render(ps_voice *v, ps_block *mix);

#endif
