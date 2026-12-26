/* Drive and lo-fi effects. Every shaper that can be driven hard runs through
 * fx_os_run, which states its aliases and pass band. */
#include "fx_util.h"

/* --- Overdrive, distortion, saturator ------------------------------------ */

typedef struct {
    fx_params p;
    fx_os os[2];
    fx_dry dry;
    float hp[2], lp[2];
    fx_dc dc[2];
    fx_ramp pre, tone, out, comp;
    float hp_a;
} drive;

static void drive_init(void *state, ps_q27 *delay) {
    drive *s = state;
    (void)delay;
    memset(s, 0, sizeof *s);
    fx_params_init(&s->p);
    s->hp_a = fx_onepole_a(120.0f);
}

/* Tone knob of the two pedals: low-pass from 800 Hz to 17 kHz. */
static float tone_a(float v) {
    return fx_onepole_a(800.0f * fx_exp2(4.4f * v));
}

/* Level knob: silent at 0, matched at 0.5, +12 dB at 1. */
static float level_gain(float v) {
    return 4.0f * v * v;
}

/* Drive, tone, level. The overdrive is soft and lopsided, with less bass into
 * the shaper; the distortion clips hard and much further. */
static void pedal_process(drive *s, ps_block *b, bool first, fx_shape shape,
                          float pre, float comp, float bias, float cut_bass) {
    fx_ramp_to(&s->pre, pre, first);
    fx_ramp_to(&s->tone, tone_a(s->p.cur[1]), first);
    fx_ramp_to(&s->out, comp * level_gain(s->p.cur[2]), first);
    const fx_bias at = fx_bias_at(shape, bias);
    for (int i = 0; i < PS_BLOCK; i++) {
        float g = fx_next(&s->pre), a = fx_next(&s->tone);
        float out = fx_next(&s->out);
        ps_q27 *io[2] = {&b->l[i], &b->r[i]};
        for (int ch = 0; ch < 2; ch++) {
            float x = fx_in(*io[ch]);
            x -= cut_bass * fx_lp(&s->hp[ch], s->hp_a, x);
            float y = fx_os_run(&s->os[ch], shape, &at, x, g);
            y = fx_dcblock(&s->dc[ch], y);
            *io[ch] = fx_out(out * fx_lp(&s->lp[ch], a, y));
        }
    }
}

static void overdrive_process(void *state, ps_block *b, const ps_fx_ctx *ctx) {
    drive *s = state;
    (void)ctx;
    bool first = fx_smooth(&s->p);
    float pre = fx_exp2(6.0f * fx_drive_taper(s->p.cur[0])); /* 1 to 64 */
    pedal_process(s, b, first, FX_SOFT, pre,
                  1.56f * fx_drive_comp(1.5f * pre, FX_HOT),
                  0.2f, 0.7f);
}

static void distortion_process(void *state, ps_block *b, const ps_fx_ctx *ctx) {
    drive *s = state;
    (void)ctx;
    bool first = fx_smooth(&s->p);
    /* 2 to 200 */
    float pre = 2.0f * fx_exp2(6.644f * fx_drive_taper(s->p.cur[0]));
    pedal_process(s, b, first, FX_HARD, pre,
                  1.35f * fx_drive_comp(pre, FX_HOT), 0.0f, 0.5f);
}

/* Drive, tone, mix. Gentle and symmetrical; mix blends with the dry signal,
 * which is delayed to match. */
static void saturator_process(void *state, ps_block *b, const ps_fx_ctx *ctx) {
    drive *s = state;
    (void)ctx;
    bool first = fx_smooth(&s->p);
    const fx_bias bias = fx_bias_at(FX_SOFT, 0.0f);
    float pre = 0.5f * fx_exp2(4.0f * s->p.cur[0]); /* 0.5 to 8 */
    fx_ramp_to(&s->pre, pre, first);
    fx_ramp_to(&s->tone, fx_onepole_a(1500.0f * fx_exp2(3.66f * s->p.cur[1])),
               first);
    fx_ramp_to(&s->out, s->p.cur[2], first);
    fx_ramp_to(&s->comp, fx_drive_comp(1.5f * pre, FX_NOMINAL), first);
    for (int i = 0; i < PS_BLOCK; i++) {
        float g = fx_next(&s->pre), a = fx_next(&s->tone);
        float mix = fx_next(&s->out), comp = fx_next(&s->comp);
        float x[2] = {fx_in(b->l[i]), fx_in(b->r[i])};
        float wet[2];
        for (int ch = 0; ch < 2; ch++) {
            float y = fx_os_run(&s->os[ch], FX_SOFT, &bias, x[ch], g);
            wet[ch] = comp * fx_lp(&s->lp[ch], a, y);
        }
        fx_dry_run(&s->dry, &x[0], &x[1]);
        b->l[i] = fx_out((1.0f - mix) * x[0] + mix * wet[0]);
        b->r[i] = fx_out((1.0f - mix) * x[1] + mix * wet[1]);
    }
}

