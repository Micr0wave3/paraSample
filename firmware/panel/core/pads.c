#include "pads.h"

#include <math.h>
#include <string.h>

/* Units. A reading of the divider (pad to 3.3 V, 10k to ground) is
 * 4096 * c / (1 + c) counts, where c is the pad's conductance times 10k. c is
 * proportional to force, so everything after the first line of follow() works
 * on c, scaled to force: 0 at the resting level, 1 at full force.
 *
 * Near a reading of conductance c one count is (1 + c)^2 / 4096 of
 * conductance. Noise therefore weighs more the harder a pad is pressed. */

#define COUNTS 4096.0f
#define RAW_MAX 4095u
#define Q4 16.0f /* pad_cal readings are in 1/16 count */

static float clamp(float v, float lo, float hi)
{
    return v < lo ? lo : v > hi ? hi : v;
}

static float conductance(float counts)
{
    return counts / (COUNTS - counts);
}

static float counts(float c)
{
    return COUNTS * c / (1.0f + c);
}

/* ---- set-up ------------------------------------------------------------ */

static bool readings_valid(const pad_cal *c)
{
    return c->rest <= 16 * PADS_CAL_REST_MAX &&
           c->noise <= 16 * PADS_CAL_NOISE_MAX &&
           c->full >= 16 * PADS_CAL_FULL_MIN &&
           c->full <= 16 * PADS_CAL_FULL_MAX;
}

static bool settings_valid(const pad_cal *c)
{
    return c->sensitivity <= 127 && c->curve <= PS_LINK_CURVE_HARD &&
           c->fixed_velocity <= 127;
}

static void default_readings(pad_cal *c)
{
    c->rest = 16 * PADS_DEFAULT_REST;
    c->noise = 16 * PADS_DEFAULT_NOISE;
    c->full = 16 * PADS_DEFAULT_FULL;
}

static void default_settings(pad_cal *c)
{
    c->sensitivity = PADS_DEFAULT_SENSITIVITY;
    c->curve = PS_LINK_CURVE_LINEAR;
    c->fixed_velocity = 0;
    c->pressure = true;
}

void pads_cal_defaults(pad_cal cal[PADS_COUNT])
{
    for (int i = 0; i < PADS_COUNT; i++) {
        default_readings(&cal[i]);
        default_settings(&cal[i]);
    }
}

static void use_settings(pad_state *s, const pad_cal *c)
{
    s->sensitivity = exp2f(((float)c->sensitivity - 64.0f) / 32.0f);
    s->force_min = PADS_FORCE_MIN / s->sensitivity;
}

/* Starts following the pad afresh with the readings in *c. A hit still held is
 * released at the next scan. */
static void use_readings(pad_state *s, const pad_cal *c)
{
    float rest = (float)c->rest / Q4;
    s->rest = conductance(rest);
    s->rest_max = conductance(rest + PADS_REST_RANGE);
    s->per_gain = conductance((float)c->full / Q4) - s->rest;
    s->gain = 1.0f / s->per_gain;
    s->noise = fmaxf(PADS_NOISE_MARGIN * (float)c->noise / Q4,
                     PADS_THRESHOLD_MIN) / COUNTS;
    s->primed = false;
    s->before = 0;
    s->taken = 0;
    s->idle = 0;
    s->let_go = s->held;
}

void pads_init(pads *p, const pad_cal cal[PADS_COUNT])
{
    memset(p, 0, sizeof *p);
    for (int i = 0; i < PADS_COUNT; i++) {
        p->cal[i] = cal[i];
        if (!readings_valid(&cal[i])) {
            default_readings(&p->cal[i]);
        }
        if (!settings_valid(&cal[i])) {
            default_settings(&p->cal[i]);
        }
        use_settings(&p->pad[i], &p->cal[i]);
        use_readings(&p->pad[i], &p->cal[i]);
    }
}

void pads_restart(pads *p)
{
    memset(p->pad, 0, sizeof p->pad);
    for (int i = 0; i < PADS_COUNT; i++) {
        use_settings(&p->pad[i], &p->cal[i]);
        use_readings(&p->pad[i], &p->cal[i]);
    }
}

