#include "app.h"

#include <string.h>

void app_init(app *a, const pad_cal cal[PADS_COUNT], spsc *to_ui,
              uint8_t fw_major, uint8_t fw_minor, uint32_t now_ms)
{
    memset(a, 0, sizeof *a);
    pads_init(&a->pads, cal);
    memcpy(a->stored, cal, sizeof a->stored);
    controls_init(&a->controls);
    hello_init(&a->hello, PS_LINK_PANEL, fw_major, fw_minor);
    ps_link_rx_init(&a->rx);
    a->to_ui = to_ui;
    a->start_ms = a->now_ms = a->heard_ms = a->beat_ms = now_ms;
    a->controls_due = true;
}

/* ---- to core 1 --------------------------------------------------------- */

static bool tell(app *a, uint8_t kind, uint8_t value, const ps_link_msg *msg)
{
    ui_item item = {.kind = kind, .value = value};
    if (msg != NULL) {
        item.msg = *msg;
    }
    return spsc_put(a->to_ui, &item);
}

/* Link and source must arrive: they are offered until the queue takes them. */
static void tell_state(app *a)
{
    if (!a->ui_told_link || a->ui_link != a->linked) {
        a->ui_link = a->linked;
        a->ui_told_link = tell(a, UI_LINK, a->linked, NULL);
    }
    if (a->power_known &&
        (!a->ui_told_power || a->ui_power != a->power.level)) {
        a->ui_power = a->power.level;
        a->ui_told_power = tell(a, UI_POWER, a->power.level, NULL);
    }
}

/* ---- pads -------------------------------------------------------------- */

static void send_release(app *a, unsigned pad)
{
    outbox_msg m = {PS_LINK_PAD_RELEASE, 2, {(uint8_t)pad, a->hit[pad]}};
    outbox_remove(&a->touches, PS_LINK_PAD_PRESSURE, (uint8_t)pad);
    outbox_remove(&a->touches, PS_LINK_PAD_RELEASE, (uint8_t)pad);
    outbox_put(&a->touches, &m); /* at most two for each pad: always fits */
}

static void pad_event_out(app *a, const pad_event *e)
{
    bool ready = ps_link_greet_ready(&a->hello.greet);
    if (e->type == PAD_EVENT_HIT) {
        uint8_t number = ++a->hit[e->pad];
        a->held[e->pad] = a->played[e->pad] = true;
        tell(a, UI_HIT, e->pad, NULL);
        /* A hit that cannot go out now is lost: late is worse. */
        if (ready) {
            outbox_msg m = {PS_LINK_PAD_HIT, 3, {e->pad, e->value, number}};
            outbox_remove(&a->touches, PS_LINK_PAD_PRESSURE, e->pad);
            outbox_put(&a->hits, &m);
        }
    } else if (e->type == PAD_EVENT_RELEASE) {
        a->held[e->pad] = false;
        if (ready) {
            send_release(a, e->pad);
        }
    } else if (ready) {
        outbox_msg m = {PS_LINK_PAD_PRESSURE, 2, {e->pad, e->value}};
        outbox_msg *waiting =
            outbox_find(&a->touches, PS_LINK_PAD_PRESSURE, e->pad);
        if (waiting != NULL) {
            *waiting = m;
        } else {
            outbox_put(&a->touches, &m);
        }
    }
}

/* The pads whose readings differ from those in flash. */
static uint32_t unsaved(const app *a)
{
    const pad_cal *now = a->pads.cal;
    uint32_t changed = 0;
    for (int i = 0; i < PADS_COUNT; i++) {
        if (now[i].rest != a->stored[i].rest ||
            now[i].noise != a->stored[i].noise ||
            now[i].full != a->stored[i].full) {
            changed |= 1u << i;
        }
    }
    return changed;
}

static void end_calibration(app *a)
{
    pad_cal cal[PADS_COUNT];
    if (pads_calibrate_finish(&a->pads, cal) && !a->save_due &&
        unsaved(a) != 0) {
        a->save_due = true;
        a->save_ms = a->now_ms;
    }
}