const ps_fx_desc ps_fx_overdrive = {
    "Overdrive", PS_FX_DRIVE, 0, 1, 1, sizeof(drive), 0,
    drive_init, fx_set, overdrive_process};
const ps_fx_desc ps_fx_distortion = {
    "Distortion", PS_FX_DRIVE, 0, 0, 1, sizeof(drive), 0,
    drive_init, fx_set, distortion_process};
const ps_fx_desc ps_fx_saturator = {
    "Saturator", PS_FX_DRIVE, 0, 0, 1, sizeof(drive), 0,
    drive_init, fx_set, saturator_process};

/* --- Sample and hold, for the bit crusher and lo-fi ----------------------- */

typedef struct {
    float count, held[2];
} holder;

/* Takes a new sample every `period` samples and rounds it to the step. */
static void sample_and_hold(holder *h, float period, float step, float x[2]) {
    h->count -= 1.0f;
    if (h->count <= 0.0f) {
        h->count += period;
        h->held[0] = x[0];
        h->held[1] = x[1];
    }
    x[0] = step * rintf(h->held[0] / step);
    x[1] = step * rintf(h->held[1] / step);
}

/* --- Bit crusher: bits, rate, mix ----------------------------------------- */

#define CRUSH_FADE 480 /* 10 ms */

/* Bits (16 down to 4, so that all but what is under -24 dBFS stays), rate (48 kHz down to 1 kHz), mix. No filters: the
 * aliases are the effect. Gliding through word lengths and rates would add
 * steps that neither end has, so a change is a 10 ms cross-fade from the old
 * setting straight to the new one; a knob that keeps moving starts the next
 * fade when one ends. */
typedef struct {
    fx_params p;
    fx_ramp mix;
    holder hold[2];
    float period[2], step[2]; /* [0] sounding, [1] fading in */
    uint32_t fade;            /* samples of the fade done, 0 when none */
} crusher;

static void crusher_init(void *state, ps_q27 *delay) {
    crusher *s = state;
    (void)delay;
    memset(s, 0, sizeof *s);
    fx_params_init(&s->p);
}

static void crusher_process(void *state, ps_block *b, const ps_fx_ctx *ctx) {
    crusher *s = state;
    (void)ctx;
    bool first = fx_smooth(&s->p);
    fx_ramp_to(&s->mix, s->p.cur[2], first);
    /* The targets, not the smoothed values: the fade does the smoothing. */
    float step = fx_exp2(1.0f - (16.0f - 12.0f * s->p.target[0]));
    float period = fx_exp2(5.585f * s->p.target[1]);
    if (first) {
        s->step[0] = step;
        s->period[0] = period;
    } else if (s->fade == 0 && (step != s->step[0] || period != s->period[0])) {
        s->step[1] = step;
        s->period[1] = period;
        s->hold[1] = s->hold[0];
        s->fade = 1;
    }
    for (int i = 0; i < PS_BLOCK; i++) {
        float x[2] = {fx_in(b->l[i]), fx_in(b->r[i])};
        float wet[2] = {x[0], x[1]};
        sample_and_hold(&s->hold[0], s->period[0], s->step[0], wet);
        if (s->fade) {
            float next[2] = {x[0], x[1]};
            sample_and_hold(&s->hold[1], s->period[1], s->step[1], next);
            float t = (float)s->fade * (1.0f / CRUSH_FADE);
            wet[0] += t * (next[0] - wet[0]);
            wet[1] += t * (next[1] - wet[1]);
            if (++s->fade > CRUSH_FADE) {
                s->fade = 0;
                s->hold[0] = s->hold[1];
                s->step[0] = s->step[1];
                s->period[0] = s->period[1];
            }
        }
        float mix = fx_next(&s->mix);
        b->l[i] = fx_out((1.0f - mix) * x[0] + mix * wet[0]);
        b->r[i] = fx_out((1.0f - mix) * x[1] + mix * wet[1]);
    }
}

