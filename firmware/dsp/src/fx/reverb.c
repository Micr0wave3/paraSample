/* Reverbs: a network of eight delay lines (in the external memory) that feed
 * each other through a Hadamard matrix, behind a chain of short all-passes for
 * each side (in the state) that turns every echo into a burst.
 *
 * Decay. A line of n frames is turned down by 60 dB * n / (RT60 * 48000) each
 * time round at 1 kHz, so all die away together. A one-pole low-pass in each
 * line takes a share of that loss, set by the tone knob; higher up it takes
 * more, lower down less. The lines drift, each at its own pace, so that no
 * resonance stands out: by 24 frames in the room and 48 in the others, which
 * bends the pitch of the liveliest line by 3 and 7 cents. Reading them between frames, in a
 * straight line, costs some top end too: with a decay of 10 s, 15 % of it at
 * 2 kHz and a third at 4 kHz; less in proportion when it is shorter. */
#include "fx_long.h"

#define LINES 8
#define DIFFUSERS 5
#define DIFFUSER_FRAMES 1664 /* all of one side's together */

typedef struct {
    uint16_t line[LINES];
    uint16_t diffuser[2][DIFFUSERS];
    uint16_t region; /* words of memory for each line, a power of two */
    float drift;     /* the most a line gets longer, in frames */
} tank_plan;

typedef struct {
    const tank_plan *plan;
    ps_q27 *mem;
    uint32_t at;          /* next word to write in every region */
    float low[LINES];     /* the low-passes */
    float a[LINES];       /* their coefficients */
    fx_ramp gain[LINES];  /* per round */
    float drift[LINES];   /* extra delay at the start of the block */
    uint32_t phase;       /* of the drift */
    float hp[2];          /* takes DC off the input */
    fx_ramp level;        /* of the wet signal, over the decay time */
    uint32_t dpos[2][DIFFUSERS];
    float diffuse[2][DIFFUSER_FRAMES];
} tank;

static void tank_init(tank *t, const tank_plan *plan, ps_q27 *mem) {
    t->plan = plan;
    t->mem = mem;
    memset(mem, 0, (size_t)plan->region * LINES * sizeof *mem);
}

/* External. n words from `from` on in line k's region, to or from x. */
static void line_read(const tank *t, int k, uint32_t from, float *x, int n) {
    uint32_t mask = t->plan->region - 1u;
    const ps_q27 *m = t->mem + (size_t)k * t->plan->region;
    for (int i = 0; i < n;) {
        uint32_t at = (from + (uint32_t)i) & mask;
        int run = (int)(mask + 1 - at);
        run = run < n - i ? run : n - i;
        FX_EXTERNAL(run);
        for (int j = 0; j < run; j++, i++) {
            x[i] = (float)m[at + (uint32_t)j] * FX_Q27_INV;
        }
    }
}

/* External. One block; regions are whole blocks, so this never wraps. */
static void line_write(tank *t, int k, const float *x) {
    ps_q27 *m = t->mem + (size_t)k * t->plan->region + t->at;
    FX_EXTERNAL(PS_BLOCK);
    for (int i = 0; i < PS_BLOCK; i++) {
        m[i] = fx_store(x[i]);
    }
}

/* Sets the decay time in seconds and the share of the loss that the low-pass
 * takes at 1 kHz. */
static void tank_decay(tank *t, float rt60, float share, bool snap) {
    float loss = 0.0f;
    for (int k = 0; k < LINES; k++) {
        /* Loss per round in nepers, and the low-pass that has its share of it:
         * (1 - a) / a^2 * (1 - cos w) = share * loss at w = 1 kHz. */
        float n = 6.9078f * (float)t->plan->line[k] / (FX_FS * rt60);
        float c = share * n * (1.0f / 0.0085551f);
        float a = (sqrtf(1.0f + 4.0f * c) - 1.0f) / (2.0f * c);
        /* The low-pass exactly, so that the total is right at 1 kHz. */
        float taken = 1.0f + 0.0171102f * (1.0f - a) / (a * a);
        t->a[k] = a;
        fx_ramp_to(&t->gain[k],
                   0.35355339f * sqrtf(taken) * fx_exp2(-1.442695f * n), snap);
        loss += n;
    }
    /* Steady noise comes out with a power of 1 / (e^2n - 1), n the mean loss:
     * undo that, so that the decay knob changes the length and not the
     * loudness. The 2 dB make up for the top end that is lost. */
    fx_ramp_to(&t->level, 1.25f * sqrtf(fx_exp2(0.36067f * loss) - 1.0f),
               snap);
}

