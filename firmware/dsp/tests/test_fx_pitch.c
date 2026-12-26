/* The resonators and the pitch shifter: tuning, ringing, and what the shifter
 * does to a chord and to drums. K3 at 1 leaves the wet signal alone, except in
 * the chord resonator. */
#include "fx_harness.h"

#define SEC PS_FS
#define LEN (8 * SEC) /* multiple of PS_BLOCK */

static float in[LEN], out_l[LEN], out_r[LEN];

static void run(const char *name, float a, float b, float c, int n) {
    inst x = inst_open(find(name));
    inst_set(&x, a, b, c);
    inst_run(&x, in, in, out_l, out_r, n, NULL);
    inst_close(&x);
}

static float step_at(int i, int n) {
    return ((float)i + 0.5f) / (float)n;
}

/* Amplitude and phase at hz of x[at, at + n) under a Hann window. */
static double phase_at(const float *x, int at, int n, double hz, double *amp) {
    double re = 0, im = 0, w = 6.283185307179586 * hz / SEC;
    for (int i = 0; i < n; i++) {
        double h = 0.5 - 0.5 * cos(6.283185307179586 * i / n);
        re += h * (double)x[at + i] * cos(w * (at + i));
        im -= h * (double)x[at + i] * sin(w * (at + i));
    }
    if (amp) {
        *amp = 4 * sqrt(re * re + im * im) / n;
    }
    return atan2(im, re);
}

/* How far in cents a tone near hz in x[at, at + 2n) is off it, from the turn
 * of its phase between two windows of n. It must be within half a turn. */
static float cents_off(const float *x, int at, int n, double hz) {
    double turn = phase_at(x, at + n, n, hz, NULL) - phase_at(x, at, n, hz, NULL);
    turn = remainder(turn, 6.283185307179586);
    double got = hz + turn * SEC / (6.283185307179586 * n);
    return (float)(1200 * log2(got / hz));
}

/* --- Resonators --------------------------------------------------------------- */

/* A burst of noise, 5 ms. */
static void pluck(int n) {
    memset(in, 0, (size_t)n * sizeof *in);
    make_noise(in, 240, 0.5f, 3);
}

/* All 49 notes in tune within 5 cents, at three settings of the ring; and the
 * ring lasts as long as it should. */
static void test_resonator(void) {
    const ps_fx_desc *d = find("Resonator");
    float worst = 0, worst_ring = 0;
    for (int k = 0; k < 49; k++) {
        double hz = 55 * pow(2, k / 12.0);
        for (int r = 1; r < 4; r++) {
            float ring = r == 1 ? 0.25f : 0.5f * (float)(r - 1);
            double rt = 0.1 * pow(80, (double)ring);
            pluck(3 * SEC);
            run("Resonator", step_at(k, 49), ring, 1, 3 * SEC);
            /* two windows within the ring, but short enough for a turn of the
             * phase to be a quarter tone or more at 880 Hz */
            int n = rt < 0.5 ? 2400 : 4800;
            float off = cents_off(out_l, 2400, n, hz);
            worst = fmaxf(worst, fabsf(off));
            FAIL_FX(fabsf(off) < 5, "%.1f cents off at %.0f Hz, K2 %.2f",
                    (double)off, hz, (double)ring);
            double a, b;
            phase_at(out_l, 2400, n, hz, &a);
            phase_at(out_l, 2400 + n, n, hz, &b);
            double got = 3.0 * n / SEC / log10(a / b);
            worst_ring = fmaxf(worst_ring, (float)fabs(got / rt - 1));
            FAIL_FX(fabs(got / rt - 1) < 0.1, "rings %.2f s, not %.2f, at %.0f Hz",
                    got, rt, hz);
        }
    }
    if (getenv("PS_FX_REPORT")) {
        printf("resonator: tuning within %.2f cents, ring within %.1f %%\n",
               (double)worst, 100 * (double)worst_ring);
    }
}

/* Every string of every chord in tune, at the ends and the middle of the root
 * knob, and every root. */
