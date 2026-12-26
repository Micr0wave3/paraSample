#include <math.h>
#include <string.h>

#include "strikes.h"
#include "test.h"

static strikes s;
static int count;
static uint32_t dice = 1;

/* force 1 is a reading of 3400; +- 6 counts of noise */
static uint16_t reading(double f, int rest)
{
    double c = f * 3400.0 / 696.0 + rest / (4096.0 - rest);
    dice = dice * 1664525u + 1013904223u;
    double r = 4096.0 * c / (1.0 + c) + (double)(dice >> 16) / 65536 * 12 - 6;
    return (uint16_t)(r < 0 ? 0 : r > 4095 ? 4095 : r);
}

static void wait(double ms, int rest)
{
    for (int i = 0; i < ms * 20; i++) {
        count += strikes_feed(&s, reading(0, rest));
    }
}

/* Rises in `ms`, as a line or half a cosine, holds, falls. */
static void strike(double ms, bool line, double f, int rest)
{
    for (int i = 0; i < 40 * 20; i++) {
        double t = i / 20.0, x = t < ms ? t / ms : 1;
        double y = line ? x : (1 - cos(x * 3.14159265)) / 2;
        y *= t > 30 ? 0 : t > 15 ? 0.3 : 1;
        count += strikes_feed(&s, reading(f * y, rest));
    }
}

static void test_rise_times(void)
{
    static const double times[] = {0.5, 1, 2, 3, 5, 8};
    for (int k = 0; k < 6; k++) {
        for (int line = 0; line < 2; line++) {
            for (int rest = 0; rest <= 300; rest += 150) {
                memset(&s, 0, sizeof s);
                count = 0;
                wait(50, rest);
                CHECK_EQ_I64(count, 0);
                strike(times[k], line, 0.5, rest);
                CHECK_EQ_I64(count, 1);
                double want = times[k] * 1000 * (line ? 0.8 : 0.59);
                CHECK(fabs(s.rise_us - want) < 60 + want * 0.06);
                CHECK(s.peak > 2700 && s.peak < 3000);
                CHECK(abs(s.rest - rest) < 20);
                CHECK(s.curve[0] < rest + 20); /* its beginning is there */
            }
        }
    }
}

static void test_one_record_each(void)
{
    memset(&s, 0, sizeof s);
    count = 0;
    for (int i = 0; i < 20; i++) {
        wait(60, 100);
        strike(2, false, 0.05 + 0.04 * i, 100);
    }
    CHECK_EQ_I64(count, 20);
}

/* A pad that stays high becomes the new rest, and strikes count again. */
static void test_stays_high(void)
{
    memset(&s, 0, sizeof s);
    wait(50, 0);
    wait(12000, 2000);
    count = 0;
    strike(2, true, 0.5, 2000);
    CHECK_EQ_I64(count, 1);
}

int main(void)
{
    test_rise_times();
    test_one_record_each();
    test_stays_high();
    return TEST_RESULT();
}
