#ifndef PS_FX_UTIL_H
#define PS_FX_UTIL_H

/* Building blocks shared by the effects. Private to src/fx. */

#include <math.h>
#include <stdint.h>
#include <string.h>

#include "ps_fx.h"

#define FX_PI 3.14159265f
#define FX_TWO_PI 6.28318531f
#define FX_FS ((float)PS_FS)

/* One-pole step per block for a 10 ms time constant: 1 - exp(-32 / 480). */
#define FX_SMOOTH 0.0645f

static inline float fx_clamp(float x, float lo, float hi) {
    return x < lo ? lo : x > hi ? hi : x;
}

static inline float fx_in(ps_q27 x) {
    return (float)x * (1.0f / (float)PS_Q27_ONE);
}

/* The largest magnitude on either side of a block, found in integers: that
 * costs less than converting every sample. */
static inline float fx_peak(const ps_block *b) {
    uint32_t most = 0;
    for (int i = 0; i < PS_BLOCK; i++) {
        uint32_t l = (uint32_t)b->l[i], r = (uint32_t)b->r[i];
        l = b->l[i] < 0 ? 0u - l : l;
        r = b->r[i] < 0 ? 0u - r : r;
        most = l > most ? l : most;
        most = r > most ? r : most;
    }
    return (float)most * (1.0f / (float)PS_Q27_ONE);
}

static inline ps_q27 fx_out(float y) {
    if (y != y) {
        return 0;
    }
    /* The largest float below 16, so the product fits int32. */
    y = fx_clamp(y, -15.999999f, 15.999999f);
    return (ps_q27)lrintf(y * (float)PS_Q27_ONE);
}

/* Flush tiny values, so that decaying feedback never reaches denormals. */
static inline float fx_flush(float x) {
    return fabsf(x) < 1e-18f ? 0.0f : x;
}

/* Parameters. Every effect state starts with one of these, so that one set
 * function serves all. */
typedef struct {
    float target[PS_FX_PARAMS], cur[PS_FX_PARAMS];
    uint32_t primed; /* a block has been processed */
} fx_params;

static inline void fx_params_init(fx_params *p) {
    for (int i = 0; i < PS_FX_PARAMS; i++) {
        p->target[i] = p->cur[i] = 0.5f;
    }
    p->primed = 0;
}

static inline void fx_set(void *state, int param, float value) {
    fx_params *p = state;
    if (param < 0 || param >= PS_FX_PARAMS) {
        return;
    }
    if (!(value > 0.0f)) {
        value = 0.0f;
    }
    p->target[param] = value > 1.0f ? 1.0f : value;
}

/* Moves the parameters on by one block. Returns true for the first block, on
 * which ramps must start at their targets. */
static inline bool fx_smooth(fx_params *p) {
    bool first = !p->primed;
    p->primed = 1;
    for (int i = 0; i < PS_FX_PARAMS; i++) {
        float d = p->target[i] - p->cur[i];
        if (first || fabsf(d) < 1e-4f) {
            p->cur[i] = p->target[i];
        } else {
            p->cur[i] += FX_SMOOTH * d;
        }
    }
    return first;
}

/* A derived value, moved linearly across each block. */
typedef struct {
    float v, step;
} fx_ramp;

static inline void fx_ramp_to(fx_ramp *r, float target, bool snap) {
    if (snap) {
        r->v = target;
        r->step = 0.0f;
    } else {
        r->step = (target - r->v) * (1.0f / PS_BLOCK);
    }
}

static inline float fx_next(fx_ramp *r) {
    r->v += r->step;
    return r->v;
}

/* exp2 and log2 to about 1e-4, without the math library. */
static inline float fx_exp2(float x) {
    x = fx_clamp(x, -120.0f, 120.0f);
    int32_t i = (int32_t)x;
    if ((float)i > x) {
        i--;
    }
    float f = x - (float)i;
    union { uint32_t u; float f; } s;
    s.u = (uint32_t)(i + 127) << 23;
    return s.f * (1.0f + f * (0.69583f + f * (0.22607f + f * 0.07810f)));
}