void app_pads(app *a, const app_reading *r, uint32_t now_ms)
{
    pad_event e[PADS_COUNT];
    a->now_ms = now_ms;
    bool calibrating = pads_calibrating(&a->pads);
    if (calibrating) {
        pads_calibrate(&a->pads, r->pad);
    }
    int n = pads_scan(&a->pads, r->pad, e);
    for (int i = 0; i < n; i++) {
        pad_event_out(a, &e[i]);
    }
    if (calibrating && !pads_calibrating(&a->pads)) {
        end_calibration(a);
    }
}

/* ---- controls and state ------------------------------------------------ */

/* Puts a control's state in the list, in place of an older value of the same
 * one. False if the list is full. */
static bool post(app *a, uint8_t type, const uint8_t *data, size_t len,
                 bool replace)
{
    outbox_msg m = {.type = type, .len = (uint8_t)len};
    memcpy(m.data, data, len);
    outbox_msg *waiting =
        replace ? outbox_find(&a->rest, type, data[0]) : NULL;
    if (waiting != NULL) {
        *waiting = m;
        return true;
    }
    return outbox_put(&a->rest, &m);
}

static bool post_control(app *a, const control_event *e)
{
    uint8_t p[PS_LINK_PAYLOAD_MAX];
    switch (e->type) {
    case PS_LINK_BUTTON:
        /* never replaced: a short press is two messages */
        return post(a, e->type, p, ps_link_pack_button(p, &e->m.button),
                    false);
    case PS_LINK_KNOB:
        return post(a, e->type, p, ps_link_pack_knob(p, &e->m.knob), true);
    default:
        return post(a, e->type, p, ps_link_pack_encoder(p, &e->m.encoder),
                    false);
    }
}

static void post_power(app *a)
{
    const ps_msg_power m = {a->power.level};
    uint8_t p[PS_LINK_PAYLOAD_MAX];
    if (!post(a, PS_LINK_POWER, p, ps_link_pack_power(p, &m), false)) {
        a->controls_due = true;
    }
}

/* The state of every control, the source, and a release for every pad that is
 * not held. It takes the place of the control messages that wait, and with the
 * STATUS_ROOM others there is room for it. */
#define STATUS_ROOM 8
_Static_assert(PS_LINK_BUTTONS + CONTROLS_KNOBS + 2 + STATUS_ROOM <=
                   OUTBOX_MAX, "all controls fit the list");

static void post_all(app *a)
{
    const controls *c = &a->controls;
    outbox_remove_type(&a->rest, PS_LINK_BUTTON);
    outbox_remove_type(&a->rest, PS_LINK_KNOB);
    outbox_remove_type(&a->rest, PS_LINK_ENCODER);
    outbox_remove_type(&a->rest, PS_LINK_POWER);
    for (int i = 0; i < PS_LINK_BUTTONS; i++) {
        control_event e = {.type = PS_LINK_BUTTON};
        e.m.button = (ps_msg_button){(uint8_t)i, c->down >> i & 1};
        post_control(a, &e);
    }
    for (int i = 0; i < CONTROLS_KNOBS; i++) {
        control_event e = {.type = PS_LINK_KNOB};
        e.m.knob = (ps_msg_knob){(uint8_t)i, c->knob_value[i]};
        post_control(a, &e);
    }
    control_event e = {.type = PS_LINK_ENCODER};
    e.m.encoder = (ps_msg_encoder){c->position, c->pushed};
    post_control(a, &e);
    post_power(a);
    for (unsigned pad = 0; pad < PADS_COUNT; pad++) {
        if (a->played[pad] && !a->held[pad]) {
            send_release(a, pad);
        }
    }
}

static void scan_power(app *a, const app_reading *r)
{
    if (a->scans++ % APP_POWER_SCANS != 0) {
        return;
    }
    uint8_t before = a->power.level;
    uint8_t level = power_update(&a->power, r->cc_mv[0], r->cc_mv[1],
                                 a->now_ms);
    if (a->power_known && level != before) {
        post_power(a);
    }
    a->power_known |= a->now_ms - a->start_ms >= APP_POWER_MS;
}

static void check_link(app *a)
{
    bool linked = ps_link_greet_ready(&a->hello.greet) &&
                  a->now_ms - a->heard_ms < APP_LINK_MS;
    if (linked && !a->linked) {
        a->linked_ms = a->now_ms;
        a->controls_due = true;
        /* A main board that has just started sends its state by itself; one
         * that was only cut off has to be asked. */
        a->resend_due = a->was_linked;
        a->page_due = !a->paged; /* it can come before the link counts as up */
        a->asked_ms = a->now_ms;
        a->was_linked = true;
    }
    if (a->linked && !linked) {
        a->paged = false;
    }
    a->linked = linked;
    if (a->rx.missing != a->missing) {
        a->missing = a->rx.missing;
        a->resend_due = true;
    }
    if (a->page_due && a->now_ms - a->asked_ms >= APP_PAGE_MS) {
        a->resend_due = true;
    }
}

