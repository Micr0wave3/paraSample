#include "leds.h"

#include <string.h>

/* Currents are counted in steps of one colour value: LEDS_CHANNEL_MA / 255. */
#define UNITS(ma) ((uint32_t)(ma) * 255 / LEDS_CHANNEL_MA)
#define ONE 65536u   /* a scale of 1 */
#define RISE_PER_MS 64 /* the scale recovers from 0 to 1 in 1.024 s */
#define FULL 256u    /* an effect's full brightness */

void leds_init(leds *l)
{
    memset(l, 0, sizeof *l);
    l->scale = ONE;
}

void leds_set(leds *l, const ps_msg_leds *m)
{
    if (m->count > PS_LINK_LEDS_PER_MSG || m->first + m->count > LEDS_COUNT) {
        return;
    }
    for (int i = 0; i < m->count; i++) {
        l->led[m->first + i] = m->led[i];
    }
}

void leds_set_power(leds *l, uint8_t level)
{
    l->power = level;
}

void leds_hit(leds *l, unsigned led, uint32_t now_ms)
{
    if (led < LEDS_COUNT) {
        l->flashing[led] = true;
        l->hit_ms[led] = now_ms;
    }
}

/* Whether the table stays within the budget at this scale, all LEDs counted as
 * on. A lit colour that the scale would put below 1 is shown at 1, and counted
 * so. */
static bool fits(const uint8_t c[LEDS_COUNT * 3], uint32_t scale,
                 uint32_t budget)
{
    uint32_t sum = 0;
    for (int i = 0; i < LEDS_COUNT * 3; i++) {
        uint32_t v = c[i] * scale;
        sum += v == 0 || v >= ONE ? v : ONE;
    }
    return sum <= budget * ONE;
}

/* The largest scale that fits, found by halving: the sum only grows with it.
 * A scale of 0 always fits, as there are fewer colours than steps. */
static uint32_t wanted_scale(const leds *l)
{
    uint8_t c[LEDS_COUNT * 3];
    for (int i = 0; i < LEDS_COUNT; i++) {
        ps_link_rgb888(l->led[i].colour, &c[3 * i], &c[3 * i + 1],
                       &c[3 * i + 2]);
    }
    bool weak = l->power != PS_LINK_POWER_1A5 && l->power != PS_LINK_POWER_3A;
    uint32_t budget = weak ? UNITS(LEDS_DEFAULT_COLOUR_MA)
                           : UNITS(LEDS_MAX_MA - LEDS_COUNT * LEDS_IDLE_MA);
    uint32_t most = weak ? ONE / LEDS_DEFAULT_CEILING : ONE;
    if (fits(c, most, budget)) {
        return most;
    }
    uint32_t low = 0, high = most; /* low fits, high does not */
    while (high - low > 1) {
        uint32_t middle = (low + high) / 2;
        if (fits(c, middle, budget)) {
            low = middle;
        } else {
            high = middle;
        }
    }
    return low;
}

/* How bright an LED's effect makes it now, of FULL. */
static uint32_t effect_level(leds *l, int i, uint32_t now_ms)
{
    switch (l->led[i].effect) {
    case PS_LINK_LED_BLINK:
        return now_ms % LEDS_BLINK_MS < LEDS_BLINK_MS / 2 ? FULL : 0;
    case PS_LINK_LED_PULSE: {
        uint32_t half = LEDS_PULSE_MS / 2, t = now_ms % LEDS_PULSE_MS;
        uint32_t up = t < half ? t : LEDS_PULSE_MS - 1 - t;
        return FULL / 8 + up * (FULL - FULL / 8) / (half - 1);
    }
    case PS_LINK_LED_FLASH_ON_HIT: {
        uint32_t age = now_ms - l->hit_ms[i];
        if (l->flashing[i] && age < LEDS_FLASH_MS) {
            return FULL - age * (FULL - LEDS_FLASH_REST) / LEDS_FLASH_MS;
        }
        l->flashing[i] = false;
        return LEDS_FLASH_REST;
    }
    default:
        return FULL;
    }
}

static uint32_t channel(uint32_t value, uint32_t level, uint32_t scale)
{
    if (value == 0 || level == 0) { /* dark, or blinked off */
        return 0;
    }
    uint32_t v = value * level / FULL * scale / ONE;
    return v ? v : 1;
}

void leds_render(leds *l, uint32_t now_ms, uint32_t out[LEDS_COUNT])
{
    uint32_t scale = wanted_scale(l);
    uint32_t passed = now_ms - l->scale_ms;
    uint32_t risen = l->scale + (passed < 1024 ? passed : 1024) * RISE_PER_MS;
    if (risen < scale) {
        scale = risen;
    }
    l->scale = scale;
    l->scale_ms = now_ms;

    for (int i = 0; i < LEDS_COUNT; i++) {
        uint8_t r, g, b;
        ps_link_rgb888(l->led[i].colour, &r, &g, &b);
        uint32_t level = effect_level(l, i, now_ms);
        out[i] = channel(g, level, scale) << 24 |
                 channel(r, level, scale) << 16 |
                 channel(b, level, scale) << 8;
    }
}
