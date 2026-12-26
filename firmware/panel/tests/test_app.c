#include <string.h>

#include "app.h"
#include "test.h"

/* The whole panel application with a simulated main board at the other end of
 * the line. Time runs in scans of 0.5 ms. A frame takes its real time on the
 * wire, and either direction can lose, damage or repeat frames. */

#define WIRE_BYTES 100 /* in one scan at 2 Mbaud */
#define PRESSED 2600   /* counts */

typedef struct {
    unsigned bad; /* one frame in this many is spoilt; 0 none */
    bool cut;     /* nothing passes */
} line;

/* The main board, as messages.md wants it. */
typedef struct {
    bool on;
    ps_link_rx rx;
    ps_link_greet greet;
    ps_link_hits hits;
    uint8_t seq;
    uint32_t hello_ms, missing;
    uint32_t down;
    uint8_t knob[PS_LINK_KNOBS];
    ps_msg_encoder encoder;
    uint8_t power;
    bool sounding[PADS_COUNT];
    int hit[PADS_COUNT], releases, controls_seen;
    int released[PADS_COUNT], pressures;
    bool pressure_after_release;
    int pages, leds, settings; /* times all of it was sent */
    int resends, power_messages, calibrated, calibrate_failed;
    uint32_t not_stored;
    int not_stored_messages;
    uint8_t page;
    int blocks[PS_LINK_BUTTONS]; /* presses seen */
} main_board;

static app a;
static ui u;
static spsc q;
static ui_item items[UI_QUEUE];
static uint16_t fb[GFX_W * GFX_H];
static main_board m;
static line to_main, to_panel;
static app_reading r;
static uint32_t scan; /* 0.5 ms each */
static uint32_t dice = 1;
static bool core1_stopped;
static uint32_t beat;
static uint32_t led_words[LEDS_COUNT];
static uint8_t backlight;
static int rects, lit_frames;
static size_t wire_left; /* bytes of the panel's frame not yet sent */
static uint8_t panel_frame[PS_LINK_FRAME_MAX + 1];
static size_t panel_len;
static double hit_sent_ms;  /* when the last PAD_HIT had left, */
static double hit_first_ms; /* and the first one since this was set to 0 */

/* flash, as hw/main.c writes it at the end of a pass */
static bool confirmed;
static bool save_works;
static int saves, confirms;
static bool booted; /* gone to the bootloader; nothing runs afterwards */

static uint32_t now(void)
{
    return scan / 2;
}

static unsigned roll(unsigned sides)
{
    dice = dice * 1664525u + 1013904223u;
    return (dice >> 16) % sides;
}

/* How often a frame arrives, after perhaps damaging it. */
static int spoil(const line *l, uint8_t *frame, size_t n)
{
    if (l->cut) {
        return 0;
    }
    if (l->bad == 0 || roll(l->bad) != 0) {
        return 1;
    }
    switch (roll(3)) {
    case 0:
        return 0;
    case 1:
        frame[roll((unsigned)n)] ^= (uint8_t)(1u << roll(8));
        return 1;
    default:
        return 2;
    }
}

/* ---- the main board ---------------------------------------------------- */

static void main_send(uint8_t type, const uint8_t *payload, size_t len)
{
    uint8_t frame[PS_LINK_FRAME_MAX + 1];
    size_t n = 0;
    if (type == PS_LINK_HELLO && payload[4] == PS_LINK_HELLO_ASK) {
        frame[n++] = 0;
    }
    n += ps_link_encode(frame + n, PS_LINK_FRAME_MAX, type, m.seq++, payload,
                        len);
    for (int k = spoil(&to_panel, frame, n); k > 0; k--) {
        for (size_t i = 0; i < n; i++) {
            app_receive(&a, frame[i], now());
        }
    }
}

static void main_hello(uint8_t kind)
{
    uint8_t p[PS_LINK_PAYLOAD_MAX];
    ps_msg_hello h = {PS_LINK_VERSION, PS_LINK_MAIN, 1, 0, kind};
    main_send(PS_LINK_HELLO, p, ps_link_pack_hello(p, &h));
}

static void main_text(uint8_t slot, const char *s)
{
    uint8_t p[PS_LINK_PAYLOAD_MAX];
    ps_msg_text t = {.slot = slot, .len = (uint8_t)strlen(s)};
    memcpy(t.text, s, t.len);
    main_send(PS_LINK_TEXT, p, ps_link_pack_text(p, &t));
}

static void main_page(uint8_t page)
{
    uint8_t p[PS_LINK_PAYLOAD_MAX];
    ps_msg_page g = {page};
    m.page = page;
    m.pages++;
    main_send(PS_LINK_PAGE, p, ps_link_pack_page(p, &g));
    main_text(0, "PROJECT");
    main_text(1, "KICK");
}

