#include "screen.h"

#include <stdio.h>
#include <string.h>

/* The screen is made of items, rectangles that do not overlap, on a fixed
 * background. An item is redrawn when a dry run of it gives another sum than
 * the one in the buffer, so no table of what depends on what is needed. */

#define BG GFX_RGB(0, 0, 0)
#define BAND GFX_RGB(32, 36, 48)    /* status bar, chips, fields */
#define LINE GFX_RGB(88, 96, 112)   /* outlines and empty things */
#define LABEL GFX_RGB(176, 188, 204)
#define WHITE GFX_RGB(255, 255, 255)
#define BLACK BG
#define WARN GFX_RGB(255, 72, 48)
#define SAMPLE GFX_RGB(0, 200, 255)
#define EFFECT GFX_RGB(208, 128, 255)
#define SEQUENCE GFX_RGB(72, 232, 112)
#define MIX GFX_RGB(255, 184, 32)
#define SYSTEM GFX_RGB(112, 164, 255)
#define MARK_START GFX_RGB(96, 255, 128)
#define MARK_END GFX_RGB(255, 128, 48)
#define MARK_LOOP GFX_RGB(255, 232, 48)

/* ---- slots ------------------------------------------------------------- */

static bool has(const screen *s, int slot)
{
    return s->has_param >> slot & 1;
}

/* The slot's value held within lo to hi, or `empty`. */
static int param(const screen *s, int slot, int lo, int hi, int empty)
{
    if (!has(s, slot)) {
        return empty;
    }
    int v = s->param[slot];
    return v < lo ? lo : v > hi ? hi : v;
}

static const char *text(const screen *s, int slot, const char *empty)
{
    return s->has_text >> slot & 1 ? s->text[slot] : empty;
}

/* A position in a sample, 0-1000; -1 is none. */
static int position(const screen *s, int slot)
{
    int v = param(s, slot, -1, 1000, -1);
    return v < 0 ? -1 : v;
}

static void tempo(char out[8], const screen *s, int slot)
{
    int v = param(s, slot, 0, 9999, 0);
    if (!has(s, slot)) {
        strcpy(out, "---.-");
    } else {
        snprintf(out, 8, "%d.%d", v / 10 % 1000, v % 10);
    }
}

static uint16_t accent(const screen *s)
{
    switch (s->page) {
    case PS_LINK_PAGE_PLAY:
    case PS_LINK_PAGE_SAMPLE_EDIT:
        return SAMPLE;
    case PS_LINK_PAGE_EFFECT:
        return EFFECT;
    case PS_LINK_PAGE_PATTERN:
    case PS_LINK_PAGE_STEP:
        return SEQUENCE;
    case PS_LINK_PAGE_MIXER:
    case PS_LINK_PAGE_DJ:
        return MIX;
    default:
        return SYSTEM;
    }
}

/* ---- shapes ------------------------------------------------------------ */

/* A triangle pointing down, its top edge 2 * h - 1 wide from x. */
static void down(gfx *g, int x, int y, int h, uint16_t colour)
{
    for (int i = 0; i < h; i++) {
        gfx_fill(g, x + i, y + i, 2 * (h - i) - 1, 1, colour);
    }
}

/* A triangle pointing right, 2 * w - 1 high. */
static void right(gfx *g, int x, int y, int w, uint16_t colour)
{
    for (int i = 0; i < w; i++) {
        gfx_fill(g, x + i, y + i, 1, 2 * (w - i) - 1, colour);
    }
}

static void disc(gfx *g, int x, int y, uint16_t colour)
{
    gfx_fill(g, x + 3, y, 4, 10, colour);
    gfx_fill(g, x, y + 3, 10, 4, colour);
    gfx_fill(g, x + 1, y + 1, 8, 8, colour);
}

/* Text on a filled chip, or in an outlined one. */
static void chip(gfx *g, int x, int y, int w, int h, gfx_size size,
                 bool filled, uint16_t colour, const char *label)
{
    if (filled) {
        gfx_fill(g, x, y, w, h, colour);
    } else {
        gfx_frame(g, x, y, w, h, 2, LINE);
    }
    gfx_text(g, x + 1, y + (h - (8 << size)) / 2 + 1, w - 2, size, GFX_CENTRE,
             filled ? BLACK : LABEL, label);
}

/* A horizontal bar filled to value / max. */
static void bar(gfx *g, int x, int y, int w, int h, int value, int max,
                uint16_t colour)
{
    gfx_fill(g, x, y, w, h, BAND);
    if (value > 0) {
        gfx_fill(g, x, y, (value * w + max - 1) / max, h, colour);
    }
}

/* Splits a text into two lines of at most `fits` characters at a space. */
static bool wrap(const char *in, int fits,
                 char first[PS_LINK_TEXT_MAX + 1], const char **second)
{
    int len = (int)strlen(in);
    for (int i = len - 1; i > 0; i--) {
        if (in[i] == ' ' && i <= fits && len - i - 1 <= fits) {
            memcpy(first, in, (size_t)i);
            first[i] = '\0';
            *second = in + i + 1;
            return true;
        }
    }
    return false;
}

/* The largest text that shows all of it: one large line, two large lines
 * (split at a space where one allows it), or small; centred in the box. */
static void headline(gfx *g, screen_rect b, uint16_t colour, const char *in)
{
    char first[PS_LINK_TEXT_MAX + 1];
    const char *second;
    int len = (int)strlen(in);
    int fits = gfx_text_fits(b.w, GFX_LARGE);
    if (len <= fits) {
        gfx_text(g, b.x, b.y + (b.h - 28) / 2, b.w, GFX_LARGE, GFX_CENTRE,
                 colour, in);
    } else if (b.h >= 64 && len <= 2 * fits) {
        if (!wrap(in, fits, first, &second)) {
            memcpy(first, in, (size_t)fits);
            first[fits] = '\0';
            second = in + fits;
        }
        int y = b.y + (b.h - 64) / 2;
        gfx_text(g, b.x, y, b.w, GFX_LARGE, GFX_CENTRE, colour, first);
        gfx_text(g, b.x, y + 34, b.w, GFX_LARGE, GFX_CENTRE, colour, second);
    } else {
        gfx_text(g, b.x, b.y + (b.h - 14) / 2, b.w, GFX_SMALL, GFX_CENTRE,
                 colour, in);
    }
}

/* ---- status bar and knob fields ---------------------------------------- */

/* The status bar's background under one of its parts. */
static void band(const screen *s, gfx *g, screen_rect b)
{
    gfx_fill(g, b.x, 0, b.w, 20, BAND);
    gfx_fill(g, b.x, 20, b.w, 2, accent(s));
}

