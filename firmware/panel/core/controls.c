#include "controls.h"

#include <string.h>

#define KNOB_Q 16 /* knob_smooth is in 1/16 count, */
#define KNOB_SMOOTH 32 /* over about this many calls: 16 ms */
#define KNOB_SPAN (CONTROLS_KNOB_HIGH - CONTROLS_KNOB_LOW)

void controls_init(controls *c)
{
    memset(c, 0, sizeof *c);
}

/* A contact that is pressed at once and released after CONTROLS_RELEASE_CALLS
 * open. Returns true if it changed. */
static bool debounce(const controls *c, bool closed, bool down,
                     uint32_t *last_closed)
{
    if (closed) {
        *last_closed = c->calls;
        return !down;
    }
    return down && c->calls - *last_closed >= CONTROLS_RELEASE_CALLS;
}

static int scan_buttons(controls *c, const controls_input *in,
                        control_event *out)
{
    int n = 0;
    if (in->row >= CONTROLS_ROWS) {
        return 0;
    }
    for (unsigned column = 0; column < CONTROLS_COLUMNS; column++) {
        unsigned button = in->row * CONTROLS_COLUMNS + column;
        uint32_t bit = (uint32_t)1 << button;
        bool closed = !(in->columns >> column & 1u);
        if (debounce(c, closed, c->down & bit, &c->last_closed[button])) {
            c->down ^= bit;
            out[n].type = PS_LINK_BUTTON;
            out[n].m.button = (ps_msg_button){(uint8_t)button, c->down & bit};
            n++;
        }
    }
    return n;
}

/* The value nearest to a smoothed reading. */
static int knob_step(int32_t smooth)
{
    int32_t at = smooth - CONTROLS_KNOB_LOW * KNOB_Q;
    int32_t value = (at * 127 + KNOB_SPAN * KNOB_Q / 2) / (KNOB_SPAN * KNOB_Q);
    return value < 0 ? 0 : value > 127 ? 127 : (int)value;
}

/* Whether the reading has left the present value behind: further from its
 * middle than half a step and the hysteresis. Both sides are in 1/127 of 1/16
 * count, so that nothing is rounded. */
static bool knob_moved(int32_t smooth, int value)
{
    int32_t middle = CONTROLS_KNOB_LOW * KNOB_Q * 127 +
                     value * KNOB_SPAN * KNOB_Q;
    int32_t off = smooth * 127 - middle;
    int32_t limit = KNOB_SPAN * KNOB_Q / 2 +
                    CONTROLS_KNOB_HYSTERESIS * KNOB_Q * 127;
    return off > limit || off < -limit;
}

static int scan_knobs(controls *c, const controls_input *in,
                      control_event *out)
{
    int n = 0;
    for (int i = 0; i < CONTROLS_KNOBS; i++) {
        int32_t raw = (int32_t)in->knob[i] * KNOB_Q;
        /* During the settle time the mean of all readings, so that the value
         * the knob starts with does not hang on one noisy moment. */
        int32_t over = c->age < CONTROLS_KNOB_SETTLE ? c->age + 1
                                                     : KNOB_SMOOTH;
        c->knob_smooth[i] += (raw - c->knob_smooth[i]) / over;
        int32_t smooth = c->knob_smooth[i];
        if (c->age < CONTROLS_KNOB_SETTLE) {
            c->knob_value[i] = (uint8_t)knob_step(smooth);
        } else if (knob_moved(smooth, c->knob_value[i])) {
            int value = knob_step(smooth);
            if (value != c->knob_value[i]) {
                c->knob_value[i] = (uint8_t)value;
                out[n].type = PS_LINK_KNOB;
                out[n].m.knob = (ps_msg_knob){(uint8_t)i, (uint8_t)value};
                n++;
            }
        }
    }
    return n;
}

/* Accepts a new level of an encoder phase once it has been read
 * CONTROLS_ENC_STABLE times in a row. */
static bool phase_changed(uint8_t *phase, uint8_t *count, bool level)
{
    if (level == *phase) {
        *count = 0;
        return false;
    }
    if (++*count < CONTROLS_ENC_STABLE) {
        return false;
    }
    *phase = level;
    *count = 0;
    return true;
}

static int scan_encoder(controls *c, const controls_input *in,
                        control_event *out)
{
    bool turned = false;
    if (c->age == 0) {
        c->phase_a = in->enc_a;
        c->phase_b = in->enc_b;
    }
    bool a = phase_changed(&c->phase_a, &c->count_a, in->enc_a);
    bool b = phase_changed(&c->phase_b, &c->count_b, in->enc_b);
    if (a) {
        /* If B changed in the same reading, a state was missed and the levels
         * do not tell the way: it is taken to be the same as before. */
        if (!b) {
            c->direction = c->phase_a != c->phase_b ? 1 : -1;
        }
        c->position = (uint16_t)(c->position + c->direction);
        turned = c->direction != 0;
    }
    bool pushed = c->pushed;
    if (debounce(c, !in->enc_sw, pushed, &c->push_closed)) {
        c->pushed = !pushed;
    }
    if (!turned && c->pushed == pushed) {
        return 0;
    }
    out->type = PS_LINK_ENCODER;
    out->m.encoder = (ps_msg_encoder){c->position, c->pushed};
    return 1;
}

int controls_scan(controls *c, const controls_input *in,
                  control_event out[CONTROLS_EVENTS_MAX])
{
    int n = scan_buttons(c, in, out);
    n += scan_knobs(c, in, out + n);
    n += scan_encoder(c, in, out + n);
    c->calls++;
    if (c->age < CONTROLS_KNOB_SETTLE) {
        c->age++;
    }
    return n;
}
