/* How hard: velocity, and the record of the last hit. */
#include "pad_sim.h"

/* Too big for the stack. */
static player A;

#define COUNT(a) ((int)(sizeof(a) / sizeof(a)[0]))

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

int main(void)
{
    test_velocity();
    test_repeatability();
    test_last_hit();
    return TEST_RESULT();
}
