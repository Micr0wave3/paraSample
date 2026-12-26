#ifndef PS_APP_H
#define PS_APP_H

/* What core 0 does: pads, controls, USB source and the board link.
 *
 * Portable: readings and received bytes go in, frames and items for core 1
 * come out; hw/main.c and tests/test_app.c are its two callers. No heap, no
 * SDK, no hardware, and nothing in it waits. now_ms never goes backwards. NOT PROVEN ON HARDWARE.
 *
 * Priorities on the link, as messages.md asks: hits, then releases and
 * pressure, then all others. A message gets its sequence number when it is
 * handed to the UART. */

#include <stdbool.h>
#include <stdint.h>

#include "controls.h"
#include "hello.h"
#include "outbox.h"
#include "pads.h"
#include "power.h"
#include "ps_link.h"
#include "spsc.h"
#include "ui.h"

#define APP_LINK_MS 500      /* silence for this long: the link is lost */
#define APP_RESEND_MS 100    /* at least this long between two RESENDs */
#define APP_PAGE_MS 300      /* PAGE must follow RESEND within this time */
#define APP_POWER_MS 150     /* of readings, before the source counts */
#define APP_POWER_SCANS 8    /* CC is judged every 4 ms */
#define APP_CORE1_MS 500     /* without a beat: core 1 hangs */
#define APP_HEALTHY_MS 5000  /* linked for this long: a new image is good */
#define APP_CONFIRM_MS 15000 /* and for this long: said so whatever goes on */
#define APP_SAVE_MS 15000    /* a calibration waits at most so long for flash */

/* All that one scan reads. */
typedef struct {
    uint16_t pad[PADS_COUNT]; /* 12-bit */
    controls_input controls;
    uint16_t cc_mv[2];
} app_reading;

typedef struct {
    pads pads;
    controls controls;
    power power;
    hello hello;
    ps_link_rx rx;
    uint8_t seq;
    spsc *to_ui;

    outbox hits, touches, rest; /* the three priorities */
    uint8_t hit[PADS_COUNT];    /* number of the last hit */
    bool played[PADS_COUNT];    /* there was one */
    bool held[PADS_COUNT];

    uint32_t start_ms, now_ms;
    uint8_t scans;
    bool power_known;
    bool linked, was_linked;
    uint32_t heard_ms, linked_ms;
    uint32_t missing;           /* frames, as far as already asked for */
    bool controls_due;
    bool resend_due, page_due;
    bool paged;                 /* a PAGE has come since the link was lost */
    bool asked;                 /* RESEND has been sent, at asked_ms */
    uint32_t asked_ms;
    bool ui_told_link, ui_told_power;
    uint8_t ui_link, ui_power;

    bool save_due;
    uint32_t save_ms;           /* since when */
    pad_cal stored[PADS_COUNT]; /* what flash holds */
    uint32_t not_stored;        /* bit n: to be told that pad n's is not */
    bool boot_wanted;
    uint32_t beat, beat_ms;
} app;

/* cal: as stored, or the defaults. to_ui: a queue of ui_item. */
void app_init(app *a, const pad_cal cal[PADS_COUNT], spsc *to_ui,
              uint8_t fw_major, uint8_t fw_minor, uint32_t now_ms);

/* Every 500 us with fresh readings; hits first, so that they can be sent
 * before the controls are looked at: send after app_pads, then app_controls. */
void app_pads(app *a, const app_reading *r, uint32_t now_ms);
void app_controls(app *a, const app_reading *r, uint32_t now_ms);

/* One received byte. */
void app_receive(app *a, uint8_t byte, uint32_t now_ms);

/* The next frame. Call it when the one before has left the UART's FIFO.
 * out holds PS_LINK_FRAME_MAX + 1 bytes. 0: nothing to send. */
size_t app_send(app *a, uint32_t now_ms, uint8_t *out);

/* Whether to feed the watchdog: core 0 by calling this, core 1 by counting
 * `beat` up. */
bool app_alive(app *a, uint32_t beat, uint32_t now_ms);

/* Writing to flash stops core 0 for up to 0.4 s, in which pads are not read.
 * At the end of a pass ask app_flash_due. If it wants anything: app_flash_begin,
 * send until app_send gives nothing, write, app_saved if it was `save`, and
 * app_flash_end. The pads then start afresh: what is held gives no new hit and
 * was released before.
 *
 * save: a calibration or reset has ended and differs from what flash holds. It
 * waits until the answers are sent and no pad is being calibrated, but not
 * longer than APP_SAVE_MS. What a calibration changes becomes due when it ends.
 *
 * confirm: a new image is good when the link has been up for APP_HEALTHY_MS. It
 * waits while a pad is held (or stuck) or calibrated or answers are to be sent,
 * but only until the link has been up for APP_CONFIRM_MS. Otherwise three
 * restarts would bring the old image back although the new one works. This
 * write takes at most 3 ms.
 *
 * A calibration that runs, and answers not yet sent, outlive both. */
typedef struct {
    bool save;    /* store a->pads.cal */
    bool confirm; /* the image works: linked, source known, long enough */
} app_flash;

/* Releases every pad that is held: the panel stops reading them for a while, or
 * for good. Send until app_send gives nothing afterwards. */
void app_release_pads(app *a);

app_flash app_flash_due(const app *a, bool confirmed, uint32_t now_ms);
void app_flash_begin(app *a);
void app_flash_end(app *a, uint32_t now_ms);

/* If it did not work, the main board is told for each pad whose calibration
 * flash does not hold. It is not tried again until the next calibration. */
void app_saved(app *a, bool worked);

/* Leave for the bootloader now. ENTER_BOOTLOADER has arrived, which ends a
 * calibration, and what was answered as done is stored or answered as not
 * stored. That takes a few passes and one write; CALIBRATE is ignored then. */
bool app_boot_wanted(const app *a);

#endif
