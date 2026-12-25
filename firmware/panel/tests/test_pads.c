#include "pad_sim.h"

/* Too big for the stack. */
static player A;

static const double RISES[] = {0.3, 1.0, 2.0, 3.0};
#define COUNT(a) ((int)(sizeof(a) / sizeof(a)[0]))

static void expect(int got, int wanted, const char *what, int pad, double a,
                   double b)
{
    if (got != wanted) {
        fprintf(stderr, "%s: pad %d (%.3f, %.3f): got %d, expected %d\n",
                what, pad, a, b, got, wanted);
        ps_test_failures++;
    }
}

/* Whether the reading, without noise, is above the pad's threshold. */
static bool above(const sim_strike *k, double t)
{
    double level = sim_counts(&A.s, k->pad, 0) +
                   (double)pads_threshold(&A.p, (unsigned)k->pad);
    double f = fmax(strike_force(k, t) - A.s.touch[k->pad], 0);
    return sim_counts(&A.s, k->pad, f * (1 + A.s.sheet_part)) > level;
}

/* When it first passes the threshold. A touch too short for two readings, as
 * when a soft hit bounces at once, is no hit yet. */
static double crossing(const sim_strike *k)
{
    for (double t = k->at; t < k->at + 12; t += 0.01) {
        if (above(k, t) && above(k, t + 2 * SIM_SCAN_MS)) {
            return t;
        }
    }
    return -1;
}

/* One hit gives exactly one hit and one release, for every force, rise time,
 * kind of bounce and position within the scan. Counted from the threshold to
 * the end of the burst in which it is reported, a sharp hit takes at most 2.0 ms
 * and the burst, and any hit at most 2.9 ms. */
static void test_one_hit(void)
{
    static const double forces[] = {0.06, 0.08, 0.2, 0.6, 1.0, 1.4};
    static const double rises[] = {0.3, 1.0, 2.0, 3.0, 5.0, 8.0};
    static const double bounces[][2] = {{0, 0}, {2, 2}, {4, 4}, {6, 7}};
    double latest = 0, latest_sharp = 0;
    for (int f = 0; f < COUNT(forces); f++) {
        for (int r = 0; r < COUNT(rises); r++) {
            player_init(&A, (uint64_t)(1 + f * 10 + r));
            for (int n = 0; n < 4 * PADS_COUNT; n++) {
                int pad = n % PADS_COUNT;
                double at = 20 + n * 250 + sim_uniform(&A.s) * 0.5;
                player_run(&A, at - 10 - A.s.now);
                sim_strike *k = sim_hit(&A.s, pad, at, forces[f], rises[r],
                                        30 + 10 * (n % 7));
                k->linear = n / 4 % 2;
                if (rises[r] <= 3) {
                    k->bounce_at = bounces[n % 4][0];
                    k->bounce_len = bounces[n % 4][1];
                }
                sim_strike copy = *k;
                player_run(&A, 200);
                expect(player_count(&A, PAD_EVENT_HIT, -1, at), 1, "one hit",
                       pad, forces[f], rises[r]);
                expect(player_count(&A, PAD_EVENT_RELEASE, -1, at), 1,
                       "one release", pad, forces[f], rises[r]);
                const sim_event *v = player_find(&A, PAD_EVENT_HIT, pad, at);
                if (v) {
                    double late = v->ms + SIM_BURST_MS - crossing(&copy);
                    latest = fmax(latest, late);
                    if (rises[r] <= 1.0) {
                        latest_sharp = fmax(latest_sharp, late);
                    }
                }
            }
        }
    }
    if (latest_sharp > 2.0 + SIM_BURST_MS || latest > 2.9) {
        fprintf(stderr, "latest hit %.3f ms after the threshold, sharp %.3f\n",
                latest, latest_sharp);
        ps_test_failures++;
    }
}

typedef struct {
    double mean;
    int lo, hi;
} spread;

/* Velocity of equal hits spread over the scan, on one pad or (-1) on all. */
static spread strike(int pad, double force, double rise, bool linear, int hits)
{
    spread v = {0, 127, 0};
    int first = pad < 0 ? 0 : pad, last = pad < 0 ? PADS_COUNT - 1 : pad;
    for (int i = first; i <= last; i++) {
        for (int n = 0; n < hits; n++) {
            double at = A.s.now + 10 + (n + 0.5) * 0.5 / hits;
            sim_hit(&A.s, i, at, force, rise, 30)->linear = linear;
            player_run(&A, 180);
            int got = player_velocity(&A, i, at);
            v.lo = got < v.lo ? got : v.lo;
            v.hi = got > v.hi ? got : v.hi;
            v.mean += got;
        }
    }
    v.mean /= (last - first + 1) * hits;
    return v;
}

static const double SLOW_RISES[] = {0.3, 1.0, 1.5, 2.0, 3.0, 4.0, 5.0, 8.0};

/* Velocity rises with force at every rise time and in both shapes, from 1 up,
 * and a full-force strike reaches the top unless it is very slow. */
