/* Dynamics. All three detect on the louder of the two sides and apply one
 * gain to both, so the stereo picture stays put. */
#include "fx_util.h"

#define CEILING 4.0f /* +12 dBFS: gain never lifts a peak past this */

static float ceiling_clip(float x) {
    return fx_clamp(x, -CEILING, CEILING);
}

static float louder(const ps_block *b, int i) {
    return fmaxf(fabsf(fx_in(b->l[i])), fabsf(fx_in(b->r[i])));
}

/* Release knob: 30 ms to 1 s. */
static float release_a(float v) {
    return fx_time_a(0.03f * fx_exp2(5.06f * v));
}

/* --- Compressor: threshold, ratio, release -------------------------------- */

/* Threshold 0 down to -40 dBFS (peak), ratio 1:1 to 16:1, attack 5 ms. Part
 * of the gain taken off above the threshold is given back. */
typedef struct {
    fx_params p;
    float env;
    fx_ramp thr, slope, makeup;
} compressor;

static void compressor_init(void *state, ps_q27 *delay) {
    compressor *s = state;
    (void)delay;
    memset(s, 0, sizeof *s);
    fx_params_init(&s->p);
}

static void compressor_process(void *state, ps_block *b, const ps_fx_ctx *ctx) {
    compressor *s = state;
    (void)ctx;
    bool first = fx_smooth(&s->p);
    float thr = -40.0f * s->p.cur[0];
    float slope = 1.0f - fx_exp2(-4.0f * s->p.cur[1]); /* 1 - 1/ratio */
    fx_ramp_to(&s->thr, thr, first);
    fx_ramp_to(&s->slope, slope, first);
    fx_ramp_to(&s->makeup, -0.35f * thr * slope, first);
    float up = fx_time_a(0.005f), down = release_a(s->p.cur[2]);
    for (int i = 0; i < PS_BLOCK; i++) {
        float env = fx_env(&s->env, louder(b, i), up, down);
        float over = FX_DB_PER_LOG2 * fx_log2(env + 1e-6f) - fx_next(&s->thr);
        float cut = over > 0.0f ? over * s->slope.v : 0.0f;
        fx_next(&s->slope);
        float g = fx_db_gain(fx_next(&s->makeup) - cut);
        b->l[i] = fx_out(ceiling_clip(g * fx_in(b->l[i])));
        b->r[i] = fx_out(ceiling_clip(g * fx_in(b->r[i])));
    }
}

const ps_fx_desc ps_fx_compressor = {
    "Compressor", PS_FX_DYNAMICS, 0, 0, 1, sizeof(compressor), 0,
    compressor_init, fx_set, compressor_process};

/* --- Sidechain ducker: depth, sensitivity, release ------------------------ */

/* Turns the signal down while ctx->sidechain is loud: by all of depth once
 * the key passes the threshold (-6 down to -30 dBFS), in proportion below it.
 * The envelope follows the key already limited to the threshold, so however
 * loud the key, the release starts from there.
 * With no sidechain the signal passes unchanged. */
typedef struct {
    fx_params p;
    float env;
    fx_ramp depth, inverse;
} ducker;

static void ducker_init(void *state, ps_q27 *delay) {
    ducker *s = state;
    (void)delay;
    memset(s, 0, sizeof *s);
    fx_params_init(&s->p);
}

static void ducker_process(void *state, ps_block *b, const ps_fx_ctx *ctx) {
    ducker *s = state;
    bool first = fx_smooth(&s->p);
    fx_ramp_to(&s->depth, s->p.cur[0], first);
    /* 1 / threshold */
    fx_ramp_to(&s->inverse, 2.0f * fx_exp2(4.0f * s->p.cur[1]), first);
    float up = fx_time_a(0.002f), down = release_a(s->p.cur[2]);
    for (int i = 0; i < PS_BLOCK; i++) {
        float key = ctx->sidechain ? louder(ctx->sidechain, i) : 0.0f;
        float reach = fx_clamp(key * fx_next(&s->inverse), 0.0f, 1.0f);
        float amount = fx_env(&s->env, reach, up, down);
        float g = 1.0f - fx_next(&s->depth) * amount;
        b->l[i] = fx_out(g * fx_in(b->l[i]));
        b->r[i] = fx_out(g * fx_in(b->r[i]));
    }
}

const ps_fx_desc ps_fx_ducker = {
    "Sidechain ducker", PS_FX_DYNAMICS, 0, 0, 1, sizeof(ducker), 0,
    ducker_init, fx_set, ducker_process};

/* --- Transient shaper: attack, sustain, level ----------------------------- */

/* Attack and sustain are -12 to +12 dB (flat at 0.5), level likewise. An
 * onset is where a 0.5 ms follower runs ahead of a 30 ms one; a tail is where
 * the level has dropped below its 200 ms memory. It works on the shape, not
 * the level, so quiet and loud hits are treated alike. */
typedef struct {
    fx_params p;
    float hold, fast, slow, memory, smooth;
    fx_ramp attack, sustain, level;
} transient;

static void transient_init(void *state, ps_q27 *delay) {
    transient *s = state;
    (void)delay;
    memset(s, 0, sizeof *s);
    fx_params_init(&s->p);
}

/* 0 for a level difference under 0.5 dB, 1 from 12.5 dB. */
static float amount(float a, float b) {
    float diff = FX_DB_PER_LOG2 * (fx_log2(a + 1e-4f) - fx_log2(b + 1e-4f));
    return fx_clamp((diff - 0.5f) * (1.0f / 12.0f), 0.0f, 1.0f);
}

static void transient_process(void *state, ps_block *b, const ps_fx_ctx *ctx) {
    transient *s = state;
    (void)ctx;
    bool first = fx_smooth(&s->p);
    fx_ramp_to(&s->attack, 24.0f * (s->p.cur[0] - 0.5f), first);
    fx_ramp_to(&s->sustain, 24.0f * (s->p.cur[1] - 0.5f), first);
    fx_ramp_to(&s->level, 24.0f * (s->p.cur[2] - 0.5f), first);
    float fall = fx_time_a(0.05f), quick = fx_time_a(0.0005f);
    float slow = fx_time_a(0.03f), long_fall = fx_time_a(0.2f);
    float glide = fx_time_a(0.001f);
    for (int i = 0; i < PS_BLOCK; i++) {
        float x = louder(b, i);
        s->hold = fx_flush(x > s->hold ? x : s->hold - fall * s->hold);
        fx_env(&s->fast, s->hold, quick, fall);
        fx_env(&s->slow, s->hold, slow, fall);
        fx_env(&s->memory, s->hold, 1.0f, long_fall);
        float db = fx_next(&s->attack) * amount(s->fast, s->slow) +
                   fx_next(&s->sustain) * amount(s->memory, s->hold);
        s->smooth = fx_flush(s->smooth + glide * (db - s->smooth));
        float g = fx_db_gain(s->smooth + fx_next(&s->level));
        b->l[i] = fx_out(ceiling_clip(g * fx_in(b->l[i])));
        b->r[i] = fx_out(ceiling_clip(g * fx_in(b->r[i])));
    }
}

const ps_fx_desc ps_fx_transient = {
    "Transient shaper", PS_FX_DYNAMICS, 0, 0, 1, sizeof(transient), 0,
    transient_init, fx_set, transient_process};