static void test_chords(void) {
    static const int chords[9][4] = {
        {-12, 0, 7, 12}, {0, 5, 7, 12}, {0, 3, 7, 12}, {0, 3, 7, 10}, {0, 4, 7, 12},
        {0, 4, 7, 11},   {0, 4, 7, 10}, {0, 4, 7, 14}, {0, 3, 6, 9}};
    const ps_fx_desc *d = find("Chord resonator");
    float worst = 0;
    for (int root = 0; root < 25; root++) {
        for (int c = 0; c < 9; c++) {
            if (root % 12 && c != 4) {
                continue;
            }
            pluck(3 * SEC);
            run(d->name, step_at(root, 25), step_at(c, 9), 1, 3 * SEC);
            for (int s = 0; s < 4; s++) {
                double hz = 110 * pow(2, (root + chords[c][s]) / 12.0), amp;
                /* 0.4 s: the other strings are at least 3 semitones off */
                float off = cents_off(out_l, 4800, 19200, hz);
                phase_at(out_l, 4800, 19200, hz, &amp);
                worst = fmaxf(worst, fabsf(off));
                FAIL_FX(fabsf(off) < 5, "%.1f cents off at %.0f Hz",
                        (double)off, hz);
                FAIL_FX(amp > 0.0002, "no note at %.0f Hz: %g", hz, amp);
            }
        }
    }
    if (getenv("PS_FX_REPORT")) {
        printf("chord resonator: tuning within %.2f cents\n", (double)worst);
    }
}

/* A steady tone on the note, however long the ring, stays within bounds, and
 * its level does not depend on much. */
static void test_no_blow_up(void) {
    static const char *const names[2] = {"Resonator", "Chord resonator"};
    static const float level[3] = {0.1f, 0.7f, 15.9f};
    for (int e = 0; e < 2; e++) {
        const ps_fx_desc *d = find(names[e]);
        for (int k = 0; k < 3; k++) {
            for (int l = 0; l < 3; l++) {
                /* A2, A3, A4 */
                make_sine(in, 6 * SEC, 110.0f * (float)(1 << k), level[l]);
                run(d->name, e ? step_at(12 * k, 25) : step_at(12 + 12 * k, 49),
                    e ? 0.5f : 1, 1, 6 * SEC);
                float p = peak(out_l, 6 * SEC);
                if (getenv("PS_FX_REPORT")) {
                    printf("%s, tone on %d Hz at %+.0f dBFS: peak %+.1f dBFS\n",
                           d->name, 110 << k, (double)db(level[l]), (double)db(p));
                }
                /* the dry part of the chord resonator, 0.4, is in it */
                float dry = e ? 0.4f * level[l] : 0;
                FAIL_FX(p < dry + 2.6f, "peak %.2f of %.1f in", (double)p,
                        (double)level[l]);
            }
        }
    }
}

/* Overtones ring shorter than the note. */
static void test_overtones(void) {
    pluck(2 * SEC);
    run("Resonator", 0.5f, 0.6f, 1, 2 * SEC);
    double a[2], b[2];
    for (int k = 0; k < 2; k++) {
        phase_at(out_l, 2400, 4800, k ? 220 * 6 : 220, &a[k]);
        phase_at(out_l, 12000, 4800, k ? 220 * 6 : 220, &b[k]);
    }
    CHECK(20 * log10(a[1] / b[1]) > 2 * 20 * log10(a[0] / b[0]));
}

/* The chord resonator: K3 sets the ring, 0.1 to 6 s, and the third lies to the
 * left, the fifth to the right. Major on A3: 220, 277 and 330 Hz. */
static void test_chord_ring(void) {
    const ps_fx_desc *d = find("Chord resonator");
    for (int k = 1; k < 3; k++) {
        const int n = k == 1 ? 6000 : 24000;
        const double rt = k == 1 ? 0.1 * pow(60, 0.5) : 6;
        double a, b, c, e;
        pluck(3 * SEC);
        run(d->name, 0.5f, 0.5f, 0.5f * (float)k, 3 * SEC);
        phase_at(out_l, 2400, n, 220, &a);
        phase_at(out_l, 2400 + n, n, 220, &b);
        double got = 3.0 * n / SEC / log10(a / b);
        FAIL_FX(fabs(got / rt - 1) < 0.1, "rings %.2f s, not %.2f", got, rt);
        phase_at(out_l, 2400, 24000, 277.18, &a);
        phase_at(out_r, 2400, 24000, 277.18, &b);
        phase_at(out_l, 2400, 24000, 329.63, &c);
        phase_at(out_r, 2400, 24000, 329.63, &e);
        CHECK(a > 1.8 * b && e > 1.8 * c);
    }
}

/* A steady offset does not add up in the strings. */
/* The chord resonator is fed from both sides alike: from the right alone it
 * sounds as from the left alone, from both no quieter, and what is opposite on
 * the two sides does not reach it. */
