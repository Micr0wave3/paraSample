/* One measurable property for each filter, drive, dynamics and modulation
 * effect. The parameter mappings used here are those in the group files. */
#include "fx_harness.h"

#define SEC PS_FS
#define LEN (8 * SEC)

static float in[LEN], key[LEN], out_l[LEN], out_r[LEN];

static const ps_fx_desc *find(const char *name) {
    for (int id = 0; ps_fx_get(id); id++) {
        if (!strcmp(ps_fx_get(id)->name, name)) {
            return ps_fx_get(id);
        }
    }
    fprintf(stderr, "no effect %s\n", name);
    exit(EXIT_FAILURE);
}

#define NEAR(actual, expected, tol)                                          \
    do {                                                                     \
        float a_ = (actual), e_ = (expected);                                \
        if (!(fabsf(a_ - e_) <= (tol))) {                                    \
            fprintf(stderr, "%s:%d: %s = %g, expected %g +/- %g\n", __FILE__, \
                    __LINE__, #actual, (double)a_, (double)e_,               \
                    (double)(tol));                                          \
            ps_test_failures++;                                              \
        }                                                                    \
    } while (0)

#define BELOW(actual, limit)                                                 \
    do {                                                                     \
        float a_ = (actual);                                                 \
        if (!(a_ < (limit))) {                                               \
            fprintf(stderr, "%s:%d: %s = %g, expected below %g\n", __FILE__, \
                    __LINE__, #actual, (double)a_, (double)(limit));         \
            ps_test_failures++;                                              \
        }                                                                    \
    } while (0)

/* Gain in dB of a sine through the effect with these settings. */
static float gain_db(const char *name, float a, float b, float c, float hz,
                     float amp) {
    inst x = inst_open(find(name));
    inst_set(&x, a, b, c);
    make_sine(in, SEC, hz, amp);
    inst_run(&x, in, in, out_l, out_r, SEC, NULL);
    inst_close(&x);
    return db(tone(out_l + SEC / 2, SEC / 2, hz) / amp);
}

static void test_names(void) {
    static const struct { const char *name; int group, input; } want[23] = {
        {"Filter + drive", PS_FX_FILTER, 0}, {"Morphing filter", PS_FX_FILTER, 0},
        {"Isolator", PS_FX_FILTER, 0},       {"3-band EQ", PS_FX_FILTER, 0},
        {"Wah", PS_FX_FILTER, 0},            {"Overdrive", PS_FX_DRIVE, 1},
        {"Distortion", PS_FX_DRIVE, 0},      {"Saturator", PS_FX_DRIVE, 0},
        {"Bit crusher", PS_FX_DRIVE, 0},     {"Lo-fi", PS_FX_DRIVE, 0},
        {"Vinyl A", PS_FX_DRIVE, 0},         {"Vinyl B", PS_FX_DRIVE, 0},
        {"Cassette", PS_FX_DRIVE, 0},        {"Compressor", PS_FX_DYNAMICS, 0},
        {"Sidechain ducker", PS_FX_DYNAMICS, 0},
        {"Transient shaper", PS_FX_DYNAMICS, 0},
        {"Chorus", PS_FX_MODULATION, 1},
        {"Vintage chorus", PS_FX_MODULATION, 0},
        {"Flanger", PS_FX_MODULATION, 1},    {"Phaser", PS_FX_MODULATION, 1},
        {"Tremolo/pan", PS_FX_MODULATION, 1},
        {"Slicer", PS_FX_MODULATION, 0},     {"Ring modulator", PS_FX_MODULATION, 0},
    };
    for (int i = 0; i < 16; i++) {
        const ps_fx_desc *d = find(want[i].name);
        CHECK_EQ_I64(d->group, want[i].group);
        CHECK_EQ_I64(d->input_ok, want[i].input);
        CHECK_EQ_I64(d->bus_ok, 1);
        CHECK_EQ_I64(d->heavy, 0);
    }
}

/* --- Filter and tone ----------------------------------------------------- */

static void test_filter_drive(void) {
    /* Cutoff 40 * 500^v Hz; Q 0.5 * 24^v; drive off. 1 kHz, Butterworth. */
    float cut = logf(25.0f) / logf(500.0f), q = logf(1.41421f) / logf(24.0f);
    float pass = gain_db("Filter + drive", cut, q, 0, 50, 0.01f);
    float lo = 500, hi = 2000;
    for (int i = 0; i < 12; i++) {
        float mid = sqrtf(lo * hi);
        if (gain_db("Filter + drive", cut, q, 0, mid, 0.01f) > pass - 3.01f) {
            lo = mid;
        } else {
            hi = mid;
        }
    }
    NEAR(lo, 1000.0f, 50.0f);
    /* The drive adds harmonics. */
    inst x = inst_open(find("Filter + drive"));
    inst_set(&x, 1, q, 1);
    make_sine(in, SEC, 500, 0.25f);
    inst_run(&x, in, in, out_l, out_r, SEC, NULL);
    CHECK(tone(out_l + SEC / 2, SEC / 2, 1500) >
          0.1f * tone(out_l + SEC / 2, SEC / 2, 500));
    inst_close(&x);
}

static void test_morph(void) {
    float cut = logf(25.0f) / logf(500.0f); /* 1 kHz */
    float q = logf(2.0f) / logf(24.0f);     /* Q 1 */
    const char *n = "Morphing filter";
    BELOW(gain_db(n, cut, q, 0, 10000, 0.1f), -30.0f);
    NEAR(gain_db(n, cut, q, 0, 100, 0.1f) - gain_db(n, cut, q, 0, 50, 0.1f), 0, 0.5f);
    BELOW(gain_db(n, cut, q, 1, 100, 0.1f), -30.0f);
    BELOW(gain_db(n, cut, q, 0.5f, 1000, 0.1f), -30.0f); /* notch in the middle */
    NEAR(gain_db(n, cut, q, 0.5f, 100, 0.1f), gain_db(n, cut, q, 0.5f, 10000, 0.1f), 1.0f);
}

static void test_isolator(void) {
    const char *n = "Isolator";
    float flat = gain_db(n, 0.5f, 0.5f, 0.5f, 1000, 0.1f);
    static const float hz[7] = {40, 100, 300, 1000, 3000, 8000, 16000};
    for (int i = 0; i < 7; i++) {
        NEAR(gain_db(n, 0.5f, 0.5f, 0.5f, hz[i], 0.1f), flat, 0.3f);
    }
    BELOW(gain_db(n, 0, 0.5f, 0.5f, 60, 0.1f), -40.0f);
    NEAR(gain_db(n, 0, 0.5f, 0.5f, 8000, 0.1f), flat, 0.5f);
    BELOW(gain_db(n, 0.5f, 0, 0.5f, 950, 0.1f), -30.0f);
    BELOW(gain_db(n, 0.5f, 0.5f, 0, 15000, 0.1f), -40.0f);
    NEAR(gain_db(n, 0.5f, 0.5f, 0, 100, 0.1f), flat, 0.5f);
    NEAR(gain_db(n, 1, 0.5f, 0.5f, 50, 0.1f) - flat, 6.0f, 0.5f);
}

static void test_eq(void) {
    const char *n = "3-band EQ";
    NEAR(gain_db(n, 0.5f, 0.5f, 0.5f, 1000, 0.1f), 0, 0.1f);
    NEAR(gain_db(n, 1, 0.5f, 0.5f, 30, 0.05f), 12, 0.5f);
    NEAR(gain_db(n, 0.5f, 0, 0.5f, 1000, 0.1f), -12, 0.5f);
    NEAR(gain_db(n, 0.5f, 0.5f, 1, 18000, 0.05f), 12, 0.5f);
    NEAR(gain_db(n, 0.5f, 0.5f, 1, 100, 0.1f), 0, 0.3f);
}

/* Frequency of the largest gain, on a fine sweep. */
static float peak_hz(const char *name, float a, float b, float c, float from,
                     float to, float amp) {
    float best = -1000, at = 0;
    for (float hz = from; hz <= to; hz *= 1.02f) {
        float g = gain_db(name, a, b, c, hz, amp);
        if (g > best) {
            best = g;
            at = hz;
        }
    }
    return at;
}

static void test_wah(void) {
    /* Rest frequency 300 * 8^v Hz; no envelope. */
    NEAR(peak_hz("Wah", 0.5f, 0, 1, 500, 1500, 0.05f), 848.5f, 42.0f);
    NEAR(peak_hz("Wah", 0, 0, 1, 200, 500, 0.05f), 300.0f, 15.0f);
    /* The envelope moves the peak up: a loud tone far above the rest
     * frequency gets through better than a quiet one. */
    CHECK(gain_db("Wah", 0, 1, 1, 2400, 0.5f) >
          gain_db("Wah", 0, 1, 1, 2400, 0.005f) + 6.0f);
}

/* --- Drive and lo-fi ------------------------------------------------------ */

/* Harmonics relative to the fundamental for a 500 Hz sine. */
static float thd(const char *name, float a, float b, float c) {
    inst x = inst_open(find(name));
    inst_set(&x, a, b, c);
    make_sine(in, SEC, 500, 0.25f);
    inst_run(&x, in, in, out_l, out_r, SEC, NULL);
    inst_close(&x);
    double sum = 0;
    for (int h = 2; h <= 20; h++) {
        double t = (double)tone(out_l + SEC / 2, SEC / 2, 500.0f * (float)h);
        sum += t * t;
    }
    return (float)sqrt(sum) / tone(out_l + SEC / 2, SEC / 2, 500);
}

/* A 5 kHz sine at full drive: the worst component up to 20 kHz that is not a
 * harmonic, in dB below the fundamental. */
static float worst_alias(const char *name, float a, float b, float c) {
    inst x = inst_open(find(name));
    inst_set(&x, a, b, c);
    make_sine(in, SEC, 5000, 1.0f);
    inst_run(&x, in, in, out_l, out_r, SEC, NULL);
    inst_close(&x);
    float base = tone(out_l + SEC / 2, SEC / 2, 5000), worst = 0;
    float at = 0;
    for (int k = 1; k <= 20; k++) {
        if (k % 5 == 0) {
            continue;
        }
        float t = tone(out_l + SEC / 2, SEC / 2, 1000.0f * (float)k);
        if (t > worst) {
            worst = t;
            at = 1000.0f * (float)k;
        }
    }
    if (getenv("PS_FX_REPORT")) {
        printf("alias %-16s %6.1f dB at %g Hz\n", name, (double)db(worst / base),
               (double)at);
    }
    return db(worst / base);
}

static void test_overdrive(void) {
    BELOW(thd("Overdrive", 0, 1, 0.5f), 0.05f);
    CHECK(thd("Overdrive", 1, 1, 0.5f) > 0.25f);
    BELOW(worst_alias("Overdrive", 1, 1, 0.5f), -40.0f);
}

static void test_distortion(void) {
    CHECK(thd("Distortion", 1, 1, 0.5f) > 0.35f);
    BELOW(worst_alias("Distortion", 1, 1, 0.5f), -40.0f);
    /* The level knob closes completely. */
    BELOW(gain_db("Distortion", 0.5f, 0.5f, 0, 500, 0.25f), -100.0f);
}

static void test_saturator(void) {
    /* Mix 0 is the input, 16 samples late. */
    inst x = inst_open(find("Saturator"));
    inst_set(&x, 1, 0.5f, 0);
    make_noise(in, SEC, 0.5f, 4);
    inst_run(&x, in, in, out_l, out_r, SEC, NULL);
    float err = 0;
    for (int i = 16; i < SEC; i++) {
        err = fmaxf(err, fabsf(out_l[i] - in[i - 16]));
    }
    BELOW(err, 1e-6f);
    inst_close(&x);
    CHECK(thd("Saturator", 1, 1, 1) > 0.1f);
    BELOW(thd("Saturator", 0, 1, 1), 0.02f);
    BELOW(worst_alias("Saturator", 1, 1, 1), -40.0f);
    BELOW(worst_alias("Filter + drive", 1, 0.109f, 1), -40.0f);
    BELOW(worst_alias("Cassette", 1, 0, 0), -40.0f);
    BELOW(worst_alias("Vinyl B", 1, 0, 1), -40.0f);
}

static void test_bit_crusher(void) {
    /* 16 - 14 v bits (v = 6/7 gives 4), period 48^v samples. */
    inst x = inst_open(find("Bit crusher"));
    make_noise(in, SEC, 0.9f, 8);
    inst_set(&x, 6.0f / 7.0f, 0, 1);
    inst_run(&x, in, in, out_l, out_r, SEC, NULL);
    for (int i = 0; i < 1000; i++) {
        float steps = out_l[i] * 8.0f;
        NEAR(steps, roundf(steps), 1e-3f);
    }
    inst_close(&x);
    x = inst_open(find("Bit crusher"));
    inst_set(&x, 0, 1, 1);
    inst_run(&x, in, in, out_l, out_r, SEC, NULL);
    int changes = 0;
    for (int i = 1; i < SEC; i++) {
        changes += out_l[i] != out_l[i - 1];
    }
    NEAR((float)changes, 1000.0f, 20.0f);
    inst_close(&x);
}

static void test_lofi(void) {
    const char *n = "Lo-fi";
    BELOW(gain_db(n, 0.5f, 0, 1, 10000, 0.25f), gain_db(n, 0.5f, 0, 1, 200, 0.25f) - 24);
    CHECK(gain_db(n, 0, 1, 1, 10000, 0.25f) > -6);
}

/* Largest deviation in pitch of a 1 kHz sine, as a fraction. */
static float wow_depth(const char *name, float a, float b, float c) {
    inst x = inst_open(find(name));
    inst_set(&x, a, b, c);
    make_sine(in, LEN, 1000, 0.25f);
    inst_run(&x, in, in, out_l, out_r, LEN, NULL);
    inst_close(&x);
    float last = -1, lo = 1e9f, hi = 0;
    int cycles = 0;
    float start = 0;
    for (int i = SEC; i < LEN; i++) {
        if (out_l[i - 1] < 0 && out_l[i] >= 0) {
            float t = (float)(i - 1) + out_l[i - 1] / (out_l[i - 1] - out_l[i]);
            if (last < 0) {
                start = last = t;
            } else if (++cycles == 20) { /* average over 20 ms */
                float period = (t - start) / 20;
                lo = fminf(lo, period);
                hi = fmaxf(hi, period);
                cycles = 0;
                start = t;
            }
        }
    }
    return (hi - lo) / 96.0f;
}

static void test_vinyl_a(void) {
    BELOW(wow_depth("Vinyl A", 0, 0, 0), 0.0003f);
    /* Depth 2.0 ms at 0.55 Hz: 2 pi f d = 0.69 % of pitch. */
    NEAR(wow_depth("Vinyl A", 1, 0, 0), 0.0069f, 0.0008f);
}

/* Number of crackles: samples that stand out of a low sine. */
static int clicks(const char *name, float a, float b, float c, int *first) {
    inst x = inst_open(find(name));
    inst_set(&x, a, b, c);
    make_sine(in, LEN, 100, 0.25f);
    inst_run(&x, in, in, out_l, out_r, LEN, NULL);
    inst_close(&x);
    int n = 0, last = -1000;
    for (int i = SEC; i < LEN; i++) {
        if (fabsf(out_l[i] - 2 * out_l[i - 1] + out_l[i - 2]) > 0.004f) {
            if (i - last > 480) {
                if (first && n < 64) {
                    first[n] = i;
                }
                n++;
            }
            last = i;
        }
    }
    return n;
}

static void test_vinyl_b(void) {
    CHECK_EQ_I64(clicks("Vinyl B", 0, 0, 0.5f, NULL), 0);
    int at[64];
    int n = clicks("Vinyl B", 0, 1, 0.5f, at);
    CHECK(n > 10);
    /* The scratch comes round once per turn of a 33 rpm record, 1.8 s. */
    int repeats = 0;
    for (int i = 0; i < n && i < 64; i++) {
        for (int j = 0; j < n && j < 64; j++) {
            repeats += abs(at[j] - at[i] - 86400) <= 2;
        }
    }
    CHECK(repeats >= 2);
    CHECK_EQ_I64(clicks("Vinyl A", 0, 0, 0, NULL), 0);
    CHECK(clicks("Vinyl A", 0, 1, 0, NULL) > 10);
}

static void test_cassette(void) {
    const char *n = "Cassette";
    float worn = gain_db(n, 0, 0, 1, 10000, 0.1f) - gain_db(n, 0, 0, 1, 500, 0.1f);
    float fresh = gain_db(n, 0, 0, 0, 10000, 0.1f) - gain_db(n, 0, 0, 0, 500, 0.1f);
    BELOW(worn, fresh - 10);
    CHECK(fresh > -3);
    BELOW(wow_depth(n, 0, 0, 0), 0.0003f);
    CHECK(wow_depth(n, 0, 1, 0) > 0.003f);
}

/* --- Dynamics ------------------------------------------------------------- */

static void test_compressor(void) {
    /* Threshold -40 v dBFS (peak), ratio 16^v. */
    const char *n = "Compressor";
    float a = powf(10, -12.0f / 20), b = powf(10, -4.0f / 20);
    static const float v[3] = {0.25f, 0.5f, 1.0f}, ratio[3] = {2, 4, 16};
    for (int i = 0; i < 3; i++) {
        float low = gain_db(n, 0.5f, v[i], 0.5f, 1000, a) - 12;
        float high = gain_db(n, 0.5f, v[i], 0.5f, 1000, b) - 4;
        NEAR(high - low, 8 / ratio[i], 0.5f);
    }
    /* Below the threshold it is linear. */
    NEAR(gain_db(n, 0.5f, 1, 0.5f, 1000, 0.05f), gain_db(n, 0.5f, 1, 0.5f, 1000, 0.01f), 0.1f);
}

static void test_ducker(void) {
    inst x = inst_open(find("Sidechain ducker"));
    make_sine(in, LEN, 1000, 0.25f);
    inst_set(&x, 0.75f, 0.5f, 0.5f);
    inst_run(&x, in, in, out_l, out_r, SEC, NULL);
    NEAR(peak(out_l + SEC / 2, SEC / 2), 0.25f, 1e-4f); /* no key: untouched */
    make_sine(key, LEN, 60, 0.7f);
    inst_run(&x, in, in, out_l, out_r, SEC, key);
    /* Depth v: the gain under a loud key is 1 - v. */
    NEAR(db(tone(out_l + SEC / 2, SEC / 2, 1000) / 0.25f), -12.04f, 0.5f);
    memset(key, 0, sizeof key);
    inst_run(&x, in, in, out_l, out_r, 3 * SEC, key);
    NEAR(peak(out_l + 2 * SEC, SEC), 0.25f, 0.003f);
    inst_close(&x);
}

/* Level of the first 5 ms of a burst against its level 200 ms on. */
static float onset_db(float a, float b) {
    inst x = inst_open(find("Transient shaper"));
    inst_set(&x, a, b, 0.5f);
    make_sine(in, SEC, 1000, 0.2f);
    memset(in, 0, SEC / 2 * sizeof *in);
    inst_run(&x, in, in, out_l, out_r, SEC, NULL);
    inst_close(&x);
    return db(rms(out_l + SEC / 2 + 48, 240) / rms(out_l + SEC / 2 + 9600, 4800));
}

/* A decaying tail against the input's. */
static float tail_db(float b) {
    inst x = inst_open(find("Transient shaper"));
    inst_set(&x, 0.5f, b, 0.5f);
    make_sine(in, SEC, 1000, 0.5f);
    for (int i = 0; i < SEC; i++) {
        in[i] *= expf(-(float)i / 4800.0f);
    }
    inst_run(&x, in, in, out_l, out_r, SEC, NULL);
    inst_close(&x);
    return db(rms(out_l + 9600, 4800) / rms(in + 9600, 4800));
}

static void test_transient(void) {
    NEAR(onset_db(0.5f, 0.5f), 0, 0.1f);
    CHECK(onset_db(1, 0.5f) > 6);
    BELOW(onset_db(0, 0.5f), -6.0f);
    NEAR(tail_db(0.5f), 0, 0.1f);
    CHECK(tail_db(1) > 4);
    BELOW(tail_db(0), -4.0f);
}

int main(void) {
    test_names();
    test_filter_drive();
    test_morph();
    test_isolator();
    test_eq();
    test_wah();
    test_overdrive();
    test_distortion();
    test_saturator();
    test_bit_crusher();
    test_lofi();
    test_vinyl_a();
    test_vinyl_b();
    test_cassette();
    test_compressor();
    test_ducker();
    test_transient();
    return TEST_RESULT();
}
