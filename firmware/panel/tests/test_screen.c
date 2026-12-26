/* The screen's pages. Run without arguments for the checks. With a folder as
 * the argument it also writes every test picture there as a PPM file, which
 * tools/screen_images.py compares with docs/screens. */

#include <string.h>

#include "font.h"
#include "gfx.h"
#include "screen.h"
#include "test.h"

#define PIXELS (GFX_W * GFX_H)
#define GUARD 64
#define SENTINEL 0x5AA5

static uint16_t memory[PIXELS + 2 * GUARD];
static uint16_t *const fb = memory + GUARD;
static uint16_t other[PIXELS];
static screen scr, fresh;
static const char *folder;

static void guard_set(void)
{
    for (int i = 0; i < GUARD; i++) {
        memory[i] = SENTINEL;
        memory[GUARD + PIXELS + i] = SENTINEL;
    }
}

static void guard_check(void)
{
    for (int i = 0; i < GUARD; i++) {
        CHECK(memory[i] == SENTINEL);
        CHECK(memory[GUARD + PIXELS + i] == SENTINEL);
    }
}

/* ---- messages, sent as the link delivers them ---- */

static void send(screen *s, uint8_t type, const uint8_t *p, size_t n)
{
    ps_link_msg m = {.type = type, .len = (uint8_t)n};
    memcpy(m.payload, p, n);
    screen_apply(s, &m);
}

static void page(screen *s, int number)
{
    ps_msg_page m = {(uint8_t)number};
    uint8_t p[PS_LINK_PAYLOAD_MAX];
    send(s, PS_LINK_PAGE, p, ps_link_pack_page(p, &m));
}

static void set(screen *s, int slot, int value)
{
    ps_msg_param m = {(uint8_t)slot, (int16_t)value};
    uint8_t p[PS_LINK_PAYLOAD_MAX];
    send(s, PS_LINK_PARAM, p, ps_link_pack_param(p, &m));
}

static void say(screen *s, int slot, const char *t)
{
    ps_msg_text m = {.slot = (uint8_t)slot, .len = (uint8_t)strlen(t)};
    memcpy(m.text, t, m.len);
    uint8_t p[PS_LINK_PAYLOAD_MAX];
    size_t n = ps_link_pack_text(p, &m);
    CHECK(n > 0);
    send(s, PS_LINK_TEXT, p, n);
}

/* A drum-like shape, or with `full` the largest values everywhere. */
static void wave(screen *s, bool full, int columns)
{
    for (int first = 0; first < columns; first += PS_LINK_WAVE_PER_MSG) {
        ps_msg_wave m = {.first = (uint8_t)first};
        int left = columns - first;
        m.count = (uint8_t)(left < PS_LINK_WAVE_PER_MSG ? left
                                                       : PS_LINK_WAVE_PER_MSG);
        for (int i = 0; i < m.count; i++) {
            int c = first + i;
            int beat = c % 32;
            int a = 120 - beat * 4 + (c * 37 % 23);
            a = a < 4 ? 4 : a > 127 ? 127 : a;
            m.max[i] = (int8_t)(full ? 127 : a);
            m.min[i] = (int8_t)(full ? -128 : -(a * (8 + c % 5) / 12));
        }
        uint8_t p[PS_LINK_PAYLOAD_MAX];
        size_t n = ps_link_pack_wave(p, &m);
        CHECK(n > 0);
        send(s, PS_LINK_WAVE, p, n);
    }
}

/* Draws all that is pending; returns the bytes to send. */
static uint32_t draw_all(screen *s, uint16_t *buffer)
{
    screen_rect r;
    uint32_t bytes = 0;
    int rects = 0;
    while (screen_draw(s, buffer, &r)) {
        CHECK(r.x >= 0 && r.y >= 0 && r.w > 0 && r.h > 0);
        CHECK(r.x + r.w <= GFX_W && r.y + r.h <= GFX_H);
        bytes += (uint32_t)(r.w * r.h) * 2;
        if (++rects > SCREEN_ITEMS_MAX) {
            CHECK(!"screen_draw does not end");
            break;
        }
    }
    return bytes;
}

