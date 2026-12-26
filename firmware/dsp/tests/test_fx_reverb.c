/* The reverbs, all from their response to a click: decay time band by band,
 * density of the echoes, how even the resonances are, and what is left when
 * the two sides are added up. K3 at 1 leaves the wet signal alone. */
#include "fx_harness.h"

#define SEC PS_FS
#define LEN (12 * SEC) /* multiple of PS_BLOCK */

static float in[LEN], out_l[LEN], out_r[LEN];
static float work[LEN], work_r[LEN];

static const char *const names[3] = {"Room", "Plate", "Shimmer"};

/* The documented decay time in seconds. */
static double decay_of(int e, double v) {
    static const double low[3] = {0.4, 0.5, 1}, high[3] = {2, 6, 10};
    return low[e] * pow(high[e] / low[e], v);
}

static void respond(int e, float decay, float k2, int n) {
    inst x = inst_open(find(names[e]));
    inst_set(&x, decay, k2, 1);
    memset(in, 0, (size_t)n * sizeof *in);
    in[0] = 1.0f;
    inst_run(&x, in, in, out_l, out_r, n, NULL);
    inst_close(&x);
}

/* Band-pass at f, two resonators of the given Q in a row. */
static void band_q(const float *x, float *y, int n, double f, double quality) {
    double w = 6.283185307179586 * f / SEC, a = sin(w) / (2 * quality);
    double z[2][4] = {{0}};
    for (int i = 0; i < n; i++) {
        double v = (double)x[i];
        for (int q = 0; q < 2; q++) {
            double u = (a * v - a * z[q][1] + 2 * cos(w) * z[q][2] -
                        (1 - a) * z[q][3]) / (1 + a);
            z[q][1] = z[q][0];
            z[q][0] = v;
            z[q][3] = z[q][2];
            z[q][2] = u;
            v = u;
        }
        y[i] = (float)v;
    }
}

/* A third of an octave wide. */
static void band(const float *x, float *y, int n, double f) {
    band_q(x, y, n, f, 4.3);
}

/* RT60 at f of the first n frames of both sides together, after Schroeder:
 * the energy still to come, from -5 to -35 dB. */
static double rt60(int n, double f) {
    double all = 0, left = 0;
    band(out_l, work, n, f);
    band(out_r, work_r, n, f);
    for (int i = 0; i < n; i++) {
        all += (double)work[i] * (double)work[i] +
               (double)work_r[i] * (double)work_r[i];
    }
    int from = 0, to = n;
    for (int i = n - 1; i >= 0; i--) {
        left += (double)work[i] * (double)work[i] +
                (double)work_r[i] * (double)work_r[i];
        if (left < all * 3.1623e-4) {
            to = i;
        }
        if (left < all * 0.31623) {
            from = i;
        }
    }
    return 2.0 * (to - from) / SEC;
}

/* The decay time is the documented one, within 10 %, at 1 kHz for the whole
 * range of both knobs, and at 500 Hz too unless the tone is dark: then it is
 * up to 45 % longer there. At 4 kHz the tone knob sets how much shorter
 * it is: a third or less of it when dark, about half in the middle, most of
 * it when bright. */
static void test_decay(void) {
    static const double f[3] = {500, 1000, 4000};
    double worst = 0;
    for (int e = 0; e < 3; e++) {
        const ps_fx_desc *d = find(names[e]);
        for (int v = 0; v < 5; v++) {
            for (int t = 0; t < (e < 2 ? 3 : 1); t++) {
                float k2 = e < 2 ? 0.5f * (float)t : 0;
                double want = decay_of(e, 0.25 * v), got[3];
                int n = (int)(want * SEC * 1.2 / PS_BLOCK) * PS_BLOCK;
                respond(e, 0.25f * (float)v, k2, n);
                for (int k = 0; k < 3; k++) {
                    got[k] = rt60(n, f[k]);
                }
                double off = got[1] / want - 1, off_low = got[0] / want - 1;
                bool dark = e < 2 && t == 0;
                worst = fmax(worst, fabs(off));
                if (dark) {
                    FAIL_FX(off_low > 0 && off_low < 0.45, "%.2f s at 500 Hz of "
                            "%.2f, dark", got[0], want);
                } else {
                    worst = fmax(worst, fabs(off_low));
                }
                FAIL_FX(fabs(off) < 0.1 && (dark || fabs(off_low) < 0.1),
                        "%.2f s at 1 kHz, %.2f s at 500 Hz, not %.2f, K2 %.1f",
                        got[1], got[0], want, (double)k2);
                static const double low[3] = {0, 0.4, 0.6}, high[3] = {0.45, 0.7, 1};
                if (e < 2 && want > 0.5) {
                    FAIL_FX(got[2] > low[t] * want && got[2] < high[t] * want,
                            "%.2f s at 4 kHz of %.2f, K2 %.1f", got[2], want,
                            (double)k2);
                }
                if (getenv("PS_FX_REPORT")) {
                    printf("rt60 %-8s %5.2f s K2 %.1f: %5.2f %5.2f %5.2f at 0.5 "
                           "1 4 kHz\n", names[e], want, (double)k2, got[0],
                           got[1], got[2]);
                }
            }
        }
    }
    if (getenv("PS_FX_REPORT")) {
        printf("rt60 worst error %.1f %%\n", 100 * worst);
    }
}