static void main_leds(void)
{
    uint8_t p[PS_LINK_PAYLOAD_MAX];
    m.leds++;
    for (int first = 0; first < LEDS_COUNT; first += 16) {
        ps_msg_leds l = {.first = (uint8_t)first};
        l.count = (uint8_t)(LEDS_COUNT - first < 16 ? LEDS_COUNT - first : 16);
        for (int i = 0; i < l.count; i++) {
            l.led[i] = (ps_link_led){0xF800, PS_LINK_LED_STEADY};
        }
        main_send(PS_LINK_LEDS_BLOCK, p, ps_link_pack_leds(p, &l));
    }
}

static void main_settings(void)
{
    uint8_t p[PS_LINK_PAYLOAD_MAX];
    m.settings++;
    for (int i = 0; i < PADS_COUNT; i++) {
        ps_msg_pad_settings s = {(uint8_t)i, 64, PS_LINK_CURVE_LINEAR, 0,
                                 i == 3};
        main_send(PS_LINK_PAD_SETTINGS, p, ps_link_pack_pad_settings(p, &s));
    }
}

static void main_ask(uint8_t what)
{
    uint8_t p[PS_LINK_PAYLOAD_MAX];
    ps_msg_resend g = {what};
    main_send(PS_LINK_RESEND, p, ps_link_pack_resend(p, &g));
}

static void main_calibrate(uint8_t pad, uint8_t action)
{
    uint8_t p[PS_LINK_PAYLOAD_MAX];
    ps_msg_calibrate c = {pad, action};
    main_send(PS_LINK_CALIBRATE, p, ps_link_pack_calibrate(p, &c));
}

static void main_take(const ps_link_msg *msg)
{
    ps_msg_hello h;
    ps_msg_resend again;
    ps_msg_pad_hit hit;
    ps_msg_pad_release rel;
    ps_msg_pad_pressure press;
    ps_msg_button b;
    ps_msg_knob k;
    ps_msg_encoder e;
    ps_msg_power w;
    ps_msg_calibrate_status c;
    CHECK(ps_link_check(msg) == PS_LINK_OK);
    if (ps_link_unpack_hello(msg, &h) == PS_LINK_OK) {
        CHECK_EQ_I64(h.role, PS_LINK_PANEL);
        ps_link_greet_reply g = ps_link_greet_receive(&m.greet, &h);
        if (g != PS_LINK_GREET_NOTHING) {
            ps_link_hits_init(&m.hits);
            main_hello(PS_LINK_HELLO_ANSWER);
            if (g == PS_LINK_GREET_ANSWER_THEN_ASK) {
                main_hello((uint8_t)ps_link_greet_next(&m.greet));
            }
            main_leds();
            main_page(m.page);
            main_settings();
        }
    } else if (ps_link_unpack_resend(msg, &again) == PS_LINK_OK) {
        m.resends++;
        CHECK_EQ_I64(again.what, 7);
        main_leds();
        main_page(m.page);
        main_settings();
    } else if (ps_link_unpack_pad_hit(msg, &hit) == PS_LINK_OK) {
        if (ps_link_hit_is_new(&m.hits, &hit)) {
            m.hit[hit.pad]++;
            m.sounding[hit.pad] = true;
        }
    } else if (ps_link_unpack_pad_pressure(msg, &press) == PS_LINK_OK) {
        m.pressures++;
        m.pressure_after_release |= !m.sounding[press.pad];
    } else if (ps_link_unpack_pad_release(msg, &rel) == PS_LINK_OK) {
        m.releases++;
        m.released[rel.pad]++;
        if (ps_link_release_applies(&m.hits, &rel)) {
            m.sounding[rel.pad] = false;
        }
    } else if (ps_link_unpack_button(msg, &b) == PS_LINK_OK) {
        m.blocks[b.button] += b.down && !(m.down >> b.button & 1);
        m.down = (m.down & ~(1u << b.button)) | (uint32_t)b.down << b.button;
        m.controls_seen++;
    } else if (ps_link_unpack_knob(msg, &k) == PS_LINK_OK) {
        m.knob[k.knob] = k.value;
    } else if (ps_link_unpack_encoder(msg, &e) == PS_LINK_OK) {
        m.encoder = e;
    } else if (ps_link_unpack_power(msg, &w) == PS_LINK_OK) {
        m.power = w.level;
        m.power_messages++;
    } else if (ps_link_unpack_calibrate_status(msg, &c) == PS_LINK_OK) {
        m.calibrated += c.state == PS_LINK_CALIBRATE_DONE;
        m.calibrate_failed += c.state == PS_LINK_CALIBRATE_FAILED;
        if (c.state == PS_LINK_CALIBRATE_NOT_STORED) {
            m.not_stored |= 1u << c.pad;
            m.not_stored_messages++;
        }
    }
}