/* --- Lo-fi: grit, tone, mix ------------------------------------------------ */

typedef struct {
    fx_params p;
    fx_ramp period, step, mix, cut;
    holder hold;
    fx_svf pre_lp[2], post_lp[2];
} lofi;

static void lofi_init(void *state, ps_q27 *delay) {
    lofi *s = state;
    (void)delay;
    memset(s, 0, sizeof *s);
    fx_params_init(&s->p);
}

/* Grit, tone, mix: an early sampler. Grit lowers the rate (48 to 8 kHz, with
 * a filter before it) and the word length (14 to 7 bits); tone is a low-pass
 * after it, 1.5 to 19 kHz. */
static void lofi_process(void *state, ps_block *b, const ps_fx_ctx *ctx) {
    lofi *s = state;
    (void)ctx;
    bool first = fx_smooth(&s->p);
    float period = fx_exp2(2.585f * s->p.cur[0]); /* 1 to 6 */
    fx_ramp_to(&s->period, period, first);
    fx_ramp_to(&s->step, fx_exp2(7.0f * s->p.cur[0] - 13.0f), first);
    fx_ramp_to(&s->cut, fx_svf_g(1500.0f * fx_exp2(3.66f * s->p.cur[1])), first);
    fx_ramp_to(&s->mix, s->p.cur[2], first);
    fx_svf_coef guard = fx_svf_make(fx_svf_g(0.45f * FX_FS / period), 1.41421356f);
    for (int i = 0; i < PS_BLOCK; i++) {
        fx_svf_coef tone = fx_svf_make(fx_next(&s->cut), 1.41421356f);
        float x[2] = {fx_in(b->l[i]), fx_in(b->r[i])};
        float wet[2], low;
        for (int ch = 0; ch < 2; ch++) {
            fx_svf_run(&s->pre_lp[ch], &guard, x[ch], &low);
            wet[ch] = low;
        }
        sample_and_hold(&s->hold, fx_next(&s->period), fx_next(&s->step), wet);
        float mix = fx_next(&s->mix);
        for (int ch = 0; ch < 2; ch++) {
            fx_svf_run(&s->post_lp[ch], &tone, wet[ch], &low);
            x[ch] += mix * (low - x[ch]);
        }
        b->l[i] = fx_out(x[0]);
        b->r[i] = fx_out(x[1]);
    }
}

const ps_fx_desc ps_fx_bit_crusher = {
    "Bit crusher", PS_FX_DRIVE, 0, 0, 1, sizeof(crusher), 0,
    crusher_init, fx_set, crusher_process};
const ps_fx_desc ps_fx_lofi = {
    "Lo-fi", PS_FX_DRIVE, 0, 0, 1, sizeof(lofi), 0,
    lofi_init, fx_set, lofi_process};

/* --- Vinyl A, vinyl B, cassette ------------------------------------------ */

/* Their noises follow the level of the programme (rising in 5 ms, falling in
 * 0.5 s), so silence stays silent. */

#define MEDIA_DELAY 512 /* frames; wow and flutter stay within 5 ms */
#define TRANSPORT_BASE 144.0f /* 3 ms */
#define TURN 86400u     /* one turn at 33 1/3 rpm, samples */

typedef struct {
    float env, up, down; /* stepped once a block */
    fx_ramp level;
    uint32_t seed;
} follower;

static void follower_init(follower *f) {
    f->env = 0.0f;
    f->level.v = f->level.step = 0.0f;
    f->up = fx_time_a(0.005f / PS_BLOCK);
    f->down = fx_time_a(0.5f / PS_BLOCK);
    f->seed = 0x1234567u;
}

/* Sets the level that noises are scaled by for this block, at most 0.25;
 * fx_next(&f->level) then gives it sample by sample. */
static void follow(follower *f, const ps_block *b) {
    fx_env(&f->env, fx_peak(b), f->up, f->down);
    if (f->env < 1e-5f) {
        f->env = 0.0f;
    }
    fx_ramp_to(&f->level, f->env < 0.25f ? f->env : 0.25f, false);
}

typedef struct {
    fx_params p;
    fx_delay line;
    follower level;
    uint32_t wow, flutter, turn;
    float pop;
    fx_svf lp[2];
    float hp[2], age[2];
    fx_ramp depth, noise, cut, hp_a;
    fx_os os[2];
    fx_ramp pre, comp;
} media;