static void draw_tag(const screen *s, gfx *g, screen_rect b, int arg)
{
    static const char *const name[PS_LINK_PAGE_COUNT] = {
        "PLAY", "EDIT", "FX", "PTN", "STEP", "MIX", "DJ", "FILE", "SET",
        "MSG"};
    (void)arg;
    band(s, g, b);
    chip(g, 0, 0, b.w, 20, GFX_SMALL, true, accent(s), name[s->page]);
}

static void draw_project(const screen *s, gfx *g, screen_rect b, int arg)
{
    (void)arg;
    band(s, g, b);
    if (s->linked) {
        gfx_text(g, 58, 3, 118, GFX_SMALL, GFX_LEFT, WHITE, text(s, 0, "--"));
    } else {
        chip(g, 58, 1, 96, 18, GFX_SMALL, true, WARN, "NO LINK");
    }
}

/* A dot while recording, a triangle while playing; both may show. */
static void draw_transport(const screen *s, gfx *g, screen_rect b, int arg)
{
    (void)arg;
    band(s, g, b);
    int flags = param(s, 6, 0, 3, 0);
    if (flags & PS_LINK_RECORDING) {
        disc(g, b.x, 5, WARN);
    }
    if (flags & PS_LINK_PLAYING) {
        right(g, b.x + 13, 3, 7, WHITE);
    }
}

static void draw_status_tempo(const screen *s, gfx *g, screen_rect b, int arg)
{
    (void)arg;
    char bpm[8];
    tempo(bpm, s, 4);
    band(s, g, b);
    gfx_text(g, b.x, 3, 60, GFX_SMALL, GFX_RIGHT, WHITE, bpm);
}

/* Card: an outline with a cut corner. */
static void draw_card(const screen *s, gfx *g, screen_rect b, int arg)
{
    (void)arg;
    band(s, g, b);
    int card = param(s, 5, PS_LINK_CARD_NONE, PS_LINK_CARD_ERROR, -1);
    uint16_t c = card == PS_LINK_CARD_NONE || card == PS_LINK_CARD_ERROR ? WARN
                 : card == -1 ? LINE : WHITE;
    int x = b.x + 2;
    gfx_frame(g, x, 3, 12, 15, 2, c);
    gfx_fill(g, x + 8, 3, 4, 3, BAND);
    gfx_fill(g, x + 7, 4, 2, 3, c);
    if (card == PS_LINK_CARD_BUSY) {
        gfx_fill(g, x + 3, 9, 6, 6, accent(s));
    } else if (card == PS_LINK_CARD_ERROR) {
        gfx_fill(g, x + 5, 7, 2, 5, c);
        gfx_fill(g, x + 5, 13, 2, 2, c);
    } else if (card == PS_LINK_CARD_NONE) {
        for (int i = 0; i < 14; i++) {
            gfx_fill(g, x - 1 + i, 17 - i, 2, 2, c);
        }
    }
}

/* Link: two joined blocks, apart when lost. */
static void draw_link(const screen *s, gfx *g, screen_rect b, int arg)
{
    (void)arg;
    band(s, g, b);
    int x = b.x + 1;
    if (s->linked) {
        gfx_fill(g, x + 1, 7, 6, 8, WHITE);
        gfx_fill(g, x + 7, 10, 4, 2, WHITE);
        gfx_fill(g, x + 11, 7, 6, 8, WHITE);
    } else {
        gfx_fill(g, x, 7, 5, 8, WARN);
        gfx_fill(g, x + 13, 7, 5, 8, WARN);
        for (int i = 0; i < 6; i++) {
            gfx_fill(g, x + 6 + i, 13 - i, 2, 2, WARN);
        }
    }
}

/* USB power: one to three rising bars. */
static void draw_power(const screen *s, gfx *g, screen_rect b, int arg)
{
    (void)arg;
    band(s, g, b);
    int level = s->power <= PS_LINK_POWER_3A ? s->power : 0;
    for (int i = 0; i < 3; i++) {
        gfx_fill(g, b.x + 1 + 5 * i, 12 - 4 * i, 4, 5 + 4 * i,
                 i > level ? LINE : level == 0 ? WARN : WHITE);
    }
}

static void draw_field(const screen *s, gfx *g, screen_rect b, int arg)
{
    (void)s;
    (void)arg;
    gfx_fill(g, b.x, b.y, b.w, b.h, BAND);
}

/* A knob's field is three items, so that turning redraws little. */
static void draw_knob_label(const screen *s, gfx *g, screen_rect b, int knob)
{
    static const char *const name[3] = {"K1", "K2", "K3"};
    gfx_fill(g, b.x, b.y, b.w, b.h, BAND);
    gfx_fill(g, b.x, b.y, b.w, 2, accent(s));
    gfx_text(g, b.x + 1, b.y + 5, b.w - 2, GFX_SMALL, GFX_CENTRE, LABEL,
             text(s, 2 + knob, name[knob]));
}

static void draw_knob_value(const screen *s, gfx *g, screen_rect b, int knob)
{
    char number[16] = "--";
    int at = param(s, knob, 0, 127, -1);
    if (at >= 0) {
        snprintf(number, sizeof number, "%d", at);
    }
    gfx_fill(g, b.x, b.y, b.w, b.h, BAND);
    gfx_text(g, b.x, b.y, b.w, GFX_SMALL, GFX_CENTRE, WHITE,
             text(s, 5 + knob, number));
}

static void draw_knob_bar(const screen *s, gfx *g, screen_rect b, int knob)
{
    int at = param(s, knob, 0, 127, 0);
    gfx_fill(g, b.x, b.y, b.w, b.h, BAND);
    gfx_frame(g, b.x, b.y, b.w, b.h, 1, LINE);
    gfx_fill(g, b.x + 1, b.y + 1, (at * (b.w - 2) + 126) / 127, b.h - 2,
             accent(s));
}

/* ---- waveform ---------------------------------------------------------- */

#define WAVE_X 8
#define WAVE_W 304
#define LANE_H 7     /* above and below the columns, for the flags */
#define SEGMENT_W 16 /* of a lane */

/* Which items belong to one row and are sent in one rectangle. */
enum { RUN_NONE, RUN_WAVE, RUN_TOP, RUN_BOTTOM, RUN_DECK_A, RUN_DECK_B,
       RUN_FADE };

/* A mark's left pixel; its 2 pixels stay within the wave. */
static int mark_x(int at)
{
    return WAVE_X + at * (WAVE_W - 2) / 1000;
}