static void main_start(void)
{
    memset(&m, 0, sizeof m);
    m.on = true;
    m.hello_ms = now() - 200;
    m.power = 99;
}

static void main_run(void)
{
    if (now() - m.hello_ms >= 200) {
        m.hello_ms = now();
        main_hello((uint8_t)ps_link_greet_next(&m.greet));
    }
    if (m.rx.missing != m.missing) {
        m.missing = m.rx.missing;
        main_ask(PS_LINK_RESEND_CONTROLS);
    }
}

/* ---- the panel around the application ---------------------------------- */

static void send_all(void)
{
    for (;;) {
        uint8_t out[PS_LINK_FRAME_MAX + 1];
        ps_link_msg msg;
        size_t n = app_send(&a, now(), out);
        if (n == 0) {
            break;
        }
        for (size_t i = 0; i < n; i++) {
            if (m.on && !to_main.cut && ps_link_feed(&m.rx, out[i], &msg)) {
                main_take(&msg);
            }
        }
    }
}

static void write_flash(app_flash due)
{
    app_flash_begin(&a);
    send_all();
    if (due.save) {
        scan += 2 * 400; /* erasing */
        saves++;
        app_saved(&a, save_works);
    }
    if (due.confirm) {
        scan += 6;
        confirms++;
        confirmed = true;
    }
    app_flash_end(&a, now());
}

static void step(void)
{
    if (booted) {
        return;
    }
    scan++;
    app_pads(&a, &r, now());
    /* frames leave one after the other; what is sent now arrives when its
     * last byte has passed */
    size_t room = WIRE_BYTES;
    app_controls(&a, &r, now());
    r.controls.row = (r.controls.row + 1) % 4;
    while (room > 0) {
        if (wire_left == 0) {
            panel_len = app_send(&a, now(), panel_frame);
            wire_left = panel_len;
            if (panel_len == 0) {
                break;
            }
            CHECK(panel_len <= PS_LINK_FRAME_MAX + 1);
        }
        size_t n = wire_left < room ? wire_left : room;
        wire_left -= n;
        room -= n;
        if (wire_left == 0) {
            int copies = spoil(&to_main, panel_frame, panel_len);
            for (; copies > 0 && m.on; copies--) {
                for (size_t i = 0; i < panel_len; i++) {
                    ps_link_msg msg;
                    if (ps_link_feed(&m.rx, panel_frame[i], &msg)) {
                        if (msg.type == PS_LINK_PAD_HIT) {
                            hit_sent_ms = scan / 2.0 +
                                          (double)(WIRE_BYTES - room) / 200;
                            if (hit_first_ms == 0) {
                                hit_first_ms = hit_sent_ms;
                            }
                        }
                        main_take(&msg);
                    }
                }
            }
        }
    }
    if (m.on) {
        main_run();
    }
    app_flash due = app_flash_due(&a, confirmed, now());
    if (due.save || due.confirm) {
        write_flash(due);
    }
    if (app_boot_wanted(&a)) {
        send_all();
        booted = true;
        return;
    }
    if (core1_stopped) {
        return;
    }
    beat++;
    ui_item item;
    while (spsc_take(&q, &item)) {
        ui_take(&u, &item, now());
    }
    if (ui_leds(&u, now(), led_words)) {
        uint32_t any = 0;
        for (int i = 0; i < LEDS_COUNT; i++) {
            any |= led_words[i];
        }
        lit_frames += any != 0;
    }
    screen_rect box;
    rects += ui_draw(&u, now(), fb, &box);
    backlight = ui_backlight(&u);
}

static void run(uint32_t ms)
{
    for (uint32_t i = 0; i < 2 * ms; i++) {
        step();
    }
}

static void panel_start(void)
{
    pad_cal cal[PADS_COUNT];
    pads_cal_defaults(cal);
    spsc_init(&q, items, UI_QUEUE, sizeof items[0]);
    app_init(&a, cal, &q, 0, 1, now());
    ui_init(&u);
    memset(led_words, 0, sizeof led_words);
    wire_left = 0;
    lit_frames = rects = 0;
    backlight = 0;
    core1_stopped = false;
    confirmed = save_works = true;
    saves = confirms = 0;
    booted = false;
}

static void start(void)
{
    memset(&r, 0, sizeof r);
    r.controls.columns = 0xFF;
    r.controls.enc_a = r.controls.enc_b = r.controls.enc_sw = true;
    r.cc_mv[0] = 1600; /* 3 A */
    memset(&to_main, 0, sizeof to_main);
    memset(&to_panel, 0, sizeof to_panel);
    panel_start();
    main_start();
}