static void test_velocity(void)
{
    static const double top[] = {125, 125, 125, 125, 110, 100, 90, 0};
    for (int r = 0; r < COUNT(SLOW_RISES); r++) {
        for (int linear = 0; linear < 2; linear++) {
            double last = 0;
            player_init(&A, 7);
            for (int i = 0; i <= 14; i++) {
                double force = A.s.touch[5] + 0.01 * pow(110.0, i / 14.0);
                double v = strike(5, force, SLOW_RISES[r], linear, 16).mean;
                if (i == 0) {
                    CHECK(v <= 3);
                }
                if (v < last || (v == last && last >= 3 && last < 126)) {
                    fprintf(stderr, "velocity %.1f after %.1f at %.3f, rise "
                            "%.1f\n", v, last, force, SLOW_RISES[r]);
                    ps_test_failures++;
                }
                last = v;
            }
            spread full = strike(-1, 1, SLOW_RISES[r], linear, 8);
            if (full.mean < top[r] || (SLOW_RISES[r] <= 3 &&
                                       full.hi - full.lo > 12)) {
                fprintf(stderr, "full force, rise %.1f %s: %d to %d, mean "
                        "%.1f\n", SLOW_RISES[r], linear ? "linear" : "cosine",
                        full.lo, full.hi, full.mean);
                ps_test_failures++;
            }
        }
    }
}

/* The same force gives the same velocity, within 10, on pads that differ by a
 * factor of two in their sheet and in the force their plunger takes. */
static void test_repeatability(void)
{
    static const double forces[] = {0.06, 0.1, 0.25, 0.5, 0.75, 0.95};
    for (int f = 0; f < COUNT(forces); f++) {
        for (int r = 0; SLOW_RISES[r] <= 2.0; r++) {
            player_init(&A, (uint64_t)(70 + f));
            spread v = strike(-1, forces[f], SLOW_RISES[r], false, 8);
            if (v.hi - v.lo > 10) {
                fprintf(stderr, "force %.2f rise %.1f: velocity %d to %d\n",
                        forces[f], SLOW_RISES[r], v.lo, v.hi);
                ps_test_failures++;
            }
        }
    }
}

/* The record of the last hit shows how the strike really rose. */
static void test_last_hit(void)
{
    static const double rises[] = {0.3, 1.0, 3.0, 5.0, 8.0};
    player_init(&A, 90);
    pad_hit_info h;
    CHECK(!pads_last_hit(&A.p, 4, &h));
    CHECK(!pads_last_hit(&A.p, PADS_COUNT, &h));
    for (int r = 0; r < COUNT(rises); r++) {
        for (int pad = 0; pad < PADS_COUNT; pad++) {
            double at = A.s.now + 10 + sim_uniform(&A.s) / 2;
            sim_hit(&A.s, pad, at, 0.6, rises[r], 40);
            player_run(&A, 15);
            CHECK(!pads_last_hit(&A.p, pad, &h)); /* still being measured */
            player_run(&A, 200);
            CHECK(pads_last_hit(&A.p, pad, &h));
            CHECK_EQ_I64(h.velocity, player_velocity(&A, pad, at));
            if (rises[r] >= 1.0 && fabs((double)h.rise_ms - 0.85 * rises[r]) >
                                       0.6 + 0.15 * rises[r]) {
                fprintf(stderr, "rise %.1f measured as %.2f\n", rises[r],
                        (double)h.rise_ms);
                ps_test_failures++;
            }
            CHECK(fabs((double)h.peak - 0.60) < 0.06);
            CHECK(rises[r] > 1.0 || (h.window >= 2 && h.window <= 3));
            CHECK(rises[r] < 5.0 || (h.window >= 3 && h.window <= 5));
        }
    }
}

/* 20, and 40, hits a second on one pad. */
static void test_fast_hits(void)
{
    for (int gap = 50; gap >= 25; gap -= 25) {
        for (int pad = 0; pad < PADS_COUNT; pad += 4) {
            player_init(&A, (uint64_t)(100 + pad));
            for (int n = 0; n < 60; n++) {
                sim_hit(&A.s, pad, 20 + n * gap + sim_uniform(&A.s),
                        sim_between(&A.s, 0.3, 1), sim_between(&A.s, 0.3, 5),
                        gap * 0.45)->linear = n % 3 == 0;
            }
            player_run(&A, 60 * gap + 300);
            expect(player_count(&A, PAD_EVENT_HIT, -1, 0), 60, "fast hits",
                   pad, gap, 0);
            player_all_released(&A);
        }
    }
}

/* All pads at once, equal or not, with and without coupling. */
static void test_all_at_once(void)
{
    for (int n = 0; n < 60; n++) {
        player_init(&A, (uint64_t)(200 + n));
        if (n % 3 == 0) {
            A.s.side = A.s.diagonal = 0;
        }
        for (int pad = 0; pad < PADS_COUNT; pad++) {
            double force = n % 2 ? 1 : sim_between(&A.s, 0.75, 1);
            sim_hit(&A.s, pad, 20 + sim_uniform(&A.s), force,
                    RISES[n % COUNT(RISES)], 40);
        }
        player_run(&A, 400);
        for (int pad = 0; pad < PADS_COUNT; pad++) {
            expect(player_count(&A, PAD_EVENT_HIT, pad, 0), 1, "17 at once",
                   pad, n, 0);
        }
        player_all_released(&A);
    }
}

