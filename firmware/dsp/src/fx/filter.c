/* Filter and tone effects. */
#include "fx_util.h"

/* Cutoff knob: 40 Hz to 20 kHz, 0.5 is 894 Hz. */
static float cutoff_hz(float v) {
    return 40.0f * fx_exp2(v * 8.9658f); /* log2(500) */
}

/* Resonance knob: Q 0.5 to 12, returned as damping 1/Q. */
static float damping(float v) {
    return 1.0f / (0.5f * fx_exp2(v * 4.585f)); /* log2(24) */
}

/* --- Filter + drive: cutoff, resonance, drive ---------------------------- */

typedef struct {
    fx_params p;
    fx_os os[2];
    fx_svf svf[2];
    fx_ramp g, k, pre, comp;
    float env;
} filter_drive;

static void filter_drive_init(void *state, ps_q27 *delay) {
    filter_drive *s = state;
    (void)delay;
    memset(s, 0, sizeof *s);
    fx_params_init(&s->p);
}

static void filter_drive_process(void *state, ps_block *b, const ps_fx_ctx *ctx) {
    filter_drive *s = state;
    (void)ctx;
    bool first = fx_smooth(&s->p);
    const fx_bias bias = fx_bias_at(FX_SOFT, 0.0f);
    float pre = 0.5f * fx_exp2(6.0f * s->p.cur[2]); /* 0.5 to 32 */
    fx_ramp_to(&s->g, fx_svf_g(cutoff_hz(s->p.cur[0])), first);
    fx_ramp_to(&s->k, damping(s->p.cur[1]), first);
    fx_ramp_to(&s->pre, pre, first);
    fx_ramp_to(&s->comp,
               1.03f * fx_drive_comp(1.5f * pre, FX_TRACKED * fx_track(&s->env, b)),
               first);
    for (int i = 0; i < PS_BLOCK; i++) {
        fx_svf_coef c = fx_svf_make(fx_next(&s->g), fx_next(&s->k));
        float drive = fx_next(&s->pre), comp = fx_next(&s->comp);
        ps_q27 *io[2] = {&b->l[i], &b->r[i]};
        for (int ch = 0; ch < 2; ch++) {
            float x = fx_os_run(&s->os[ch], FX_SOFT, &bias, fx_in(*io[ch]),
                                drive);
            float low;
            fx_svf_run(&s->svf[ch], &c, x, &low);
            *io[ch] = fx_out(low * comp);
        }
    }
}

const ps_fx_desc ps_fx_filter_drive = {
    "Filter + drive", PS_FX_FILTER, 0, 0, 1, sizeof(filter_drive), 0,
    filter_drive_init, fx_set, filter_drive_process};

/* --- Morphing filter: cutoff, resonance, shape --------------------------- */

/* Shape goes from low-pass through notch (the middle) to high-pass. */
typedef struct {
    fx_params p;
    fx_svf svf[2];
    fx_ramp g, k, low, high;
} morph;

static void morph_init(void *state, ps_q27 *delay) {
    morph *s = state;
    (void)delay;
    memset(s, 0, sizeof *s);
    fx_params_init(&s->p);
}

static void morph_process(void *state, ps_block *b, const ps_fx_ctx *ctx) {
    morph *s = state;
    (void)ctx;
    bool first = fx_smooth(&s->p);
    float m = s->p.cur[2];
    fx_ramp_to(&s->g, fx_svf_g(cutoff_hz(s->p.cur[0])), first);
    fx_ramp_to(&s->k, damping(s->p.cur[1]), first);
    fx_ramp_to(&s->low, fx_clamp(2.0f - 2.0f * m, 0.0f, 1.0f), first);
    fx_ramp_to(&s->high, fx_clamp(2.0f * m, 0.0f, 1.0f), first);
    for (int i = 0; i < PS_BLOCK; i++) {
        fx_svf_coef c = fx_svf_make(fx_next(&s->g), fx_next(&s->k));
        float wl = fx_next(&s->low), wh = fx_next(&s->high);
        ps_q27 *io[2] = {&b->l[i], &b->r[i]};
        for (int ch = 0; ch < 2; ch++) {
            float x = fx_in(*io[ch]), low;
            float band = fx_svf_run(&s->svf[ch], &c, x, &low);
            *io[ch] = fx_out(wl * low + wh * (x - c.k * band - low));
        }
    }
}