/* One of the 128 columns. The mark lines are drawn whole and clipped to it. */
static void draw_column(const screen *s, gfx *g, screen_rect b, int column)
{
    int start = position(s, 15), end = position(s, 16);
    int loop = position(s, 17), play = position(s, 14);
    int mid = b.y + b.h / 2, half = b.h / 2 - 1;

    if (s->has_wave[column / 32] >> column % 32 & 1) {
        int top = mid - s->wave_max[column] * half / 128;
        int bottom = mid - s->wave_min[column] * half / 128;
        if (bottom - top < 1) {
            bottom = top + 1;
        }
        gfx_fill(g, b.x, top, b.w, bottom - top + 1, accent(s));
    } else if (column % 4 < 2) {
        gfx_fill(g, b.x, mid, b.w, 1, LINE);
    }

    if (start >= 0) {
        gfx_fill(g, mark_x(start), b.y, 2, b.h, MARK_START);
    }
    if (end >= 0) {
        gfx_fill(g, mark_x(end), b.y, 2, b.h, MARK_END);
    }
    if (loop >= 0) {
        for (int y = b.y; y < b.y + b.h; y += 6) {
            gfx_fill(g, mark_x(loop), y, 2, 3, MARK_LOOP);
        }
    }
    if (play >= 0) {
        gfx_fill(g, mark_x(play), b.y, 2, b.h, WHITE);
    }
}

/* A flag from x, 8 wide and LANE_H high, pointing right (1) or left (-1). */
static void flag(gfx *g, int x, int y, int way, uint16_t colour)
{
    for (int i = 0; i < LANE_H; i++) {
        int off = i < LANE_H / 2 ? LANE_H / 2 - i : i - LANE_H / 2;
        int w = 8 - off;
        gfx_fill(g, way > 0 ? x : x + 2 - w, y + i, w, 1, colour);
    }
}

/* The flags of start and end, above the columns, where nothing covers them. */
static void draw_top_lane(const screen *s, gfx *g, screen_rect b, int arg)
{
    (void)arg;
    int start = position(s, 15), end = position(s, 16);
    if (start >= 0) {
        flag(g, mark_x(start), b.y, 1, MARK_START);
    }
    if (end >= 0) {
        flag(g, mark_x(end), b.y, -1, MARK_END);
    }
}

/* Below the columns: the part that will play, as a band from start to end, and
 * the loop point's flag. */
static void draw_bottom_lane(const screen *s, gfx *g, screen_rect b, int arg)
{
    (void)arg;
    int start = position(s, 15), end = position(s, 16);
    int loop = position(s, 17);
    int from = mark_x(start < 0 ? 0 : start);
    int to = mark_x(end < 0 ? 1000 : end) + 2;
    if ((start >= 0 || end >= 0) && to > from) {
        gfx_fill(g, from, b.y + 2, to - from, 3, accent(s));
    }
    if (loop >= 0) {
        flag(g, mark_x(loop), b.y, 1, MARK_LOOP);
    }
}

/* Adds a row of items `step` wide that all draw the same thing, clipped. */
static int add_row(screen_item *it, int n, screen_rect row, int step,
                   uint8_t run,
                   void (*draw)(const screen *, gfx *, screen_rect, int),
                   int arg)
{
    for (int x = row.x; x < row.x + row.w; x += step) {
        int w = row.x + row.w - x < step ? row.x + row.w - x : step;
        it[n++] = (screen_item){{(int16_t)x, row.y, (int16_t)w, row.h},
                                draw, (int16_t)arg, run};
    }
    return n;
}

/* The lanes and columns from y, `h` high in all. */
static int add_wave(screen_item *it, int n, int y, int h)
{
    n = add_row(it, n, (screen_rect){0, (int16_t)y, 320, LANE_H}, SEGMENT_W,
                RUN_TOP, draw_top_lane, 0);
    for (int i = 0; i < PS_LINK_WAVE_COLUMNS; i++) {
        int x0 = WAVE_X + i * WAVE_W / PS_LINK_WAVE_COLUMNS;
        int x1 = WAVE_X + (i + 1) * WAVE_W / PS_LINK_WAVE_COLUMNS;
        it[n++] = (screen_item){{(int16_t)x0, (int16_t)(y + LANE_H),
                                 (int16_t)(x1 - x0),
                                 (int16_t)(h - 2 * LANE_H)},
                                draw_column, (int16_t)i, RUN_WAVE};
    }
    return add_row(it, n,
                   (screen_rect){0, (int16_t)(y + h - LANE_H), 320, LANE_H},
                   SEGMENT_W, RUN_BOTTOM, draw_bottom_lane, 0);
}

/* ---- play -------------------------------------------------------------- */

static void draw_subject(const screen *s, gfx *g, screen_rect b, int arg)
{
    static const char *const empty[PS_LINK_PAGE_COUNT] = {
        [PS_LINK_PAGE_SETTINGS] = "SETTINGS"};
    (void)arg;
    gfx_text(g, b.x + 8, b.y, b.w - 16, GFX_SMALL, GFX_LEFT, WHITE,
             text(s, 1, empty[s->page] ? empty[s->page] : "--"));
}

static void draw_pad_name(const screen *s, gfx *g, screen_rect b, int arg)
{
    (void)arg;
    char name[16] = "--";
    int pad = param(s, 10, 0, 16, -1);
    int bank = param(s, 7, 0, 9, 0);
    if (pad == 16) {
        strcpy(name, "SUB");
    } else if (pad >= 0) {
        snprintf(name, sizeof name, "%c%d", 'A' + bank, pad + 1);
    }
    gfx_text(g, b.x + 8, b.y + 2, b.w - 8, GFX_LARGE, GFX_LEFT, accent(s),
             name);
}

static void draw_time(const screen *s, gfx *g, screen_rect b, int arg)
{
    (void)arg;
    gfx_text(g, b.x, b.y, b.w, GFX_SMALL, GFX_RIGHT, WHITE, text(s, 8, "--"));
}

static void draw_length(const screen *s, gfx *g, screen_rect b, int arg)
{
    (void)arg;
    char length[PS_LINK_TEXT_MAX + 3];
    snprintf(length, sizeof length, "/ %s", text(s, 10, "--"));
    gfx_text(g, b.x, b.y, b.w, GFX_SMALL, GFX_RIGHT, LABEL, length);
}

static void draw_modes(const screen *s, gfx *g, screen_rect b, int arg)
{
    (void)arg;
    gfx_text(g, b.x + 8, b.y + 2, b.w - 8, GFX_SMALL, GFX_LEFT, LABEL,
             text(s, 9, ""));
}

/* A pad as it lies: 1-4 in the top row, the sub pad below. A pad with a
 * sample is outlined, a sounding one filled, the last one hit framed. */