/* A hit, however hard and long, gives nothing on any other pad; a real soft
 * hit beside it 5 ms later does. */
static void test_crosstalk(void)
{
    for (int n = 0; n < 16 * 12; n++) {
        int loud = n % 16;
        int soft = loud % 4 < 3 ? loud + 1 : loud - 1;
        double force = n / 16 % 3 == 2 ? 1.5 : 1.0;
        player_init(&A, (uint64_t)(300 + n));
        A.s.delay = 0.25 * (n / 16 % 5);
        double at = 20 + sim_uniform(&A.s);
        sim_strike *k = sim_hit(&A.s, loud, at, force, RISES[n / 16 % 4],
                                n % 2 ? 15 : 150);
        if (n % 5 == 0) {
            k->bounce_at = 3;
            k->bounce_len = 3;
        }
        k->hold = n % 3 ? 0.4 : 1.0;
        player_run(&A, 400);
        expect(player_count(&A, PAD_EVENT_HIT, -1, 0), 1, "crosstalk", loud,
               force, RISES[n / 16 % 4]);

        double again = A.s.now + 10 + sim_uniform(&A.s);
        k = sim_hit(&A.s, loud, again, 1, RISES[n / 16 % 4], 60);
        k->hold = n % 3 ? 0.4 : 1.0;
        sim_hit(&A.s, soft, again + 5, A.s.touch[soft] + 0.15, 1, 60);
        player_run(&A, 400);
        expect(player_count(&A, PAD_EVENT_HIT, soft, again), 1,
               "soft hit 5 ms after a loud one", soft, n, 0);
        expect(player_count(&A, PAD_EVENT_HIT, -1, again), 2,
               "no more than those two", soft, n, 0);
        player_all_released(&A);
    }
}

/* Crosstalk that comes early or late. Pads are read one after the other, so a
 * neighbour's reading can show the hit a scan before the pad that was struck
 * does. */
static void test_crosstalk_early_and_late(void)
{
    for (int n = 0; n < 16 * 20; n++) {
        player_init(&A, (uint64_t)(350 + n));
        A.s.delay = 0;
        A.s.pad_ms = 0.025; /* a slow burst shows it best */
        sim_hit(&A.s, n % 16, 20 + (n / 16 + 0.5) / 40, 1, 0.3, 40);
        player_run(&A, 120);
        expect(player_count(&A, PAD_EVENT_HIT, -1, 0), 1, "seen first",
               n % 16, n / 16, 0);

        /* A short tap whose shaking outlasts it. */
        double at = A.s.now + 20;
        A.s.delay = 0.25;
        A.s.echo = 0.6;
        sim_hit(&A.s, n % 16, at + (n / 16 + 0.5) / 40, 1, 0.3, 0.5);
        player_run(&A, 120);
        expect(player_count(&A, PAD_EVENT_HIT, -1, at), 1, "echo", n % 16,
               n / 16, 0);
    }
}

/* A single wrong reading on an untouched pad is not a hit. */
static void test_glitch(void)
{
    uint16_t raw[PADS_COUNT];
    player_init(&A, 380);
    for (int pad = 0; pad < PADS_COUNT; pad++) {
        player_run(&A, 100);
        sim_read(&A.s, raw);
        raw[pad] = (uint16_t)(pad % 2 ? 4095 : 1000);
        player_feed(&A, raw);
    }
    player_run(&A, 100);
    CHECK_EQ_I64(A.events, 0);
}

/* Slow strikes, which are watched for longer, shake the neighbours as well. */
static void test_crosstalk_of_slow_strikes(void)
{
    static const double rises[] = {3, 4, 5, 8, 12};
    for (int n = 0; n < 16 * 20; n++) {
        player_init(&A, (uint64_t)(360 + n));
        A.s.delay = 0.25 * (n % 5);
        double rise = rises[n / 16 % 5];
        double at = 20 + sim_uniform(&A.s);
        sim_hit(&A.s, n % 16, at, n % 3 ? 1 : 1.5, rise, 60)->linear =
            n >= 160;
        player_run(&A, 200);
        expect(player_count(&A, PAD_EVENT_HIT, -1, 0), 1, "slow crosstalk",
               n % 16, rise, n >= 160);
    }
}

/* Several loud hits round a pad that is not touched. */
static void test_crosstalk_from_several(void)
{
    static const int round[][4] = {{1, 4, 6, 9}, {6, 9, 11, 14}, {0, 2, 5, 5}};
    static const int middle[] = {5, 10, 1};
    for (int n = 0; n < 90; n++) {
        player_init(&A, (uint64_t)(400 + n));
        int hits = n % 3 == 2 ? 3 : 2 + n % 2 + n % 4 / 3;
        double at = 20 + sim_uniform(&A.s);
        for (int i = 0; i < hits; i++) {
            sim_hit(&A.s, round[n % 3][i], at + 0.1 * i, 1,
                    RISES[n / 3 % 4], 50);
        }
        player_run(&A, 300);
        expect(player_count(&A, PAD_EVENT_HIT, middle[n % 3], 0), 0,
               "between loud hits", middle[n % 3], hits, RISES[n / 3 % 4]);
        expect(player_count(&A, PAD_EVENT_HIT, -1, 0), hits, "loud hits",
               middle[n % 3], hits, 0);
    }
}