static void write_ppm(const char *name)
{
    char path[1024];
    snprintf(path, sizeof path, "%s/%s.ppm", folder, name);
    FILE *f = fopen(path, "wb");
    CHECK(f != NULL);
    if (f == NULL) {
        return;
    }
    fprintf(f, "P6\n%d %d\n255\n", GFX_W, GFX_H);
    for (int i = 0; i < PIXELS; i++) {
        uint8_t rgb[3];
        ps_link_rgb888(fb[i], &rgb[0], &rgb[1], &rgb[2]);
        fwrite(rgb, 1, 3, f);
    }
    fclose(f);
}

/* ---- the pictures ---- */

#define LONG "WWWWWWWWWWWWWWWWWWWWWWWW" /* 24, the longest name */

static void status(screen *s, const char *project, int bpm, int card)
{
    say(s, 0, project);
    set(s, 4, bpm);
    set(s, 5, card);
    set(s, 7, 0);
    set(s, 3, 100);
}

static void knobs(screen *s, const char *l1, const char *v1, int p1,
                  const char *l2, const char *v2, int p2, const char *l3,
                  const char *v3, int p3)
{
    say(s, 2, l1);
    say(s, 3, l2);
    say(s, 4, l3);
    say(s, 5, v1);
    say(s, 6, v2);
    say(s, 7, v3);
    set(s, 0, p1);
    set(s, 1, p2);
    set(s, 2, p3);
}

static void extreme_knobs(screen *s)
{
    knobs(s, LONG, LONG, 32767, LONG, LONG, -32768, LONG, LONG, 127);
}

static void play(screen *s)
{
    page(s, PS_LINK_PAGE_PLAY);
    status(s, "LIVE SET 3", 1200, SCREEN_CARD_READY);
    set(s, 6, SCREEN_PLAYING);
    knobs(s, "LEVEL", "-3.0 dB", 100, "PITCH", "+2", 72, "PAN", "C", 64);
    say(s, 1, "Amen break 170");
    set(s, 7, 1);
    set(s, 8, 96);
    set(s, 9, 84);
    set(s, 10, 6);
    set(s, 11, 0x3AFF);
    set(s, 12, 0x0041);
    set(s, 13, 1);
    say(s, 8, "0:01.82");
    say(s, 10, "0:05.64");
    say(s, 9, "GATE LOOP");
    wave(s, false, 128);
    set(s, 14, 322);
    set(s, 15, 40);
    set(s, 16, 930);
    set(s, 17, 500);
}

static void play_extreme(screen *s)
{
    page(s, PS_LINK_PAGE_PLAY);
    status(s, LONG, 32767, SCREEN_CARD_ERROR);
    set(s, 6, 32767);
    extreme_knobs(s);
    say(s, 1, LONG);
    set(s, 7, 32767);
    set(s, 8, 32767);
    set(s, 9, -32768);
    set(s, 10, 32767);
    set(s, 11, -1);
    set(s, 12, -1);
    set(s, 13, -1);
    say(s, 8, LONG);
    say(s, 9, LONG);
    say(s, 10, LONG);
    wave(s, true, 128);
    set(s, 14, 32767);
    set(s, 15, 0);
    set(s, 16, 32767);
    set(s, 17, 0);
}

static void edit(screen *s)
{
    page(s, PS_LINK_PAGE_SAMPLE_EDIT);
    status(s, "LIVE SET 3", 1740, SCREEN_CARD_BUSY);
    knobs(s, "START", "0.21 s", 12, "END", "4.87 s", 110, "LOOP", "2.00 s",
          52);
    say(s, 1, "Vocal chop 02");
    say(s, 8, "0:00.213");
    say(s, 9, "0:04.870");
    say(s, 10, "0:02.004");
    set(s, 8, 0);
    wave(s, false, 128);
    set(s, 14, 260);
    set(s, 15, 45);
    set(s, 16, 865);
    set(s, 17, 420);
}