static void test_chord_input(void) {
    static float none[SEC], minus[SEC], wet[4][SEC];
    static const float knob[3] = {0.5f, 0.5f, 0};
    pluck(SEC);
    for (int i = 0; i < SEC; i++) {
        minus[i] = -in[i];
    }
    for (int k = 0; k < 4; k++) { /* left, right, both, opposite */
        inst x = inst_open(find("Chord resonator"));
        inst_set(&x, knob[0], knob[1], knob[2]);
        inst_run(&x, k == 1 ? none : in, k == 0 ? none : k == 3 ? minus : in, out_l,
                 out_r, SEC, NULL);
        inst_close(&x);
        /* the pluck itself is over by then */
        memcpy(wet[k], out_l + 1200, (SEC - 1200) * sizeof(float));
    }
    float loud = peak(wet[0], SEC - 1200), apart = 0;
    for (int i = 0; i < SEC - 1200; i++) {
        apart = fmaxf(apart, fabsf(wet[0][i] - wet[1][i]));
    }
    CHECK(loud > 1e-3f);
    BELOW(apart, 0.01f * loud);
    CHECK(peak(wet[2], SEC - 1200) > 0.9f * loud);
    BELOW(peak(wet[3], SEC - 1200), 0.001f * loud);
}

static void test_resonator_dc(void) {
    for (int i = 0; i < 4 * SEC; i++) {
        in[i] = 0.25f;
    }
    run("Resonator", 0.5f, 0, 1, 4 * SEC);
    BELOW(peak(out_l + 3 * SEC, SEC), 1e-4f);
}

/* --- Pitch shifter -------------------------------------------------------------- */

#define SHIFTER "Chromatic pitch shifter"

/* A tone comes out at the shifted pitch within 5 cents, over the whole range
 * and with every window. */
static void test_shift_pitch(void) {
    static const float hz[3] = {110, 440, 1500};
    const ps_fx_desc *d = find(SHIFTER);
    float worst = 0;
    for (int k = 0; k < 25; k++) {
        for (int w = 0; w < 3; w++) {
            for (int f = 0; f < 3; f++) {
                if (w == 0 && f == 0) {
                    continue; /* 12 ms do not hold a cycle of 110 Hz */
                }
                make_sine(in, 3 * SEC, hz[f], 0.25f);
                run(SHIFTER, step_at(k, 25), 0.5f * (float)w, 1, 3 * SEC);
                double want = (double)hz[f] * pow(2, (k - 12) / 12.0);
                /* Mean pitch over 2 s, from the phase tenth by tenth. */
                double turns = 0, last = phase_at(out_l, SEC, 4800, want, NULL);
                for (int i = 1; i < 20; i++) {
                    double p = phase_at(out_l, SEC + i * 4800, 4800, want, NULL);
                    turns += remainder(p - last, 6.283185307179586);
                    last = p;
                }
                double got = want + turns / 6.283185307179586 / 1.9;
                float off = (float)(1200 * log2(got / want));
                worst = fmaxf(worst, fabsf(off));
                FAIL_FX(fabsf(off) < 5, "%+d semitones, window %.1f: %.0f Hz is "
                        "%.1f cents off", k - 12, 0.5 * w, (double)hz[f],
                        (double)off);
            }
        }
    }
    if (getenv("PS_FX_REPORT")) {
        printf("shifter: pitch within %.2f cents\n", (double)worst);
    }
}

/* A major triad with four partials to each note, shifted: how much of the output
 * lies more than 8 Hz from where a partial should be (the sidebands of the
 * jumps). */
static void test_shift_chord(void) {
    static const double note[3] = {220, 277.183, 329.628};
    const ps_fx_desc *d = find(SHIFTER);
    for (int k = 0; k < 6; k++) {
        static const int semis[6] = {-12, -5, -2, 3, 7, 12};
        for (int w = 1; w < 3; w++) {
            for (int i = 0; i < 5 * SEC; i++) {
                double v = 0;
                for (int n = 0; n < 3; n++) {
                    for (int h = 1; h < 5; h++) {
                        v += sin(6.283185307179586 * note[n] * h * i / SEC) / h;
                    }
                }
                in[i] = (float)(0.1 * v);
            }
            run(SHIFTER, step_at(semis[k] + 12, 25), 0.5f * (float)w, 1, 5 * SEC);
            static double re[131072], im[131072];
            for (int i = 0; i < 131072; i++) {
                double hann = 0.5 - 0.5 * cos(6.283185307179586 * i / 131072);
                re[i] = hann * (double)out_l[SEC + i];
                im[i] = 0;
            }
            fft(re, im, 131072);
            double on = 0, all = 0;
            for (int i = 1; i < 65536; i++) {
                double hz = (double)i * SEC / 131072, p = re[i] * re[i] + im[i] * im[i];
                double near = 1e9;
                for (int n = 0; n < 3; n++) {
                    for (int h = 1; h < 5; h++) {
                        near = fmin(near, fabs(hz - note[n] * h * pow(2, semis[k] / 12.0)));
                    }
                }
                all += p;
                on += near < 8 ? p : 0;
            }
            double off = 10 * log10(fmax(all - on, 1e-12) / all);
            if (getenv("PS_FX_REPORT")) {
                printf("shifter: chord %+3d semitones, window %.1f: %.1f dB "
                       "beside the notes, level %+.1f dB\n", semis[k], 0.5 * w,
                       off, (double)db(rms(out_l + SEC, 4 * SEC) / rms(in + SEC, 4 * SEC)));
            }
            FAIL_FX(off < -8, "%+d semitones, window %.1f: %.1f dB beside "
                    "the notes", semis[k], 0.5 * w, off);
        }
    }
}