void pads_settings(pads *p, const ps_msg_pad_settings *m)
{
    if (m->pad >= PADS_COUNT) {
        return;
    }
    pad_cal c = p->cal[m->pad];
    c.sensitivity = m->sensitivity;
    c.curve = m->curve;
    c.fixed_velocity = m->fixed_velocity;
    c.pressure = m->pressure;
    if (settings_valid(&c)) {
        p->cal[m->pad] = c;
        use_settings(&p->pad[m->pad], &c);
    }
}

/* ---- playing ----------------------------------------------------------- */

/* The smallest rise that cannot be noise or too soft, starting at `force`. */
static float smallest_rise(const pad_state *s, float force)
{
    float scale = 1.0f + s->rest + force * s->per_gain;
    return fmaxf(s->noise * scale * scale * s->gain, s->force_min);
}

float pads_threshold(const pads *p, unsigned pad)
{
    if (pad >= PADS_COUNT) {
        return 0;
    }
    const pad_state *s = &p->pad[pad];
    float rise = smallest_rise(s, 0) * s->per_gain;
    return counts(s->rest + rise) - counts(s->rest);
}

/* Slow drift of the resting level is followed while the pad is idle: never
 * further up than rest_max, and not at all while the reading is so high that
 * something must be lying on the pad. */
static void adapt_rest(pad_state *s, float c)
{
    const float per_scan = 1.0f / (COUNTS * PADS_SCANS_PER_S);
    float off = c - s->rest;
    if (s->idle < PADS_REST_WAIT) {
        s->idle++;
    } else if (off < PADS_REST_RANGE / COUNTS) {
        s->rest += clamp(off * PADS_REST_RATE, -PADS_REST_DOWN * per_scan,
                         PADS_REST_UP * per_scan);
        s->rest = clamp(s->rest, 0, s->rest_max);
    }
}

/* Moves *level towards v: quickly down, slowly up. Applied to every pad in the
 * same way whatever it is doing, because of this property: if one pad's force
 * is at most a part k of another's (or of a sum of others), so is its rise
 * above its level. Crosstalk can then be recognised from the rises alone, also
 * while the other pad is held, let go or struck again. */
static float approach(float level, float v)
{
    return level +
           (v - level) * (v < level ? PADS_FOLLOW_DOWN : PADS_FOLLOW_UP);
}

/* First step for each pad: from reading to force, and how far it has just
 * risen. */
static void follow(pad_state *s, unsigned raw)
{
    float c = conductance((float)(raw < RAW_MAX ? raw : RAW_MAX));
    s->force = fminf((c - s->rest) * s->gain, PADS_FORCE_MAX);
    if (!s->primed) {
        s->primed = true;
        s->low = s->ref = s->force;
        s->rise = s->rises[0] = s->rises[1] = 0;
    }
    float rise = s->force - s->low;
    s->rise = fmaxf(fmaxf(s->rise * PADS_CROSS_FADE, rise),
                    fmaxf(s->rises[0], s->rises[1]));
    s->rises[1] = s->rises[0];
    s->rises[0] = rise;
    s->low = approach(s->low, s->force);
    if (!s->held && s->taken == 0) {
        adapt_rest(s, c);
    } else {
        s->idle = 0;
    }
}

/* The largest rise of a pad that its neighbours' hits alone can explain. */
static float crosstalk(const pads *p, unsigned pad)
{
    const pad_state *s = &p->pad[pad];
    if (pad >= PADS_GRID * PADS_GRID) {
        return 0;
    }
    int row = (int)pad / PADS_GRID, column = (int)pad % PADS_GRID;
    float sum = 0, most = 0;
    for (int r = row - 1; r <= row + 1; r++) {
        for (int c = column - 1; c <= column + 1; c++) {
            if (r < 0 || r >= PADS_GRID || c < 0 || c >= PADS_GRID ||
                (r == row && c == column)) {
                continue;
            }
            float rise = p->pad[r * PADS_GRID + c].rise;
            sum += rise * (r == row || c == column ? PADS_CROSS_SIDE
                                                   : PADS_CROSS_DIAGONAL);
            most = fmaxf(most, rise);
        }
    }
    sum = fminf(sum, PADS_CROSS_MOST * most);

    /* What the multiplexer kept of the channel read before, in counts. */
    const pad_state *before =
        &p->pad[(pad + PADS_GRID * PADS_GRID - 1) % (PADS_GRID * PADS_GRID)];
    float residue = PADS_MUX_RESIDUE * counts(before->rise * before->per_gain);
    float scale = 1.0f + s->rest + fmaxf(s->ref, 0) * s->per_gain;
    return sum + residue * scale * scale / COUNTS * s->gain;
}

