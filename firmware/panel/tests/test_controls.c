#include <math.h>
#include <string.h>

#include "controls.h"
#include "test.h"

#define CALLS_PER_MS 2

/* The panel as the test moves it, and what has been reported. */
typedef struct {
    controls c;
    controls_input in;
    uint32_t keys;          /* bit n: button n is closed */
    int knob[CONTROLS_KNOBS];
    int noise;              /* peak, counts, added to every knob reading */
    uint64_t random;
    uint32_t call;
    int downs[32], ups[32];
    int button_events, knob_events, encoder_events;
    uint32_t reported;      /* buttons down, going by the events */
    int knob_seen[CONTROLS_KNOBS];
    uint32_t last_press_call;
    uint16_t position;
    bool pushed;
    int steps_up, steps_down;
} bench;

static unsigned chance(bench *b, unsigned n)
{
    b->random ^= b->random << 13;
    b->random ^= b->random >> 7;
    b->random ^= b->random << 17;
    return (unsigned)((b->random >> 20) % n);
}

static void bench_init(bench *b)
{
    memset(b, 0, sizeof *b);
    controls_init(&b->c);
    b->random = 0x9E3779B97F4A7C15u;
    b->in.enc_a = b->in.enc_b = b->in.enc_sw = true;
    for (int i = 0; i < CONTROLS_KNOBS; i++) {
        b->knob[i] = 2000;
        b->knob_seen[i] = -1;
    }
}

static void bench_call(bench *b)
{
    control_event out[CONTROLS_EVENTS_MAX];
    b->in.row = (uint8_t)(b->call % CONTROLS_ROWS);
    b->in.columns = (uint8_t)~(b->keys >> (8 * b->in.row));
    for (int i = 0; i < CONTROLS_KNOBS; i++) {
        int v = b->knob[i];
        if (b->noise) {
            v += (int)chance(b, (unsigned)(2 * b->noise + 1)) - b->noise;
        }
        b->in.knob[i] = (uint16_t)(v < 0 ? 0 : v > 4095 ? 4095 : v);
    }
    int n = controls_scan(&b->c, &b->in, out);
    CHECK(n >= 0 && n <= CONTROLS_EVENTS_MAX);
    for (int i = 0; i < n; i++) {
        if (out[i].type == PS_LINK_BUTTON) {
            unsigned k = out[i].m.button.button;
            CHECK(k < 32);
            /* Every press and release alternate. */
            CHECK(out[i].m.button.down != !!(b->reported >> k & 1u));
            b->reported ^= 1u << k;
            if (out[i].m.button.down) {
                b->downs[k]++;
                b->last_press_call = b->call;
            } else {
                b->ups[k]++;
            }
            b->button_events++;
        } else if (out[i].type == PS_LINK_KNOB) {
            CHECK(out[i].m.knob.knob < CONTROLS_KNOBS);
            CHECK(out[i].m.knob.value <= 127);
            CHECK(out[i].m.knob.value != b->knob_seen[out[i].m.knob.knob]);
            b->knob_seen[out[i].m.knob.knob] = out[i].m.knob.value;
            b->knob_events++;
        } else {
            CHECK_EQ_I64(out[i].type, PS_LINK_ENCODER);
            int step = (int16_t)(out[i].m.encoder.position - b->position);
            CHECK(step >= -1 && step <= 1);
            b->steps_up += step > 0;
            b->steps_down += step < 0;
            b->position = out[i].m.encoder.position;
            b->pushed = out[i].m.encoder.pushed;
            b->encoder_events++;
        }
    }
    b->call++;
}

static void run(bench *b, int ms)
{
    for (int i = 0; i < ms * CALLS_PER_MS; i++) {
        bench_call(b);
    }
}

/* ---- buttons ----------------------------------------------------------- */

/* A press is reported at the first reading of its row, a release once no
 * reading has shown it for 5 ms: 4.5 to 6.5 ms after the contact opened. */
