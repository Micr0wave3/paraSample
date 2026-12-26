/* The performance effects. Most tests feed a ramp whose level is the number of
 * the frame, so that the output tells which frame is being played. */
#include "fx_harness.h"

#define SEC PS_FS
#define LEN (8 * SEC) /* multiple of PS_BLOCK */
#define SLOPE (1.0f / LEN)
#define FADE 240
#define BEAT 24000 /* frames at 120 bpm */

static float in[LEN], out_l[LEN], out_r[LEN];

static float step_at(int i, int n) {
    return ((float)i + 0.5f) / (float)n;
}

static void ramp(void) {
    for (int i = 0; i < LEN; i++) {
        in[i] = (float)i * SLOPE;
    }
}

static void run(const char *name, float a, float b, float c, float bpm) {
    inst x = inst_open(find(name));
    x.ctx.bpm = bpm;
    inst_set(&x, a, b, c);
    inst_run(&x, in, in, out_l, out_r, LEN, NULL);
    inst_close(&x);
}

/* The frame that is heard at frame i. */
static double heard(int i) {
    return (double)out_l[i] * LEN;
}

/* Frames of a note, halved until it fits. */
static double frames_of(double beats, double bpm, double most) {
    double f = 60 * beats / bpm * SEC;
    while (f > most) {
        f /= 2;
    }
    return f;
}

/* The largest distance between what is heard and want(i), i in [from, to). */
static double apart(int from, int to, double (*want)(int, const double *),
                    const double *arg) {
    double worst = 0;
    for (int i = from; i < to; i++) {
        worst = fmax(worst, fabs(heard(i) - want(i, arg)));
    }
    return worst;
}

static double live(int i, const double *arg) {
    (void)arg;
    return i;
}

static double shifted(int i, const double *arg) {
    return i + arg[0];
}

/* --- Loop roll ------------------------------------------------------------------ */

/* The first length of each hold is heard live, and every later one is the same
 * again, sample for sample from the end of the 5 ms join on. */
static void test_roll(void) {
    static const double beats[9] = {0, 2, 1, 0.5, 0.25, 1.0 / 6, 0.125,
                                    1.0 / 12, 0.0625};
    static const float tempos[3] = {61, 120, 174.3f};
    const ps_fx_desc *d = find("Loop roll");
    make_noise(in, LEN, 0.5f, 5);
    for (int t = 0; t < 3; t++) {
        for (int k = 0; k < 9; k++) {
            for (int h = 0; h < 5; h += 2) {
                run(d->name, step_at(k, 9), step_at(h, 5), 0.5f, tempos[t]);
                double length = k ? frames_of(beats[k], (double)tempos[t], 64512)
                                  : LEN;
                double hold = 60.0 * SEC / (double)tempos[t] * (1 << h);
                hold = fmax(hold, 2 * length);
                int pieces = (int)lrint(hold / length), bad = 0;
                for (int p = 0; p * length < LEN - length - 2; p++) {
                    int start = (int)lrint(p / pieces * hold);
                    int line = (int)lrint(p * length);
                    int from = p % pieces == 0 && p == 0 ? 0 : line + FADE + 1;
                    int to = (int)((p + 1) * length) - 1;
                    /* lines are on the nearest frame, give or take one */
                    int same = 0;
                    for (int off = -1; off <= 1 && !same; off++) {
                        same = 1;
                        for (int i = from; i < to && same; i++) {
                            int j = p % pieces ? start + i - line + off : i;
                            same = j >= 0 && fabsf(out_l[i] - in[j]) < 2e-8f;
                        }
                    }
                    bad += !same;
                }
                FAIL_FX(bad == 0, "%d pieces not exact: length %d, hold %d, %.0f bpm",
                        bad, k, h, (double)tempos[t]);
            }
        }
    }
}

/* K3: the roll fades by 24 dB over the hold, or comes up from there. */
static void test_roll_level(void) {
    const ps_fx_desc *d = find("Loop roll");
    for (int i = 0; i < LEN; i++) {
        in[i] = 0.5f;
    }
    for (int k = 0; k < 5; k++) {
        run(d->name, 0.5f, 0.5f, 0.25f * (float)k, 120);
        float tilt = 12 * (float)k - 24;
        for (int q = 1; q < 8; q++) {
            float at = (float)q / 8;
            float want = tilt < 0 ? tilt * at : tilt * (at - 1);
            NEAR(db(out_l[4 * BEAT + q * BEAT / 2] / 0.5f), want, 0.1f);
        }
    }
}

