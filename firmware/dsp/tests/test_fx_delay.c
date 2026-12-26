/* The delays: times against the tempo, feedback, what a change of time does,
 * and the character of each. K3 at 1 leaves the wet signal alone. */
#include "fx_harness.h"

#define SEC PS_FS
#define LEN (24 * SEC) /* multiple of PS_BLOCK */
#define SIZE 65536     /* frames of memory; times stop 512 short of it */

static float in[LEN], out_l[LEN], out_r[LEN];

static const float tempos[5] = {40, 89, 120, 137.3f, 300};

/* A note length in frames: halved until the memory holds it. */
static double frames_of(double beats, double bpm, double most) {
    double n = beats * 60 * SEC / bpm;
    while (n > most) {
        n /= 2;
    }
    return n;
}

/* Middle of step i of a knob with n steps. */
static float step_at(int i, int n) {
    return ((float)i + 0.5f) / (float)n;
}

/* Position of the largest sample of x[from, to). */
static int largest(const float *x, int from, int to) {
    int at = from;
    for (int i = from; i < to; i++) {
        at = fabsf(x[i]) > fabsf(x[at]) ? i : at;
    }
    return at;
}

static void impulse(int n, int at, float amp) {
    memset(in, 0, (size_t)n * sizeof *in);
    in[at] = amp;
}

/* Runs `in` through the effect at these settings. */
static void run(const char *name, float a, float b, float c, float bpm, int n) {
    inst x = inst_open(find(name));
    x.ctx.bpm = bpm;
    inst_set(&x, a, b, c);
    inst_run(&x, in, in, out_l, out_r, n, NULL);
    inst_close(&x);
}

static const double times[9] = {0.125, 0.25, 1.0 / 3, 0.5, 0.75,
                                1,     4.0 / 3, 1.5, 2};

/* The first echo comes one note length after the sound, within a frame. */
static void test_times(void) {
    static const char *const names[3] = {"Sync delay", "Tape echo", "Cloud delay"};
    const int at = 1000, n = 3 * SEC;
    for (int e = 0; e < 3; e++) {
        const ps_fx_desc *d = find(names[e]);
        for (int t = 0; t < 5; t++) {
            for (int k = 0; k < 9; k++) {
                double want = frames_of(times[k], (double)tempos[t], SIZE - 512);
                impulse(n, at, 0.5f);
                run(names[e], step_at(k, 9), 0, 1, tempos[t], n);
                double got = largest(out_l, 0, n) - at;
                /* The tape's wow moves the time by up to 13 frames, and its
                 * filters are 4 frames late; see test_tape_centre. */
                double most = e == 1 ? 18 : 1;
                FAIL_FX(fabs(got - want) <= most,
                        "echo after %.0f frames, not %.1f, at %g bpm", got,
                        want, (double)tempos[t]);
                FAIL_FX(largest(out_r, 0, n) - at == got, "sides differ");
            }
        }
    }
}

/* Over whole turns of the wow (0.6 Hz) the tape's delay is the note length. */
static void test_tape_centre(void) {
    const int n = 20 * SEC, every = SEC / 2;
    memset(in, 0, (size_t)n * sizeof *in);
    for (int i = 0; i < n; i += every) {
        in[i] = 0.5f;
    }
    run("Tape echo", step_at(1, 9), 0, 1, 120, n); /* 6000 frames */
    double sum = 0, low = 1e9, high = 0;
    int count = 0;
    for (int i = 10 * every; i < 40 * every; i += every, count++) {
        /* 15 s, nine turns; centre of gravity of the echo */
        double m = 0, w = 0;
        for (int k = 5900; k < 6100; k++) {
            double p = (double)out_l[i + k] * (double)out_l[i + k];
            m += p * k;
            w += p;
        }
        sum += m / w;
        low = fmin(low, m / w);
        high = fmax(high, m / w);
    }
    /* The two low-pass poles and the smearing come to 3 frames. */
    NEAR((float)(sum / count), 6003, 1.5f);
    CHECK(high - low > 10 && high - low < 28);
}