static void draw_pad(const screen *s, gfx *g, screen_rect b, int pad)
{
    int loaded = has(s, 11) ? (uint16_t)s->param[11] : 0;
    int sounding = has(s, 12) ? (uint16_t)s->param[12] : 0;
    int sub = param(s, 13, 0, 3, 0);
    bool is_sub = pad == 16;
    bool on = is_sub ? sub & 2 : sounding >> pad & 1;
    bool full = is_sub ? sub & 1 : loaded >> pad & 1;
    if (on) {
        gfx_fill(g, b.x + 2, b.y + 2, b.w - 4, b.h - 4, accent(s));
    } else if (full) {
        gfx_frame(g, b.x + 2, b.y + 2, b.w - 4, b.h - 4, 2, LABEL);
    } else {
        gfx_fill(g, b.x + b.w / 2 - 1, b.y + b.h / 2 - 1, 2, 2, LINE);
    }
    if (param(s, 10, 0, 16, -1) == pad) {
        gfx_frame(g, b.x, b.y, b.w, b.h, 2, WHITE);
    }
}

static void draw_levels(const screen *s, gfx *g, screen_rect b, int arg)
{
    (void)arg;
    for (int i = 0; i < 2; i++) {
        int level = param(s, 8 + i, 0, 127, 0);
        int x = b.x + i * 8;
        int h = level * b.h / 127;
        gfx_fill(g, x, b.y, 6, b.h, BAND);
        gfx_fill(g, x, b.y + b.h - h, 6, h, level > 112 ? WARN : accent(s));
    }
}

/* ---- sample edit ------------------------------------------------------- */

static const char *const mark_name[3] = {"START", "END", "LOOP"};
static const uint16_t mark_colour[3] = {MARK_START, MARK_END, MARK_LOOP};

/* The selected mark's time, large: nine characters, for 16 minute samples.
 * */
static void draw_selected(const screen *s, gfx *g, screen_rect b, int arg)
{
    (void)arg;
    int mark = param(s, 8, 0, 2, 0);
    gfx_text(g, b.x + 8, b.y, b.w - 8, GFX_LARGE, GFX_LEFT, WHITE,
             text(s, 8 + mark, "--"));
}

static void draw_selected_name(const screen *s, gfx *g, screen_rect b, int arg)
{
    (void)arg;
    int mark = param(s, 8, 0, 2, 0);
    chip(g, b.x, b.y, b.w, b.h, GFX_SMALL, true, mark_colour[mark],
         mark_name[mark]);
}

/* The other two marks, side by side. */
static void draw_others(const screen *s, gfx *g, screen_rect b, int arg)
{
    (void)arg;
    int selected = param(s, 8, 0, 2, 0);
    int x = b.x + 8;
    for (int mark = 0; mark < 3; mark++) {
        if (mark == selected) {
            continue;
        }
        char initial[2] = {mark_name[mark][0], '\0'};
        gfx_text(g, x, b.y, 10, GFX_SMALL, GFX_LEFT, mark_colour[mark],
                 initial);
        gfx_text(g, x + 14, b.y, 106, GFX_SMALL, GFX_LEFT, WHITE,
                 text(s, 8 + mark, "--"));
        x += 184;
    }
}

/* ---- effect ------------------------------------------------------------ */

static void draw_slots(const screen *s, gfx *g, screen_rect b, int arg)
{
    static const char *const name[5] = {"BUS1", "BUS2", "MST1", "MST2",
                                        "INPUT"};
    (void)arg;
    int slot = param(s, 8, 0, 4, -1);
    for (int i = 0; i < 5; i++) {
        chip(g, b.x + 8 + i * 61, b.y, 60, 22, GFX_SMALL, i == slot,
             accent(s), name[i]);
    }
}

static void draw_effect_name(const screen *s, gfx *g, screen_rect b, int arg)
{
    (void)arg;
    headline(g, b, WHITE, text(s, 1, "--"));
}

static void draw_on(const screen *s, gfx *g, screen_rect b, int arg)
{
    (void)arg;
    int on = param(s, 9, 0, 1, -1);
    chip(g, b.x, b.y, b.w, b.h, GFX_LARGE, on == 1, accent(s),
         on == 1 ? "ON" : on == 0 ? "OFF" : "--");
}

/* ---- pattern and step -------------------------------------------------- */

static void labelled(gfx *g, int x, int y, int w, const char *label,
                     const char *value)
{
    gfx_text(g, x, y, w, GFX_SMALL, GFX_LEFT, LABEL, label);
    gfx_text(g, x, y + 18, w, GFX_LARGE, GFX_LEFT, WHITE, value);
}

static void draw_pattern_number(const screen *s, gfx *g, screen_rect b,
                                int arg)
{
    (void)arg;
    char v[16] = "--";
    if (has(s, 8)) {
        snprintf(v, sizeof v, "%03d", param(s, 8, 1, 160, 1));
    }
    labelled(g, b.x + 8, b.y, b.w - 8, "PATTERN", v);
}

static void draw_bar_number(const screen *s, gfx *g, screen_rect b, int arg)
{
    (void)arg;
    char v[16] = "--";
    if (has(s, 9)) {
        int bars = param(s, 9, 1, 64, 1);
        snprintf(v, sizeof v, "%d/%d", param(s, 10, 0, bars - 1, 0) + 1,
                 bars);
    }
    labelled(g, b.x, b.y, b.w, "BAR", v);
}

/* The playing step: a triangle above and a thick white frame. */
static void playing_mark(gfx *g, screen_rect cell)
{
    down(g, cell.x + cell.w / 2 - 6, cell.y - 7, 7, WHITE);
    gfx_frame(g, cell.x, cell.y, cell.w, cell.h, 3, WHITE);
}

static void draw_pattern_step(const screen *s, gfx *g, screen_rect b, int step)
{
    int mask = has(s, 12) ? (uint16_t)s->param[12] : 0;
    bool note = mask >> step & 1;
    screen_rect cell = {(int16_t)(b.x + 1), (int16_t)(b.y + 7),
                        (int16_t)(b.w - 2), (int16_t)(b.h - 8)};
    if (note) {
        gfx_fill(g, cell.x, cell.y, cell.w, cell.h, accent(s));
    } else {
        gfx_frame(g, cell.x, cell.y, cell.w, cell.h, 1, LINE);
    }
    char n[16];
    snprintf(n, sizeof n, "%d", step % 16 + 1);
    gfx_text(g, cell.x, cell.y + 11, cell.w, GFX_SMALL, GFX_CENTRE,
             note ? BLACK : LABEL, n);
    if (param(s, 11, -1, 15, -1) == step) {
        if (note) {
            gfx_frame(g, cell.x + 3, cell.y + 3, cell.w - 6, cell.h - 6, 2,
                      BLACK);
        }
        playing_mark(g, cell);
    }
}

static void draw_label(const screen *s, gfx *g, screen_rect b, int which)
{
    static const char *const name[3] = {"STEP", "VEL", "LEN"};
    (void)s;
    gfx_text(g, b.x, b.y, b.w, GFX_SMALL, GFX_LEFT, LABEL, name[which]);
}