const ps_fx_desc ps_fx_morph_filter = {
    "Morphing filter", PS_FX_FILTER, 0, 0, 1, sizeof(morph), 0,
    morph_init, fx_set, morph_process};

/* --- Isolator: low, mid, high -------------------------------------------- */

/* Fourth-order Linkwitz-Riley splits at 300 Hz and 3 kHz, so the three bands
 * add up flat (the bands are so far apart that the low one needs no phase
 * correction for the upper split). A knob at 0 removes its band, 0.5 is unity, 1 is +6 dB. */
typedef struct {
    fx_svf split, low2, high2; /* one crossover */
} crossover;

typedef struct {
    fx_params p;
    crossover x1[2], x2[2];
    fx_svf_coef c1, c2;
    fx_ramp gain[3];
} isolator;

static void isolator_init(void *state, ps_q27 *delay) {
    isolator *s = state;
    (void)delay;
    memset(s, 0, sizeof *s);
    fx_params_init(&s->p);
    s->c1 = fx_svf_make(fx_svf_g(300.0f), 1.41421356f);
    s->c2 = fx_svf_make(fx_svf_g(3000.0f), 1.41421356f);
}

static void split4(crossover *x, const fx_svf_coef *c, float in, float *low,
                   float *high) {
    float l;
    float band = fx_svf_run(&x->split, c, in, &l);
    float h = in - c->k * band - l;
    fx_svf_run(&x->low2, c, l, low);
    float l2;
    band = fx_svf_run(&x->high2, c, h, &l2);
    *high = h - c->k * band - l2;
}

static void isolator_process(void *state, ps_block *b, const ps_fx_ctx *ctx) {
    isolator *s = state;
    (void)ctx;
    bool first = fx_smooth(&s->p);
    for (int n = 0; n < 3; n++) {
        float v = s->p.cur[n];
        fx_ramp_to(&s->gain[n],
                   v <= 0.5f ? 4.0f * v * v : 1.0f + (v - 0.5f) * 1.99052f,
                   first);
    }
    for (int i = 0; i < PS_BLOCK; i++) {
        float gl = fx_next(&s->gain[0]), gm = fx_next(&s->gain[1]);
        float gh = fx_next(&s->gain[2]);
        ps_q27 *io[2] = {&b->l[i], &b->r[i]};
        for (int ch = 0; ch < 2; ch++) {
            float low, rest, mid, high;
            split4(&s->x1[ch], &s->c1, fx_in(*io[ch]), &low, &rest);
            split4(&s->x2[ch], &s->c2, rest, &mid, &high);
            *io[ch] = fx_out(gl * low + gm * mid + gh * high);
        }
    }
}

const ps_fx_desc ps_fx_isolator = {
    "Isolator", PS_FX_FILTER, 0, 0, 1, sizeof(isolator), 0,
    isolator_init, fx_set, isolator_process};

/* --- 3-band EQ: low shelf, mid peak, high shelf -------------------------- */

/* Each knob is -12 to +12 dB, flat at 0.5: a shelf at 200 Hz, a peak at
 * 1 kHz (Q 0.7) and a shelf at 5 kHz. */
typedef struct {
    fx_ramp g, k, m0, m1, m2;
    fx_svf svf[2];
} eq_band;

typedef struct {
    fx_params p;
    eq_band band[3];
    float g[3]; /* tan of the corners */
} eq3;

static void eq3_init(void *state, ps_q27 *delay) {
    eq3 *s = state;
    (void)delay;
    memset(s, 0, sizeof *s);
    fx_params_init(&s->p);
    s->g[0] = fx_svf_g(200.0f);
    s->g[1] = fx_svf_g(1000.0f);
    s->g[2] = fx_svf_g(5000.0f);
}

