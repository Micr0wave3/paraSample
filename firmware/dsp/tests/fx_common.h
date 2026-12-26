#ifndef PS_FX_COMMON_H
#define PS_FX_COMMON_H

/* Tests every registered effect must pass, whatever it does: the registry,
 * memory use, silence, moving knobs, parameter jumps and level. The extreme
 * settings are in fx_abuse.h. The work is shared between the programs
 * test_fx_common0.c to 3 in the same way. */
#include "fx_harness.h"

#define SEC PS_FS
#define LEN (12 * SEC) /* multiple of PS_BLOCK */

static float in[LEN], out_l[LEN], out_r[LEN], ref_l[LEN], ref_r[LEN];

/* The bus effects of the design, section 3.4, group by group; h is a heavy
 * one, i one that the input can use too. */
static void test_bus_effects(void) {
    static const struct {
        const char *name;
        int group;
        const char *flags;
    } want[PS_FX_BUS_MAX] = {
        {"Filter + drive", PS_FX_FILTER, ""},
        {"Morphing filter", PS_FX_FILTER, ""},
        {"Isolator", PS_FX_FILTER, ""},
        {"3-band EQ", PS_FX_FILTER, ""},
        {"Wah", PS_FX_FILTER, ""},
        {"Overdrive", PS_FX_DRIVE, "i"},
        {"Distortion", PS_FX_DRIVE, ""},
        {"Saturator", PS_FX_DRIVE, ""},
        {"Bit crusher", PS_FX_DRIVE, ""},
        {"Lo-fi", PS_FX_DRIVE, ""},
        {"Vinyl A", PS_FX_DRIVE, ""},
        {"Vinyl B", PS_FX_DRIVE, ""},
        {"Cassette", PS_FX_DRIVE, ""},
        {"Compressor", PS_FX_DYNAMICS, ""},
        {"Sidechain ducker", PS_FX_DYNAMICS, ""},
        {"Transient shaper", PS_FX_DYNAMICS, ""},
        {"Chorus", PS_FX_MODULATION, "i"},
        {"Vintage chorus", PS_FX_MODULATION, ""},
        {"Flanger", PS_FX_MODULATION, "i"},
        {"Phaser", PS_FX_MODULATION, "i"},
        {"Tremolo/pan", PS_FX_MODULATION, "i"},
        {"Slicer", PS_FX_MODULATION, ""},
        {"Ring modulator", PS_FX_MODULATION, ""},
        {"Sync delay", PS_FX_DELAY, "i"},
        {"Tape echo", PS_FX_DELAY, ""},
        {"Time-control delay", PS_FX_DELAY, ""},
        {"Pattern delay", PS_FX_DELAY, ""},
        {"Reverse delay", PS_FX_DELAY, ""},
        {"Cloud delay", PS_FX_DELAY, "h"},
        {"Room", PS_FX_REVERB, "i"},
        {"Plate", PS_FX_REVERB, ""},
        {"Shimmer", PS_FX_REVERB, "h"},
        {"Resonator", PS_FX_PITCH, ""},
        {"Chord resonator", PS_FX_PITCH, ""},
        {"Chromatic pitch shifter", PS_FX_PITCH, "hi"},
        {"Loop roll", PS_FX_PERFORMANCE, ""},
        {"Scatter", PS_FX_PERFORMANCE, ""},
        {"Tape stop", PS_FX_PERFORMANCE, ""},
        {"Downer", PS_FX_PERFORMANCE, ""},
        {"Back spin", PS_FX_PERFORMANCE, ""},
        {"Gate stutter", PS_FX_PERFORMANCE, ""},
    };
    CHECK_EQ_I64(ps_fx_count(false), PS_FX_BUS_MAX);
    for (int i = 0; i < PS_FX_BUS_MAX; i++) {
        const ps_fx_desc *d = find(want[i].name);
        FAIL_FX(d->bus_ok && d->group == want[i].group, "not a bus effect of group %d",
                want[i].group);
        FAIL_FX(d->heavy == (strchr(want[i].flags, 'h') != NULL), "heavy %d", d->heavy);
        FAIL_FX(d->input_ok == (strchr(want[i].flags, 'i') != NULL), "input %d",
                d->input_ok);
    }
}