/* Inserted in the middle of a bar: live to the next line of the length and for
 * one length more, then that piece repeats. */
static void test_roll_inserted(void) {
    ramp();
    inst x = inst_open(find("Loop roll"));
    x.ctx.running = true;
    x.pos = 80000.3; /* quarters of a beat: the next line after 4800 frames */
    inst_run(&x, in, in, out_l, out_r, LEN, NULL);
    inst_close(&x);
    BELOW(apart(0, 10798, live, NULL), 0.1f);
    double off = -6000;
    BELOW(apart(10803 + FADE, 16798, shifted, &off), 3.1f);
    off = -12000;
    BELOW(apart(16803 + FADE, 22798, shifted, &off), 3.1f);
}

/* The length is changed in the middle of a piece: the kept piece goes on, from
 * where the new grid has it. */
static void test_roll_shorter(void) {
    const ps_fx_desc *d = find("Loop roll");
    ramp();
    inst x = inst_open(d);
    inst_set(&x, step_at(3, 9), 0.5f, 0.5f); /* 12000 frames */
    const int turn = 4 * BEAT + 2 * 12000 + 8000;
    inst_run(&x, in, in, out_l, out_r, turn, NULL);
    d->set(x.state, 0, step_at(4, 9)); /* 6000 */
    inst_run(&x, in + turn, in + turn, out_l + turn, out_r + turn, SEC, NULL);
    inst_close(&x);
    double off = -24000 - 6000;
    BELOW(apart(turn + 2000 + FADE, 4 * BEAT + 2 * 12000 + 11990, shifted, &off), 1.1f);
}

/* --- Gate stutter ------------------------------------------------------------------ */

static void test_stutter(void) {
    static const double beats[5] = {0.5, 1.0 / 3, 0.25, 1.0 / 6, 0.125};
    static const int picked[5] = {0x0, 0x8, 0xA, 0xE, 0xF};
    const ps_fx_desc *d = find("Gate stutter");
    ramp();
    for (int k = 0; k < 5; k++) {
        for (int m = 0; m < 5; m++) {
            run(d->name, step_at(k, 5), 1, step_at(m, 5), 120);
            double length = beats[k] * BEAT;
            for (int beat = 0; beat < 15; beat++) {
                int start = beat * BEAT, on = picked[m] >> (beat % 4) & 1;
                int pieces = (int)lrint(1 / beats[k]);
                double worst = 0;
                for (int p = 0; p < pieces; p++) {
                    int line = start + (int)lrint(p * length);
                    double off = on ? -p * length : 0;
                    worst = fmax(worst, apart(line + (beat || p ? FADE + 1 : 0),
                                              line + (int)length - 1, shifted, &off));
                }
                FAIL_FX(worst < 1.1, "beat %d, length %d, beats %d: %.1f frames off",
                        beat, k, m, worst);
            }
        }
    }
    /* K2: the share of each piece that is let through. */
    for (int i = 0; i < LEN; i++) {
        in[i] = 0.5f;
    }
    for (int k = 0; k < 5; k++) {
        run(d->name, 0.5f, 0.25f * (float)k, 1, 120);
        int open = 0;
        for (int i = 4 * BEAT; i < 8 * BEAT; i++) {
            open += out_l[i] > 0.25f;
        }
        NEAR((float)open / (4 * BEAT), 0.1f + 0.225f * (float)k, 0.01f);
        /* and nothing at all at the end of each */
        CHECK(k == 4 || out_l[5 * BEAT - 10] == 0.0f);
    }
}

/* --- Scatter ------------------------------------------------------------------------- */

