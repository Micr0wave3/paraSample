#ifndef PS_GFX_H
#define PS_GFX_H

/* Drawing into a 320 x 240 RGB565 frame buffer: filled rectangles and text.
 * Everything is clipped to a box, so nothing is ever written outside the
 * buffer. A dry context writes nothing and only sums up what would be drawn:
 * equal sums mean equal pixels.
 *
 * Portable: no heap, no global state, no floating point, no SDK. */

#include <stdbool.h>
#include <stdint.h>

#define GFX_W 320
#define GFX_H 240

#define GFX_RGB(r, g, b)                                                      \
    ((uint16_t)((((r) & 0xF8) << 8) | (((g) & 0xFC) << 3) | ((b) >> 3)))

typedef struct {
    int16_t x, y, w, h;
} gfx_rect;

/* Text sizes: 2 and 4 times the font. A line is 16 or 32 pixels high. */
typedef enum { GFX_SMALL = 1, GFX_LARGE = 2 } gfx_size;
typedef enum { GFX_LEFT, GFX_CENTRE, GFX_RIGHT } gfx_align;

typedef struct {
    uint16_t *fb;    /* GFX_W * GFX_H pixels, or NULL for a dry context */
    gfx_rect clip;   /* within the screen */
    uint32_t sum;    /* of the drawing calls */
    uint32_t pixels; /* written */
    uint32_t cut;    /* text pixels lost to the clip: a layout fault */
} gfx;

/* A context that draws into fb (NULL: dry), clipped to the screen. */
void gfx_init(gfx *g, uint16_t *fb);

void gfx_clip(gfx *g, gfx_rect box);
void gfx_fill(gfx *g, int x, int y, int w, int h, uint16_t colour);
/* A rectangle's outline, `t` pixels thick, inside it. */
void gfx_frame(gfx *g, int x, int y, int w, int h, int t, uint16_t colour);

/* Width of this many characters, without the blank column at the end. */
int gfx_text_width(int chars, gfx_size size);

/* Characters of this size that fit into a width. */
int gfx_text_fits(int width, gfx_size size);

/* One line in a box starting at (x, y), `width` wide. A string too long for it
 * is cut and ends in an ellipsis, so no glyph is ever drawn in part. */
void gfx_text(gfx *g, int x, int y, int width, gfx_size size, gfx_align align,
              uint16_t colour, const char *text);

#endif