/* Echo density after Abel and Huang: in a window of 20 ms the share of samples
 * further out than the standard deviation, over that of Gaussian noise, which
 * makes it 1 once the echoes have merged. Here the mean over nine windows, 27
 * ms in all. Returns the time in ms from which on it is `level` or more until
 * `until` seconds. */
static double dense_from(const float *x, double level, double until) {
    const int w = 960, hop = 40;
    double last = 0;
    for (int at = 0; at + w + 8 * hop < until * SEC; at += 96) {
        double share = 0;
        for (int k = at; k <= at + 8 * hop; k += hop) {
            double sum = 0;
            int far = 0;
            for (int i = k; i < k + w; i++) {
                sum += (double)x[i] * (double)x[i];
            }
            double sd = sqrt(sum / w);
            for (int i = k; i < k + w; i++) {
                far += fabs((double)x[i]) > sd;
            }
            share += far / (0.3173 * w) / 9;
        }
        if (share < level) {
            last = 1000.0 * (at + 4 * hop + w / 2) / SEC;
        }
    }
    return last;
}

/* In place, n a power of two. */
static void fft(double *re, double *im, int n) {
    for (int i = 1, j = 0; i < n; i++) {
        int bit = n >> 1;
        for (; j & bit; bit >>= 1) {
            j ^= bit;
        }
        j ^= bit;
        if (i < j) {
            double t = re[i]; re[i] = re[j]; re[j] = t;
            t = im[i]; im[i] = im[j]; im[j] = t;
        }
    }
    for (int len = 2; len <= n; len *= 2) {
        double w = -6.283185307179586 / len;
        for (int k = 0; k < len / 2; k++) {
            double c = cos(w * k), s = sin(w * k);
            for (int i = k; i < n; i += len) {
                int j = i + len / 2;
                double a = re[j] * c - im[j] * s, b = re[j] * s + im[j] * c;
                re[j] = re[i] - a;
                im[j] = im[i] - b;
                re[i] += a;
                im[i] += b;
            }
        }
    }
}

/* Largest resonance between 200 Hz and 4 kHz, in dB over the mean power of
 * the 100 Hz around it, in 65536 frames of x from `at` on (fewer if the decay
 * time is short), after undoing a decay of `rt` seconds. */
static double worst_peak(const float *x, int at, int n, double rt) {
    static double re[65536], im[65536], p[65536];
    int size = 65536;
    while (size > n) {
        size /= 2;
    }
    for (int i = 0; i < size; i++) {
        double hann = 0.5 - 0.5 * cos(6.283185307179586 * i / size);
        re[i] = (double)x[at + i] * hann * pow(10, 3.0 * i / (rt * SEC));
        im[i] = 0;
    }
    fft(re, im, size);
    double hz = (double)SEC / size, worst = 0;
    for (int k = 0; k < size / 2; k++) {
        p[k] = re[k] * re[k] + im[k] * im[k];
    }
    int half = (int)(50 / hz);
    for (int k = (int)(200 / hz); k < (int)(4000 / hz); k++) {
        double sum = 0;
        for (int j = k - half; j <= k + half; j++) {
            sum += p[j];
        }
        worst = fmax(worst, p[k] * (2 * half + 1) / sum);
    }
    return 10 * log10(worst);
}