static uint8_t velocity(const pad_state *s, const pad_cal *cal, float rise)
{
    if (cal->fixed_velocity) {
        return cal->fixed_velocity;
    }
    float v = clamp((rise * s->sensitivity - PADS_FORCE_MIN) /
                        (1.0f - PADS_FORCE_MIN), 0, 1);
    if (cal->curve == PS_LINK_CURVE_SOFT) {
        v = sqrtf(v);
    } else if (cal->curve == PS_LINK_CURVE_HARD) {
        v = v * v;
    }
    return (uint8_t)(1.5f + 126.0f * v);
}

/* The peak that a strike still on its way up will reach, from the last five
 * readings. */
static float coming_peak(const float *last, float highest)
{
    static const float fit[5] = PADS_PEAK_FIT;
    float peak = 0;
    for (int i = 0; i < 5; i++) {
        peak += fit[i] * last[i];
    }
    return clamp(peak, highest, PADS_PEAK_MOST * highest);
}

/* Keeps the record of the last hit: the highest rise, and when the rise last
 * grew by more than noise. */
static void record(pad_state *s, float rise, int scan)
{
    s->hit.peak = fmaxf(s->hit.peak, rise);
    if (rise > 1.05f * s->hit_mark) {
        s->hit_mark = rise;
        s->hit.rise_ms = (s->crossed + (float)scan) *
                         (1000.0f / PADS_SCANS_PER_S);
    }
}

bool pads_last_hit(const pads *p, unsigned pad, pad_hit_info *out)
{
    if (pad >= PADS_COUNT || p->pad[pad].hit.window == 0 ||
        p->pad[pad].hold_off > 0) {
        return false;
    }
    *out = p->pad[pad].hit;
    return true;
}

/* A reading has passed the threshold. */
static void open_window(pad_state *s, float ref, float rise, float need)
{
    /* When it did so, going by the reading before. If that one was close to
     * the threshold, noise may have hidden that it was above it already. */
    s->crossed = rise > s->before
                     ? clamp((rise - need) / (rise - s->before), 0, 1)
                     : 1;
    bool early = s->before > need * PADS_WINDOW_EARLY;
    s->crossed += early;
    s->shortest = (uint8_t)(PADS_WINDOW - early);
    s->longest = (uint8_t)clamp(PADS_LATEST - s->crossed, s->shortest,
                                PADS_WINDOW_MAX);
    /* After a long window the next one may not be a short one, or the two
     * reports would be less than the hold-off apart. */
    if (s->shortest < s->apart) {
        s->shortest = s->apart;
        s->longest = s->longest > s->apart ? s->longest : s->apart;
    }
    s->taken = 1;
    s->from = ref;
    s->need = need;
    s->seen[0] = s->before;
    s->seen[1] = rise;
    s->grown = s->rises[0];
}

/* Takes the next reading after the threshold. Returns the size of the hit when
 * the window closes; until then, and if it was no hit, 0. The window closes as
 * soon as the force has levelled off, but not before `shortest`. */
static float watch(pads *p, unsigned pad)
{
    pad_state *s = &p->pad[pad];
    float highest = 0;
    int above = 0;
    s->seen[++s->taken] = s->force - s->from;
    s->grown = fmaxf(s->grown, s->rises[0]);
    int scans = s->taken - 1;
    if (scans < s->shortest) {
        return 0;
    }
    for (int i = 1; i <= s->taken; i++) {
        highest = fmaxf(highest, s->seen[i]);
        above += s->seen[i] > s->need;
    }
    bool rising = s->seen[s->taken] - s->seen[s->taken - 1] >
                  PADS_RISING * highest + PADS_RISING_NOISE * s->need;
    if (rising && scans < s->longest) {
        return 0;
    }
    int last = s->taken;
    s->taken = 0;
    s->before = 0;
    /* Neighbours were compared at the start, but may have started a little
     * later. Only rises above low can be compared with theirs. */
    if (above < PADS_WINDOW_ABOVE ||
        fminf(highest, s->grown) <= s->need + crosstalk(p, pad)) {
        return 0;
    }
    s->hit = (pad_hit_info){.window = (uint8_t)scans};
    s->hit_mark = 0;
    s->hit_from = s->from;
    s->hit_scans = (uint8_t)scans;
    for (int i = 0; i <= scans; i++) {
        record(s, s->seen[i + 1], i);
    }
    /* `longest` is at least 3, so five readings are there. */
    return rising ? coming_peak(&s->seen[last - 4], highest) : highest;
}