/* x > 0 */
static inline float fx_log2(float x) {
    union { float f; uint32_t u; } s = {x};
    float e = (float)((int32_t)(s.u >> 23) - 127);
    s.u = (s.u & 0x007FFFFFu) | 0x3F800000u;
    float m = s.f;
    return e - 2.786882f +
           m * (5.046875f + m * (-3.492500f + m * (1.593914f +
           m * (-0.405706f + m * 0.043427f))));
}

#define FX_DB_PER_LOG2 6.02059991f

static inline float fx_db_gain(float db) {
    return fx_exp2(db * (1.0f / FX_DB_PER_LOG2));
}

/* State variable filter, trapezoidal integration (A. Simper's form). It is
 * stable for every g > 0 and k > 0, including while they move. */
typedef struct {
    float ic1, ic2;
} fx_svf;

typedef struct {
    float k, a1, a2, a3;
} fx_svf_coef;

static inline float fx_svf_g(float hz) {
    return tanf(FX_PI * fx_clamp(hz, 10.0f, 0.45f * FX_FS) / FX_FS);
}

static inline fx_svf_coef fx_svf_make(float g, float k) {
    fx_svf_coef c;
    c.k = k;
    c.a1 = 1.0f / (1.0f + g * (g + k));
    c.a2 = g * c.a1;
    c.a3 = g * c.a2;
    return c;
}

/* Returns the band-pass; *low gets the low-pass. The high-pass is
 * x - k * band - low. */
static inline float fx_svf_run(fx_svf *s, const fx_svf_coef *c, float x,
                               float *low) {
    float v3 = x - s->ic2;
    float v1 = c->a1 * s->ic1 + c->a2 * v3;
    float v2 = s->ic2 + c->a2 * s->ic1 + c->a3 * v3;
    s->ic1 = fx_flush(2.0f * v1 - s->ic1);
    s->ic2 = fx_flush(2.0f * v2 - s->ic2);
    *low = v2;
    return v1;
}

/* Four poles without a peak (Butterworth), against aliasing; g from fx_svf_g. */
typedef struct {
    fx_svf_coef c[2];
} fx_lp4_coef;

static inline fx_lp4_coef fx_lp4_make(float g) {
    fx_lp4_coef c = {{fx_svf_make(g, 1.8477591f), fx_svf_make(g, 0.76536686f)}};
    return c;
}

static inline float fx_lp4_run(fx_svf s[2], const fx_lp4_coef *c, float x) {
    fx_svf_run(&s[0], &c->c[0], x, &x);
    fx_svf_run(&s[1], &c->c[1], x, &x);
    return x;
}

/* One-pole low-pass; a from fx_onepole_a. */
static inline float fx_lp(float *z, float a, float x) {
    *z = fx_flush(*z + a * (x - *z));
    return *z;
}

static inline float fx_onepole_a(float hz) {
    return 1.0f - fx_exp2(-FX_TWO_PI * 1.44269504f * hz / FX_FS);
}

/* The same for a time constant in seconds. */
static inline float fx_time_a(float seconds) {
    return 1.0f - fx_exp2(-1.44269504f / (seconds * FX_FS));
}

/* First-order DC blocker, corner near 8 Hz. */
typedef struct {
    float x, y;
} fx_dc;

static inline float fx_dcblock(fx_dc *s, float x) {
    float y = x - s->x + 0.999f * s->y;
    s->x = x;
    s->y = fx_flush(y);
    return y;
}

/* Envelope follower with separate rise and fall coefficients. */
static inline float fx_env(float *e, float x, float up, float down) {
    *e = fx_flush(*e + (x > *e ? up : down) * (x - *e));
    return *e;
}

/* Low-frequency oscillator: a 32-bit phase, one turn per cycle. */
static inline uint32_t fx_phase_step(float hz) {
    return (uint32_t)(fx_clamp(hz, 0.0f, 20000.0f) * (4294967296.0f / FX_FS));
}