static void test_control_times(void) {
    static const double left[13] = {0.125, 1.0 / 6, 0.25, 1.0 / 3, 0.375,
                                    0.5, 2.0 / 3, 0.75, 1, 1.25, 4.0 / 3, 1.5, 2};
    static const double ratio[9] = {0.25, 1.0 / 3, 0.5, 2.0 / 3, 0.75,
                                    1, 4.0 / 3, 1.5, 2};
    const ps_fx_desc *d = find("Time-control delay");
    const int n = 2 * SEC;
    for (int t = 0; t < 5; t++) {
        for (int k = 0; k < 13; k++) {
            for (int r = 0; r < 9; r += k == 5 ? 1 : 4) {
                impulse(n, 0, 0.5f);
                run(d->name, step_at(k, 13), 0, step_at(r, 9), tempos[t], n);
                double want_l = frames_of(left[k], (double)tempos[t], SIZE - 512);
                double want_r = frames_of(left[k] * ratio[r], (double)tempos[t],
                                          SIZE - 512);
                double got_l = largest(out_l, 32, n), got_r = largest(out_r, 32, n);
                FAIL_FX(fabs(got_l - want_l) <= 1 && fabs(got_r - want_r) <= 1,
                        "echoes after %.0f %.0f frames, not %.1f %.1f", got_l,
                        got_r, want_l, want_r);
            }
        }
    }
}

/* Every rhythm: echoes on its sixteenths and nowhere else, and all of it
 * again, at the level of the feedback, two beats later. */
static void test_pattern(void) {
    static const char *const rhythms[8] = {
        "...x...x", "..x..x.x", ".x.x.x.x", ".x..x..x",
        "x.xx.x..", ".xx.xx.x", "xxx.x.x.", "xxxxxxxx"};
    const ps_fx_desc *d = find("Pattern delay");
    const int n = 4 * SEC;
    for (int t = 0; t < 5; t++) {
        double step = frames_of(2, (double)tempos[t], SIZE - 512) / 8;
        for (int k = 0; k < 8; k++) {
            impulse(n, 0, 0.5f);
            run(d->name, step_at(k, 8), 0.5f, 1, tempos[t], n);
            for (int s = 0; s < 8; s++) {
                float level[2];
                for (int round = 0; round < 2; round++) {
                    int at = (int)lrint(step * (s + 1 + 8 * round));
                    int p = largest(out_l, at - 40, at + 40);
                    level[round] = fabsf(out_l[p]) + fabsf(out_r[p]);
                    if (rhythms[k][s] == 'x') {
                        FAIL_FX(abs(p - at) <= 1 + round, "rhythm %d: step %d at %d, "
                                "not %d", k, s, p, at);
                    } else {
                        FAIL_FX(level[round] < 1e-3f, "rhythm %d: echo on step %d",
                                k, s);
                    }
                }
                if (rhythms[k][s] == 'x') {
                    NEAR(level[1] / level[0], 0.45f, 0.01f);
                }
            }
        }
    }
}

static const double reverse_beats[7] = {0.125, 0.25, 1.0 / 3, 0.5, 2.0 / 3, 0.75, 1};

/* On each line of the grid the last length plays backwards: what sounded `a`
 * frames before the line sounds `a` frames after it. */
static void test_reverse(void) {
    const ps_fx_desc *d = find("Reverse delay");
    const int n = 4 * SEC;
    for (int t = 0; t < 5; t++) {
        for (int k = 0; k < 7; k++) {
            double length = frames_of(reverse_beats[k], (double)tempos[t],
                                      SIZE / 2 - 1024);
            int line = (int)lrint(2 * length);
            for (int part = 1; part < 4; part++) {
                int a = (int)(length * 0.25 * part) + 1;
                if (a < 500) {
                    continue; /* in the cross-fade */
                }
                impulse(n, line - a, 0.5f);
                run(d->name, step_at(k, 7), 0, 1, tempos[t], n);
                int p = largest(out_l, 0, n);
                FAIL_FX(abs(p - (line + a - 1)) <= 1, "echo at %d, not %d", p,
                        line + a - 1);
                NEAR(fabsf(out_l[p]), 0.45f, 0.001f);
            }
        }
    }
    /* With the song running the lines are those of the song, wherever the
     * effect was switched on. */
    inst x = inst_open(d);
    x.ctx.running = true;
    x.pos = 80000.3;
    inst_set(&x, step_at(6, 7), 0, 1); /* a beat, 24000 frames */
    int line = (int)lrint(1.7 * 24000);
    impulse(n, line - 5000, 0.5f);
    inst_run(&x, in, in, out_l, out_r, n, NULL);
    int p = largest(out_l, 0, n);
    FAIL_FX(abs(p - (line + 4999)) <= 3, "echo at %d, not %d", p, line + 4999);
    inst_close(&x);
}