static void press(int pad)
{
    r.pad[pad] = PRESSED;
}

static void let_go(int pad)
{
    r.pad[pad] = 0;
}

/* The button is seen in its own row's scan only. */
static uint32_t buttons;

static void run_buttons(uint32_t ms)
{
    for (uint32_t i = 0; i < 2 * ms; i++) {
        r.controls.columns =
            (uint8_t)~(buttons >> (8 * ((r.controls.row)))) & 0xFF;
        step();
    }
}

/* ---- tests ------------------------------------------------------------- */

/* Everything arrives once after the start; dark until the source is known. */
static void test_start(void)
{
    start();
    m.on = false;
    for (int i = 0; i < 2 * (APP_POWER_MS - 1); i++) {
        step();
        CHECK_EQ_I64(backlight, 0);
        CHECK_EQ_I64(lit_frames, 0);
    }
    run(50);
    CHECK_EQ_I64(backlight, 100); /* "STARTING" is shown */
    CHECK(rects > 0);
    CHECK(!a.linked);
    main_start();
    r.controls.knob[2] = 2048;
    buttons = 1u << 9;
    run_buttons(400);
    CHECK(a.linked);
    CHECK_EQ_I64(m.power, PS_LINK_POWER_3A);
    CHECK_EQ_I64(m.down, 1u << 9);
    CHECK(m.knob[2] >= 63 && m.knob[2] <= 64);
    CHECK_EQ_I64(m.knob[0], 0);
    CHECK(lit_frames > 0);
    CHECK_EQ_I64(m.resends, 0);
    CHECK_EQ_I64(u.screen.page, PS_LINK_PAGE_PLAY);
    CHECK(strcmp(u.screen.text[1], "KICK") == 0);
    buttons = 0;
    run_buttons(20);
    CHECK_EQ_I64(m.down, 0);
}

/* The main board is quicker than the CC reading: its colours wait. */
static void test_dark_with_main_board(void)
{
    start();
    for (int i = 0; i < 2 * (APP_POWER_MS - 1); i++) {
        step();
        CHECK_EQ_I64(lit_frames, 0);
        CHECK_EQ_I64(backlight, 0);
    }
    CHECK(m.leds > 0);
    run(50);
    CHECK(lit_frames > 0);
}

/* A weak source: hardly any LED current, half the backlight. */
static void test_weak_source(void)
{
    start();
    r.cc_mv[0] = 400;
    run(500);
    CHECK_EQ_I64(m.power, PS_LINK_POWER_DEFAULT);
    CHECK_EQ_I64(backlight, 50);
    for (int i = 0; i < LEDS_COUNT; i++) {
        CHECK((led_words[i] >> 16 & 0xFF) <= 255 / LEDS_DEFAULT_CEILING);
    }
    r.cc_mv[0] = 1600;
    run(200);
    CHECK_EQ_I64(m.power, PS_LINK_POWER_3A);
    CHECK_EQ_I64(backlight, 100);
    r.cc_mv[0] = 900;
    run(200);
    CHECK_EQ_I64(m.power, PS_LINK_POWER_1A5);
    int seen = m.power_messages;
    run(500);
    CHECK_EQ_I64(m.power_messages, seen);
}

static void test_hits(void)
{
    start();
    run(500);
    for (int i = 0; i < 50; i++) {
        press(5);
        double at = now();
        run(20);
        CHECK(hit_sent_ms > at && hit_sent_ms - at < 5.5); /* whole scans */
        CHECK(m.sounding[5]);
        let_go(5);
        run(60);
        CHECK(!m.sounding[5]);
    }
    CHECK_EQ_I64(m.hit[5], 50);
    for (int p = 0; p < PADS_COUNT; p++) {
        CHECK(p == 5 || m.hit[p] == 0);
    }
    CHECK_EQ_I64(m.resends, 0);
}

/* 17 pads at the same moment, while every control changes: all hits are on the
 * line within 1 ms of the first, before anything else. */
static void test_burst(void)
{
    start();
    run(500);
    buttons = 0xFFFFFFFF;
    r.controls.knob[0] = r.controls.knob[1] = 4095;
    for (int p = 0; p < PADS_COUNT; p++) {
        press(p);
    }
    hit_first_ms = 0;
    run_buttons(30);
    CHECK(hit_sent_ms - hit_first_ms < 1.0);
    run_buttons(70);
    int all = 0;
    for (int p = 0; p < PADS_COUNT; p++) {
        all += m.hit[p];
    }
    CHECK_EQ_I64(all, PADS_COUNT);
    CHECK_EQ_I64(m.down, 0xFFFFFFFF);
    CHECK_EQ_I64(m.knob[0], 127);
    buttons = 0;
    for (int p = 0; p < PADS_COUNT; p++) {
        let_go(p);
    }
    run_buttons(100);
    for (int p = 0; p < PADS_COUNT; p++) {
        CHECK(!m.sounding[p]);
    }
    CHECK_EQ_I64(m.down, 0);
}

