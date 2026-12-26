#ifndef PS_FX_ABUSE_H
#define PS_FX_ABUSE_H

/* Every registered effect at its extreme settings, with full-scale noise and
 * with noise at the limit of the headroom: the output stays bounded, dies
 * away, and the effect then works as before. The work is shared between the
 * programs test_fx_abuse0.c to 7, by effect number, so that they run side by
 * side and none takes long. */
#include "fx_harness.h"

#define SEC PS_FS
#define LEN (2 * SEC)

static float in[LEN], out_l[LEN], out_r[LEN], ref_l[LEN], ref_r[LEN];

/* Noise at the given level at one setting: bounded, dies away, and the effect
 * then treats a signal as a new one would. */
static void check_abuse(const ps_fx_desc *d, const float v[3], float level) {
    inst x = inst_open(d), fresh = inst_open(d);
    inst_set(&x, v[0], v[1], v[2]);
    inst_set(&fresh, v[0], v[1], v[2]);
    x.ctx.bpm = fresh.ctx.bpm = silent_after(d) > 10 ? 300.0f : 240.0f;
    make_noise(in, SEC / 2, level, 11);
    inst_run(&x, in, in, out_l, out_r, SEC / 2, in);
    float p = fmaxf(peak(out_l, SEC / 2), peak(out_r, SEC / 2));
    FAIL_FX(p <= (level > 1.0f ? 16.0f : 8.0f), "peak %g at %g %g %g, input %g",
            (double)p, (double)v[0], (double)v[1], (double)v[2], (double)level);
    /* From 12 dB over full scale to 60 under it takes less than half as long
     * as to exact silence. */
    int most = silent_after(d) > 10 ? silent_after(d) / 2 : 6;
    inst_set_quiet(&x, v[0], v[1], v[2]);
    int took = inst_fade(&x, in, out_l, out_r, 1e-3f, most);
    FAIL_FX(took <= most, "tail %g after %d s at %g %g %g",
            (double)peak(out_l, SEC), most, (double)v[0], (double)v[1],
            (double)v[2]);
    /* Slow releases go on when nothing sounds any more: 6 s at least. */
    for (; took < 6; took++) {
        inst_run(&x, in, in, out_l, out_r, SEC, in);
    }
    inst_set(&x, v[0], v[1], v[2]);
    /* Run the fresh one for as long, so that both oscillators stand at the
     * same phase. */
    inst_run(&fresh, in, in, ref_l, ref_r, SEC / 2, NULL);
    for (int i = 0; i < took; i++) {
        inst_run(&fresh, in, in, ref_l, ref_r, SEC, NULL);
    }
    make_pink(in, 2 * SEC, 0.126f, 5);
    inst_run(&x, in, in, out_l, out_r, 2 * SEC, NULL);
    inst_run(&fresh, in, in, ref_l, ref_r, 2 * SEC, NULL);
    float got = db(rms(out_l + SEC / 2, 3 * SEC / 2));
    float want = db(rms(ref_l + SEC / 2, 3 * SEC / 2));
    FAIL_FX(want < -100 || fabsf(got - want) < 6, "after abuse %g dB, fresh %g dB "
            "at %g %g %g", (double)got, (double)want, (double)v[0], (double)v[1],
            (double)v[2]);
    inst_close(&x);
    inst_close(&fresh);
}

static void test_bounded(const ps_fx_desc *d) {
    for (int c = 0; c < 8; c++) {
        float v[3] = {(float)(c & 1), (float)((c >> 1) & 1), (float)((c >> 2) & 1)};
        check_abuse(d, v, 1.0f);
    }
    const float mid[3] = {0.5f, 0.5f, 0.5f}, top[3] = {1, 1, 1};
    check_abuse(d, mid, 1.0f);
    check_abuse(d, mid, 15.9f);
    check_abuse(d, top, 15.9f);
}

/* The effects whose number leaves `part` over from PARTS; with an argument,
 * only that effect. */
static int run_abuse(int part, int argc, char **argv) {
    enum { PARTS = 8 };
    for (int id = 0; ps_fx_get(id); id++) {
        if (argc > 1 ? atoi(argv[1]) != id : id % PARTS != part) {
            continue;
        }
        test_bounded(ps_fx_get(id));
    }
    return TEST_RESULT();
}

#endif