/* K2: the second echo against the first. */
static void test_feedback(void) {
    static const char *const names[2] = {"Sync delay", "Time-control delay"};
    for (int e = 0; e < 2; e++) {
        for (int v = 0; v <= 4; v++) {
            impulse(SEC, 0, 0.5f);
            /* a quarter beat at 120 bpm */
            run(names[e], e ? step_at(2, 13) : step_at(1, 9), 0.25f * (float)v,
                1, 120, SEC);
            NEAR(out_l[12000] / out_l[6000], 0.225f * (float)v, 0.002f);
        }
    }
    /* Tape: less at the ends of the spectrum with every pass. The level of
     * three tones in echo 1 and echo 3. */
    static const float hz[3] = {40, 1000, 8000};
    float loss[3];
    for (int k = 0; k < 3; k++) {
        make_sine(in, SEC, hz[k], 0.1f);
        memset(in + 4800, 0, (size_t)(SEC - 4800) * sizeof *in);
        run("Tape echo", step_at(1, 9), 0.9f, 1, 120, SEC);
        loss[k] = db(rms(out_l + 18000 + 1200, 2400)) -
                  db(rms(out_l + 6000 + 1200, 2400));
    }
    NEAR(loss[1], -1.8f - 0.6f, 0.5f); /* 0.9 a round, and the poles */
    BELOW(loss[0] - loss[1], -10);
    BELOW(loss[2] - loss[1], -15);
}

/* A steady offset at the input comes out of the echoes no larger, at the
 * highest feedback. */
static void test_no_dc(void) {
    static const char *const names[6] = {"Sync delay", "Tape echo",
        "Time-control delay", "Pattern delay", "Reverse delay", "Cloud delay"};
    for (int e = 0; e < 6; e++) {
        const ps_fx_desc *d = find(names[e]);
        for (int i = 0; i < 20 * SEC; i++) {
            in[i] = 0.25f;
        }
        run(names[e], 0.5f, 1, 1, 120, 20 * SEC);
        double mean = 0;
        for (int i = 18 * SEC; i < 20 * SEC; i++) {
            mean += (double)out_l[i] / (2 * SEC);
        }
        /* The rhythm of the pattern delay is four echoes, all in phase. */
        FAIL_FX(fabs(mean) < 0.75, "0.25 becomes %.2f", mean);
    }
}

/* Largest pitch deviation in cents of a tone of `hz` in x[from, to), taken
 * over ten cycles at a time where the level is up. */
static float bend(const float *x, int from, int to, float hz) {
    double cross[11];
    int have = 0;
    float worst = 0;
    for (int i = from + 1; i < to; i++) {
        if (x[i - 1] < 0 && x[i] >= 0) {
            double t = i - 1 + (double)(x[i - 1] / (x[i - 1] - x[i]));
            if (have == 11) {
                memmove(cross, cross + 1, 10 * sizeof *cross);
                have = 10;
            }
            cross[have++] = t;
            if (have == 11) {
                double got = 10.0 * SEC / (cross[10] - cross[0]);
                worst = fmaxf(worst, fabsf(1200 * log2f((float)got / hz)));
            }
        }
    }
    return worst;
}

static float max_step(const float *x, int from, int to) {
    float m = 0;
    for (int i = from; i < to; i++) {
        m = fmaxf(m, fabsf(x[i] - x[i - 1]));
    }
    return m;
}

/* A change of tempo in mid-flight: no click, and the new time afterwards. The
 * tape glides, bending the pitch by up to an octave; the pitch of the others
 * stays. The song jumps at the same moment, which only the reverse delay
 * notices. */
