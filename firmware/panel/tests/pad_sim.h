#ifndef PAD_SIM_H
#define PAD_SIM_H

/* A model of 17 pads, read as the real ones will be, and a player that feeds
 * them to pads_scan and checks what must hold for any input. Not measured on
 * hardware: the numbers are guesses on the severe side.
 *
 *   force      rises in 0.3 to 8 ms as half a cosine or a straight line,
 *              may bounce, falls back
 *              to a held level, is let go in 3 ms
 *   plunger    rests above the sheet and needs 0.4 to 0.9 N to touch it, taking
 *              full force as 20 N; only what exceeds that reaches the sheet
 *   coupling   a part of each neighbour's force, 0.25 ms later
 *   sheet      a part of the largest recent force stays and fades slowly
 *   Velostat   conductance proportional to force, a factor of two between pads
 *   resting    open, or a very little conductance; it may wander
 *   divider    10k to ground: reading = 4096 c / (1 + c)
 *   multiplexer  part of the previous channel's reading remains; pad 0
 *              follows pad 15 of the scan before
 *   noise      Gaussian, 8 counts rms, fixed seed */

#include <math.h>
#include <stdint.h>
#include <string.h>

#include "pads.h"
#include "test.h"

#define SIM_SCAN_MS 0.5
#define SIM_BURST_MS ((double)PADS_BURST_MS) /* to read all pads, once per scan */
#define SIM_FULL 4.9       /* conductance of an average pad at full force */
#define SIM_TOUCH_MIN (0.4 / 20)
#define SIM_TOUCH_MAX (0.9 / 20)
#define SIM_STRIKES 4096
#define SIM_EVENTS 65536

typedef struct {
    int pad;
    double at;    /* ms */
    double force; /* 1 is full force */
    double rise;  /* ms */
    double hold;  /* level after the strike, as a part of force */
    double len;   /* ms from the start until let go */
    bool linear;  /* rises in a straight line and stops dead */
    double bounce_at, bounce_len; /* contact lost, ms from the start; 0 none */
} sim_strike;

typedef struct {
    double now; /* ms */
    uint64_t random;
    double spare;      /* sim_gauss makes two at a time */
    bool spare_ready;
    double noise;      /* counts rms */
    double pad_ms;     /* from one pad's reading to the next one's */
    double side, diagonal;
    double delay;      /* ms */
    double echo;       /* this part of it once more, 2 ms later */
    double residue;    /* of the previous channel */
    double sheet_part, sheet_ms;
    double sensitivity[PADS_COUNT];
    double touch[PADS_COUNT];    /* force at which the plunger touches */
    double rest[PADS_COUNT];     /* reading with no force, counts */
    double lean[PADS_COUNT];     /* extra steady force */
    int fixed[PADS_COUNT];       /* reading forced to this, or -1;
                                  * -2: anything, a loose wire */
    double sheet[PADS_COUNT];
    double channel;              /* last thing on the multiplexer, counts */
    sim_strike strike[SIM_STRIKES];
    int strikes, first;
} sim;

typedef struct {
    uint32_t scan;
    double ms;
    pad_event e;
} sim_event;

typedef struct {
    sim s;
    pads p;
    uint32_t scan;
    sim_event log[SIM_EVENTS];
    int events;
    bool held[PADS_COUNT];
    uint32_t last_pressure[PADS_COUNT];
    uint32_t last_hit[PADS_COUNT];
    int broken; /* rules broken, reported once */
} player;

static inline double sim_uniform(sim *s)
{
    s->random ^= s->random << 13;
    s->random ^= s->random >> 7;
    s->random ^= s->random << 17;
    return (double)(s->random >> 11) / 9007199254740992.0;
}

static inline double sim_between(sim *s, double lo, double hi)
{
    return lo + (hi - lo) * sim_uniform(s);
}

static inline double sim_gauss(sim *s)
{
    if (s->spare_ready) {
        s->spare_ready = false;
        return s->spare;
    }
    double r = sqrt(-2.0 * log(1.0 - sim_uniform(s)));
    double angle = 6.283185307179586 * sim_uniform(s);
    s->spare = r * sin(angle);
    s->spare_ready = true;
    return r * cos(angle);
}

static inline void sim_init(sim *s, uint64_t seed)
{
    memset(s, 0, sizeof *s);
    s->random = seed * 0x9E3779B97F4A7C15u + 1;
    s->noise = 8;
    s->pad_ms = SIM_BURST_MS / PADS_COUNT;
    s->side = 0.15;
    s->diagonal = 0.075;
    s->delay = 0.25;
    s->residue = 0.03;
    s->sheet_part = 0.05;
    s->sheet_ms = 100;
    for (int i = 0; i < PADS_COUNT; i++) {
        /* 0.7 to 1.4, neighbours unlike each other */
        s->sensitivity[i] = 0.7 * pow(2.0, (double)(i * 7 % PADS_COUNT) / 16.0);
        s->touch[i] = SIM_TOUCH_MIN + (SIM_TOUCH_MAX - SIM_TOUCH_MIN) *
                                          (i * 11 % PADS_COUNT) / 16.0;
        s->rest[i] = i % 3 * 4;
        s->fixed[i] = -1;
    }
}

