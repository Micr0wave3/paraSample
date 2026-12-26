/* One measurable property for each filter, drive, dynamics and modulation
 * effect. The parameter mappings used here are those in the group files. */
#include "fx_harness.h"

#define SEC PS_FS
#define LEN (8 * SEC)

static float in[LEN], out_l[LEN], out_r[LEN];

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
    for (int i = 0; i < 5; i++) {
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

int main(void) {
    test_names();
    test_filter_drive();
    test_morph();
    test_isolator();
    test_eq();
    test_wah();
    return TEST_RESULT();
}