/* One answer about calibration, if there is one and room for it. */
static void post_calibration(app *a)
{
    ps_msg_calibrate_status s = {0, PS_LINK_CALIBRATE_NOT_STORED};
    uint8_t p[PS_LINK_PAYLOAD_MAX];
    int waiting = 0;
    for (int i = 0; i < a->rest.count; i++) {
        waiting += a->rest.msg[i].type == PS_LINK_CALIBRATE_STATUS;
    }
    if (waiting == STATUS_ROOM || a->rest.count == OUTBOX_MAX) {
        return;
    }
    if (!pads_calibrate_status(&a->pads, &s)) {
        if (a->not_stored == 0) {
            return;
        }
        while (!(a->not_stored >> s.pad & 1)) {
            s.pad++;
        }
        a->not_stored &= ~(1u << s.pad);
    }
    post(a, PS_LINK_CALIBRATE_STATUS, p, ps_link_pack_calibrate_status(p, &s),
         false);
}

void app_controls(app *a, const app_reading *r, uint32_t now_ms)
{
    control_event e[CONTROLS_EVENTS_MAX];
    a->now_ms = now_ms;
    bool ready = ps_link_greet_ready(&a->hello.greet);
    int n = controls_scan(&a->controls, &r->controls, e);
    for (int i = 0; i < n; i++) {
        if (e[i].type == PS_LINK_BUTTON && e[i].m.button.down) {
            tell(a, UI_HIT, (uint8_t)(PADS_COUNT + e[i].m.button.button),
                 NULL);
        }
        if (ready && !post_control(a, &e[i])) {
            a->controls_due = true;
        }
    }
    scan_power(a, r);
    check_link(a);
    tell_state(a);

    post_calibration(a);
    if (a->controls_due && ready && a->power_known &&
        a->controls.age >= CONTROLS_KNOB_SETTLE) {
        a->controls_due = false;
        post_all(a);
    }
}

/* ---- received ---------------------------------------------------------- */

static void take_calibrate(app *a, const ps_msg_calibrate *m)
{
    if (a->boot_wanted) {
        return;
    }
    if (m->action == PS_LINK_CALIBRATE_START) {
        pads_calibrate_start(&a->pads, m->pad);
    } else {
        pads_calibrate_reset(&a->pads, m->pad);
        if (!pads_calibrating(&a->pads)) {
            end_calibration(a);
        }
    }
}

void app_receive(app *a, uint8_t byte, uint32_t now_ms)
{
    ps_link_msg msg;
    if (!ps_link_feed(&a->rx, byte, &msg)) {
        return;
    }
    ps_msg_hello h;
    ps_msg_resend again;
    ps_msg_pad_settings settings;
    ps_msg_calibrate cal;
    a->now_ms = a->heard_ms = now_ms;
    switch (msg.type) {
    case PS_LINK_HELLO:
        if (ps_link_unpack_hello(&msg, &h) == PS_LINK_OK &&
            h.role == PS_LINK_MAIN && hello_receive(&a->hello, &h)) {
            a->controls_due = true; /* it has just started */
        }
        break;
    case PS_LINK_RESEND:
        if (ps_link_unpack_resend(&msg, &again) == PS_LINK_OK &&
            again.what & PS_LINK_RESEND_CONTROLS) {
            a->controls_due = true;
        }
        break;
    case PS_LINK_PAD_SETTINGS:
        if (ps_link_unpack_pad_settings(&msg, &settings) == PS_LINK_OK) {
            pads_settings(&a->pads, &settings);
        }
        break;
    case PS_LINK_CALIBRATE:
        if (ps_link_unpack_calibrate(&msg, &cal) == PS_LINK_OK) {
            take_calibrate(a, &cal);
        }
        break;
    case PS_LINK_ENTER_BOOTLOADER:
        if (ps_link_unpack_enter_bootloader(&msg) == PS_LINK_OK) {
            a->boot_wanted = true;
            end_calibration(a); /* pads that are not done fail */
        }
        break;
    case PS_LINK_LEDS_BLOCK:
    case PS_LINK_PAGE:
    case PS_LINK_PARAM:
    case PS_LINK_TEXT:
    case PS_LINK_WAVE:
    case PS_LINK_MARKS:
        if (ps_link_check(&msg) != PS_LINK_OK) {
            break;
        }
        if (!tell(a, UI_MESSAGE, 0, &msg)) {
            a->resend_due = true; /* core 1 is behind: all of it again */
        } else if (msg.type == PS_LINK_PAGE) {
            a->page_due = false;
            a->paged = true;
        }
        break;
    default:
        break;
    }
}