static void draw_step_number(const screen *s, gfx *g, screen_rect b, int arg)
{
    (void)arg;
    char step[16] = "--";
    int selected = param(s, 8, 0, 15, -1);
    if (selected >= 0) {
        snprintf(step, sizeof step, "%d", selected + 1);
    }
    gfx_text(g, b.x, b.y, b.w, GFX_LARGE, GFX_LEFT, accent(s), step);
}

static void draw_step_velocity(const screen *s, gfx *g, screen_rect b, int arg)
{
    (void)arg;
    char vel[16] = "--";
    int selected = param(s, 8, 0, 15, -1);
    if (selected >= 0 && has(s, 16 + selected)) {
        int v = param(s, 16 + selected, 0, 127, 0);
        if (v) {
            snprintf(vel, sizeof vel, "%d", v);
        } else {
            strcpy(vel, "OFF");
        }
    }
    gfx_text(g, b.x, b.y, b.w, GFX_LARGE, GFX_RIGHT, WHITE, vel);
}

static void draw_step_length(const screen *s, gfx *g, screen_rect b, int arg)
{
    (void)arg;
    gfx_text(g, b.x, b.y, b.w, GFX_SMALL, GFX_LEFT, WHITE, text(s, 8, "--"));
}

static void draw_step_bar(const screen *s, gfx *g, screen_rect b, int arg)
{
    (void)arg;
    char bar_name[12] = "BAR --";
    if (has(s, 10)) {
        snprintf(bar_name, sizeof bar_name, "BAR %d",
                 param(s, 10, 0, 63, 0) + 1);
    }
    gfx_text(g, b.x, b.y, b.w, GFX_SMALL, GFX_RIGHT, LABEL, bar_name);
}

/* A step with its velocity as a bar; the selected one is underlined. */
static void draw_velocity_step(const screen *s, gfx *g, screen_rect b,
                               int step)
{
    int v = param(s, 16 + step, 0, 127, 0);
    screen_rect cell = {(int16_t)(b.x + 1), (int16_t)(b.y + 7),
                        (int16_t)(b.w - 2), (int16_t)(b.h - 12)};
    gfx_frame(g, cell.x, cell.y, cell.w, cell.h, 1, v ? accent(s) : LINE);
    if (v) {
        int h = (v * (cell.h - 6) + 126) / 127;
        gfx_fill(g, cell.x + 3, cell.y + cell.h - 3 - h, 5, h, accent(s));
    }
    char n[16];
    snprintf(n, sizeof n, "%d", step % 16 + 1);
    gfx_text(g, cell.x + 9, cell.y + 8, cell.w - 12, GFX_SMALL, GFX_CENTRE,
             v ? WHITE : LABEL, n);
    if (param(s, 11, -1, 15, -1) == step) {
        playing_mark(g, cell);
    }
    if (param(s, 8, 0, 15, -1) == step) {
        gfx_fill(g, cell.x, cell.y + cell.h + 1, cell.w, 4, WHITE);
    }
}

static int add_steps(screen_item *it, int n, int y, int h,
                     void (*draw)(const screen *, gfx *, screen_rect, int))
{
    for (int i = 0; i < 16; i++) {
        int column = i % 8;
        int x = 8 + column * 37 + (column >= 4 ? 4 : 0);
        it[n++] = (screen_item){{(int16_t)x, (int16_t)(y + i / 8 * h), 37,
                          (int16_t)h}, draw, (int16_t)i, RUN_NONE};
    }
    return n;
}

/* ---- mixer ------------------------------------------------------------- */

static const char *strip_name(const screen *s, int i)
{
    static const char *const name[5] = {"BUS1", "BUS2", "DRY", "IN", "OUT"};
    return text(s, 8 + i, name[i]);
}

static void draw_strip_title(const screen *s, gfx *g, screen_rect b, int arg)
{
    (void)arg;
    gfx_text(g, b.x + 8, b.y, b.w - 8, GFX_SMALL, GFX_LEFT, WHITE,
             strip_name(s, param(s, 13, 0, 4, 0)));
}

static void draw_volume(const screen *s, gfx *g, screen_rect b, int arg)
{
    (void)arg;
    char volume[12] = "VOL --";
    if (has(s, 3)) {
        snprintf(volume, sizeof volume, "VOL %d", param(s, 3, 0, 127, 0));
    }
    gfx_text(g, b.x + 8, b.y, b.w - 8, GFX_SMALL, GFX_LEFT, LABEL, volume);
}

static void draw_strip_value(const screen *s, gfx *g, screen_rect b, int arg)
{
    (void)arg;
    gfx_text(g, b.x, b.y, b.w, GFX_LARGE, GFX_RIGHT, accent(s),
             text(s, 13, "--"));
}

static void draw_fader(const screen *s, gfx *g, screen_rect b, int i)
{
    int level = param(s, 8 + i, 0, 127, -1);
    int x = b.x + b.w / 2;
    gfx_fill(g, x - 2, b.y + 4, 4, b.h - 8, BAND);
    gfx_fill(g, x - 8, b.y + 4, 4, 1, LINE);
    gfx_fill(g, x - 8, b.y + b.h - 5, 4, 1, LINE);
    if (level >= 0) {
        int y = b.y + b.h - 8 - level * (b.h - 8) / 127;
        gfx_fill(g, x - 12, y, 24, 8, LABEL);
        gfx_fill(g, x - 12, y + 3, 24, 2, BLACK);
    }
}

static void draw_meter(const screen *s, gfx *g, screen_rect b, int i)
{
    int level = param(s, 16 + i, 0, 127, 0);
    int h = level * b.h / 127;
    int red = b.h * 112 / 127;
    gfx_fill(g, b.x, b.y, b.w, b.h, BAND);
    gfx_fill(g, b.x, b.y + b.h - h, b.w, h, SEQUENCE);
    if (h > red) {
        gfx_fill(g, b.x, b.y + b.h - h, b.w, h - red, WARN);
    }
}

static void draw_strip_name(const screen *s, gfx *g, screen_rect b, int i)
{
    bool selected = param(s, 13, 0, 4, 0) == i;
    if (selected) {
        gfx_fill(g, b.x + 1, b.y, b.w - 2, b.h, accent(s));
    }
    gfx_text(g, b.x + 4, b.y + 3, b.w - 8, GFX_SMALL, GFX_CENTRE,
             selected ? BLACK : LABEL, strip_name(s, i));
}

/* ---- DJ ---------------------------------------------------------------- */

