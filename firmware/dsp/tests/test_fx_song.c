/* The modulation effects with the song running. The position is made as a
 * mixer may well make it, a double cast to float, which gives a fraction of
 * exactly 1.0 just before some beats. */
#include "fx_harness.h"

#define SEC PS_FS

static const ps_fx_desc *find(const char *name) {
    for (int id = 0; ps_fx_get(id); id++) {
        if (!strcmp(ps_fx_get(id)->name, name)) {
            return ps_fx_get(id);
        }
    }
    fprintf(stderr, "no effect %s\n", name);
    exit(1);
}

/* The effects that move a delay or a filter, and how their wet side is got
 * from the output: out / scale - dry * in. */
static const struct {
    const char *name;
    float third, scale, dry;
} swung[4] = {
    {"Chorus", 1, 1, 0},
    {"Vintage chorus", 1, 1, 0},
    {"Flanger", 0, 0.66f, 1},
    {"Phaser", 0, 0.66f, 1},
};

/* The largest pitch deviation of a 2 kHz tone, block by block, from one
 * rising zero crossing to the next. */
typedef struct {
    float prev, cents;
    double last;
    long n;
} pitch;

static pitch pitch_start(void) {
    pitch p = {0, 0, -1, 0};
    return p;
}

static void pitch_block(pitch *p, inst *x, int k, int count_it) {
    float in[PS_BLOCK], l[PS_BLOCK], r[PS_BLOCK];
    static float wave[24]; /* one cycle */
    if (wave[6] == 0) {
        make_sine(wave, 24, PS_FS / 24, 0.25f);
    }
    for (int i = 0; i < PS_BLOCK; i++) {
        in[i] = wave[(p->n + i) % 24];
    }
    inst_run(x, in, in, l, r, PS_BLOCK, NULL);
    for (int i = 0; i < PS_BLOCK; i++, p->n++) {
        float y = l[i] / swung[k].scale - swung[k].dry * in[i];
        if (p->prev < 0 && y >= 0) {
            double t = (double)p->n - 1 + (double)(p->prev / (p->prev - y));
            if (count_it && p->last >= 0) {
                float c = fabsf(1200.0f * log2f(24.0f / (float)(t - p->last)));
                p->cents = fmaxf(p->cents, c);
            }
            p->last = t;
        }
        p->prev = y;
    }
}

/* The position of block q of a song that was at beat 32 at block 0, a shade
 * early, so that blocks that fall on a beat come just before it. */
static double song_pos(long q, double bpm) {
    return 32.0 + (double)q * bpm * PS_BLOCK / (60.0 * SEC) - 1e-9;
}

static int blocks_for(double beats, double bpm) {
    return (int)(beats * 60.0 * SEC / (bpm * PS_BLOCK));
}

static const float tempos[3] = {90, 120, 174};

/* Over 32 beats, the longest cycle, at every rate, the chorus, vintage
 * chorus, flanger and phaser stay within the swing they have when free: about
 * 50 cents at half depth and 100 at full. */
static void test_running_swing(void) {
    int ones = 0;
    for (int k = 0; k < 4; k++) {
        float most[2] = {0, 0};
        for (int t = 0; t < 3; t++) {
            for (int r = 0; r < 9; r++) {
                for (int d = 0; d < 2; d++) {
                    inst x = inst_open(find(swung[k].name));
                    x.ctx.bpm = tempos[t];
                    x.ctx.running = true;
                    inst_set(&x, ((float)r + 0.5f) / 9, 0.5f + 0.5f * (float)d,
                             swung[k].third);
                    pitch p = pitch_start();
                    int blocks = blocks_for(32.5, (double)tempos[t]);
                    for (int q = 0; q < blocks; q++) {
                        x.pos = song_pos(q, (double)tempos[t]);
                        pitch_block(&p, &x, k, q > SEC / 2 / PS_BLOCK);
                        ones += x.ctx.beat_frac == 1.0f;
                    }
                    inst_close(&x);
                    most[d] = fmaxf(most[d], p.cents);
                }
            }
        }
        if (getenv("PS_FX_REPORT")) {
            printf("running swing %-15s %6.1f %6.1f cents\n", swung[k].name,
                   (double)most[0], (double)most[1]);
        }
        const ps_fx_desc *d = find(swung[k].name);
        FAIL_FX(most[0] < 52 && most[1] < 103, "swing %.0f and %.0f cents",
                (double)most[0], (double)most[1]);
    }
    CHECK(ones > 0); /* the case in question did come up */
}

/* The others move volume or a carrier, not pitch: a fraction of 1.0 must do
 * exactly what the start of the next beat does. */
