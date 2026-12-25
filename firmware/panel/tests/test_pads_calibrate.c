#include "pad_sim.h"

static player A;

#define COUNT(a) ((int)(sizeof(a) / sizeof(a)[0]))

/* CALIBRATE_STATUS messages handed out so far, per pad. */
static int told[PADS_COUNT][4];

static void run(double ms)
{
    uint16_t raw[PADS_COUNT];
    for (int n = (int)(ms / SIM_SCAN_MS); n > 0; n--) {
        ps_msg_calibrate_status m;
        sim_read(&A.s, raw);
        if (pads_calibrating(&A.p)) {
            pads_calibrate(&A.p, raw);
        }
        player_feed(&A, raw);
        for (int i = 0; pads_calibrate_status(&A.p, &m); i++) {
            CHECK(i < PADS_COUNT);
            CHECK(m.pad < PADS_COUNT && m.state <= PS_LINK_CALIBRATE_WEAK);
            told[m.pad][m.state]++;
        }
    }
}

/* An uncalibrated panel. */
static void begin(uint64_t seed)
{
    pad_cal cal[PADS_COUNT];
    player_init(&A, seed);
    pads_cal_defaults(cal);
    pads_init(&A.p, cal);
    memset(told, 0, sizeof told);
    run(100);
}

static void press(int pad, double force)
{
    sim_hit(&A.s, pad, A.s.now + 10, force, 2, 120)->hold = 0.8;
    run(300);
}

static void expect_told(int pad, int running, int done, int failed)
{
    CHECK_EQ_I64(told[pad][PS_LINK_CALIBRATE_RUNNING], running);
    CHECK_EQ_I64(told[pad][PS_LINK_CALIBRATE_DONE], done);
    CHECK_EQ_I64(told[pad][PS_LINK_CALIBRATE_FAILED], failed);
    CHECK_EQ_I64(told[pad][PS_LINK_CALIBRATE_WEAK], 0);
}

/* All pads, pressed in a mixed order with crosstalk; then the same force
 * gives the same velocity on all. */
static void test_all(void)
{
    pad_cal cal[PADS_COUNT];
    begin(1);
    pads_calibrate_start(&A.p, PS_LINK_PAD_ALL);
    run(2100);
    for (int n = 0; n < 3 * PADS_COUNT; n++) {
        CHECK(pads_calibrating(&A.p));
        press(n * 5 % PADS_COUNT, 0.97 + 0.03 * (n % 3));
        if (n == 3 * PADS_COUNT - 2) {
            press(0, 1); /* once too often: done, but silent until the end */
        }
    }
    CHECK(!pads_calibrating(&A.p));
    CHECK_EQ_I64(player_count(&A, PAD_EVENT_HIT, -1, 0), 0);
    CHECK(pads_calibrate_finish(&A.p, cal));
    CHECK(!pads_calibrate_finish(&A.p, cal)); /* nothing new */
    for (int i = 0; i < PADS_COUNT; i++) {
        expect_told(i, 1, 1, 0);
        /* An open pad reads 0 plus the upper half of the noise: 3 counts. */
        CHECK(abs(cal[i].rest - (int)(16 * A.s.rest[i])) <= 16 * 4);
        CHECK(cal[i].noise >= 16 * 6 && cal[i].noise <= 16 * 12);
        double full = sim_full(&A.s, i);
        CHECK(fabs(cal[i].full / 16.0 - full) < 60);
        CHECK(pads_threshold(&A.p, (unsigned)i) >= 48);
    }
    for (int f = 1; f <= 9; f += 2) {
        int lo = 127, hi = 0;
        for (int i = 0; i < PADS_COUNT; i++) {
            double at = A.s.now + 10;
            sim_hit(&A.s, i, at, f / 10.0, 1, 30);
            run(400);
            int v = player_velocity(&A, i, at);
            lo = v < lo ? v : lo;
            hi = v > hi ? v : hi;
        }
        if (lo < 1 || hi - lo > 10) {
            fprintf(stderr, "force 0.%d: velocity %d to %d\n", f, lo, hi);
            ps_test_failures++;
        }
    }
}