/* A loud and a soft hit at the same moment, side by side, both count, with
 * whatever coupling the panel turns out to have. */
static void test_loud_and_soft(void)
{
    static const double sides[] = {0, 0.05, 0.10, 0.15};
    for (int n = 0; n < 16 * 16; n++) {
        int loud = n % 16;
        int beside = loud % 4 ? loud - 1 : loud + 1;
        int soft = n / 16 % 2 ? (loud + 4) % 16 : beside;
        player_init(&A, (uint64_t)(500 + n));
        A.s.side = sides[n / 64];
        A.s.diagonal = A.s.side / 2;
        double rise = RISES[n / 16 % 4];
        double at = 20 + sim_uniform(&A.s);
        sim_hit(&A.s, loud, at, 1, rise, 50);
        sim_hit(&A.s, soft, at + sim_between(&A.s, 0, 0.5), 0.25, rise, 50);
        player_run(&A, 300);
        expect(player_count(&A, PAD_EVENT_HIT, loud, 0), 1, "loud of two",
               loud, A.s.side, rise);
        expect(player_count(&A, PAD_EVENT_HIT, soft, 0), 1, "soft of two",
               soft, A.s.side, rise);
        expect(player_count(&A, PAD_EVENT_HIT, -1, 0), 2, "only two", soft,
               A.s.side, rise);
        player_all_released(&A);
    }
}

/* The multiplexer brings part of the last pad of a row to the first of the
 * next, which is not its neighbour. */
static void test_multiplexer_residue(void)
{
    static const int before[] = {3, 7, 11, 15};
    for (int n = 0; n < 40; n++) {
        player_init(&A, (uint64_t)(600 + n));
        int pad = before[n % 4];
        A.s.side = A.s.diagonal = 0;
        A.s.sensitivity[pad] = 1.4;
        A.s.sensitivity[(pad + 1) % 16] = 1.4;
        A.s.residue = 0.04;
        sim_hit(&A.s, pad, 20 + sim_uniform(&A.s), 1.5, RISES[n % 4], 60);
        player_run(&A, 300);
        expect(player_count(&A, PAD_EVENT_HIT, -1, 0), 1, "residue", pad, 0,
               0);
        double at = A.s.now + 10;
        sim_hit(&A.s, pad, at, 1, RISES[n % 4], 60);
        sim_hit(&A.s, (pad + 1) % 16, at, 0.05, RISES[n % 4], 60);
        player_run(&A, 300);
        expect(player_count(&A, PAD_EVENT_HIT, -1, at), 2,
               "soft beside residue", pad, 0, 0);
    }
}

/* Alternating rolls and flams on two neighbours. */
static void test_rolls_and_flams(void)
{
    static const double gaps[] = {60, 33, 20};
    for (int g = 0; g < COUNT(gaps); g++) {
        for (int n = 0; n < 8; n++) {
            player_init(&A, (uint64_t)(700 + n));
            int pads_[2] = {n * 5 % 16, 0};
            pads_[1] = pads_[0] % 4 ? pads_[0] - 1 : pads_[0] + 1;
            for (int i = 0; i < 60; i++) {
                sim_hit(&A.s, pads_[i % 2], 20 + i * gaps[g],
                        i % 2 ? 0.25 : sim_between(&A.s, 0.6, 1),
                        n < 4 ? sim_between(&A.s, 0.3, 3)
                              : sim_between(&A.s, 3, 5),
                        gaps[g] * 0.9)->linear = n % 2;
            }
            player_run(&A, 60 * gaps[g] + 300);
            for (int i = 0; i < 2; i++) {
                expect(player_count(&A, PAD_EVENT_HIT, pads_[i], 0), 30,
                       "roll", pads_[i], gaps[g], i);
            }
            expect(player_count(&A, PAD_EVENT_HIT, -1, 0), 60, "roll, others",
                   -1, gaps[g], 0);
            player_all_released(&A);
        }
    }
    static const double rises[] = {0.3, 1, 2, 3, 4, 5};
    for (int n = 0; n < 16 * 24; n++) {
        player_init(&A, (uint64_t)(800 + n));
        int first = n % 16;
        int second = first % 4 ? first - 1 : first + 1;
        bool loud_first = n / 16 % 2;
        double rise = rises[n / 32 % 6];
        double at = 20 + sim_uniform(&A.s);
        sim_hit(&A.s, first, at, loud_first ? 1 : 0.2, rise, 60)->linear =
            n >= 192;
        sim_hit(&A.s, second, at + 10, loud_first ? 0.2 : 1, rise, 60)->linear =
            n >= 192;
        player_run(&A, 300);
        expect(player_count(&A, PAD_EVENT_HIT, first, 0), 1, "flam, first",
               first, n, rise);
        expect(player_count(&A, PAD_EVENT_HIT, second, 0), 1, "flam, second",
               second, n, rise);
        expect(player_count(&A, PAD_EVENT_HIT, -1, 0), 2, "flam", second, n,
               rise);
    }
}

/* A soft hit 60 ms after a hard one, while the sheet recovers, registers and
 * is still soft. */