static inline double strike_force(const sim_strike *k, double ms)
{
    const double pi = 3.141592653589793;
    double t = ms - k->at;
    double f;
    if (t <= 0 || t >= k->len + 3) {
        return 0;
    }
    if (t < k->rise) {
        f = k->linear ? t / k->rise : 0.5 - 0.5 * cos(pi * t / k->rise);
    } else {
        double down = (t - k->rise) / 8; /* strike to hold, in 8 ms */
        f = down < 1 ? k->hold + (1 - k->hold) * (0.5 + 0.5 * cos(pi * down))
                     : k->hold;
    }
    if (t > k->len) {
        f *= 0.5 + 0.5 * cos(pi * (t - k->len) / 3);
    }
    if (k->bounce_len > 0 && t > k->bounce_at &&
        t < k->bounce_at + k->bounce_len) {
        f *= 0.5 + 0.5 * cos(2 * pi * (t - k->bounce_at) / k->bounce_len);
    }
    return f * k->force;
}

/* Force put on the sheet by the pad itself. */
static inline double sim_own(const sim *s, int pad, double ms)
{
    double f = s->lean[pad];
    for (int i = s->first; i < s->strikes; i++) {
        if (s->strike[i].pad == pad) {
            f += strike_force(&s->strike[i], ms);
        }
    }
    return fmax(f - s->touch[pad], 0);
}

static inline double sim_counts(const sim *s, int pad, double force)
{
    double c = SIM_FULL * s->sensitivity[pad] * force +
               s->rest[pad] / (4096.0 - s->rest[pad]);
    return 4096.0 * c / (1.0 + c);
}

static inline sim_strike *sim_hit(sim *s, int pad, double at, double force,
                                  double rise, double len)
{
    CHECK(s->strikes < SIM_STRIKES);
    sim_strike *k = &s->strike[s->strikes++];
    *k = (sim_strike){pad, at, force, rise, 0.4, len, false, 0, 0};
    return k;
}

/* The force of a pad as its neighbours feel it, before coupling. */
static inline double sim_shake(const sim *s, int pad, double ms)
{
    double f = sim_own(s, pad, ms - s->delay);
    if (s->echo > 0) {
        f = fmax(f, s->echo * sim_own(s, pad, ms - s->delay - 2));
    }
    return f;
}

static inline void sim_read(sim *s, uint16_t raw[PADS_COUNT])
{
    double fade = exp(-SIM_SCAN_MS / s->sheet_ms);
    double start[PADS_COUNT] = {0}, end[PADS_COUNT] = {0}; /* of this scan */
    double any = 0;
    /* Forget strikes that are over; they are entered in order of time. */
    while (s->first < s->strikes &&
           s->strike[s->first].at + s->strike[s->first].len + 10 < s->now) {
        s->first++;
    }
    for (int i = 0; i < PADS_COUNT; i++) {
        if (s->first < s->strikes || s->lean[i] > 0) {
            start[i] = sim_shake(s, i, s->now);
            end[i] = sim_shake(s, i, s->now + 16 * s->pad_ms);
        }
        any += start[i] + end[i];
    }
    for (int i = 0; i < PADS_COUNT; i++) {
        double t = s->now + i * s->pad_ms;
        double f = sim_own(s, i, t);
        for (int j = 0; any > 0 && i < 16 && j < 16; j++) {
            int rows = abs(i / 4 - j / 4), columns = abs(i % 4 - j % 4);
            double own = start[j] + (end[j] - start[j]) * i / 16;
            if (rows + columns == 1) {
                f += s->side * own;
            } else if (rows == 1 && columns == 1) {
                f += s->diagonal * own;
            }
        }
        s->sheet[i] = fmax(s->sheet[i] * fade, s->sheet_part * f);
        double v = sim_counts(s, i, f + s->sheet[i]);
        int fixed = s->fixed[i] == -2 ? (int)(sim_uniform(s) * 4096)
                                      : s->fixed[i];
        if (fixed >= 0) {
            v = fixed;
        }
        if (i < 16) {
            v += s->residue * (s->channel - v);
            s->channel = v;
        }
        v = floor(v + s->noise * sim_gauss(s) + 0.5);
        raw[i] = (uint16_t)fmin(fmax(v, 0), 4095);
        if (fixed >= 0) {
            raw[i] = (uint16_t)fixed;
        }
    }
    s->now += SIM_SCAN_MS;
}

/* The reading at full force on this pad alone, as calibration sees it: with
 * what the multiplexer makes of it, but without noise. */
