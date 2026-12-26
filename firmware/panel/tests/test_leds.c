#include <string.h>

#include "leds.h"
#include "power.h"
#include "test.h"

static uint32_t out[LEDS_COUNT];

static unsigned red(uint32_t w) { return w >> 16 & 255; }
static unsigned green(uint32_t w) { return w >> 24; }
static unsigned blue(uint32_t w) { return w >> 8 & 255; }

/* Current of the colours of the last frame, mA. */
static double colour_ma(void)
{
    double sum = 0;
    for (int i = 0; i < LEDS_COUNT; i++) {
        CHECK_EQ_I64(out[i] & 255, 0);
        sum += red(out[i]) + green(out[i]) + blue(out[i]);
    }
    return sum * 12 / 255;
}

static void set(leds *l, unsigned led, uint8_t r, uint8_t g, uint8_t b,
                uint8_t effect)
{
    ps_msg_leds m = {.first = (uint8_t)led, .count = 1};
    m.led[0] = (ps_link_led){ps_link_rgb565(r, g, b), effect};
    leds_set(l, &m);
}

static void set_all(leds *l, uint8_t r, uint8_t g, uint8_t b, uint8_t effect)
{
    for (unsigned i = 0; i < LEDS_COUNT; i++) {
        set(l, i, r, g, b, effect);
    }
}

static void test_order_of_bytes_and_leds(void)
{
    leds l;
    leds_init(&l);
    leds_set_power(&l, PS_LINK_POWER_3A);
    set(&l, 0, 255, 0, 0, PS_LINK_LED_STEADY);
    set(&l, 17, 0, 255, 0, PS_LINK_LED_STEADY);
    set(&l, 48, 0, 0, 255, PS_LINK_LED_STEADY);
    leds_render(&l, 5000, out);
    CHECK_EQ_I64(out[0], 0x00FF0000u);
    CHECK_EQ_I64(out[17], 0xFF000000u);
    CHECK_EQ_I64(out[48], 0x0000FF00u);
    CHECK_EQ_I64(out[1], 0);
    /* a block in the middle of the chain */
    ps_msg_leds m = {.first = 20, .count = 3};
    for (int i = 0; i < 3; i++) {
        m.led[i] = (ps_link_led){0xFFFF, PS_LINK_LED_STEADY};
    }
    leds_set(&l, &m);
    leds_render(&l, 5000, out);
    CHECK_EQ_I64(out[19], 0);
    CHECK_EQ_I64(out[20], 0xFFFFFF00u);
    CHECK_EQ_I64(out[22], 0xFFFFFF00u);
    CHECK_EQ_I64(out[23], 0);
    /* a block that does not fit is ignored */
    m.first = 47;
    leds_set(&l, &m);
    leds_render(&l, 5000, out);
    CHECK_EQ_I64(out[47], 0);
}

static void test_start_is_dark(void)
{
    leds l;
    leds_init(&l);
    memset(out, 0xAA, sizeof out);
    leds_render(&l, 123456, out);
    for (int i = 0; i < LEDS_COUNT; i++) {
        CHECK_EQ_I64(out[i], 0);
    }
    CHECK_EQ_I64(l.power, PS_LINK_POWER_DEFAULT);
}

/* For any table, effects, hits, power level and time: never more than the
 * limit, idle current included. */
static void test_limit(void)
{
    uint64_t x = 0x9E3779B97F4A7C15u;
    leds l;
    leds_init(&l);
    uint32_t now = 0xFFFFF000u; /* the clock wraps during the test */
    for (int n = 0; n < 20000; n++) {
        x ^= x << 13;
        x ^= x >> 7;
        x ^= x << 17;
        unsigned what = (unsigned)(x % 16);
        if (what == 0) {
            leds_set_power(&l, (uint8_t)(x >> 8) % 3);
        } else if (what == 1) {
            set_all(&l, 255, 255, 255, (uint8_t)(x >> 8) % 4);
        } else if (what == 2) {
            set_all(&l, 0, 0, 0, 0);
        } else if (what < 6) {
            leds_hit(&l, (unsigned)(x >> 8) % 60, now);
        } else {
            for (int k = (int)(x >> 40) % 8; k >= 0; k--) {
                unsigned led = (unsigned)(x >> (8 + k)) % LEDS_COUNT;
                set(&l, led, x >> 16 & 1 ? 255 : (uint8_t)(x >> 24),
                    (uint8_t)(x >> 32), (uint8_t)(x >> 48),
                    (uint8_t)(x >> 56) % 4);
            }
        }
        now += (uint32_t)(x >> 33) % 300;
        leds_render(&l, now, out);
        double limit = l.power == PS_LINK_POWER_DEFAULT ? 11 : 400 - 49;
        CHECK(colour_ma() <= limit);
    }
}