enum { AGAIN, BEFORE, BACK, HALF, TWICE };
static const int patterns[8][8] = {
    {AGAIN, AGAIN, AGAIN, AGAIN, AGAIN, AGAIN, AGAIN, AGAIN},
    {BACK, AGAIN, BACK, AGAIN, BACK, AGAIN, BACK, AGAIN},
    {TWICE, AGAIN, TWICE, BEFORE, TWICE, AGAIN, TWICE, BEFORE},
    {BEFORE, BACK, AGAIN, TWICE, BACK, BEFORE, TWICE, AGAIN},
    {AGAIN, TWICE, BACK, HALF, AGAIN, TWICE, BACK, HALF},
    {HALF, AGAIN, HALF, TWICE, HALF, AGAIN, HALF, TWICE},
    {BACK, BACK, BACK, BACK, BACK, BACK, BACK, BACK},
    {BACK, HALF, TWICE, HALF, BACK, HALF, TWICE, HALF},
};

/* What frame t of a step that starts at arg[0], arg[1] long, plays. */
static double scattered(int i, const double *arg) {
    double start = arg[0], length = arg[1], t = i - start;
    switch ((int)arg[2]) {
    case AGAIN: return start - length + t;
    case BEFORE: return start - 2 * length + t;
    case BACK: return start - 1 - t;
    case HALF: return start - length + t / 2;
    case TWICE: return start - length + fmod(t, length / 2);
    default: return i;
    }
}

static void test_scatter(void) {
    static const double beats[5] = {0.75, 0.5, 0.25, 1.0 / 6, 0.125};
    static const int order[8] = {7, 3, 5, 1, 6, 2, 4, 0};
    const ps_fx_desc *d = find("Scatter");
    ramp();
    for (int p = 0; p < 8; p++) {
        for (int k = 0; k < 5; k++) {
            for (int a = 0; a < 9; a += k == 2 ? 1 : 8) {
                /* at 60 bpm 3/4 beat does not fit and is halved */
                float bpm = k == 0 && a == 8 ? 60 : 120;
                run(d->name, step_at(p, 8), (float)a / 8, step_at(k, 5), bpm);
                double length = frames_of(beats[k], (double)bpm, 21504);
                int steps = (int)(LEN / length);
                steps = steps < 24 ? steps : 24;
                for (int s = 0; s < steps; s++) {
                    int kind = patterns[p][s % 8];
                    int there = s >= (kind == BEFORE ? 2 : 1);
                    double arg[3] = {s * length, length,
                                     there && order[s % 8] < a ? kind : -1};
                    int half = (int)(arg[0] + length / 2);
                    double worst = fmax(
                        apart((int)arg[0] + (s ? FADE + 1 : 0), half - 1, scattered, arg),
                        apart(half + FADE + 1, (int)(arg[0] + length) - 1, scattered,
                              arg));
                    FAIL_FX(worst < 1.6, "pattern %d, amount %d, step %d of length "
                            "%d: %.1f frames off", p, a, s, k, worst);
                }
            }
        }
    }
}

/* --- Tape stop -------------------------------------------------------------------------- */

/* arg: where it starts, how long it takes. */
static double stopping(int i, const double *arg) {
    double t = i + 1 - arg[0];
    return arg[0] - 3 + t - t * t / (2 * arg[1]);
}

static double starting(int i, const double *arg) {
    double t = i - arg[0];
    return arg[0] - 3 + t * t / (2 * arg[1]);
}

static void test_tape_stop(void) {
    static const double beats[5] = {0.25, 0.5, 1, 2, 4};
    const ps_fx_desc *d = find("Tape stop");
    ramp();
    for (int k = 0; k < 5; k++) {
        for (int e = 0; e < 4; e++) {
            for (int u = 0; u < 3; u++) {
                run(d->name, step_at(k, 5), step_at(e, 5), 0.5f * (float)u, 120);
                int cycle = BEAT << e;
                double stop = fmin(beats[k] * BEAT, 0.75 * cycle);
                double start = fmin(0.5 * u * BEAT, cycle - stop);
                double arg[2] = {cycle - stop, stop}, brg[2] = {cycle, start};
                int from = (int)(cycle - stop);
                double a = apart(0, from, live, NULL);
                double b = apart(from + FADE, from + (int)(0.85 * stop), stopping, arg);
                FAIL_FX(a < 0.1 && b < 3, "K1 %d, K2 %d: %.1f frames off live, %.1f in "
                        "the stop", k, e, a, b);
                FAIL_FX(fabs(heard(cycle - 1)) < 0.02 * cycle, "K1 %d, K2 %d: not at "
                        "a halt on the line", k, e);
                int back = cycle + (int)start + FADE + 2;
                if (u && start > 1000) {
                    double c = apart(cycle + (int)(start / 7) + FADE, back - FADE - 2,
                                     starting, brg);
                    FAIL_FX(c < 3, "K1 %d, K2 %d: %.1f frames off in the start", k, e, c);
                }
                int end = 2 * cycle - (int)stop;
                if (end <= LEN && back < end) {
                    FAIL_FX(apart(back, end, live, NULL) < 0.1, "K1 %d, K2 %d, K3 %d: "
                            "not live again", k, e, u);
                }
            }
        }
    }
}