/* sin(2 pi p) for a phase, to about 0.001. */
static inline float fx_sin(uint32_t phase) {
    float x = (float)(int32_t)phase * (1.0f / 2147483648.0f); /* -1..1 */
    float y = 4.0f * x * (1.0f - fabsf(x));
    return y * (0.775f + 0.225f * fabsf(y));
}

static inline float fx_bpm(const ps_fx_ctx *ctx) {
    float bpm = ctx->bpm;
    return bpm == bpm ? fx_clamp(bpm, 20.0f, 300.0f) : 120.0f;
}

static inline int fx_step_index(float v, int count) {
    int i = (int)(v * (float)count);
    return i >= count ? count - 1 : i;
}

/* Note lengths in beats for the tempo-synced rates, slow to fast; 0.5 picks
 * two beats. */
static inline float fx_lfo_beats(float v) {
    static const float beats[9] = {32.0f, 16.0f, 8.0f, 4.0f, 2.0f,
                                   1.0f,  0.5f,  0.25f, 0.125f};
    return beats[fx_step_index(v, 9)];
}

static inline uint32_t fx_beat_step(const ps_fx_ctx *ctx, float beats) {
    return fx_phase_step(fx_bpm(ctx) / (60.0f * beats));
}

/* The phase an oscillator of `period` beats has at the song position: it
 * starts a cycle at beat 0. period is a power of two. */
static inline uint32_t fx_song_phase(const ps_fx_ctx *ctx, float period) {
    /* 1.0 is a valid fraction: what a position just before a beat rounds to,
     * and the same place as the start of the next. */
    float f = ctx->beat_frac;
    if (!(f >= 0.0f && f <= 1.0f)) {
        f = 0.0f;
    }
    float t;
    if (period >= 1.0f) {
        t = ((float)(ctx->beat % (uint32_t)period) + f) / period;
    } else {
        t = f / period;
        t -= (float)(int)t;
    }
    return t < 1.0f ? (uint32_t)(t * 4294967296.0f) : 0u;
}

/* Fastest an oscillator is pulled onto the song: half a cycle in 100 ms. */
#define FX_PULL 447392

/* Holds an oscillator to the song while it runs. *phase is that of this
 * block's first frame; the result is the step per sample for this block. A
 * difference too large to set at once (the position jumped, or the song has
 * just started) is taken up gradually, so nothing clicks: the step is moved by
 * at most `most_pull`, which is no more than FX_PULL. */
static inline uint32_t fx_lock(uint32_t *phase, uint32_t step,
                               const ps_fx_ctx *ctx, float period, bool first,
                               int32_t most_pull) {
    if (!ctx->running) {
        return step;
    }
    uint32_t target = fx_song_phase(ctx, period);
    int32_t error = (int32_t)(target - *phase);
    if (first || (error > -(1 << 18) && error < (1 << 18))) {
        *phase = target;
        return step;
    }
    int32_t pull = error / (10 * PS_BLOCK);
    pull = pull > most_pull    ? most_pull
           : pull < -most_pull ? -most_pull
                               : pull;
    return step + (uint32_t)pull;
}

/* Noise, -1..1. */
static inline float fx_noise(uint32_t *s) {
    uint32_t x = *s;
    x ^= x << 13;
    x ^= x >> 17;
    x ^= x << 5;
    *s = x;
    return (float)(int32_t)x * (1.0f / 2147483648.0f);
}

/* Stereo delay line in the caller's memory; frames must be a power of two. */
typedef struct {
    ps_q27 *mem;
    uint32_t mask, pos;
} fx_delay;

static inline void fx_delay_init(fx_delay *d, ps_q27 *mem, uint32_t frames) {
    d->mem = mem;
    d->mask = frames - 1;
    d->pos = 0;
    memset(mem, 0, (size_t)frames * 2 * sizeof *mem);
}

/* Rounds toward zero, so that feedback through the line always dies away
 * instead of holding at one step. */