static void test_tempo_change(void) {
    static const char *const names[6] = {"Sync delay", "Tape echo",
        "Time-control delay", "Pattern delay", "Reverse delay", "Cloud delay"};
    static const float second[2] = {90, 187};
    for (int e = 0; e < 6; e++) {
        const ps_fx_desc *d = find(names[e]);
        for (int t = 0; t < 2; t++) {
            inst x = inst_open(d);
            x.ctx.running = true;
            inst_set(&x, 0.5f, 0, 1);
            make_sine(in, 9 * SEC, 480, 0.25f);
            inst_run(&x, in, in, out_l, out_r, 3 * SEC, NULL);
            x.ctx.bpm = second[t];
            x.pos += 1.37;
            inst_run(&x, in + 3 * SEC, in + 3 * SEC, out_l + 3 * SEC,
                     out_r + 3 * SEC, 6 * SEC, NULL);
            float steady = fmaxf(max_step(out_l, 2 * SEC, 3 * SEC),
                                 max_step(out_l, 7 * SEC, 9 * SEC));
            float moving = max_step(out_l, 3 * SEC, 7 * SEC);
            FAIL_FX(moving - (e == 1 ? 2.1f : 1.0f) * steady < 0.01f,
                    "step of %g at a change of tempo, %g before", (double)moving,
                    (double)steady);
            if (e == 1) {
                float most = bend(out_l, 3 * SEC, 7 * SEC, 480);
                FAIL_FX(most > 300 && most < 1230, "bend of %.0f cents",
                        (double)most);
                BELOW(bend(out_l, 7 * SEC, 9 * SEC, 480), 5);
            } else if (e < 3) {
                /* Clear of the cross-fade itself, where two phases mix. */
                BELOW(bend(out_l, 3 * SEC + 1500, 9 * SEC, 480), 1);
            }
            /* The delay of a click sent now. */
            if (e < 3) {
                impulse(3 * SEC, 3 * SEC / 2, 0.5f); /* the tone has gone */
                inst_run(&x, in, in, out_l, out_r, 3 * SEC, NULL);
                double beats = e == 2 ? 2.0 / 3 : 0.75;
                double want = frames_of(beats, (double)second[t], SIZE - 512);
                int p = largest(out_l, 3 * SEC / 2 + 32, 3 * SEC) - 3 * SEC / 2;
                FAIL_FX(fabs(p - want) <= (e == 1 ? 18 : 1), "echo at %d, not %.1f",
                        p, want);
            }
            inst_close(&x);
        }
    }
}

/* Reverse: lines come close together when the song jumps, starts or stops, when
 * its position is a few frames off now and then, or while K1 turns. Each join is
 * still a fade of 10 ms, and the pieces go on being those of the grid. */
static void test_reverse_close_lines(void) {
    const ps_fx_desc *d = find("Reverse delay");
    uint32_t seed = 4;
    for (int c = 0; c < 60; c++) {
        make_sine(in, 6 * SEC, 213, 0.5f);
        inst x = inst_open(d);
        int kind = c / 12, k = c % 12;
        x.ctx.running = kind != 1;
        inst_set(&x, 0.5f, 0.5f, 1);
        /* some blocks after a line that lies at 4 s */
        const int turn = 4 * SEC + PS_BLOCK * k;
        inst_run(&x, in, in, out_l, out_r, turn, NULL);
        for (int at = turn; at < 6 * SEC; at += PS_BLOCK) {
            double p = x.pos;
            if (at == turn && kind == 0) {
                p = x.pos = 20 - 0.0006 * k; /* back to just before a line */
            }
            if (kind == 1) { /* the song starts, and stops soon after */
                x.ctx.running = at < turn + PS_BLOCK * 3 * k;
            }
            if (kind == 2) {
                x.pos += 4 * (double)rnd(&seed) * 2 / SEC; /* 4 frames */
            }
            if (kind == 3) {
                d->set(x.state, 0, (float)(at - turn) / (2.1f * SEC));
            }
            if (kind == 4) {
                x.ctx.bpm = 120 + (float)k;
            }
            inst_run(&x, in + at, in + at, out_l + at, out_r + at, PS_BLOCK, NULL);
            if (kind == 2) {
                x.pos = p + 2.0 * PS_BLOCK / SEC;
            }
        }
        inst_close(&x);
        /* the tone itself 0.018, a fade between opposite phases 0.003 */
        float step = max_step(out_l, 3 * SEC, 6 * SEC);
        FAIL_FX(step < 0.03f, "case %d %d: step of %.3f", kind, k, (double)step);
    }
}