/* At the limit all LEDs are scaled alike, and almost all of it is used. */
static void test_colours_stay(void)
{
    leds l;
    leds_init(&l);
    leds_set_power(&l, PS_LINK_POWER_1A5);
    set_all(&l, 255, 128, 0, PS_LINK_LED_STEADY);
    leds_render(&l, 5000, out);
    CHECK(colour_ma() > 330 && colour_ma() <= 351);
    uint8_t r, g, b;
    ps_link_rgb888(ps_link_rgb565(255, 128, 0), &r, &g, &b);
    for (int i = 0; i < LEDS_COUNT; i++) {
        CHECK_EQ_I64(out[i], out[0]);
        int off = (int)(green(out[i]) * r) - (int)(red(out[i]) * g);
        CHECK(off <= 255 && off >= -255);
        CHECK_EQ_I64(blue(out[i]), 0);
    }
}

/* A default source allows 233 steps of one colour together. Whole steps can
 * only follow the mix roughly: green of orange is 0.51 of red, and 0.3 to 0.7
 * passes. Four fifths of the steps are used. */
static void test_colours_stay_on_weak_source(void)
{
    static const int counts[] = {24, 49};
    for (int k = 0; k < 2; k++) {
        leds l;
        leds_init(&l);
        for (int i = 0; i < counts[k]; i++) {
            set(&l, (unsigned)i, 255, 128, 0, PS_LINK_LED_STEADY);
        }
        leds_render(&l, 5000, out);
        unsigned r = red(out[0]), g = green(out[0]);
        CHECK(g * 10 >= r * 3 && g * 10 <= r * 7);
        CHECK_EQ_I64(blue(out[0]), 0);
        CHECK(colour_ma() <= 11);
        CHECK(colour_ma() >= 0.8 * 11);
    }
    /* one LED more dims the others by two steps at most */
    leds l;
    leds_init(&l);
    unsigned last = 255;
    for (unsigned n = 0; n < LEDS_COUNT; n++) {
        set(&l, n, 255, 128, 0, PS_LINK_LED_STEADY);
        leds_render(&l, 5000 + n, out);
        CHECK(red(out[0]) <= last);
        CHECK(n == 0 || red(out[0]) + 2 >= last);
        last = red(out[0]);
    }
}

/* Random tables, from nearly dark to full, at every power level. */
static void test_limit_of_random_tables(void)
{
    uint64_t x = 0x2545F4914F6CDD1Du;
    for (int n = 0; n < 6000; n++) {
        leds l;
        leds_init(&l);
        leds_set_power(&l, (uint8_t)(n % 3));
        for (unsigned i = 0; i < LEDS_COUNT; i++) {
            x ^= x << 13;
            x ^= x >> 7;
            x ^= x << 17;
            /* how many LEDs are lit, and how brightly, differs by table */
            if ((int)(x % 8) > n / 3 % 8) {
                continue;
            }
            int dim = n / 24 % 8;
            set(&l, i, (uint8_t)((x >> 8 & 255) >> dim),
                (uint8_t)((x >> 16 & 255) >> dim),
                (uint8_t)((x >> 24 & 255) >> (x >> 32 & 7)),
                (uint8_t)(x >> 40) % 4);
        }
        leds_render(&l, 5000 + (uint32_t)(x >> 44) % 2048, out);
        CHECK(colour_ma() <= (n % 3 ? 400 - 49 : 11));
    }
}

/* What is lit stays lit at every point of a pulse and of a flash's fade, also
 * the dimmest colour there is. */
static void test_dimmest_colour_stays_lit(void)
{
    for (int power_level_ = 0; power_level_ < 3; power_level_++) {
        leds l;
        leds_init(&l);
        leds_set_power(&l, (uint8_t)power_level_);
        set(&l, 0, 8, 4, 8, PS_LINK_LED_PULSE);
        set(&l, 1, 8, 4, 8, PS_LINK_LED_FLASH_ON_HIT);
        int dark = 0;
        for (uint32_t t = 0; t < 1024; t++) {
            leds_render(&l, t, out);
            for (int i = 0; i < 2; i++) {
                dark += !red(out[i]) || !green(out[i]) || !blue(out[i]);
            }
        }
        CHECK_EQ_I64(dark, 0);
    }
}