/* A series of all-passes over one block, in place. */
static void tank_diffuse(tank *t, int side, float *x) {
    float *ring = t->diffuse[side];
    for (int d = 0; d < DIFFUSERS; d++) {
        int n = t->plan->diffuser[side][d];
        uint32_t p = t->dpos[side][d];
        float g = d < 2 ? 0.75f : 0.625f;
        for (int i = 0; i < PS_BLOCK; i++) {
            float z = ring[p];
            float v = x[i] - g * z;
            ring[p] = fx_flush(v);
            x[i] = z + g * v;
            p = p + 1 < (uint32_t)n ? p + 1 : 0;
        }
        t->dpos[side][d] = p;
        ring += n;
    }
}

/* Sum and difference of the pairs `step` apart: one stage of the matrix. */
static inline void butterfly(float *v, int step) {
    for (int k = 0; k < LINES; k++) {
        if (!(k & step)) {
            float a = v[k], b = v[k + step];
            v[k] = a + b;
            v[k + step] = a - b;
        }
    }
}

/* One block: y becomes the reverb of x. `extra`, if not NULL, goes into the
 * lines beside it, undiffused. */
static void tank_run(tank *t, fx_frame *x, const float *extra, fx_frame *y) {
    static const uint8_t pace[LINES] = {5, 7, 6, 9, 8, 11, 10, 13};
    float side[2][PS_BLOCK], line[LINES][PS_BLOCK];
    float hp = 0.0065f; /* 50 Hz */
    for (int ch = 0; ch < 2; ch++) {
        for (int i = 0; i < PS_BLOCK; i++) {
            side[ch][i] = x[i][ch] - fx_lp(&t->hp[ch], hp, x[i][ch]);
        }
        tank_diffuse(t, ch, side[ch]);
    }
    /* 0.1 Hz times 5 to 13 */
    t->phase += fx_phase_step(0.1f) * PS_BLOCK;
    for (int k = 0; k < LINES; k++) {
        float r[PS_BLOCK + 2];
        float from = t->drift[k];
        float to = t->plan->drift * (0.5f + 0.49f * fx_sin(t->phase * pace[k]));
        t->drift[k] = to;
        /* The delay moves by far less than a sample in a block, so its whole
         * part is taken once; f may pass 1 or 0 by that little. */
        int whole = (int)from;
        float f = from - (float)whole, step = (to - from) * (1.0f / PS_BLOCK);
        line_read(t, k, t->at - t->plan->line[k] - (uint32_t)whole - 1u, r,
                  PS_BLOCK + 1);
        for (int i = 0; i < PS_BLOCK; i++) {
            f += step;
            float v = r[i + 1] + f * (r[i] - r[i + 1]);
            line[k][i] = fx_next(&t->gain[k]) * fx_lp(&t->low[k], t->a[k], v);
        }
    }
    for (int i = 0; i < PS_BLOCK; i++) {
        float v[LINES];
        for (int k = 0; k < LINES; k++) {
            v[k] = line[k][i];
        }
        butterfly(v, 1);
        butterfly(v, 2);
        butterfly(v, 4);
        float level = fx_next(&t->level);
        /* Two rows of the matrix: as unlike as two sides can be. */
        y[i][0] = level * v[1];
        y[i][1] = level * v[2];
        float l = side[0][i], r = side[1][i], e = extra ? extra[i] : 0.0f;
        for (int k = 0; k < LINES; k++) {
            float in = k & 1 ? r : l;
            line[k][i] = v[k] + (k & 4 ? -in : in) + (k & 2 ? -e : e);
        }
    }
    for (int k = 0; k < LINES; k++) {
        line_write(t, k, line[k]);
    }
    t->at = (t->at + PS_BLOCK) & (t->plan->region - 1u);
}

