/* Counts the work of every effect. This file is compiled as C++ (see
 * CMakeLists.txt): the effect sources are included with float replaced by a
 * type that counts every add, multiply, divide, compare, conversion (both
 * ways) and maths library call. The count is per stereo frame, the worst over
 * noise at 0, -20 and -40 dBFS and a 110 Hz tone at -1 and -26 dBFS, each with
 * all knobs at 0, at 0.5, at 1 and moving: quiet and tonal input take other
 * branches than loud noise. It is not a cycle count: loads, integer address
 * work and loop overhead are not in it. Where an effect works on samples or
 * positions in integers it says how much, through FX_OPS.
 *
 * It also counts what the effects with a long line move to and from the
 * external memory (FX_EXTERNAL): runs of consecutive words, and words. */
#include <math.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "test.h"

static long ops, runs, words;

#define FX_OPS(n) (ops += (n))
#define FX_EXTERNAL(n) (runs++, words += (n))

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
#define fminf(a, b) COUNTED(::fminf(F(a).v, F(b).v))
#define tanf(x) COUNTED(::tanf(F(x).v))
#define sinf(x) COUNTED(::sinf(F(x).v))
#define expf(x) COUNTED(::expf(F(x).v))
#define sqrtf(x) COUNTED(::sqrtf(F(x).v))
#define lrintf(x) (ops++, ::lrintf(F(x).v))
#define rintf(x) COUNTED(::rintf(F(x).v))
#define float F
#define _Static_assert static_assert

namespace counted {
#include "../src/fx/delay.c"
#include "../src/fx/drive.c"
#include "../src/fx/dynamics.c"
#include "../src/fx/filter.c"
#include "../src/fx/modulation.c"
#include "../src/fx/performance.c"
#include "../src/fx/pitch.c"
#include "../src/fx/reverb.c"
#include "../src/fx/registry.c"
}
#undef float

/* Five effects share two threads of about 1562 issue slots a frame each, and
 * three may land on one thread: about 520 slots for each. */
#define DEFAULT_LIMIT 520

/* For the effects that shape at twice the rate, the dearest ones. */
#define SHAPED_LIMIT 400

/* For the heavy ones, of which two can run. */
#define HEAVY_LIMIT 800

/* Words an effect may move to and from the external memory in a block, on
 * average: 3.8 MB/s, and 6.1 for a heavy one. The worst five are then
 * 23.8 MB/s, beside the 14 of the voices (design, section 7). */
#define WORDS_LIMIT 640
#define HEAVY_WORDS_LIMIT 1024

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
    {"Sync delay", 120},
    {"Tape echo", 180},
    {"Time-control delay", 140},
    {"Pattern delay", 250},
    {"Reverse delay", 140},
    {"Cloud delay", 400},
    {"Room", 350},
    {"Plate", 350},
    {"Shimmer", 450},
    {"Resonator", 180},
    {"Chord resonator", 300},
    {"Chromatic pitch shifter", 300},
    {"Loop roll", 100},
    {"Scatter", 120},
    {"Tape stop", 150},
    {"Downer", 160},
    {"Back spin", 200},
    {"Gate stutter", 100},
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

/* How the song goes: steady at 120 or 20 bpm; the tempo going up and down by
 * 10 % a second, or by 1 %, as a MIDI clock lets it; a new tempo from 20 to 300
 * bpm every 15 ms; a jump to another place every 15 ms. */
enum { STEADY, SLOW, SWINGING, DRIFTING, STEPPING, JUMPING, SONGS };
static const char *const song_names[SONGS] = {"steady", "at 20 bpm", "swinging",
                                              "drifting", "stepping", "jumping"};

typedef struct {
    double ops, runs, words; /* mean: ops a frame, the others a block */
    double most_ops, most_words; /* worst block */
} load;