/* Looks for a hit. Returns its size in the scan in which its velocity window
 * closes, else 0.
 *
 * Bounce, the plunger losing contact for a few milliseconds after a strike,
 * falls into the hold-off after the hit. Meanwhile ref stays at the present
 * force, so what is still rising when the hold-off ends counts for nothing. */
static float find_hit(pads *p, unsigned pad)
{
    pad_state *s = &p->pad[pad];
    float ref = s->ref;
    if (s->apart > 0) {
        s->apart--;
    }
    if (s->hold_off > 0) {
        s->hold_off--;
        record(s, s->force - s->hit_from, ++s->hit_scans);
        s->ref = fmaxf(s->force, s->low);
        return 0;
    }
    s->ref = approach(ref, s->force);
    if (s->taken > 0) {
        return watch(p, pad);
    }

    float need = smallest_rise(s, fmaxf(ref, 0)) +
                 PADS_LEVEL_PART * fmaxf(ref, 0) +
                 (s->held ? PADS_HELD_EXTRA : 0);
    float rise = s->force - ref;
    if (rise > need && rise > need + crosstalk(p, pad)) {
        open_window(s, ref, rise, need);
    } else {
        s->before = rise;
    }
    return 0;
}

static void start_hold(pad_state *s)
{
    if (!s->held) {
        s->held = true;
        s->base = s->from;
        s->release_at = PADS_RELEASE_PART * s->need;
        s->sheet = 0;
    }
    /* The blind time counts from where the strike was found. */
    s->hold_off = (uint8_t)(PADS_HOLD_OFF - s->hit.window);
    s->apart = PADS_HOLD_OFF;
    s->below = 0;
    s->smooth = s->still_at = s->force;
    s->still = 0;
    s->pressure_wait = PADS_PRESSURE_SCANS;
    s->pressure_sent = 0;
}

/* Whether a held pad has been let go. The force must stay for a while below
 * the release level or below what a slow sheet can still show after the peak.
 * The second fades, so a light hold after a hard hit is soon told apart. A pad
 * that does not move at all for a long time is stuck. */
static bool let_go(pad_state *s)
{
    float force = s->force - s->base;
    s->sheet = fmaxf(s->sheet * PADS_SHEET_FADE, force * PADS_SHEET_PART);
    if (force < fmaxf(s->release_at, s->sheet)) {
        s->below++;
    } else {
        s->below = 0;
    }
    if (fabsf(s->smooth - s->still_at) >
        fmaxf(PADS_STUCK_MOVE * fabsf(s->still_at), s->release_at)) {
        s->still_at = s->smooth;
        s->still = 0;
    } else {
        s->still++;
    }
    return s->below >= PADS_RELEASE_SCANS || s->still >= PADS_STUCK_SCANS;
}

/* True if a pressure value is due; writes it to pressure_sent. */
static bool find_pressure(pad_state *s, const pad_cal *cal)
{
    if (s->pressure_wait > 0) {
        s->pressure_wait--;
    }
    if (s->pressure_wait > 0 || !cal->pressure) {
        return false;
    }
    float force = clamp((s->smooth - s->base) * s->sensitivity, 0, 1);
    int value = (int)(0.5f + 127.0f * force);
    int change = value - s->pressure_sent;
    if (change > -PADS_PRESSURE_STEP && change < PADS_PRESSURE_STEP) {
        return false;
    }
    s->pressure_sent = (uint8_t)value;
    s->pressure_wait = PADS_PRESSURE_SCANS;
    return true;
}