static void test_registry(void) {
    test_bus_effects();
    int bus = 0, input = 0, n = 0;
    for (const ps_fx_desc *d; (d = ps_fx_get(n)) != NULL; n++) {
        FAIL_FX(d->name && d->name[0], "no name");
        FAIL_FX(d->group <= PS_FX_INPUT, "group %d", d->group);
        FAIL_FX(d->heavy <= 1 && d->input_ok <= 1 && d->bus_ok <= 1, "flags");
        FAIL_FX(d->input_ok || d->bus_ok, "usable nowhere");
        FAIL_FX(d->state_bytes > 0 && d->init && d->set && d->process, "incomplete");
        for (int i = 0; i < n; i++) {
            FAIL_FX(strcmp(d->name, ps_fx_get(i)->name) != 0, "name used twice");
        }
        bus += d->bus_ok;
        input += d->input_ok;
    }
    CHECK(n > 0 && n <= PS_FX_MAX);
    CHECK_EQ_I64(ps_fx_count(false), bus);
    CHECK_EQ_I64(ps_fx_count(true), input);
    CHECK(bus <= PS_FX_BUS_MAX && input <= PS_FX_INPUT_MAX);
    CHECK(ps_fx_get(-1) == NULL);
    CHECK(ps_fx_get(n) == NULL);
}

/* Silent from the start gives silence; after a signal, exact silence again
 * after no longer than silent_after says, and it lasts. */
static void test_silence(const ps_fx_desc *d) {
    inst x = inst_open(d);
    int most = silent_after(d);
    x.ctx.bpm = most > 10 ? 300.0f : 120.0f;
    memset(in, 0, sizeof in);
    inst_run(&x, in, in, out_l, out_r, SEC, NULL);
    FAIL_FX(peak(out_l, SEC) == 0 && peak(out_r, SEC) == 0, "sound from silence %g",
            (double)peak(out_l, SEC));
    for (int high = 0; high < 2; high++) {
        inst_set(&x, high ? 1.0f : 0.5f, high ? 1.0f : 0.5f, high ? 1.0f : 0.5f);
        make_noise(in, SEC, 0.5f, 3);
        inst_run(&x, in, in, out_l, out_r, SEC, in);
        inst_set_quiet(&x, high ? 1.0f : 0.5f, high ? 1.0f : 0.5f, high ? 1.0f : 0.5f);
        int took = inst_fade(&x, in, out_l, out_r, 0, most + 1);
        FAIL_FX(took <= most + 1, "not silent after %d s", most);
        if (getenv("PS_FX_REPORT")) {
            printf("silent %-18s after %d s\n", d->name, took);
        }
        inst_run(&x, in, in, out_l, out_r, SEC, in);
        FAIL_FX(peak(out_l, SEC) == 0 && peak(out_r, SEC) == 0,
                "sound again after silence");
    }
    inst_close(&x);
}

/* Full-scale noise while all three knobs jump about, which keeps coefficients
 * moving all the time: bounded, and it dies away. */
static void test_moving(const ps_fx_desc *d) {
    inst x = inst_open(d);
    x.ctx.bpm = 240.0f;
    make_noise(in, SEC, 1.0f, 17);
    uint32_t seed = 99;
    float p = 0, v[3] = {0};
    for (int at = 0; at < SEC; at += 8 * PS_BLOCK) {
        for (int i = 0; i < 3; i++) {
            float r = rnd(&seed);
            v[i] = r > 0.3f ? 1.0f : r < -0.3f ? 0.0f : 0.5f + r;
        }
        inst_set(&x, v[0], v[1], v[2]);
        inst_run(&x, in + at, in + at, out_l + at, out_r + at, 8 * PS_BLOCK,
                 in + at);
    }
    p = fmaxf(peak(out_l, SEC), peak(out_r, SEC));
    FAIL_FX(p <= 8.0f, "peak %g with moving knobs", (double)p);
    inst_set_quiet(&x, v[0], v[1], v[2]);
    int most = silent_after(d) + 1;
    x.ctx.bpm = most > 11 ? 300.0f : 240.0f;
    FAIL_FX(inst_fade(&x, in, out_l, out_r, 0, most) <= most,
            "not silent after moving knobs");
    inst_close(&x);
}

static float max_step(const float *x, int from, int n) {
    float m = 0;
    for (int i = from; i < from + n; i++) {
        m = fmaxf(m, fabsf(x[i] - x[i - 1]));
    }
    return m;
}

/* A jump of one or all parameters adds no sample-to-sample step above -40 dBFS
 * to what the signal has anyway at the old and the new setting. */
