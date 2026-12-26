#include "ui.h"

#include <string.h>

void ui_init(ui *u)
{
    memset(u, 0, sizeof *u);
    screen_init(&u->screen);
    leds_init(&u->leds);
}

static void leds_off(ui *u)
{
    ps_msg_leds m = {.count = 1};
    for (int i = 0; i < LEDS_COUNT; i++) {
        m.first = (uint8_t)i;
        leds_set(&u->leds, &m);
    }
}

static void say(ui *u, uint8_t slot, const char *text)
{
    ps_link_msg msg = {.type = PS_LINK_TEXT};
    ps_msg_text t = {.slot = slot, .len = (uint8_t)strlen(text)};
    memcpy(t.text, text, t.len);
    msg.len = (uint8_t)ps_link_pack_text(msg.payload, &t);
    screen_apply(&u->screen, &msg);
}

/* The page shown while the main board is silent, made as it would make it. */
static void waiting_page(ui *u)
{
    const ps_msg_page page = {PS_LINK_PAGE_MESSAGE};
    const ps_msg_param kind = {8, PS_LINK_MESSAGE_WARNING};
    ps_link_msg msg = {.type = PS_LINK_PAGE};
    msg.len = (uint8_t)ps_link_pack_page(msg.payload, &page);
    screen_apply(&u->screen, &msg);
    msg.type = PS_LINK_PARAM;
    msg.len = (uint8_t)ps_link_pack_param(msg.payload, &kind);
    screen_apply(&u->screen, &msg);
    say(u, 1, "NO CONNECTION");
    say(u, 8, "Waiting for main board");
}

static void take_link(ui *u, bool up)
{
    if (u->linked && !up) { /* before the first time "STARTING" stays */
        u->stale = true;
        u->filling = false;
        waiting_page(u);
        leds_off(u);
    }
    u->linked = up;
    screen_set_link(&u->screen, up);
}

static void take_message(ui *u, const ps_link_msg *msg, uint32_t now_ms)
{
    ps_msg_leds l;
    if (ps_link_unpack_leds(msg, &l) == PS_LINK_OK) {
        leds_set(&u->leds, &l);
        return;
    }
    if (msg->type == PS_LINK_PAGE) {
        u->stale = false;
        u->filling = true;
        u->page_ms = now_ms;
    } else if (u->stale) { /* slots of a page that is no longer known */
        return;
    }
    u->slot_ms = now_ms;
    screen_apply(&u->screen, msg);
}

void ui_take(ui *u, const ui_item *item, uint32_t now_ms)
{
    switch (item->kind) {
    case UI_MESSAGE:
        take_message(u, &item->msg, now_ms);
        break;
    case UI_LINK:
        take_link(u, item->value);
        break;
    case UI_POWER:
        u->power_known = true;
        leds_set_power(&u->leds, item->value);
        screen_set_power(&u->screen, item->value);
        break;
    case UI_HIT:
        leds_hit(&u->leds, item->value, now_ms);
        break;
    default:
        break;
    }
}

bool ui_leds(ui *u, uint32_t now_ms, uint32_t out[LEDS_COUNT])
{
    if (u->led_once && now_ms - u->led_ms < UI_LED_MS) {
        return false;
    }
    u->led_once = true;
    u->led_ms = now_ms;
    if (u->power_known) {
        leds_render(&u->leds, now_ms, out); /* the limit is its last step */
    } else {
        memset(out, 0, LEDS_COUNT * sizeof out[0]);
    }
    return true;
}

bool ui_draw(ui *u, uint32_t now_ms, uint16_t fb[GFX_W * GFX_H],
             screen_rect *changed)
{
    if (u->filling) {
        if (now_ms - u->slot_ms < UI_PAGE_QUIET_MS &&
            now_ms - u->page_ms < UI_PAGE_MOST_MS) {
            return false;
        }
        u->filling = false;
    }
    if (u->rects == 1) {
        u->rects = 2; /* the first one, the whole screen, has been sent */
    }
    if (!screen_draw(&u->screen, fb, changed)) {
        return false;
    }
    if (u->rects == 0) {
        u->rects = 1;
    }
    return true;
}

uint8_t ui_backlight(const ui *u)
{
    if (!u->power_known || u->rects < 2) {
        return 0;
    }
    return u->leds.power == PS_LINK_POWER_DEFAULT ? 50 : 100;
}
