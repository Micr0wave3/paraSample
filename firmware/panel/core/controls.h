#ifndef CONTROLS_H
#define CONTROLS_H

/* Turns raw readings of the buttons, knobs and encoder into events.
 *
 * Portable: no heap, no global state, no floating point, no SDK; it touches no
 * hardware. NOT PROVEN ON HARDWARE.
 *
 * Call controls_scan every 500 us, once per pad scan, with a fresh conversion
 * of every knob, the encoder pins as they are now, and the columns of one row
 * of the button matrix, the rows in turn: 0, 1, 2, 3, 0, ... Each button is
 * then seen every 2 ms, and all times below are counted in calls.
 *
 * The caller selects the next row only when no pad is being converted: read
 * the columns of the row selected before, after the pads, then select the next
 * one for the following call.
 *
 * Buttons: a press is reported at the first reading that shows it, a release
 * once no reading has shown it closed for 5 ms, 4.5 to 6.5 ms after it
 * opened. So a single disturbed reading gives
 * a short press.
 *
 * Knobs: 0-127, with the ends a little inside the ADC's range so that both are
 * reached. A knob must move about 0.9 of a step from the middle of its present
 * value before a new one is reported.
 *
 * Encoder: the EC11E15244G1 has two clicks per period of its two phases, so
 * one detent is counted at every change of phase A, and phase B gives the
 * direction. This holds whether B is at rest at a click or changes there.
 * Positive when A changes before B. A change must hold for 2 ms to count. */

#include <stdbool.h>
#include <stdint.h>

#include "ps_link.h"

#define CONTROLS_ROWS 4
#define CONTROLS_COLUMNS 8
#define CONTROLS_KNOBS PS_LINK_KNOBS

#define CONTROLS_RELEASE_CALLS 10 /* 5 ms open */
#define CONTROLS_ENC_STABLE 4     /* readings alike: 2 ms */
#define CONTROLS_KNOB_LOW 48      /* counts for value 0, */
#define CONTROLS_KNOB_HIGH 4047   /* and for 127 */
#define CONTROLS_KNOB_HYSTERESIS 12 /* counts past half a step */
#define CONTROLS_KNOB_SETTLE 64   /* calls after the start without events */

/* At most this many from one call: a row, the knobs and the encoder. */
#define CONTROLS_EVENTS_MAX (CONTROLS_COLUMNS + CONTROLS_KNOBS + 1)

typedef struct {
    uint8_t row;     /* 0-3, the row that `columns` was read with */
    uint8_t columns; /* levels of COL0-COL7, bit n is COLn; 0 is pressed */
    bool enc_a, enc_b, enc_sw; /* pin levels; all pulled up, closed is low */
    uint16_t knob[CONTROLS_KNOBS]; /* 12-bit; 3 is volume */
} controls_input;

/* One event, ready to be packed for the link. */
typedef struct {
    uint8_t type; /* PS_LINK_BUTTON, PS_LINK_KNOB or PS_LINK_ENCODER */
    union {
        ps_msg_button button; /* number is row * 8 + column: SW1 is 0 */
        ps_msg_knob knob;
        ps_msg_encoder encoder;
    } m;
} control_event;

/* All zero is the starting state. The first four fields are the present state
 * of the controls, for sending them all again. */
typedef struct {
    uint32_t down;                       /* bit n: button n is held */
    uint8_t knob_value[CONTROLS_KNOBS];  /* 0-127 */
    uint16_t position;                   /* detents, rolls over */
    bool pushed;

    uint32_t calls;                      /* wraps: only differences count */
    uint8_t age;                         /* calls up to CONTROLS_KNOB_SETTLE */
    uint32_t last_closed[CONTROLS_ROWS * CONTROLS_COLUMNS];
    uint32_t push_closed;
    int32_t knob_smooth[CONTROLS_KNOBS]; /* counts times 16 */
    uint8_t phase_a, phase_b;            /* accepted pin levels */
    uint8_t count_a, count_b;            /* readings unlike them */
    int8_t direction;                    /* of the last detent */
} controls;

void controls_init(controls *c);

/* Takes one set of readings and writes the events. Returns their number. */
int controls_scan(controls *c, const controls_input *in,
                  control_event out[CONTROLS_EVENTS_MAX]);

#endif