/* A normal page is not dimmed at all. */
static void test_normal_page(void)
{
    leds l;
    leds_init(&l);
    leds_set_power(&l, PS_LINK_POWER_1A5);
    set_all(&l, 0, 0, 0, 0);
    for (unsigned i = 0; i < 8; i++) {
        set(&l, i, 255, 255, 255, PS_LINK_LED_STEADY);
    }
    leds_render(&l, 5000, out);
    CHECK_EQ_I64(out[0], 0xFFFFFF00u);
}

/* On a default source the LEDs are at minimum, but what is lit can be seen. */
static void test_weak_source(void)
{
    leds l;
    leds_init(&l);
    set(&l, 3, 255, 255, 255, PS_LINK_LED_STEADY);
    leds_render(&l, 5000, out);
    CHECK(red(out[3]) >= 1 && red(out[3]) <= 16);
    CHECK(green(out[3]) >= 1 && blue(out[3]) >= 1);
    set_all(&l, 255, 255, 255, PS_LINK_LED_STEADY);
    leds_render(&l, 5000, out);
    CHECK(colour_ma() <= 11);
    for (int i = 0; i < LEDS_COUNT; i++) {
        CHECK(red(out[i]) >= 1 && green(out[i]) >= 1 && blue(out[i]) >= 1);
    }
    /* dim colours too */
    set_all(&l, 16, 16, 16, PS_LINK_LED_STEADY);
    leds_render(&l, 5000, out);
    for (int i = 0; i < LEDS_COUNT; i++) {
        CHECK(red(out[i]) >= 1);
    }
    /* idle, the real figure from the panel's README, and colours: 40 mA */
    CHECK(29 + colour_ma() <= 40);
}

/* Blinking, pulsing and flashing LEDs do not make the others pump, and one
 * that is lit at the limit dims the rest only a little. */
static void test_no_pumping(void)
{
    leds l;
    leds_init(&l);
    leds_set_power(&l, PS_LINK_POWER_3A);
    for (unsigned i = 0; i < 20; i++) {
        set(&l, i, 255, 255, 255, PS_LINK_LED_STEADY);
    }
    set(&l, 30, 255, 255, 255, PS_LINK_LED_BLINK);
    set(&l, 31, 255, 255, 255, PS_LINK_LED_PULSE);
    set(&l, 32, 255, 255, 255, PS_LINK_LED_FLASH_ON_HIT);
    leds_render(&l, 5000, out);
    uint32_t steady = out[0];
    CHECK(red(steady) < 255);
    for (uint32_t t = 5000; t < 8000; t += 7) {
        if (t % 77 == 0) {
            leds_hit(&l, 32, t);
        }
        leds_render(&l, t, out);
        CHECK_EQ_I64(out[0], steady);
    }
    set(&l, 33, 255, 255, 255, PS_LINK_LED_STEADY);
    leds_render(&l, 8000, out);
    CHECK(red(out[0]) < red(steady));
    CHECK(red(out[0]) * 100 > red(steady) * 90);
    /* and it comes back gently */
    unsigned last = red(out[0]), most_step = 0;
    set(&l, 33, 0, 0, 0, PS_LINK_LED_STEADY);
    set(&l, 30, 0, 0, 0, PS_LINK_LED_STEADY);
    set_all(&l, 0, 0, 0, 0);
    set(&l, 0, 255, 255, 255, PS_LINK_LED_STEADY);
    for (uint32_t t = 8000; t <= 9100; t += 10) {
        leds_render(&l, t, out);
        CHECK(red(out[0]) + 1 >= last);
        most_step = red(out[0]) - last > most_step ? red(out[0]) - last
                                                   : most_step;
        last = red(out[0]);
    }
    CHECK_EQ_I64(last, 255);
    CHECK(most_step <= 4);
}

static void test_blink_and_pulse(void)
{
    leds l;
    leds_init(&l);
    leds_set_power(&l, PS_LINK_POWER_3A);
    set(&l, 0, 0, 0, 255, PS_LINK_LED_BLINK);
    set(&l, 1, 0, 0, 255, PS_LINK_LED_PULSE);
    /* the same after a day, however often it was drawn, and across the wrap
     * of the clock */
    static const uint32_t starts[] = {0, 86400u * 1024u, 0xFFFFFC00u};
    for (int s = 0; s < 3; s++) {
        unsigned least = 255, most = 0, last = 0;
        for (uint32_t t = 0; t < 2048; t++) {
            leds_render(&l, starts[s] + t, out);
            CHECK_EQ_I64(out[0], t % 512 < 256 ? 0x0000FF00u : 0);
            unsigned v = blue(out[1]);
            least = v < least ? v : least;
            most = v > most ? v : most;
            if (t > 0) {
                CHECK(v <= last + 2 && last <= v + 2); /* smooth */
            }
            last = v;
        }
        CHECK(least >= 28 && least <= 34);
        CHECK(most >= 253);
    }
}

