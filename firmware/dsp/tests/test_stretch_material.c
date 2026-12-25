/* Low notes and drum breaks: what the two modes are for. */
#include <math.h>
#include <stdint.h>
#include <string.h>

#include "ps_stretch.h"
#include "test.h"

#define TWO_PI 6.283185307179586
#define SRC_MAX 260000
#define OUT_MAX (2 * SRC_MAX + 4096)

static int16_t src[SRC_MAX];
static uint32_t frames;
static float out[OUT_MAX];
static ps_stretch stretch;
static uint32_t most_terms; /* searched in one block, in any run */

static bool mem_read(void *ctx, uint32_t frame, int16_t o[2]) {
    (void)ctx;
    CHECK(frame < frames);
    o[0] = src[frame];
    return true;
}

static uint32_t run(ps_stretch_mode mode, float time, float pitch,
                    uint32_t most) {
    ps_voice_params p = {0};
    p.end = frames;
    p.rate = 1.0f;
    p.channels = 1;
    ps_stretch_init(&stretch, time, pitch);
    ps_stretch_set_mode(&stretch, mode);
    ps_stretch_range(&stretch, &p);
    ps_source source = {mem_read, NULL, NULL, NULL};
    uint32_t n = 0;
    while (n + PS_BLOCK <= most && n + PS_BLOCK <= OUT_MAX) {
        ps_block mix;
        memset(&mix, 0, sizeof mix);
        uint32_t before = stretch.terms;
        bool more = ps_stretch_render(&stretch, &source, &mix);
        if (stretch.terms - before > most_terms) {
            most_terms = stretch.terms - before;
        }
        for (int i = 0; i < PS_BLOCK; i++) {
            out[n++] = (float)mix.l[i] / 4096.0f;
        }
        if (!more) {
            break;
        }
    }
    return n;
}

/* ---- Low notes ---- */

/* Strength of the line at f, over n samples from `from`. */
static double line(uint32_t from, uint32_t n, double f) {
    double c = 0.0, s = 0.0;
    for (uint32_t i = 0; i < n; i++) {
        double h = 0.5 - 0.5 * cos(TWO_PI * i / n);
        double a = TWO_PI * f * i / PS_FS;
        c += h * (double)out[from + i] * cos(a);
        s += h * (double)out[from + i] * sin(a);
    }
    return sqrt(c * c + s * s);
}

/* Cents from f of the strongest line within a tenth of it. */
static double cents_off(double f) {
    double best = 0.0, at = f;
    for (double g = 0.9 * f; g <= 1.1 * f; g += 0.1) {
        double m = line(4800, 96000, g);
        if (m > best) {
            best = m;
            at = g;
        }
    }
    double fine = at;
    for (double g = at - 0.1; g <= at + 0.1; g += 0.005) {
        double m = line(4800, 96000, g);
        if (m > best) {
            best = m;
            fine = g;
        }
    }
    return 1200.0 * log2(fine / f);
}

static void low_notes_keep_their_pitch(void) {
    const double bass[] = {40.0, 55.0, 70.0};
    const float ratios[][2] = {
        {0.8f, 1.0f}, {1.25f, 1.0f}, {1.0f, 0.8f}, {1.0f, 1.25f}};
    for (int chord = 0; chord < 2; chord++) {
        double worst = 0.0;
        for (int b = 0; b < 3; b++) {
            frames = 192000;
            for (uint32_t i = 0; i < frames; i++) {
                double w = TWO_PI * bass[b] * i / PS_FS;
                double x = 14000.0 * sin(w);
                if (chord) {
                    x = 7000.0 * sin(w) + 2500.0 * sin(2 * w);
                    for (int h = 1; h < 5; h++) {
                        x += (sin(TWO_PI * 220.0 * h * i / PS_FS) +
                              sin(TWO_PI * 277.18 * h * i / PS_FS) +
                              sin(TWO_PI * 329.63 * h * i / PS_FS)) *
                             1200.0 / h;
                    }
                }
                src[i] = (int16_t)x;
            }
            for (int r = 0; r < 4; r++) {
                run(PS_STRETCH_TONAL, ratios[r][0], ratios[r][1], 110000);
                double off = cents_off(bass[b] * (double)ratios[r][1]);
                worst = fmax(worst, fabs(off));
                if (fabs(off) > 5.0) {
                    fprintf(stderr, "  %.0f Hz%s time %.2f pitch %.2f: %+.1f "
                                    "cents\n",
                            bass[b], chord ? " under a chord" : "",
                            (double)ratios[r][0], (double)ratios[r][1], off);
                }
            }
        }
        printf("low notes%s: %.1f cents off at most\n",
               chord ? " under a chord" : "", worst);
        CHECK(worst <= 5.0);
    }
}

