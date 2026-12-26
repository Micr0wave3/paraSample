/* Modulation effects. Rates are note lengths at the tempo, held to the song
 * position while it runs (see ps_fx.h); each effect states how its two sides
 * are phased. While the song is stopped the oscillators run free. */
#include "fx_util.h"

#define QUARTER 0x40000000u
#define LINE_FRAMES 1024 /* 21 ms */

typedef struct {
    fx_params p;
    fx_delay line;
    uint32_t phase;
    fx_ramp depth, third, gain; /* gain: of the sum */
    fx_svf lp[2];
    float ap_z[2][6], ap_last[2];
    float reach; /* largest sweep at this rate, smoothed */
    fx_ramp ap_a[2];
} mod;

static void mod_init(void *state, ps_q27 *delay) {
    mod *s = state;
    (void)delay;
    memset(s, 0, sizeof *s);
    fx_params_init(&s->p);
}

static void line_init(void *state, ps_q27 *delay) {
    mod_init(state, delay);
    mod *s = state;
    fx_delay_init(&s->line, delay, LINE_FRAMES);
}

/* The common knobs: rate, depth and a third one. A sweep of a given width
 * moves the pitch more the faster it goes, so the width is limited to `most`,
 * or to `by_hz` divided by the rate if that is less: the depth knob then
 * covers what is left. The ramp `depth` is the width to use. */
static uint32_t mod_begin(mod *s, const ps_fx_ctx *ctx, float third_scale,
                          float most, float by_hz) {
    bool first = fx_smooth(&s->p);
    float beats = fx_lfo_beats(s->p.cur[0]);
    float hz = fx_bpm(ctx) / (60.0f * beats);
    float reach = fmaxf(by_hz / most, hz); /* never divides by less */
    reach = by_hz / reach;
    s->reach = first ? reach : s->reach + FX_SMOOTH * (reach - s->reach);
    fx_ramp_to(&s->depth, s->p.cur[1] * s->reach, first);
    fx_ramp_to(&s->third, third_scale * s->p.cur[2], first);
    /* Catching up with the song is a sweep too: it adds at most half of the
     * rate at which this width reaches the full swing. */
    float pull = 0.5f * by_hz / s->reach * (4294967296.0f / FX_FS);
    pull = fx_clamp(pull, 0.0f, (float)FX_PULL);
    return fx_lock(&s->phase, fx_beat_step(ctx, beats), ctx, beats, first,
                   (int32_t)pull);
}

/* --- Chorus: rate, depth, mix ---------------------------------------------- */

/* In the chorus, vintage chorus, flanger and phaser the pitch swing stays
 * under about 50 cents at half depth and 100 at full, at any rate and tempo:
 * above the rate where the full width would exceed that, the width shrinks as
 * one over the rate. */

/* One voice a side, 12 ms moved by up to 6 ms with a sine; the right side is
 * a quarter of a cycle behind. */
static void chorus_process(void *state, ps_block *b, const ps_fx_ctx *ctx) {
    mod *s = state;
    bool first = !s->p.primed;
    uint32_t step = mod_begin(s, ctx, 1.0f, 288.0f, 422.0f);
    fx_ramp_to(&s->gain, fx_mix_norm(s->p.cur[2]), first);
    for (int i = 0; i < PS_BLOCK; i++) {
        float x[2] = {fx_in(b->l[i]), fx_in(b->r[i])};
        fx_delay_write(&s->line, x[0], x[1]);
        float depth = fx_next(&s->depth), mix = fx_next(&s->third);
        float norm = fx_next(&s->gain);
        for (int ch = 0; ch < 2; ch++) {
            float back = 576.0f +
                         depth * fx_sin(s->phase - (uint32_t)ch * QUARTER);
            float wet = fx_delay_cubic(&s->line, ch, back);
            x[ch] = norm * (x[ch] + mix * (wet - x[ch]));
        }
        b->l[i] = fx_out(x[0]);
        b->r[i] = fx_out(x[1]);
        s->phase += step;
    }
}

/* Triangle, 0 at phase 0 and 1 a quarter later. */
static float triangle(uint32_t phase) {
    float p = (float)(phase + QUARTER) * (1.0f / 4294967296.0f);
    return 1.0f - 4.0f * fabsf(p - 0.5f);
}