static void media_init(void *state, ps_q27 *delay, bool line) {
    media *s = state;
    memset(s, 0, sizeof *s);
    fx_params_init(&s->p);
    follower_init(&s->level);
    if (line) {
        fx_delay_init(&s->line, delay, MEDIA_DELAY);
    }
}

static void vinyl_a_init(void *state, ps_q27 *delay) {
    media_init(state, delay, true);
}

static void vinyl_b_init(void *state, ps_q27 *delay) {
    media_init(state, delay, false);
}

static void cassette_init(void *state, ps_q27 *delay) {
    media_init(state, delay, true);
}

/* A random single-sample pop, `per_second` of them on average. */
static float pops(uint32_t *seed, float per_second) {
    float r = fx_noise(seed);
    if (fabsf(r) < per_second / FX_FS) {
        return fx_noise(seed) > 0.0f ? 1.0f : -1.0f;
    }
    return 0.0f;
}

static float low_pass(fx_svf *f, const fx_svf_coef *c, float x) {
    float low;
    fx_svf_run(f, c, x, &low);
    return low;
}

/* A clean pressing: wow (up to 2 ms at 0.55 Hz, 0.7 % of pitch), crackle and
 * hiss, wear (the top end goes, 18 kHz down to 4 kHz). */
static void vinyl_a_process(void *state, ps_block *b, const ps_fx_ctx *ctx) {
    media *s = state;
    (void)ctx;
    bool first = fx_smooth(&s->p);
    fx_ramp_to(&s->depth, 96.0f * s->p.cur[0], first);
    fx_ramp_to(&s->noise, s->p.cur[1], first);
    fx_ramp_to(&s->cut, fx_svf_g(18000.0f * fx_exp2(-2.17f * s->p.cur[2])),
               first);
    uint32_t wow_step = fx_phase_step(0.5556f);
    float hp_a = fx_onepole_a(8.0f);
    follow(&s->level, b);
    for (int i = 0; i < PS_BLOCK; i++) {
        float x[2] = {fx_in(b->l[i]), fx_in(b->r[i])};
        float level = fx_next(&s->level.level);
        fx_delay_write(&s->line, x[0], x[1]);
        s->wow += wow_step;
        float back = TRANSPORT_BASE + fx_next(&s->depth) * fx_sin(s->wow);
        float amount = fx_next(&s->noise) * level;
        float crackle = 0.5f * amount * pops(&s->level.seed, 12.0f);
        float hiss = 0.002f * amount * fx_noise(&s->level.seed);
        fx_svf_coef c = fx_svf_make(fx_next(&s->cut), 1.41421356f);
        for (int ch = 0; ch < 2; ch++) {
            float y = fx_delay_cubic(&s->line, ch, back);
            y -= fx_lp(&s->hp[ch], hp_a, y);
            x[ch] = low_pass(&s->lp[ch], &c, y) + crackle + hiss;
        }
        b->l[i] = fx_out(x[0]);
        b->r[i] = fx_out(x[1]);
    }
}

/* An old, dusty one: warmth (soft saturation), dust (pops and a scratch that
 * comes round every turn), bandwidth (250 Hz - 3 kHz up to 30 Hz - 14 kHz). */
static void vinyl_b_process(void *state, ps_block *b, const ps_fx_ctx *ctx) {
    media *s = state;
    (void)ctx;
    bool first = fx_smooth(&s->p);
    const fx_bias bias = fx_bias_at(FX_SOFT, 0.0f);
    float pre = 0.5f * fx_exp2(3.0f * s->p.cur[0]); /* 0.5 to 4 */
    float width = s->p.cur[2];
    fx_ramp_to(&s->pre, pre, first);
    fx_ramp_to(&s->noise, s->p.cur[1], first);
    fx_ramp_to(&s->cut, fx_svf_g(3000.0f * fx_exp2(2.22f * width)), first);
    fx_ramp_to(&s->hp_a, fx_onepole_a(250.0f * fx_exp2(-3.06f * width)), first);
    fx_ramp_to(&s->comp, 1.3f * fx_drive_comp(1.5f * pre, FX_NOMINAL), first);
    follow(&s->level, b);
    for (int i = 0; i < PS_BLOCK; i++) {
        float x[2] = {fx_in(b->l[i]), fx_in(b->r[i])};
        float level = fx_next(&s->level.level);
        float g = fx_next(&s->pre), hp_a = fx_next(&s->hp_a);
        float comp = fx_next(&s->comp);
        fx_svf_coef c = fx_svf_make(fx_next(&s->cut), 1.41421356f);
        float amount = fx_next(&s->noise) * level;
        float click = 0.4f * amount * pops(&s->level.seed, 5.0f);
        uint32_t at = s->turn;
        s->turn = at + 1 == TURN ? 0 : at + 1;
        if (at >= 30000u && at < 30003u) {
            click += (at == 30001u ? -0.8f : 0.8f) * amount;
        } else if (at == 71000u) {
            click += 0.5f * amount;
        }
        for (int ch = 0; ch < 2; ch++) {
            float y = fx_os_run(&s->os[ch], FX_SOFT, &bias, x[ch], g);
            y -= fx_lp(&s->hp[ch], hp_a, y);
            x[ch] = comp * low_pass(&s->lp[ch], &c, y) + click;
        }
        b->l[i] = fx_out(x[0]);
        b->r[i] = fx_out(x[1]);
    }
}