/* ---- Drum breaks ---- */

typedef struct {
    uint32_t at;
    int type; /* kick, snare, hat */
} hit;

static hit hits[64];
static int hit_count;
static uint32_t seed;

static double noise(void) {
    seed ^= seed << 13;
    seed ^= seed >> 17;
    seed ^= seed << 5;
    return seed / 4294967296.0 * 2.0 - 1.0;
}

static void add(uint32_t at, int type) {
    hits[hit_count].at = at;
    hits[hit_count++].type = type;
    double phase = 0.0, previous = 0.0;
    for (uint32_t i = 0; i < 9600 && at + i < frames; i++) {
        double s = (double)i / PS_FS, x;
        if (type == 0) {
            phase += TWO_PI * (50.0 + 100.0 * exp(-s / 0.02)) / PS_FS;
            x = 14000.0 * sin(phase) * exp(-s / 0.06) +
                (i < 96 ? 6000.0 * noise() : 0.0);
        } else if (type == 1) {
            x = (8000.0 * noise() + 4000.0 * sin(TWO_PI * 190.0 * s)) *
                exp(-s / 0.04);
        } else {
            double n = noise();
            x = 3500.0 * (n - previous) * exp(-s / 0.008);
            previous = n;
        }
        x *= i < 12 ? (i + 1) / 12.0 : 1.0;
        src[at + i] =
            (int16_t)fmax(-32767.0, fmin(32767.0, src[at + i] + x));
    }
}

/* Two bars of 16th hats, kick on 1 and 3, snare on 2 and 4. With `fill`, two
 * 32nds at the end of each bar and a flam 30 ms before beat 2. */
static void breakbeat(double bpm, int fill) {
    double bar = PS_FS * 240.0 / bpm, sixteenth = bar / 16.0;
    seed = 777;
    hit_count = 0;
    memset(src, 0, sizeof src);
    frames = (uint32_t)llround(2.0 * bar);
    for (int b = 0; b < 2; b++) {
        for (int s = 0; s < 16; s++) {
            uint32_t at = (uint32_t)llround(b * bar + s * sixteenth);
            add(at, s == 0 || s == 8 || s == 10 ? 0
                    : s == 4 || s == 12        ? 1
                                               : 2);
            if (fill && s >= 14) {
                add((uint32_t)llround(b * bar + (s + 0.5) * sixteenth), 2);
            }
            if (fill && s == 3) {
                add(at + (uint32_t)(sixteenth - 1440), 1);
            }
        }
    }
}

#define MATCH 192 /* 4 ms of an attack */

typedef struct {
    int hits, doubled, lost;
    double worst_ms;
} score;

