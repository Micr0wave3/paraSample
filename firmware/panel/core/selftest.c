#include "selftest.h"

#include <string.h>

#define SHOW_MS 50

void selftest_init(selftest *t, app *panel)
{
    memset(t, 0, sizeof *t);
    t->panel = panel;
    t->lit = -1;
    t->kind = PS_LINK_MESSAGE_ERROR;
}

static void send(selftest *t, uint8_t type, const uint8_t *payload, size_t len,
                 uint32_t now_ms)
{
    uint8_t frame[PS_LINK_FRAME_MAX];
    size_t n = ps_link_encode(frame, sizeof frame, type, t->seq++, payload,
                              len);
    for (size_t i = 0; i < n; i++) {
        app_receive(t->panel, frame[i], now_ms);
    }
}

static void hello_out(selftest *t, uint8_t kind, uint32_t now_ms)
{
    const ps_msg_hello h = {PS_LINK_VERSION, PS_LINK_MAIN, 0, 0, kind};
    uint8_t p[PS_LINK_PAYLOAD_MAX];
    send(t, PS_LINK_HELLO, p, ps_link_pack_hello(p, &h), now_ms);
}

/* Writes `word` and a number into a line. */
static void write_line(selftest *t, int line, const char *word, unsigned n)
{
    char digits[6];
    int count = 0;
    size_t at = strlen(word);
    memcpy(t->line[line], word, at);
    do {
        digits[count++] = (char)('0' + n % 10);
        n /= 10;
    } while (n > 0);
    while (count > 0) {
        t->line[line][at++] = digits[--count];
    }
    t->line[line][at] = 0;
    t->dirty = true;
}

static void add(char *line, const char *word)
{
    strcat(line, word); /* all of them are far shorter than a line */
}

static void light(selftest *t, unsigned led, bool on)
{
    if (on) {
        t->lit = (int)led;
    } else if (t->lit == (int)led) {
        t->lit = -1;
    }
    t->dirty = true;
}

static void take_encoder(selftest *t, const ps_msg_encoder *e)
{
    int16_t turned = (int16_t)e->position;
    int led = turned % LEDS_COUNT;
    t->chosen = (uint8_t)(led < 0 ? led + LEDS_COUNT : led);
    write_line(t, 1, turned < 0 ? "ENCODER -" : "ENCODER ",
               (unsigned)(turned < 0 ? -turned : turned));
    if (e->pushed && !t->pushed) {
        t->kind = (uint8_t)((t->kind + 1) % 3);
    }
    t->pushed = e->pushed;
}

void selftest_take(selftest *t, const uint8_t *frame, size_t n,
                   uint32_t now_ms)
{
    static const char *const sources[] = {"USB 500 mA", "USB 1.5 A",
                                          "USB 3 A"};
    ps_link_msg msg;
    ps_msg_hello h;
    ps_msg_pad_hit hit;
    ps_msg_pad_release release;
    ps_msg_button b;
    ps_msg_knob k;
    ps_msg_encoder e;
    ps_msg_power w;
    for (size_t i = 0; i < n; i++) {
        if (!ps_link_feed(&t->rx, frame[i], &msg)) {
            continue;
        }
        if (ps_link_unpack_hello(&msg, &h) == PS_LINK_OK) {
            if (ps_link_greet_receive(&t->greet, &h) !=
                PS_LINK_GREET_NOTHING) {
                hello_out(t, PS_LINK_HELLO_ANSWER, now_ms);
                t->dirty = true;
                t->paged = false;
            }
        } else if (ps_link_unpack_pad_hit(&msg, &hit) == PS_LINK_OK) {
            write_line(t, 0, "PAD ", hit.pad + 1u);
            add(t->line[0], " VELOCITY ");
            size_t at = strlen(t->line[0]);
            char head[PS_LINK_TEXT_MAX + 1];
            memcpy(head, t->line[0], at + 1);
            write_line(t, 0, head, hit.velocity);
            light(t, hit.pad, true);
        } else if (ps_link_unpack_pad_release(&msg, &release) == PS_LINK_OK) {
            light(t, release.pad, false);
        } else if (ps_link_unpack_button(&msg, &b) == PS_LINK_OK) {
            if (b.down) {
                write_line(t, 0, "BUTTON SW", b.button + 1u);
            }
            light(t, PADS_COUNT + b.button, b.down);
        } else if (ps_link_unpack_knob(&msg, &k) == PS_LINK_OK) {
            char head[] = "KNOB 1 AT ";
            head[5] = (char)('1' + k.knob);
            write_line(t, 2, head, k.value);
        } else if (ps_link_unpack_encoder(&msg, &e) == PS_LINK_OK) {
            take_encoder(t, &e);
        } else if (ps_link_unpack_power(&msg, &w) == PS_LINK_OK) {
            strcpy(t->line[3], sources[w.level]);
            t->dirty = true;
        }
    }
}

static void text(selftest *t, uint8_t slot, const char *s, uint32_t now_ms)
{
    ps_msg_text m = {.slot = slot, .len = (uint8_t)strlen(s)};
    uint8_t p[PS_LINK_PAYLOAD_MAX];
    memcpy(m.text, s, m.len);
    send(t, PS_LINK_TEXT, p, ps_link_pack_text(p, &m), now_ms);
}

/* Pads red, buttons green, the chosen LED blue, the one held white. */
static uint16_t colour(const selftest *t, int led)
{
    return led == t->lit      ? ps_link_rgb565(255, 255, 255)
           : led == t->chosen ? ps_link_rgb565(0, 0, 255)
           : led < PADS_COUNT ? ps_link_rgb565(255, 0, 0)
                              : ps_link_rgb565(0, 255, 0);
}

static void show(selftest *t, uint32_t now_ms)
{
    static const char *const titles[] = {"WHITE", "AMBER", "RED"};
    uint8_t p[PS_LINK_PAYLOAD_MAX];
    if (!t->paged) {
        const ps_msg_page page = {PS_LINK_PAGE_MESSAGE};
        send(t, PS_LINK_PAGE, p, ps_link_pack_page(p, &page), now_ms);
        t->paged = true;
    }
    const ps_msg_param kind = {8, t->kind};
    send(t, PS_LINK_PARAM, p, ps_link_pack_param(p, &kind), now_ms);
    text(t, 1, titles[t->kind], now_ms);
    for (uint8_t i = 0; i < 4; i++) {
        text(t, (uint8_t)(8 + i), t->line[i], now_ms);
    }
    for (int first = 0; first < LEDS_COUNT; first += PS_LINK_LEDS_PER_MSG) {
        ps_msg_leds l = {.first = (uint8_t)first};
        while (l.count < PS_LINK_LEDS_PER_MSG &&
               first + l.count < LEDS_COUNT) {
            l.led[l.count].colour = colour(t, first + l.count);
            l.count++;
        }
        send(t, PS_LINK_LEDS_BLOCK, p, ps_link_pack_leds(p, &l), now_ms);
    }
}

void selftest_run(selftest *t, uint32_t now_ms)
{
    if (now_ms - t->hello_ms >= HELLO_EVERY_MS) {
        t->hello_ms = now_ms;
        hello_out(t, (uint8_t)ps_link_greet_next(&t->greet), now_ms);
    }
    if (t->dirty && now_ms - t->shown_ms >= SHOW_MS) {
        t->dirty = false;
        t->shown_ms = now_ms;
        show(t, now_ms);
    }
}