static void test_soft_after_hard(void)
{
    static const double parts[] = {0, 0.05, 0.1, 0.15};
    for (int n = 0; n < 16 * PADS_COUNT; n++) {
        int pad = n % PADS_COUNT;
        player_init(&A, (uint64_t)(900 + n));
        A.s.sheet_part = parts[n / PADS_COUNT % 4];
        double at = 20 + sim_uniform(&A.s);
        sim_hit(&A.s, pad, at, 1, 1, 25);
        sim_hit(&A.s, pad, at + 60, A.s.touch[pad] + 0.1, 1, 40);
        player_run(&A, 1500);
        expect(player_count(&A, PAD_EVENT_HIT, -1, 0), 2, "soft after hard",
               pad, A.s.sheet_part, 0);
        int v = player_velocity(&A, pad, at + 60);
        if (v < 6 || v > 20) {
            fprintf(stderr, "soft after hard: velocity %d\n", v);
            ps_test_failures++;
        }
        player_all_released(&A);
    }
}

/* Again on a pad that is held: rising sharply counts, squeezing does not. */
static void test_hit_while_held(void)
{
    for (int n = 0; n < 4 * PADS_COUNT; n++) {
        int pad = n % PADS_COUNT;
        player_init(&A, (uint64_t)(1000 + n));
        /* Held at 0.3 throughout, struck again after easing off a little. */
        sim_hit(&A.s, pad, 20, 0.6, 1, 600)->hold = 0.5;
        sim_hit(&A.s, pad, 200, 0.4, RISES[n % 4], 30);
        sim_hit(&A.s, pad, 300, 0.4, RISES[n % 4], 30);
        player_run(&A, 1000);
        expect(player_count(&A, PAD_EVENT_HIT, -1, 0), 3, "hit while held",
               pad, RISES[n % 4], 0);
        expect(player_count(&A, PAD_EVENT_RELEASE, -1, 0), 1,
               "one release ends them", pad, RISES[n % 4], 0);

        /* Squeezing from 0.3 to 0.9 in 100 ms, and rocking. */
        double at = A.s.now + 20;
        sim_hit(&A.s, pad, at, 0.6, 1, 1000)->hold = 0.5;
        sim_hit(&A.s, pad, at + 200, 0.6, 100, 150);
        sim_hit(&A.s, pad, at + 500, 0.1, 40, 80);
        player_run(&A, 1500);
        expect(player_count(&A, PAD_EVENT_HIT, -1, at), 1, "squeezing", pad,
               0, 0);

        /* A finger resting lightly after the hit, and fidgeting. */
        at = A.s.now + 20;
        sim_hit(&A.s, pad, at, 0.3, 1, 600)->hold = 0.4;
        sim_hit(&A.s, pad, at + 200, 0.05, 8, 60);
        sim_hit(&A.s, pad, at + 400, 0.05, 8, 60);
        player_run(&A, 1000);
        expect(player_count(&A, PAD_EVENT_HIT, -1, at), 1, "fidgeting", pad,
               0, 0);
        player_all_released(&A);
    }
}

/* Struck hard, then held lightly: not let go early. */
static void test_light_hold(void)
{
    for (int pad = 0; pad < PADS_COUNT; pad++) {
        player_init(&A, (uint64_t)(1100 + pad));
        sim_hit(&A.s, pad, 20, 1, 1, 500)->hold = 0.12;
        player_run(&A, 1000);
        const sim_event *v = player_find(&A, PAD_EVENT_RELEASE, pad, 0);
        CHECK(v != NULL);
        if (v) {
            CHECK(v->ms > 515 && v->ms < 700);
        }
    }
}

/* Five minutes untouched: nothing at all. */
static void test_silence(void)
{
    player_init(&A, 1200);
    player_run(&A, 300e3);
    CHECK_EQ_I64(A.events, 0);
    /* and the threshold is above the noise */
    for (unsigned i = 0; i < PADS_COUNT; i++) {
        CHECK(pads_threshold(&A.p, i) >= 6 * 8);
    }
    /* also with full sensitivity, or hardly any noise when calibrated */
    pad_cal cal[PADS_COUNT];
    sim_calibration(&A.s, cal);
    for (int i = 0; i < PADS_COUNT; i++) {
        cal[i].sensitivity = 127;
        cal[i].noise = i % 2 ? 0 : 16 * 8;
    }
    pads_init(&A.p, cal);
    player_run(&A, 60e3);
    CHECK_EQ_I64(A.events, 0);
}

/* The resting level wanders by 300 counts in a minute, up and down. */
static void test_drift(void)
{
    player_init(&A, 1300);
    double start = A.s.rest[4];
    int v0, v1;
    sim_hit(&A.s, 4, 20, 0.3, 1, 30);
    player_run(&A, 1000);
    v0 = player_velocity(&A, 4, 0);
    for (int i = 0; i < 1200; i++) {
        for (int pad = 0; pad < PADS_COUNT; pad++) {
            A.s.rest[pad] += i < 600 ? 0.5 : -0.5;
        }
        player_run(&A, 100);
        if (i == 599) {
            CHECK_EQ_I64(A.events, 2 + player_count(&A, PAD_EVENT_PRESSURE,
                                                    -1, 0));
            double at = A.s.now + 10;
            sim_hit(&A.s, 4, at, 0.3, 1, 30);
            player_run(&A, 1000);
            v1 = player_velocity(&A, 4, at);
            CHECK(abs(v1 - v0) <= 6);
            CHECK_EQ_I64(player_count(&A, PAD_EVENT_RELEASE, 4, at), 1);
        }
    }
    CHECK(fabs(A.s.rest[4] - start) < 1);
    CHECK_EQ_I64(player_count(&A, PAD_EVENT_HIT, -1, 0), 2);
}