/* One sample: every column alike. */
static void edit_one_sample(screen *s)
{
    page(s, PS_LINK_PAGE_SAMPLE_EDIT);
    status(s, LONG, 0, SCREEN_CARD_NONE);
    extreme_knobs(s);
    say(s, 1, LONG);
    say(s, 8, LONG);
    say(s, 9, LONG);
    say(s, 10, LONG);
    set(s, 8, 32767);
    for (int c = 0; c < 128; c += 31) {
        ps_msg_wave m = {.first = (uint8_t)c};
        m.count = (uint8_t)(128 - c < 31 ? 128 - c : 31);
        for (int i = 0; i < m.count; i++) {
            m.min[i] = m.max[i] = 40;
        }
        uint8_t p[PS_LINK_PAYLOAD_MAX];
        send(s, PS_LINK_WAVE, p, ps_link_pack_wave(p, &m));
    }
    set(s, 14, 1000);
    set(s, 15, 0);
    set(s, 16, 1000);
    set(s, 17, 0);
}

static void effect(screen *s)
{
    page(s, PS_LINK_PAGE_EFFECT);
    status(s, "LIVE SET 3", 1200, SCREEN_CARD_READY);
    knobs(s, "TIME", "1/8", 60, "FEEDBACK", "45%", 57, "MIX", "30%", 38);
    say(s, 1, "Tape echo");
    set(s, 8, SCREEN_FX_MASTER1);
    set(s, 9, 1);
}

static void effect_long(screen *s)
{
    page(s, PS_LINK_PAGE_EFFECT);
    status(s, LONG, 3000, SCREEN_CARD_READY);
    extreme_knobs(s);
    say(s, 1, "Chromatic pitch shifter");
    set(s, 8, 32767);
    set(s, 9, -32768);
}

static void pattern(screen *s)
{
    page(s, PS_LINK_PAGE_PATTERN);
    status(s, "LIVE SET 3", 920, SCREEN_CARD_READY);
    set(s, 6, SCREEN_PLAYING | SCREEN_RECORDING);
    knobs(s, "LENGTH", "4 bars", 8, "SHUFFLE", "54%", 68, "QUANT", "1/16",
          96);
    say(s, 1, "Verse groove");
    set(s, 8, 12);
    set(s, 9, 4);
    set(s, 10, 1);
    set(s, 11, 6);
    set(s, 12, 0x5551);
    say(s, 8, "1/16");
    say(s, 9, "SW 54%");
}

static void pattern_extreme(screen *s)
{
    page(s, PS_LINK_PAGE_PATTERN);
    status(s, LONG, 400, SCREEN_CARD_READY);
    extreme_knobs(s);
    say(s, 1, LONG);
    set(s, 8, 32767);
    set(s, 9, 32767);
    set(s, 10, 32767);
    set(s, 11, 15);
    set(s, 12, -1);
    say(s, 8, LONG);
    say(s, 9, LONG);
}

static void step(screen *s)
{
    static const int velocity[16] = {127, 0, 60, 0, 100, 0, 0, 40,
                                     127, 0, 60, 0, 100, 20, 80, 0};
    page(s, PS_LINK_PAGE_STEP);
    status(s, "LIVE SET 3", 920, SCREEN_CARD_READY);
    set(s, 6, SCREEN_PLAYING);
    knobs(s, "VELOCITY", "100", 100, "LENGTH", "1/16", 30, "PITCH", "0", 64);
    say(s, 1, "A3  Closed hat");
    set(s, 8, 4);
    set(s, 10, 0);
    set(s, 11, 9);
    for (int i = 0; i < 16; i++) {
        set(s, 16 + i, velocity[i]);
    }
    say(s, 8, "1/16");
}

static void step_extreme(screen *s)
{
    page(s, PS_LINK_PAGE_STEP);
    status(s, LONG, 9999, SCREEN_CARD_READY);
    extreme_knobs(s);
    say(s, 1, LONG);
    set(s, 8, 15);
    set(s, 10, 32767);
    set(s, 11, 15);
    for (int i = 0; i < 16; i++) {
        set(s, 16 + i, 32767);
    }
    say(s, 8, LONG);
}

static void mixer(screen *s)
{
    page(s, PS_LINK_PAGE_MIXER);
    status(s, "LIVE SET 3", 1200, SCREEN_CARD_READY);
    knobs(s, "LEVEL", "-4.5 dB", 92, "PAN", "L12", 52, "SEND", "20%", 26);
    static const int fader[5] = {104, 92, 110, 40, 100};
    static const int meter[5] = {80, 120, 60, 0, 101};
    for (int i = 0; i < 5; i++) {
        set(s, 8 + i, fader[i]);
        set(s, 16 + i, meter[i]);
    }
    set(s, 13, 1);
    say(s, 13, "-4.5");
}

