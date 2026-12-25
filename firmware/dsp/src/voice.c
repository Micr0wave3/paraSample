#include "ps_voice.h"

#include <float.h>
#include <string.h>

/* The position is window[1] + frac. The window is filled from a cursor that
 * walks the source in playing order, so reverse, loop and ping-pong are all
 * handled by the cursor, interpolation runs across loop points and turns, and
 * each frame played is read once. */

#define ENV_ONE (1 << 30)
#define MAX_RAMP_S 100.0f
#define MAX_GAIN 15.0f /* Q4.27 holds just under 16 */
#define END_PADS 3     /* window[1..3] are all past the end */

/* A ramp of n samples steps by env * RAMP_FACTOR(n) >> 30, which is env / n
 * without a division in the per-sample path. */
#define RAMP_FACTOR(n) (ENV_ONE / (int32_t)(n))

static bool looping(const ps_voice *v) {
    return ps_voice_looping(&v->params);
}

static void cursor_next(ps_voice *v) {
    if (!ps_order_next(&v->params, &v->next, &v->dir)) {
        v->exhausted = true;
    }
}

static inline int32_t scale_q30(int32_t x, int32_t factor) {
    return (int32_t)(((int64_t)x * factor) >> 30);
}

/* Ramps the gain to zero over `samples`, then finishes. factor is
 * RAMP_FACTOR(samples). A fade already running is only ever shortened. */
static void fade_out(ps_voice *v, uint32_t samples, int32_t factor) {
    if (v->fading && v->ramp_left <= samples) {
        return;
    }
    v->fading = true;
    v->ramp_left = samples;
    v->env_step = -scale_q30(v->env, factor);
}

static void count_pad(ps_voice *v) {
    if (v->pads < END_PADS) {
        v->pads++;
    }
}

/* Sets when the end fade of a one-shot starts and how long it is. The voice
 * sounds for every position below the end, ceil(length / step) samples. */
static void plan_declick(ps_voice *v) {
    uint64_t length = (uint64_t)(v->params.end - v->params.start) << 32;
    uint64_t total = (length - 1) / v->step + 1;
    v->declick_len =
        total < PS_VOICE_DECLICK ? (uint32_t)total : PS_VOICE_DECLICK;
    v->declick_factor = RAMP_FACTOR(v->declick_len);
    v->declick_in = total - v->declick_len;
}

/* Moves the window on by one frame. Past the end of a one-shot, or once the
 * source has failed, the newest frame is repeated. */
static void shift_in(ps_voice *v) {
    memmove(v->window[0], v->window[1], 3 * sizeof v->window[0]);
    if (v->starved) {
        return;
    }
    if (v->exhausted) {
        count_pad(v);
        return;
    }
    int16_t frame[2] = {0, 0};
    if (!v->source.read(v->source.ctx, v->next, frame)) {
        v->starved = true;
        v->underruns++;
        fade_out(v, PS_VOICE_FADE, RAMP_FACTOR(PS_VOICE_FADE));
        return;
    }
    v->window[3][0] = frame[0];
    v->window[3][1] = frame[1];
    cursor_next(v);
}

static void advance(ps_voice *v, uint32_t frames) {
    /* Frames that would pass straight through the window are not read. */
    for (; frames > 4 && !v->starved; frames--) {
        if (v->exhausted) {
            count_pad(v);
        } else {
            cursor_next(v);
        }
    }
    for (; frames > 0; frames--) {
        shift_in(v);
    }
}

static uint32_t ramp_samples(float seconds) {
    if (!(seconds > 0.0f)) {
        return 0;
    }
    if (seconds > MAX_RAMP_S) {
        seconds = MAX_RAMP_S;
    }
    return (uint32_t)(seconds * (float)PS_FS + 0.5f);
}

static ps_q27 gain_q27(float gain) {
    if (!(gain > 0.0f)) {
        return 0;
    }
    if (gain > MAX_GAIN) {
        gain = MAX_GAIN;
    }
    return (ps_q27)(gain * (float)PS_Q27_ONE);
}

static float clamp(float x, float low, float high) {
    return x < low ? low : x > high ? high : x;
}

static uint64_t step_of(float rate) {
    rate = rate < PS_VOICE_MAX_RATE ? rate : PS_VOICE_MAX_RATE;
    uint64_t step = (uint64_t)(rate * 4294967296.0f);
    return step == 0 ? 1 : step;
}

void ps_voice_set_rate(ps_voice *v, float rate) {
    if (!v->active || !(rate > 0.0f)) {
        return;
    }
    uint64_t step = step_of(rate);
    /* An end fade still to come is moved to the new end. The count of
     * samples left is a rounded-up one, so one is taken off: the fade may
     * then finish a few samples early, but never late, which would click. */
    if (v->declick_in < UINT64_MAX / 2) {
        uint64_t left = (v->declick_in + v->declick_len - 1) * v->step / step;
        v->declick_len = left < PS_VOICE_DECLICK ? (uint32_t)left
                                                 : PS_VOICE_DECLICK;
        if (v->declick_len == 0) {
            v->declick_len = 1;
        }
        v->declick_factor = RAMP_FACTOR(v->declick_len);
        v->declick_in = left > v->declick_len ? left - v->declick_len : 0;
    }
    v->step = step;
    v->params.rate = rate;
}