/* The resting level itself follows drift when idle, but only so far up, and not
 * a hand. */
static void test_resting_level(void)
{
    const pad_state *s = &A.p.pad[6];
    player_init(&A, 1350);
    player_run(&A, 3000);
    float start = s->rest;
    A.s.rest[6] += 60;
    player_run(&A, 60e3);
    CHECK(fabsf((s->rest - start) * 4096 - 60) < 10);
    A.s.rest[6] += 95; /* 155 above: still followed, up to 160 */
    player_run(&A, 60e3);
    CHECK((s->rest - start) * 4096 > 120);
    CHECK((s->rest - start) * 4096 < 165);
    A.s.rest[6] -= 155;
    player_run(&A, 60e3);
    CHECK(fabsf(s->rest - start) * 4096 < 5);

    A.s.lean[6] = A.s.touch[6] + 0.02; /* a hand: 300 counts or more */
    player_run(&A, 60e3);
    CHECK(fabsf(s->rest - start) * 4096 < 5);
    A.s.lean[6] = 0;
    player_run(&A, 1000);
    int events = A.events;
    for (int i = 0; i < 45; i++) { /* a light one, and then more and more */
        A.s.lean[6] = A.s.touch[6] + 0.001 * i;
        player_run(&A, 10e3);
    }
    CHECK_EQ_I64(A.events, events);
    CHECK((s->rest - start) * 4096 > 100);
    CHECK((s->rest - start) * 4096 < 170);
}

/* A hand resting on a pad for a minute does not make it deaf. */
static void test_resting_hand(void)
{
    static const double hands[] = {-0.01, 0.002, 0.01, 0.05, 0.2};
    for (int h = 0; h < COUNT(hands); h++) {
        player_init(&A, (uint64_t)(1400 + h));
        for (int i = 0; i < 200; i++) { /* laid down in 2 s */
            A.s.lean[6] = (A.s.touch[6] + hands[h]) * i / 200;
            player_run(&A, 10);
        }
        player_run(&A, 60e3);
        double at = A.s.now + 10;
        sim_hit(&A.s, 6, at, 0.15, 1, 30);
        player_run(&A, 500);
        expect(player_count(&A, PAD_EVENT_HIT, 6, at), 1, "under a hand", 6,
               hands[h], 0);
        int v = player_velocity(&A, 6, at);
        CHECK(v >= 14 && v <= 26);
        player_all_released(&A);
        for (int i = 200; i-- > 0;) { /* and taken off */
            A.s.lean[6] = (A.s.touch[6] + hands[h]) * i / 200;
            player_run(&A, 10);
        }
        player_run(&A, 1000);
        at = A.s.now + 10;
        sim_hit(&A.s, 6, at, 0.06, 1, 30);
        player_run(&A, 500);
        expect(player_count(&A, PAD_EVENT_HIT, 6, at), 1, "after a hand", 6,
               hands[h], 0);
        player_all_released(&A);
    }
}

/* Stuck, disconnected and loose pads: hardly any traffic, the rest plays. */
static void test_broken_pads(void)
{
    static const int fixed[] = {0, 1, 300, 2000, 3900, 4000, 4094, 4095};
    for (int f = 0; f < COUNT(fixed); f++) {
        player_init(&A, (uint64_t)(1500 + f));
        A.s.fixed[5] = fixed[f];
        player_run(&A, 1000);
        A.s.fixed[5] = -1;
        A.s.lean[9] = f / 7.0; /* leaned on, too */
        player_run(&A, 1000);
        A.s.fixed[5] = fixed[f];
        player_run(&A, 5000);
        CHECK(A.events <= 100);
        double at = A.s.now + 10;
        sim_hit(&A.s, 6, at, 0.08, 1, 30);
        player_run(&A, 500);
        expect(player_count(&A, PAD_EVENT_HIT, 6, at), 1, "beside a stuck pad",
               6, fixed[f], 0);
    }

    /* A hit after which the pad never comes back: let go after 30 s without
     * movement. Settling just at the limit of "movement" can start the time
     * once more. */
    player_init(&A, 1600);
    sim_hit(&A.s, 5, 20, 0.6, 1, 1e9)->hold = 0.5;
    player_run(&A, 29e3);
    CHECK_EQ_I64(player_count(&A, PAD_EVENT_RELEASE, 5, 0), 0);
    player_run(&A, 32e3);
    CHECK_EQ_I64(player_count(&A, PAD_EVENT_RELEASE, 5, 0), 1);
    player_run(&A, 60e3);
    CHECK_EQ_I64(player_count(&A, PAD_EVENT_HIT, -1, 0), 1);
    CHECK(A.events < 30);

    /* Held as long, but by a living finger: stays held. */
    player_init(&A, 1601);
    sim_hit(&A.s, 5, 20, 0.6, 1, 90e3)->hold = 0.5;
    for (int i = 0; i < 85; i++) {
        A.s.lean[5] = i % 10 < 5 ? 0 : 0.08;
        player_run(&A, 1000);
    }
    CHECK_EQ_I64(player_count(&A, PAD_EVENT_RELEASE, 5, 0), 0);
    A.s.lean[5] = 0;
    player_run(&A, 10e3);
    CHECK_EQ_I64(player_count(&A, PAD_EVENT_RELEASE, 5, 0), 1);

    /* A loose wire: anything from scan to scan, on all pads, for 10 s. The
     * rules in player_feed hold, and it ends with a release. */
    player_init(&A, 1602);
    uint16_t raw[PADS_COUNT];
    for (int n = 0; n < 20000; n++) {
        for (int i = 0; i < PADS_COUNT; i++) {
            raw[i] = sim_uniform(&A.s) < 0.5
                         ? (uint16_t)(sim_uniform(&A.s) < 0.5 ? 0 : 4095)
                         : (uint16_t)(sim_uniform(&A.s) * 65536);
        }
        player_feed(&A, raw);
    }
    player_run(&A, 1000);
    player_all_released(&A);
}