/* K1 goes from a beat to three quarters in the middle of the second piece: the
 * piece that comes then is where it would be had it begun on its line. The
 * input is a ramp whose level is the number of the frame. */
static void test_reverse_new_length(void) {
    const ps_fx_desc *d = find("Reverse delay");
    const int n = 2 * SEC, turn = 26400 / PS_BLOCK * PS_BLOCK, line = 18000;
    for (int i = 0; i < n; i++) {
        in[i] = (float)i / (float)n;
    }
    inst x = inst_open(d);
    inst_set(&x, 1, 0, 1);
    inst_run(&x, in, in, out_l, out_r, turn, NULL);
    d->set(x.state, 0, step_at(5, 7));
    inst_run(&x, in + turn, in + turn, out_l + turn, out_r + turn, n - turn, NULL);
    inst_close(&x);
    float worst = 0;
    /* 10 ms for the knob, 10 for the fade */
    for (int i = turn + 2000; i < 2 * line; i++) {
        float heard = out_l[i] / 0.9f * (float)n;
        worst = fmaxf(worst, fabsf(heard - (float)(2 * line - 1 - i)));
    }
    BELOW(worst, 2);
}

/* Every rhythm of the pattern delay, also those without the last sixteenth,
 * which feeds back all the same: a change of tempo, at once or slowly, is only
 * ever a cross-fade. */
static void test_pattern_tempo(void) {
    const ps_fx_desc *d = find("Pattern delay");
    /* All eight echoes have their new times 0.2 s after a change. */
    inst y = inst_open(d);
    inst_set(&y, 1, 0, 1);
    memset(in, 0, sizeof in);
    inst_run(&y, in, in, out_l, out_r, SEC / 2, NULL);
    y.ctx.bpm = 100;
    inst_run(&y, in, in, out_l, out_r, SEC / 5, NULL);
    in[0] = 0.5f;
    inst_run(&y, in, in, out_l, out_r, 2 * SEC, NULL);
    inst_close(&y);
    for (int k = 1; k < 9; k++) {
        int at = 7200 * k, p = largest(out_l, at - 400, at + 400);
        FAIL_FX(p == at, "echo %d at %d after a change of tempo, not %d", k, p, at);
    }
    static const float second[3] = {121, 90, 174};
    make_sine(in, 5 * SEC, 213, 0.5f);
    for (int k = 0; k < 8; k++) {
        for (int t = 0; t < 4; t++) {
            inst x = inst_open(d);
            inst_set(&x, step_at(k, 8), 0.5f, 1);
            inst_run(&x, in, in, out_l, out_r, 3 * SEC, NULL);
            for (int at = 3 * SEC; at < 5 * SEC; at += PS_BLOCK) {
                x.ctx.bpm = t < 3 ? second[t] : 120 + (float)(at - 3 * SEC) / SEC;
                inst_run(&x, in + at, in + at, out_l + at, out_r + at, PS_BLOCK,
                         NULL);
            }
            inst_close(&x);
            float step = max_step(out_l, 3 * SEC, 5 * SEC);
            FAIL_FX(step < 0.05f, "rhythm %d, tempo %d: step of %.3f", k, t,
                    (double)step);
        }
    }
}

/* Reverse: the song jumps back again and again, just before each line, so that
 * none is ever reached. The piece that plays must start anew before it is
 * overwritten: it always holds what sounded within the memory's length. */
static void test_reverse_never_lost(void) {
    const ps_fx_desc *d = find("Reverse delay");
    inst x = inst_open(d);
    x.ctx.running = true;
    x.ctx.bpm = 93; /* a beat is 30968 frames */
    inst_set(&x, 1, 0, 1);
    const int part = 28800;
    make_sine(in, 10 * part, 400, 0.25f);
    for (int k = 0; k < 10; k++) {
        x.pos = 7.02;
        inst_run(&x, in + k * part, in + k * part, out_l + k * part,
                 out_r + k * part, part, NULL);
    }
    FAIL_FX(max_step(out_l, 2 * part, 10 * part) < 0.0141f, "step of %g",
            (double)max_step(out_l, 2 * part, 10 * part));
    inst_close(&x);
}