/* Ringing. The echoes merge early, and the tail between -20 and -60 dB has no
 * resonance that stands out more than those of noise with the same decay do. */
static void test_smooth(void) {
    static const double merged[3] = {50, 90, 90}; /* ms */
    for (int e = 0; e < 3; e++) {
        const ps_fx_desc *d = find(names[e]);
        for (int v = 1; v <= 2; v++) {
            double rt = decay_of(e, 0.5 * v);
            int from = (int)(rt * SEC / 3), n = (int)(2 * rt * SEC / 3);
            int all = (from + (n > 65536 ? 65536 : n)) / PS_BLOCK * PS_BLOCK +
                      PS_BLOCK;
            respond(e, 0.5f * (float)v, e < 2 ? 1 : 0, all);
            double dense = dense_from(out_l, 0.85, 0.3);
            double got = worst_peak(out_l, from, n, rt), noise = 0;
            for (int t = 0; t < 5; t++) {
                make_noise(work, all, 1, 77 + (uint32_t)t);
                for (int i = 0; i < all; i++) {
                    work[i] *= (float)pow(10, -3.0 * i / (rt * SEC));
                }
                noise = fmax(noise, worst_peak(work, from, n, rt));
            }
            if (getenv("PS_FX_REPORT")) {
                printf("smooth %-8s %4.1f s: dense from %3.0f ms, worst "
                       "resonance %.1f dB, noise %.1f dB\n", names[e], rt, dense,
                       got, noise);
            }
            FAIL_FX(dense <= merged[e], "dense from %.0f ms", dense);
            FAIL_FX(got < noise + 3, "resonance of %.1f dB, noise has %.1f", got,
                    noise);
        }
    }
}

/* Added up to mono the tail loses the 3 dB of two unlike signals and no more
 * than 1.5 dB beyond that in any octave; the sides are alike in level, for a
 * sound in the middle, on the left or on the right. */
static void test_mono(void) {
    for (int e = 0; e < 3; e++) {
        const ps_fx_desc *d = find(names[e]);
        for (int place = 0; place < 3; place++) {
            static float zero[LEN];
            inst x = inst_open(d);
            inst_set(&x, 0.5f, 0.5f, 1);
            memset(in, 0, sizeof in);
            in[0] = 1;
            inst_run(&x, place == 2 ? zero : in, place == 1 ? zero : in, out_l,
                     out_r, 4 * SEC, NULL);
            inst_close(&x);
            for (int o = 0; o < 6; o++) {
                double f = 125 << o, l = 0, r = 0, m = 0;
                static float bl[LEN], br[LEN];
                band_q(out_l, bl, 4 * SEC, f, 1.41);
                band_q(out_r, br, 4 * SEC, f, 1.41);
                for (int i = 0; i < 4 * SEC; i++) {
                    double a = (double)bl[i], b = (double)br[i];
                    l += a * a;
                    r += b * b;
                    m += (a + b) * (a + b) / 4;
                }
                double loss = 10 * log10(m / (0.5 * (l + r)));
                double lean = 10 * log10(l / r);
                FAIL_FX(loss > -4.5 && loss < -1.5, "mono %.1f dB at %.0f Hz",
                        loss, f);
                FAIL_FX(fabs(lean) < 3, "sides differ by %.1f dB at %.0f Hz",
                        lean, f);
            }
        }
    }
}

/* The decay knob changes the length, not the loudness of steady noise. */
static void test_even_level(void) {
    for (int e = 0; e < 3; e++) {
        const ps_fx_desc *d = find(names[e]);
        for (int v = 0; v < 3; v++) {
            inst x = inst_open(d);
            inst_set(&x, 0.5f * (float)v, e < 2 ? 1 : 0, 1);
            make_pink(in, LEN, 0.1f, 4);
            inst_run(&x, in, in, out_l, out_r, LEN, NULL);
            inst_close(&x);
            float got = db(rms(out_l + 6 * SEC, 6 * SEC) / 0.1f);
            FAIL_FX(fabsf(got) < 3, "%.1f dB at K1 %.1f", (double)got, 0.5 * v);
        }
    }
}

/* Shimmer: a band of noise at 440 Hz brings its octaves, more with K2 and none without; the
 * decay of the band itself stays as set. */