static void mixer_extreme(screen *s)
{
    page(s, PS_LINK_PAGE_MIXER);
    status(s, LONG, 1200, SCREEN_CARD_READY);
    extreme_knobs(s);
    set(s, 3, 32767);
    for (int i = 0; i < 5; i++) {
        say(s, 8 + i, LONG);
        set(s, 8 + i, i % 2 ? -32768 : 32767);
        set(s, 16 + i, 32767);
    }
    set(s, 13, 32767);
    say(s, 13, LONG);
}

static void dj(screen *s)
{
    page(s, PS_LINK_PAGE_DJ);
    status(s, "LIVE SET 3", 1280, SCREEN_CARD_READY);
    knobs(s, "FILTER A", "0", 64, "FILTER B", "-20", 44, "CUE MIX", "50%",
          64);
    say(s, 8, "Night drive (edit)");
    say(s, 9, "Warehouse tool 04");
    set(s, 8, 1280);
    set(s, 9, 1265);
    set(s, 10, 420);
    set(s, 11, 30);
    set(s, 12, 1 | 8);
    set(s, 13, 30);
    set(s, 14, 1);
}

static void dj_extreme(screen *s)
{
    page(s, PS_LINK_PAGE_DJ);
    status(s, LONG, 1280, SCREEN_CARD_READY);
    extreme_knobs(s);
    say(s, 8, LONG);
    say(s, 9, LONG);
    set(s, 8, 32767);
    set(s, 9, -32768);
    set(s, 10, 32767);
    set(s, 11, 1000);
    set(s, 12, 15);
    set(s, 13, 32767);
    set(s, 14, 32767);
}

static void files(screen *s)
{
    static const char *const name[6] = {"Drums", "Vocals", "break_170.wav",
                                        "chord stab.wav", "kick deep.wav",
                                        "riser 8 bar.aiff"};
    page(s, PS_LINK_PAGE_FILES);
    status(s, "LIVE SET 3", 1200, SCREEN_CARD_READY);
    knobs(s, "PREVIEW", "-6 dB", 90, "SORT", "NAME", 0, "TARGET", "B7", 40);
    say(s, 1, "/SAMPLES");
    for (int i = 0; i < 6; i++) {
        say(s, 8 + i, name[i]);
    }
    set(s, 8, 2);
    set(s, 9, 3);
    set(s, 10, 48);
    set(s, 11, 0);
}

static void files_extreme(screen *s)
{
    page(s, PS_LINK_PAGE_FILES);
    status(s, LONG, 1200, SCREEN_CARD_BUSY);
    extreme_knobs(s);
    say(s, 1, LONG);
    for (int i = 0; i < 6; i++) {
        say(s, 8 + i, LONG);
    }
    set(s, 8, 5);
    set(s, 9, 32767);
    set(s, 10, 32767);
    set(s, 11, 32767);
}

static void settings(screen *s)
{
    static const char *const name[4] = {"Pad curve", "Sensitivity",
                                        "MIDI clock", "Brightness"};
    static const char *const value[4] = {"SOFT", "72", "SEND", "60%"};
    page(s, PS_LINK_PAGE_SETTINGS);
    status(s, "LIVE SET 3", 1200, SCREEN_CARD_READY);
    knobs(s, "SENS", "72", 72, "CURVE", "SOFT", 64, "LEDS", "60%", 76);
    for (int i = 0; i < 4; i++) {
        say(s, 8 + i, name[i]);
        say(s, 12 + i, value[i]);
    }
    set(s, 8, 0);
    set(s, 10, 11);
    set(s, 11, 2);
}

static void settings_extreme(screen *s)
{
    page(s, PS_LINK_PAGE_SETTINGS);
    status(s, LONG, 1200, SCREEN_CARD_READY);
    extreme_knobs(s);
    say(s, 1, LONG);
    for (int i = 0; i < 4; i++) {
        say(s, 8 + i, LONG);
        say(s, 12 + i, LONG);
    }
    set(s, 8, 32767);
    set(s, 10, 32767);
    set(s, 11, -32768);
}