/* Drum hits every quarter of a second: each comes out once, late by no more
 * than the window and 15 ms, and few come twice. */
static void test_shift_drums(void) {
    const ps_fx_desc *d = find(SHIFTER);
    const int every = SEC / 4 + 217; /* drifts against the jumps */
    static float env[LEN];
    for (int k = 0; k < 6; k++) {
        static const int semis[6] = {-12, -5, -2, 3, 7, 12};
        for (int w = 0; w < 2; w++) {
            uint32_t seed = 5;
            const int n = 7 * SEC, hits = n / every;
            for (int i = 0; i < n; i++) {
                float t = (float)(i % every) / SEC;
                in[i] = 0.5f * rnd(&seed) * expf(-t / 0.012f) +
                        0.4f * sinf(6.2831853f * 180 * t) * expf(-t / 0.03f);
            }
            run(SHIFTER, step_at(semis[k] + 12, 25), 0.5f * (float)w, 1, n);
            float window = 0.012f * powf(5.836f, 0.5f * (float)w);
            /* Peak level by the millisecond. */
            for (int i = 0; i < n / 48; i++) {
                env[i] = peak(out_l + 48 * i, 48);
            }
            int lost = 0, twice = 0;
            float least = 1, most = 0;
            for (int h = 1; h < hits - 1; h++) {
                int from = h * every / 48, first = -1;
                for (int i = from; i < from + 200; i++) {
                    if (first < 0 && env[i] > 0.2f) {
                        first = i;
                    }
                    /* a rise by 8 dB over the 4 ms before, once under way */
                    if (first >= 0 && i > first + 6 && env[i] > 0.2f &&
                        env[i] > 2.5f * fmaxf(env[i - 3], env[i - 4])) {
                        twice++;
                        i += 6;
                    }
                }
                lost += first < 0;
                if (first >= 0) {
                    float late = (float)(first - from) / 1000;
                    least = fminf(least, late);
                    most = fmaxf(most, late);
                }
            }
            if (getenv("PS_FX_REPORT")) {
                printf("shifter: drums %+3d semitones, window %.0f ms: %d of %d "
                       "lost, %d double, %.0f to %.0f ms late\n", semis[k],
                       1000 * (double)window, lost, hits - 2, twice,
                       1000 * (double)least, 1000 * (double)most);
            }
            FAIL_FX(lost == 0, "%+d semitones: %d hits lost", semis[k], lost);
            /* A 12 ms window leaves no way round it an octave up. */
            FAIL_FX(twice <= (k == 5 && w == 0 ? hits : hits / 3),
                    "%+d semitones: %d double hits", semis[k], twice);
            FAIL_FX(most < window + 0.015f, "%+d semitones: a hit %.0f ms late",
                    semis[k], 1000 * (double)most);
        }
    }
}

/* Hits at uneven distances, 110 to 400 ms, two kinds in turn, with every
 * window: none comes out more than 4 dB weaker than it went in, wherever the
 * jumps fall. */