/* The line goes dead: the waiting page after 500 ms, LEDs off; on its return
 * the panel asks for everything and sends its own state. */
static void test_link_lost(void)
{
    start();
    run(500);
    press(4);
    run(50);
    CHECK(m.sounding[4]);
    to_main.cut = to_panel.cut = true;
    run(APP_LINK_MS - 220); /* the last HELLO is up to 200 ms old */
    CHECK_EQ_I64(u.screen.page, PS_LINK_PAGE_PLAY);
    run(240);
    CHECK(!a.linked);
    CHECK_EQ_I64(u.screen.page, PS_LINK_PAGE_MESSAGE);
    CHECK(strcmp(u.screen.text[1], "NO CONNECTION") == 0);
    CHECK_EQ_I64(backlight, 100);
    lit_frames = 0;
    let_go(4); /* its release is lost */
    r.controls.knob[1] = 4095;
    run(1000);
    CHECK_EQ_I64(lit_frames, 0);
    CHECK(m.sounding[4]);
    CHECK_EQ_I64(m.resends, 0);
    to_main.cut = to_panel.cut = false;
    run(300);
    CHECK(a.linked);
    CHECK(m.resends >= 1);
    CHECK_EQ_I64(u.screen.page, PS_LINK_PAGE_PLAY);
    CHECK(strcmp(u.screen.text[1], "KICK") == 0);
    CHECK(lit_frames > 0);
    CHECK(!m.sounding[4]);
    CHECK_EQ_I64(m.knob[1], 127);
    CHECK_EQ_I64(m.hit[4], 1);
    int asked = m.resends;
    run(3000);
    CHECK_EQ_I64(m.resends, asked);
}

/* The main board is silent for a while but no frame is lost: asked at once. */
static void test_main_silent(void)
{
    start();
    run(500);
    m.on = false;
    run(APP_LINK_MS + 100);
    CHECK_EQ_I64(u.screen.page, PS_LINK_PAGE_MESSAGE);
    CHECK_EQ_I64(m.resends, 0);
    m.rx.have_seq = false;
    m.on = true;
    run(50);
    CHECK_EQ_I64(m.resends, 1);
    CHECK_EQ_I64(u.screen.page, PS_LINK_PAGE_PLAY);
}

/* Either side restarts. */
static void test_restarts(void)
{
    start();
    run(500);
    press(2);
    run(50);
    let_go(2);
    run(50);
    CHECK_EQ_I64(m.hit[2], 1);
    main_start(); /* the main board; its page was another */
    m.page = PS_LINK_PAGE_MIXER;
    run(500);
    CHECK_EQ_I64(u.screen.page, PS_LINK_PAGE_MIXER);
    CHECK_EQ_I64(m.power, PS_LINK_POWER_3A);
    press(2);
    run(50);
    let_go(2);
    run(50);
    CHECK_EQ_I64(m.hit[2], 1);
    panel_start(); /* the panel: hit numbers begin again */
    run(500);
    CHECK_EQ_I64(u.screen.page, PS_LINK_PAGE_MIXER);
    press(2);
    run(50);
    let_go(2);
    run(50);
    CHECK_EQ_I64(m.hit[2], 2);
    CHECK(!m.sounding[2]);
}

/* No pad message before the main board has answered. */
static void test_nothing_before_answer(void)
{
    start();
    to_panel.cut = true;
    for (int i = 0; i < 10; i++) {
        press(1);
        run(50);
        let_go(1);
        run(50);
    }
    CHECK_EQ_I64(m.hit[1], 0);
    CHECK_EQ_I64(m.releases, 0);
    to_panel.cut = false;
    run(500);
    CHECK_EQ_I64(m.hit[1], 0);
}

/* One frame in 20 lost, damaged or sent twice, both ways, while pads and
 * controls are played. When the line is good again, both ends agree, and no
 * note hangs. */