static void test_running_gain(void) {
    static const struct {
        const char *name;
        int rates;
    } e[3] = {{"Tremolo/pan", 9}, {"Slicer", 4}, {"Ring modulator", 1}};
    float in[PS_BLOCK], a_l[PS_BLOCK], a_r[PS_BLOCK], b_l[PS_BLOCK],
        b_r[PS_BLOCK];
    for (int i = 0; i < PS_BLOCK; i++) {
        in[i] = 0.25f;
    }
    for (int k = 0; k < 3; k++) {
        const ps_fx_desc *d = find(e[k].name);
        float worst = 0;
        for (int t = 0; t < 3; t++) {
            for (int r = 0; r < e[k].rates; r++) {
                inst a = inst_open(d), b = inst_open(d);
                a.ctx.bpm = b.ctx.bpm = tempos[t];
                a.ctx.running = b.ctx.running = true;
                float rate = ((float)r + 0.5f) / (float)e[k].rates;
                inst_set(&a, rate, 1, 1);
                inst_set(&b, rate, 1, 1);
                int blocks = blocks_for(32.5, (double)tempos[t]);
                for (int q = 0; q < blocks; q++) {
                    a.pos = song_pos(q, (double)tempos[t]);
                    uint32_t beat = (uint32_t)a.pos;
                    b.pos = (float)(a.pos - (double)beat) == 1.0f
                                ? (double)beat + 1
                                : a.pos;
                    inst_run(&a, in, in, a_l, a_r, PS_BLOCK, NULL);
                    inst_run(&b, in, in, b_l, b_r, PS_BLOCK, NULL);
                    for (int i = 0; i < PS_BLOCK; i++) {
                        worst = fmaxf(worst, fabsf(a_l[i] - b_l[i]));
                        worst = fmaxf(worst, fabsf(a_r[i] - b_r[i]));
                    }
                }
                inst_close(&a);
                inst_close(&b);
            }
        }
        FAIL_FX(worst < 1e-3f, "differs by %g at a fraction of 1.0",
                (double)worst);
    }
}

/* After the position jumps, the oscillators glide onto it without sweeping
 * much faster than they ever do: at most about 75 cents at half depth and 150
 * at full. Four seconds later they are where an effect that had never jumped
 * is. */
static void test_jump_swing(void) {
    static const float rates[2] = {0.05f, 0.5f}; /* 32 beats, 2 beats */
    static const double cycle[2] = {32, 2};
    for (int k = 0; k < 4; k++) {
        const ps_fx_desc *d = find(swung[k].name);
        float most[2] = {0, 0};
        for (int r = 0; r < 2; r++) {
            for (int depth = 0; depth < 2; depth++) {
                for (int j = 1; j <= 4; j++) {
                    inst x = inst_open(d);
                    x.ctx.running = true;
                    inst_set(&x, rates[r], 0.5f + 0.5f * (float)depth,
                             swung[k].third);
                    pitch p = pitch_start();
                    int at = SEC / PS_BLOCK; /* the jump, in blocks */
                    double jump = cycle[r] * j / 8;
                    for (int q = 0; q < at; q++) {
                        x.pos = song_pos(q, 120);
                        pitch_block(&p, &x, k, 0);
                    }
                    for (int q = at; q < 2 * at; q++) {
                        x.pos = song_pos(q, 120) + jump;
                        pitch_block(&p, &x, k, 1);
                    }
                    inst_close(&x);
                    most[depth] = fmaxf(most[depth], p.cents);
                }
            }
        }
        if (getenv("PS_FX_REPORT")) {
            printf("jump swing %-15s %6.1f %6.1f cents\n", d->name,
                   (double)most[0], (double)most[1]);
        }
        FAIL_FX(most[0] < 80 && most[1] < 155, "swing %.0f and %.0f cents",
                (double)most[0], (double)most[1]);

        inst a = inst_open(d), b = inst_open(d);
        a.ctx.running = b.ctx.running = true;
        inst_set(&a, 0.5f, 1, swung[k].third);
        inst_set(&b, 0.5f, 1, swung[k].third);
        float in[PS_BLOCK], a_l[PS_BLOCK], a_r[PS_BLOCK], b_l[PS_BLOCK],
            b_r[PS_BLOCK];
        uint32_t seed = 3;
        float worst = 0;
        for (int q = 0; q < 6 * SEC / PS_BLOCK; q++) {
            int jumped = q >= SEC / PS_BLOCK;
            make_noise(in, PS_BLOCK, 0.25f, seed += 7);
            a.pos = song_pos(q, 120) + (jumped ? 1.0 : 0.0);
            b.pos = song_pos(q, 120) + 1.0;
            inst_run(&a, in, in, a_l, a_r, PS_BLOCK, NULL);
            inst_run(&b, in, in, b_l, b_r, PS_BLOCK, NULL);
            if (q >= 5 * SEC / PS_BLOCK) {
                for (int i = 0; i < PS_BLOCK; i++) {
                    worst = fmaxf(worst, fabsf(a_l[i] - b_l[i]));
                    worst = fmaxf(worst, fabsf(a_r[i] - b_r[i]));
                }
            }
        }
        inst_close(&a);
        inst_close(&b);
        FAIL_FX(worst < 2e-3f, "still %g away 4 s after a jump", (double)worst);
    }
}

int main(void) {
    test_jump_swing();
    test_running_swing();
    test_running_gain();
    return TEST_RESULT();
}