/* Tape drive, wow and flutter (0.8 Hz up to 1.5 ms and 9 Hz up to 0.04 ms),
 * age (top end open when new, then down to 4 kHz, more hiss). */
static void cassette_process(void *state, ps_block *b, const ps_fx_ctx *ctx) {
    media *s = state;
    (void)ctx;
    bool first = fx_smooth(&s->p);
    const fx_bias bias = fx_bias_at(FX_SOFT, 0.0f);
    float pre = 0.5f * fx_exp2(3.6f * s->p.cur[0]); /* 0.5 to 6 */
    fx_ramp_to(&s->pre, pre, first);
    fx_ramp_to(&s->noise, s->p.cur[2], first);
    /* Two one-pole stages: cheaper than the resonant form, and gentle. Even
     * at 17 kHz they take 1.6 dB at 10 kHz, so over the first quarter of the
     * knob they open up until, on new tape, they pass everything. */
    float a_age = fx_onepole_a(17000.0f * fx_exp2(-2.09f * s->p.cur[2]));
    a_age += (1.0f - a_age) * fx_clamp(1.0f - 4.0f * s->p.cur[2], 0.0f, 1.0f);
    fx_ramp_to(&s->cut, a_age, first);
    fx_ramp_to(&s->comp, fx_drive_comp(1.5f * pre, FX_NOMINAL), first);
    /* Wow and flutter move too slowly to need working out for every sample:
     * the delay is set for the end of the block and ramped to it. */
    s->wow += fx_phase_step(0.8f) * PS_BLOCK;
    s->flutter += fx_phase_step(9.0f) * PS_BLOCK;
    fx_ramp_to(&s->depth,
               s->p.cur[1] *
                   (72.0f * fx_sin(s->wow) + 2.0f * fx_sin(s->flutter)),
               first);
    follow(&s->level, b);
    for (int i = 0; i < PS_BLOCK; i++) {
        float x[2] = {fx_in(b->l[i]), fx_in(b->r[i])};
        float level = fx_next(&s->level.level);
        float g = fx_next(&s->pre), comp = fx_next(&s->comp);
        float a = fx_next(&s->cut);
        float hiss = 0.012f * fx_next(&s->noise) * level *
                     fx_noise(&s->level.seed);
        float wet[2];
        for (int ch = 0; ch < 2; ch++) {
            wet[ch] = fx_os_run(&s->os[ch], FX_SOFT, &bias, x[ch], g);
        }
        fx_delay_write(&s->line, wet[0], wet[1]);
        float back = TRANSPORT_BASE + fx_next(&s->depth);
        for (int ch = 0; ch < 2; ch++) {
            float y = fx_delay_read(&s->line, ch, back);
            y = fx_lp(&s->hp[ch], a, fx_lp(&s->age[ch], a, y));
            x[ch] = comp * y + hiss;
        }
        b->l[i] = fx_out(x[0]);
        b->r[i] = fx_out(x[1]);
    }
}

const ps_fx_desc ps_fx_vinyl_a = {
    "Vinyl A", PS_FX_DRIVE, 0, 0, 1, sizeof(media), MEDIA_DELAY,
    vinyl_a_init, fx_set, vinyl_a_process};
const ps_fx_desc ps_fx_vinyl_b = {
    "Vinyl B", PS_FX_DRIVE, 0, 0, 1, sizeof(media), 0,
    vinyl_b_init, fx_set, vinyl_b_process};
const ps_fx_desc ps_fx_cassette = {
    "Cassette", PS_FX_DRIVE, 0, 0, 1, sizeof(media), MEDIA_DELAY,
    cassette_init, fx_set, cassette_process};