/* Everything one pad does in one scan. Returns true if it gives an event. */
static bool scan_pad(pads *p, unsigned pad, pad_event *e)
{
    pad_state *s = &p->pad[pad];
    const pad_cal *cal = &p->cal[pad];
    e->pad = (uint8_t)pad;
    e->value = 0;
    if (s->let_go || p->cal_all || p->run[pad].phase != PAD_CAL_OFF) {
        bool held = s->held;
        s->let_go = s->held = false;
        s->taken = 0;
        s->before = 0;
        s->ref = fmaxf(s->force, s->low);
        e->type = PAD_EVENT_RELEASE;
        return held;
    }
    float size = find_hit(p, pad);
    if (size > 0) {
        start_hold(s);
        e->type = PAD_EVENT_HIT;
        e->value = s->hit.velocity = velocity(s, cal, size);
        return true;
    }
    if (!s->held) {
        return false;
    }
    s->smooth += (s->force - s->smooth) * PADS_PRESSURE_SMOOTH;
    if (let_go(s) && s->taken == 0) {
        s->held = false;
        e->type = PAD_EVENT_RELEASE;
        return true;
    }
    if (find_pressure(s, cal)) {
        e->type = PAD_EVENT_PRESSURE;
        e->value = s->pressure_sent;
        return true;
    }
    return false;
}

int pads_scan(pads *p, const uint16_t raw[PADS_COUNT],
              pad_event out[PADS_COUNT])
{
    pad_event later[PADS_COUNT], e;
    int hits = 0, others = 0;
    for (unsigned i = 0; i < PADS_COUNT; i++) {
        follow(&p->pad[i], raw[i]);
    }
    for (unsigned i = 0; i < PADS_COUNT; i++) {
        if (!scan_pad(p, i, &e)) {
            continue;
        }
        if (e.type == PAD_EVENT_HIT) {
            out[hits++] = e;
        } else {
            later[others++] = e;
        }
    }
    memcpy(out + hits, later, (size_t)others * sizeof later[0]);
    return hits + others;
}

/* ---- calibrating ------------------------------------------------------- */

static void end_run(pads *p, unsigned pad, ps_link_calibrate_state status)
{
    p->run[pad].phase = PAD_CAL_OFF;
    p->run[pad].status = (uint8_t)status;
    p->run[pad].tell = true;
    p->run[pad].fresh = status == PS_LINK_CALIBRATE_DONE;
    use_readings(&p->pad[pad], &p->cal[pad]);
}

/* A calibration has ended: warns about pads calibrated in it with presses far
 * weaker than those of most other pads that have been calibrated. */
static void judge(pads *p)
{
    for (unsigned i = 0; i < PADS_COUNT; i++) {
        int others = 0, stronger = 0;
        if (!p->run[i].fresh) {
            continue;
        }
        for (unsigned j = 0; j < PADS_COUNT; j++) {
            if (j != i && p->cal[j].full != 16 * PADS_DEFAULT_FULL) {
                others++;
                stronger += p->pad[i].per_gain <
                            PADS_CAL_WEAK * p->pad[j].per_gain;
            }
        }
        if (others >= PADS_CAL_OTHERS && 2 * stronger > others) {
            p->run[i].status = PS_LINK_CALIBRATE_WEAK;
            p->run[i].tell = true;
        }
    }
    for (unsigned i = 0; i < PADS_COUNT; i++) {
        p->run[i].fresh = false;
    }
    p->cal_all = false;
}

void pads_calibrate_start(pads *p, uint8_t pad)
{
    for (unsigned i = 0; i < PADS_COUNT; i++) {
        if (pad == i || pad == PS_LINK_PAD_ALL) {
            pad_cal_run *r = &p->run[i];
            memset(r, 0, sizeof *r); /* quiet is set at the next reading */
            r->phase = PAD_CAL_REST;
            r->settle = PADS_CAL_SETTLE_SCANS;
            r->status = PS_LINK_CALIBRATE_RUNNING;
            r->tell = true;
            p->cal_wait = 0;
            p->cal_begin = true;
        }
    }
    p->cal_all = p->cal_all || pad == PS_LINK_PAD_ALL;
}

void pads_calibrate_reset(pads *p, uint8_t pad)
{
    for (unsigned i = 0; i < PADS_COUNT; i++) {
        if (pad == i || pad == PS_LINK_PAD_ALL) {
            default_readings(&p->cal[i]);
            end_run(p, i, PS_LINK_CALIBRATE_DONE);
            p->run[i].fresh = false;
            p->cal_changed = true;
        }
    }
}

