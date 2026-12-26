#ifndef LEDS_H
#define LEDS_H

/* The 49 LEDs: effects, and the current limit.
 *
 * Portable: no heap, no global state, no floating point, no SDK. NOT PROVEN ON
 * HARDWARE. LEDs are numbered in chain order: 0-16 under the pads
 * (SK6812MINI), 17-48 under buttons 0-31 (WS2812B-2020).
 *
 * The current limit. All LEDs are counted as 12 mA per colour at full (the
 * SK6812; the WS2812B-2020 takes less) and 1 mA each while dark: at most 0.4 A
 * for any table. On a default USB source the colours get 11 mA together and no
 * LED more than 1/16 of its brightness, so that the LEDs stay within 40 mA
 * with their real idle current of at most 29 mA (hardware/panel/README.md).
 *
 * Over the limit all LEDs are scaled by the same part, so colours keep their
 * mix. That part depends only on the table, with every LED counted as on:
 * blinking, pulsing and flashing never change the brightness of other LEDs.
 * It falls at once and recovers over about a second. A colour that is lit
 * stays at least at 1 of 255. */

#include <stdint.h>

#include "ps_link.h"

#define LEDS_COUNT PS_LINK_LEDS
#define LEDS_CHANNEL_MA 12 /* one colour at 255 */
#define LEDS_IDLE_MA 1     /* each LED, dark */
#define LEDS_MAX_MA 400
#define LEDS_DEFAULT_COLOUR_MA 11 /* default source: all colours together, */
#define LEDS_DEFAULT_CEILING 16   /* and each at most this part, 1/16 */

#define LEDS_BLINK_MS 512  /* period, lit for the first half */
#define LEDS_PULSE_MS 1024 /* period, between 1/8 and full */
#define LEDS_FLASH_MS 256  /* fade after a hit */
#define LEDS_FLASH_REST 64 /* of 256: brightness without a hit */

typedef struct {
    ps_link_led led[LEDS_COUNT]; /* the table */
    uint8_t power;               /* ps_link_power_level */
    uint32_t hit_ms[LEDS_COUNT];
    bool flashing[LEDS_COUNT];
    uint32_t scale;              /* applied last, of 65536 */
    uint32_t scale_ms;           /* when */
} leds;

/* All LEDs off, default power. */
void leds_init(leds *l);

/* Takes one LEDS message into the table. */
void leds_set(leds *l, const ps_msg_leds *m);

void leds_set_power(leds *l, uint8_t level);

/* The pad or button of this LED has been hit. */
void leds_hit(leds *l, unsigned led, uint32_t now_ms);

/* The chain's words at time now_ms, one per LED, ready for the PIO: green in
 * bits 31-24, red 23-16, blue 15-8, sent from bit 31 down; bits 7-0 are 0. */
void leds_render(leds *l, uint32_t now_ms, uint32_t out[LEDS_COUNT]);

#endif