static void test_bad_line(void)
{
    for (uint32_t seed = 1; seed <= 6; seed++) {
        dice = seed;
        start();
        buttons = 0;
        run(500);
        to_main.bad = to_panel.bad = 20;
        int struck = 0;
        for (int i = 0; i < 300; i++) {
            int pad = (int)roll(PADS_COUNT);
            if (r.pad[pad] == 0) {
                press(pad);
                struck++;
            } else {
                let_go(pad);
            }
            buttons ^= 1u << roll(32);
            r.controls.knob[roll(4)] = (uint16_t)roll(4096);
            if (i % 40 == 0) {
                main_page((uint8_t)(i / 40 % 8));
            }
            run_buttons(15 + roll(50));
        }
        for (int p = 0; p < PADS_COUNT; p++) {
            let_go(p);
        }
        run_buttons(100);
        to_main.bad = to_panel.bad = 0;
        run_buttons(1000);
        int got = 0;
        for (int p = 0; p < PADS_COUNT; p++) {
            CHECK(!m.sounding[p]);
            got += m.hit[p];
        }
        CHECK(got <= struck && got > struck * 85 / 100);
        CHECK_EQ_I64(m.down, buttons);
        for (int k = 0; k < PS_LINK_KNOBS; k++) {
            CHECK_EQ_I64(m.knob[k], a.controls.knob_value[k]);
        }
        CHECK_EQ_I64(m.power, PS_LINK_POWER_3A);
        CHECK_EQ_I64(u.screen.page, m.page);
        CHECK(strcmp(u.screen.text[1], "KICK") == 0);
        CHECK(a.linked);
    }
    buttons = 0;
}

/* Core 1 stops taking items, e.g. for a slow picture: nothing blocks, and all
 * is asked for again afterwards. */
static void test_queue_full(void)
{
    start();
    run(500);
    core1_stopped = true;
    for (int i = 0; i < 8; i++) {
        main_leds();
        main_page(PS_LINK_PAGE_DJ);
        main_settings();
        for (int k = 0; k < 15; k++) {
            main_text(3, "HELLO THERE");
        }
        press(6);
        run(20);
        let_go(6);
        run(40);
    }
    CHECK_EQ_I64(m.hit[6], 8);
    CHECK(app_alive(&a, beat, now()));
    m.page = PS_LINK_PAGE_FILES;
    core1_stopped = false;
    run(700);
    CHECK(m.resends > 0);
    CHECK_EQ_I64(u.screen.page, PS_LINK_PAGE_FILES);
}

/* The watchdog is fed only while both cores run. */
static void test_alive(void)
{
    start();
    run(500);
    CHECK(app_alive(&a, beat, now()));
    uint32_t t = now();
    CHECK(app_alive(&a, beat, t + APP_CORE1_MS - 1));
    CHECK(!app_alive(&a, beat, t + APP_CORE1_MS));
    CHECK(app_alive(&a, beat + 1, t + APP_CORE1_MS));
}

/* A new image is confirmed after 5 s of link, counted from its last return. */
static void test_confirm(void)
{
    start();
    confirmed = false;
    run(APP_HEALTHY_MS - 800);
    to_main.cut = to_panel.cut = true;
    run(600);
    to_main.cut = to_panel.cut = false;
    run(APP_HEALTHY_MS - 300);
    CHECK_EQ_I64(confirms, 0);
    run(600);
    CHECK_EQ_I64(confirms, 1);
    run(1000);
    CHECK_EQ_I64(confirms, 1);
    CHECK_EQ_I64(saves, 0);
}

/* A held or stuck pad, and a calibration that never ends, hold it up for
 * APP_CONFIRM_MS at most. The calibration survives. */
static void test_confirm_at_the_latest(void)
{
    start();
    confirmed = false;
    run(500);
    press(11);
    run(APP_CONFIRM_MS - 700);
    CHECK_EQ_I64(confirms, 0);
    run(600);
    CHECK_EQ_I64(confirms, 1);
    CHECK_EQ_I64(m.hit[11], 1);

    start();
    r.pad[11] = 0;
    confirmed = false;
    run(1000);
    for (int i = 0; i < 20 && !confirmed; i++) {
        main_calibrate(PS_LINK_PAD_ALL, PS_LINK_CALIBRATE_START);
        run(1000);
    }
    CHECK(now() - a.linked_ms < APP_CONFIRM_MS + 1100);
    CHECK_EQ_I64(confirms, 1);
    CHECK_EQ_I64(saves, 0);
    CHECK(pads_calibrating(&a.pads));
    CHECK_EQ_I64(m.calibrate_failed, 0);
    run(60000); /* nobody presses: each pad is answered */
    CHECK_EQ_I64(m.calibrate_failed, PADS_COUNT);
}

/* A reset is stored in the pass after its answers, not in the one that takes
 * the message. Pads held or struck while flash is written give no ghost note,
 * and the main board does not lose the link. */