bool pads_calibrating(const pads *p)
{
    for (int i = 0; i < PADS_COUNT; i++) {
        if (p->run[i].phase != PAD_CAL_OFF) {
            return true;
        }
    }
    return false;
}

bool pads_calibrate_finish(pads *p, pad_cal cal[PADS_COUNT])
{
    for (unsigned i = 0; i < PADS_COUNT; i++) {
        if (p->run[i].phase != PAD_CAL_OFF) {
            end_run(p, i, PS_LINK_CALIBRATE_FAILED);
        }
    }
    judge(p);
    memcpy(cal, p->cal, sizeof p->cal);
    bool changed = p->cal_changed;
    p->cal_changed = false;
    return changed;
}

bool pads_calibrate_waiting(const pads *p)
{
    for (int i = 0; i < PADS_COUNT; i++) {
        if (p->run[i].tell) {
            return true;
        }
    }
    return false;
}

bool pads_calibrate_status(pads *p, ps_msg_calibrate_status *out)
{
    for (unsigned i = 0; i < PADS_COUNT; i++) {
        if (p->run[i].tell) {
            p->run[i].tell = false;
            out->pad = (uint8_t)i;
            out->state = p->run[i].status;
            return true;
        }
    }
    return false;
}

/* Whether two pads touch each other on the grid, also at a corner. */
static bool neighbours(unsigned a, unsigned b)
{
    int rows = (int)(a / PADS_GRID) - (int)(b / PADS_GRID);
    int columns = (int)(a % PADS_GRID) - (int)(b % PADS_GRID);
    return a != b && a < PADS_GRID * PADS_GRID && b < PADS_GRID * PADS_GRID &&
           rows * rows <= 1 && columns * columns <= 1;
}

/* One reading of an untouched pad. False if the pad cannot be untouched. */
static bool take_rest(pad_cal_run *r, unsigned raw)
{
    if (r->settle > 0) {
        r->settle--;
        return true;
    }
    r->n++;
    r->sum += raw;
    r->squares += raw * raw;
    r->hi = raw > r->hi ? (uint16_t)raw : r->hi;
    if (r->n < PADS_CAL_REST_SCANS) {
        return true;
    }
    uint64_t n = r->n;
    float spread = (float)(n * r->squares - (uint64_t)r->sum * r->sum);
    r->rest = (float)r->sum / (float)n;
    r->noise = sqrtf(spread) / (float)n;
    /* Noise is cut off at a reading of 0; its peaks upwards are not. */
    r->noise = fmaxf(r->noise, ((float)r->hi - r->rest) / PADS_CAL_NOISE_PEAK);
    r->slow = r->rest;
    r->last = r->low = conductance((float)raw);
    r->phase = PAD_CAL_PRESS;
    return r->rest <= PADS_CAL_REST_MAX && r->noise <= PADS_CAL_NOISE_MAX;
}

/* One reading of a pad waiting to be pressed; beaten means that a neighbour is
 * pressed harder. Returns true when a press worth counting has ended. */
static bool take_press(pad_cal_run *r, unsigned raw, bool beaten)
{
    float now = conductance((float)raw);
    float c = 0.5f * (now + r->last);
    r->last = now;
    if (!r->down) {
        r->low = fminf(r->low, c);
        r->down = raw >= PADS_CAL_PRESS_ON && c > PADS_CAL_PRESS_RISE * r->low;
        r->peak = 0;
        r->beaten = false;
    }
    if (r->down && c > r->peak) {
        r->peak = c;
        r->beaten = beaten; /* then this is crosstalk from that pad */
    }
    if (!r->down || c > PADS_CAL_PRESS_OFF * r->peak) {
        return false;
    }
    r->down = false;
    r->low = c;
    float peak = counts(r->peak);
    if (r->beaten || peak < PADS_CAL_FULL_MIN || peak > PADS_CAL_FULL_MAX) {
        return false;
    }
    r->press[r->presses++] = r->peak;
    return true;
}

static float middle(float a, float b, float c)
{
    return fmaxf(fminf(a, b), fminf(fmaxf(a, b), c));
}

