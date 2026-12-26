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

/* The largest text that shows all of it: one large line, two large lines, or
 * small; centred in the box. */
static void headline(gfx *g, screen_rect b, uint16_t colour, const char *in)
{
    char first[PS_LINK_TEXT_MAX + 1];
    const char *second;
    int fits = gfx_text_fits(b.w, GFX_LARGE);
    if ((int)strlen(in) <= fits) {
        gfx_text(g, b.x, b.y + (b.h - 28) / 2, b.w, GFX_LARGE, GFX_CENTRE,
                 colour, in);
    } else if (b.h >= 64 && wrap(in, fits, first, &second)) {
        int y = b.y + (b.h - 64) / 2;
        gfx_text(g, b.x, y, b.w, GFX_LARGE, GFX_CENTRE, colour, first);
        gfx_text(g, b.x, y + 34, b.w, GFX_LARGE, GFX_CENTRE, colour, second);
    } else if ((int)strlen(in) > gfx_text_fits(b.w, GFX_SMALL) &&
               wrap(in, gfx_text_fits(b.w, GFX_SMALL), first, &second)) {
        int y = b.y + (b.h - 34) / 2;
        gfx_text(g, b.x, y, b.w, GFX_SMALL, GFX_CENTRE, colour, first);
        gfx_text(g, b.x, y + 18, b.w, GFX_SMALL, GFX_CENTRE, colour, second);
    } else {
        gfx_text(g, b.x, b.y + (b.h - 14) / 2, b.w, GFX_SMALL, GFX_CENTRE,
                 colour, in);
    }
}

/* ---- status bar and knob fields ---------------------------------------- */

static void draw_status(const screen *s, gfx *g, screen_rect b, int arg)
{
    static const char *const name[PS_LINK_PAGE_COUNT] = {
        "PLAY", "EDIT", "FX", "PTN", "STEP", "MIX", "DJ", "FILE", "SET",
        "MSG"};
    (void)arg;
    gfx_fill(g, 0, 0, b.w, 20, BAND);
    gfx_fill(g, 0, 20, b.w, 2, accent(s));
    chip(g, 0, 0, 56, 20, GFX_SMALL, true, accent(s), name[s->page]);

    if (s->linked) {
        gfx_text(g, 62, 3, 118, GFX_SMALL, GFX_LEFT, WHITE,
                 text(s, 0, "--"));
    } else {
        chip(g, 62, 1, 96, 18, GFX_SMALL, true, WARN, "NO LINK");
    }

    int flags = param(s, 6, 0, 3, 0);
    if (flags & SCREEN_RECORDING) {
        disc(g, 185, 5, WARN);
    } else if (flags & SCREEN_PLAYING) {
        right(g, 187, 3, 7, WHITE);
    }

    char bpm[8];
    tempo(bpm, s, 4);
    gfx_text(g, 200, 3, 58, GFX_SMALL, GFX_RIGHT, WHITE, bpm);

    /* Card: an outline with a cut corner. */
    int card = param(s, 5, SCREEN_CARD_NONE, SCREEN_CARD_ERROR, -1);
    uint16_t c = card == SCREEN_CARD_NONE || card == SCREEN_CARD_ERROR ? WARN
                 : card == -1 ? LINE : WHITE;
    gfx_frame(g, 265, 3, 12, 15, 2, c);
    gfx_fill(g, 273, 3, 4, 3, BAND);
    gfx_fill(g, 272, 4, 2, 3, c);
    if (card == SCREEN_CARD_BUSY) {
        gfx_fill(g, 268, 9, 6, 6, accent(s));
    } else if (card == SCREEN_CARD_ERROR) {
        gfx_fill(g, 270, 7, 2, 5, c);
        gfx_fill(g, 270, 13, 2, 2, c);
    } else if (card == SCREEN_CARD_NONE) {
        for (int i = 0; i < 14; i++) {
            gfx_fill(g, 264 + i, 17 - i, 2, 2, c);
        }
    }

    /* Link: two joined blocks, apart when lost. */
    if (s->linked) {
        gfx_fill(g, 283, 7, 6, 8, WHITE);
        gfx_fill(g, 289, 10, 4, 2, WHITE);
        gfx_fill(g, 293, 7, 6, 8, WHITE);
    } else {
        gfx_fill(g, 282, 7, 5, 8, WARN);
        gfx_fill(g, 295, 7, 5, 8, WARN);
        for (int i = 0; i < 6; i++) {
            gfx_fill(g, 288 + i, 13 - i, 2, 2, WARN);
        }
    }

    /* USB power: one to three rising bars. */
    int level = s->power <= PS_LINK_POWER_3A ? s->power : 0;
    for (int i = 0; i < 3; i++) {
        gfx_fill(g, 304 + 5 * i, 12 - 4 * i, 4, 5 + 4 * i,
                 i > level ? LINE : level == 0 ? WARN : WHITE);
    }
}

