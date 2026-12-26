#include "gfx.h"

#include <stddef.h>
#include <string.h>

#include "font.h"

void gfx_init(gfx *g, uint16_t *fb)
{
    memset(g, 0, sizeof *g);
    g->fb = fb;
    g->clip = (gfx_rect){0, 0, GFX_W, GFX_H};
}

/* FNV-1a, one word at a time, and the high half folded back: a multiply only
 * carries upwards, and words that differ high up alone would soon cancel. */
static void add(gfx *g, uint32_t v)
{
    g->sum = (g->sum ^ v) * 16777619u;
    g->sum ^= g->sum >> 15;
}

void gfx_clip(gfx *g, gfx_rect box)
{
    int x0 = box.x > 0 ? box.x : 0, y0 = box.y > 0 ? box.y : 0;
    int x1 = box.x + box.w < GFX_W ? box.x + box.w : GFX_W;
    int y1 = box.y + box.h < GFX_H ? box.y + box.h : GFX_H;
    g->clip = (gfx_rect){(int16_t)x0, (int16_t)y0,
                         (int16_t)(x1 > x0 ? x1 - x0 : 0),
                         (int16_t)(y1 > y0 ? y1 - y0 : 0)};
}

/* Cuts the rectangle to the clip. False if nothing is left. */
static bool cut(const gfx *g, int *x, int *y, int *w, int *h)
{
    int x1 = *x + *w, y1 = *y + *h;
    if (*x < g->clip.x) {
        *x = g->clip.x;
    }
    if (*y < g->clip.y) {
        *y = g->clip.y;
    }
    if (x1 > g->clip.x + g->clip.w) {
        x1 = g->clip.x + g->clip.w;
    }
    if (y1 > g->clip.y + g->clip.h) {
        y1 = g->clip.y + g->clip.h;
    }
    *w = x1 - *x;
    *h = y1 - *y;
    return *w > 0 && *h > 0;
}

static void paint(gfx *g, int x, int y, int w, int h, uint16_t colour)
{
    if (g->fb == NULL || !cut(g, &x, &y, &w, &h)) {
        return;
    }
    for (int row = y; row < y + h; row++) {
        uint16_t *p = &g->fb[row * GFX_W + x];
        for (int i = 0; i < w; i++) {
            p[i] = colour;
        }
    }
    g->pixels += (uint32_t)(w * h);
}

void gfx_fill(gfx *g, int x, int y, int w, int h, uint16_t colour)
{
    /* Calls that miss the clip are left out of the sum: they change nothing. */
    if (!cut(g, &x, &y, &w, &h)) {
        return;
    }
    add(g, (uint32_t)x << 16 | (uint32_t)y);
    add(g, (uint32_t)w << 16 | (uint32_t)h);
    add(g, colour);
    paint(g, x, y, w, h, colour);
}

void gfx_frame(gfx *g, int x, int y, int w, int h, int t, uint16_t colour)
{
    gfx_fill(g, x, y, w, t, colour);
    gfx_fill(g, x, y + h - t, w, t, colour);
    gfx_fill(g, x, y + t, t, h - 2 * t, colour);
    gfx_fill(g, x + w - t, y + t, t, h - 2 * t, colour);
}

int gfx_text_width(int chars, gfx_size size)
{
    return chars > 0 ? (chars * FONT_ADVANCE - 1) << size : 0;
}

int gfx_text_fits(int width, gfx_size size)
{
    return width > 0 ? ((width >> size) + 1) / FONT_ADVANCE : 0;
}

static void glyph(gfx *g, int x, int y, gfx_size size, uint16_t colour,
                  char c)
{
    uint32_t bits[FONT_ROWS_MAX];
    font_rows(c, size, bits);
    for (int row = 0; row < FONT_H << size; row++) {
        for (int col = 0; bits[row] >> col; col++) {
            if (!(bits[row] >> col & 1)) {
                continue;
            }
            int px = x + col, py = y + row;
            if (px < g->clip.x || px >= g->clip.x + g->clip.w ||
                py < g->clip.y || py >= g->clip.y + g->clip.h) {
                g->cut++;
                continue;
            }
            g->fb[py * GFX_W + px] = colour;
            g->pixels++;
        }
    }
}

void gfx_text(gfx *g, int x, int y, int width, gfx_size size, gfx_align align,
              uint16_t colour, const char *text)
{
    int fits = gfx_text_fits(width, size);
    int len = 0;
    while (len <= fits && text[len] != '\0') {
        len++;
    }
    bool longer = len > fits;
    if (longer) {
        len = fits;
    }
    if (len == 0) {
        return;
    }
    int used = gfx_text_width(len, size);
    if (align == GFX_CENTRE) {
        x += (width - used) / 2;
    } else if (align == GFX_RIGHT) {
        x += width - used;
    }
    add(g, (uint32_t)x << 16 | (uint32_t)(y & 0xFFFF));
    add(g, (uint32_t)colour << 16 | (uint32_t)size);
    for (int i = 0; i < len; i++) {
        char c = longer && i == len - 1 ? FONT_ELLIPSIS : text[i];
        add(g, (unsigned char)c);
        if (g->fb != NULL) {
            glyph(g, x + (i * FONT_ADVANCE << size), y, size, colour, c);
        }
    }
}