static void test_shift_uneven(void) {
    const ps_fx_desc *d = find(SHIFTER);
    static const int semis[8] = {-12, -7, -3, 2, 3, 5, 7, 12};
    static int hit[100];
    static float size[100];
    int hits = 0;
    uint32_t seed = 77;
    for (int at = 4800; at < LEN - SEC / 2; hits++) {
        hit[hits] = at;
        at += 48 * (int)(110 + 145 * (1 + rnd(&seed)));
    }
    memset(in, 0, sizeof in);
    for (int h = 0; h < hits; h++) {
        int end = h + 1 < hits ? hit[h + 1] : LEN;
        for (int i = hit[h]; i < end; i++) {
            float t = (float)(i - hit[h]) / SEC;
            in[i] = (h % 2 ? 1 : 0.8f) *
                    (0.5f * rnd(&seed) * expf(-t / 0.012f) +
                     0.4f * sinf(6.2831853f * (h % 2 ? 180 : 70) * t) *
                         expf(-t / 0.03f));
        }
        size[h] = peak(in + hit[h], end - hit[h]);
    }
    for (int k = 0; k < 8; k++) {
        for (int w = 0; w < 5; w++) {
            run(SHIFTER, step_at(semis[k] + 12, 25), 0.25f * (float)w, 1, LEN);
            float worst = 0;
            int weak = 0;
            for (int h = 0; h < hits; h++) {
                /* late by up to 1.6 windows of 70 ms, but before the next */
                int most = h + 1 < hits ? hit[h + 1] - hit[h] : SEC / 8;
                float got = db(peak(out_l + hit[h], most < SEC / 8 ? most : SEC / 8) /
                               size[h]);
                worst = fminf(worst, got);
                weak += got < -4;
            }
            if (getenv("PS_FX_REPORT")) {
                printf("shifter: uneven hits %+3d semitones, K2 %.2f: weakest %.1f "
                       "dB\n", semis[k], 0.25 * w, (double)worst);
            }
            FAIL_FX(weak == 0, "%+d semitones, K2 %.2f: %d of %d hits weak, "
                    "one %.1f dB", semis[k], 0.25 * w, weak, hits, (double)worst);
        }
    }
}

/* At 0 semitones the signal passes as it is; and both sides of a wide signal
 * keep their difference when shifted. */
static void test_shift_none(void) {
    make_noise(in, SEC, 0.3f, 3);
    for (int m = 0; m < 3; m++) {
        run(SHIFTER, 0.5f, 0.5f, 0.5f * (float)m, SEC);
        float worst = 0;
        for (int i = 0; i < SEC; i++) {
            worst = fmaxf(worst, fabsf(out_l[i] - in[i]));
        }
        BELOW(worst, 1e-6f);
    }
}

/* Up an octave, 15 kHz would come back at 18 kHz. */
static void test_shift_folds(void) {
    make_sine(in, 2 * SEC, 15000, 0.5f);
    run(SHIFTER, 1, 0.5f, 1, 2 * SEC);
    BELOW(db(peak(out_l + SEC, SEC) / 0.5f), -20);
}

/* The joins do not show in the level of a tone. */
static void test_shift_even(void) {
    make_sine(in, 3 * SEC, 440, 0.5f);
    for (int k = 0; k < 2; k++) {
        run(SHIFTER, k ? step_at(19, 25) : step_at(7, 25), 0.5f, 1, 3 * SEC);
        float least = 1, most = 0;
        for (int at = SEC; at < 3 * SEC; at += 200) {
            float p = peak(out_l + at, 200);
            least = fminf(least, p);
            most = fmaxf(most, p);
        }
        BELOW(db(most / least), 1);
    }
}

/* The pitch is turned from +1 to +12 just before a burst comes in: the head
 * must not run into what is not there yet, which would be the burst before,
 * 8192 frames old. */
static void test_shift_not_ahead(void) {
    memset(in, 0, sizeof in);
    for (int at = 0; at < 4 * SEC - 8192; at += 8192) {
        make_noise(in + at, 512, 0.5f, 7);
    }
    float worst = 0;
    for (int k = 0; k < 16 * 20; k++) {
        const int end = 3 * 8192, turn = end - PS_BLOCK * (6 + k % 16);
        inst x = inst_open(find(SHIFTER));
        inst_set(&x, step_at(13, 25), 1 - 0.01f * (float)(k / 16), 1);
        inst_run(&x, in, in, out_l, out_r, turn, NULL);
        inst_set(&x, 1, 1 - 0.01f * (float)(k / 16), 1);
        inst_run(&x, in + turn, in + turn, out_l + turn, out_r + turn,
                 end - turn, NULL);
        inst_close(&x);
        worst = fmaxf(worst, peak(out_l + end - 1000, 1000));
    }
    BELOW(worst, 1e-3f);
}

int main(void) {
    test_resonator();
    test_chords();
    test_no_blow_up();
    test_overtones();
    test_chord_ring();
    test_resonator_dc();
    test_chord_input();
    test_shift_pitch();
    test_shift_chord();
    test_shift_drums();
    test_shift_uneven();
    test_shift_none();
    test_shift_folds();
    test_shift_even();
    test_shift_not_ahead();
    return TEST_RESULT();
}