static void test_press_and_release_times(void)
{
    for (int k = 0; k < 32; k++) {
        for (int phase = 0; phase < 4; phase++) {
            bench b;
            bench_init(&b);
            run(&b, 10);
            for (int i = 0; i < phase; i++) {
                bench_call(&b);
            }
            uint32_t at = b.call;
            b.keys = 1u << k;
            run(&b, 30);
            CHECK_EQ_I64(b.downs[k], 1);
            CHECK(b.last_press_call - at < CONTROLS_ROWS);
            CHECK_EQ_I64(b.c.down, 1u << k);
            b.keys = 0;
            at = b.call;
            while (!b.ups[k] && b.call - at < 40) {
                bench_call(&b);
            }
            CHECK(b.call - at >= 9 && b.call - at <= 13);
            CHECK_EQ_I64(b.button_events, 2);
        }
    }
}

/* Contacts that bounce for 4 ms on the way down and up give one press and one
 * release. */
static void test_bounce(void)
{
    bench b;
    bench_init(&b);
    for (int n = 0; n < 400; n++) {
        int k = n % 32;
        for (int i = 0; i < 4 * CALLS_PER_MS; i++) {
            /* the first contact is a closing one */
            b.keys = i == 0 || chance(&b, 2) ? 1u << k : 0;
            bench_call(&b);
        }
        b.keys = 1u << k;
        run(&b, 10 + (int)chance(&b, 20));
        for (int i = 0; i < 4 * CALLS_PER_MS; i++) {
            b.keys = chance(&b, 2) ? 1u << k : 0;
            bench_call(&b);
        }
        b.keys = 0;
        run(&b, 20);
        CHECK_EQ_I64(b.button_events, 2 * (n + 1));
    }
}

static void test_all_held(void)
{
    bench b;
    bench_init(&b);
    b.keys = 0xFFFFFFFFu;
    run(&b, 20);
    CHECK_EQ_I64(b.c.down, 0xFFFFFFFFu);
    CHECK_EQ_I64(b.reported, 0xFFFFFFFFu);
    CHECK_EQ_I64(b.button_events, 32);
    b.keys = ~(1u << 13);
    run(&b, 20);
    CHECK_EQ_I64(b.c.down, ~(1u << 13));
    CHECK_EQ_I64(b.button_events, 33);
    b.keys = 0;
    run(&b, 20);
    CHECK_EQ_I64(b.c.down, 0);
    CHECK_EQ_I64(b.button_events, 64);
}

/* Fast double presses, at any timing, never leave a button stuck. */
static void test_double_press(void)
{
    bench b;
    bench_init(&b);
    for (int n = 0; n < 500; n++) {
        for (int press = 0; press < 2; press++) {
            b.keys = 1u << 5;
            for (int i = 8 + (int)chance(&b, 40); i > 0; i--) {
                bench_call(&b);
            }
            b.keys = 0;
            for (int i = (int)chance(&b, 40); i > 0; i--) {
                bench_call(&b);
            }
        }
        run(&b, 20);
        CHECK_EQ_I64(b.c.down, 0);
        CHECK_EQ_I64(b.reported, 0);
    }
    /* Two presses with 8 ms between them are two. */
    int before = b.downs[5];
    for (int press = 0; press < 2; press++) {
        b.keys = 1u << 5;
        run(&b, 15);
        b.keys = 0;
        run(&b, 8);
    }
    CHECK_EQ_I64(b.downs[5] - before, 2);
}

/* ---- knobs -------------------------------------------------------------- */

/* A knob nobody touches is silent, wherever it stands, with peaks of three
 * times 8 counts of noise. */
static void test_knobs_at_rest(void)
{
    for (int at = 0; at <= 4095; at += 3) {
        bench b;
        bench_init(&b);
        b.noise = 8 * 3;
        b.random += (uint64_t)at;
        for (int i = 0; i < CONTROLS_KNOBS; i++) {
            b.knob[i] = at;
        }
        run(&b, 300);
        CHECK_EQ_I64(b.knob_events, 0);
    }
}

/* After a small turn a knob may still take its one step a little late, but it
 * never flickers between two values. */