void ps_voice_start(ps_voice *v, const ps_source *source,
                    const ps_voice_params *params, float velocity) {
    memset(v, 0, sizeof *v);
    v->source = *source;
    v->params = *params;

    const ps_voice_params *p = &v->params;
    if (!ps_voice_playable(p) || !(p->rate <= FLT_MAX)) {
        return;
    }
    v->step = step_of(p->rate);

    v->declick_in = UINT64_MAX; /* never, unless planned */
    if (p->declick && !looping(v)) {
        plan_declick(v);
    }

    float gain = p->level * clamp(velocity, 0.0f, 1.0f);
    float pan = clamp(p->pan, -1.0f, 1.0f);
    v->gain_l = gain_q27(pan > 0.0f ? gain * (1.0f - pan) : gain);
    v->gain_r = gain_q27(pan < 0.0f ? gain * (1.0f + pan) : gain);

    uint32_t attack = ramp_samples(p->attack_s);
    if (attack > 0) {
        v->env_step = ENV_ONE / (int32_t)attack;
        v->ramp_left = attack;
    } else {
        v->env = ENV_ONE;
    }

    v->dir = p->reverse ? -1 : 1;
    v->next = p->reverse ? p->end - 1 : p->start;
    for (int i = 0; i < 3; i++) {
        shift_in(v);
    }
    if (v->starved) {
        return; /* nothing has sounded yet, so there is nothing to fade */
    }
    memcpy(v->window[0], v->window[1], sizeof v->window[0]);
    v->active = true;
}

void ps_voice_release(ps_voice *v) {
    if (!v->active || v->fading || (!looping(v) && !v->params.gate)) {
        return;
    }
    uint32_t samples = ramp_samples(v->params.release_s);
    if (samples < PS_VOICE_MIN_RELEASE) {
        samples = PS_VOICE_MIN_RELEASE;
    }
    fade_out(v, samples, RAMP_FACTOR(samples));
}

void ps_voice_steal(ps_voice *v) {
    if (v->active) {
        fade_out(v, PS_VOICE_FADE, RAMP_FACTOR(PS_VOICE_FADE));
    }
}

static inline int32_t mul_q31(int32_t a, int32_t b) {
    return (int32_t)(((int64_t)a * b) >> 31);
}

/* Four-point Hermite between window[1] and window[2], t in Q31, result in
 * Q4.27. The coefficients are twice the usual ones, hence 11 bits, not 12;
 * no step can overflow int32_t. At t = 0 the result is window[1] exactly. */
static inline ps_q27 hermite(const int16_t w[4][2], int ch, int32_t t) {
    int32_t y0 = w[0][ch], y1 = w[1][ch], y2 = w[2][ch], y3 = w[3][ch];
    int32_t c1 = (y2 - y0) * (1 << 11);
    int32_t c2 = (2 * y0 - 5 * y1 + 4 * y2 - y3) * (1 << 11);
    int32_t c3 = (y3 - y0 + 3 * (y1 - y2)) * (1 << 11);
    int32_t acc = mul_q31(c3, t) + c2;
    acc = mul_q31(acc, t) + c1;
    return mul_q31(acc, t) + y1 * (1 << 12);
}

bool ps_voice_render(ps_voice *v, ps_block *mix) {
    if (!v->active) {
        return false;
    }
    bool stereo = v->params.channels == 2;
    for (int i = 0; i < PS_BLOCK; i++) {
        if (v->declick_in-- == 0) {
            fade_out(v, v->declick_len, v->declick_factor);
        }
        int32_t t = (int32_t)(v->frac >> 1);
        ps_q27 left = hermite((const int16_t(*)[2])v->window, 0, t);
        ps_q27 right =
            stereo ? hermite((const int16_t(*)[2])v->window, 1, t) : left;
        mix->l[i] = ps_add(mix->l[i],
                           ps_mul(scale_q30(left, v->env), v->gain_l));
        mix->r[i] = ps_add(mix->r[i],
                           ps_mul(scale_q30(right, v->env), v->gain_r));

        if (v->ramp_left > 0) {
            v->env += v->env_step;
            if (--v->ramp_left == 0) {
                if (v->fading) {
                    v->active = false;
                    break;
                }
                v->env = ENV_ONE;
            }
        }

        uint64_t position = v->frac + v->step;
        v->frac = (uint32_t)position;
        uint32_t frames = (uint32_t)(position >> 32);
        if (frames > 0) {
            advance(v, frames);
            if (v->pads >= END_PADS) {
                v->active = false;
                break;
            }
        }
    }
    return v->active;
}
