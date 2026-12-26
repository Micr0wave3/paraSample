/* The tape echo with its feedback above 0.9, where it runs by itself. */
#include "fx_harness.h"

#define SEC PS_FS
#define LEN (15 * SEC) /* multiple of PS_BLOCK */

static float in[LEN], out_l[LEN], out_r[LEN];

/* From a click, noise at any level or a tone it comes to the same level and
 * stays there, below -6 dBFS; turning down to 0.9 ends it. */
static void test_runs_by_itself(void) {
    const ps_fx_desc *d = find("Tape echo");
    for (int c = 0; c < 24; c++) {
        const int kind = c % 4, t = c / 4 % 3;
        const float knob = c < 12 ? 0.96f : 1;
        memset(in, 0, sizeof in);
        if (kind == 0) {
            in[0] = 0.5f;
        } else if (kind == 3) {
            make_sine(in, SEC, 700, 0.03f);
        } else {
            make_noise(in, SEC, kind == 1 ? 1.0f : 15.9f, 3);
        }
        inst x = inst_open(d);
        x.ctx.bpm = t == 2 ? 300 : 120;
        inst_set(&x, t == 1 ? 0.5f : 0.15f, knob, 1);
        float p[5], r[5];
        for (int m = 0; m < 5; m++) {
            inst_run(&x, in, in, out_l, out_r, 15 * SEC, NULL);
            p[m] = peak(out_l + 5 * SEC, 10 * SEC);
            r[m] = rms(out_l + 5 * SEC, 10 * SEC);
            memset(in, 0, SEC * sizeof *in);
        }
        if (getenv("PS_FX_REPORT")) {
            printf("tape echo by itself, K2 %.2f, time %d, input %d: peak %.1f dBFS "
                   "after 5 s, %.1f after a minute, rms %.1f\n", (double)knob, t, kind,
                   (double)db(p[0]), (double)db(p[4]), (double)db(r[4]));
        }
        FAIL_FX(p[4] > 0.05f && fmaxf(p[4], fmaxf(p[1], fmaxf(p[2], p[3]))) < 0.5f,
                "K2 %.2f, time %d, input %d: %.3f after 20 s, %.3f after a minute",
                (double)knob, t, kind, (double)p[1], (double)p[4]);
        /* what is loud settles at once; a click can take a minute */
        FAIL_FX(kind == 0 || t == 1 || r[4] < 1.05f * r[2],
                "K2 %.2f, time %d, input %d: grows from %.3f to %.3f", (double)knob, t,
                kind, (double)r[2], (double)r[4]);
        if (t == 2 && kind == 1) {
            inst_set(&x, 0.15f, 0.9f, 1);
            FAIL_FX(inst_fade(&x, in, out_l, out_r, 0, 60) <= 60, "goes on at 0.9");
        }
        inst_close(&x);
    }
}

int main(void) {
    test_runs_by_itself();
    return TEST_RESULT();
}