static inline double sim_full(const sim *s, int pad)
{
    static sim t;
    uint16_t raw[PADS_COUNT];
    t = *s;
    t.strikes = t.first = 0;
    t.noise = 0;
    for (int i = 0; i < PADS_COUNT; i++) {
        t.lean[i] = i == pad;
        t.sheet[i] = 0;
        t.fixed[i] = -1;
    }
    sim_read(&t, raw);
    sim_read(&t, raw);
    return raw[pad];
}

/* A calibration as pads_calibrate should find it. */
static inline void sim_calibration(const sim *s, pad_cal cal[PADS_COUNT])
{
    pads_cal_defaults(cal);
    for (int i = 0; i < PADS_COUNT; i++) {
        cal[i].rest = (uint16_t)(16 * s->rest[i]);
        cal[i].noise = (uint16_t)(16 * s->noise);
        cal[i].full = (uint16_t)(16 * fmin(sim_full(s, i), 4000));
    }
}

static inline void player_init(player *a, uint64_t seed)
{
    pad_cal cal[PADS_COUNT];
    memset(a, 0, sizeof *a);
    sim_init(&a->s, seed);
    sim_calibration(&a->s, cal);
    pads_init(&a->p, cal);
}

static inline void player_rule(player *a, bool ok, const char *rule, int pad)
{
    if (!ok && a->broken++ == 0) {
        fprintf(stderr, "scan %u pad %d: rule broken: %s\n",
                (unsigned)a->scan, pad, rule);
        ps_test_failures++;
    }
}

/* Feeds one set of readings and checks the rules every output must follow. */
static inline void player_feed(player *a, const uint16_t raw[PADS_COUNT])
{
    pad_event out[PADS_COUNT];
    bool seen[PADS_COUNT] = {false};
    bool other = false;
    int n = pads_scan(&a->p, raw, out);
    player_rule(a, n >= 0 && n <= PADS_COUNT, "number of events", n);
    for (int i = 0; i < n; i++) {
        pad_event e = out[i];
        player_rule(a, e.pad < PADS_COUNT, "pad number", e.pad);
        player_rule(a, !seen[e.pad], "one event per pad", e.pad);
        seen[e.pad] = true;
        if (e.type == PAD_EVENT_HIT) {
            player_rule(a, !other, "hits first", e.pad);
            player_rule(a, e.value >= 1 && e.value <= 127, "velocity", e.pad);
            player_rule(a, !a->last_hit[e.pad] ||
                               a->scan - a->last_hit[e.pad] >= 36,
                        "hits 18 ms apart", e.pad);
            a->held[e.pad] = true;
            a->last_hit[e.pad] = a->scan;
        } else {
            other = true;
            player_rule(a, a->held[e.pad], "only after a hit", e.pad);
            if (e.type == PAD_EVENT_RELEASE) {
                player_rule(a, e.value == 0, "release value", e.pad);
                a->held[e.pad] = false;
            } else {
                player_rule(a, e.type == PAD_EVENT_PRESSURE, "type", e.pad);
                player_rule(a, e.value <= 127, "pressure", e.pad);
                player_rule(a, !a->last_pressure[e.pad] ||
                                   a->scan - a->last_pressure[e.pad] >= 20,
                            "pressure 10 ms apart", e.pad);
                a->last_pressure[e.pad] = a->scan;
            }
        }
        if (a->events < SIM_EVENTS) {
            a->log[a->events++] =
                (sim_event){a->scan, a->scan * SIM_SCAN_MS, e};
        }
    }
    a->scan++;
}

static inline void player_run(player *a, double ms)
{
    uint16_t raw[PADS_COUNT];
    for (int n = (int)(ms / SIM_SCAN_MS); n > 0; n--) {
        sim_read(&a->s, raw);
        player_feed(a, raw);
    }
}

/* Number of events of a type on a pad (-1: any) since a time. */
static inline int player_count(const player *a, int type, int pad, double from)
{
    int n = 0;
    for (int i = 0; i < a->events; i++) {
        const sim_event *v = &a->log[i];
        n += v->e.type == type && (pad < 0 || v->e.pad == pad) &&
             v->ms >= from;
    }
    return n;
}

/* The first event of a type on a pad since a time, or NULL. */
static inline const sim_event *player_find(const player *a, int type, int pad,
                                           double from)
{
    for (int i = 0; i < a->events; i++) {
        const sim_event *v = &a->log[i];
        if (v->e.type == type && v->e.pad == pad && v->ms >= from) {
            return v;
        }
    }
    return NULL;
}

static inline int player_velocity(const player *a, int pad, double from)
{
    const sim_event *v = player_find(a, PAD_EVENT_HIT, pad, from);
    return v ? v->e.value : 0;
}

/* No pad may still be held once everything has been let go. */
static inline void player_all_released(const player *a)
{
    for (int i = 0; i < PADS_COUNT; i++) {
        if (a->held[i]) {
            fprintf(stderr, "pad %d never released\n", i);
            ps_test_failures++;
        }
    }
}

#endif