static void test_reset_and_flash(void)
{
    pad_cal cal[PADS_COUNT];
    start();
    pads_cal_defaults(cal);
    cal[2].full = 16 * 3000;
    app_init(&a, cal, &q, 0, 1, now());
    run(500);
    press(7);
    run(100);
    CHECK_EQ_I64(m.hit[7], 1);
    main_calibrate(PS_LINK_PAD_ALL, PS_LINK_CALIBRATE_RESET);
    for (int i = 0; i < 200 && saves == 0; i++) {
        step();
    }
    CHECK_EQ_I64(saves, 1);
    CHECK_EQ_I64(m.calibrated, PADS_COUNT);
    CHECK(!m.sounding[7]);
    press(8); /* struck while flash was written */
    run(200);
    CHECK_EQ_I64(m.hit[7], 1); /* still held: no new note */
    CHECK_EQ_I64(m.hit[8], 0); /* too late to play */
    CHECK(a.linked);
    CHECK(m.resends >= 1);
    let_go(7);
    let_go(8);
    run(100);
    press(7);
    run(50);
    CHECK_EQ_I64(m.hit[7], 2);
    let_go(7);
    main_calibrate(4, PS_LINK_CALIBRATE_RESET);
    run(100);
    CHECK_EQ_I64(m.calibrated, PADS_COUNT + 1);
    CHECK_EQ_I64(saves, 1); /* flash holds it already */
    CHECK_EQ_I64(m.not_stored_messages, 0);
}

/* Flash fails: told once for each pad that would be lost, and not tried again
 * until the next calibration, which then stores all of them. */
static void test_not_stored(void)
{
    pad_cal cal[PADS_COUNT];
    start();
    pads_cal_defaults(cal);
    cal[2].full = cal[9].full = 16 * 3000;
    app_init(&a, cal, &q, 0, 1, now());
    run(500);
    save_works = false;
    main_calibrate(PS_LINK_PAD_ALL, PS_LINK_CALIBRATE_RESET);
    run(2000);
    CHECK_EQ_I64(m.calibrated, PADS_COUNT);
    CHECK_EQ_I64(saves, 1);
    CHECK_EQ_I64(m.not_stored, 1u << 2 | 1u << 9);
    CHECK_EQ_I64(m.not_stored_messages, 2);
    save_works = true;
    main_calibrate(0, PS_LINK_CALIBRATE_RESET);
    run(1000);
    CHECK_EQ_I64(saves, 2);
    CHECK_EQ_I64(m.not_stored_messages, 2);
}

/* At the 15 s limit one pad is calibrated and another held: the held one is
 * released once, gives nothing more, and plays again when struck again. */
static void test_confirm_with_held_pad(void)
{
    start();
    confirmed = false;
    run(500);
    press(3); /* the one with pressure */
    run(APP_CONFIRM_MS - 2500);
    main_calibrate(8, PS_LINK_CALIBRATE_START);
    for (int i = 0; i < 4000; i++) { /* pressed and eased slowly */
        int t = i % 1000;
        r.pad[3] = (uint16_t)(PRESSED - (t < 500 ? t : 1000 - t));
        run(1);
    }
    CHECK_EQ_I64(confirms, 1);
    CHECK(pads_calibrating(&a.pads));
    CHECK(m.pressures > 0);
    CHECK_EQ_I64(m.hit[3], 1);
    CHECK_EQ_I64(m.released[3], 1);
    let_go(3);
    run(200);
    CHECK_EQ_I64(m.released[3], 1);
    CHECK(!m.pressure_after_release);
    press(3);
    run(50);
    CHECK_EQ_I64(m.hit[3], 2);
}

/* A main board that repeats a reset faster than the 17 answers go out holds up
 * neither the confirmation nor the storing for longer than APP_CONFIRM_MS, and
 * flash is not worn. */
static void test_endless_resets(void)
{
    pad_cal cal[PADS_COUNT];
    start();
    pads_cal_defaults(cal);
    cal[2].full = 16 * 3000;
    app_init(&a, cal, &q, 0, 1, now());
    confirmed = false;
    run(500);
    int early = 0, late = 0;
    for (int i = 0; i < 60000 / 4; i++) {
        main_calibrate(PS_LINK_PAD_ALL, PS_LINK_CALIBRATE_RESET);
        run(4);
        if (now() - a.linked_ms < APP_CONFIRM_MS - 10) {
            early += confirms + saves;
        }
        if (now() - a.linked_ms > APP_CONFIRM_MS + 1100) {
            late += confirms != 1 || saves != 1;
        }
    }
    CHECK_EQ_I64(early, 0);
    CHECK_EQ_I64(late, 0);
    run(500);
    CHECK_EQ_I64(a.linked, 1);
    CHECK(!pads_calibrate_waiting(&a.pads));
    CHECK_EQ_I64(saves, 1);
}