static inline ps_q27 fx_store(float y) {
    if (y != y) {
        return 0;
    }
    y = fx_clamp(y, -15.999999f, 15.999999f);
    return (ps_q27)(y * (float)PS_Q27_ONE);
}

static inline void fx_delay_write(fx_delay *d, float l, float r) {
    d->pos = (d->pos + 1) & d->mask;
    d->mem[2 * d->pos] = fx_store(l);
    d->mem[2 * d->pos + 1] = fx_store(r);
}

/* The value written `back` samples before the last one (linear between
 * samples), 0 <= back < frames - 1. */
static inline float fx_delay_read(const fx_delay *d, int ch, float back) {
    uint32_t i = (uint32_t)back;
    float f = back - (float)i;
    float a = fx_in(d->mem[2 * ((d->pos - i) & d->mask) + (uint32_t)ch]);
    float b = fx_in(d->mem[2 * ((d->pos - i - 1) & d->mask) + (uint32_t)ch]);
    return a + f * (b - a);
}

/* Between p1 (f = 0) and p2 (f = 1), through all four: Catmull-Rom. */
static inline float fx_cubic(float p0, float p1, float p2, float p3, float f) {
    float c1 = 0.5f * (p2 - p0);
    float c2 = p0 - 2.5f * p1 + 2.0f * p2 - 0.5f * p3;
    float c3 = 0.5f * (p3 - p0) + 1.5f * (p1 - p2);
    return p1 + f * (c1 + f * (c2 + f * c3));
}

/* The same through four samples (Catmull-Rom), which holds the level of high
 * notes far better while the delay moves; 1 <= back < frames - 2. */
static inline float fx_delay_cubic(const fx_delay *d, int ch, float back) {
    uint32_t i = (uint32_t)back;
    float f = back - (float)i;
    float p[4];
    for (int n = 0; n < 4; n++) {
        p[n] = fx_in(d->mem[2 * ((d->pos - i + 1u - (uint32_t)n) & d->mask) +
                            (uint32_t)ch]);
    }
    return fx_cubic(p[0], p[1], p[2], p[3], f);
}

/* Shapers with their antiderivatives, for anti-aliasing. */
typedef enum { FX_SOFT, FX_HARD } fx_shape;

/* Cubic soft clip: slope 1.5 at zero, flat from +/-1. */
static inline float fx_soft(float x) {
    return fabsf(x) < 1.0f ? x * (1.5f - 0.5f * x * x) : x > 0.0f ? 1.0f : -1.0f;
}

static inline float fx_shape_f(fx_shape s, float x) {
    return s == FX_SOFT ? fx_soft(x) : fx_clamp(x, -1.0f, 1.0f);
}

static inline float fx_shape_int(fx_shape s, float x) {
    float a = fabsf(x);
    if (s == FX_SOFT) {
        return a < 1.0f ? x * x * (0.75f - 0.125f * x * x) : a - 0.375f;
    }
    return a < 1.0f ? 0.5f * x * x : a - 0.5f;
}

/* Waveshaping at twice the sample rate, to keep aliases down.
 *
 * Up and down is a half-band FIR (31 taps, Kaiser window, beta 5): every
 * other coefficient is zero and the rest are symmetric, so each direction
 * takes FX_OS_K multiplies. At twice the rate the shaper also sees the point
 * halfway between two samples (linear), uses first-order antiderivative
 * anti-aliasing on each of those, and a [1 2 1] / 4 filter takes the result
 * back. With full-scale sines at full drive the worst alias below 20 kHz is
 * -47 dB or lower at 5 kHz and -41 dB or lower at 10 kHz. The pass band is
 * 0.6 dB down at 10 kHz, 1.2 at 15 kHz and 2.6 at 20 kHz. The result is late
 * by FX_OS_LATENCY samples. */
#define FX_OS_K 8
#define FX_OS_LATENCY 15

static const float fx_os_half[FX_OS_K] = {
    0.315921629f, -0.098148696f, 0.051000239f,  -0.029116891f,
    0.016499487f, -0.008764709f, 0.004100753f,  -0.001491813f};

