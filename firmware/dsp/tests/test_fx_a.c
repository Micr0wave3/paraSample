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
    for (int i = 0; i < 23; i++) {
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

/* A sine of hz at full scale: the worst component from 20 Hz to 20 kHz that
 * is not a harmonic, in dB below the fundamental. hz is a whole kHz, so every
 * harmonic and alias is one too. */
static float worst_alias(const char *name, float a, float b, float c, int khz) {
    inst x = inst_open(find(name));
    inst_set(&x, a, b, c);
    make_sine(in, SEC, 1000.0f * (float)khz, 1.0f);
    inst_run(&x, in, in, out_l, out_r, SEC, NULL);
    inst_close(&x);
    const float *o = out_l + SEC / 2;
    float base = tone(o, SEC / 2, 1000.0f * (float)khz), worst = 0, at = 0;
    for (int k = 1; k <= 20; k++) {
        if (k % khz == 0) {
            continue;
        }
        float t = tone(o, SEC / 2, 1000.0f * (float)k);
        if (t > worst) {
            worst = t;
            at = 1000.0f * (float)k;
        }
    }
    if (getenv("PS_FX_REPORT")) {
        printf("alias %-16s %2d kHz %6.1f dB at %g Hz\n", name, khz,
               (double)db(worst / base), (double)at);
    }
    return db(worst / base);
}

#define ALIAS_FREE(name, a, b, c)                       \
    do {                                                \
        BELOW(worst_alias(name, a, b, c, 5), -50.0f);   \
        BELOW(worst_alias(name, a, b, c, 10), -45.0f);  \
    } while (0)

/* The six shapers at full drive, and the distortion at half drive too. */
static void test_aliases(void) {
    ALIAS_FREE("Overdrive", 1, 1, 0.5f);
    ALIAS_FREE("Distortion", 1, 1, 0.5f);
    ALIAS_FREE("Distortion", 0.7071f, 1, 0.5f); /* half the range in dB */
    ALIAS_FREE("Saturator", 1, 1, 1);
    ALIAS_FREE("Filter + drive", 1, 0.109f, 1);
    ALIAS_FREE("Cassette", 1, 0, 0);
    ALIAS_FREE("Vinyl B", 1, 0, 1);
}

static void test_overdrive(void) {
    BELOW(thd("Overdrive", 0, 1, 0.5f), 0.05f);
    CHECK(thd("Overdrive", 1, 1, 0.5f) > 0.25f);
}

static void test_distortion(void) {
    CHECK(thd("Distortion", 1, 1, 0.5f) > 0.35f);
    /* The level knob closes completely. */
    BELOW(gain_db("Distortion", 0.5f, 0.5f, 0, 500, 0.25f), -100.0f);
}

static void test_saturator(void) {
    /* Mix 0 is the input, late by the oversampling. */
    inst x = inst_open(find("Saturator"));
    inst_set(&x, 1, 0.5f, 0);
    make_noise(in, SEC, 0.5f, 4);
    inst_run(&x, in, in, out_l, out_r, SEC, NULL);
    float err = 0;
    for (int i = 15; i < SEC; i++) {
        err = fmaxf(err, fabsf(out_l[i] - in[i - 15]));
    }
    BELOW(err, 1e-6f);
    inst_close(&x);
    CHECK(thd("Saturator", 1, 1, 1) > 0.1f);
    BELOW(thd("Saturator", 0, 1, 1), 0.02f);
}

static void test_bit_crusher(void) {
    /* 16 - 12 v bits, period 48^v samples. */
    inst x = inst_open(find("Bit crusher"));
    make_noise(in, SEC, 0.9f, 8);
    inst_set(&x, 1, 0, 1);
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
    /* Fully crushed (4 bits), a tone at -18 dBFS is still there. */
    CHECK(gain_db("Bit crusher", 1, 0, 1, 500, 0.126f) > -6.0f);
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
    CHECK(fresh > -1); /* new tape keeps the top */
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

/* A kick on every beat at 120 bpm, peak -3 dBFS, keys a steady tone. The
 * gain between the kicks must come back at every release setting: the key is
 * limited to the threshold, so the release starts from there and not from the
 * kick's peak. */
static void test_ducker_recovers(void) {
    for (int i = 0; i < 4 * SEC; i++) {
        float t = (float)(i % (SEC / 2)) / SEC;
        key[i] = 0.708f * expf(-t * 12.0f) *
                 sinf(6.2831853f * (50.0f * t + 3.0f * (1 - expf(-30 * t))));
    }
    make_sine(in, 4 * SEC, 1000, 0.25f);
    static const float least[5] = {-0.5f, -0.5f, -1.2f, -3.0f, -4.5f};
    for (int k = 0; k < 5; k++) {
        inst x = inst_open(find("Sidechain ducker"));
        inst_set(&x, 0.5f, 0.5f, (float)k / 4);
        inst_run(&x, in, in, out_l, out_r, 4 * SEC, key);
        inst_close(&x);
        float lo = 0, hi = -100;
        for (int at = 3 * SEC; at < 4 * SEC; at += 48) {
            float g = db(rms(out_l + at, 48) / rms(in + at, 48));
            lo = fminf(lo, g);
            hi = fmaxf(hi, g);
        }
        NEAR(lo, -6.02f, 0.3f);
        CHECK(hi > least[k]);
    }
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

/* --- Modulation ----------------------------------------------------------- */

/* Delay in samples of an impulse sent in at `at`, on one side. */
static int impulse_delay(const char *name, float a, float b, float c, int at,
                         int side) {
    inst x = inst_open(find(name));
    inst_set(&x, a, b, c);
    memset(in, 0, sizeof in);
    in[at] = 0.5f;
    inst_run(&x, in, in, out_l, out_r, 2 * SEC, NULL);
    inst_close(&x);
    const float *o = side ? out_r : out_l;
    int best = at;
    for (int i = at; i < at + 2400; i++) {
        if (fabsf(o[i]) > fabsf(o[best])) {
            best = i;
        }
    }
    return best - at;
}

/* The largest pitch swing of the wet signal of a 2 kHz tone, in cents either
 * way, on the left. wet = out / scale - dry * in, so that a mixed effect can
 * be measured by taking its dry part away. */
static float swing_cents(const char *name, float rate, float depth, float third,
                         float bpm, float scale, float dry) {
    inst x = inst_open(find(name));
    x.ctx.bpm = bpm;
    inst_set(&x, rate, depth, third);
    make_sine(in, 4 * SEC, 2000, 0.25f);
    inst_run(&x, in, in, out_l, out_r, 4 * SEC, NULL);
    inst_close(&x);
    for (int i = 0; i < 4 * SEC; i++) {
        out_l[i] = out_l[i] / scale - dry * in[i];
    }
    /* Each period from one rising zero crossing to the next. */
    float last = -1, worst = 0;
    for (int i = SEC / 2; i < 4 * SEC; i++) {
        if (out_l[i - 1] < 0 && out_l[i] >= 0) {
            float t = (float)(i - 1 - SEC / 2) +
                      out_l[i - 1] / (out_l[i - 1] - out_l[i]);
            if (last >= 0) {
                float c = fabsf(1200.0f * log2f(24.0f / (t - last)));
                worst = fmaxf(worst, c);
            }
            last = t;
        }
    }
    return worst;
}

/* The rate knob cannot turn a chorus into a pitch wobble: depth gives way as
 * the rate rises. */
static void test_pitch_swing(void) {
    static const struct {
        const char *name;
        float third, scale, dry, half, full; /* limits in cents */
    } e[4] = {
        {"Chorus", 1, 1, 0, 52, 103},
        {"Vintage chorus", 1, 1, 0, 52, 103},
        {"Flanger", 0, 0.66f, 1, 52, 103},
        {"Phaser", 0, 0.66f, 1, 52, 103},
    };
    for (int k = 0; k < 4; k++) {
        float most_half = 0, most_full = 0;
        for (int r = 0; r < 9; r++) {
            float rate = ((float)r + 0.5f) / 9;
            for (int fast = 0; fast < 2; fast++) {
                float bpm = fast ? 300.0f : 120.0f;
                most_half = fmaxf(most_half,
                                  swing_cents(e[k].name, rate, 0.5f, e[k].third,
                                              bpm, e[k].scale, e[k].dry));
                most_full = fmaxf(most_full,
                                  swing_cents(e[k].name, rate, 1, e[k].third,
                                              bpm, e[k].scale, e[k].dry));
            }
        }
        if (getenv("PS_FX_REPORT")) {
            printf("swing %-15s %7.1f %7.1f cents\n", e[k].name,
                   (double)most_half, (double)most_full);
        }
        BELOW(most_half, e[k].half);
        BELOW(most_full, e[k].full);
        /* It still moves. */
        CHECK(swing_cents(e[k].name, 0.5f, 1, e[k].third, 120, e[k].scale,
                          e[k].dry) > 5);
    }
}

static void test_chorus(void) {
    /* Mix 1 is the delayed signal alone: 12 ms, moved by depth * 6 ms with a
     * sine of 2 beats (1 s at 120 bpm); the right side is a quarter behind. */
    NEAR((float)impulse_delay("Chorus", 0.5f, 0, 1, 12000, 0), 576, 1);
    NEAR((float)impulse_delay("Chorus", 0.5f, 1, 1, 12000 - 864, 0), 864, 4);
    NEAR((float)impulse_delay("Chorus", 0.5f, 1, 1, 12000 - 576, 1), 576, 4);
    NEAR((float)impulse_delay("Chorus", 0.5f, 1, 1, 36000 - 288, 0), 288, 4);
    NEAR((float)impulse_delay("Chorus", 0.5f, 1, 1, 24000 - 864, 1), 864, 4);
}

static void test_vintage_chorus(void) {
    /* 9 ms, moved by depth * 4 ms with a triangle; the sides opposed. The
     * band limit adds a few samples. */
    const char *n = "Vintage chorus";
    int rest = impulse_delay(n, 0.5f, 0, 1, 12000, 0);
    NEAR((float)rest, 432, 8);
    NEAR((float)(impulse_delay(n, 0.5f, 1, 1, 12000 - rest - 192, 0) - rest), 192, 4);
    NEAR((float)(impulse_delay(n, 0.5f, 1, 1, 12000 - rest + 192, 1) - rest), -192, 4);
    BELOW(gain_db(n, 0.5f, 0, 1, 16000, 0.2f), -9.0f);
}

/* Depth of the deepest notch against the highest point between two
 * frequencies, in dB. */
static float notch_range(const char *name, float a, float b, float c,
                         float from, float to, float *notch_hz) {
    float lo = 1000, hi = -1000;
    for (float hz = from; hz <= to; hz *= 1.01f) {
        float g = gain_db(name, a, b, c, hz, 0.1f);
        if (g < lo) {
            lo = g;
            *notch_hz = hz;
        }
        hi = fmaxf(hi, g);
    }
    return hi - lo;
}

static void test_flanger(void) {
    /* Depth 0: a fixed 1 ms (48 samples), so the first notch is at 500 Hz. */
    float at = 0;
    CHECK(notch_range("Flanger", 0.5f, 0, 0, 250, 1000, &at) > 25);
    NEAR(at, 500, 10);
    /* Feedback sharpens the peaks. */
    CHECK(gain_db("Flanger", 0.5f, 0, 1, 1000, 0.05f) -
              gain_db("Flanger", 0.5f, 0, 1, 750, 0.05f) >
          gain_db("Flanger", 0.5f, 0, 0, 1000, 0.05f) -
              gain_db("Flanger", 0.5f, 0, 0, 750, 0.05f) + 6);
}

static void test_phaser(void) {
    float at = 0;
    CHECK(notch_range("Phaser", 0.5f, 0, 0, 100, 8000, &at) > 25);
    /* The notch sweeps: with full depth the gain at one frequency varies. */
    inst x = inst_open(find("Phaser"));
    inst_set(&x, 0.5f, 1, 0);
    make_sine(in, LEN, 1000, 0.2f);
    inst_run(&x, in, in, out_l, out_r, 2 * SEC, NULL);
    inst_close(&x);
    float lo = 10, hi = 0;
    for (int i = SEC / 2; i < 2 * SEC; i += 480) {
        float r = rms(out_l + i, 480);
        lo = fminf(lo, r);
        hi = fmaxf(hi, r);
    }
    CHECK(db(hi / lo) > 12);
}

/* The phaser's right side is swept a quarter of a cycle ahead of the left. */
static void test_phaser_stereo(void) {
    inst x = inst_open(find("Phaser"));
    inst_set(&x, 0.5f, 1, 0); /* 2 beats: 1 s a cycle */
    make_sine(in, LEN, 1000, 0.2f);
    inst_run(&x, in, in, out_l, out_r, 4 * SEC, NULL);
    inst_close(&x);
    float same = 0, ahead = 0;
    for (int at = SEC; at < 3 * SEC; at += 480) {
        float r = rms(out_r + at, 480);
        same = fmaxf(same, fabsf(r - rms(out_l + at, 480)));
        ahead = fmaxf(ahead, fabsf(r - rms(out_l + at + SEC / 4, 480)));
    }
    CHECK(same > 0.05f);
    BELOW(ahead, 0.005f);
}

/* Envelope of a 2 kHz sine, one value per ms. */
static void envelope(const float *x, int ms, float *e) {
    for (int i = 0; i < ms; i++) {
        e[i] = rms(x + 48 * i, 48);
    }
}

static void test_tremolo(void) {
    /* Depth 1, shape 0 (sides in phase), rate 0.5: 2 beats. At 90 bpm the
     * cycle is 1.3333 s. */
    static float el[4000], er[4000];
    for (int shape = 0; shape < 2; shape++) {
        inst x = inst_open(find("Tremolo/pan"));
        x.ctx.bpm = 90;
        inst_set(&x, 0.5f, 1, (float)shape);
        make_sine(in, LEN, 2000, 0.25f);
        inst_run(&x, in, in, out_l, out_r, 4 * SEC, NULL);
        inst_close(&x);
        envelope(out_l, 4000, el);
        envelope(out_r, 4000, er);
        /* Cycle length from the times the gain passes its middle upwards. */
        float mid = 0.5f * peak(el, 4000);
        int first = -1, last = -1, cycles = -1;
        for (int i = 1; i < 4000; i++) {
            if (el[i - 1] < mid && el[i] >= mid && i - last > 100) {
                first = first < 0 ? i : first;
                last = i;
                cycles++;
            }
        }
        CHECK(cycles >= 1);
        NEAR((float)(last - first) / (float)cycles, 1333.3f, 5);
        int same = 0;
        for (int i = 0; i < 4000; i++) {
            same += (el[i] > mid) == (er[i] > mid);
        }
        if (shape == 0) {
            CHECK(same > 3960);
        } else {
            CHECK(same < 40);
        }
    }
}

static void test_slicer(void) {
    /* Rate 0.5: sixteenths, 6000 samples a step at 120 bpm. Pattern 0.5 is
     * the fifth of eight: x.xx.x.x. Depth 1: silent in the gaps. */
    static const int want[8] = {1, 0, 1, 1, 0, 1, 0, 1};
    inst x = inst_open(find("Slicer"));
    inst_set(&x, 0.5f, 0.5f, 1);
    make_sine(in, LEN, 2000, 0.25f);
    inst_run(&x, in, in, out_l, out_r, 2 * SEC, NULL);
    inst_close(&x);
    for (int s = 0; s < 16; s++) {
        float r = rms(out_l + 6000 * s + 1000, 4000);
        if (want[s % 8]) {
            CHECK(r > 0.15f);
        } else {
            BELOW(r, 1e-3f);
        }
    }
}

/* An open gate rests: a steady input comes out steady. */
static void test_slicer_open_is_steady(void) {
    inst x = inst_open(find("Slicer"));
    inst_set(&x, 0.5f, 0.5f, 1); /* x.xx.x.x in sixteenths */
    for (int i = 0; i < SEC; i++) {
        in[i] = 0.25f;
    }
    inst_run(&x, in, in, out_l, out_r, SEC / 2, NULL);
    inst_close(&x);
    float lo = 1, hi = 0;
    for (int i = 1000; i < 5000; i++) {
        lo = fminf(lo, out_l[i]);
        hi = fmaxf(hi, out_l[i]);
    }
    CHECK(lo > 0.2f);
    CHECK(hi - lo == 0.0f);
}

/* Peak above 5 kHz (two second-order Butterworth high-passes) in dBFS. */
static float high_peak_db(float *x, int n) {
    for (int q = 0; q < 2; q++) {
        double w = 6.283185307179586 * 5000 / SEC, c = cos(w);
        double alpha = sin(w) / 2 / (q ? 1.3066 : 0.5412), a0 = 1 + alpha;
        double b0 = (1 + c) / 2 / a0, b1 = -(1 + c) / a0;
        double a1 = -2 * c / a0, a2 = (1 - alpha) / a0;
        double x1 = 0, x2 = 0, y1 = 0, y2 = 0;
        for (int i = 0; i < n; i++) {
            double y = b0 * (double)x[i] + b1 * x1 + b0 * x2 - a1 * y1 - a2 * y2;
            x2 = x1;
            x1 = (double)x[i];
            y2 = y1;
            y1 = y;
            x[i] = (float)y;
        }
    }
    return db(peak(x + SEC / 4, n - SEC / 4));
}

/* The gate's edges are soft enough not to tick on a low tone. */
static void test_slicer_edges(void) {
    inst x = inst_open(find("Slicer"));
    inst_set(&x, 0.5f, 0.5f, 1);
    make_sine(in, 2 * SEC, 110, 0.5f);
    inst_run(&x, in, in, out_l, out_r, 2 * SEC, NULL);
    inst_close(&x);
    BELOW(high_peak_db(out_l, 2 * SEC), -80.0f);
}

/* --- Song position -------------------------------------------------------- */

/* While the song runs, the slicer's steps sit on the beat, wherever in the
 * song the effect was switched on. */
static void test_slicer_on_the_beat(void) {
    static const int want[8] = {1, 0, 1, 1, 0, 1, 0, 1};
    inst x = inst_open(find("Slicer"));
    inst_set(&x, 0.5f, 0.5f, 1);
    x.ctx.running = true;
    x.pos = 100001.3125; /* a quarter into step 5 of its cycle of two beats */
    make_sine(in, 2 * SEC, 2000, 0.25f);
    inst_run(&x, in, in, out_l, out_r, 2 * SEC, NULL);
    inst_close(&x);
    /* Sixteenths of 6000 samples; 5.25 steps into the cycle at sample 0. */
    for (int s = 6; s < 20; s++) {
        int at = (int)((s - 5.25) * 6000);
        float r = rms(out_l + at + 500, 4500);
        if (want[s % 8]) {
            CHECK(r > 0.15f);
        } else {
            BELOW(r, 1e-3f);
        }
    }
}

/* A tremolo's volume is lowest a quarter into each cycle of the song, also
 * at a tempo and a note length that do not divide the sample rate, and after
 * ten minutes. */
static void test_tremolo_on_the_beat(void) {
    static const float rate[2] = {0.5f, 0.72f}; /* 2 beats, half a beat */
    static const double period[2] = {2, 0.5};
    for (int k = 0; k < 2; k++) {
        inst x = inst_open(find("Tremolo/pan"));
        inst_set(&x, rate[k], 1, 0);
        x.ctx.bpm = 137;
        x.ctx.running = true;
        x.pos = 137.0 * 10 + 0.3;
        double start = x.pos;
        make_sine(in, 4 * SEC, 2000, 0.25f);
        inst_run(&x, in, in, out_l, out_r, 4 * SEC, NULL);
        inst_close(&x);
        double per_sample = 137.0 / 60 / SEC;
        int seen = 0;
        for (double cycle = ceil(start / period[k]); ; cycle++) {
            int at = (int)(((cycle + 0.25) * period[k] - start) / per_sample);
            if (at < 480) {
                continue;
            }
            if (at + 480 >= 4 * SEC) {
                break;
            }
            /* 5 ms before and after the minimum are louder than at it. */
            BELOW(rms(out_l + at - 24, 48), 0.002f);
            CHECK(rms(out_l + at - 480, 48) > rms(out_l + at - 24, 48));
            CHECK(rms(out_l + at + 432, 48) > rms(out_l + at - 24, 48));
            seen++;
        }
        CHECK(seen >= 3);
    }
}

/* Two instances switched on at different times agree once both have run:
 * their oscillators come from the song, not from init. */
static void test_locked_to_song(void) {
    static const char *const names[5] = {"Chorus", "Vintage chorus", "Flanger",
                                         "Phaser", "Tremolo/pan"};
    static float late_l[4 * SEC], late_r[4 * SEC];
    const int skip = 40000; /* a multiple of PS_BLOCK */
    make_noise(in, 4 * SEC, 0.25f, 12);
    for (int k = 0; k < 5; k++) {
        inst a = inst_open(find(names[k])), b = inst_open(find(names[k]));
        a.ctx.running = b.ctx.running = true;
        a.pos = 7.0;
        b.pos = 7.0 + skip * 2.0 / SEC;
        inst_set(&a, 0.5f, 1, 0.5f);
        inst_set(&b, 0.5f, 1, 0.5f);
        inst_run(&a, in, in, out_l, out_r, 2 * SEC + skip, NULL);
        inst_run(&b, in + skip, in + skip, late_l, late_r, 2 * SEC, NULL);
        float err = 0;
        for (int i = SEC; i < 2 * SEC; i++) {
            err = fmaxf(err, fabsf(out_l[i + skip] - late_l[i]));
        }
        BELOW(err, 2e-3f);
        inst_close(&a);
        inst_close(&b);
    }
}

/* A jump of the song position (a loop back, a restart) adds no click. */
static void test_position_jump(void) {
    static const char *const names[7] = {
        "Chorus", "Vintage chorus", "Flanger", "Phaser",
        "Tremolo/pan", "Slicer", "Ring modulator"};
    make_sine(in, 3 * SEC, 93.75f, 0.25f);
    for (int k = 0; k < 7; k++) {
        float worst = 0;
        for (int j = 1; j < 8; j++) {
            inst x = inst_open(find(names[k]));
            inst_set(&x, 0.5f, 1, 0.5f);
            x.ctx.running = true;
            const int at = SEC + 4 * PS_BLOCK * j;
            inst_run(&x, in, in, out_l, out_r, at, NULL);
            x.pos += 0.25 * j + 0.03;
            inst_run(&x, in + at, in + at, out_l + at, out_r + at,
                     3 * SEC - at, NULL);
            inst_close(&x);
            float steady = 0, jump = 0;
            for (int i = SEC / 2; i < 3 * SEC; i++) {
                float d = fabsf(out_l[i] - out_l[i - 1]);
                if (i >= at && i < at + SEC / 4) {
                    jump = fmaxf(jump, d);
                } else {
                    steady = fmaxf(steady, d);
                }
            }
            worst = fmaxf(worst, jump - steady);
        }
        BELOW(worst, 0.01f);
    }
}

/* --- Delay interpolation -------------------------------------------------- */

/* The level of a 10 kHz tone stays put while the delay moves. */
static float flutter_db(const char *name, float a, float b, float c) {
    inst x = inst_open(find(name));
    inst_set(&x, a, b, c);
    make_sine(in, 4 * SEC, 10000, 0.25f);
    inst_run(&x, in, in, out_l, out_r, 4 * SEC, NULL);
    inst_close(&x);
    float lo = 1000, hi = 0;
    for (int i = SEC; i < 4 * SEC; i += 48) {
        float r = rms(out_l + i, 48);
        lo = fminf(lo, r);
        hi = fmaxf(hi, r);
    }
    return db(hi / lo);
}

static void test_flutter(void) {
    BELOW(flutter_db("Chorus", 0.5f, 1, 1), 0.8f);
    BELOW(flutter_db("Vinyl A", 1, 0, 0), 0.8f);
}

/* --- Laws of the knobs ----------------------------------------------------- */

/* Both sides a square of this amplitude from `from` to `to`: its magnitude is
 * constant, so followers move as their time constants say. */
static void make_square(float *x, int from, int to, float amp) {
    for (int i = from; i < to; i++) {
        x[i] = (i / 24) % 2 ? -amp : amp;
    }
}

static float gain_at(int i) {
    return db(fabsf(out_l[i]) / fabsf(in[i]));
}

static void test_compressor_times(void) {
    /* Threshold -20 dBFS, ratio 4; release 30 ms * 2^(5.06 v). The gain
     * reduction of a fallen signal comes back at slope * 8.686 dB per time
     * constant. */
    for (int k = 0; k <= 2; k++) {
        float tau = 0.03f * powf(2, 5.06f * (float)k / 2);
        inst x = inst_open(find("Compressor"));
        inst_set(&x, 0.5f, 0.5f, (float)k / 2);
        make_square(in, 0, SEC / 2, 0.9f);
        make_square(in, SEC / 2, 3 * SEC, 0.001f);
        inst_run(&x, in, in, out_l, out_r, 3 * SEC, NULL);
        inst_close(&x);
        int t1 = SEC / 2 + (int)(0.1f * tau * SEC);
        int t2 = SEC / 2 + (int)(0.8f * tau * SEC);
        float rate = (gain_at(t2) - gain_at(t1)) / ((float)(t2 - t1) / SEC);
        NEAR(0.75f * 8.686f / rate, tau, 0.1f * tau);
    }
    /* Attack 5 ms: the level detector is at 63 % after that. */
    inst x = inst_open(find("Compressor"));
    inst_set(&x, 0.5f, 0.5f, 0.5f);
    memset(in, 0, SEC * sizeof *in);
    make_square(in, SEC / 2, SEC, 0.9f);
    inst_run(&x, in, in, out_l, out_r, SEC, NULL);
    inst_close(&x);
    float end = gain_at(SEC - 1) + 0.75f * 3.98f;
    int at = SEC / 2;
    while (at < SEC - 1 && gain_at(at) > end) {
        at++;
    }
    NEAR((float)(at - SEC / 2) / SEC, 0.005f, 0.001f);
}

static void test_ducker_times(void) {
    /* Depth 1: the gain is 1 - amount, and amount follows the key, limited
     * to the threshold: up in 2 ms, down in 30 ms * 2^(5.06 v). */
    for (int k = 0; k <= 2; k++) {
        float tau = 0.03f * powf(2, 5.06f * (float)k / 2);
        inst x = inst_open(find("Sidechain ducker"));
        inst_set(&x, 1, 0.5f, (float)k / 2);
        make_square(in, 0, 3 * SEC, 0.25f);
        memset(key, 0, sizeof key);
        make_square(key, SEC / 2, SEC, 0.9f);
        inst_run(&x, in, in, out_l, out_r, 3 * SEC, key);
        inst_close(&x);
        int down = SEC / 2;
        while (down < SEC && fabsf(out_l[down]) > 0.25f * 0.368f) {
            down++;
        }
        NEAR((float)(down - SEC / 2) / SEC, 0.002f, 0.0002f);
        int up = SEC;
        while (up < 3 * SEC - 1 && fabsf(out_l[up]) < 0.25f * 0.632f) {
            up++;
        }
        NEAR((float)(up - SEC) / SEC, tau, 0.05f * tau);
    }
}

/* The tremolo shows the shared rate knob: each of its nine note lengths, from
 * 32 beats to an eighth of one, against the volume curve it should draw. At
 * 300 bpm and depth 1. */
static void test_lfo_rates(void) {
    for (int r = 0; r < 9; r++) {
        float beats = 32.0f / (float)(1 << r);
        int period = (int)(beats * 9600); /* samples */
        int n = period < 6000 ? 6000 : period * 4 / 5;
        n -= n % PS_BLOCK;
        inst x = inst_open(find("Tremolo/pan"));
        x.ctx.bpm = 300;
        inst_set(&x, ((float)r + 0.5f) / 9, 1, 0);
        make_sine(in, n, 2000, 0.25f);
        inst_run(&x, in, in, out_l, out_r, n, NULL);
        inst_close(&x);
        float worst = 0;
        for (int at = 480; at + 48 <= n; at += 48) {
            float phase = 6.2831853f * (float)(at + 24) / (float)period;
            float want = 1.633f * (0.5f - 0.5f * sinf(phase)) * 0.25f / sqrtf(2);
            worst = fmaxf(worst, fabsf(rms(out_l + at, 48) - want));
        }
        BELOW(worst, 0.02f);
    }
}

/* Steps of a beat, an eighth, a sixteenth and a thirty-second note: pattern
 * x.x.x.x. at full depth, 120 bpm. */
static void test_slicer_rates(void) {
    for (int r = 0; r < 4; r++) {
        int step = 24000 >> r;
        inst x = inst_open(find("Slicer"));
        inst_set(&x, ((float)r + 0.5f) / 4, 0, 1);
        make_sine(in, 4 * SEC, 2000, 0.25f);
        inst_run(&x, in, in, out_l, out_r, 4 * SEC, NULL);
        inst_close(&x);
        for (int s = 0; (s + 1) * step <= 4 * SEC && s < 12; s++) {
            float level = rms(out_l + s * step + 300, step - 300);
            if (s % 2) {
                BELOW(level, 1e-3f);
            } else {
                CHECK(level > 0.15f);
            }
        }
    }
}

static void test_resonance(void) {
    /* At the cutoff a low-pass's gain is its Q: 0.5 * 24^v. */
    float cut = logf(25.0f) / logf(500.0f);
    static const char *const names[2] = {"Filter + drive", "Morphing filter"};
    for (int n = 0; n < 2; n++) {
        for (int k = 0; k <= 2; k++) {
            float v = (float)k / 2, q = 0.5f * powf(24, v);
            float shape = 0; /* drive or shape at 0: clean low-pass */
            float rise = gain_db(names[n], cut, v, shape, 1000, 0.002f) -
                         gain_db(names[n], cut, v, shape, 30, 0.002f);
            NEAR(rise, 20 * log10f(q), 0.7f);
        }
    }
    /* The wah's peak keeps its height and narrows: Q 2 * 6^v. Half as much
     * again above the peak, 0.75 dry + 3 band-pass comes to these. */
    static const float above[3] = {6.2f, 1.2f, -1.6f};
    for (int k = 0; k <= 2; k++) {
        NEAR(gain_db("Wah", 0.5f, 0, (float)k / 2, 1273, 0.02f), above[k], 0.7f);
    }
}

/* The pedals' tone knob is a low-pass from 800 Hz to 17 kHz; against its open
 * setting it takes this much off 8 kHz. */
static void test_pedal_tone(void) {
    static const char *const names[2] = {"Overdrive", "Distortion"};
    for (int n = 0; n < 2; n++) {
        float open = gain_db(names[n], 0.5f, 1, 0.5f, 8000, 0.001f);
        NEAR(gain_db(names[n], 0.5f, 0, 0.5f, 8000, 0.001f) - open, -19.1f, 1.0f);
        NEAR(gain_db(names[n], 0.5f, 0.5f, 0.5f, 8000, 0.001f) - open, -6.6f, 0.7f);
    }
}

static void test_phaser_feedback(void) {
    float at = 0;
    float plain = notch_range("Phaser", 0.5f, 0, 0, 100, 8000, &at);
    float ringing = notch_range("Phaser", 0.5f, 0, 1, 100, 8000, &at);
    /* Feedback sharpens the peak at 577 Hz against its flank at 420 Hz. */
    CHECK(gain_db("Phaser", 0.5f, 0, 1, 577, 0.05f) -
              gain_db("Phaser", 0.5f, 0, 1, 420, 0.05f) >
          gain_db("Phaser", 0.5f, 0, 0, 577, 0.05f) -
              gain_db("Phaser", 0.5f, 0, 0, 420, 0.05f) + 6);
    CHECK(ringing > 10 && plain > 25);
}

static void test_ring_mod(void) {
    /* Carrier 20 * 250^v Hz, sweep off, mix 1. */
    inst x = inst_open(find("Ring modulator"));
    inst_set(&x, logf(15.0f) / logf(250.0f), 0, 1); /* 300 Hz */
    make_sine(in, SEC, 1000, 0.25f);
    inst_run(&x, in, in, out_l, out_r, SEC, NULL);
    inst_close(&x);
    const float *o = out_l + SEC / 2;
    NEAR(tone(o, SEC / 2, 700), tone(o, SEC / 2, 1300), 0.002f);
    CHECK(tone(o, SEC / 2, 700) > 0.15f);
    BELOW(tone(o, SEC / 2, 1000), 0.001f);
}

/* A distortion holds a fading note: a 110 Hz tone falling from -8 to -50 dBFS
 * over 2 s, at full drive, comes out within 12 dB. */
static void test_sustain(void) {
    for (int i = 0; i < 2 * SEC; i++) {
        double t = (double)i / SEC;
        in[i] = (float)(pow(10, (-8 - 21 * t) / 20) *
                        sin(6.283185307179586 * 110 * t));
    }
    inst x = inst_open(find("Distortion"));
    inst_set(&x, 1, 1, 0.5f);
    inst_run(&x, in, in, out_l, out_r, 2 * SEC, NULL);
    inst_close(&x);
    float lo = 1e9f, hi = 0;
    for (int at = SEC / 20; at + 2400 <= 2 * SEC; at += 2400) {
        float r = rms(out_l + at, 2400);
        lo = fminf(lo, r);
        hi = fmaxf(hi, r);
    }
    BELOW(db(hi / lo), 12.0f);
}

/* The make-up gain of the driven effects is set by the drive knob alone: a
 * quiet note comes out the same whether or not a loud one came just before. */
static void test_make_up_ignores_level(void) {
    static const char *const names[3] = {"Filter + drive", "Overdrive",
                                         "Distortion"};
    static float after[SEC], alone[SEC];
    for (int k = 0; k < 3; k++) {
        for (int loud = 0; loud < 2; loud++) {
            inst x = inst_open(find(names[k]));
            inst_set(&x, 0.5f, 0.5f, 0.5f);
            make_sine(in, SEC, 1000, loud ? 0.7f : 0.0f);
            inst_run(&x, in, in, out_l, out_r, SEC / 2, NULL);
            /* 100 ms for the filters to settle, then measure. */
            make_sine(in, SEC, 1000, 0.003f);
            inst_run(&x, in, in, loud ? after : alone, out_r, SEC / 4, NULL);
            inst_close(&x);
        }
        NEAR(db(rms(after + 4800, 4800)), db(rms(alone + 4800, 4800)), 0.2f);
    }
}

int main(void) {
    test_names();
    test_sustain();
    test_make_up_ignores_level();
    test_filter_drive();
    test_morph();
    test_isolator();
    test_eq();
    test_wah();
    test_aliases();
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
    test_ducker_recovers();
    test_transient();
    test_pitch_swing();
    test_chorus();
    test_vintage_chorus();
    test_flanger();
    test_phaser();
    test_phaser_stereo();
    test_tremolo();
    test_slicer();
    test_slicer_edges();
    test_slicer_open_is_steady();
    test_slicer_on_the_beat();
    test_tremolo_on_the_beat();
    test_locked_to_song();
    test_position_jump();
    test_flutter();
    test_compressor_times();
    test_ducker_times();
    test_lfo_rates();
    test_slicer_rates();
    test_resonance();
    test_pedal_tone();
    test_phaser_feedback();
    test_ring_mod();
    return TEST_RESULT();
}