/* Vintage chorus: a bucket-brigade sound. Band limited to 7 kHz, 9 ms moved
 * by up to 4 ms with a triangle, the two sides moving opposite ways. */
static void vintage_process(void *state, ps_block *b, const ps_fx_ctx *ctx) {
    mod *s = state;
    bool first = !s->p.primed;
    uint32_t step = mod_begin(s, ctx, 1.0f, 192.0f, 663.0f);
    fx_ramp_to(&s->gain, fx_mix_norm(s->p.cur[2]), first);
    fx_svf_coef c = fx_svf_make(fx_svf_g(7000.0f), 1.41421356f);
    for (int i = 0; i < PS_BLOCK; i++) {
        float x[2] = {fx_in(b->l[i]), fx_in(b->r[i])};
        float band[2];
        for (int ch = 0; ch < 2; ch++) {
            fx_svf_run(&s->lp[ch], &c, x[ch], &band[ch]);
        }
        fx_delay_write(&s->line, band[0], band[1]);
        float sweep = fx_next(&s->depth) * triangle(s->phase);
        float mix = fx_next(&s->third), norm = fx_next(&s->gain);
        for (int ch = 0; ch < 2; ch++) {
            float back = 432.0f + (ch ? -sweep : sweep);
            float wet = fx_delay_cubic(&s->line, ch, back);
            x[ch] = norm * (x[ch] + mix * (wet - x[ch]));
        }
        b->l[i] = fx_out(x[0]);
        b->r[i] = fx_out(x[1]);
        s->phase += step;
    }
}

/* Level of an even mix whose wet side has feedback fb. */
static float feedback_gain(float fb) {
    return 0.66f * sqrtf(1.0f - fb * fb);
}

/* Flanger: rate, depth, feedback. A comb around 1 ms, swept by up to 2.6
 * octaves each way, mixed evenly with the input; right a quarter cycle ahead. */
static void flanger_process(void *state, ps_block *b, const ps_fx_ctx *ctx) {
    mod *s = state;
    bool first = !s->p.primed;
    uint32_t step = mod_begin(s, ctx, 0.9f, 2.6f, 4.9f);
    fx_ramp_to(&s->gain, feedback_gain(0.9f * s->p.cur[2]), first);
    for (int i = 0; i < PS_BLOCK; i++) {
        float x[2] = {fx_in(b->l[i]), fx_in(b->r[i])};
        float depth = fx_next(&s->depth), fb = fx_next(&s->third);
        float gain = fx_next(&s->gain);
        float wet[2];
        for (int ch = 0; ch < 2; ch++) {
            float back = 48.0f * fx_exp2(depth * fx_sin(s->phase +
                                                        (uint32_t)ch * QUARTER));
            /* The line holds up to the previous sample here. */
            wet[ch] = fx_delay_cubic(&s->line, ch, back - 1.0f);
        }
        fx_delay_write(&s->line, x[0] + fb * wet[0], x[1] + fb * wet[1]);
        b->l[i] = fx_out(gain * (x[0] + wet[0]));
        b->r[i] = fx_out(gain * (x[1] + wet[1]));
        s->phase += step;
    }
}

/* Phaser: rate, depth, feedback. Six all-pass stages around 1 kHz (notches
 * near 270 Hz, 1 kHz and 3.7 kHz at rest), swept by up to 2.5 octaves each
 * way, mixed evenly with the input; right a quarter cycle ahead. */