/* ENTER_BOOTLOADER right after a reset, or in a calibration: what was called
 * done is stored first, the rest is answered as failed. */
static void main_boot(void)
{
    uint8_t p[PS_LINK_PAYLOAD_MAX];
    main_send(PS_LINK_ENTER_BOOTLOADER, p, ps_link_pack_enter_bootloader(p));
}

static void test_boot_after_calibration(void)
{
    pad_cal cal[PADS_COUNT];
    pads_cal_defaults(cal);
    cal[2].full = cal[9].full = 16 * 3000;
    for (int works = 0; works < 2; works++) {
        start();
        app_init(&a, cal, &q, 0, 1, now());
        run(500);
        save_works = works;
        main_calibrate(PS_LINK_PAD_ALL, PS_LINK_CALIBRATE_RESET);
        main_boot();
        for (int i = 0; i < 1000; i++) { /* more of them change nothing */
            main_calibrate(PS_LINK_PAD_ALL, PS_LINK_CALIBRATE_RESET);
            main_calibrate(1, PS_LINK_CALIBRATE_START);
            step();
        }
        CHECK(booted);
        CHECK_EQ_I64(saves, 1);
        CHECK_EQ_I64(m.calibrated, PADS_COUNT);
        CHECK_EQ_I64(m.not_stored, works ? 0 : 1u << 2 | 1u << 9);
    }

    start();
    run(500);
    main_calibrate(3, PS_LINK_CALIBRATE_START);
    main_calibrate(5, PS_LINK_CALIBRATE_START);
    run(3000);
    for (int i = 0; i < PADS_CAL_PRESSES; i++) {
        r.pad[3] = 3000;
        run(300);
        r.pad[3] = 0;
        run(400);
    }
    CHECK_EQ_I64(m.calibrated, 1);
    CHECK_EQ_I64(saves, 0);
    main_boot();
    run(1000);
    CHECK(booted);
    CHECK_EQ_I64(saves, 1);
    CHECK_EQ_I64(m.calibrate_failed, 1);
    CHECK(a.stored[3].full != 16 * PADS_DEFAULT_FULL);
}

static void test_calibration_runs(void)
{
    start();
    run(500);
    main_calibrate(3, PS_LINK_CALIBRATE_START);
    run(3000); /* nobody presses for a while */
    CHECK_EQ_I64(saves, 0);
    for (int i = 0; i < PADS_CAL_PRESSES; i++) {
        r.pad[3] = 3000;
        run(300);
        r.pad[3] = 0;
        run(400);
    }
    run(3000);
    CHECK_EQ_I64(m.calibrated, 1);
    CHECK_EQ_I64(m.hit[3], 0);
    CHECK_EQ_I64(saves, 1);
}

static void test_bootloader(void)
{
    uint8_t p[PS_LINK_PAYLOAD_MAX];
    start();
    run(500);
    main_send(PS_LINK_ENTER_BOOTLOADER, (const uint8_t *)"\1\2\3\4", 4);
    CHECK(!app_boot_wanted(&a));
    main_send(PS_LINK_ENTER_BOOTLOADER, p, ps_link_pack_enter_bootloader(p));
    CHECK(app_boot_wanted(&a));
}

/* Any bytes, and any readings: the outputs keep their rules. */
static void test_noise(void)
{
    start();
    m.on = false;
    dice = 77;
    for (int i = 0; i < 60000; i++) {
        for (int k = 0; k < 20; k++) {
            app_receive(&a, (uint8_t)roll(256), now());
        }
        if (i % 7 == 0) {
            r.pad[roll(PADS_COUNT)] = (uint16_t)roll(4096);
        }
        r.controls.columns = (uint8_t)roll(256);
        r.controls.enc_a = roll(2);
        r.controls.enc_b = roll(2);
        r.cc_mv[roll(2)] = (uint16_t)roll(3300);
        step();
        CHECK(a.rest.count <= OUTBOX_MAX);
    }
    CHECK(!app_boot_wanted(&a));
}

int main(void)
{
    test_start();
    test_dark_with_main_board();
    test_weak_source();
    test_hits();
    test_burst();
    test_link_lost();
    test_main_silent();
    test_restarts();
    test_nothing_before_answer();
    test_bad_line();
    test_queue_full();
    test_alive();
    test_confirm();
    test_confirm_at_the_latest();
    test_reset_and_flash();
    test_not_stored();
    test_confirm_with_held_pad();
    test_endless_resets();
    test_boot_after_calibration();
    test_calibration_runs();
    test_bootloader();
    test_noise();
    return TEST_RESULT();
}