static load measure(const counted::ps_fx_desc *d, int scenario,
                    double level, int song) {
    void *state = calloc(1, d->state_bytes);
    counted::ps_q27 *delay =
        (counted::ps_q27 *)calloc((size_t)d->delay_frames * 2 + 4, 4);
    d->init(state, delay);
    counted::ps_block b, key;
    counted::ps_fx_ctx ctx;
    memset(&ctx, 0, sizeof ctx);
    ctx.sidechain = &key;
    ctx.running = true;
    double bpm = song == SLOW ? 20 : 120, beats = 0;
    long total = 0, all_runs = 0, all_words = 0;
    load n = {0, 0, 0, 0, 0};
    const int warm = 20, blocks = 1500;
    for (int q = -warm; q < blocks; q++) {
        if (q == -warm || (scenario == 3 && (q & 3) == 0)) {
            for (int p = 0; p < 3; p++) {
                float v = scenario < 3 ? 0.5f * (float)scenario
                                       : (float)(next() >> 16) / 65535.0f;
                d->set(state, p, F(v));
            }
        }
        if (song == SWINGING || song == DRIFTING) {
            double a = song == SWINGING ? 0.1 : 0.01, t = (q + warm) / 1500.0;
            bpm = 120 * exp(a * 0.25 * sin(4 * t));
        } else if (song == STEPPING && q % 23 == 0) {
            bpm = 20 + (next() >> 16) * 280 / 65535.0;
        } else if (song == JUMPING && q % 23 == 0) {
            beats = (next() >> 16) / 4096.0;
        }
        ctx.bpm = F((float)bpm);
        ctx.beat = (uint32_t)beats;
        ctx.beat_frac = F((float)(beats - (uint32_t)beats));
        beats += bpm / 60 * 32 / 48000;
        block(&b, &key, level, (q + warm) * 32);
        ops = runs = words = 0;
        d->process(state, &b, &ctx);
        if (q >= 0) {
            total += ops;
            all_runs += runs;
            all_words += words;
            n.most_ops = fmax(n.most_ops, ops / 32.0);
            n.most_words = fmax(n.most_words, words);
        }
    }
    free(state);
    free(delay);
    n.ops = (double)total / (blocks * 32.0);
    n.runs = (double)all_runs / blocks;
    n.words = (double)all_words / blocks;
    return n;
}

static void add(load *worst, load n) {
    worst->ops = fmax(worst->ops, n.ops);
    worst->runs = fmax(worst->runs, n.runs);
    worst->words = fmax(worst->words, n.words);
    worst->most_ops = fmax(worst->most_ops, n.most_ops);
    worst->most_words = fmax(worst->most_words, n.most_words);
}

static void check(const counted::ps_fx_desc *d, const char *song, load worst) {
    int limit = limit_of(d->name);
    printf("ops %-20s %6.1f of %d, worst block %6.1f", d->name, worst.ops,
           limit, worst.most_ops);
    if (worst.words > 0) {
        printf("; external a block: %4.1f runs, %6.1f words, at most %4.0f",
               worst.runs, worst.words, worst.most_words);
    }
    printf("%s%s\n", *song ? "; song " : "", song);
    if (!(worst.ops <= limit) || limit > (d->heavy ? HEAVY_LIMIT : DEFAULT_LIMIT)) {
        fprintf(stderr, "%s, %s: %.1f operations a frame, limit %d\n", d->name,
                song, worst.ops, limit);
        ps_test_failures++;
    }
    int words_limit = d->heavy ? HEAVY_WORDS_LIMIT : WORDS_LIMIT;
    if (!(worst.words <= words_limit)) {
        fprintf(stderr, "%s, %s: moves %.0f words a block, limit %d\n",
                d->name, song, worst.words, words_limit);
        ps_test_failures++;
    }
}

int main(void) {
    for (int id = 0; counted::ps_fx_get(id); id++) {
        const counted::ps_fx_desc *d = counted::ps_fx_get(id);
        load worst = {0, 0, 0, 0, 0};
        for (int s = 0; s < 4; s++) {
            for (size_t l = 0; l < LEVELS; l++) {
                add(&worst, measure(d, s, levels[l], STEADY));
            }
        }
        check(d, "", worst);
        /* Those that follow the song, also when it is not steady. */
        if (d->group != counted::PS_FX_DELAY &&
            d->group != counted::PS_FX_PERFORMANCE) {
            continue;
        }
        for (int song = SLOW; song < SONGS; song++) {
            worst = load{0, 0, 0, 0, 0};
            for (int s = 0; s < 4; s++) {
                add(&worst, measure(d, s, 0.1, song));
            }
            check(d, song_names[song], worst);
        }
    }
    return TEST_RESULT();
}