static void test_jumps(const ps_fx_desc *d) {
    const int before = 3 * SEC / 2, settle = SEC / 4, after = 3 * SEC / 2;
    /* 93.75 Hz at -12 dBFS; the jumps come at a crest, away from it and at
     * a zero crossing. */
    make_sine(in, LEN, 93.75f, 0.25f);
    float worst = 0;
    char what[64] = "";
    static const float pairs[4][2] = {{0, 1}, {1, 0}, {0.5f, 1}, {0.5f, 0}};
    for (int param = 0; param < 4; param++) { /* 3: all together */
        for (int k = 0; k < 4; k++) {
            float from[3] = {0.5f, 0.5f, 0.5f}, to[3];
            for (int i = 0; i < 3; i++) {
                if (param == 3 || param == i) {
                    from[i] = pairs[k][0];
                }
                to[i] = (param == 3 || param == i) ? pairs[k][1] : from[i];
            }
            inst x = inst_open(d);
            x.ctx.bpm = 300.0f;
            inst_set(&x, from[0], from[1], from[2]);
            int at = before + 4 * PS_BLOCK * k;
            inst_run(&x, in, in, out_l, out_r, at, in);
            inst_set(&x, to[0], to[1], to[2]);
            inst_run(&x, in + at, in + at, out_l + at, out_r + at,
                     settle + after, in + at);
            for (int ch = 0; ch < 2; ch++) {
                const float *o = ch ? out_r : out_l;
                float steady = fmaxf(max_step(o, SEC / 2, at - SEC / 2),
                                     max_step(o, at + settle, after));
                float excess = max_step(o, at, settle) - steady;
                if (excess > worst) {
                    worst = excess;
                    snprintf(what, sizeof what, "param %d, %g to %g", param,
                             (double)pairs[k][0], (double)pairs[k][1]);
                }
            }
            inst_close(&x);
        }
    }
    FAIL_FX(worst < 0.01f, "step of %.4f (%.1f dBFS): %s", (double)worst,
            (double)db(worst), what);
}

/* At 0.5 0.5 0.5, pink noise comes out about as loud as it went in. */
static void test_level(const ps_fx_desc *d) {
    const float tolerance_db = 2.0f;
    inst x = inst_open(d);
    make_pink(in, 9 * SEC, 0.126f, 21); /* -18 dBFS RMS */
    inst_run(&x, in, in, out_l, out_r, 9 * SEC, NULL);
    float want = db(rms(in + SEC, 8 * SEC));
    float l = db(rms(out_l + SEC, 8 * SEC)) - want;
    float r = db(rms(out_r + SEC, 8 * SEC)) - want;
    FAIL_FX(fabsf(l) <= tolerance_db && fabsf(r) <= tolerance_db,
            "level changes by %.2f %.2f dB", (double)l, (double)r);
    if (getenv("PS_FX_REPORT")) {
        printf("level %-18s %+6.2f %+6.2f dB, state %u bytes, delay %u\n",
               d->name, (double)l, (double)r, (unsigned)d->state_bytes,
               (unsigned)d->delay_frames);
    }
    inst_close(&x);
}

/* init fills all the state it uses; odd values and contexts are harmless. */
static void test_state(const ps_fx_desc *d) {
    inst a = inst_open_filled(d, 0x00), b = inst_open_filled(d, 0xA5);
    make_noise(in, SEC, 0.3f, 9);
    inst_run(&a, in, in, out_l, out_r, SEC, in);
    inst_run(&b, in, in, ref_l, ref_r, SEC, in);
    FAIL_FX(!memcmp(out_l, ref_l, SEC * sizeof *out_l) &&
            !memcmp(out_r, ref_r, SEC * sizeof *out_r),
            "output depends on what was in the memory");
    inst_close(&a);
    inst_close(&b);

    a = inst_open(d);
    b = inst_open(d);
    d->set(a.state, -1, 1.0f);
    d->set(a.state, 3, 1.0f);
    inst_set(&a, NAN, -5.0f, 7.0f);
    inst_set(&b, 0, 0, 1);
    a.ctx.bpm = NAN;
    b.ctx.bpm = 120.0f;
    inst_run(&a, in, in, out_l, out_r, SEC, in);
    inst_run(&b, in, in, ref_l, ref_r, SEC, in);
    FAIL_FX(!memcmp(out_l, ref_l, SEC * sizeof *out_l), "odd values not limited");
    a.ctx.bpm = -INFINITY;
    inst_run(&a, in, in, out_l, out_r, SEC, in);
    a.ctx.bpm = INFINITY;
    inst_run(&a, in, in, out_l, out_r, SEC, in);
    FAIL_FX(peak(out_l, SEC) <= 8.0f, "odd tempo");
    inst_close(&a);
    inst_close(&b);
}

/* The effects whose number leaves `part` over from PARTS; with an argument,
 * only that effect. */
static int run_common(int part, int argc, char **argv) {
    enum { PARTS = 4 };
    if (part == 0) {
        test_registry();
    }
    for (int id = 0; ps_fx_get(id); id++) {
        if (argc > 1 ? atoi(argv[1]) != id : id % PARTS != part) {
            continue;
        }
        const ps_fx_desc *d = ps_fx_get(id);
        test_state(d);
        test_silence(d);
        test_moving(d);
        test_jumps(d);
        test_level(d);
    }
    return TEST_RESULT();
}

#endif
