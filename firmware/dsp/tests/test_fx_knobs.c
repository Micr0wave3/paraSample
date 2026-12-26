/* Every knob of every registered effect does something: on drums-like and
 * tonal material, with the other two at 0.5 (0.75 for the pitch shifter's
 * first: at 0.5 it does nothing, whatever the others say), the output at 0, 0.5 and 1
 * differs measurably: by more than -60 dB, where a dead knob gives no
 * difference at all (16 against 10 bits of word length is -52 dB). The laws themselves are checked effect by effect. */
#include "fx_harness.h"

#define SEC PS_FS
#define LEN (4 * SEC) /* multiple of PS_BLOCK */

static float in_l[LEN], in_r[LEN], key[LEN];
static float out_l[3][LEN], out_r[3][LEN];

/* Noise hits and kicks on the beat, two tones under them, a quieter end to
 * every second so that releases show, and a kick as the sidechain. */
static void make_material(void) {
    uint32_t seed = 31;
    for (int i = 0; i < LEN; i++) {
        float t = (float)(i % (SEC / 2)) / SEC;
        float level = (i % SEC) < 3 * SEC / 4 ? 1.0f : 0.1f;
        float kick = sinf(6.2831853f * (50.0f * t + 3.0f * (1.0f - expf(-30.0f * t)))) *
                     expf(-t * 12.0f);
        float hit = rnd(&seed) * expf(-t * 25.0f);
        float low = sinf(6.2831853f * (float)((110.0 * i) / SEC));
        float high = sinf(6.2831853f * (float)fmod(1760.0 * i / SEC, 1.0));
        in_l[i] = level * (0.4f * kick + 0.2f * hit + 0.1f * low + 0.08f * high);
        in_r[i] = level * (0.4f * kick - 0.2f * hit + 0.1f * low - 0.08f * high);
        key[i] = 0.2f * kick;
    }
}

/* RMS of a - b against the RMS of a, in dB. */
static float difference_db(int a, int b) {
    double diff = 0, ref = 0;
    for (int i = 0; i < LEN; i++) {
        double l = (double)(out_l[a][i] - out_l[b][i]);
        double r = (double)(out_r[a][i] - out_r[b][i]);
        diff += l * l + r * r;
        ref += (double)out_l[a][i] * (double)out_l[a][i] +
               (double)out_r[a][i] * (double)out_r[a][i];
    }
    return (float)(10 * log10((diff + 1e-30) / (ref + 1e-30)));
}

int main(void) {
    make_material();
    for (int id = 0; ps_fx_get(id); id++) {
        const ps_fx_desc *d = ps_fx_get(id);
        for (int knob = 0; knob < PS_FX_PARAMS; knob++) {
            for (int v = 0; v < 3; v++) {
                inst x = inst_open(d);
                x.ctx.running = true;
                if (!strcmp(d->name, "Chromatic pitch shifter")) {
                    d->set(x.state, 0, 0.75f);
                }
                d->set(x.state, knob, 0.5f * (float)v);
                inst_run(&x, in_l, in_r, out_l[v], out_r[v], LEN, key);
                inst_close(&x);
            }
            float low = difference_db(1, 0), high = difference_db(1, 2);
            if (getenv("PS_FX_REPORT")) {
                printf("knob %-18s K%d %6.1f %6.1f dB\n", d->name, knob + 1,
                       (double)low, (double)high);
            }
            FAIL_FX(low > -60 && high > -60,
                    "K%d changes the output by only %.1f and %.1f dB", knob + 1,
                    (double)low, (double)high);
        }
    }
    return TEST_RESULT();
}