static void test_shimmer(void) {
    float octave[3], second[3];
    const ps_fx_desc *d = find("Shimmer");
    for (int v = 0; v < 3; v++) {
        inst x = inst_open(d);
        inst_set(&x, 0.5f, 0.5f * (float)v, 1);
        make_noise(work, 6 * SEC, 1, 8);
        band(work, in, 6 * SEC, 440);
        inst_run(&x, in, in, out_l, out_r, 6 * SEC, NULL);
        band(out_l, work, 6 * SEC, 440);
        float base = rms(work + 3 * SEC, 3 * SEC);
        band(out_l, work, 6 * SEC, 880);
        octave[v] = db(rms(work + 3 * SEC, 3 * SEC) / base);
        band(out_l, work, 6 * SEC, 1760);
        second[v] = db(rms(work + 3 * SEC, 3 * SEC) / base);
        /* and the tail of the 440 Hz */
        memset(in, 0, sizeof in);
        inst_run(&x, in, in, out_l, out_r, 4 * SEC, NULL);
        inst_close(&x);
        double got = rt60(4 * SEC, 440), want = decay_of(2, 0.5);
        FAIL_FX(fabs(got / want - 1) < 0.1, "%.2f s, not %.2f", got, want);
    }
    if (getenv("PS_FX_REPORT")) {
        printf("shimmer octave %.1f %.1f %.1f dB, second %.1f %.1f %.1f dB\n",
               (double)octave[0], (double)octave[1], (double)octave[2],
               (double)second[0], (double)second[1], (double)second[2]);
    }
    BELOW(octave[0], -24); /* the skirt of the band-pass */
    CHECK(octave[1] > -10 && octave[1] < -5);
    CHECK(octave[2] > -4 && octave[2] < 0);
    CHECK(second[2] > -6 && second[2] > second[1] + 6);
}

/* A steady offset at the input does not come through. */
static void test_no_dc(void) {
    for (int e = 0; e < 3; e++) {
        const ps_fx_desc *d = find(names[e]);
        inst x = inst_open(d);
        inst_set(&x, 1, 0.5f, 1);
        for (int i = 0; i < 2 * SEC; i++) {
            in[i] = 0.25f;
        }
        for (int k = 0; k < 15; k++) {
            inst_run(&x, in, in, out_l, out_r, 2 * SEC, NULL);
        }
        inst_close(&x);
        FAIL_FX(peak(out_l, 2 * SEC) < 0.003f, "%g left of 0.25",
                (double)peak(out_l, 2 * SEC));
    }
}

/* What lies too high for an octave more is held back before it folds: noise at
 * 15 kHz would come back at 18. */
static void test_shimmer_folds(void) {
    inst x = inst_open(find("Shimmer"));
    inst_set(&x, 0.5f, 1, 1);
    make_noise(work, 4 * SEC, 1, 8);
    band_q(work, in, 4 * SEC, 15000, 30);
    inst_run(&x, in, in, out_l, out_r, 4 * SEC, NULL);
    inst_close(&x);
    band_q(out_l, work, 4 * SEC, 15000, 30);
    float base = rms(work + 2 * SEC, 2 * SEC);
    band_q(out_l, work, 4 * SEC, 18000, 30);
    BELOW(db(rms(work + 2 * SEC, 2 * SEC) / base), -50);
}

/* With everything at the top the octaves going round settle and do not build
 * up, whatever is in the input down to 0 Hz, and all of it dies away. */
static void test_shimmer_settles(void) {
    const ps_fx_desc *d = find("Shimmer");
    inst x = inst_open(d);
    inst_set(&x, 1, 1, 1);
    float level[4];
    for (int k = 0; k < 4; k++) {
        make_pink(in, LEN, 0.126f, 6 + (uint32_t)k);
        for (int i = 0; i < LEN; i++) {
            in[i] += 0.1f;
        }
        inst_run(&x, in, in, out_l, out_r, LEN, NULL);
        level[k] = db(rms(out_l, LEN));
    }
    inst_close(&x);
    FAIL_FX(fabsf(level[3] - level[1]) < 1.5f, "%.1f dB after 24 s, %.1f after 48",
            (double)level[1], (double)level[3]);
}

int main(void) {
    test_decay();
    test_smooth();
    test_mono();
    test_even_level();
    test_no_dc();
    test_shimmer();
    test_shimmer_folds();
    test_shimmer_settles();
    return TEST_RESULT();
}
