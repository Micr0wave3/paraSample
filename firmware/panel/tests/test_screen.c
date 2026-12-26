/* The screen's pages. Run without arguments for the checks. With a folder as
 * the argument it also writes every test picture there as a PPM file, which
 * tools/screen_images.py compares with docs/screens. */

#include <stdlib.h>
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

static void marks(screen *s, int total, int step)
{
    for (int first = 0; first < total; first += PS_LINK_MARKS_PER_MSG) {
        ps_msg_marks m = {.total = (uint8_t)total, .first = (uint8_t)first};
        int left = total - first;
        m.count = (uint8_t)(left < PS_LINK_MARKS_PER_MSG
                                ? left
                                : PS_LINK_MARKS_PER_MSG);
        for (int i = 0; i < m.count; i++) {
            m.at[i] = (uint16_t)((first + i) * step);
        }
        uint8_t p[PS_LINK_PAYLOAD_MAX];
        size_t n = ps_link_pack_marks(p, &m);
        CHECK(n > 0);
        send(s, PS_LINK_MARKS, p, n);
    }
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
    status(s, "LIVE SET 3", 1200, PS_LINK_CARD_READY);
    set(s, 6, PS_LINK_PLAYING);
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
    status(s, LONG, 32767, PS_LINK_CARD_ERROR);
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
    status(s, "LIVE SET 3", 1740, PS_LINK_CARD_BUSY);
    knobs(s, "START", "0.21 s", 12, "END", "4.87 s", 110, "LOOP", "2.00 s",
          52);
    say(s, 1, "Vocal chop 02");
    say(s, 8, "0:00.213");
    say(s, 9, "0:04.870");
    say(s, 10, "0:02.004");
    say(s, 11, "FULL");
    say(s, 12, "0:00.000");
    say(s, 13, "0:05.640");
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
    status(s, LONG, 0, PS_LINK_CARD_NONE);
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

/* Zoomed in, sliced by transients. */
static void edit_chop(screen *s)
{
    edit(s);
    say(s, 11, "x4");
    say(s, 12, "0:01.410");
    say(s, 13, "0:02.820");
    marks(s, 9, 118);
    set(s, 9, 3);
    set(s, 10, 354);
    set(s, 11, 472);
    set(s, 12, 16);
}

static void edit_chop_extreme(screen *s)
{
    edit_one_sample(s);
    say(s, 11, LONG);
    say(s, 12, "16:39.999");
    say(s, 13, "16:39.999");
    marks(s, 64, 15);
    set(s, 9, 32767);
    set(s, 10, 945);
    set(s, 11, 32767);
    set(s, 12, 32767);
}

/* The longest times a sample can have. */
static void edit_long(screen *s)
{
    edit_chop(s);
    say(s, 1, "Field recording night");
    say(s, 8, "16:39.999");
    say(s, 9, "16:39.999");
    say(s, 10, "16:39.999");
    say(s, 12, "16:39.999");
    say(s, 13, "16:39.999");
    marks(s, 64, 15);
    set(s, 9, 63);
    set(s, 12, 64);
}

static void effect(screen *s)
{
    page(s, PS_LINK_PAGE_EFFECT);
    status(s, "LIVE SET 3", 1200, PS_LINK_CARD_READY);
    knobs(s, "TIME", "1/8", 60, "FEEDBACK", "45%", 57, "MIX", "30%", 38);
    say(s, 8, "Filter + drive");
    say(s, 9, "Bit crusher");
    say(s, 10, "Tape echo");
    say(s, 11, "Plate");
    say(s, 12, "Noise gate");
    set(s, 8, PS_LINK_FX_MASTER1);
    set(s, 9, 0x15);
}

static void effect_long(screen *s)
{
    page(s, PS_LINK_PAGE_EFFECT);
    status(s, LONG, 3000, PS_LINK_CARD_READY);
    extreme_knobs(s);
    say(s, 8, "Chromatic pitch shifter");
    say(s, 9, LONG);
    say(s, 10, LONG);
    say(s, 11, "Time-control delay");
    say(s, 12, "Chromatic pitch shifter");
    set(s, 8, 32767);
    set(s, 9, 0);
}

static void pattern(screen *s)
{
    page(s, PS_LINK_PAGE_PATTERN);
    status(s, "LIVE SET 3", 920, PS_LINK_CARD_READY);
    set(s, 6, PS_LINK_PLAYING | PS_LINK_RECORDING);
    knobs(s, "LENGTH", "4 bars", 8, "SHUFFLE", "54%", 68, "QUANT", "1/16",
          96);
    say(s, 1, "Verse groove");
    set(s, 8, 12);
    set(s, 9, 4);
    set(s, 10, 1);
    set(s, 11, 6);
    set(s, 12, 0x5551);
    set(s, 13, 13);
    set(s, 14, 1);
}

static void pattern_extreme(screen *s)
{
    page(s, PS_LINK_PAGE_PATTERN);
    status(s, LONG, 400, PS_LINK_CARD_READY);
    extreme_knobs(s);
    say(s, 1, LONG);
    set(s, 8, 32767);
    set(s, 9, 32767);
    set(s, 10, 32767);
    set(s, 11, 15);
    set(s, 12, -1);
    set(s, 13, 32767);
    set(s, 14, 32767);
    say(s, 10, "-16:00");
    say(s, 11, LONG);
    set(s, 15, -1);
    set(s, 16, -1);
}

static void step(screen *s)
{
    static const int velocity[16] = {127, 0, 60, 0, 100, 0, 0, 40,
                                     127, 0, 60, 0, 100, 20, 80, 0};
    page(s, PS_LINK_PAGE_STEP);
    status(s, "LIVE SET 3", 920, PS_LINK_CARD_READY);
    set(s, 6, PS_LINK_PLAYING);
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
    status(s, LONG, 9999, PS_LINK_CARD_READY);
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
    status(s, "LIVE SET 3", 1200, PS_LINK_CARD_READY);
    knobs(s, "LEVEL", "-4.5 dB", 92, "PAN", "L12", 52, "SEND", "20%", 26);
    static const int fader[5] = {104, 92, 110, 40, 100};
    static const int meter[5] = {80, 120, 60, 0, 101};
    for (int i = 0; i < 5; i++) {
        set(s, 8 + i, fader[i]);
        set(s, 16 + i, meter[i]);
    }
    set(s, 13, 1);
    set(s, 14, 8);
    say(s, 13, "-4.5");
}

static void mixer_extreme(screen *s)
{
    page(s, PS_LINK_PAGE_MIXER);
    status(s, LONG, 1200, PS_LINK_CARD_READY);
    extreme_knobs(s);
    set(s, 3, 32767);
    for (int i = 0; i < 5; i++) {
        say(s, 8 + i, LONG);
        set(s, 8 + i, i % 2 ? -32768 : 32767);
        set(s, 16 + i, 32767);
    }
    set(s, 13, 32767);
    set(s, 14, -1);
    say(s, 13, LONG);
}

static void dj(screen *s)
{
    page(s, PS_LINK_PAGE_DJ);
    status(s, "LIVE SET 3", 1280, PS_LINK_CARD_READY);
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
    say(s, 10, "-3:12");
    say(s, 11, "-5:47");
    set(s, 15, 0x0B);
    set(s, 16, 0x01);
}

static void dj_extreme(screen *s)
{
    page(s, PS_LINK_PAGE_DJ);
    status(s, LONG, 1280, PS_LINK_CARD_READY);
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
    status(s, "LIVE SET 3", 1200, PS_LINK_CARD_READY);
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
    status(s, LONG, 1200, PS_LINK_CARD_BUSY);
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
    status(s, "LIVE SET 3", 1200, PS_LINK_CARD_READY);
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
    status(s, LONG, 1200, PS_LINK_CARD_READY);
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
    status(s, "LIVE SET 3", 1200, PS_LINK_CARD_BUSY);
    say(s, 1, "Saving");
    say(s, 8, "Writing project to card");
    say(s, 9, "Do not switch off");
    set(s, 8, PS_LINK_MESSAGE_INFO);
    set(s, 9, 640);
}

static void message_error(screen *s)
{
    page(s, PS_LINK_PAGE_MESSAGE);
    status(s, LONG, 1200, PS_LINK_CARD_ERROR);
    extreme_knobs(s);
    say(s, 1, "Card write failed badly");
    for (int i = 0; i < 4; i++) {
        say(s, 8 + i, LONG);
    }
    set(s, 8, PS_LINK_MESSAGE_ERROR);
    set(s, 9, 32767);
}

static void message_warning(screen *s)
{
    page(s, PS_LINK_PAGE_MESSAGE);
    status(s, "LIVE SET 3", 1200, PS_LINK_CARD_READY);
    say(s, 1, "Pad 7 weak");
    say(s, 8, "It was pressed far less");
    say(s, 9, "than the others.");
    say(s, 10, "Calibrate it again.");
    set(s, 8, PS_LINK_MESSAGE_WARNING);
}

static void sample(screen *s)
{
    page(s, PS_LINK_PAGE_SAMPLE);
    status(s, "LIVE SET 3", 1200, PS_LINK_CARD_BUSY);
    set(s, 6, PS_LINK_RECORDING);
    knobs(s, "INPUT", "+6 dB", 80, "THRESH", "-30 dB", 40, "MONITOR", "ON",
          127);
    set(s, 7, 1);
    set(s, 8, PS_LINK_SOURCE_LINE);
    set(s, 9, 1);
    set(s, 10, 92);
    set(s, 11, 70);
    set(s, 12, 108);
    set(s, 13, 127);
    set(s, 14, 2);
    set(s, 15, 40);
    set(s, 16, PS_LINK_SAMPLING_RECORDING);
    set(s, 17, 4);
    say(s, 8, "0:12.3");
    say(s, 9, "15:47.7");
}

/* Waiting for a sound on a microphone. */
static void sample_waiting(screen *s)
{
    sample(s);
    set(s, 6, 0);
    set(s, 8, PS_LINK_SOURCE_MIC);
    set(s, 9, 0);
    set(s, 10, 12);
    set(s, 12, 20);
    set(s, 14, 0);
    set(s, 16, PS_LINK_SAMPLING_WAITING);
    say(s, 8, "0:00.0");
    say(s, 9, "16:00.0");
}

static void sample_skip_back(screen *s)
{
    sample(s);
    set(s, 6, PS_LINK_PLAYING);
    set(s, 8, PS_LINK_SOURCE_SKIP_BACK);
    set(s, 15, -1);
    set(s, 16, PS_LINK_SAMPLING_READY);
    say(s, 8, "0:40.0");
    say(s, 9, "--");
}

static void sample_extreme(screen *s)
{
    page(s, PS_LINK_PAGE_SAMPLE);
    status(s, LONG, 32767, PS_LINK_CARD_READY);
    extreme_knobs(s);
    set(s, 7, 32767);
    for (int slot = 8; slot <= 17; slot++) {
        set(s, slot, 32767);
    }
    set(s, 16, PS_LINK_SAMPLING_RECORDING);
    say(s, 8, LONG);
    say(s, 9, LONG);
}

static void looper(screen *s)
{
    page(s, PS_LINK_PAGE_LOOPER);
    status(s, "LIVE SET 3", 920, PS_LINK_CARD_READY);
    set(s, 6, PS_LINK_PLAYING);
    knobs(s, "LEVEL", "-3 dB", 100, "FEEDBACK", "80%", 102, "FX SEND", "20%",
          25);
    set(s, 8, PS_LINK_LOOPER_OVERDUBBING);
    set(s, 9, 4);
    set(s, 10, 560);
    set(s, 11, 3);
    set(s, 12, PS_LINK_UNDO_UNDO);
    set(s, 13, 100);
    say(s, 8, "3.2");
}

static void looper_extreme(screen *s)
{
    page(s, PS_LINK_PAGE_LOOPER);
    status(s, LONG, 400, PS_LINK_CARD_READY);
    extreme_knobs(s);
    for (int slot = 8; slot <= 13; slot++) {
        set(s, slot, 32767);
    }
    set(s, 8, PS_LINK_LOOPER_RECORDING);
    say(s, 8, LONG);
}

static void looper_empty(screen *s)
{
    page(s, PS_LINK_PAGE_LOOPER);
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
    {"edit-chop", edit_chop, true, PS_LINK_POWER_3A},
    {"edit-chop-extreme", edit_chop_extreme, true, PS_LINK_POWER_3A},
    {"edit-long", edit_long, true, PS_LINK_POWER_3A},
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
    {"sample", sample, true, PS_LINK_POWER_3A},
    {"sample-waiting", sample_waiting, true, PS_LINK_POWER_3A},
    {"sample-skip-back", sample_skip_back, true, PS_LINK_POWER_3A},
    {"sample-extreme", sample_extreme, true, PS_LINK_POWER_3A},
    {"looper", looper, true, PS_LINK_POWER_3A},
    {"looper-extreme", looper_extreme, true, PS_LINK_POWER_3A},
    {"looper-empty", looper_empty, true, PS_LINK_POWER_3A},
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
    } else if (rnd(3) == 0) {
        marks(s, (int)rnd(65), (int)rnd(16));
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
        if (rnd(16) == 0) {
            m.type = PS_LINK_MARKS;
        }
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

/* The rule of twice the size, pixel by pixel, as a reference. */
static bool lit(const char *glyph, unsigned level, int x, int y)
{
    if (x < 0 || y < 0 || x >= FONT_W << level || y >= FONT_H << level) {
        return false;
    }
    if (level == 0) {
        return glyph[y * FONT_W + x] == '#';
    }
    unsigned l = level - 1;
    int sx = x / 2, sy = y / 2;
    int dx = x % 2 ? 1 : -1, dy = y % 2 ? 1 : -1;
    return lit(glyph, l, sx, sy) ||
           (lit(glyph, l, sx + dx, sy) && lit(glyph, l, sx, sy + dy) &&
            !lit(glyph, l, sx + dx, sy + dy));
}

static void test_font_rows(void)
{
    for (int c = 0; c < 256; c++) {
        for (unsigned level = 0; level <= 2; level++) {
            uint32_t rows[FONT_ROWS_MAX];
            font_rows((char)c, level, rows);
            bool same = true;
            for (int y = 0; y < FONT_H << level; y++) {
                for (int x = 0; x < 32; x++) {
                    same = same && (rows[y] >> x & 1) ==
                                       lit(font_glyph((char)c), level, x, y);
                }
            }
            CHECK(same);
        }
    }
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

/* ---- review fixes ---- */

static void copy_rect(uint16_t *to, const uint16_t *from, screen_rect r)
{
    for (int y = r.y; y < r.y + r.h; y++) {
        memcpy(&to[y * GFX_W + r.x], &from[y * GFX_W + r.x],
               (size_t)r.w * 2);
    }
}

/* The display holds only what the returned rectangles carried. */
static void test_rectangles_cover_changes(void)
{
    static uint16_t display[PIXELS];
    for (int number = 0; number < PS_LINK_PAGE_COUNT; number++) {
        screen_init(&scr);
        page(&scr, number);
        screen_rect r;
        while (screen_draw(&scr, fb, &r)) {
            copy_rect(display, fb, r);
        }
        for (int round = 0; round < 150; round++) {
            for (int i = (int)rnd(4); i >= 0; i--) {
                random_update(&scr);
            }
            /* Now and then more arrives before all is drawn. */
            int draws = rnd(4) == 0 ? (int)rnd(3) : 1000;
            while (draws-- > 0 && screen_draw(&scr, fb, &r)) {
                copy_rect(display, fb, r);
            }
            if (draws < 0) {
                continue;
            }
            fresh = scr;
            fresh.shown = -1;
            fresh.clean = false;
            draw_all(&fresh, other);
            bool same = memcmp(display, other, sizeof other) == 0;
            CHECK(same);
            if (!same) {
                return;
            }
        }
    }
}

/* Whether changing the last of `max` characters in a slot changes the
 * picture: it does only if all of them are shown. */
static bool shows(void (*fill)(screen *), int slot, int max)
{
    char t[PS_LINK_TEXT_MAX + 1];
    memset(t, 'A', (size_t)max);
    t[max] = '\0';
    screen_init(&scr);
    screen_set_link(&scr, true);
    fill(&scr);
    say(&scr, slot, t);
    draw_all(&scr, fb);
    memcpy(other, fb, sizeof other);
    t[max - 1] = 'B';
    say(&scr, slot, t);
    draw_all(&scr, fb);
    return memcmp(other, fb, sizeof other) != 0;
}

/* The longest times of a 16 minute sample, for each selected mark. */
static void test_longest_times(void)
{
    for (int mark = 0; mark < 3; mark++) {
        screen_init(&scr);
        screen_set_link(&scr, true);
        edit(&scr);
        set(&scr, 8, mark);
        for (int slot = 8; slot <= 10; slot++) {
            say(&scr, slot, "16:39.999");
        }
        draw_all(&scr, fb);
        for (int slot = 8; slot <= 10; slot++) {
            memcpy(other, fb, sizeof other);
            say(&scr, slot, "16:39.998");
            draw_all(&scr, fb);
            CHECK(memcmp(other, fb, sizeof other) != 0);
            say(&scr, slot, "16:39.999");
            draw_all(&scr, fb);
        }
    }
}

static bool column_is(int x, int y0, int y1, uint16_t colour)
{
    for (int y = y0; y < y1; y++) {
        if (fb[y * GFX_W + x] != colour) {
            return false;
        }
    }
    return true;
}

/* Six clear columns after a full project name, before the transport symbols. */
static void test_status_gap_and_transport(void)
{
    screen_init(&scr);
    screen_set_link(&scr, true);
    play(&scr);
    say(&scr, 0, "WWWWWWWWWW");
    set(&scr, 6, PS_LINK_RECORDING);
    draw_all(&scr, fb);
    uint16_t band = fb[GFX_W * 1 + 319];
    int last_name = 0;
    for (int x = 56; x < 180; x++) {
        if (!column_is(x, 0, 20, band)) {
            last_name = x;
        }
    }
    int first_symbol = last_name + 1;
    while (first_symbol < 260 && column_is(first_symbol, 0, 20, band)) {
        first_symbol++;
    }
    CHECK(first_symbol - last_name - 1 >= 6);
    /* Recording while playing shows both, so more than recording alone. */
    memcpy(other, fb, sizeof other);
    set(&scr, 6, PS_LINK_RECORDING | PS_LINK_PLAYING);
    draw_all(&scr, fb);
    CHECK(memcmp(other, fb, sizeof other) != 0);
}

/* Bytes of the worst of 300 frames of one kind of change. */
static uint32_t worst_frame(void (*fill)(screen *), void (*change)(int))
{
    screen_init(&scr);
    screen_set_link(&scr, true);
    fill(&scr);
    change(0);
    draw_all(&scr, fb);
    uint32_t worst = 0;
    for (int f = 1; f <= 300; f++) {
        change(f);
        uint32_t bytes = draw_all(&scr, fb);
        worst = bytes > worst ? bytes : worst;
    }
    return worst;
}

/* A value that runs over its range and jumps back, as a fast turn does. */
static int sweep(int f, int range)
{
    return f % 40 == 39 ? 0 : f * 11 % range;
}

static void sayf(int slot, const char *format, int v)
{
    char t[PS_LINK_TEXT_MAX + 1];
    snprintf(t, sizeof t, format, v);
    say(&scr, slot, t);
}

static void turn_knob(int f, int knob)
{
    set(&scr, knob, sweep(f, 128));
    sayf(5 + knob, "%d%%", sweep(f, 101));
}

static void change_all_knobs(int f)
{
    for (int k = 0; k < 3; k++) {
        turn_knob(f, k);
    }
}

static void change_play(int f)
{
    set(&scr, 14, f * 7 % 1000);
    set(&scr, 8, f * 37 % 128);
    set(&scr, 9, f * 53 % 128);
    sayf(8, "0:%05d", f);
    set(&scr, 10, f % 17);
    set(&scr, 12, 1 << f % 15);
    set(&scr, 13, f % 2 * 3);
}

static void change_edit(int f)
{
    int mark = f / 100 % 3;
    set(&scr, 8, 0);
    set(&scr, 15 + mark, sweep(f, 1000));
    sayf(8, "16:%06d", f);
    turn_knob(f, mark);
}

static void change_dj_controls(int f)
{
    set(&scr, 13, sweep(f, 128));
    turn_knob(f, 0);
    set(&scr, 10, f * 3 % 1000);
    set(&scr, 11, f * 5 % 1000);
}

static void change_dj_tempo(int f)
{
    set(&scr, 8, 1200 + f % 100);
    set(&scr, 4, 1200 + f % 100);
    set(&scr, 10, f * 3 % 1000);
    set(&scr, 11, f * 5 % 1000);
}

static void change_mixer(int f)
{
    set(&scr, 9, sweep(f, 128));
    sayf(13, "-%d.5", f % 60);
    turn_knob(f, 0);
    for (int i = 0; i < 5; i++) {
        set(&scr, 16 + i, f % 2 * 127);
    }
}

static void change_mixer_strip(int f)
{
    set(&scr, 13, f % 5);
    sayf(13, "-%d.5", f % 60);
}

static void change_files_cursor(int f)
{
    set(&scr, 8, f % 6);
}

static void change_settings_cursor(int f)
{
    set(&scr, 8, f % 4);
}

static void change_settings_value(int f)
{
    sayf(12, "%d%%", f % 101);
    turn_knob(f, 0);
}

static void change_step(int f)
{
    set(&scr, 11, f % 16);
    set(&scr, 8, f / 3 % 16);
}

static void change_status(int f)
{
    set(&scr, 4, 800 + f);
    set(&scr, 3, f % 128);
}

static void change_slice(int f)
{
    set(&scr, 9, f % 9);
    set(&scr, 10, f % 9 * 118);
    set(&scr, 11, f % 9 * 118 + 118);
}

static void change_recording(int f)
{
    set(&scr, 10, f * 37 % 128);
    set(&scr, 11, f * 53 % 128);
    set(&scr, 12, f * 7 % 128);
    set(&scr, 13, f * 11 % 128);
    sayf(8, "0:%04d", f);
}

static void change_threshold(int f)
{
    set(&scr, 15, sweep(f, 128));
    turn_knob(f, 1);
}

static void change_loop_position(int f)
{
    set(&scr, 10, f * 7 % 1000);
    sayf(8, "%d.1", f % 64);
}

static void change_loop_level(int f)
{
    set(&scr, 13, sweep(f, 128));
    turn_knob(f, 0);
}

static void change_mute(int f)
{
    set(&scr, 14, 1 << f % 5);
}

static void change_progress(int f)
{
    set(&scr, 9, f * 3 % 1000);
}

/* No continuous control may ask for more than 25000 bytes a frame. */
static void test_frame_budget(void)
{
    static const struct {
        const char *name;
        void (*fill)(screen *);
        void (*change)(int);
    } cases[] = {
        {"play, pads and position", play, change_play},
        {"edit, a mark's knob", edit, change_edit},
        {"effect, three knobs", effect, change_all_knobs},
        {"dj, knob, crossfader", dj, change_dj_controls},
        {"dj, tempo", dj, change_dj_tempo},
        {"mixer, fader and meters", mixer, change_mixer},
        {"mixer, strip", mixer, change_mixer_strip},
        {"files, cursor", files, change_files_cursor},
        {"settings, cursor", settings, change_settings_cursor},
        {"settings, value", settings, change_settings_value},
        {"step, playhead and cursor", step, change_step},
        {"pattern, tempo, volume", pattern, change_status},
        {"message, progress", message, change_progress},
        {"edit, slice selection", edit_chop, change_slice},
        {"sample, recording", sample, change_recording},
        {"sample, threshold knob", sample, change_threshold},
        {"looper, position", looper, change_loop_position},
        {"looper, level knob", looper, change_loop_level},
        {"mixer, mute", mixer, change_mute},
    };
    for (size_t i = 0; i < sizeof cases / sizeof *cases; i++) {
        uint32_t worst = worst_frame(cases[i].fill, cases[i].change);
        printf("%-28s %6lu bytes a frame\n", cases[i].name,
               (unsigned long)worst);
        CHECK(worst <= 25000);
    }
}

/* The longest text of every slot, as messages.md states it, is shown whole. */
static void test_slot_lengths(void)
{
    static const struct {
        void (*fill)(screen *);
        int first, last, max;
    } slots[] = {
        {play, 0, 0, 10},      {play, 1, 1, 24},     {play, 2, 7, 8},
        {play, 8, 8, 9},      {play, 9, 9, 18},     {play, 10, 10, 9},
        {edit, 1, 1, 18},      {edit, 8, 10, 9},     {edit, 11, 11, 4},
        {edit, 12, 13, 9},     {effect, 8, 9, 23},   {effect, 10, 10, 24},
        {pattern, 1, 1, 17},   {step, 1, 1, 24},     {step, 8, 8, 13},
        {mixer, 10, 10, 4},    {dj, 10, 11, 6},      {sample, 8, 9, 7},
        {looper, 8, 8, 7},    {mixer, 13, 13, 6},   {dj, 8, 9, 24},
        {files, 1, 1, 24},     {files, 8, 13, 24},   {settings, 1, 1, 24},
        {settings, 9, 9, 13},  {settings, 13, 13, 11},
        {message, 1, 1, 24},   {message, 8, 11, 24},
    };
    for (size_t i = 0; i < sizeof slots / sizeof *slots; i++) {
        for (int slot = slots[i].first; slot <= slots[i].last; slot++) {
            bool whole = shows(slots[i].fill, slot, slots[i].max);
            if (!whole) {
                fprintf(stderr, "slot table row %u, slot %d\n", (unsigned)i,
                        slot);
            }
            CHECK(whole);
        }
    }
}

/* ---- second review ---- */

/* What a display that gets only the returned rectangles differs by. */
static int stale_pixels(uint16_t *display)
{
    screen_rect r;
    while (screen_draw(&scr, fb, &r)) {
        copy_rect(display, fb, r);
    }
    fresh = scr;
    fresh.shown = -1;
    fresh.clean = false;
    draw_all(&fresh, other);
    int n = 0;
    for (int i = 0; i < PIXELS; i++) {
        n += display[i] != other[i];
    }
    return n;
}

static void two_marks(screen *s, int total, int a, int b)
{
    ps_msg_marks m = {.total = (uint8_t)total, .count = 2,
                      .at = {(uint16_t)a, (uint16_t)b}};
    uint8_t p[PS_LINK_PAYLOAD_MAX];
    size_t n = ps_link_pack_marks(p, &m);
    CHECK(n > 0);
    send(s, PS_LINK_MARKS, p, n);
}

static void positions(screen *s, int play, int start, int end, int loop)
{
    set(s, 14, play);
    set(s, 15, start);
    set(s, 16, end);
    set(s, 17, loop);
}

/* Two different columns once had equal sums, and the old one stayed. */
static void test_sum_collision_case(void)
{
    static uint16_t display[PIXELS];
    screen_init(&scr);
    page(&scr, PS_LINK_PAGE_SAMPLE_EDIT);
    for (int first = 0; first < 128; first += PS_LINK_WAVE_PER_MSG) {
        ps_msg_wave m = {.first = (uint8_t)first};
        m.count = (uint8_t)(128 - first < 31 ? 128 - first : 31);
        for (int i = 0; i < m.count; i++) {
            m.max[i] = (int8_t)((first + i) % 90);
            m.min[i] = (int8_t)-m.max[i];
        }
        uint8_t p[PS_LINK_PAYLOAD_MAX];
        send(&scr, PS_LINK_WAVE, p, ps_link_pack_wave(p, &m));
    }
    two_marks(&scr, 3, 673, 556);
    positions(&scr, 0, 981, 4, 9);
    CHECK_EQ_I64(stale_pixels(display), 0);
    two_marks(&scr, 4, 581, 541);
    positions(&scr, 570, 718, 6, 4);
    CHECK_EQ_I64(stale_pixels(display), 0);
}

typedef struct {
    uint32_t sum;
    uint16_t item;
    uint64_t pixels;
} drawing;

static int by_item_and_sum(const void *a, const void *b)
{
    const drawing *x = a, *y = b;
    if (x->item != y->item) {
        return x->item < y->item ? -1 : 1;
    }
    return x->sum < y->sum ? -1 : x->sum > y->sum;
}

/* One item in the present state: its sum, and a hash of its pixels. */
static drawing drawing_of(const screen_item *it, int index)
{
    gfx dry, wet;
    gfx_init(&dry, NULL);
    gfx_clip(&dry, it->box);
    gfx_fill(&dry, it->box.x, it->box.y, it->box.w, it->box.h, 0);
    it->draw(&scr, &dry, it->box, it->arg);
    gfx_init(&wet, fb);
    gfx_clip(&wet, it->box);
    gfx_fill(&wet, it->box.x, it->box.y, it->box.w, it->box.h, 0);
    it->draw(&scr, &wet, it->box, it->arg);
    uint64_t h = 1469598103934665603ull;
    for (int y = it->box.y; y < it->box.y + it->box.h; y++) {
        for (int x = it->box.x; x < it->box.x + it->box.w; x++) {
            h = (h ^ fb[y * GFX_W + x]) * 1099511628211ull;
        }
    }
    return (drawing){dry.sum, (uint16_t)index, h};
}

/* Equal sums must mean equal pixels: many states of every page, with marks
 * and positions close together, where columns differ by a pixel. */
static void test_sum_hunt(void)
{
    enum { ROUNDS = 1500 };
    drawing *all = malloc(sizeof *all * ROUNDS * SCREEN_ITEMS_MAX);
    CHECK(all != NULL);
    for (int number = 0; all != NULL && number < PS_LINK_PAGE_COUNT;
         number++) {
        screen_init(&scr);
        page(&scr, number);
        draw_all(&scr, fb);
        size_t n = 0;
        int base = 0;
        for (int round = 0; round < ROUNDS; round++) {
            random_update(&scr);
            if (round % 100 == 0) {
                base = (int)rnd(980);
            }
            positions(&scr, base + (int)rnd(12), base + (int)rnd(12),
                      base + (int)rnd(12), base + (int)rnd(12));
            two_marks(&scr, 2 + (int)rnd(3), base + (int)rnd(12),
                      base + (int)rnd(12));
            screen_draw(&scr, fb, &(screen_rect){0});
            for (int i = 0; i < scr.items; i++) {
                all[n++] = drawing_of(&scr.item[i], i);
            }
        }
        qsort(all, n, sizeof *all, by_item_and_sum);
        int collisions = 0;
        for (size_t i = 1; i < n; i++) {
            collisions += all[i].item == all[i - 1].item &&
                          all[i].sum == all[i - 1].sum &&
                          all[i].pixels != all[i - 1].pixels;
        }
        if (collisions) {
            fprintf(stderr, "page %d: %d sum collisions\n", number,
                    collisions);
        }
        CHECK_EQ_I64(collisions, 0);
    }
    free(all);
}

/* Chop marks stay at the ends of the columns and are not white, so the white
 * full-height line is the playhead. */
static void test_chop_marks_leave_playhead(void)
{
    screen_init(&scr);
    screen_set_link(&scr, true);
    edit_chop(&scr);
    set(&scr, 9, -1);
    marks(&scr, 0, 0);
    draw_all(&scr, fb);
    memcpy(other, fb, sizeof other);
    marks(&scr, 64, 15);
    draw_all(&scr, fb);
    int middle = 0, white = 0, changed = 0;
    for (int y = 50; y < 100; y++) {
        for (int x = 0; x < GFX_W; x++) {
            int i = y * GFX_W + x;
            if (fb[i] == other[i]) {
                continue;
            }
            changed++;
            white += fb[i] == 0xFFFF;
            middle += y >= 58 && y < 92;
        }
    }
    CHECK(changed > 0);
    CHECK_EQ_I64(white, 0);
    CHECK_EQ_I64(middle, 0);
}

static bool region_is(int x, int y, int w, int h, uint16_t colour)
{
    for (int j = y; j < y + h; j++) {
        for (int i = x; i < x + w; i++) {
            if (fb[j * GFX_W + i] != colour) {
                return false;
            }
        }
    }
    return true;
}

static bool region_has(int x, int y, int w, int h, uint16_t colour)
{
    for (int j = y; j < y + h; j++) {
        for (int i = x; i < x + w; i++) {
            if (fb[j * GFX_W + i] == colour) {
                return true;
            }
        }
    }
    return false;
}

/* A chip is a filled box with 3 clear pixels inside each edge. */
static void check_chip(int x, int y, int w, int h)
{
    uint16_t c = fb[y * GFX_W + x];
    bool clear = c != 0 && region_is(x, y, w, 3, c) &&
                 region_is(x, y + h - 3, w, 3, c) &&
                 region_is(x, y, 3, h, c) && region_is(x + w - 3, y, 3, h, c);
    if (!clear) {
        fprintf(stderr, "chip at %d,%d %dx%d\n", x, y, w, h);
    }
    CHECK(clear);
}

static void show(void (*fill)(screen *))
{
    screen_init(&scr);
    screen_set_link(&scr, true);
    fill(&scr);
    draw_all(&scr, fb);
}

static void test_chips_have_margins(void)
{
    show(effect);
    for (int i = 0; i < 5; i++) {
        check_chip(8, 22 + 20 * i, 28, 20);
    }
    show(sample);
    for (int i = 0; i < 5; i++) {
        check_chip(8 + 61 * i, 26, 60, 20);
    }
    check_chip(256, 48, 56, 20);
    check_chip(256, 70, 56, 20);
    show(dj);
    check_chip(200, 131, 40, 20);
    check_chip(130, 151, 60, 20);
    /* three clear columns between the stop square and its word */
    CHECK(region_is(147, 131, 3, 20, 0));
    show(mixer);
    check_chip(8 + 61 * 3 + 1, 142, 58, 20);
    show(pattern);
    check_chip(228, 24, 84, 20);
}

/* Three clear rows between parts that lie one above the other. */
static void test_parts_are_apart(void)
{
    show(dj); /* cue points, CUE */
    set(&scr, 16, 255);
    draw_all(&scr, fb);
    CHECK(region_is(136, 128, 176, 3, 0));
    CHECK(fb[127 * GFX_W + 140] != 0);
    show(mixer); /* MUTE of the selected strip, its fader and its name */
    set(&scr, 13, 3);
    set(&scr, 11, 0);
    draw_all(&scr, fb);
    CHECK(region_is(8 + 61 * 3, 139, 60, 3, 0));
    CHECK(region_is(8 + 61 * 3, 162, 60, 3, 0));
    CHECK(fb[165 * GFX_W + 8 + 61 * 3 + 5] != 0);
    show(effect_long); /* a long name and the knob fields */
    CHECK(region_is(0, 185, 320, 3, 0));
    show(play); /* the sample's length stands under the position */
    CHECK(region_is(84, 45, 138, 16, 0));
    CHECK(!region_is(8, 112, 100, 16, 0));
}

/* Eight columns between tempo and card, four after the power bars. */
static void test_status_margins(void)
{
    static const int bpm[] = {1200, 9999};
    static const int card[] = {PS_LINK_CARD_READY, PS_LINK_CARD_NONE};
    for (int i = 0; i < 2; i++) {
        screen_init(&scr);
        screen_set_link(&scr, true);
        screen_set_power(&scr, PS_LINK_POWER_3A);
        play(&scr);
        set(&scr, 4, bpm[i]);
        set(&scr, 5, card[i]);
        draw_all(&scr, fb);
        uint16_t band = fb[GFX_W + 319];
        CHECK(region_is(262, 0, 8, 20, band));
        CHECK(region_is(316, 0, 4, 20, band));
    }
}

static void test_review_two_pages(void)
{
    const uint16_t sys = GFX_RGB(112, 164, 255), mix = GFX_RGB(255, 184, 32);
    const uint16_t smp = GFX_RGB(0, 200, 255);

    show(settings);
    set(&scr, 8, 1);
    draw_all(&scr, fb);
    CHECK(fb[78 * GFX_W + 2] == sys);
    CHECK(fb[78 * GFX_W + 309] == sys);

    show(sample);
    CHECK(!region_has(0, 90, 320, 20, mix)); /* threshold: the knob has it */
    set(&scr, 16, PS_LINK_SAMPLING_READY);
    draw_all(&scr, fb);
    CHECK(!region_has(0, 110, 320, 32, smp)); /* no play triangle */
    show(sample_skip_back);
    CHECK(region_is(200, 148, 112, 36, 0)); /* nothing left to say */

    show(looper);
    CHECK(region_is(196, 158, 124, 28, 0)); /* level: the knob has it */

    show(play); /* the position, large, above the waveform */
    CHECK(region_has(8, 82, 180, 24, 0xFFFF));

    CHECK(!shows(edit, 11, 5)); /* the zoom text ends where the table says */

    show(sample); /* a time too long for its seven cells ends in an ellipsis */
    say(&scr, 8, "1234567");
    draw_all(&scr, fb);
    memcpy(other, fb, sizeof other);
    say(&scr, 8, "12345678");
    draw_all(&scr, fb);
    CHECK(memcmp(other, fb, sizeof other) != 0);
}

int main(int argc, char **argv)
{
    folder = argc > 1 ? argv[1] : NULL;
    guard_set();
    test_font();
    test_font_rows();
    test_text_stays_in_its_box();
    test_pictures();
    test_items_apart();
    test_updates_match_fresh();
    test_garbage();
    test_step_is_small();
    test_rectangles_cover_changes();
    test_sum_collision_case();
    test_sum_hunt();
    test_chop_marks_leave_playhead();
    test_chips_have_margins();
    test_parts_are_apart();
    test_status_margins();
    test_review_two_pages();
    test_longest_times();
    test_status_gap_and_transport();
    test_frame_budget();
    test_slot_lengths();
    return TEST_RESULT();
}