/* One pad: its neighbour's presses do not count, the others stay playable. */
static void test_one(void)
{
    pad_cal cal[PADS_COUNT];
    begin(2);
    pads_calibrate_start(&A.p, 5);
    run(2100);
    for (int i = 0; i < 4; i++) {
        press(6, 1);
    }
    CHECK(pads_calibrating(&A.p));
    CHECK_EQ_I64(player_count(&A, PAD_EVENT_HIT, 6, 0), 4);
    CHECK_EQ_I64(player_count(&A, PAD_EVENT_RELEASE, 6, 0), 4);
    for (int i = 0; i < 3; i++) {
        press(5, 1);
    }
    CHECK(!pads_calibrating(&A.p));
    CHECK_EQ_I64(player_count(&A, PAD_EVENT_HIT, 5, 0), 0);
    expect_told(5, 1, 1, 0);
    expect_told(6, 0, 0, 0);
    CHECK(pads_calibrate_finish(&A.p, cal));
    CHECK(cal[5].full != 16 * PADS_DEFAULT_FULL);
    CHECK_EQ_I64(cal[6].full, 16 * PADS_DEFAULT_FULL);
    double at = A.s.now + 10;
    press(5, 1);
    CHECK(player_velocity(&A, 5, at) > 60);
}

/* Failures leave the old calibration in place and the pad playable. */
static void test_failures(void)
{
    pad_cal cal[PADS_COUNT], defaults[PADS_COUNT];
    pads_cal_defaults(defaults);

    /* pressed hard, pressed lightly, stuck high, shorted, touched halfway */
    for (int n = 0; n < 5; n++) {
        begin((uint64_t)(10 + n));
        A.s.lean[8] = n == 0 ? 0.3 : n == 1 ? A.s.touch[8] + 0.04 : 0;
        A.s.fixed[8] = n == 2 ? 900 : n == 3 ? 4095 : -1;
        run(200);
        pads_calibrate_start(&A.p, 8);
        if (n == 4) {
            run(1500);
            sim_hit(&A.s, 8, A.s.now + 10, 0.1, 20, 100);
        }
        run(2100);
        CHECK(!pads_calibrating(&A.p));
        expect_told(8, 1, 0, 1);
        CHECK(!pads_calibrate_finish(&A.p, cal));
        CHECK(memcmp(&cal[8], &defaults[8], sizeof cal[8]) == 0);
        A.s.lean[8] = 0;
        A.s.fixed[8] = -1;
        run(1000);
        double at = A.s.now + 10;
        press(8, 0.5);
        CHECK_EQ_I64(player_count(&A, PAD_EVENT_HIT, 8, at), 1);
        player_all_released(&A);
    }

    /* A hand resting so lightly and steadily that it shows only on leaving. */
    begin(20);
    A.s.lean[8] = A.s.touch[8] + 0.01;
    run(200);
    pads_calibrate_start(&A.p, 8);
    run(2100);
    CHECK(pads_calibrating(&A.p));
    A.s.lean[8] = 0;
    run(500);
    CHECK(!pads_calibrating(&A.p));
    expect_told(8, 1, 0, 1);

    /* disconnected, or stuck during the presses: no press for 30 s */
    for (int n = 0; n < 2; n++) {
        begin((uint64_t)(30 + n));
        A.s.fixed[8] = n ? -1 : 0;
        pads_calibrate_start(&A.p, 8);
        run(2100);
        if (n) {
            A.s.fixed[8] = 2500;
        }
        run(29e3);
        CHECK(pads_calibrating(&A.p));
        run(2e3);
        CHECK(!pads_calibrating(&A.p));
        expect_told(8, 1, 0, 1);
    }

    /* Too weak or shorted presses do not count. */
    begin(40);
    pads_calibrate_start(&A.p, 8);
    run(2100);
    for (int i = 0; i < 4; i++) {
        press(8, 0.05);
    }
    for (int i = 0; i < 4; i++) {
        A.s.fixed[8] = 4095;
        run(100);
        A.s.fixed[8] = -1;
        run(200);
    }
    CHECK(pads_calibrating(&A.p));
    CHECK(!pads_calibrate_finish(&A.p, cal)); /* the user gives up */
    CHECK(!pads_calibrating(&A.p));
    run(1);
    expect_told(8, 1, 0, 1);
}

