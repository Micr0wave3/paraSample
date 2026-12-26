/* Every effect at its default settings on programme material: drums, bass, a
 * chord and a voice-like tone, each peaking at -3 and at -12 dBFS. The change
 * in loudness (K-weighted, ITU-R BS.1770) stays within 3 dB for each and
 * within 1.5 dB on average over the eight. The compressor is an exception:
 * changing the loudness with the level is what it does. So are the loop roll
 * and the scatter, which play some pieces more often than others.
 *
 * Overdrive, Distortion and Filter + drive are set for material at -3 dBFS:
 * their make-up gain does not follow the input, so that a fading note is held,
 * and quieter material therefore comes out louder than it went in. At -3 dBFS
 * the same 3 dB and, over the four, 1.5 dB apply; at -12 dBFS they are
 * between 3 dB quieter and 6 dB louder than the input. */
#include "fx_harness.h"

#define SEC PS_FS
#define LEN (4 * SEC) /* multiple of PS_BLOCK */
#define MATERIALS 4

static float mat_l[MATERIALS][LEN], mat_r[MATERIALS][LEN];
static float in_l[LEN], in_r[LEN], out_l[LEN], out_r[LEN];

static const double TWO_PI = 6.283185307179586;

static double decay(double t, double rate) {
    return exp(-t * rate);
}

/* Each material scaled so that its largest sample is 1. */
static void make_materials(void) {
    static const double bass_hz[4] = {41.2, 55, 49, 73.4};
    static const double chord_hz[4] = {220, 277.18, 329.63, 440};
    static const double formant_hz[3] = {600, 1200, 2600};
    static const double formant_amp[3] = {1, 0.6, 0.3};
    double z[3][2] = {{0}};
    double phase = 0, voice = 0;
    float low = 0;
    uint32_t seed = 7;
    for (int i = 0; i < LEN; i++) {
        double t = (double)i / SEC;

        double b = fmod(t, 1.0), s = fmod(t + 0.5, 1.0), h = fmod(t, 0.25);
        double kick = b < 0.4 ? 0.8 * sin(TWO_PI * (50 * b + 3 * (1 - decay(b, 30)))) *
                                    decay(b, 9)
                              : 0;
        if (b < 0.002) {
            kick += 0.3 * (double)rnd(&seed);
        }
        double snare = (0.5 * (double)rnd(&seed) + 0.35 * sin(TWO_PI * 190 * s)) *
                       decay(s, 18);
        float n = rnd(&seed);
        low += 0.6f * (n - low);
        double hat = (double)(n - low) * 0.22 * decay(h, 50);
        mat_l[0][i] = (float)(kick + snare + 1.2 * hat);
        mat_r[0][i] = (float)(kick + snare + 0.7 * hat);

        double f = bass_hz[(int)(t / 0.5) % 4], e = fmod(t, 0.5);
        double env = fmin(1, e / 0.004) * decay(e, 2) * fmin(1, (0.5 - e) / 0.01);
        phase = fmod(phase + f / SEC, 1.0);
        double sum = 0;
        for (int k = 1; k < 12; k++) {
            sum += sin(TWO_PI * k * phase) / k / (k > 3 ? 2 : 1);
        }
        mat_l[1][i] = mat_r[1][i] = (float)(sum * env);

        e = fmod(t, 2.0);
        env = fmin(1, e / 0.01) * decay(e, 0.7) * fmin(1, (2 - e) / 0.02);
        double l = 0, r = 0;
        for (int k = 0; k < 4; k++) {
            for (int j = 1; j < 9; j++) {
                l += sin(TWO_PI * chord_hz[k] * j * 1.0007 * t) / j;
                r += sin(TWO_PI * chord_hz[k] * j * 0.9993 * t + k) / j;
            }
        }
        mat_l[2][i] = (float)(l * env);
        mat_r[2][i] = (float)(r * env);

        voice = fmod(voice + 150 * (1 + 0.01 * sin(TWO_PI * 5 * t)) / SEC, 1.0);
        double source = 0;
        for (int j = 1; j < 50; j++) {
            source += sin(TWO_PI * j * voice + 0.1 * j * j) / j;
        }
        double out = 0;
        for (int k = 0; k < 3; k++) {
            double w = TWO_PI * formant_hz[k] / SEC;
            double rr = exp(-TWO_PI / 2 * 110 / SEC);
            double y = source * (1 - rr) * 2 + 2 * rr * cos(w) * z[k][0] -
                       rr * rr * z[k][1];
            z[k][1] = z[k][0];
            z[k][0] = y;
            out += formant_amp[k] * y;
        }
        e = fmod(t, 1.0);
        env = e < 0.75 ? fmin(1, e / 0.03) * fmin(1, (0.75 - e) / 0.05) : 0;
        mat_l[3][i] = mat_r[3][i] = (float)(out * env);
    }
    for (int m = 0; m < MATERIALS; m++) {
        float p = fmaxf(peak(mat_l[m], LEN), peak(mat_r[m], LEN));
        for (int i = 0; i < LEN; i++) {
            mat_l[m][i] /= p;
            mat_r[m][i] /= p;
        }
    }
}

