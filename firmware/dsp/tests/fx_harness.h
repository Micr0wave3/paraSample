#ifndef PS_FX_HARNESS_H
#define PS_FX_HARNESS_H

#include <math.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#include "ps_fx.h"
#include "test.h"

#define GUARD 64
#define GUARD_BYTE 0x5A

/* One effect with its memory, each region followed by guard bytes. */
typedef struct {
    const ps_fx_desc *d;
    unsigned char *state, *delay;
    size_t delay_bytes;
    ps_fx_ctx ctx;
    double pos; /* song position in beats, moved on while ctx.running */
} inst;

static inline inst inst_open_filled(const ps_fx_desc *d, int fill) {
    inst x = {d, NULL, NULL, (size_t)d->delay_frames * 2 * sizeof(ps_q27),
              {.bpm = 120.0f}, 0};
    x.state = malloc(d->state_bytes + GUARD);
    x.delay = malloc(x.delay_bytes + GUARD);
    if (!x.state || !x.delay) {
        abort();
    }
    memset(x.state, fill, d->state_bytes);
    memset(x.delay, fill, x.delay_bytes);
    memset(x.state + d->state_bytes, GUARD_BYTE, GUARD);
    memset(x.delay + x.delay_bytes, GUARD_BYTE, GUARD);
    d->init(x.state, d->delay_frames ? (ps_q27 *)(void *)x.delay : NULL);
    return x;
}

static inline inst inst_open(const ps_fx_desc *d) {
    return inst_open_filled(d, 0);
}

static inline void inst_set(inst *x, float a, float b, float c) {
    x->d->set(x->state, 0, a);
    x->d->set(x->state, 1, b);
    x->d->set(x->state, 2, c);
}

/* As inst_set, but where the effect may sound on its own, which is only the
 * tape echo with its feedback above 0.9, just short of that. */
static inline void inst_set_quiet(inst *x, float a, float b, float c) {
    inst_set(x, a, !strcmp(x->d->name, "Tape echo") ? fminf(b, 0.9f) : b, c);
}

static inline void inst_close(inst *x) {
    for (int i = 0; i < GUARD; i++) {
        CHECK(x->state[x->d->state_bytes + (size_t)i] == GUARD_BYTE);
        CHECK(x->delay[x->delay_bytes + (size_t)i] == GUARD_BYTE);
    }
    free(x->state);
    free(x->delay);
}

/* Signals are float with 1.0 as full scale. n is a multiple of PS_BLOCK.
 * key, if not NULL, is the sidechain for both sides. */
static inline void inst_run(inst *x, const float *in_l, const float *in_r,
                            float *out_l, float *out_r, int n,
                            const float *key) {
    ps_block b, k;
    for (int at = 0; at < n; at += PS_BLOCK) {
        for (int i = 0; i < PS_BLOCK; i++) {
            b.l[i] = (ps_q27)lrintf(in_l[at + i] * (float)PS_Q27_ONE);
            b.r[i] = (ps_q27)lrintf(in_r[at + i] * (float)PS_Q27_ONE);
            if (key) {
                k.l[i] = k.r[i] =
                    (ps_q27)lrintf(key[at + i] * (float)PS_Q27_ONE);
            }
        }
        x->ctx.sidechain = key ? &k : NULL;
        if (x->ctx.running) {
            x->ctx.beat = (uint32_t)x->pos;
            x->ctx.beat_frac = (float)(x->pos - (double)x->ctx.beat);
            x->pos += (double)x->ctx.bpm * PS_BLOCK / (60.0 * PS_FS);
        }
        x->d->process(x->state, &b, &x->ctx);
        for (int i = 0; i < PS_BLOCK; i++) {
            out_l[at + i] = (float)b.l[i] / (float)PS_Q27_ONE;
            out_r[at + i] = (float)b.r[i] / (float)PS_Q27_ONE;
        }
    }
}

/* Seconds within which an effect falls exactly silent, whatever its knobs (see
 * inst_set_quiet), at
 * 300 bpm: 10, but for those that ring on by design. The delays give back 0.9
 * of what goes round, 190 times until nothing is left of 24 bits, each time
 * later by up to two beats (four on the right of the time-control delay). The
 * reverbs take three times their longest decay, the shimmer more. */