static void phaser_process(void *state, ps_block *b, const ps_fx_ctx *ctx) {
    mod *s = state;
    bool first = !s->p.primed;
    uint32_t step = mod_begin(s, ctx, 0.8f, 2.5f, 24.0f);
    /* The coefficient is set for the end of the block and ramped to it; any
     * value between two of them is inside -1..1 and so stable. */
    uint32_t end = s->phase + step * PS_BLOCK;
    for (int ch = 0; ch < 2; ch++) {
        float sweep = s->p.cur[1] * s->reach * fx_sin(end + (uint32_t)ch * QUARTER);
        float t = fx_svf_g(1000.0f * fx_exp2(sweep));
        fx_ramp_to(&s->ap_a[ch], (t - 1.0f) / (t + 1.0f), first);
    }
    s->phase = end;
    fx_ramp_to(&s->gain, feedback_gain(0.8f * s->p.cur[2]), first);
    for (int i = 0; i < PS_BLOCK; i++) {
        float fb = fx_next(&s->third);
        float gain = fx_next(&s->gain);
        ps_q27 *io[2] = {&b->l[i], &b->r[i]};
        for (int ch = 0; ch < 2; ch++) {
            float x = fx_in(*io[ch]), a = fx_next(&s->ap_a[ch]);
            float y = x + fb * s->ap_last[ch];
            for (int n = 0; n < 6; n++) {
                float out = a * y + s->ap_z[ch][n];
                s->ap_z[ch][n] = fx_flush(y - a * out);
                y = out;
            }
            s->ap_last[ch] = y;
            *io[ch] = fx_out(gain * (x + y));
        }
    }
}

/* Tremolo/pan: rate, depth, shape. A sine on the volume. Shape sets how far
 * the right side is behind: 0 none (tremolo), 1 half a cycle (auto-pan). */
static void tremolo_process(void *state, ps_block *b, const ps_fx_ctx *ctx) {
    mod *s = state;
    bool first = !s->p.primed;
    /* half a turn; the depth of a volume sweep needs no limit */
    uint32_t step = mod_begin(s, ctx, 2147483648.0f, 1.0f, 1e6f);
    float half = 1.0f - 0.5f * s->p.cur[1];
    fx_ramp_to(&s->gain, 1.0f / sqrtf(half * half +
                                      0.125f * s->p.cur[1] * s->p.cur[1]),
               first);
    for (int i = 0; i < PS_BLOCK; i++) {
        float d = fx_next(&s->depth);
        uint32_t offset = (uint32_t)fx_next(&s->third);
        float norm = fx_next(&s->gain);
        float gl = 1.0f - d * (0.5f + 0.5f * fx_sin(s->phase));
        float gr = 1.0f - d * (0.5f + 0.5f * fx_sin(s->phase - offset));
        b->l[i] = fx_out(norm * gl * fx_in(b->l[i]));
        b->r[i] = fx_out(norm * gr * fx_in(b->r[i]));
        s->phase += step;
    }
}

const ps_fx_desc ps_fx_chorus = {
    "Chorus", PS_FX_MODULATION, 0, 1, 1, sizeof(mod), LINE_FRAMES,
    line_init, fx_set, chorus_process};
const ps_fx_desc ps_fx_vintage_chorus = {
    "Vintage chorus", PS_FX_MODULATION, 0, 0, 1, sizeof(mod), LINE_FRAMES,
    line_init, fx_set, vintage_process};
const ps_fx_desc ps_fx_flanger = {
    "Flanger", PS_FX_MODULATION, 0, 1, 1, sizeof(mod), LINE_FRAMES,
    line_init, fx_set, flanger_process};
const ps_fx_desc ps_fx_phaser = {
    "Phaser", PS_FX_MODULATION, 0, 1, 1, sizeof(mod), 0,
    mod_init, fx_set, phaser_process};
const ps_fx_desc ps_fx_tremolo = {
    "Tremolo/pan", PS_FX_MODULATION, 0, 1, 1, sizeof(mod), 0,
    mod_init, fx_set, tremolo_process};

/* --- Slicer: rate, pattern, depth ----------------------------------------- */

/* An eight-step gate on both sides alike. Steps are a beat, an eighth, a
 * sixteenth or a thirty-second note; each edge is a 5 ms raised cosine that
 * starts on its step. While the song runs the first step falls on the beat. */
static const uint8_t slicer_patterns[8] = {
    0x55, /* x.x.x.x. */
    0x5B, /* xx.xx.x. */
    0x49, /* x..x..x. */
    0x77, /* xxx.xxx. */
    0xAD, /* x.xx.x.x */
    0x51, /* x...x.x. */
    0xAF, /* xxxx.x.x */
    0x69, /* x..x.xx. */
};

#define SLICER_EDGE (1.0f / 240.0f) /* 5 ms */

typedef struct {
    fx_params p;
    uint32_t phase; /* one turn is the eight steps */
    float gate;     /* 0 shut .. 1 open, before shaping */
    fx_ramp depth, norm;
} slicer;