static void test_flash_on_hit(void)
{
    leds l;
    leds_init(&l);
    leds_set_power(&l, PS_LINK_POWER_3A);
    set(&l, 2, 255, 0, 0, PS_LINK_LED_FLASH_ON_HIT);
    set(&l, 4, 255, 0, 0, PS_LINK_LED_STEADY);
    leds_render(&l, 1000, out);
    unsigned rest = red(out[2]);
    CHECK(rest >= 60 && rest <= 68);
    leds_hit(&l, 2, 1000);
    leds_hit(&l, 4, 1000);
    leds_render(&l, 1000, out);
    CHECK_EQ_I64(red(out[2]), 255);
    CHECK_EQ_I64(red(out[4]), 255);
    leds_render(&l, 1128, out);
    CHECK(red(out[2]) > rest + 60 && red(out[2]) < 200);
    leds_render(&l, 1256, out);
    CHECK_EQ_I64(red(out[2]), rest);
    /* an old hit does not come back when the clock has gone round */
    leds_render(&l, 1001, out);
    CHECK_EQ_I64(red(out[2]), rest);
    leds_hit(&l, 200, 1000); /* no such LED */
}

static void test_power_level(void)
{
    static const struct {
        uint16_t mv;
        uint8_t level;
    } cases[] = {
        {0, 0}, {410, 0}, {659, 0}, {660, 1}, {920, 1}, {1229, 1},
        {1230, 2}, {1680, 2}, {2180, 2}, {3300, 0},
    };
    for (int i = 0; i < 10; i++) {
        CHECK_EQ_I64(power_level(cases[i].mv, 0), cases[i].level);
        CHECK_EQ_I64(power_level(0, cases[i].mv), cases[i].level);
    }
    CHECK_EQ_I64(power_level(3300, 920), 1); /* the cable's supply */
}

static int changes;

static uint8_t feed(power *p, uint32_t *now, uint16_t mv, int ms)
{
    uint8_t level = p->level;
    for (int i = 0; i < ms; i++) {
        uint8_t next = power_update(p, 0, mv, (*now)++);
        changes += next != level;
        level = next;
    }
    return level;
}

static void test_power_update(void)
{
    power p = {0};
    uint32_t now = 0xFFFFFF00u;
    CHECK_EQ_I64(feed(&p, &now, 0, 100), 0);
    CHECK_EQ_I64(feed(&p, &now, 1680, 99), 0); /* not at once */
    CHECK_EQ_I64(feed(&p, &now, 1680, 5), 2);
    /* messages on the CC line */
    for (int i = 0; i < 100; i++) {
        feed(&p, &now, 100, 2);
        feed(&p, &now, 1680, 20);
    }
    CHECK_EQ_I64(p.level, 2);
    CHECK_EQ_I64(feed(&p, &now, 920, 15), 1); /* down soon */
    CHECK_EQ_I64(feed(&p, &now, 0, 15), 0);   /* unplugged */
    /* noise around each limit changes nothing, or once */
    static const int limits[] = {660, 1230};
    for (int k = 0; k < 2; k++) {
        for (int near = -15; near <= 15; near += 15) {
            power q = {0};
            uint32_t t = 0;
            feed(&q, &t, (uint16_t)(k ? 920 : 410), 300);
            changes = 0;
            for (int i = 0; i < 3000; i++) {
                feed(&q, &t,
                     (uint16_t)(limits[k] + near + (i * 7 % 29) - 14), 1);
            }
            CHECK(changes == 0);
        }
    }
    /* and a source clearly past a limit is seen */
    power q = {0};
    uint32_t t = 0;
    CHECK_EQ_I64(feed(&q, &t, 700, 300), 1);
    CHECK_EQ_I64(feed(&q, &t, 1270, 300), 2);
    CHECK_EQ_I64(feed(&q, &t, 1190, 300), 1);
    CHECK_EQ_I64(feed(&q, &t, 620, 300), 0);
}

int main(void)
{
    test_order_of_bytes_and_leds();
    test_start_is_dark();
    test_limit();
    test_colours_stay();
    test_colours_stay_on_weak_source();
    test_limit_of_random_tables();
    test_dimmest_colour_stays_lit();
    test_normal_page();
    test_weak_source();
    test_no_pumping();
    test_blink_and_pulse();
    test_flash_on_hit();
    test_power_level();
    test_power_update();
    return TEST_RESULT();
}