static void draw_track(const screen *s, gfx *g, screen_rect b, int deck)
{
    char letter[2] = {(char)('A' + deck), '\0'};
    chip(g, b.x + 8, b.y, 18, 18, GFX_SMALL, true, accent(s), letter);
    gfx_text(g, b.x + 32, b.y + 2, b.w - 32, GFX_SMALL, GFX_LEFT, WHITE,
             text(s, 8 + deck, "--"));
}

static void draw_deck_tempo(const screen *s, gfx *g, screen_rect b, int deck)
{
    char bpm[8];
    tempo(bpm, s, 8 + deck);
    gfx_text(g, b.x + 8, b.y + 4, b.w - 8, GFX_LARGE, GFX_LEFT, WHITE, bpm);
}

#define DECK_BAR_X 136
#define DECK_BAR_W 176

/* Drawn whole and clipped to one segment of the bar. */
static void draw_deck_position(const screen *s, gfx *g, screen_rect b,
                               int deck)
{
    int at = position(s, 10 + deck);
    gfx_frame(g, DECK_BAR_X, b.y, DECK_BAR_W, b.h, 1, LINE);
    if (at >= 0) {
        int x = at * (DECK_BAR_W - 8) / 1000;
        gfx_fill(g, DECK_BAR_X + 2, b.y + 2, x, b.h - 4, BAND);
        gfx_fill(g, DECK_BAR_X + 2 + x, b.y + 2, 4, b.h - 4, WHITE);
    }
}

static void draw_deck_state(const screen *s, gfx *g, screen_rect b, int deck)
{
    int flags = param(s, 12, 0, 15, 0);
    if (flags >> deck & 1) {
        right(g, b.x + 1, b.y + 2, 8, accent(s));
        gfx_text(g, b.x + 16, b.y + 2, 48, GFX_SMALL, GFX_LEFT, WHITE,
                 "PLAY");
    } else {
        gfx_fill(g, b.x + 1, b.y + 3, 12, 12, LABEL);
        gfx_text(g, b.x + 18, b.y + 2, 48, GFX_SMALL, GFX_LEFT, LABEL,
                 "STOP");
    }
    if (flags >> (2 + deck) & 1) {
        chip(g, b.x + b.w - 52, b.y, 52, 18, GFX_SMALL, true, WHITE, "CUE");
    }
}

static void draw_sync(const screen *s, gfx *g, screen_rect b, int arg)
{
    (void)arg;
    if (param(s, 14, 0, 1, 0)) {
        chip(g, b.x, b.y, b.w, b.h, GFX_SMALL, true, accent(s), "SYNC");
    }
}

static void draw_fade_end(const screen *s, gfx *g, screen_rect b, int deck)
{
    (void)s;
    gfx_text(g, b.x, b.y, b.w, GFX_SMALL, GFX_LEFT, LABEL, deck ? "B" : "A");
}

/* The crossfader's track, drawn whole and clipped to one segment. */
static void draw_fade(const screen *s, gfx *g, screen_rect b, int arg)
{
    (void)arg;
    int at = param(s, 13, 0, 127, 64);
    gfx_fill(g, 28, b.y + 6, 264, 4, BAND);
    gfx_fill(g, 159, b.y + 3, 2, 10, LINE);
    gfx_fill(g, 28 + at * 254 / 127, b.y + 1, 10, 14, WHITE);
}

/* ---- files and settings ------------------------------------------------ */

static void draw_entry(const screen *s, gfx *g, screen_rect b, int row)
{
    bool selected = param(s, 8, 0, 5, -1) == row;
    bool present = s->has_text >> (8 + row) & 1;
    uint16_t ink = selected ? BLACK : WHITE;
    if (selected) {
        gfx_fill(g, b.x, b.y, b.w, b.h, accent(s));
    }
    if (present && param(s, 9, 0, 63, 0) >> row & 1) { /* a folder */
        gfx_fill(g, b.x + 8, b.y + 3, 6, 3, selected ? BLACK : accent(s));
        gfx_fill(g, b.x + 8, b.y + 5, 13, 10, selected ? BLACK : accent(s));
    } else if (present) {
        gfx_frame(g, b.x + 9, b.y + 2, 10, 14, 1, selected ? BLACK : LABEL);
    }
    gfx_text(g, b.x + 24, b.y + 2, 286, GFX_SMALL, GFX_LEFT, ink,
             text(s, 8 + row, row == 0 ? "--" : ""));
}

/* Which part of the list the rows show. Arg: rows on screen. */
static void draw_scroll(const screen *s, gfx *g, screen_rect b, int rows)
{
    int total = param(s, 10, 0, 32767, 0);
    gfx_fill(g, b.x, b.y, b.w, b.h, BAND);
    if (total > rows) {
        int first = param(s, 11, 0, total - rows, 0);
        int h = rows * b.h / total;
        h = h < 8 ? 8 : h;
        gfx_fill(g, b.x, b.y + first * (b.h - h) / (total - rows), b.w, h,
                 accent(s));
    }
}

/* A setting is two items; only the name shows the selection, so that moving
 * it redraws little. */
static void draw_setting(const screen *s, gfx *g, screen_rect b, int row)
{
    bool selected = param(s, 8, 0, 3, -1) == row;
    if (selected) {
        gfx_fill(g, b.x, b.y, b.w, b.h, accent(s));
    }
    gfx_text(g, b.x + 8, b.y + 1, 154, GFX_SMALL, GFX_LEFT,
             selected ? BLACK : LABEL,
             text(s, 8 + row, row == 0 ? "--" : ""));
}

static void draw_setting_text(const screen *s, gfx *g, screen_rect b, int row)
{
    gfx_text(g, b.x + 6, b.y + 1, 136, GFX_SMALL, GFX_RIGHT, WHITE,
             text(s, 12 + row, ""));
}

/* The selected setting's value once more, large. */
static void draw_setting_value(const screen *s, gfx *g, screen_rect b, int arg)
{
    (void)arg;
    int row = param(s, 8, 0, 3, -1);
    if (row < 0) {
        return;
    }
    const char *value = text(s, 12 + row, "--");
    bool large = (int)strlen(value) <= gfx_text_fits(b.w, GFX_LARGE);
    gfx_text(g, b.x, b.y + (large ? 0 : 8), b.w,
             large ? GFX_LARGE : GFX_SMALL, GFX_CENTRE, WHITE, value);
}

/* ---- message ----------------------------------------------------------- */