/* Tone knob: the low-pass's share of the loss, 0.4 (dark) to 0.01. */
static float tone_share(float v) {
    return 0.4f * fx_exp2(-5.322f * v);
}

/* --- Room and plate: decay, tone, mix --------------------------------------- */

typedef struct {
    fx_params p;
    fx_mix mix;
    tank t;
} reverb;

/* 16 to 49 ms */
static const tank_plan room_plan = {
    {769, 953, 1151, 1361, 1597, 1831, 2069, 2333},
    {{113, 163, 53, 241, 373}, {127, 149, 47, 263, 353}},
    4096, 24.0f};

/* 27 to 94 ms */
static const tank_plan plate_plan = {
    {1301, 1627, 1993, 2399, 2851, 3331, 3907, 4513},
    {{107, 143, 277, 379, 673}, {113, 131, 293, 359, 709}},
    8192, 48.0f};

static void reverb_init(void *state, ps_q27 *delay, const tank_plan *plan) {
    reverb *s = state;
    memset(s, 0, sizeof *s);
    fx_params_init(&s->p);
    tank_init(&s->t, plan, delay);
}

static void room_init(void *state, ps_q27 *delay) {
    reverb_init(state, delay, &room_plan);
}

static void plate_init(void *state, ps_q27 *delay) {
    reverb_init(state, delay, &plate_plan);
}

static void reverb_process(reverb *s, ps_block *b, float rt60, bool first) {
    fx_frame x[PS_BLOCK], y[PS_BLOCK];
    tank_decay(&s->t, rt60, tone_share(s->p.cur[1]), first);
    fx_mix_to(&s->mix, s->p.cur[2], 1.0f, first);
    fx_block_in(b, x);
    tank_run(&s->t, x, NULL, y);
    fx_mix_out(&s->mix, b, x, y);
}

/* Decay 0.4 to 2 s, 0.89 s at 0.5. */
static void room_process(void *state, ps_block *b, const ps_fx_ctx *ctx) {
    reverb *s = state;
    (void)ctx;
    bool first = fx_smooth(&s->p);
    reverb_process(s, b, 0.4f * fx_exp2(2.3219f * s->p.cur[0]), first);
}

/* Decay 0.5 to 6 s, 1.73 s at 0.5. */
static void plate_process(void *state, ps_block *b, const ps_fx_ctx *ctx) {
    reverb *s = state;
    (void)ctx;
    bool first = fx_smooth(&s->p);
    reverb_process(s, b, 0.5f * fx_exp2(3.585f * s->p.cur[0]), first);
}

const ps_fx_desc ps_fx_room = {
    "Room", PS_FX_REVERB, 0, 1, 1, sizeof(reverb), 4096 * LINES / 2,
    room_init, fx_set, room_process};
const ps_fx_desc ps_fx_plate = {
    "Plate", PS_FX_REVERB, 0, 0, 1, sizeof(reverb), 8192 * LINES / 2,
    plate_init, fx_set, plate_process};

/* --- Shimmer (heavy): decay, shimmer, mix ----------------------------------- */

/* The plate, with its own sound sent back into it an octave up, again and
 * again: K2 is how much of it goes round. Two grains of 85 ms, half a grain
 * apart, read a ninth line at twice the speed. A low-pass at 5 kHz (two pairs
 * of poles) in front of it keeps what would alias out. A high-pass at 150 Hz
 * keeps the bottom end out: twice nothing is nothing, so what lies near 0 Hz
 * would not climb out of the loop but go round and build up. The decay time
 * holds for each note by itself; the octaves above it come and go later. */
#define SHIMMER_GRAIN 4096 /* frames, of output */
#define SHIMMER_RING 16384 /* words */

