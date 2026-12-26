#include "strikes.h"

static float force(const strikes *s, uint16_t reading)
{
    float r = reading, rest = s->rest;
    return r / (4096.0f - r) - rest / (4096.0f - rest);
}

/* Where the force first passes `level`, in us, between two readings. */
static float passes(const strikes *s, float level)
{
    for (int i = 1; i < STRIKES_LENGTH; i++) {
        float a = force(s, s->curve[i - 1]), b = force(s, s->curve[i]);
        if (b >= level) {
            float part = b > a ? (level - a) / (b - a) : 0.0f;
            return ((float)(i - 1) + (part > 0.0f ? part : 0.0f)) * STRIKES_US;
        }
    }
    return 0.0f;
}

static void measure(strikes *s)
{
    s->peak = 0;
    for (int i = 0; i < STRIKES_LENGTH; i++) {
        if (s->curve[i] > s->peak) {
            s->peak = s->curve[i];
        }
    }
    float top = force(s, s->peak);
    s->rise_us = (uint32_t)(passes(s, 0.9f * top) - passes(s, 0.1f * top));
}

static void begin(strikes *s)
{
    s->rest = (uint16_t)(s->rest_16 / 16);
    for (int i = 0; i < STRIKES_BEFORE; i++) { /* the oldest is at `at` */
        s->curve[i] = s->ring[(s->at + i) % STRIKES_BEFORE];
    }
    s->have = STRIKES_BEFORE;
}

bool strikes_feed(strikes *s, uint16_t reading)
{
    if (reading > 4095) {
        reading = 4095;
    }
    if (!s->started) {
        s->started = true;
        s->rest_16 = reading * 16u;
        for (int i = 0; i < STRIKES_BEFORE; i++) {
            s->ring[i] = reading;
        }
    }
    if (s->have > 0) {
        s->curve[s->have++] = reading;
        if (s->have < STRIKES_LENGTH) {
            return false;
        }
        s->have = 0;
        s->quiet = 0;
        measure(s);
        return true;
    }
    s->ring[s->at] = reading;
    s->at = (uint8_t)((s->at + 1) % STRIKES_BEFORE);
    if (reading > s->rest_16 / 16 + STRIKES_START) {
        if (s->quiet == STRIKES_QUIET) {
            begin(s);
        } else {
            s->quiet = 0;
            s->rest_16 += 1; /* a pad that stays high: a count in 0.8 ms */
        }
        return false;
    }
    if (s->quiet < STRIKES_QUIET) {
        s->quiet++;
    }
    s->rest_16 = s->rest_16 - s->rest_16 / 256 + reading / 16u;
    return false;
}