/* A pad that is shorted, stuck or open fails alone, whether it was so from the
 * start or became so on the way. If the user strikes it nevertheless, a pad
 * beside it can take the crosstalk for its own presses, as nothing shows where
 * they came from; it is then reported as weak. */
static void test_broken_neighbour(void)
{
    static const int fixed[] = {4095, 3600, 3380, 1000, 0, 4095, 3380,
                                4095, 3600, 3380, 1000, 0, 4095, 3380};
    for (int n = 0; n < COUNT(fixed); n++) {
        bool struck = n >= 7;
        pad_cal cal[PADS_COUNT];
        bool later = n % 7 >= 5;
        begin((uint64_t)(70 + n));
        A.s.fixed[3] = later ? -1 : fixed[n];
        run(200);
        pads_calibrate_start(&A.p, PS_LINK_PAD_ALL);
        run(2100);
        A.s.fixed[3] = fixed[n];
        run(2000); /* one that sticks has to be recognised */
        for (int i = 0; i < 3 * PADS_COUNT; i++) {
            if (struck || i * 5 % PADS_COUNT != 3) {
                press(i * 5 % PADS_COUNT, 1);
            }
        }
        run(31e3);
        CHECK(!pads_calibrating(&A.p));
        CHECK(pads_calibrate_finish(&A.p, cal));
        for (int i = 0; i < PADS_COUNT; i++) {
            CHECK_EQ_I64(told[i][PS_LINK_CALIBRATE_FAILED], i == 3);
            CHECK_EQ_I64(told[i][PS_LINK_CALIBRATE_DONE], i != 3);
            double full = sim_full(&A.s, i);
            /* what the stuck channel leaves behind shifts it a little */
            bool good = fabs(cal[i].full / 16.0 - full) < 400;
            CHECK(i == 3 || good != told[i][PS_LINK_CALIBRATE_WEAK]);
            CHECK(good || struck);
        }

        /* and one pad alone, beside it and far from it */
        for (int pad = 2; pad <= 8; pad += 6) {
            memset(told, 0, sizeof told);
            pads_calibrate_start(&A.p, (uint8_t)pad);
            run(2100);
            for (int i = 0; i < 3; i++) {
                press(pad, 1);
            }
            CHECK(!pads_calibrating(&A.p));
            expect_told(pad, 1, 1, 0);
        }
    }
}

/* Presses far weaker than on the other pads are used, with a warning. */
static void test_weak(void)
{
    pad_cal cal[PADS_COUNT];
    begin(80);
    pads_calibrate_start(&A.p, PS_LINK_PAD_ALL);
    run(2100);
    for (int n = 0; n < 3 * PADS_COUNT; n++) {
        press(n % PADS_COUNT, n % PADS_COUNT == 9 ? 0.35 : 1);
    }
    CHECK(!pads_calibrating(&A.p));
    for (int i = 0; i < PADS_COUNT; i++) {
        CHECK_EQ_I64(told[i][PS_LINK_CALIBRATE_DONE], 1);
        CHECK_EQ_I64(told[i][PS_LINK_CALIBRATE_WEAK], i == 9);
        CHECK_EQ_I64(told[i][PS_LINK_CALIBRATE_FAILED], 0);
    }
    CHECK(pads_calibrate_finish(&A.p, cal));

    /* One pad again, against the others as they are. */
    for (int n = 0; n < 2; n++) {
        memset(told, 0, sizeof told);
        pads_calibrate_start(&A.p, 9);
        run(2100);
        for (int i = 0; i < 3; i++) {
            press(9, n ? 1 : 0.35);
        }
        CHECK_EQ_I64(told[9][PS_LINK_CALIBRATE_WEAK], !n);
        CHECK_EQ_I64(told[9][PS_LINK_CALIBRATE_DONE], n);
    }

    /* Nothing to compare with: no warning. */
    begin(81);
    pads_calibrate_start(&A.p, 9);
    run(2100);
    for (int i = 0; i < 3; i++) {
        press(9, 0.35);
    }
    expect_told(9, 1, 1, 0);

    /* One other pad is too little: that one may be the odd one. */
    begin(82);
    for (int pad = 8; pad <= 9; pad++) {
        pads_calibrate_start(&A.p, (uint8_t)pad);
        run(2100);
        for (int i = 0; i < 3; i++) {
            press(pad, pad == 8 ? 1 : 0.35);
        }
        expect_told(pad, 1, 1, 0);
    }
}