typedef struct {
    fx_params p;
    fx_mix mix;
    tank t;
    ps_q27 *ring;
    uint32_t at;        /* next word to write */
    uint32_t from[2];   /* next word each grain reads */
    int age[2];
    fx_svf lp[2];
    fx_svf_coef c;
    float hp;
    fx_ramp amount;
} shimmer;

static void shimmer_init(void *state, ps_q27 *delay) {
    shimmer *s = state;
    memset(s, 0, sizeof *s);
    fx_params_init(&s->p);
    tank_init(&s->t, &plate_plan, delay);
    s->ring = delay + 8192 * LINES;
    memset(s->ring, 0, SHIMMER_RING * sizeof *s->ring);
    s->c = fx_svf_make(fx_svf_g(5000.0f), 1.0f);
    s->age[1] = SHIMMER_GRAIN / 2;
    s->age[0] = SHIMMER_GRAIN;
}

/* External. The two grains, added up into out. */
static void shimmer_read(shimmer *s, float *out) {
    memset(out, 0, PS_BLOCK * sizeof *out);
    for (int g = 0; g < 2; g++) {
        if (s->age[g] >= SHIMMER_GRAIN) {
            /* It gains on the writing by its own length and ends behind it. */
            s->from[g] = (s->at - SHIMMER_GRAIN - 2 * PS_BLOCK) &
                         (SHIMMER_RING - 1);
            s->age[g] = 0;
        }
        /* Whole blocks from a multiple of a block: these never wrap. */
        const ps_q27 *m = s->ring + s->from[g];
        FX_EXTERNAL(2 * PS_BLOCK);
        for (int i = 0; i < PS_BLOCK; i++) {
            float t = 1.0f - fabsf((float)(2 * (s->age[g] + i) + 1 -
                                           SHIMMER_GRAIN) *
                                   (1.0f / SHIMMER_GRAIN));
            out[i] += t * t * (3.0f - 2.0f * t) * FX_Q27_INV * (float)m[2 * i];
        }
        s->from[g] = (s->from[g] + 2 * PS_BLOCK) & (SHIMMER_RING - 1);
        s->age[g] += PS_BLOCK;
    }
}

/* Decay 1 to 10 s, 3.16 s at 0.5. */
static void shimmer_process(void *state, ps_block *b, const ps_fx_ctx *ctx) {
    shimmer *s = state;
    (void)ctx;
    bool first = fx_smooth(&s->p);
    tank_decay(&s->t, fx_exp2(3.3219f * s->p.cur[0]), 0.03f, first);
    fx_ramp_to(&s->amount, 0.8f * s->p.cur[1], first);
    fx_mix_to(&s->mix, s->p.cur[2], 1.0f, first);
    fx_frame x[PS_BLOCK], y[PS_BLOCK];
    float up[PS_BLOCK];
    fx_block_in(b, x);
    shimmer_read(s, up);
    for (int i = 0; i < PS_BLOCK; i++) {
        up[i] *= fx_next(&s->amount);
    }
    tank_run(&s->t, x, up, y);
    ps_q27 *m = s->ring + s->at;
    FX_EXTERNAL(PS_BLOCK);
    for (int i = 0; i < PS_BLOCK; i++) {
        float v = 0.7071f * (y[i][0] + y[i][1]);
        v -= fx_lp(&s->hp, 0.0195f, v);
        fx_svf_run(&s->lp[0], &s->c, v, &v);
        fx_svf_run(&s->lp[1], &s->c, v, &v);
        m[i] = fx_store(fx_loop_limit(v));
    }
    s->at = (s->at + PS_BLOCK) & (SHIMMER_RING - 1);
    fx_mix_out(&s->mix, b, x, y);
}

const ps_fx_desc ps_fx_shimmer = {
    "Shimmer", PS_FX_REVERB, 1, 0, 1, sizeof(shimmer),
    8192 * LINES / 2 + SHIMMER_RING / 2,
    shimmer_init, fx_set, shimmer_process};