/* K2 at the top: stops at once, stays silent, and comes back when it is turned
 * down. The same for the back spin. */
static void test_hold(void) {
    static const char *const names[2] = {"Tape stop", "Back spin"};
    ramp();
    for (int e = 0; e < 2; e++) {
        const ps_fx_desc *d = find(names[e]);
        inst x = inst_open(d);
        inst_set(&x, 0.5f, step_at(3, 5), 0); /* every 8 beats */
        inst_run(&x, in, in, out_l, out_r, SEC, NULL);
        BELOW(apart(0, SEC, live, NULL), 0.1f);
        d->set(x.state, 1, 1);
        inst_run(&x, in + SEC, in + SEC, out_l + SEC, out_r + SEC, 2 * SEC, NULL);
        CHECK(out_l[SEC + SEC / 4] != 0.0f);
        FAIL_FX(peak(out_l + 2 * SEC, SEC) == 0.0f, "not silent on hold");
        d->set(x.state, 1, step_at(3, 5));
        int from = 3 * SEC;
        inst_run(&x, in + from, in + from, out_l + from, out_r + from, SEC / 4, NULL);
        BELOW(apart(from + 3000, from + SEC / 4, live, NULL), 0.1f);
        inst_close(&x);
    }
}

/* --- Back spin ---------------------------------------------------------------------------- */

/* arg: where it starts, how long it takes, the first speed. */
static double spinning(int i, const double *arg) {
    double t = i - arg[0];
    return arg[0] - 3 - arg[2] * (t - 0.375 * t * t / arg[1]);
}

static void test_back_spin(void) {
    static const double beats[5] = {0.25, 1.0 / 3, 0.5, 0.75, 1};
    const ps_fx_desc *d = find("Back spin");
    ramp();
    for (int k = 0; k < 5; k++) {
        for (int e = 1; e < 4; e++) {
            for (int v = 0; v < 3; v++) {
                run(d->name, step_at(k, 5), step_at(e, 5), 0.5f * (float)v, 120);
                int cycle = BEAT << e;
                double stop = beats[k] * BEAT, from = cycle - stop;
                double room = fmin(from, 65536 - stop) - 512;
                double arg[3] = {from, stop, fmin(1 + 1.5 * v, room / (0.625 * stop))};
                double a = apart(0, (int)from, live, NULL);
                /* its low-pass is late by a few frames */
                double b = apart((int)from + FADE + 2, cycle - FADE - PS_BLOCK - 2, spinning, arg);
                FAIL_FX(a < 0.1 && b < 9, "K1 %d, K2 %d, K3 %d: %.1f frames off "
                        "live, %.1f in the spin", k, e, v, a, b);
                FAIL_FX(apart(cycle + FADE + 2, cycle + (int)from, live, NULL) < 0.1,
                        "not live again");
            }
        }
    }
    /* Hold from the start: nothing to spin back to yet, so it waits until
     * there is: the 12000 frames at speed 1 need 7500, and 512 to spare. */
    run(d->name, 0.5f, 1, 1, 120);
    BELOW(apart(0, 8010, live, NULL), 0.1f);
    double arg[3] = {8032, 12000, 1};
    BELOW(apart(8064 + FADE, 8032 + 12000 - 2 * FADE, spinning, arg), 40);
    /* At four times the speed 15 kHz would fold to 12 kHz and lower. */
    make_sine(in, LEN, 15000, 0.5f);
    run(d->name, 0.5f, 0.5f, 1, 120);
    BELOW(db(peak(out_l + 4 * BEAT - 11000, 10000) / 0.5f), -20);
}

/* --- Downer --------------------------------------------------------------------------------- */