/* Twice fx_os_half: the gain of 2 that upsampling needs, built in. */
static const float fx_os_up[FX_OS_K] = {
    0.631843258f, -0.196297392f, 0.102000478f,  -0.058233782f,
    0.032998974f, -0.017529418f, 0.008201506f,  -0.002983626f};

/* Histories, newest first, each stored twice so that none wraps in use. */
typedef struct {
    float up[4 * FX_OS_K];     /* input */
    float between[4 * FX_OS_K]; /* shaped samples between two inputs */
    float on[2 * FX_OS_K];      /* shaped samples on the inputs */
    float prev, last, last_int, tail;
    uint32_t up_pos, down_pos, on_pos;
} fx_os;

/* A shaper with its operating point: shape(x + at) - shape(at). */
typedef struct {
    float at, value, integral;
} fx_bias;

static inline fx_bias fx_bias_at(fx_shape shape, float at) {
    fx_bias b = {at, fx_shape_f(shape, at), fx_shape_int(shape, at)};
    return b;
}

/* One anti-aliased step of the shaper. last and last_int are taken from the
 * operating point, so that a zeroed state is silence. */
static inline float fx_os_shape(fx_os *s, fx_shape shape, const fx_bias *bias,
                                float v) {
    float integral = fx_shape_int(shape, v + bias->at) - bias->integral;
    float d = v - s->last;
    float y = fabsf(d) > 0.01f
                  ? (integral - s->last_int) / d
                  : fx_shape_f(shape, 0.5f * (v + s->last) + bias->at);
    s->last = v;
    s->last_int = integral;
    return y - bias->value;
}

/* The next sample at twice the rate; returns the decimator's output there. */
static inline float fx_os_twice(fx_os *s, fx_shape shape, const fx_bias *bias,
                                float v) {
    /* v is not limited: clipping it would move the zero crossings of a loud
     * input and alias, and its largest, a few thousand, is harmless. */
    float a = fx_os_shape(s, shape, bias, 0.5f * (s->prev + v));
    float b = fx_os_shape(s, shape, bias, v);
    s->prev = v;
    float y = 0.25f * (s->tail + b) + 0.5f * a;
    s->tail = b;
    return y;
}

/* One sample through the shaper with gain pre in front of it. */
static inline float fx_os_run(fx_os *s, fx_shape shape, const fx_bias *bias,
                              float x, float pre) {
    const uint32_t up_len = 2 * FX_OS_K;
    s->up_pos = s->up_pos ? s->up_pos - 1 : up_len - 1;
    s->up[s->up_pos] = s->up[s->up_pos + up_len] = x * pre;
    const float *in = &s->up[s->up_pos];
    float mid = fx_os_up[0] * (in[FX_OS_K - 1] + in[FX_OS_K]);
    for (int j = 1; j < FX_OS_K; j++) {
        mid += fx_os_up[j] * (in[FX_OS_K - 1 - j] + in[FX_OS_K + j]);
    }
    float on = fx_os_twice(s, shape, bias, in[FX_OS_K]);
    float between = fx_os_twice(s, shape, bias, mid);

    s->on_pos = s->on_pos ? s->on_pos - 1 : FX_OS_K - 1;
    s->on[s->on_pos] = s->on[s->on_pos + FX_OS_K] = on;
    s->down_pos = s->down_pos ? s->down_pos - 1 : up_len - 1;
    s->between[s->down_pos] = s->between[s->down_pos + up_len] = between;
    const float *odd = &s->between[s->down_pos];
    float out = 0.5f * s->on[s->on_pos + FX_OS_K - 1];
    for (int j = 0; j < FX_OS_K; j++) {
        out += fx_os_half[j] * (odd[FX_OS_K - 1 - j] + odd[FX_OS_K + j]);
    }
    return out;
}

/* Stereo dry path delayed to match fx_os_run. */
typedef struct {
    float l[FX_OS_LATENCY], r[FX_OS_LATENCY];
    uint32_t pos;
} fx_dry;