static void slicer_init(void *state, ps_q27 *delay) {
    slicer *s = state;
    (void)delay;
    memset(s, 0, sizeof *s);
    fx_params_init(&s->p);
    s->gate = 1.0f;
}

static void slicer_process(void *state, ps_block *b, const ps_fx_ctx *ctx) {
    slicer *s = state;
    bool first = fx_smooth(&s->p);
    float beats = fx_exp2(-(float)fx_step_index(s->p.cur[0], 4));
    uint32_t step = fx_beat_step(ctx, 8.0f * beats);
    if (ctx->running) {
        /* The gate's own edges make a jump of position harmless. */
        s->phase = fx_song_phase(ctx, 8.0f * beats);
    }
    unsigned pattern = slicer_patterns[fx_step_index(s->p.cur[1], 8)];
    float depth = s->p.cur[2], on = 0.0f;
    for (int i = 0; i < 8; i++) {
        on += (float)((pattern >> i) & 1u);
    }
    float power = (on + (8.0f - on) * (1.0f - depth) * (1.0f - depth)) / 8.0f;
    fx_ramp_to(&s->depth, depth, first);
    fx_ramp_to(&s->norm, 1.0f / sqrtf(power), first);
    for (int i = 0; i < PS_BLOCK; i++) {
        float open = (float)((pattern >> (s->phase >> 29)) & 1u);
        s->phase += step;
        /* Towards open or shut, and at rest once there. */
        s->gate += fx_clamp(open - s->gate, -SLICER_EDGE, SLICER_EDGE);
        /* sin^2 of up to a quarter turn: a raised cosine */
        float shape = fx_sin((uint32_t)(s->gate * (float)QUARTER));
        float g = fx_next(&s->norm) *
                  (1.0f - fx_next(&s->depth) * (1.0f - shape * shape));
        b->l[i] = fx_out(g * fx_in(b->l[i]));
        b->r[i] = fx_out(g * fx_in(b->r[i]));
    }
}

const ps_fx_desc ps_fx_slicer = {
    "Slicer", PS_FX_MODULATION, 0, 0, 1, sizeof(slicer), 0,
    slicer_init, fx_set, slicer_process};

/* --- Ring modulator: frequency, sweep, mix --------------------------------- */

/* A sine carrier from 20 Hz to 5 kHz, the same on both sides; sweep moves it
 * by up to two octaves each way, once a bar. */
typedef struct {
    fx_params p;
    uint32_t carrier, lfo;
    fx_ramp hz, mix, norm;
} ring;

static void ring_init(void *state, ps_q27 *delay) {
    ring *s = state;
    (void)delay;
    memset(s, 0, sizeof *s);
    fx_params_init(&s->p);
}

static void ring_process(void *state, ps_block *b, const ps_fx_ctx *ctx) {
    ring *s = state;
    bool first = fx_smooth(&s->p);
    uint32_t step = fx_lock(&s->lfo, fx_beat_step(ctx, 4.0f), ctx, 4.0f, first,
                            FX_PULL);
    /* The frequency is set for the end of the block and ramped to it. */
    s->lfo += step * PS_BLOCK;
    float hz = 20.0f * fx_exp2(7.966f * s->p.cur[0] + /* log2(250) */
                               2.0f * s->p.cur[1] * fx_sin(s->lfo));
    fx_ramp_to(&s->hz, hz, first);
    fx_ramp_to(&s->mix, s->p.cur[2], first);
    fx_ramp_to(&s->norm, fx_mix_norm(s->p.cur[2]), first);
    for (int i = 0; i < PS_BLOCK; i++) {
        s->carrier += fx_phase_step(fx_next(&s->hz));
        float c = 1.41421356f * fx_sin(s->carrier);
        float mix = fx_next(&s->mix);
        float g = fx_next(&s->norm) * (1.0f - mix + mix * c);
        b->l[i] = fx_out(g * fx_in(b->l[i]));
        b->r[i] = fx_out(g * fx_in(b->r[i]));
    }
}

const ps_fx_desc ps_fx_ring_mod = {
    "Ring modulator", PS_FX_MODULATION, 0, 0, 1, sizeof(ring), 0,
    ring_init, fx_set, ring_process};