/* Tape: 1 % third harmonic or so at full scale, and wow under 5 cents. */
static void test_tape_sound(void) {
    make_sine(in, 4 * SEC, 480, 1.0f);
    run("Tape echo", step_at(1, 9), 0, 1, 120, 4 * SEC);
    /* a tenth of a second, too short for the wow to smear the lines */
    float third = tone(out_l + 2 * SEC, SEC / 10, 1440) /
                  tone(out_l + 2 * SEC, SEC / 10, 480);
    CHECK(third > 0.004f && third < 0.02f);
    float wow = bend(out_l, SEC, 4 * SEC, 480);
    CHECK(wow > 1 && wow < 5);
}

/* Cloud: K2 spreads one sound over time and the two sides, and sends some of
 * it up an octave. */
static void test_cloud(void) {
    float spread[3], width[3], up[3];
    for (int v = 0; v < 3; v++) {
        float cloud = 0.5f * (float)v;
        /* 20 ms of noise; how far from the plain echo its energy lies, in
         * frames RMS */
        make_noise(in, 960, 0.5f, 3);
        memset(in + 960, 0, (size_t)(3 * SEC) * sizeof *in);
        run("Cloud delay", 0.5f, cloud, 1, 120, 3 * SEC);
        double far = 0, all = 0, side = 0;
        for (int i = 0; i < 3 * SEC; i++) {
            double p = (double)out_l[i] * (double)out_l[i];
            double q = (double)(out_l[i] - out_r[i]);
            all += p;
            side += q * q;
            far += p * (i - 18480.0) * (i - 18480.0);
        }
        spread[v] = (float)sqrt(far / all);
        width[v] = (float)(side / all);
        make_sine(in, 6 * SEC, 480, 0.25f);
        run("Cloud delay", 0.5f, cloud, 1, 120, 6 * SEC);
        up[v] = rms(out_l + 2 * SEC, 4 * SEC) > 0
                    ? tone(out_l + 2 * SEC, 4 * SEC, 960) : 0;
        /* grains at 960 Hz have random phases: use the band around it */
        double band = 0;
        for (int k = -20; k <= 20; k++) {
            double a = (double)tone(out_l + 2 * SEC, 4 * SEC, 960 + 0.5f * (float)k);
            band += a * a;
        }
        up[v] = (float)sqrt(band);
    }
    /* At 0 only the feedback, a quarter, comes later: a sixteenth of it. */
    BELOW(spread[0], 6000);
    BELOW(width[0], 1e-6f);
    BELOW(up[0], 1e-3f);
    CHECK(spread[1] > 1.4f * spread[0] && spread[2] > 1.4f * spread[1]);
    CHECK(width[1] > 0.02f && width[2] > width[1]);
    CHECK(up[1] > 0.01f && up[2] > up[1]);
}

/* K3: at 0.5 the dry signal is untouched and the echo 6 dB down. */
static void test_mix(void) {
    static const float dry[5] = {1, 1, 1, 0.5f, 0}, wet[5] = {0, 0.25f, 0.5f, 0.75f, 1};
    static const char *const names[4] = {"Sync delay", "Tape echo",
                                         "Reverse delay", "Cloud delay"};
    for (int e = 0; e < 4; e++) {
        for (int v = 0; v < 5; v++) {
            const ps_fx_desc *d = find(names[e]);
            const int n = SEC;
            float full;
            impulse(n, 11000, 0.5f);
            run(names[e], step_at(1, 9), 0, 1, 120, n);
            full = peak(out_l + 11500, 8000);
            run(names[e], step_at(1, 9), 0, 0.25f * (float)v, 120, n);
            FAIL_FX(fabsf(out_l[11000] - 0.5f * dry[v]) < 1e-4f, "dry %g",
                    (double)out_l[11000]);
            FAIL_FX(fabsf(peak(out_l + 11500, 8000) - full * wet[v]) < 1e-3f,
                    "wet %g", (double)peak(out_l + 11500, 8000));
        }
    }
}

int main(void) {
    test_times();
    test_tape_centre();
    test_control_times();
    test_pattern();
    test_reverse();
    test_feedback();
    test_no_dc();
    test_tempo_change();
    test_pattern_tempo();
    test_reverse_never_lost();
    test_reverse_close_lines();
    test_reverse_new_length();
    test_tape_sound();
    test_cloud();
    test_mix();
    return TEST_RESULT();
}