static inline void fx_dry_run(fx_dry *d, float *l, float *r) {
    float ol = d->l[d->pos], orr = d->r[d->pos];
    d->l[d->pos] = *l;
    d->r[d->pos] = *r;
    d->pos = d->pos + 1 < FX_OS_LATENCY ? d->pos + 1 : 0;
    *l = ol;
    *r = orr;
}

/* The taper of the drive knobs that reach far: gentle over the lower half,
 * and the same at both ends. A fixed make-up gain cannot hold the level of
 * unlike material within a few dB once everything is clipped flat, so the
 * default, 0.5, sits where the shaper still leaves them some difference. */
static inline float fx_drive_taper(float v) {
    return v * v;
}

/* Gain that keeps the level about right after a shaper driven by `pre`, for
 * programme around `level`: unity for small signals, and back down from the
 * shaper's ceiling to the level once it saturates. It depends on the drive
 * alone and never on the input, so a fading note is held. */
static inline float fx_drive_comp(float pre, float level) {
    float s = pre * level;
    return sqrtf(1.0f + s * s) / pre;
}

/* The level for the effects that can be driven hard (both pedals and Filter +
 * drive): programme peaking near -3 dBFS (test_fx_loud). Quieter material
 * comes out louder than it went in. */
#define FX_HOT 0.14f

/* The level for the gently driven ones: programme near -18 dBFS RMS. */
#define FX_NOMINAL 0.126f

/* Level of (1 - m) dry + m wet, when the two are unrelated, kept at unity. */
static inline float fx_mix_norm(float m) {
    return 1.0f / sqrtf((1.0f - m) * (1.0f - m) + m * m);
}

/* The descriptors, defined by the group files. */
#define FX_DECLARE(x) extern const ps_fx_desc x
FX_DECLARE(ps_fx_filter_drive);
FX_DECLARE(ps_fx_morph_filter);
FX_DECLARE(ps_fx_isolator);
FX_DECLARE(ps_fx_eq3);
FX_DECLARE(ps_fx_wah);
FX_DECLARE(ps_fx_overdrive);
FX_DECLARE(ps_fx_distortion);
FX_DECLARE(ps_fx_saturator);
FX_DECLARE(ps_fx_bit_crusher);
FX_DECLARE(ps_fx_lofi);
FX_DECLARE(ps_fx_vinyl_a);
FX_DECLARE(ps_fx_vinyl_b);
FX_DECLARE(ps_fx_cassette);
FX_DECLARE(ps_fx_compressor);
FX_DECLARE(ps_fx_ducker);
FX_DECLARE(ps_fx_transient);
FX_DECLARE(ps_fx_chorus);
FX_DECLARE(ps_fx_vintage_chorus);
FX_DECLARE(ps_fx_flanger);
FX_DECLARE(ps_fx_phaser);
FX_DECLARE(ps_fx_tremolo);
FX_DECLARE(ps_fx_slicer);
FX_DECLARE(ps_fx_ring_mod);
FX_DECLARE(ps_fx_sync_delay);
FX_DECLARE(ps_fx_tape_echo);
FX_DECLARE(ps_fx_control_delay);
FX_DECLARE(ps_fx_pattern_delay);
FX_DECLARE(ps_fx_reverse_delay);
FX_DECLARE(ps_fx_cloud_delay);
FX_DECLARE(ps_fx_room);
FX_DECLARE(ps_fx_plate);
FX_DECLARE(ps_fx_shimmer);
FX_DECLARE(ps_fx_resonator);
FX_DECLARE(ps_fx_chord_resonator);
FX_DECLARE(ps_fx_pitch_shifter);
FX_DECLARE(ps_fx_loop_roll);
FX_DECLARE(ps_fx_scatter);
FX_DECLARE(ps_fx_tape_stop);
FX_DECLARE(ps_fx_downer);
FX_DECLARE(ps_fx_back_spin);
FX_DECLARE(ps_fx_gate_stutter);

#endif