/* Mean square after the K weighting of BS.1770. */
static double k_power(const float *x) {
    static const double c[2][5] = {
        {1.53512485958697, -2.69169618940638, 1.19839281085285,
         -1.69065929318241, 0.73248077421585},
        {1, -2, 1, -1.99004745483398, 0.99007225036621}};
    double z[2][4] = {{0}}, sum = 0;
    for (int i = 0; i < LEN; i++) {
        double v = (double)x[i];
        for (int q = 0; q < 2; q++) {
            double y = c[q][0] * v + c[q][1] * z[q][0] + c[q][2] * z[q][1] -
                       c[q][3] * z[q][2] - c[q][4] * z[q][3];
            z[q][1] = z[q][0];
            z[q][0] = v;
            z[q][3] = z[q][2];
            z[q][2] = y;
            v = y;
        }
        sum += v * v;
    }
    return sum / LEN;
}

/* The resonators as wet as they go: on anything with something to ring from
 * the strings are at most 5 dB quieter than what drives them, and nowhere more
 * than 3 dB louder, also when that is a chord or a steady tone on the note. */
static void test_wet_resonators(void) {
    static const char *const names[2] = {"Resonator", "Chord resonator"};
    static const float notes[3] = {0.2f, 0.5f, 0.8f}, rings[3] = {0.1f, 0.5f, 1};
    for (int e = 0; e < 2; e++) {
        const ps_fx_desc *d = find(names[e]);
        for (int k = 0; k < 9; k++) {
            /* The chord's ring and mix are one knob: chords instead. */
            float a = notes[k / 3], b = rings[k % 3];
            for (int m = 0; m <= MATERIALS; m++) {
                for (int quiet = 0; quiet < 2; quiet++) {
                    float g = quiet ? 0.2512f : 0.7079f;
                    double hz = e ? 110 * exp2(floor((double)a * 25) / 12)
                                  : 55 * exp2(floor((double)a * 49) / 12);
                    for (int i = 0; i < LEN; i++) {
                        in_l[i] = g * mat_l[m % MATERIALS][i];
                        in_r[i] = g * mat_r[m % MATERIALS][i];
                        if (m == MATERIALS) {
                            in_l[i] = in_r[i] =
                                g * (float)sin(6.283185307 * hz * i / SEC);
                        }
                    }
                    inst x = inst_open(d);
                    inst_set(&x, a, b, 1);
                    inst_run(&x, in_l, in_r, out_l, out_r, LEN, NULL);
                    inst_close(&x);
                    double change = 10 * log10((k_power(out_l) + k_power(out_r)) /
                                               (k_power(in_l) + k_power(in_r)));
                    if (getenv("PS_FX_REPORT")) {
                        printf("wet %s K1 %.1f K2 %.1f material %d: %+.1f dB, "
                               "peak %+.1f\n", d->name, (double)a, (double)b, m,
                               change, (double)db(peak(out_l, LEN) / peak(in_l, LEN)));
                    }
                    FAIL_FX(change >= -5 && change <= 3,
                            "K1 %.1f, K2 %.1f, material %d, wet: %+.1f dB",
                            (double)a, (double)b, m, change);
                }
            }
        }
    }
}

int main(void) {
    static const char *const names[MATERIALS] = {"drum", "bass", "chord", "voice"};
    make_materials();
    for (int id = 0; ps_fx_get(id); id++) {
        const ps_fx_desc *d = ps_fx_get(id);
        int report = getenv("PS_FX_REPORT") != NULL;
        /* A roll is as loud as the piece it repeats, and a pattern of repeats
         * as those: more than the whole when it is the downbeat. That they
         * repeat at an even level is in test_fx_perform.c. */
        int exempt = !strcmp(d->name, "Compressor") ||
                     !strcmp(d->name, "Loop roll") || !strcmp(d->name, "Scatter");
        int holds = !strcmp(d->name, "Overdrive") ||
                    !strcmp(d->name, "Distortion") ||
                    !strcmp(d->name, "Filter + drive");
        double mean = 0;
        if (report) {
            printf("loud %-17s", d->name);
        }
        for (int m = 0; m < MATERIALS; m++) {
            for (int quiet = 0; quiet < 2; quiet++) {
                /* -3 and -12 dBFS */
                float g = quiet ? 0.2512f : 0.7079f;
                for (int i = 0; i < LEN; i++) {
                    in_l[i] = g * mat_l[m][i];
                    in_r[i] = g * mat_r[m][i];
                }
                inst x = inst_open(d);
                inst_run(&x, in_l, in_r, out_l, out_r, LEN, NULL);
                inst_close(&x);
                double change = 10 * log10((k_power(out_l) + k_power(out_r)) /
                                           (k_power(in_l) + k_power(in_r)));
                if (!holds) {
                    mean += change / (2 * MATERIALS);
                } else if (!quiet) {
                    mean += change / MATERIALS;
                }
                if (report) {
                    printf(" %+5.1f", change);
                }
                /* The stutter repeats too, but only on two beats of four. */
                double most = holds && quiet                     ? 6.0
                              : !strcmp(d->name, "Gate stutter") ? 4.0
                                                                 : 3.0;
                FAIL_FX(exempt || (change >= -3.0 && change <= most),
                        "%s at %d dBFS: %+.1f dB",
                        names[m], quiet ? -12 : -3, change);
            }
        }
        if (report) {
            printf("  mean %+.1f\n", mean);
        }
        FAIL_FX(exempt || fabs(mean) <= 1.5, "mean %+.1f dB", mean);
    }
    test_wet_resonators();
    return TEST_RESULT();
}