/* Pads far apart may be pressed at the same time. */
static void test_two_hands(void)
{
    begin(85);
    pads_calibrate_start(&A.p, PS_LINK_PAD_ALL);
    run(2100);
    for (int i = 0; i < 3; i++) {
        sim_hit(&A.s, 0, A.s.now + 10, 1, 2, 120)->hold = 0.8;
        press(15, 0.8);
    }
    CHECK_EQ_I64(told[0][PS_LINK_CALIBRATE_DONE], 1);
    CHECK_EQ_I64(told[15][PS_LINK_CALIBRATE_DONE], 1);
}

/* Beside a loose wire a press may have to be repeated, but it gets there. */
static void test_loose_neighbour(void)
{
    begin(90);
    A.s.fixed[5] = -2;
    A.s.residue = 0.01;
    pads_calibrate_start(&A.p, PS_LINK_PAD_ALL);
    run(2100);
    for (int i = 0; i < 12 * PADS_COUNT; i++) {
        if (i % PADS_COUNT != 5) {
            press(i % PADS_COUNT, 1);
        }
    }
    CHECK(!pads_calibrating(&A.p));
    for (int i = 0; i < PADS_COUNT; i++) {
        CHECK_EQ_I64(told[i][PS_LINK_CALIBRATE_FAILED], i == 5);
    }
}

/* A held pad gives its release when calibration or a reset starts. */
static void test_held(void)
{
    pad_cal cal[PADS_COUNT];
    for (int n = 0; n < 4; n++) {
        begin((uint64_t)(50 + n));
        sim_hit(&A.s, 7, A.s.now + 10, 0.5, 1, 3000);
        run(n < 2 ? 100 : 11); /* held, or in the velocity window */
        int before = player_count(&A, PAD_EVENT_HIT, 7, 0);
        CHECK_EQ_I64(before, n < 2);
        if (n % 2) {
            pads_calibrate_start(&A.p, 7);
        } else {
            pads_calibrate_reset(&A.p, 7);
        }
        run(1);
        CHECK_EQ_I64(player_count(&A, PAD_EVENT_RELEASE, 7, 0), before);
        run(4000);
        CHECK_EQ_I64(player_count(&A, PAD_EVENT_HIT, 7, 0), before);
        expect_told(7, n % 2, n % 2 == 0, n % 2);
        pads_calibrate_finish(&A.p, cal);
        double at = A.s.now + 10;
        press(7, 0.5);
        CHECK_EQ_I64(player_count(&A, PAD_EVENT_HIT, 7, at), 1);
        player_all_released(&A);
    }
}

