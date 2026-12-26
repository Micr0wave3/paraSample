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
 * What the PARAM and TEXT slots mean. PAGE empties them all; an empty slot is
 * shown as "--" or left out, and values out of range are held at the range's
 * end. The main board formats all numbers that need units, as text.
 *
 * On every page:
 *   TEXT 0 project           TEXT 1 subject: sample, effect, pattern, folder
 *   TEXT 2-4 labels of K1-K3, TEXT 5-7 their values
 *   PARAM 0-2 positions of K1-K3, 0-127 (without a value text the number is
 *   shown), PARAM 3 volume 0-127, 4 tempo in 0.1 BPM, 5 card
 *   (screen_card), 6 flags (SCREEN_PLAYING, SCREEN_RECORDING), 7 bank 0-9
 *
 * Play:    PARAM 8 and 9 levels left and right 0-127, 10 last pad 0-16 (16 the
 *          sub pad), 11 pads with a sample and 12 pads sounding (bit n is pad
 *          n), 13 the sub pad (bit 0 has a sample, bit 1 sounding)
 *          TEXT 8 position, 9 modes, 10 length
 * Sample:  PARAM 8 selected mark (0 start, 1 end, 2 loop)
 *          TEXT 8 start, 9 end, 10 loop times
 * Both, and the wave: PARAM 14 play position, 15 start, 16 end, 17 loop
 *          point, each 0-1000 of the sample; below 0 is none
 * Effect:  PARAM 8 slot (screen_fx_slot), 9 on
 * Pattern: PARAM 8 pattern 1-160, 9 bars 1-64, 10 shown bar from 0,
 *          11 playing step 0-15 (below 0 none), 12 steps with notes (bit n)
 *          TEXT 8 quantise, 9 shuffle
 * Step:    PARAM 8 selected step 0-15, 10 shown bar from 0, 11 playing step,
 *          16-31 velocity of each step, 0 is no note
 *          TEXT 8 note length of the selected step
 * Mixer:   PARAM 8-12 faders 0-127, 13 selected strip 0-4, 16-20 meters 0-127
 *          TEXT 8-12 strip names, 13 the selected strip's level
 * DJ:      PARAM 8, 9 tempo of deck A, B in 0.1 BPM, 10, 11 position 0-1000,
 *          12 bits: A playing, B playing, A cue, B cue (phones), 13 crossfader
 *          0-127, 14 synced. TEXT 8, 9 track of deck A, B
 * Files:   TEXT 8-13 six entries, PARAM 8 selected row 0-5, 9 which rows are
 *          folders (bit n), 10 entries in the folder, 11 the first one shown
 * Settings: TEXT 8-11 names, 12-15 values of four rows, PARAM 8 selected row
 *          0-3, 10 number of settings, 11 the first one shown
 * Message: TEXT 1 headline, 8-11 lines, PARAM 8 kind (screen_message),
 *          9 progress 0-1000, below 0 none */

#include <stdbool.h>
#include <stdint.h>

#include "gfx.h"
#include "ps_link.h"

#define SCREEN_PLAYING 1
#define SCREEN_RECORDING 2

typedef enum {
    SCREEN_CARD_NONE,
    SCREEN_CARD_READY,
    SCREEN_CARD_BUSY,
    SCREEN_CARD_ERROR
} screen_card;

typedef enum {
    SCREEN_FX_BUS1,
    SCREEN_FX_BUS2,
    SCREEN_FX_MASTER1,
    SCREEN_FX_MASTER2,
    SCREEN_FX_INPUT
} screen_fx_slot;

typedef enum {
    SCREEN_MESSAGE_INFO,
    SCREEN_MESSAGE_WARNING,
    SCREEN_MESSAGE_ERROR
} screen_message;

typedef gfx_rect screen_rect;

/* Parts of a page that are redrawn on their own. A screen is about 4 KB: keep
 * it off the stack. */
#define SCREEN_ITEMS_MAX 144

typedef struct screen screen;

typedef struct {
    screen_rect box;
    void (*draw)(const screen *s, gfx *g, screen_rect box, int arg);
    int16_t arg;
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

/* Takes PAGE, PARAM, TEXT and WAVE; other and damaged messages do nothing. */
void screen_apply(screen *s, const ps_link_msg *msg);

void screen_set_link(screen *s, bool up);
void screen_set_power(screen *s, uint8_t level);

/* Brings one part of the buffer up to date and says which. False when there is
 * nothing left to draw. */
bool screen_draw(screen *s, uint16_t fb[GFX_W * GFX_H], screen_rect *changed);

#endif