static void message(screen *s)
{
    page(s, PS_LINK_PAGE_MESSAGE);
    status(s, "LIVE SET 3", 1200, SCREEN_CARD_BUSY);
    say(s, 1, "Saving");
    say(s, 8, "Writing project to card");
    say(s, 9, "Do not switch off");
    set(s, 8, SCREEN_MESSAGE_INFO);
    set(s, 9, 640);
}

static void message_error(screen *s)
{
    page(s, PS_LINK_PAGE_MESSAGE);
    status(s, LONG, 1200, SCREEN_CARD_ERROR);
    extreme_knobs(s);
    say(s, 1, "Card write failed badly");
    for (int i = 0; i < 4; i++) {
        say(s, 8 + i, LONG);
    }
    set(s, 8, SCREEN_MESSAGE_ERROR);
    set(s, 9, 32767);
}

static void message_warning(screen *s)
{
    page(s, PS_LINK_PAGE_MESSAGE);
    status(s, "LIVE SET 3", 1200, SCREEN_CARD_READY);
    say(s, 1, "Pad 7 weak");
    say(s, 8, "It was pressed far less");
    say(s, 9, "than the others.");
    say(s, 10, "Calibrate it again.");
    set(s, 8, SCREEN_MESSAGE_WARNING);
}

static void empty_play(screen *s)
{
    page(s, PS_LINK_PAGE_PLAY);
}

static void starting(screen *s)
{
    (void)s;
}

typedef struct {
    const char *name;
    void (*fill)(screen *);
    bool linked;
    uint8_t power;
} picture;

static const picture pictures[] = {
    {"play", play, true, PS_LINK_POWER_3A},
    {"play-extreme", play_extreme, true, PS_LINK_POWER_DEFAULT},
    {"play-empty", empty_play, true, PS_LINK_POWER_1A5},
    {"play-no-link", play, false, PS_LINK_POWER_1A5},
    {"edit", edit, true, PS_LINK_POWER_3A},
    {"edit-one-sample", edit_one_sample, true, PS_LINK_POWER_3A},
    {"effect", effect, true, PS_LINK_POWER_3A},
    {"effect-long", effect_long, true, PS_LINK_POWER_3A},
    {"pattern", pattern, true, PS_LINK_POWER_3A},
    {"pattern-extreme", pattern_extreme, true, PS_LINK_POWER_3A},
    {"step", step, true, PS_LINK_POWER_3A},
    {"step-extreme", step_extreme, true, PS_LINK_POWER_3A},
    {"mixer", mixer, true, PS_LINK_POWER_3A},
    {"mixer-extreme", mixer_extreme, true, PS_LINK_POWER_3A},
    {"dj", dj, true, PS_LINK_POWER_3A},
    {"dj-extreme", dj_extreme, true, PS_LINK_POWER_3A},
    {"files", files, true, PS_LINK_POWER_3A},
    {"files-extreme", files_extreme, true, PS_LINK_POWER_3A},
    {"settings", settings, true, PS_LINK_POWER_3A},
    {"settings-extreme", settings_extreme, true, PS_LINK_POWER_3A},
    {"message", message, true, PS_LINK_POWER_3A},
    {"message-warning", message_warning, true, PS_LINK_POWER_3A},
    {"message-error", message_error, true, PS_LINK_POWER_3A},
    {"starting", starting, false, PS_LINK_POWER_DEFAULT},
};

#define PICTURES (sizeof pictures / sizeof *pictures)

static void build(screen *s, const picture *p)
{
    screen_init(s);
    screen_set_link(s, p->linked);
    screen_set_power(s, p->power);
    p->fill(s);
}

static void test_pictures(void)
{
    uint32_t most = 0;
    for (size_t i = 0; i < PICTURES; i++) {
        build(&scr, &pictures[i]);
        memset(fb, 0x55, PIXELS * 2); /* whatever was there before */
        screen_rect r;
        CHECK(screen_draw(&scr, fb, &r));
        CHECK(r.x == 0 && r.y == 0 && r.w == GFX_W && r.h == GFX_H);
        CHECK(!screen_draw(&scr, fb, &r));
        CHECK_EQ_I64(scr.cut, 0); /* no text ran past its box */
        most = scr.pixels > most ? scr.pixels : most;
        guard_check();
        if (folder != NULL) {
            write_ppm(pictures[i].name);
        }
    }
    /* The operation count of a whole page: at most three screens of pixels. */
    CHECK(most <= 3 * PIXELS);
    printf("whole page: at most %lu pixels written\n", (unsigned long)most);
}