/* Each attack is looked for near its time, by its first difference. */
static score measure(float time, uint32_t n) {
    static float change[OUT_MAX];
    score r = {0, 0, 0, 0.0};
    for (uint32_t i = 0; i < n; i++) {
        change[i] = out[i] - (i ? out[i - 1] : 0.0f);
    }
    for (int h = 0; h < hit_count; h++) {
        uint32_t from = hits[h].at;
        if (from + MATCH > frames - 200) {
            continue;
        }
        float ref[MATCH];
        float energy = 0.0f;
        for (int k = 0; k < MATCH; k++) {
            ref[k] = (float)(src[from + k] - (from + k ? src[from + k - 1] : 0));
            energy += ref[k] * ref[k];
        }
        double ideal = from * (double)time;
        long low = (long)ideal - 2400, high = (long)ideal + 2400, last = -10000;
        int copies = 0;
        double error = 1e9;
        for (long a = low < 0 ? 0 : low; a < high && a + MATCH < (long)n;
             a++) {
            float c = 0.0f;
            for (int k = 0; k < MATCH; k++) {
                c += change[a + k] * ref[k];
            }
            if (c <= 0.5f * energy) {
                continue;
            }
            float f = 0.0f;
            for (int k = 0; k < MATCH; k++) {
                f += change[a + k] * change[a + k];
            }
            if (c * c > 0.85f * 0.85f * energy * f) {
                copies += a - last > 48;
                last = a;
                error = fabs(a - ideal) < fabs(error) ? a - ideal : error;
            }
        }
        r.hits++;
        r.doubled += copies > 1;
        r.lost += copies == 0;
        if (copies > 0 && fabs(error) / 48.0 > fabs(r.worst_ms)) {
            r.worst_ms = error / 48.0;
        }
    }
    return r;
}

static void breaks_keep_their_hits(void) {
    const float times[] = {0.5f, 0.8f, 0.9f, 1.1f, 1.25f, 1.5f, 2.0f};
    const double tempos[] = {90.0, 120.0, 174.0};
    for (int mode = PS_STRETCH_TONAL; mode <= PS_STRETCH_BEATS; mode++) {
        for (int fill = 0; fill < 2; fill++) {
            int most_doubled = 0, most_lost = 0, hits_in_run = 0;
            double worst = 0.0;
            for (int t = 0; t < 3; t++) {
                breakbeat(tempos[t], fill);
                for (int r = 0; r < 7; r++) {
                    uint32_t n = run((ps_stretch_mode)mode, times[r], 1.0f,
                                     OUT_MAX);
                    score s = measure(times[r], n);
                    most_doubled =
                        s.doubled > most_doubled ? s.doubled : most_doubled;
                    most_lost = s.lost > most_lost ? s.lost : most_lost;
                    worst = fmax(worst, fabs(s.worst_ms));
                    hits_in_run = s.hits;
                    if (mode == PS_STRETCH_BEATS &&
                        (s.doubled || s.lost || fabs(s.worst_ms) > 4.0)) {
                        printf("  %.0f bpm fill %d x%.2f: %d doubled, %d "
                               "lost, %+.1f ms\n",
                               tempos[t], fill, (double)times[r], s.doubled,
                               s.lost, s.worst_ms);
                    }
                }
            }
            printf("%s, %s: at most %d of %d hits doubled, %d lost, %.1f ms "
                   "off\n",
                   mode ? "beats" : "tonal",
                   fill ? "32nds and flams" : "16ths", most_doubled,
                   hits_in_run, most_lost, worst);
            if (mode == PS_STRETCH_BEATS) {
                CHECK(most_doubled <= fill);
                CHECK(most_lost <= fill);
                CHECK(worst <= 4.0);
            }
        }
    }
}

/* At pitch 2 a block takes twice the frames, the worst for the search. */
static void the_search_stays_spread_on_breaks(void) {
    const float times[] = {0.5f, 1.0f, 2.0f};
    for (int mode = PS_STRETCH_TONAL; mode <= PS_STRETCH_BEATS; mode++) {
        for (int t = 0; t < 3; t++) {
            breakbeat(174.0, 1);
            run((ps_stretch_mode)mode, times[t], 2.0f, OUT_MAX);
        }
    }
}

int main(void) {
    the_search_stays_spread_on_breaks();
    low_notes_keep_their_pitch();
    breaks_keep_their_hits();
    /* Attacks shorten segments, and with them the time to search in. */
    printf("search on this material: at most %u terms in a block\n",
           (unsigned)most_terms);
    CHECK(most_terms <= 3200);
    return TEST_RESULT();
}