static void test_knob_does_not_flicker(void)
{
    bench b;
    bench_init(&b);
    b.noise = 8 * 3;
    b.knob[0] = 0;
    run(&b, 100);
    for (int at = 0; at <= 4095; at += 2) {
        b.knob[0] = at;
        run(&b, 40);
        int before = b.knob_events;
        run(&b, 200);
        CHECK(b.knob_events - before <= 1);
    }
    /* rising all the way, and no value twice */
    CHECK_EQ_I64(b.knob_events, 127);
}

static void test_knob_range(void)
{
    bench b;
    bench_init(&b);
    b.noise = 8;
    run(&b, 100);
    for (int i = 0; i < CONTROLS_KNOBS; i++) {
        b.knob[i] = 30; /* a pot that does not quite reach the end */
        run(&b, 100);
        CHECK_EQ_I64(b.knob_seen[i], 0);
        CHECK_EQ_I64(b.c.knob_value[i], 0);
        b.knob[i] = 4065;
        run(&b, 100);
        CHECK_EQ_I64(b.knob_seen[i], 127);
        CHECK_EQ_I64(b.c.knob_value[i], 127);
    }
}

/* A slow turn reports every value once, in order, and ends where it is. */
static void test_knob_turn(void)
{
    bench b;
    bench_init(&b);
    b.noise = 8;
    b.knob[0] = 0;
    run(&b, 100);
    CHECK_EQ_I64(b.c.knob_value[0], 0);
    CHECK_EQ_I64(b.knob_events, 0); /* the start is no movement */
    for (int at = 0; at <= 4095; at++) {
        b.knob[0] = at;
        run(&b, 2);
    }
    run(&b, 100);
    CHECK_EQ_I64(b.knob_events, 127);
    for (int at = 4095; at >= 0; at--) {
        b.knob[0] = at;
        run(&b, 2);
    }
    run(&b, 100);
    CHECK_EQ_I64(b.knob_events, 254);
    CHECK_EQ_I64(b.knob_seen[0], 0);
}

/* ---- encoder ------------------------------------------------------------ */

/* The shaft, in quarters of the phases' period; a click is two of them. A is
 * low in quarters 1 and 2, B in 2 and 3, so A changes first going up. */
static void set_phases(bench *b, int quarter)
{
    int q = quarter & 3;
    b->in.enc_a = !(q == 1 || q == 2);
    b->in.enc_b = !(q == 2 || q == 3);
}

/* Moves one quarter, with contacts bouncing for up to `bounce` calls. */
static void quarter_step(bench *b, int *q, int dir, int calls, int bounce)
{
    bool a = b->in.enc_a, old_b = b->in.enc_b;
    *q += dir;
    set_phases(b, *q);
    bool new_a = b->in.enc_a, new_b = b->in.enc_b;
    for (int i = 0; i < calls; i++) {
        bool noisy = i > 0 && i < bounce && chance(b, 2);
        b->in.enc_a = noisy ? a : new_a;
        b->in.enc_b = noisy ? old_b : new_b;
        bench_call(b);
    }
}

/* Turns `clicks` detents of two quarters each. rest is where the shaft stands
 * at a click: 0, both phases change between clicks; 1, only A does, and the
 * shaft stands where B changes, so B chatters there. */
static void turn(bench *b, int *q, int clicks, int click_ms, int rest)
{
    int dir = clicks > 0 ? 1 : -1;
    for (int n = 0; n < clicks * dir; n++) {
        for (int h = 0; h < 2; h++) {
            quarter_step(b, q, dir, click_ms * CALLS_PER_MS / 2, 6);
        }
        if (rest) {
            bool level = b->in.enc_b;
            for (int i = 0; i < click_ms * CALLS_PER_MS; i++) {
                b->in.enc_b = chance(b, 8) ? !level : level;
                bench_call(b);
            }
            b->in.enc_b = level;
        }
    }
}