/* Pressure follows the finger, can be switched while held, ends with the
 * release. The 100 a second limit is a rule in player_feed. */
static void test_pressure(void)
{
    player_init(&A, 1700);
    sim_hit(&A.s, 10, 20, 0.5, 1, 3000)->hold = 0.4;
    for (int i = 0; i < 250; i++) {
        A.s.lean[10] = 0.3 - 0.3 * cos(i * 0.1);
        player_run(&A, 10);
    }
    int n = player_count(&A, PAD_EVENT_PRESSURE, 10, 0);
    CHECK(n > 150 && n <= 250);
    int lo = 127, hi = 0;
    for (int i = 0; i < A.events; i++) {
        if (A.log[i].e.type == PAD_EVENT_PRESSURE && A.log[i].ms > 200) {
            lo = A.log[i].e.value < lo ? A.log[i].e.value : lo;
            hi = A.log[i].e.value > hi ? A.log[i].e.value : hi;
        }
    }
    CHECK(lo >= 20 && lo <= 32); /* 0.2 */
    CHECK(hi >= 94 && hi <= 108); /* 0.8 */
    for (int i = 0; i < 100; i++) {
        A.s.lean[10] *= 0.9;
        player_run(&A, 10);
    }
    A.s.lean[10] = 0;
    player_run(&A, 1000);
    CHECK_EQ_I64(player_count(&A, PAD_EVENT_RELEASE, 10, 0), 1);

    /* Held still: noise alone sends next to nothing. */
    double at = A.s.now;
    sim_hit(&A.s, 10, at + 20, 0.5, 1, 5000);
    player_run(&A, 4000);
    CHECK(player_count(&A, PAD_EVENT_PRESSURE, 10, at + 200) <= 10);
    ps_msg_pad_settings m = {10, 64, PS_LINK_CURVE_LINEAR, 0, false};
    pads_settings(&A.p, &m);
    at = A.s.now;
    for (int i = 0; i < 20; i++) {
        A.s.lean[10] = 0.015 * i;
        player_run(&A, 10);
    }
    CHECK_EQ_I64(player_count(&A, PAD_EVENT_PRESSURE, 10, at), 0);
    m.pressure = true;
    pads_settings(&A.p, &m);
    player_run(&A, 200);
    CHECK(player_count(&A, PAD_EVENT_PRESSURE, 10, at) >= 1);
    A.s.lean[10] = 0;
    player_run(&A, 2000);
    CHECK_EQ_I64(player_count(&A, PAD_EVENT_RELEASE, 10, 0), 2);
    CHECK_EQ_I64(player_count(&A, PAD_EVENT_HIT, 10, 0), 2);
}

static int velocity_with(uint8_t sensitivity, uint8_t curve, uint8_t fixed,
                         double force)
{
    const ps_msg_pad_settings m = {3, sensitivity, curve, fixed, false};
    pads_settings(&A.p, &m);
    double at = A.s.now + 10;
    sim_hit(&A.s, 3, at, force, 1, 30);
    player_run(&A, 500);
    return player_velocity(&A, 3, at);
}

