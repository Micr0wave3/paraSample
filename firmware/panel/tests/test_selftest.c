#include <string.h>

#include "selftest.h"
#include "test.h"

/* The panel with its built-in stand-in for the main board. */

static app a;
static ui u;
static spsc q;
static ui_item items[UI_QUEUE];
static selftest t;
static app_reading r;
static uint32_t half_ms, words[LEDS_COUNT];
static uint32_t buttons;

static void run(uint32_t ms)
{
    for (uint32_t i = 0; i < 2 * ms; i++) {
        uint32_t now = ++half_ms / 2;
        uint8_t frame[PS_LINK_FRAME_MAX + 1];
        ui_item item;
        r.controls.columns = (uint8_t)~(buttons >> (8 * r.controls.row));
        selftest_reading(&r);
        app_pads(&a, &r, now);
        app_controls(&a, &r, now);
        r.controls.row = (r.controls.row + 1) % 4;
        size_t n = app_send(&a, now, frame);
        selftest_take(&t, frame, n, now);
        selftest_run(&t, now);
        while (spsc_take(&q, &item)) {
            ui_take(&u, &item, now);
        }
        ui_leds(&u, now, words);
    }
}

static void start(void)
{
    pad_cal cal[PADS_COUNT];
    pads_cal_defaults(cal);
    memset(&r, 0, sizeof r);
    r.controls.enc_a = r.controls.enc_b = r.controls.enc_sw = true;
    r.cc_mv[1] = 1600;
    half_ms = 0;
    buttons = 0;
    spsc_init(&q, items, UI_QUEUE, sizeof items[0]);
    app_init(&a, cal, &q, 0, 1, 0);
    ui_init(&u);
    selftest_init(&t, &a);
    run(600);
}

static void line_is(int line, const char *text)
{
    if (strcmp(u.screen.text[8 + line], text) != 0) {
        fprintf(stderr, "line %d is \"%s\"\n", line, u.screen.text[8 + line]);
        CHECK(!"the line is as expected");
    }
}

/* words: green 31-24, red 23-16, blue 15-8 */
static bool is(int led, bool red, bool green, bool blue)
{
    return red == ((words[led] >> 16 & 0xFF) != 0) &&
           green == (words[led] >> 24 != 0) &&
           blue == ((words[led] >> 8 & 0xFF) != 0);
}

/* One turn by one detent: A and B change, one before the other. */
static void turn(bool up)
{
    r.controls.enc_a ^= up;
    r.controls.enc_b ^= !up;
    run(5);
    r.controls.enc_a ^= !up;
    r.controls.enc_b ^= up;
    run(100);
}

int main(void)
{
    start();
    CHECK(a.linked);
    CHECK(strcmp(u.screen.text[1], "RED") == 0);
    CHECK(strcmp(u.screen.text[0], "SELF TEST") == 0);
    line_is(3, "SELF TEST, 500 mA LIMIT");
    CHECK_EQ_I64(u.leds.power, PS_LINK_POWER_DEFAULT);
    for (int i = 0; i < LEDS_COUNT; i++) { /* 1/16 of each at most */
        CHECK((words[i] & 0xF0F0F000) == 0);
    }
    CHECK(is(0, false, false, true));
    CHECK(is(16, true, false, false) && is(17, false, true, false) &&
          is(48, false, true, false));

    r.pad[4] = 2600;
    run(100);
    CHECK(strncmp(u.screen.text[8], "PAD 5 VELOCITY ", 15) == 0);
    CHECK(is(4, true, true, true));
    r.pad[4] = 0;
    run(150);
    CHECK(is(4, true, false, false));

    buttons = 1u << 31;
    run(100);
    line_is(0, "BUTTON SW32");
    CHECK(is(48, true, true, true));
    buttons = 0;
    run(100);
    CHECK(is(48, false, true, false));

    r.controls.knob[1] = 4095;
    run(300);
    line_is(2, "KNOB 2 AT 127");

    for (int i = 0; i < 18; i++) {
        turn(true);
    }
    line_is(1, "ENCODER 18");
    CHECK(is(18, false, false, true) && is(0, true, false, false));
    for (int i = 0; i < 19; i++) {
        turn(false);
    }
    line_is(1, "ENCODER -1");
    CHECK(is(48, false, false, true));

    r.controls.enc_sw = false;
    run(100);
    CHECK(strcmp(u.screen.text[1], "WHITE") == 0);
    r.controls.enc_sw = true;
    run(3000);
    CHECK(a.linked);
    CHECK(strcmp(u.screen.text[1], "WHITE") == 0);
    CHECK_EQ_I64(a.rx.errors, 0);
    return TEST_RESULT();
}