static void test_reset_and_restart(void)
{
    pad_cal cal[PADS_COUNT];
    begin(60);
    const ps_msg_pad_settings m = {5, 99, PS_LINK_CURVE_HARD, 0, false};
    pads_settings(&A.p, &m);
    pads_calibrate_start(&A.p, 5);
    run(2100);
    press(5, 1);
    pads_calibrate_start(&A.p, 5); /* again: the press is forgotten */
    run(2100);
    press(5, 1);
    press(5, 1);
    CHECK(pads_calibrating(&A.p));
    press(5, 1);
    CHECK(!pads_calibrating(&A.p));
    expect_told(5, 2, 1, 0);
    CHECK(pads_calibrate_finish(&A.p, cal));
    CHECK_EQ_I64(cal[5].sensitivity, 99); /* settings are kept */
    CHECK(cal[5].full != 16 * PADS_DEFAULT_FULL);

    pads_calibrate_reset(&A.p, PS_LINK_PAD_ALL);
    run(1);
    for (int i = 0; i < PADS_COUNT; i++) {
        CHECK_EQ_I64(told[i][PS_LINK_CALIBRATE_DONE], i == 5 ? 2 : 1);
    }
    CHECK(pads_calibrate_finish(&A.p, cal));
    CHECK_EQ_I64(cal[5].full, 16 * PADS_DEFAULT_FULL);
    CHECK_EQ_I64(cal[5].sensitivity, 99);

    /* a pad that does not exist */
    pads_calibrate_start(&A.p, PADS_COUNT);
    pads_calibrate_reset(&A.p, PADS_COUNT);
    CHECK(!pads_calibrating(&A.p));
    CHECK(!pads_calibrate_finish(&A.p, cal));
}

static void test_storage(void)
{
    pad_cal cal[PADS_COUNT], back[PADS_COUNT], defaults[PADS_COUNT];
    uint8_t b[PADS_CAL_BYTES];
    pads_cal_defaults(defaults);
    pads_cal_defaults(cal);
    for (int i = 0; i < PADS_COUNT; i++) {
        cal[i].rest = (uint16_t)(100 + i);
        cal[i].noise = (uint16_t)(130 + i);
        cal[i].full = (uint16_t)(40000 + 300 * i);
        cal[i].sensitivity = 1; /* not stored */
    }
    pads_cal_save(b, cal);
    CHECK_EQ_I64(b[0] | b[1] << 8, PADS_CAL_VERSION);
    CHECK_EQ_I64(b[2] | b[3] << 8, 100); /* little-endian */
    CHECK(pads_cal_load(back, b));
    for (int i = 0; i < PADS_COUNT; i++) {
        CHECK_EQ_I64(back[i].rest, cal[i].rest);
        CHECK_EQ_I64(back[i].noise, cal[i].noise);
        CHECK_EQ_I64(back[i].full, cal[i].full);
        CHECK_EQ_I64(back[i].sensitivity, PADS_DEFAULT_SENSITIVITY);
    }
    for (int bit = 0; bit < 8 * PADS_CAL_BYTES; bit++) {
        b[bit / 8] ^= (uint8_t)(1 << bit % 8);
        CHECK(!pads_cal_load(back, b));
        CHECK(memcmp(back, defaults, sizeof back) == 0);
        b[bit / 8] ^= (uint8_t)(1 << bit % 8);
    }
    /* erased flash, zeros, another version, and values that make no sense
     * behind a correct CRC */
    memset(b, 0xFF, sizeof b);
    CHECK(!pads_cal_load(back, b));
    memset(b, 0, sizeof b);
    CHECK(!pads_cal_load(back, b));
    pads_cal_save(b, cal);
    b[0]++;
    uint32_t crc = ps_link_crc32(0, b, PADS_CAL_BYTES - 4);
    for (int i = 0; i < 4; i++) {
        b[PADS_CAL_BYTES - 4 + i] = (uint8_t)(crc >> (8 * i));
    }
    CHECK(!pads_cal_load(back, b));
    cal[3].full = cal[3].rest;
    pads_cal_save(b, cal);
    CHECK(!pads_cal_load(back, b));
    CHECK(memcmp(back, defaults, sizeof back) == 0);
}

int main(void)
{
    test_all();
    test_one();
    test_failures();
    test_broken_neighbour();
    test_weak();
    test_two_hands();
    test_loose_neighbour();
    test_held();
    test_reset_and_restart();
    test_storage();
    return TEST_RESULT();
}