static void draw_icon(const screen *s, gfx *g, screen_rect b, int arg)
{
    (void)arg;
    int kind = param(s, 8, 0, 2, PS_LINK_MESSAGE_INFO);
    int x = b.x + 4, y = b.y;
    if (kind == PS_LINK_MESSAGE_INFO) {
        gfx_frame(g, x, y, 32, 32, 3, accent(s));
        gfx_fill(g, x + 14, y + 7, 4, 4, accent(s));
        gfx_fill(g, x + 14, y + 14, 4, 12, accent(s));
    } else { /* a warning triangle: amber, red for an error */
        uint16_t c = kind == PS_LINK_MESSAGE_ERROR ? WARN : MIX;
        for (int i = 0; i < 32; i++) {
            int w = i + 2;
            gfx_fill(g, x + 17 - w / 2 - 1, y + i, w + 1, 1, c);
        }
        gfx_fill(g, x + 14, y + 10, 4, 12, BLACK);
        gfx_fill(g, x + 14, y + 25, 4, 4, BLACK);
    }
}

static void draw_title(const screen *s, gfx *g, screen_rect b, int arg)
{
    (void)arg;
    int kind = param(s, 8, 0, 2, PS_LINK_MESSAGE_INFO);
    headline(g, b,
             kind == PS_LINK_MESSAGE_ERROR ? WARN
             : kind == PS_LINK_MESSAGE_WARNING ? MIX : WHITE,
             text(s, 1, s->ever_linked ? "--" : "STARTING"));
}

static void draw_line(const screen *s, gfx *g, screen_rect b, int line)
{
    const char *empty =
        !s->ever_linked && line == 1 ? "Waiting for main board" : "";
    gfx_text(g, b.x + 8, b.y + 2, b.w - 16, GFX_SMALL, GFX_CENTRE, WHITE,
             text(s, 8 + line, empty));
}

static void draw_progress(const screen *s, gfx *g, screen_rect b, int arg)
{
    (void)arg;
    int at = position(s, 9);
    if (at >= 0) {
        gfx_frame(g, b.x + 20, b.y + 2, b.w - 40, 16, 1, LABEL);
        bar(g, b.x + 23, b.y + 5, b.w - 46, 10, at, 1000, accent(s));
    }
}

/* ---- pages ------------------------------------------------------------- */

#define ITEM(x, y, w, h, draw, arg)                                           \
    it[n++] = (screen_item){{x, y, w, h}, draw, arg, RUN_NONE}

/* The items of the present page. They depend on the page alone. */
static int page_items(const screen *s, screen_item it[SCREEN_ITEMS_MAX])
{
    int n = 0;
    ITEM(0, 0, 52, 22, draw_tag, 0);
    ITEM(52, 0, 130, 22, draw_project, 0);
    ITEM(182, 0, 24, 22, draw_transport, 0);
    ITEM(206, 0, 62, 22, draw_status_tempo, 0);
    ITEM(268, 0, 16, 22, draw_card, 0);
    ITEM(284, 0, 20, 22, draw_link, 0);
    ITEM(304, 0, 16, 22, draw_power, 0);
    if (s->page != PS_LINK_PAGE_MESSAGE) { /* which needs the whole height */
        for (int i = 0; i < 3; i++) {
            int16_t x = (int16_t)(107 * i);
            ITEM(x, 188, 106, 22, draw_knob_label, i);
            ITEM(x + 4, 210, 98, 16, draw_knob_value, i);
            ITEM(x + 4, 230, 98, 8, draw_knob_bar, i);
            ITEM(x, 210, 4, 30, draw_field, 0);
            ITEM(x + 102, 210, 4, 30, draw_field, 0);
            ITEM(x + 4, 226, 98, 4, draw_field, 0);
            ITEM(x + 4, 238, 98, 2, draw_field, 0);
        }
    }
    switch (s->page) {
    case PS_LINK_PAGE_PLAY:
        ITEM(0, 26, 320, 16, draw_subject, 0);
        ITEM(0, 44, 84, 34, draw_pad_name, 0);
        ITEM(84, 44, 136, 16, draw_time, 0);
        ITEM(84, 62, 136, 16, draw_length, 0);
        ITEM(0, 82, 222, 18, draw_modes, 0);
        for (int i = 0; i < 16; i++) {
            ITEM((int16_t)(224 + i % 4 * 18), (int16_t)(44 + i / 4 * 16), 18,
                 16, draw_pad, i);
        }
        ITEM(224, 108, 72, 10, draw_pad, 16);
        ITEM(298, 44, 14, 74, draw_levels, 0);
        n = add_wave(it, n, 120, 66);
        break;
    case PS_LINK_PAGE_SAMPLE_EDIT:
        ITEM(0, 26, 320, 16, draw_subject, 0);
        n = add_wave(it, n, 43, 87);
        ITEM(0, 134, 320, 16, draw_others, 0);
        ITEM(0, 156, 222, 32, draw_selected, 0);
        ITEM(236, 156, 76, 28, draw_selected_name, 0);
        break;
    case PS_LINK_PAGE_EFFECT:
        ITEM(0, 28, 320, 22, draw_slots, 0);
        ITEM(4, 56, 312, 72, draw_effect_name, 0);
        ITEM(90, 134, 140, 46, draw_on, 0);
        break;
    case PS_LINK_PAGE_PATTERN:
        ITEM(0, 26, 320, 16, draw_subject, 0);
        ITEM(0, 46, 108, 50, draw_pattern_number, 0);
        ITEM(108, 46, 124, 50, draw_bar_number, 0);
        n = add_steps(it, n, 100, 43, draw_pattern_step);
        break;
    case PS_LINK_PAGE_STEP:
        ITEM(0, 26, 320, 16, draw_subject, 0);
        ITEM(8, 60, 46, 16, draw_label, 0);
        ITEM(64, 46, 48, 32, draw_step_number, 0);
        ITEM(172, 60, 36, 16, draw_label, 1);
        ITEM(212, 46, 100, 32, draw_step_velocity, 0);
        ITEM(8, 82, 34, 16, draw_label, 2);
        ITEM(56, 82, 160, 16, draw_step_length, 0);
        ITEM(222, 82, 90, 16, draw_step_bar, 0);
        n = add_steps(it, n, 102, 42, draw_velocity_step);
        break;
    case PS_LINK_PAGE_MIXER:
        ITEM(0, 24, 160, 16, draw_strip_title, 0);
        ITEM(0, 42, 160, 16, draw_volume, 0);
        ITEM(170, 26, 142, 32, draw_strip_value, 0);
        for (int i = 0; i < 5; i++) {
            int16_t x = (int16_t)(8 + 61 * i);
            ITEM(x + 7, 64, 26, 96, draw_fader, i);
            ITEM(x + 44, 64, 6, 96, draw_meter, i);
            ITEM(x, 165, 60, 20, draw_strip_name, i);
        }
        break;
    case PS_LINK_PAGE_DJ:
        for (int i = 0; i < 2; i++) {
            int16_t y = (int16_t)(24 + 64 * i);
            ITEM(0, y, 320, 18, draw_track, i);
            ITEM(0, y + 22, 132, 36, draw_deck_tempo, i);
            n = add_row(it, n,
                        (screen_rect){DECK_BAR_X, (int16_t)(y + 22),
                                      DECK_BAR_W, 16},
                        8, (uint8_t)(RUN_DECK_A + i), draw_deck_position, i);
            ITEM(DECK_BAR_X, y + 42, DECK_BAR_W, 18, draw_deck_state, i);
        }
        ITEM(130, 154, 60, 16, draw_sync, 0);
        ITEM(8, 170, 12, 16, draw_fade_end, 0);
        ITEM(300, 170, 12, 16, draw_fade_end, 1);
        n = add_row(it, n, (screen_rect){24, 170, 272, 16}, 8, RUN_FADE,
                    draw_fade, 0);
        break;
    case PS_LINK_PAGE_FILES:
        ITEM(0, 26, 320, 16, draw_subject, 0);
        for (int i = 0; i < 6; i++) {
            ITEM(0, (int16_t)(45 + 23 * i), 310, 20, draw_entry, i);
        }
        ITEM(313, 45, 6, 135, draw_scroll, 6);
        break;
    case PS_LINK_PAGE_SETTINGS:
        ITEM(0, 26, 320, 16, draw_subject, 0);
        for (int i = 0; i < 4; i++) {
            int16_t y = (int16_t)(45 + 22 * i);
            ITEM(0, y, 166, 18, draw_setting, i);
            ITEM(166, y, 144, 18, draw_setting_text, i);
        }
        ITEM(313, 45, 6, 84, draw_scroll, 4);
        ITEM(66, 142, 188, 32, draw_setting_value, 0);
        break;
    default: /* message */
        ITEM(140, 28, 40, 32, draw_icon, 0);
        ITEM(4, 64, 312, 68, draw_title, 0);
        for (int i = 0; i < 4; i++) {
            ITEM(0, (int16_t)(138 + 20 * i), 320, 18, draw_line, i);
        }
        ITEM(0, 220, 320, 20, draw_progress, 0);
        break;
    }
    return n;
}