static void eq3_process(void *state, ps_block *b, const ps_fx_ctx *ctx) {
    eq3 *s = state;
    (void)ctx;
    bool first = fx_smooth(&s->p);
    for (int n = 0; n < 3; n++) {
        /* a is the square root of the linear gain. */
        float a = fx_db_gain((s->p.cur[n] - 0.5f) * 12.0f);
        float root = sqrtf(a), g = s->g[n], k = 1.41421356f;
        float m0 = 1.0f, m1, m2;
        if (n == 0) {
            g /= root;
            m1 = k * (a - 1.0f);
            m2 = a * a - 1.0f;
        } else if (n == 1) {
            k = 1.0f / (0.7f * a);
            m1 = k * (a * a - 1.0f);
            m2 = 0.0f;
        } else {
            g *= root;
            m0 = a * a;
            m1 = k * (1.0f - a) * a;
            m2 = 1.0f - a * a;
        }
        fx_ramp_to(&s->band[n].g, g, first);
        fx_ramp_to(&s->band[n].k, k, first);
        fx_ramp_to(&s->band[n].m0, m0, first);
        fx_ramp_to(&s->band[n].m1, m1, first);
        fx_ramp_to(&s->band[n].m2, m2, first);
    }
    for (int i = 0; i < PS_BLOCK; i++) {
        float x[2] = {fx_in(b->l[i]), fx_in(b->r[i])};
        for (int n = 0; n < 3; n++) {
            eq_band *e = &s->band[n];
            fx_svf_coef c = fx_svf_make(fx_next(&e->g), fx_next(&e->k));
            float m0 = fx_next(&e->m0), m1 = fx_next(&e->m1);
            float m2 = fx_next(&e->m2);
            for (int ch = 0; ch < 2; ch++) {
                float low;
                float band = fx_svf_run(&e->svf[ch], &c, x[ch], &low);
                x[ch] = m0 * x[ch] + m1 * band + m2 * low;
            }
        }
        b->l[i] = fx_out(x[0]);
        b->r[i] = fx_out(x[1]);
    }
}

const ps_fx_desc ps_fx_eq3 = {
    "3-band EQ", PS_FX_FILTER, 0, 0, 1, sizeof(eq3), 0,
    eq3_init, fx_set, eq3_process};

/* --- Wah: position, sensitivity, resonance ------------------------------- */

/* A resonant band-pass over some of the dry signal. It rests at
 * 300 * 8^position Hz and the level of the input moves it up by as much as
 * three octaves (all the way from -12 dBFS peak at full sensitivity). */
typedef struct {
    fx_params p;
    fx_svf svf[2];
    float env, up, down;
    fx_ramp g, k;
} wah;

static void wah_init(void *state, ps_q27 *delay) {
    wah *s = state;
    (void)delay;
    memset(s, 0, sizeof *s);
    fx_params_init(&s->p);
    s->up = fx_time_a(0.005f);
    s->down = fx_time_a(0.1f);
}

static void wah_process(void *state, ps_block *b, const ps_fx_ctx *ctx) {
    wah *s = state;
    (void)ctx;
    bool first = fx_smooth(&s->p);
    for (int i = 0; i < PS_BLOCK; i++) {
        float m = fmaxf(fabsf(fx_in(b->l[i])), fabsf(fx_in(b->r[i])));
        fx_env(&s->env, m, s->up, s->down);
    }
    float lift = 3.0f * s->p.cur[1] * fx_clamp(4.0f * s->env, 0.0f, 1.0f);
    fx_ramp_to(&s->g,
               fx_svf_g(300.0f * fx_exp2(3.0f * s->p.cur[0] + lift)), first);
    /* Q 2 to 12 */
    fx_ramp_to(&s->k, 0.5f * fx_exp2(-2.585f * s->p.cur[2]), first);
    for (int i = 0; i < PS_BLOCK; i++) {
        fx_svf_coef c = fx_svf_make(fx_next(&s->g), fx_next(&s->k));
        ps_q27 *io[2] = {&b->l[i], &b->r[i]};
        for (int ch = 0; ch < 2; ch++) {
            float x = fx_in(*io[ch]), low;
            float band = fx_svf_run(&s->svf[ch], &c, x, &low);
            *io[ch] = fx_out(0.75f * x + 3.0f * c.k * band);
        }
    }
}

const ps_fx_desc ps_fx_wah = {
    "Wah", PS_FX_FILTER, 0, 0, 1, sizeof(wah), 0,
    wah_init, fx_set, wah_process};