static void test_settings(void)
{
    player_init(&A, 1800);
    int linear = velocity_with(64, PS_LINK_CURVE_LINEAR, 0, 0.3);
    int soft = velocity_with(64, PS_LINK_CURVE_SOFT, 0, 0.3);
    int hard = velocity_with(64, PS_LINK_CURVE_HARD, 0, 0.3);
    CHECK(soft > linear + 15 && linear > hard + 15);
    CHECK_EQ_I64(velocity_with(64, PS_LINK_CURVE_SOFT, 0, 1.1), 127);
    CHECK_EQ_I64(velocity_with(64, PS_LINK_CURVE_HARD, 0, 1.1), 127);
    int more = velocity_with(96, PS_LINK_CURVE_LINEAR, 0, 0.3);
    int less = velocity_with(32, PS_LINK_CURVE_LINEAR, 0, 0.3);
    CHECK(abs(more - 2 * linear) <= 4 && abs(2 * less - linear) <= 4);
    CHECK_EQ_I64(velocity_with(64, PS_LINK_CURVE_LINEAR, 90, 0.08), 90);
    CHECK_EQ_I64(velocity_with(0, PS_LINK_CURVE_HARD, 1, 1), 1);
    CHECK(velocity_with(0, PS_LINK_CURVE_HARD, 0, 0.1) >= 1);
    CHECK(velocity_with(127, PS_LINK_CURVE_SOFT, 0, 0.06) >= 1);
    CHECK_EQ_I64(A.p.cal[3].sensitivity, 127);

    /* A pad number out of range changes nothing. */
    pads before = A.p;
    const ps_msg_pad_settings bad = {PADS_COUNT, 1, 1, 1, true};
    pads_settings(&A.p, &bad);
    CHECK(memcmp(&before, &A.p, sizeof before) == 0);

    /* Any change while held: no extra hit, no early release, one release. */
    double at = A.s.now + 10;
    sim_hit(&A.s, 3, at, 0.5, 1, 1000);
    for (int i = 0; i < 128; i++) {
        const ps_msg_pad_settings m = {3, (uint8_t)(i * 37 % 128),
                                       (uint8_t)(i % 3), (uint8_t)(i * 5 % 128),
                                       i % 2 == 0};
        player_run(&A, 6);
        pads_settings(&A.p, &m);
    }
    CHECK_EQ_I64(player_count(&A, PAD_EVENT_HIT, 3, at), 1);
    CHECK_EQ_I64(player_count(&A, PAD_EVENT_RELEASE, 3, at), 0);
    player_run(&A, 1000);
    CHECK_EQ_I64(player_count(&A, PAD_EVENT_HIT, 3, at), 1);
    CHECK_EQ_I64(player_count(&A, PAD_EVENT_RELEASE, 3, at), 1);
}

/* Switched on with a hand on the pads, or never calibrated. */
static void test_start(void)
{
    player_init(&A, 1900);
    for (int i = 0; i < PADS_COUNT; i++) {
        A.s.lean[i] = 0.3;
    }
    player_run(&A, 2000);
    CHECK_EQ_I64(A.events, 0);

    pad_cal cal[PADS_COUNT];
    player_init(&A, 1901);
    pads_cal_defaults(cal);
    pads_init(&A.p, cal);
    player_run(&A, 60e3);
    CHECK_EQ_I64(A.events, 0);
    for (int n = 0; n < 10 * PADS_COUNT; n++) {
        double force = 0.06 + 0.94 * (n % 10) / 9;
        double at = A.s.now + 10;
        sim_hit(&A.s, n % PADS_COUNT, at, force, 1, 30);
        player_run(&A, 400);
        /* Only calibrated pads are proof against crosstalk. */
        expect(player_count(&A, PAD_EVENT_HIT, n % PADS_COUNT, at), 1,
               "uncalibrated", n % PADS_COUNT, force, 0);
    }
    player_all_released(&A);

    /* Nonsense is replaced, pad by pad. */
    memset(cal, 0xFF, sizeof cal[0]);
    memset(&cal[1], 0, sizeof cal[1]);
    pads_init(&A.p, cal);
    pad_cal good[PADS_COUNT];
    pads_cal_defaults(good);
    CHECK_EQ_I64(A.p.cal[0].full, good[0].full);
    CHECK_EQ_I64(A.p.cal[0].sensitivity, good[0].sensitivity);
    CHECK_EQ_I64(A.p.cal[1].full, good[1].full);
}

/* Hits leave first even when other pads release and send pressure in the same
 * scan (the order itself is a rule in player_feed). */
static void test_order(void)
{
    player_init(&A, 2000);
    int mixed = 0;
    for (int n = 0; n < 1500; n++) {
        sim_hit(&A.s, (n * 7) % PADS_COUNT, 20 + n * 8 + sim_uniform(&A.s),
                sim_between(&A.s, 0.3, 1), sim_between(&A.s, 0.3, 3), 60);
    }
    player_run(&A, 1500 * 8 + 500);
    for (int i = 1; i < A.events; i++) {
        mixed += A.log[i].scan == A.log[i - 1].scan &&
                 A.log[i].e.type != A.log[i - 1].e.type;
    }
    CHECK(mixed > 20);
    CHECK_EQ_I64(player_count(&A, PAD_EVENT_HIT, -1, 0), 1500);
    player_all_released(&A);
}

int main(void)
{
    test_one_hit();
    test_velocity();
    test_repeatability();
    test_last_hit();
    test_fast_hits();
    test_all_at_once();
    test_crosstalk();
    test_crosstalk_early_and_late();
    test_glitch();
    test_crosstalk_of_slow_strikes();
    test_crosstalk_from_several();
    test_loud_and_soft();
    test_multiplexer_residue();
    test_rolls_and_flams();
    test_soft_after_hard();
    test_hit_while_held();
    test_light_hold();
    test_silence();
    test_drift();
    test_resting_level();
    test_resting_hand();
    test_broken_pads();
    test_pressure();
    test_settings();
    test_start();
    test_order();
    return TEST_RESULT();
}