/* ---- state ------------------------------------------------------------- */

static void clear_slots(screen *s)
{
    memset(s->param, 0, sizeof s->param);
    memset(s->text, 0, sizeof s->text);
    memset(s->wave_min, 0, sizeof s->wave_min);
    memset(s->wave_max, 0, sizeof s->wave_max);
    memset(s->has_wave, 0, sizeof s->has_wave);
    s->has_param = 0;
    s->has_text = 0;
}

void screen_init(screen *s)
{
    memset(s, 0, sizeof *s);
    s->page = PS_LINK_PAGE_MESSAGE; /* until the main board says otherwise */
    s->shown = -1;
}

void screen_apply(screen *s, const ps_link_msg *msg)
{
    ps_msg_page page;
    ps_msg_param p;
    ps_msg_text t;
    ps_msg_wave w;
    if (ps_link_unpack_page(msg, &page) == PS_LINK_OK) {
        if (page.page >= PS_LINK_PAGE_COUNT) {
            return;
        }
        s->page = page.page;
        s->ever_linked = true;
        clear_slots(s);
    } else if (ps_link_unpack_param(msg, &p) == PS_LINK_OK) {
        if (p.slot >= PS_LINK_PARAMS) {
            return;
        }
        s->param[p.slot] = p.value;
        s->has_param |= 1u << p.slot;
    } else if (ps_link_unpack_text(msg, &t) == PS_LINK_OK) {
        if (t.slot >= PS_LINK_TEXTS || t.len > PS_LINK_TEXT_MAX) {
            return;
        }
        memcpy(s->text[t.slot], t.text, t.len);
        s->text[t.slot][t.len] = '\0';
        s->has_text |= (uint16_t)(1u << t.slot);
    } else if (ps_link_unpack_wave(msg, &w) == PS_LINK_OK) {
        if (w.first + w.count > PS_LINK_WAVE_COLUMNS) {
            return;
        }
        for (int i = 0; i < w.count; i++) {
            int c = w.first + i;
            s->wave_min[c] = w.min[i];
            s->wave_max[c] = w.max[i];
            s->has_wave[c / 32] |= 1u << c % 32;
        }
    } else {
        return;
    }
    s->clean = false;
}

void screen_set_link(screen *s, bool up)
{
    if (s->linked != up) {
        s->linked = up;
        s->clean = false;
    }
}

void screen_set_power(screen *s, uint8_t level)
{
    if (s->power != level) {
        s->power = level;
        s->clean = false;
    }
}

/* Draws an item on its background, or with fb NULL only sums it up. */
static uint32_t render(screen *s, const screen_item *it, uint16_t *fb)
{
    gfx g;
    gfx_init(&g, fb);
    gfx_clip(&g, it->box);
    gfx_fill(&g, it->box.x, it->box.y, it->box.w, it->box.h, BG);
    it->draw(s, &g, it->box, it->arg);
    s->pixels += g.pixels;
    s->cut += g.cut;
    return g.sum;
}

bool screen_draw(screen *s, uint16_t fb[GFX_W * GFX_H], screen_rect *changed)
{
    if (s->clean && s->shown == s->page) {
        return false;
    }
    screen_item *it = s->item;

    if (s->shown != s->page) {
        s->items = (uint16_t)page_items(s, it);
        gfx g;
        gfx_init(&g, fb);
        gfx_fill(&g, 0, 0, GFX_W, GFX_H, BG);
        s->pixels += g.pixels;
        for (int i = 0; i < s->items; i++) {
            s->drawn[i] = render(s, &it[i], NULL);
            render(s, &it[i], fb);
        }
        s->shown = s->page;
        s->next = 0;
        s->clean = true;
        *changed = (screen_rect){0, 0, GFX_W, GFX_H};
        return true;
    }

    int n = s->items;
    for (int k = 0; k < n; k++) {
        int i = (s->next + k) % n;
        uint32_t sum = render(s, &it[i], NULL);
        if (sum == s->drawn[i]) {
            continue;
        }
        s->drawn[i] = sum;
        render(s, &it[i], fb);
        screen_rect r = it[i].box;
        /* Neighbours in a row that changed too go in one rectangle. */
        while (it[i].run != RUN_NONE && i + 1 < n &&
               it[i + 1].run == it[i].run) {
            sum = render(s, &it[i + 1], NULL);
            if (sum == s->drawn[i + 1]) {
                break;
            }
            s->drawn[++i] = sum;
            render(s, &it[i], fb);
            r.w = (int16_t)(it[i].box.x + it[i].box.w - r.x);
        }
        s->next = (uint16_t)((i + 1) % n);
        *changed = r;
        return true;
    }
    s->clean = true;
    return false;
}
