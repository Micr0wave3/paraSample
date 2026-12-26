#ifndef SCREEN_H
#define SCREEN_H

/* The pages of the 320 x 240 screen, drawn from what the main board sends.
 *
 * Portable: no heap, no global state, no floating point, no SDK. NOT PROVEN ON
 * HARDWARE.
 *
 * The frame buffer is the caller's: 320 x 240 RGB565 values, row by row, to be
 * sent to the display high byte first. After screen_apply and the screen_set_
 * calls, call screen_draw until it returns false; send each rectangle it
 * gives. Do not call it again while that rectangle is still being sent. The
 * first call draws the whole screen.
 *
 * What the PARAM and TEXT slots of each page mean, and how long each text may
 * be, is in firmware/protocol/messages.md, "Screen slots". PAGE empties them
 * all; an empty slot is shown as "--" or left out, and values out of range are
 * held at the range's end. */

#include <stdbool.h>
#include <stdint.h>

#include "gfx.h"
#include "ps_link.h"

typedef gfx_rect screen_rect;

/* Parts of a page that are redrawn on their own. A screen is about 7 KB: keep
 * it off the stack. */
#define SCREEN_ITEMS_MAX 256

typedef struct screen screen;

typedef struct {
    screen_rect box;
    void (*draw)(const screen *s, gfx *g, screen_rect box, int arg);
    int16_t arg;
    uint8_t run; /* changed neighbours of one run are sent together */
} screen_item;

struct screen {
    uint8_t page; /* ps_link_page */
    bool linked, ever_linked;
    uint8_t power; /* ps_link_power_level */
    int16_t param[PS_LINK_PARAMS];
    uint32_t has_param;                               /* bit per slot */
    char text[PS_LINK_TEXTS][PS_LINK_TEXT_MAX + 1];
    uint16_t has_text;
    int8_t wave_min[PS_LINK_WAVE_COLUMNS], wave_max[PS_LINK_WAVE_COLUMNS];
    uint32_t has_wave[PS_LINK_WAVE_COLUMNS / 32];
    uint16_t mark_at[PS_LINK_MARKS_MAX]; /* chop marks, 0-1000 */
    uint32_t has_mark[PS_LINK_MARKS_MAX / 32];
    uint8_t marks; /* in all */

    bool clean;                      /* nothing to draw */
    int shown;                       /* page in the buffer, -1 none */
    screen_item item[SCREEN_ITEMS_MAX]; /* of that page */
    uint16_t items;
    uint16_t next;                   /* item to look at first */
    uint32_t drawn[SCREEN_ITEMS_MAX]; /* sum of each item in the buffer */
    uint32_t pixels, cut;            /* written, and text lost to a clip */
};

/* Empty slots, no link, default power. */
void screen_init(screen *s);

/* Takes PAGE, PARAM, TEXT, WAVE and MARKS; other and damaged messages do nothing. */
void screen_apply(screen *s, const ps_link_msg *msg);

void screen_set_link(screen *s, bool up);
void screen_set_power(screen *s, uint8_t level);

/* Brings one part of the buffer up to date and says which. False when there is
 * nothing left to draw. */
bool screen_draw(screen *s, uint16_t fb[GFX_W * GFX_H], screen_rect *changed);

#endif