static void draw_knob(const screen *s, gfx *g, screen_rect b, int knob)
{
    static const char *const name[3] = {"K1", "K2", "K3"};
    char number[16] = "--";
    int at = param(s, knob, 0, 127, -1);
    if (at >= 0) {
        snprintf(number, sizeof number, "%d", at);
    }
    gfx_fill(g, b.x, b.y, b.w, b.h, BAND);
    gfx_fill(g, b.x, b.y, b.w, 2, accent(s));
    gfx_text(g, b.x + 1, b.y + 5, b.w - 2, GFX_SMALL, GFX_CENTRE, LABEL,
             text(s, 2 + knob, name[knob]));
    gfx_text(g, b.x + 1, b.y + 24, b.w - 2, GFX_SMALL, GFX_CENTRE, WHITE,
             text(s, 5 + knob, number));
    gfx_frame(g, b.x + 4, b.y + 42, b.w - 8, 8, 1, LINE);
    if (at > 0) {
        gfx_fill(g, b.x + 5, b.y + 43, (at * (b.w - 10) + 126) / 127, 6,
                 accent(s));
    }
}

/* ---- waveform ---------------------------------------------------------- */

#define WAVE_X 4
#define WAVE_W 312

/* A mark's left pixel; its 2 pixels stay within the wave. */
static int mark_x(int at)
{
    return WAVE_X + at * (WAVE_W - 2) / 1000;
}

/* One of the 128 columns. The marks are drawn whole and clipped to it. */
static void draw_column(const screen *s, gfx *g, screen_rect b, int column)
{
    int start = position(s, 15), end = position(s, 16);
    int loop = position(s, 17), play = position(s, 14);
    int mid = b.y + b.h / 2, half = b.h / 2 - 1;
    int centre = b.x + b.w / 2;
    bool inside = (start < 0 || centre >= mark_x(start)) &&
                  (end < 0 || centre < mark_x(end) + 2);

    if (s->has_wave[column / 32] >> column % 32 & 1) {
        int top = mid - s->wave_max[column] * half / 128;
        int bottom = mid - s->wave_min[column] * half / 128;
        if (bottom - top < 1) {
            bottom = top + 1;
        }
        gfx_fill(g, b.x, top, b.w, bottom - top + 1,
                 inside ? accent(s) : LINE);
    } else if (column % 4 < 2) {
        gfx_fill(g, b.x, mid, b.w, 1, LINE);
    }

    if (start >= 0) {
        gfx_fill(g, mark_x(start), b.y, 2, b.h, MARK_START);
        right(g, mark_x(start) + 2, b.y, 6, MARK_START);
    }
    if (end >= 0) {
        int x = mark_x(end);
        gfx_fill(g, x, b.y, 2, b.h, MARK_END);
        for (int i = 0; i < 6; i++) {
            gfx_fill(g, x - 1 - i, b.y + i, 1, 11 - 2 * i, MARK_END);
        }
    }
    if (loop >= 0) {
        int x = mark_x(loop);
        for (int y = b.y; y < b.y + b.h; y += 6) {
            gfx_fill(g, x, y, 2, 3, MARK_LOOP);
        }
        right(g, x + 2, b.y + b.h - 11, 6, MARK_LOOP);
    }
    if (play >= 0) {
        gfx_fill(g, mark_x(play), b.y, 2, b.h, WHITE);
    }
}

