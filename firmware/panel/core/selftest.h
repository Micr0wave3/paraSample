#ifndef PS_SELFTEST_H
#define PS_SELFTEST_H

/* A stand-in for the main board inside the panel, for the first power-up: the
 * program of firmware/panel/selftest passes the panel's own frames to it instead
 * of listening to the UART. It shows on the screen which control was moved last,
 * and on the LEDs their order. firmware/panel/README.md, "First power-up".
 * Portable. */

#include "app.h"

typedef struct {
    app *panel;
    ps_link_rx rx;
    ps_link_greet greet;
    uint8_t seq;
    uint32_t hello_ms, shown_ms;
    bool dirty;      /* something has to be shown */
    bool paged;
    uint8_t kind;    /* the title's colour: a ps_link_message_kind */
    bool pushed;
    uint8_t chosen;  /* LED picked with the encoder */
    int lit;         /* LED of the pad or button held, -1 none */
    char line[4][PS_LINK_TEXT_MAX + 1];
} selftest;

void selftest_init(selftest *t, app *panel);

/* Sets the USB source to 500 mA, whatever was read: without a main board
 * nothing holds the CC pins. */
void selftest_reading(app_reading *r);

/* A frame as app_send gives it. */
void selftest_take(selftest *t, const uint8_t *frame, size_t n,
                   uint32_t now_ms);

/* Call it often. */
void selftest_run(selftest *t, uint32_t now_ms);

#endif