static inline int silent_after(const ps_fx_desc *d) {
    static const struct {
        const char *name;
        int seconds;
    } slow[] = {
        {"Sync delay", 80},          {"Tape echo", 80},
        {"Time-control delay", 160}, {"Pattern delay", 80},
        {"Reverse delay", 80},       {"Cloud delay", 40},
        {"Room", 12},                {"Plate", 25},
        {"Shimmer", 60},             {"Resonator", 40},
        {"Chord resonator", 40},
    };
    for (size_t i = 0; i < sizeof slow / sizeof slow[0]; i++) {
        if (!strcmp(slow[i].name, d->name)) {
            return slow[i].seconds;
        }
    }
    return 10;
}

static inline float rnd(uint32_t *s) {
    *s = *s * 1664525u + 1013904223u;
    return (float)(int32_t)*s / 2147483648.0f;
}

static inline void make_noise(float *x, int n, float amp, uint32_t seed) {
    for (int i = 0; i < n; i++) {
        x[i] = amp * rnd(&seed);
    }
}

static inline void make_sine(float *x, int n, float hz, float amp) {
    for (int i = 0; i < n; i++) {
        x[i] = amp * (float)sin(6.283185307179586 * (double)hz * i / PS_FS);
    }
}

static inline float rms(const float *x, int n) {
    double sum = 0;
    for (int i = 0; i < n; i++) {
        sum += (double)x[i] * (double)x[i];
    }
    return (float)sqrt(sum / n);
}

static inline float peak(const float *x, int n) {
    float p = 0;
    for (int i = 0; i < n; i++) {
        if (!(fabsf(x[i]) <= p)) {
            p = fabsf(x[i]);
        }
    }
    return p;
}

static inline float db(float x) {
    return 20.0f * log10f(x + 1e-12f);
}

/* Pink noise (Paul Kellet's filter) scaled to the given RMS. */
static inline void make_pink(float *x, int n, float level, uint32_t seed) {
    float b0 = 0, b1 = 0, b2 = 0, b3 = 0, b4 = 0, b5 = 0, b6 = 0;
    for (int i = 0; i < n; i++) {
        float w = rnd(&seed);
        b0 = 0.99886f * b0 + w * 0.0555179f;
        b1 = 0.99332f * b1 + w * 0.0750759f;
        b2 = 0.96900f * b2 + w * 0.1538520f;
        b3 = 0.86650f * b3 + w * 0.3104856f;
        b4 = 0.55000f * b4 + w * 0.5329522f;
        b5 = -0.7616f * b5 - w * 0.0168980f;
        x[i] = b0 + b1 + b2 + b3 + b4 + b5 + b6 + w * 0.5362f;
        b6 = w * 0.115926f;
    }
    float g = level / rms(x, n);
    for (int i = 0; i < n; i++) {
        x[i] *= g;
    }
}

/* Amplitude of the component at hz (exact when n holds whole cycles). */
static inline float tone(const float *x, int n, float hz) {
    double re = 0, im = 0, w = 6.283185307179586 * (double)hz / PS_FS;
    for (int i = 0; i < n; i++) {
        re += (double)x[i] * cos(w * i);
        im += (double)x[i] * sin(w * i);
    }
    return (float)(2.0 * sqrt(re * re + im * im) / n);
}

/* Feeds silence, a second at a time, until a whole second of the output stays
 * at or under `limit`. Returns the seconds it took, or most + 1. zero, l and r
 * have room for a second, and zero is cleared. */
static inline int inst_fade(inst *x, float *zero, float *l, float *r,
                            float limit, int most) {
    memset(zero, 0, PS_FS * sizeof *zero);
    for (int s = 1; s <= most; s++) {
        inst_run(x, zero, zero, l, r, PS_FS, zero);
        if (peak(l, PS_FS) <= limit && peak(r, PS_FS) <= limit) {
            return s;
        }
    }
    return most + 1;
}

/* Fourier transform in place, n a power of two. */
static inline void fft(double *re, double *im, int n) {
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

/* The effect of this name; the program ends if there is none. */
static inline const ps_fx_desc *find(const char *name) {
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

/* A failed check in a test of every effect, naming the effect d. */
#define FAIL_FX(cond, ...)                          \
    do {                                            \
        if (!(cond)) {                              \
            fprintf(stderr, "%s:%d: %s: ", __FILE__, __LINE__, d->name); \
            fprintf(stderr, __VA_ARGS__);           \
            fputc('\n', stderr);                    \
            ps_test_failures++;                     \
        }                                           \
    } while (0)

#endif