static void test_encoder(void)
{
    for (int rest = 0; rest < 2; rest++) {
        /* 20 clicks a second, a fast spin and a slow turn */
        static const int speeds[] = {50, 10, 200};
        for (int speed = 0; speed < 3; speed++) {
            int click_ms = speeds[speed];
            bench b;
            bench_init(&b);
            int q = rest;
            set_phases(&b, q);
            run(&b, 20);
            static const int turns[] = {30, -30, 1, -1, 1, 1, -5, 4};
            int sum = 0, up = 0, down = 0;
            for (int i = 0; i < 8; i++) {
                turn(&b, &q, turns[i], click_ms, rest);
                run(&b, 30);
                sum += turns[i];
                up += turns[i] > 0 ? turns[i] : 0;
                down += turns[i] < 0 ? -turns[i] : 0;
                CHECK_EQ_I64(b.position, (uint16_t)sum);
            }
            CHECK_EQ_I64(b.steps_up, up);
            CHECK_EQ_I64(b.steps_down, down);
            CHECK_EQ_I64(b.c.position, (uint16_t)sum);
        }
    }
}

/* Phase B chattering while the knob rests on a click counts nothing, and
 * neither does phase A trembling for less than the filter time. */
static void test_encoder_at_rest(void)
{
    bench b;
    bench_init(&b);
    run(&b, 10);
    for (int i = 0; i < 4000; i++) {
        b.in.enc_b = chance(&b, 2);
        b.in.enc_a = i % 4 != 0;
        bench_call(&b);
    }
    CHECK_EQ_I64(b.encoder_events, 0);
}

/* A state missed (both phases changed between two readings) still counts, in
 * the direction of the clicks before. */
static void test_encoder_missed_state(void)
{
    for (int dir = -1; dir <= 1; dir += 2) {
        bench b;
        bench_init(&b);
        run(&b, 10);
        int q = 0;
        for (int i = 0; i < 4; i++) {
            quarter_step(&b, &q, dir, 40, 0);
        }
        CHECK_EQ_I64((int16_t)b.position, 2 * dir);
        q += 2 * dir;
        set_phases(&b, q);
        run(&b, 20);
        CHECK_EQ_I64((int16_t)b.position, 3 * dir);
        for (int i = 0; i < 2; i++) {
            quarter_step(&b, &q, dir, 40, 0);
        }
        CHECK_EQ_I64((int16_t)b.position, 4 * dir);
    }
}

/* Starting with the shaft anywhere counts nothing. */
static void test_encoder_start(void)
{
    for (int q = 0; q < 4; q++) {
        bench b;
        bench_init(&b);
        set_phases(&b, q);
        run(&b, 50);
        CHECK_EQ_I64(b.encoder_events, 0);
    }
}

static void test_push(void)
{
    bench b;
    bench_init(&b);
    run(&b, 10);
    b.in.enc_sw = false;
    bench_call(&b);
    CHECK_EQ_I64(b.encoder_events, 1);
    CHECK(b.pushed && b.c.pushed);
    for (int i = 0; i < 8; i++) {
        b.in.enc_sw = i & 1;
        bench_call(&b);
    }
    b.in.enc_sw = false;
    run(&b, 20);
    CHECK_EQ_I64(b.encoder_events, 1);
    b.in.enc_sw = true;
    run(&b, 4);
    CHECK_EQ_I64(b.encoder_events, 1);
    run(&b, 4);
    CHECK_EQ_I64(b.encoder_events, 2);
    CHECK(!b.pushed && !b.c.pushed);
}

/* The call counter goes round after 25 days: that is no new start. */
static void test_counter_wrap(void)
{
    bench b;
    bench_init(&b);
    run(&b, 100);
    b.c.calls = 0xFFFFFFFFu - 3;
    b.call = 0;
    b.knob[0] = 100;
    b.keys = 1;
    run(&b, 20); /* the knob has mostly moved when the counter wraps */
    b.c.calls = 0xFFFFFFFFu;
    b.knob[0] = 3900;
    b.keys = 0;
    int before = b.knob_events;
    run(&b, 20);
    CHECK(b.knob_events > before + 1);
    CHECK_EQ_I64(b.c.down, 0);
}

int main(void)
{
    test_press_and_release_times();
    test_bounce();
    test_all_held();
    test_double_press();
    test_knobs_at_rest();
    test_knob_does_not_flicker();
    test_knob_range();
    test_knob_turn();
    test_encoder();
    test_encoder_at_rest();
    test_encoder_missed_state();
    test_encoder_start();
    test_push();
    test_counter_wrap();
    return TEST_RESULT();
}