static int add_wave(screen_item *it, int n, int y, int h)
{
    for (int i = 0; i < PS_LINK_WAVE_COLUMNS; i++) {
        int x0 = WAVE_X + i * WAVE_W / PS_LINK_WAVE_COLUMNS;
        int x1 = WAVE_X + (i + 1) * WAVE_W / PS_LINK_WAVE_COLUMNS;
        it[n++] = (screen_item){{(int16_t)x0, (int16_t)y, (int16_t)(x1 - x0),
                          (int16_t)h}, draw_column, (int16_t)i};
    }
    return n;
}

/* ---- play -------------------------------------------------------------- */

static void draw_subject(const screen *s, gfx *g, screen_rect b, int arg)
{
    static const char *const empty[PS_LINK_PAGE_COUNT] = {
        [PS_LINK_PAGE_SETTINGS] = "SETTINGS"};
    (void)arg;
    gfx_text(g, b.x + 8, b.y + 2, b.w - 16, GFX_SMALL, GFX_LEFT, WHITE,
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

static void draw_times(const screen *s, gfx *g, screen_rect b, int arg)
{
    (void)arg;
    char length[PS_LINK_TEXT_MAX + 3];
    snprintf(length, sizeof length, "/ %s", text(s, 10, "--"));
    gfx_text(g, b.x, b.y, b.w, GFX_SMALL, GFX_RIGHT, WHITE, text(s, 8, "--"));
    gfx_text(g, b.x, b.y + 18, b.w, GFX_SMALL, GFX_RIGHT, LABEL, length);
}

static void draw_modes(const screen *s, gfx *g, screen_rect b, int arg)
{
    (void)arg;
    gfx_text(g, b.x + 8, b.y + 2, b.w - 8, GFX_SMALL, GFX_LEFT, LABEL,
             text(s, 9, ""));
}

/* The pads as they lie: 1-4 in the top row, the sub pad below. A pad with a
 * sample is outlined, a sounding one filled, the last one hit framed. */
static void draw_pads(const screen *s, gfx *g, screen_rect b, int arg)
{
    (void)arg;
    int loaded = has(s, 11) ? (uint16_t)s->param[11] : 0;
    int sounding = has(s, 12) ? (uint16_t)s->param[12] : 0;
    int sub = param(s, 13, 0, 3, 0);
    int last = param(s, 10, 0, 16, -1);
    for (int pad = 0; pad <= 16; pad++) {
        bool is_sub = pad == 16;
        int x = b.x + (is_sub ? 0 : pad % 4 * 18);
        int y = b.y + (is_sub ? 64 : pad / 4 * 16);
        int w = is_sub ? 72 : 18, h = is_sub ? 10 : 16;
        bool on = is_sub ? sub & 2 : sounding >> pad & 1;
        bool full = is_sub ? sub & 1 : loaded >> pad & 1;
        if (on) {
            gfx_fill(g, x + 2, y + 2, w - 4, h - 4, accent(s));
        } else if (full) {
            gfx_frame(g, x + 2, y + 2, w - 4, h - 4, 2, LABEL);
        } else {
            gfx_fill(g, x + w / 2 - 1, y + h / 2 - 1, 2, 2, LINE);
        }
        if (pad == last) {
            gfx_frame(g, x, y, w, h, 2, WHITE);
        }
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

/* The selected mark's time, large. */
static void draw_selected(const screen *s, gfx *g, screen_rect b, int arg)
{
    (void)arg;
    int mark = param(s, 8, 0, 2, 0);
    chip(g, b.x + 4, b.y, 72, 17, GFX_SMALL, true, mark_colour[mark],
         mark_name[mark]);
    gfx_text(g, b.x + 4, b.y + 20, b.w - 4, GFX_LARGE, GFX_LEFT, WHITE,
             text(s, 8 + mark, "--"));
}

static void draw_others(const screen *s, gfx *g, screen_rect b, int arg)
{
    (void)arg;
    int selected = param(s, 8, 0, 2, 0);
    int y = b.y + 4;
    for (int mark = 0; mark < 3; mark++) {
        if (mark == selected) {
            continue;
        }
        char initial[2] = {mark_name[mark][0], '\0'};
        gfx_text(g, b.x, y, 10, GFX_SMALL, GFX_LEFT, mark_colour[mark],
                 initial);
        gfx_text(g, b.x + 14, y, b.w - 16, GFX_SMALL, GFX_RIGHT, WHITE,
                 text(s, 8 + mark, "--"));
        y += 24;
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
        chip(g, b.x + 6 + i * 62, b.y, 60, 22, GFX_SMALL, i == slot,
             accent(s), name[i]);
    }
}

static void draw_effect_name(const screen *s, gfx *g, screen_rect b, int arg)
{
    (void)arg;
    b.x += 6;
    b.w -= 12;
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

static void draw_feel(const screen *s, gfx *g, screen_rect b, int arg)
{
    (void)arg;
    gfx_text(g, b.x, b.y, b.w, GFX_SMALL, GFX_RIGHT, LABEL, "QUANT");
    gfx_text(g, b.x, b.y + 16, b.w, GFX_SMALL, GFX_RIGHT, WHITE,
             text(s, 8, "--"));
    gfx_text(g, b.x, b.y + 34, b.w, GFX_SMALL, GFX_RIGHT, WHITE,
             text(s, 9, "--"));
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

static void draw_step_header(const screen *s, gfx *g, screen_rect b, int arg)
{
    (void)arg;
    char step[16] = "--", vel[16] = "--";
    int selected = param(s, 8, 0, 15, -1);
    if (selected >= 0) {
        snprintf(step, sizeof step, "%d", selected + 1);
        if (has(s, 16 + selected)) {
            int v = param(s, 16 + selected, 0, 127, 0);
            if (v) {
                snprintf(vel, sizeof vel, "%d", v);
            } else {
                strcpy(vel, "OFF");
            }
        }
    }
    gfx_text(g, b.x + 8, b.y + 14, 48, GFX_SMALL, GFX_LEFT, LABEL, "STEP");
    gfx_text(g, b.x + 64, b.y, 48, GFX_LARGE, GFX_LEFT, accent(s), step);
    gfx_text(g, b.x + 172, b.y + 14, 36, GFX_SMALL, GFX_LEFT, LABEL, "VEL");
    gfx_text(g, b.x + 216, b.y, 96, GFX_LARGE, GFX_RIGHT, WHITE, vel);
}

static void draw_step_length(const screen *s, gfx *g, screen_rect b, int arg)
{
    (void)arg;
    char bar_name[12] = "BAR --";
    if (has(s, 10)) {
        snprintf(bar_name, sizeof bar_name, "BAR %d",
                 param(s, 10, 0, 63, 0) + 1);
    }
    gfx_text(g, b.x + 8, b.y + 2, 48, GFX_SMALL, GFX_LEFT, LABEL, "LEN");
    gfx_text(g, b.x + 56, b.y + 2, 160, GFX_SMALL, GFX_LEFT, WHITE,
             text(s, 8, "--"));
    gfx_text(g, b.x + 222, b.y + 2, 90, GFX_SMALL, GFX_RIGHT, LABEL,
             bar_name);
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
        int x = 10 + column * 37 + (column >= 4 ? 4 : 0);
        it[n++] = (screen_item){{(int16_t)x, (int16_t)(y + i / 8 * h), 37,
                          (int16_t)h}, draw, (int16_t)i};
    }
    return n;
}

/* ---- mixer ------------------------------------------------------------- */

static const char *strip_name(const screen *s, int i)
{
    static const char *const name[5] = {"BUS1", "BUS2", "DRY", "IN", "OUT"};
    return text(s, 8 + i, name[i]);
}

static void draw_strip_value(const screen *s, gfx *g, screen_rect b, int arg)
{
    (void)arg;
    int selected = param(s, 13, 0, 4, 0);
    char volume[12] = "VOL --";
    if (has(s, 3)) {
        snprintf(volume, sizeof volume, "VOL %d", param(s, 3, 0, 127, 0));
    }
    gfx_text(g, b.x + 8, b.y, 144, GFX_SMALL, GFX_LEFT, WHITE,
             strip_name(s, selected));
    gfx_text(g, b.x + 8, b.y + 18, 144, GFX_SMALL, GFX_LEFT, LABEL, volume);
    gfx_text(g, b.x + 160, b.y + 2, 152, GFX_LARGE, GFX_RIGHT, accent(s),
             text(s, 13, "--"));
}

static void draw_fader(const screen *s, gfx *g, screen_rect b, int i)
{
    int level = param(s, 8 + i, 0, 127, -1);
    bool selected = param(s, 13, 0, 4, 0) == i;
    int x = b.x + b.w / 2;
    gfx_fill(g, x - 2, b.y + 4, 4, b.h - 8, BAND);
    gfx_fill(g, x - 8, b.y + 4, 4, 1, LINE);
    gfx_fill(g, x - 8, b.y + b.h - 5, 4, 1, LINE);
    if (level >= 0) {
        int y = b.y + b.h - 8 - level * (b.h - 8) / 127;
        gfx_fill(g, x - 14, y, 28, 8, selected ? accent(s) : LABEL);
        gfx_fill(g, x - 14, y + 3, 28, 2, BLACK);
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
    chip(g, b.x + 4, b.y, 18, 18, GFX_SMALL, true, accent(s), letter);
    gfx_text(g, b.x + 28, b.y + 2, b.w - 32, GFX_SMALL, GFX_LEFT, WHITE,
             text(s, 8 + deck, "--"));
}

static void draw_deck_tempo(const screen *s, gfx *g, screen_rect b, int deck)
{
    char bpm[8];
    tempo(bpm, s, 8 + deck);
    gfx_text(g, b.x + 8, b.y + 4, b.w - 8, GFX_LARGE, GFX_LEFT, WHITE, bpm);
}

static void draw_deck_position(const screen *s, gfx *g, screen_rect b,
                               int deck)
{
    int at = position(s, 10 + deck);
    gfx_frame(g, b.x, b.y, b.w, b.h, 1, LINE);
    if (at >= 0) {
        int x = at * (b.w - 8) / 1000;
        gfx_fill(g, b.x + 2, b.y + 2, x, b.h - 4, BAND);
        gfx_fill(g, b.x + 2 + x, b.y + 2, 4, b.h - 4, WHITE);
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

static void draw_crossfader(const screen *s, gfx *g, screen_rect b, int arg)
{
    (void)arg;
    int at = param(s, 13, 0, 127, 64);
    if (param(s, 14, 0, 1, 0)) {
        chip(g, b.x + 130, b.y, 60, 17, GFX_SMALL, true, accent(s), "SYNC");
    }
    gfx_text(g, b.x + 8, b.y + 16, 12, GFX_SMALL, GFX_LEFT, LABEL, "A");
    gfx_text(g, b.x + 302, b.y + 16, 12, GFX_SMALL, GFX_LEFT, LABEL, "B");
    gfx_fill(g, b.x + 28, b.y + 22, 264, 4, BAND);
    gfx_fill(g, b.x + 159, b.y + 19, 2, 10, LINE);
    gfx_fill(g, b.x + 28 + at * 254 / 127, b.y + 17, 10, 14, WHITE);
}

/* ---- files and settings ------------------------------------------------ */

static void draw_entry(const screen *s, gfx *g, screen_rect b, int row)
{
    bool selected = param(s, 8, 0, 5, -1) == row;
    bool present = s->has_text >> (8 + row) & 1;
    uint16_t ink = selected ? BLACK : WHITE;
    if (selected) {
        gfx_fill(g, b.x, b.y, b.w, b.h - 1, accent(s));
    }
    if (present && param(s, 9, 0, 63, 0) >> row & 1) { /* a folder */
        gfx_fill(g, b.x + 4, b.y + 5, 6, 3, selected ? BLACK : accent(s));
        gfx_fill(g, b.x + 4, b.y + 7, 14, 10, selected ? BLACK : accent(s));
    } else if (present) {
        gfx_frame(g, b.x + 6, b.y + 4, 10, 14, 1, selected ? BLACK : LABEL);
    }
    gfx_text(g, b.x + 22, b.y + 4, 286, GFX_SMALL, GFX_LEFT, ink,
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

static void draw_setting(const screen *s, gfx *g, screen_rect b, int row)
{
    bool selected = param(s, 8, 0, 3, -1) == row;
    if (selected) {
        gfx_fill(g, b.x, b.y, b.w, b.h - 1, accent(s));
    }
    gfx_text(g, b.x + 6, b.y + 4, 154, GFX_SMALL, GFX_LEFT,
             selected ? BLACK : LABEL,
             text(s, 8 + row, row == 0 ? "--" : ""));
    gfx_text(g, b.x + 170, b.y + 4, 136, GFX_SMALL, GFX_RIGHT,
             selected ? BLACK : WHITE, text(s, 12 + row, ""));
}

/* The selected setting once more, in full and large. */
static void draw_setting_value(const screen *s, gfx *g, screen_rect b, int arg)
{
    (void)arg;
    int row = param(s, 8, 0, 3, -1);
    if (row < 0) {
        return;
    }
    gfx_fill(g, b.x + 8, b.y, b.w - 16, 1, LINE);
    gfx_text(g, b.x + 8, b.y + 3, b.w - 16, GFX_SMALL, GFX_CENTRE, LABEL,
             text(s, 8 + row, "--"));
    const char *value = text(s, 12 + row, "--");
    bool large = (int)strlen(value) <= gfx_text_fits(b.w - 8, GFX_LARGE);
    gfx_text(g, b.x + 4, b.y + (large ? 20 : 28), b.w - 8,
             large ? GFX_LARGE : GFX_SMALL, GFX_CENTRE, WHITE, value);
}

/* ---- message ----------------------------------------------------------- */

static void draw_title(const screen *s, gfx *g, screen_rect b, int arg)
{
    (void)arg;
    int kind = param(s, 8, 0, 2, SCREEN_MESSAGE_INFO);
    int x = b.x + 10, y = b.y + 8;
    if (kind == SCREEN_MESSAGE_INFO) {
        gfx_frame(g, x, y, 32, 32, 3, accent(s));
        gfx_fill(g, x + 14, y + 7, 4, 4, accent(s));
        gfx_fill(g, x + 14, y + 14, 4, 12, accent(s));
    } else { /* a warning triangle, solid for an error */
        for (int i = 0; i < 32; i++) {
            int w = i + 2;
            uint16_t c = kind == SCREEN_MESSAGE_ERROR ? WARN : MIX;
            gfx_fill(g, x + 17 - w / 2 - 1, y + i, w + 1, 1, c);
        }
        gfx_fill(g, x + 14, y + 10, 4, 12, BLACK);
        gfx_fill(g, x + 14, y + 25, 4, 4, BLACK);
    }
    screen_rect rest = {(int16_t)(b.x + 50), b.y, (int16_t)(b.w - 56), b.h};
    headline(g, rest,
             kind == SCREEN_MESSAGE_ERROR ? WARN
             : kind == SCREEN_MESSAGE_WARNING ? MIX : WHITE,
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
    it[n++] = (screen_item){{x, y, w, h}, draw, arg}

/* The items of the present page. They depend on the page alone. */
static int page_items(const screen *s, screen_item it[SCREEN_ITEMS_MAX])
{
    int n = 0;
    ITEM(0, 0, 320, 22, draw_status, 0);
    for (int i = 0; i < 3; i++) {
        ITEM((int16_t)(107 * i), 188, 106, 52, draw_knob, i);
    }
    switch (s->page) {
    case PS_LINK_PAGE_PLAY:
        ITEM(0, 24, 320, 18, draw_subject, 0);
        ITEM(0, 44, 92, 34, draw_pad_name, 0);
        ITEM(92, 44, 130, 34, draw_times, 0);
        ITEM(0, 82, 224, 20, draw_modes, 0);
        ITEM(228, 44, 72, 74, draw_pads, 0);
        ITEM(304, 44, 14, 74, draw_levels, 0);
        n = add_wave(it, n, 122, 64);
        break;
    case PS_LINK_PAGE_SAMPLE_EDIT:
        ITEM(0, 24, 320, 18, draw_subject, 0);
        n = add_wave(it, n, 44, 86);
        ITEM(0, 134, 196, 52, draw_selected, 0);
        ITEM(198, 134, 122, 52, draw_others, 0);
        break;
    case PS_LINK_PAGE_EFFECT:
        ITEM(0, 28, 320, 22, draw_slots, 0);
        ITEM(0, 56, 320, 72, draw_effect_name, 0);
        ITEM(90, 134, 140, 46, draw_on, 0);
        break;
    case PS_LINK_PAGE_PATTERN:
        ITEM(0, 24, 320, 18, draw_subject, 0);
        ITEM(0, 46, 108, 50, draw_pattern_number, 0);
        ITEM(108, 46, 124, 50, draw_bar_number, 0);
        ITEM(232, 46, 80, 50, draw_feel, 0);
        n = add_steps(it, n, 100, 43, draw_pattern_step);
        break;
    case PS_LINK_PAGE_STEP:
        ITEM(0, 24, 320, 18, draw_subject, 0);
        ITEM(0, 46, 320, 32, draw_step_header, 0);
        ITEM(0, 80, 320, 20, draw_step_length, 0);
        n = add_steps(it, n, 102, 42, draw_velocity_step);
        break;
    case PS_LINK_PAGE_MIXER:
        ITEM(0, 24, 320, 34, draw_strip_value, 0);
        for (int i = 0; i < 5; i++) {
            int16_t x = (int16_t)(5 + 62 * i);
            ITEM(x + 6, 62, 32, 100, draw_fader, i);
            ITEM(x + 44, 64, 10, 96, draw_meter, i);
            ITEM(x, 165, 62, 20, draw_strip_name, i);
        }
        break;
    case PS_LINK_PAGE_DJ:
        for (int i = 0; i < 2; i++) {
            int16_t y = (int16_t)(24 + 64 * i);
            ITEM(0, y, 320, 18, draw_track, i);
            ITEM(0, y + 22, 132, 36, draw_deck_tempo, i);
            ITEM(136, y + 22, 176, 16, draw_deck_position, i);
            ITEM(136, y + 42, 176, 18, draw_deck_state, i);
        }
        ITEM(0, 154, 320, 32, draw_crossfader, 0);
        break;
    case PS_LINK_PAGE_FILES:
        ITEM(0, 24, 320, 18, draw_subject, 0);
        for (int i = 0; i < 6; i++) {
            ITEM(0, (int16_t)(45 + 23 * i), 310, 23, draw_entry, i);
        }
        ITEM(313, 45, 6, 137, draw_scroll, 6);
        break;
    case PS_LINK_PAGE_SETTINGS:
        ITEM(0, 24, 320, 18, draw_subject, 0);
        for (int i = 0; i < 4; i++) {
            ITEM(0, (int16_t)(45 + 22 * i), 310, 22, draw_setting, i);
        }
        ITEM(313, 45, 6, 87, draw_scroll, 4);
        ITEM(0, 134, 320, 52, draw_setting_value, 0);
        break;
    default: /* message */
        ITEM(0, 28, 320, 52, draw_title, 0);
        for (int i = 0; i < 4; i++) {
            ITEM(0, (int16_t)(84 + 20 * i), 320, 20, draw_line, i);
        }
        ITEM(0, 166, 320, 20, draw_progress, 0);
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
        /* Neighbouring waveform columns that changed go in one rectangle. */
        while (it[i].draw == draw_column && i + 1 < n &&
               it[i + 1].draw == draw_column) {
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
