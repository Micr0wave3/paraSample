#ifndef STRIKES_H
#define STRIKES_H

/* Records how the force on one pad rises, to replace the guesses in pads.h by
 * measured numbers: the main program is strikes/main.c.
 *
 * Portable: no heap, no SDK. Feed it one 12-bit reading every 50 us. */

#include <stdbool.h>
#include <stdint.h>

#define STRIKES_US 50      /* between two readings */
#define STRIKES_BEFORE 40  /* readings kept from before the strike, 2 ms */
#define STRIKES_LENGTH 440 /* in all, 22 ms */
#define STRIKES_START 80   /* counts above rest that begin a strike */
#define STRIKES_QUIET 400  /* readings, 20 ms, near rest before the next one */

typedef struct {
    uint16_t curve[STRIKES_LENGTH]; /* the last strike, oldest first */
    uint16_t rest;                  /* before it */
    uint16_t peak;                  /* highest reading */
    /* From 10 to 90 % of the highest force, in us; the force is taken as
     * proportional to the sheet's conductance, r / (4096 - r). */
    uint32_t rise_us;

    uint32_t rest_16;  /* times 16 */
    uint16_t ring[STRIKES_BEFORE];
    uint8_t at;
    uint16_t have;     /* readings of the curve so far; 0: waiting */
    uint16_t quiet;
    bool started;
} strikes;

/* All zero is the starting state. True when a strike has been recorded; it
 * stays in s->curve for at least 20 ms. */
bool strikes_feed(strikes *s, uint16_t reading);

#endif