void pads_calibrate(pads *p, const uint16_t raw[PADS_COUNT])
{
    unsigned v[PADS_COUNT];
    float pressed[PADS_COUNT]; /* conductance above that of the pad at rest */
    for (unsigned i = 0; i < PADS_COUNT; i++) {
        pad_cal_run *r = &p->run[i];
        v[i] = raw[i] < RAW_MAX ? raw[i] : RAW_MAX;
        float c = conductance((float)v[i]);
        if (p->cal_begin) {
            r->quiet = c;
        }
        r->quiet += (c - r->quiet) *
                    (c < r->quiet ? PADS_FOLLOW_DOWN : PADS_CAL_FOLLOW);
        bool broken = r->quiet > conductance(PADS_CAL_STUCK);
        pressed[i] = broken ? 0 : c - r->quiet;
    }
    p->cal_begin = false;
    p->cal_wait++;
    for (unsigned i = 0; i < PADS_COUNT; i++) {
        pad_cal_run *r = &p->run[i];
        if (r->phase == PAD_CAL_REST) {
            if (!take_rest(r, v[i])) {
                end_run(p, i, PS_LINK_CALIBRATE_FAILED);
            }
            p->cal_wait = 0;
            continue;
        }
        if (r->phase != PAD_CAL_PRESS) {
            continue;
        }
        r->slow += ((float)v[i] - r->slow) * 0.01f;
        if (r->slow < r->rest - r->noise - PADS_CAL_SAG ||
            p->cal_wait >= PADS_CAL_WAIT_SCANS) {
            end_run(p, i, PS_LINK_CALIBRATE_FAILED);
            continue;
        }
        bool beaten = false;
        for (unsigned j = 0; j < PADS_COUNT; j++) {
            beaten = beaten || (neighbours(i, j) && pressed[j] > pressed[i]);
        }
        if (!take_press(r, v[i], beaten)) {
            continue;
        }
        p->cal_wait = 0;
        if (r->presses < PADS_CAL_PRESSES) {
            continue;
        }
        float full = middle(r->press[0], r->press[1], r->press[2]);
        p->cal[i].rest = (uint16_t)(r->rest * Q4 + 0.5f);
        p->cal[i].noise = (uint16_t)(r->noise * Q4 + 0.5f);
        p->cal[i].full = (uint16_t)(counts(full) * Q4 + 0.5f);
        p->cal_changed = true;
        end_run(p, i, PS_LINK_CALIBRATE_DONE);
    }
    if (!pads_calibrating(p)) {
        judge(p);
    }
}

/* ---- storing ----------------------------------------------------------- */

static uint8_t *put(uint8_t *b, uint32_t v, int bytes)
{
    for (int i = 0; i < bytes; i++) {
        *b++ = (uint8_t)(v >> (8 * i));
    }
    return b;
}

static uint32_t get(const uint8_t *b, int bytes)
{
    uint32_t v = 0;
    for (int i = 0; i < bytes; i++) {
        v |= (uint32_t)b[i] << (8 * i);
    }
    return v;
}

void pads_cal_save(uint8_t out[PADS_CAL_BYTES], const pad_cal cal[PADS_COUNT])
{
    uint8_t *b = put(out, PADS_CAL_VERSION, 2);
    for (int i = 0; i < PADS_COUNT; i++) {
        b = put(b, cal[i].rest, 2);
        b = put(b, cal[i].noise, 2);
        b = put(b, cal[i].full, 2);
    }
    put(b, ps_link_crc32(0, out, PADS_CAL_BYTES - 4), 4);
}

bool pads_cal_load(pad_cal cal[PADS_COUNT], const uint8_t in[PADS_CAL_BYTES])
{
    pads_cal_defaults(cal);
    if (get(in, 2) != PADS_CAL_VERSION ||
        get(in + PADS_CAL_BYTES - 4, 4) !=
            ps_link_crc32(0, in, PADS_CAL_BYTES - 4)) {
        return false;
    }
    for (int i = 0; i < PADS_COUNT; i++) {
        const uint8_t *b = in + 2 + 6 * i;
        cal[i].rest = (uint16_t)get(b, 2);
        cal[i].noise = (uint16_t)get(b + 2, 2);
        cal[i].full = (uint16_t)get(b + 4, 2);
        if (!readings_valid(&cal[i])) {
            pads_cal_defaults(cal);
            return false;
        }
    }
    return true;
}