/* ---- sent -------------------------------------------------------------- */

static size_t encode(app *a, const outbox_msg *m, uint8_t *out)
{
    return ps_link_encode(out, PS_LINK_FRAME_MAX, m->type, a->seq++, m->data,
                          m->len);
}

static size_t send_resend(app *a, uint8_t *out)
{
    if (!a->resend_due || !a->linked ||
        (a->asked && a->now_ms - a->asked_ms < APP_RESEND_MS)) {
        return 0;
    }
    a->resend_due = false;
    a->asked = true;
    a->page_due = true;
    a->asked_ms = a->now_ms;
    outbox_msg m = {PS_LINK_RESEND, 1,
                    {PS_LINK_RESEND_LEDS | PS_LINK_RESEND_SCREEN |
                     PS_LINK_RESEND_PAD_SETTINGS}};
    return encode(a, &m, out);
}

size_t app_send(app *a, uint32_t now_ms, uint8_t *out)
{
    outbox_msg m;
    a->now_ms = now_ms;
    if (outbox_take(&a->hits, &m) || outbox_take(&a->touches, &m)) {
        return encode(a, &m, out);
    }
    size_t n = hello_send(&a->hello, now_ms, &a->seq, out);
    if (n == 0) {
        n = send_resend(a, out);
    }
    if (n == 0 && outbox_take(&a->rest, &m)) {
        n = encode(a, &m, out);
    }
    return n;
}

/* ---- watchdog, flash, bootloader --------------------------------------- */

bool app_alive(app *a, uint32_t beat, uint32_t now_ms)
{
    if (beat != a->beat) {
        a->beat = beat;
        a->beat_ms = now_ms;
    }
    return now_ms - a->beat_ms < APP_CORE1_MS;
}

static bool answers_wait(const app *a)
{
    return pads_calibrate_waiting(&a->pads) || a->not_stored != 0;
}

app_flash app_flash_due(const app *a, bool confirmed, uint32_t now_ms)
{
    app_flash due;
    bool busy = pads_calibrating(&a->pads) || answers_wait(a);
    due.save = a->save_due && (!busy || now_ms - a->save_ms >= APP_SAVE_MS);
    for (int i = 0; i < PADS_COUNT; i++) {
        busy |= a->held[i];
    }
    due.confirm = !confirmed && a->linked && a->power_known &&
                  now_ms - a->linked_ms >=
                      (busy ? APP_CONFIRM_MS : APP_HEALTHY_MS);
    return due;
}

void app_release_pads(app *a)
{
    for (unsigned pad = 0; pad < PADS_COUNT; pad++) {
        if (a->held[pad]) {
            a->held[pad] = false;
            if (ps_link_greet_ready(&a->hello.greet)) {
                send_release(a, pad);
            }
        }
    }
}

void app_flash_begin(app *a)
{
    app_release_pads(a);
    a->hello.soon = true; /* the main board waits 500 ms for the next one */
}

void app_flash_end(app *a, uint32_t now_ms)
{
    pads_restart(&a->pads);
    ps_link_rx_init(&a->rx); /* what came meanwhile is lost: */
    a->missing = 0;
    a->resend_due = true;    /* ask for it */
    a->hello.soon = true;
    a->now_ms = a->heard_ms = now_ms;
}

void app_saved(app *a, bool worked)
{
    a->save_due = false;
    if (worked) {
        memcpy(a->stored, a->pads.cal, sizeof a->stored);
    } else {
        a->not_stored = unsaved(a);
    }
}

bool app_boot_wanted(const app *a)
{
    return a->boot_wanted && !a->save_due && !answers_wait(a);
}