/* Items of a page must not overlap, or an update would damage its neighbour. */
static void test_items_apart(void)
{
    for (size_t i = 0; i < PICTURES; i++) {
        build(&scr, &pictures[i]);
        draw_all(&scr, fb);
        for (int a = 0; a < scr.items; a++) {
            screen_rect p = scr.item[a].box;
            CHECK(p.x >= 0 && p.y >= 0 && p.x + p.w <= GFX_W &&
                  p.y + p.h <= GFX_H);
            for (int b = a + 1; b < scr.items; b++) {
                screen_rect q = scr.item[b].box;
                CHECK(p.x + p.w <= q.x || q.x + q.w <= p.x ||
                      p.y + p.h <= q.y || q.y + q.h <= p.y);
            }
        }
    }
}

static uint32_t rng = 1;

static uint32_t rnd(uint32_t n)
{
    rng = rng * 1103515245u + 12345u;
    return (rng >> 8) % n;
}

/* A valid PARAM, TEXT or WAVE with any content. */
static void random_update(screen *s)
{
    uint32_t what = rnd(10);
    if (what < 6) {
        int v = rnd(3) == 0 ? (int)rnd(65536) - 32768 : (int)rnd(1200) - 100;
        set(s, (int)rnd(32), v);
    } else if (what < 9) {
        char t[PS_LINK_TEXT_MAX + 1];
        int n = (int)rnd(PS_LINK_TEXT_MAX + 1);
        for (int i = 0; i < n; i++) {
            t[i] = (char)(0x20 + rnd(95));
        }
        t[n] = '\0';
        say(s, (int)rnd(16), t);
    } else {
        ps_msg_wave m = {.first = (uint8_t)rnd(128), .count = 1};
        m.min[0] = (int8_t)(-(int)rnd(129));
        m.max[0] = (int8_t)rnd(128);
        uint8_t p[PS_LINK_PAYLOAD_MAX];
        send(s, PS_LINK_WAVE, p, ps_link_pack_wave(p, &m));
    }
}

/* Redrawing only what changed gives the same picture as drawing afresh. */
static void test_updates_match_fresh(void)
{
    for (int number = 0; number < PS_LINK_PAGE_COUNT; number++) {
        screen_init(&scr);
        page(&scr, number);
        draw_all(&scr, fb);
        for (int round = 0; round < 60; round++) {
            for (int i = (int)rnd(6); i >= 0; i--) {
                random_update(&scr);
            }
            screen_set_link(&scr, rnd(4) != 0);
            screen_set_power(&scr, (uint8_t)rnd(3));
            draw_all(&scr, fb);
            fresh = scr;
            fresh.shown = -1;
            fresh.clean = false;
            draw_all(&fresh, other);
            CHECK(memcmp(fb, other, sizeof other) == 0);
        }
        CHECK_EQ_I64(scr.cut, 0);
    }
    guard_check();
}

/* Anything at all from the link, the buffer's guards stay whole. */
static void test_garbage(void)
{
    screen_init(&scr);
    for (int i = 0; i < 40000; i++) {
        ps_link_msg m;
        m.type = (uint8_t)(rnd(4) == 0 ? rnd(256) : 0x21 + rnd(4));
        m.seq = 0;
        m.len = (uint8_t)rnd(256);
        for (int b = 0; b < PS_LINK_PAYLOAD_MAX; b++) {
            m.payload[b] = (uint8_t)rnd(256);
        }
        if (rnd(2)) { /* lengths and first bytes that are more often valid */
            m.len = m.type == PS_LINK_PAGE    ? 1
                    : m.type == PS_LINK_PARAM ? 3
                    : (uint8_t)(2 + rnd(24));
            m.payload[0] %= 40;
            if (m.type == PS_LINK_TEXT) {
                m.payload[1] = (uint8_t)(m.len - 2);
                for (int b = 2; b < m.len; b++) {
                    m.payload[b] = (uint8_t)(0x20 + rnd(95));
                }
            }
        }
        screen_apply(&scr, &m);
        if (i % 16 == 0) {
            screen_set_power(&scr, (uint8_t)rnd(256));
            draw_all(&scr, fb);
        }
    }
    CHECK_EQ_I64(scr.cut, 0);
    guard_check();
}

