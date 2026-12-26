#ifndef PS_UI_H
#define PS_UI_H

/* What core 1 does: the screen and the LEDs, from items that core 0 passes on.
 *
 * Portable: no heap, no SDK, no hardware. NOT PROVEN ON HARDWARE. */

#include <stdbool.h>
#include <stdint.h>

#include "leds.h"
#include "ps_link.h"
#include "screen.h"

#define UI_LED_MS 16       /* 62 frames a second */
#define UI_PAGE_QUIET_MS 4 /* a page is complete after this long without a */
#define UI_PAGE_MOST_MS 60 /* message for it, or this long after PAGE */

typedef enum {
    UI_MESSAGE, /* msg: LEDS, PAGE, PARAM, TEXT, WAVE or MARKS */
    UI_LINK,    /* value: 1 the main board is there, 0 it is not */
    UI_POWER,   /* value: ps_link_power_level; the first one lights the panel */
    UI_HIT      /* value: the LED whose pad or button was hit */
} ui_kind;

/* One item of the queue from core 0 to core 1. */
typedef struct {
    uint8_t kind, value;
    ps_link_msg msg;
} ui_item;

#define UI_QUEUE 128 /* items: a page takes at most 60, LEDs included */

typedef struct {
    screen screen;
    leds leds;
    bool power_known; /* until then all is dark */
    bool linked;
    bool stale;       /* the link was lost: wait for the next PAGE */
    bool filling;     /* a page's slots are arriving */
    uint32_t page_ms, slot_ms;
    bool led_once;
    uint32_t led_ms;
    uint8_t rects;    /* handed out so far, up to 2 */
} ui;

void ui_init(ui *u);
void ui_take(ui *u, const ui_item *item, uint32_t now_ms);

/* The chain's words when a frame is due, limited to what the USB source gives;
 * the caller sends them as they are. */
bool ui_leds(ui *u, uint32_t now_ms, uint32_t out[LEDS_COUNT]);

/* The next rectangle to send. Call it only when the one before has been sent
 * completely. False: nothing to do now. */
bool ui_draw(ui *u, uint32_t now_ms, uint16_t fb[GFX_W * GFX_H],
             screen_rect *changed);

/* Backlight, 0 to 100 %. Off until the USB source is known and the screen
 * shows a whole picture; half on a source of 500 mA. */
uint8_t ui_backlight(const ui *u);

#endif