static void test_downer(void) {
    static const double beats[5] = {0.25, 0.5, 1, 2, 4};
    const ps_fx_desc *d = find("Downer");
    ramp();
    for (int k = 0; k < 5; k++) {
        for (int e = 0; e < 3; e++) {
            for (int c = 0; c < 5; c++) {
                run(d->name, step_at(k, 5), 0.5f * (float)e, 0.25f * (float)c, 120);
                double cycle = beats[k] * BEAT, worst = 0;
                int n = (int)cycle, line = LEN / n > 1 ? n : 0;
                double at = line - (e ? 3 : 0), curve = 0.25 * c;
                for (int i = 0; i < n - 1; i++) {
                    double t = i / cycle, soon = 1 - pow(1 - t, 3), late = t * t * t;
                    double shape = curve < 0.5 ? late + 2 * curve * (t - late)
                                               : t + (2 * curve - 1) * (soon - t);
                    if (i > FADE) {
                        worst = fmax(worst, fabs(heard(line + i) - at));
                    }
                    at += pow(2, -0.75 * e * shape);
                }
                FAIL_FX(worst < 4 + 1e-4 * n, "K1 %d, K2 %d, K3 %d: %.1f frames off",
                        k, e, c, worst);
            }
        }
    }
}

/* --- All ---------------------------------------------------------------------------------------- */

/* The song jumps about and changes its tempo, a few times a second: nothing
 * clicks, and nothing that has left the memory is played. */
static void test_jumps(void) {
    static const struct {
        const char *name;
        float speed; /* fastest playback */
    } all[6] = {{"Loop roll", 1}, {"Scatter", 1},   {"Tape stop", 1},
                {"Downer", 1},    {"Back spin", 4}, {"Gate stutter", 1}};
    for (int e = 0; e < 6; e++) {
        const ps_fx_desc *d = find(all[e].name);
        for (int k = 0; k < 3; k++) {
            uint32_t seed = 9;
            inst x = inst_open(d);
            x.ctx.running = true;
            inst_set(&x, 0.5f * (float)k, 0.5f, e == 5 ? 1 : 0.5f);
            make_sine(in, LEN, 200, 0.5f);
            for (int at = 0; at < LEN;) {
                int n = PS_BLOCK * (20 + (int)(100 * (1 + rnd(&seed))));
                n = n < LEN - at ? n : LEN - at;
                x.ctx.bpm = 150 + 110 * rnd(&seed);
                x.pos = 40 + 30 * (double)rnd(&seed);
                inst_run(&x, in + at, in + at, out_l + at, out_r + at, n, NULL);
                at += n;
            }
            inst_close(&x);
            float worst = 0;
            for (int i = 1; i < LEN; i++) {
                worst = fmaxf(worst, fabsf(out_l[i] - out_l[i - 1]));
            }
            /* the tone itself 0.0131 at speed 1, a fade between opposite
             * phases 1/240, an edge of the gate 0.5/48 */
            float most = 0.0131f * all[e].speed + 0.0045f + (e == 5 ? 0.0105f : 0);
            FAIL_FX(worst < most, "step of %.4f, K1 %.1f", (double)worst, 0.5 * k);
            CHECK(peak(out_l, LEN) < 0.52f);
        }
    }
}

/* The song goes back again and again before the cycle is over: the head starts
 * anew each time, and does not fall back until it leaves the memory. */
static void test_downer_never_lost(void) {
    ramp();
    inst x = inst_open(find("Downer"));
    x.ctx.running = true;
    inst_set(&x, 1, 1, 1);
    double most = 0;
    for (int at = 0; at < LEN; at += BEAT) {
        x.pos = 4.02;
        inst_run(&x, in + at, in + at, out_l + at, out_r + at, BEAT, NULL);
        for (int i = at + FADE; i < at + BEAT; i++) {
            most = fmax(most, fabs(i - heard(i)));
        }
    }
    inst_close(&x);
    BELOW(most, 0.65f * BEAT);
}

int main(void) {
    test_roll();
    test_roll_level();
    test_roll_inserted();
    test_roll_shorter();
    test_stutter();
    test_scatter();
    test_tape_stop();
    test_hold();
    test_back_spin();
    test_downer();
    test_downer_never_lost();
    test_jumps();
    return TEST_RESULT();
}
