/* Counts the work of every effect. This file is compiled as C++ (see
 * CMakeLists.txt): the effect sources are included with float replaced by a
 * type that counts every add, multiply, divide, compare, conversion (both
 * ways) and maths library call. The count is per stereo frame, the worst over
 * noise at 0, -20 and -40 dBFS and a 110 Hz tone at -1 and -26 dBFS, each with
 * all knobs at 0, at 0.5, at 1 and moving: quiet and tonal input take other
 * branches than loud noise. It is not a cycle count: loads, integer address
 * work and loop overhead are not in it. */
#include <math.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "test.h"

static long ops;

struct F {
    float v;
    F() = default;
    constexpr F(float x) : v(x) {}
    constexpr F(double x) : v((float)x) {}
    /* Integer to float, also of a constant in a cast, which a compiler would
     * fold: the count is on the high side. */
    constexpr F(int x) : v((float)x) {
        if (!__builtin_is_constant_evaluated()) {
            ops++;
        }
    }
    F(unsigned x) : v((float)x) { ops++; }
    F(long x) : v((float)x) { ops++; }
    explicit operator int() const { ops++; return (int)v; }
    explicit operator unsigned() const { ops++; return (unsigned)(long long)v; }
    explicit operator bool() const { return v != 0; }
    F &operator+=(F b) { v += b.v; ops++; return *this; }
    F &operator-=(F b) { v -= b.v; ops++; return *this; }
    F &operator*=(F b) { v *= b.v; ops++; return *this; }
    F &operator/=(F b) { v /= b.v; ops++; return *this; }
    F operator-() const { return F(-v); }
};
#define ARITH(o)                              \
    static inline F operator o(F a, F b) {    \
        ops++;                                \
        return F(a.v o b.v);                  \
    }
ARITH(+) ARITH(-) ARITH(*) ARITH(/)
#define COMPARE(o)                            \
    static inline bool operator o(F a, F b) { \
        ops++;                                \
        return a.v o b.v;                     \
    }
COMPARE(<) COMPARE(>) COMPARE(<=) COMPARE(>=) COMPARE(==) COMPARE(!=)

#define COUNTED(expr) (ops++, F(expr))
#define fabsf(x) COUNTED(::fabsf(F(x).v))
#define fmaxf(a, b) COUNTED(::fmaxf(F(a).v, F(b).v))
#define tanf(x) COUNTED(::tanf(F(x).v))
#define sinf(x) COUNTED(::sinf(F(x).v))
#define sqrtf(x) COUNTED(::sqrtf(F(x).v))
#define lrintf(x) (ops++, ::lrintf(F(x).v))
#define rintf(x) COUNTED(::rintf(F(x).v))
#define float F
#define _Static_assert static_assert

namespace counted {
#include "../src/fx/drive.c"
#include "../src/fx/dynamics.c"
#include "../src/fx/filter.c"
#include "../src/fx/modulation.c"
#include "../src/fx/registry.c"
}
#undef float

/* Five effects share two threads of about 1562 issue slots a frame each, and
 * three may land on one thread: about 520 slots for each. */
#define DEFAULT_LIMIT 520

/* For the effects that shape at twice the rate, the dearest ones. */
#define SHAPED_LIMIT 400

static const struct {
    const char *name;
    int limit;
} limits[] = {
    {"Filter + drive", SHAPED_LIMIT},
    {"Morphing filter", 120},
    {"Isolator", 350},
    {"3-band EQ", 260},
    {"Wah", 120},
    {"Overdrive", SHAPED_LIMIT},
    {"Distortion", SHAPED_LIMIT},
    {"Saturator", SHAPED_LIMIT},
    {"Bit crusher", 120},
    {"Lo-fi", 160},
    {"Vinyl A", 200},
    {"Vinyl B", SHAPED_LIMIT},
    {"Cassette", SHAPED_LIMIT},
    {"Compressor", 120},
    {"Sidechain ducker", 80},
    {"Transient shaper", 200},
    {"Chorus", 200},
    {"Vintage chorus", 230},
    {"Flanger", 230},
    {"Phaser", 200},
    {"Tremolo/pan", 120},
    {"Slicer", 80},
    {"Ring modulator", 80},
};

static int limit_of(const char *name) {
    for (size_t i = 0; i < sizeof limits / sizeof limits[0]; i++) {
        if (!strcmp(limits[i].name, name)) {
            return limits[i].limit;
        }
    }
    return DEFAULT_LIMIT;
}

static uint32_t seed = 5;

static uint32_t next(void) {
    seed = seed * 1664525u + 1013904223u;
    return seed;
}

/* Peak of the noise or tone, 1 being full scale; a negative level is a
 * 110 Hz sine. */
static const double levels[] = {1, 0.1, 0.01, -0.891, -0.0501};
#define LEVELS (sizeof levels / sizeof levels[0])

static void block(counted::ps_block *b, counted::ps_block *key, double level,
                  int at) {
    for (int i = 0; i < 32; i++) {
        double v = level < 0 ? -level * sin(6.283185307179586 * 110 *
                                            (at + i) / 48000.0)
                             : level * (int32_t)next() / 2147483648.0;
        b->l[i] = key->l[i] = (int32_t)(v * 134217728.0);
        b->r[i] = key->r[i] = (int32_t)(v * 0.8 * 134217728.0);
    }
}

static double measure(const counted::ps_fx_desc *d, int scenario,
                      double level) {
    void *state = calloc(1, d->state_bytes);
    counted::ps_q27 *delay =
        (counted::ps_q27 *)calloc((size_t)d->delay_frames * 2 + 4, 4);
    d->init(state, delay);
    counted::ps_block b, key;
    counted::ps_fx_ctx ctx;
    memset(&ctx, 0, sizeof ctx);
    ctx.bpm = F(120.0f);
    ctx.sidechain = &key;
    ctx.running = true;
    long total = 0;
    const int warm = 20, blocks = 1500;
    for (int q = -warm; q < blocks; q++) {
        if (q == -warm || (scenario == 3 && (q & 3) == 0)) {
            for (int p = 0; p < 3; p++) {
                float v = scenario < 3 ? 0.5f * (float)scenario
                                       : (float)(next() >> 16) / 65535.0f;
                d->set(state, p, F(v));
            }
        }
        double beats = (q + warm) * 32.0 * 2.0 / 48000.0;
        ctx.beat = (uint32_t)beats;
        ctx.beat_frac = F((float)(beats - (uint32_t)beats));
        block(&b, &key, level, (q + warm) * 32);
        ops = 0;
        d->process(state, &b, &ctx);
        if (q >= 0) {
            total += ops;
        }
    }
    free(state);
    free(delay);
    return (double)total / (blocks * 32.0);
}

int main(void) {
    for (int id = 0; counted::ps_fx_get(id); id++) {
        const counted::ps_fx_desc *d = counted::ps_fx_get(id);
        double worst = 0;
        for (int s = 0; s < 4; s++) {
            for (size_t l = 0; l < LEVELS; l++) {
                double n = measure(d, s, levels[l]);
                worst = n > worst ? n : worst;
            }
        }
        int limit = limit_of(d->name);
        printf("ops %-18s %6.1f of %d\n", d->name, worst, limit);
        if (!(worst <= limit)) {
            fprintf(stderr, "%s: %.1f operations a frame, limit %d\n", d->name,
                    worst, limit);
            ps_test_failures++;
        }
    }
    return TEST_RESULT();
}