/* A position step on the play and edit pages redraws little. */
static void test_step_is_small(void)
{
    static const struct {
        const char *name;
        void (*fill)(screen *);
        bool meters;
    } cases[] = {{"play", play, true}, {"edit", edit, false}};
    for (int c = 0; c < 2; c++) {
        screen_init(&scr);
        screen_set_link(&scr, true);
        cases[c].fill(&scr);
        draw_all(&scr, fb);
        uint32_t worst = 0;
        /* 30 updates a second through a 5 s sample: 7 steps of 1000 each. The
         * last goes back to the start, as a loop does. */
        for (int at = 7; at <= 1000; at += 7) {
            set(&scr, 14, at > 994 ? 0 : at);
            if (cases[c].meters) {
                set(&scr, 8, at % 128);
                set(&scr, 9, (at * 3) % 128);
                char t[16];
                snprintf(t, sizeof t, "0:0%d.%02d", at / 200, at % 100);
                say(&scr, 8, t);
            }
            uint32_t bytes = draw_all(&scr, fb);
            worst = bytes > worst ? bytes : worst;
        }
        printf("%s page: at most %lu bytes a frame\n", cases[c].name,
               (unsigned long)worst);
        CHECK(worst <= (cases[c].meters ? 12000u : 2000u));
    }
}

static void test_text_stays_in_its_box(void)
{
    for (int i = 0; i < PIXELS; i++) {
        fb[i] = SENTINEL;
    }
    gfx g;
    gfx_init(&g, fb);
    gfx_text(&g, 10, 10, 100, GFX_SMALL, GFX_CENTRE, 0xFFFF, LONG);
    gfx_text(&g, 10, 40, 100, GFX_LARGE, GFX_RIGHT, 0xFFFF, LONG);
    gfx_text(&g, 10, 90, 9, GFX_SMALL, GFX_LEFT, 0xFFFF, LONG);
    CHECK_EQ_I64(g.cut, 0);
    for (int y = 0; y < GFX_H; y++) {
        for (int x = 0; x < GFX_W; x++) {
            if (fb[y * GFX_W + x] != SENTINEL) {
                CHECK(x >= 10 && x < 110 &&
                      ((y >= 10 && y < 26) || (y >= 40 && y < 72)));
            }
        }
    }
    CHECK_EQ_I64(gfx_text_fits(gfx_text_width(24, GFX_SMALL), GFX_SMALL), 24);
    CHECK_EQ_I64(gfx_text_fits(gfx_text_width(24, GFX_SMALL) - 1, GFX_SMALL),
                 23);
    /* Fills are cut at the screen's edges. */
    gfx_fill(&g, -100, -100, 1000, 1000, 0);
    gfx_fill(&g, 320, 240, 5, 5, 1);
    CHECK_EQ_I64(g.pixels > 0, 1);
    guard_check();
}

static void test_font(void)
{
    for (int c = 0; c < 256; c++) {
        CHECK_EQ_I64(strlen(font_glyph((char)c)), FONT_W * FONT_H);
    }
    const char *unknown = font_glyph('\t');
    CHECK(font_glyph((char)0xE9) == unknown);
    CHECK(strchr(unknown, '#') != NULL);
    for (int c = 0x21; c < 0x80; c++) { /* every one visible and its own */
        CHECK(strchr(font_glyph((char)c), '#') != NULL);
        for (int d = 0x21; d < c; d++) {
            CHECK(strcmp(font_glyph((char)c), font_glyph((char)d)) != 0);
        }
    }
}

int main(int argc, char **argv)
{
    folder = argc > 1 ? argv[1] : NULL;
    guard_set();
    test_font();
    test_text_stays_in_its_box();
    test_pictures();
    test_items_apart();
    test_updates_match_fresh();
    test_garbage();
    test_step_is_small();
    return TEST_RESULT();
}
