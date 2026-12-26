#ifndef POWER_H
#define POWER_H

/* What the USB source can give, from the voltages on the two CC pins.
 *
 * Portable: no heap, no global state, no floating point, no SDK. NOT PROVEN ON
 * HARDWARE. Only one CC pin is connected, either of them; unplugged, both read
 * near 0. A reading above 2.2 V is not a source's advertisement (it can be the
 * cable's own supply) and is ignored. */

#include <stdint.h>

#include "ps_link.h"

#define POWER_1A5_MV 660
#define POWER_3A_MV 1230
#define POWER_CC_MAX_MV 2200
#define POWER_HYSTERESIS_MV 30 /* either side of a limit */
#define POWER_DOWN_MS 10   /* a lower level must last this long, */
#define POWER_UP_MS 100    /* a higher one this long */

/* The level one pair of readings shows: a ps_link_power_level. */
uint8_t power_level(uint16_t cc1_mv, uint16_t cc2_mv);

/* The level to act on. All zero is the starting state: default. */
typedef struct {
    uint8_t level;    /* ps_link_power_level */
    uint8_t changing; /* 0: no change under way, 1: upwards, 2: downwards */
    uint8_t next;     /* the level changed to: the nearest one seen */
    uint32_t since_ms;
} power;

/* Takes the readings at time now_ms and returns the level. Call it every few
 * milliseconds. Readings close to a limit leave the level as it is, and short
 * disturbances, such as USB-PD messages on the CC line, change nothing. */
uint8_t power_update(power *p, uint16_t cc1_mv, uint16_t cc2_mv,
                     uint32_t now_ms);

#endif
