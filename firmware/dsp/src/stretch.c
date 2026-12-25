#include "ps_stretch.h"

#include <string.h>

#define RING_MASK (PS_STRETCH_RING - 1)
#define PRE 64            /* frames before an attack, and its cross-fade */
#define GUARD 128         /* frames of an attack that are not repeated */
#define AFTER (PRE + GUARD) /* least length of a segment with an attack */
#define DETECT_BLOCK 64
#define DETECT_FLOOR 8192 /* sum of differences over a block */
#define SILENT_END 8      /* silent frames made before the end is reported */

/* What each mode does. coarse is the step of the first search, both between
 * places and between terms; fine that between terms of the second. */
typedef struct {
    uint32_t hop, search, match, coarse, fine, rearm;
    int32_t jump; /* quarters: an attack is this much above the average */
} shape;

static const shape shapes[] = {
    [PS_STRETCH_TONAL] = {384, 640, 256, 8, 2, 4096, 16},
    [PS_STRETCH_BEATS] = {192, 128, 192, 4, 1, 1024, 8},
};

enum {
    READING,  /* up to the target */
    COARSE,   /* searching every coarse step */
    FINE,     /* around the best of those */
    CHOSEN
};

/* a is at or after b, for frame numbers. */
static bool reached(uint32_t a, uint32_t b) {
    return (int32_t)(a - b) >= 0;
}

static float limited(float ratio) {
    if (!(ratio >= PS_STRETCH_MIN)) {
        return ratio < PS_STRETCH_MIN ? PS_STRETCH_MIN : 1.0f;
    }
    return ratio < PS_STRETCH_MAX ? ratio : PS_STRETCH_MAX;
}

void ps_stretch_set(ps_stretch *s, float time_ratio, float pitch_ratio) {
    s->pitch = limited(pitch_ratio);
    s->pace = (uint64_t)(4294967296.0f / (limited(time_ratio) * s->pitch));
    if (s->rendering) {
        ps_voice_set_rate(&s->voice, s->pitch);
    }
}

void ps_stretch_range(ps_stretch *s, const ps_voice_params *params) {
    s->order = *params;
    bool looping = params->mode == PS_LOOP || params->mode == PS_PINGPONG;
    s->total = looping ? UINT32_MAX : params->end - params->start;
    s->dir = params->reverse ? -1 : 1;
    s->next = params->reverse ? params->end - 1 : params->start;
}

void ps_stretch_set_mode(ps_stretch *s, ps_stretch_mode mode) {
    s->mode = mode == PS_STRETCH_BEATS ? PS_STRETCH_BEATS : PS_STRETCH_TONAL;
}

void ps_stretch_init(ps_stretch *s, float time_ratio, float pitch_ratio) {
    memset(s, 0, sizeof *s);
    ps_voice_params all = {0};
    all.end = UINT32_MAX;
    all.channels = 2;
    ps_stretch_range(s, &all);
    s->current = 1;
    s->onward = 2;
    ps_stretch_set(s, time_ratio, pitch_ratio);
}

/* ---- Reading the sample ---- */

static int16_t searched(const ps_stretch *s, const int16_t frame[2]) {
    return s->left_only ? frame[0]
                        : (int16_t)(((int32_t)frame[0] + frame[1]) >> 1);
}

static int32_t magnitude(int32_t x) {
    return x < 0 ? -x : x;
}

/* Looks for a jump in how fast the signal changes, and watches whether the
 * sum of the channels stands for them. */
static void detect(ps_stretch *s, const int16_t frame[2], int32_t mono) {
    int32_t change = magnitude(mono - s->previous);
    s->previous = mono;
    s->energy += change;
    s->mixed += magnitude((int32_t)frame[0] + frame[1]) >> 1;
    s->apart += (magnitude(frame[0]) + magnitude(frame[1])) >> 1;
    if (!s->has_loud && change > (s->average >> 4) + 256) {
        s->loud = s->head;
        s->has_loud = true;
    }
    if (s->rearm > 0) {
        s->rearm--;
    } else if (!s->fired && s->energy > shapes[s->mode].jump * (s->average >> 2) + DETECT_FLOOR) {
        if (s->onset_count < PS_STRETCH_ONSETS) {
            s->onsets[s->onset_count++] = s->has_loud ? s->loud : s->head;
        }
        s->fired = true;
        /* The start of the sample does not hide an attack just after it. */
        s->rearm = s->head < DETECT_BLOCK ? 0 : shapes[s->mode].rearm;
    }
    if (s->head % DETECT_BLOCK == DETECT_BLOCK - 1) {
        s->average += (s->energy - s->average) >> 2;
        /* Out of phase: the sum is under half. Back: over three quarters. */
        if (2 * s->mixed < s->apart) {
            s->want_left = true;
        } else if (4 * s->mixed > 3 * s->apart) {
            s->want_left = false;
        }
        s->energy = s->mixed = s->apart = 0;
        s->has_loud = false;
        s->fired = false;
    }
}

/* Reads one frame into the ring. Past the end of a one-shot the last frame
 * dies away, so that no segment meets a step there. */
static bool read_frame(ps_stretch *s) {
    int16_t frame[2] = {0, 0};
    if (!s->exhausted) {
        if (!s->input.read(s->input.ctx, s->next, frame)) {
            s->starved = true;
            return false;
        }
        if (s->order.channels != 2) {
            frame[1] = frame[0];
        }
        s->exhausted = !ps_order_next(&s->order, &s->next, &s->dir);
    } else if (s->head - s->total < PS_STRETCH_FADE) {
        const int16_t *last = s->ring[(s->total - 1) & RING_MASK];
        int32_t gain =
            PS_STRETCH_FADE - 1 - (int32_t)(s->head - s->total);
        frame[0] = (int16_t)(last[0] * gain / PS_STRETCH_FADE);
        frame[1] = (int16_t)(last[1] * gain / PS_STRETCH_FADE);
    }
    s->ring[s->head & RING_MASK][0] = frame[0];
    s->ring[s->head & RING_MASK][1] = frame[1];
    int16_t mono = searched(s, frame);
    s->mono[s->head & RING_MASK] = mono;
    detect(s, frame, mono);
    s->head++;
    if (s->kept < PS_STRETCH_RING) {
        s->kept++;
    }
    return true;
}

/* Reads until the frames before `end` have arrived. */
static bool fill(ps_stretch *s, uint32_t end) {
    while (!reached(s->head, end)) {
        if (!read_frame(s)) {
            return false;
        }
    }
    return true;
}

/* ---- Placing segments ---- */

/* Copies the frame `at` of the first segment, which is frame `at` of the
 * sample. */
static void take_one(ps_stretch *s, uint8_t buffer, uint32_t at) {
    memcpy(s->buffer[buffer][at], s->ring[at & RING_MASK],
           sizeof s->buffer[buffer][at]);
}

/* Copies frames from the ring to one of the buffers. */
static void take(ps_stretch *s, uint8_t buffer, uint32_t from,
                 uint32_t count) {
    for (uint32_t i = 0; i < count; i++) {
        memcpy(s->buffer[buffer][i], s->ring[(from + i) & RING_MASK],
               sizeof s->buffer[buffer][i]);
    }
}

/* Once the current segment and what it leads on to are in the buffers:
 * settles what the search looks at and looks for. */
static void settle(ps_stretch *s) {
    const shape *m = &shapes[s->mode];
    uint32_t onward = s->start + s->length;
    if (s->left_only != s->want_left) {
        s->left_only = s->want_left;
        for (uint32_t i = s->head - s->kept; i != s->head; i++) {
            s->mono[i & RING_MASK] = searched(s, s->ring[i & RING_MASK]);
        }
    }
    for (uint32_t i = 0; i < m->match; i++) {
        s->match[i] = searched(s, s->buffer[s->onward][i]);
    }

    /* Attacks that this segment reaches have been played. */
    while (s->onset_count > 0 && !reached(s->onsets[0], onward)) {
        s->floor = s->onsets[0] + GUARD;
        s->has_floor = true;
        s->onset_count--;
        memmove(s->onsets, s->onsets + 1,
                s->onset_count * sizeof s->onsets[0]);
    }
}

static uint32_t later(uint32_t a, uint32_t b) {
    return reached(a, b) ? a : b;
}

static uint32_t sooner(uint32_t a, uint32_t b) {
    return reached(a, b) ? b : a;
}

/* Sets how far to read for the choice of what follows the current segment,
 * and how fast. s->ideal is where the segment begins.
 *
 * `range` is what the places to search need: the frames compared, and the
 * attacks that could limit them. `target` also covers the attacks that could
 * set the next segment's length. The reading is spread evenly over the
 * segment. Only if a search is to be expected must `range` arrive early, to
 * leave time for it: carrying straight on needs none. */
static void plan(ps_stretch *s, uint32_t search_from) {
    const shape *m = &shapes[s->mode];
    uint32_t onward = s->start + s->length;
    uint32_t ideal =
        (uint32_t)((s->ideal + s->length * s->pace) >> 32);
    uint32_t reach = (uint32_t)((2 * m->hop * s->pace) >> 32) + AFTER;
    uint32_t most = PS_STRETCH_RING - m->search;
    if (reach < m->search + 2 * m->hop) {
        reach = m->search + 2 * m->hop;
    }
    uint32_t full = ideal + (reach < most ? reach : most);

    bool carriable = reached(onward, ideal - m->search) &&
                     reached(ideal + m->search, onward) &&
                     (!s->has_floor || reached(onward, s->floor));
    uint32_t range =
        later(onward + 2 * m->hop,
              ideal + m->search + (carriable ? m->match : 2 * m->hop));
    s->range = sooner(range + DETECT_BLOCK, full);
    /* The first segment cannot wait that long for a search: the attacks are
     * awaited one segment past the places, or, when those are all behind it
     * (BEATS at under a third of the speed), not past what is compared. One
     * that shows later does not limit the places. */
    if (s->priming && !carriable) {
        s->range = reached(ideal, onward)
                       ? sooner(range - m->hop + DETECT_BLOCK, full)
                       : later(2 * m->hop, ideal + m->search + m->match);
        /* Little is read for those, so sooner, to leave the search more. */
        if (!reached(ideal, onward)) {
            search_from = 9 * s->length / 16;
        }
    }
    uint32_t far = ideal + (uint32_t)(((2 * m->hop + PRE) * s->pace) >> 32);
    s->target = sooner(later(s->range, far + DETECT_BLOCK), full);

    /* Frames for each frame made, 16.16. */
    uint32_t over = s->length > 1 ? s->length - 1 : 1;
    uint32_t wanted = reached(s->head, s->target) ? 0 : s->target - s->head;
    s->read_step = ((wanted << 16) + over - 1) / over;
    if ((!carriable || !s->priming) && !reached(s->head, s->range)) {
        uint32_t step =
            (((s->range - s->head) << 16) + search_from - 1) / search_from;
        s->read_step = step > s->read_step ? step : s->read_step;
    }
    s->read_credit = 0;
    s->phase = READING;
}

/* Takes the current segment and what it leads on to, and starts on the choice
 * of the next one. */
static bool begin_segment(ps_stretch *s) {
    const shape *m = &shapes[s->mode];
    uint32_t onward = s->start + s->length;
    if (!fill(s, onward + m->hop)) {
        return false;
    }
    take(s, s->current, s->start, s->length);
    take(s, s->onward, onward, m->hop);
    settle(s);
    plan(s, s->length / 3 + 1);
    s->n = 0;
    return true;
}

/* Frames made until the attack's boundary, for a segment whose ideal place
 * is `ideal`. Negative if it is overdue. */
static int32_t until_attack(const ps_stretch *s, uint32_t onset,
                            uint32_t ideal) {
    int32_t ahead = (int32_t)(onset - ideal);
    int64_t frames =
        (int64_t)ahead * ((int64_t)1 << 32) / (int64_t)s->pace - PRE;
    return frames > 100000 ? 100000 : (int32_t)frames;
}

/* Decides on the next segment: its length, and either its place or the range
 * to search for it. */
static void choose(ps_stretch *s) {
    const shape *m = &shapes[s->mode];
    uint32_t onward = s->start + s->length;
    uint64_t at = s->ideal + (s->length - s->n) * s->pace;
    uint32_t ideal = (uint32_t)(at >> 32);
    /* The oldest frame that will still be kept when the reading is done. */
    uint32_t oldest = later(s->head - s->kept, s->target - PS_STRETCH_RING);
    uint32_t length = m->hop;
    s->next_blend = 0;
    bool attack = false; /* this segment starts one */

    if (s->onset_count > 0 &&
        until_attack(s, s->onsets[0], ideal) < PRE) {
        uint32_t onset = s->onsets[0];
        s->onset_count--;
        memmove(s->onsets, s->onsets + 1,
                s->onset_count * sizeof s->onsets[0]);
        s->floor = onset + GUARD;
        s->has_floor = true;
        if (reached(onset - PRE, oldest)) {
            attack = true;
            s->next_start = onset - PRE;
            s->next_blend = PRE;
        }
    }

    /* Frames from the start of this segment to the boundary of the next
     * attack, and to the end of a one-shot. */
    int32_t until = INT32_MAX;
    if (s->onset_count > 0) {
        until = until_attack(s, s->onsets[0], ideal);
        until = until < PRE ? PRE : until;
        if ((uint32_t)until <= m->hop) {
            length = (uint32_t)until;
        } else if ((uint32_t)until < 2 * m->hop) {
            length = (uint32_t)until / 2;
        }
    }
    uint64_t end = (uint64_t)s->total << 32;
    uint32_t left = UINT32_MAX;
    if (s->total != UINT32_MAX && end > at) {
        uint64_t frames = (end - at + s->pace - 1) / s->pace;
        left = frames < 4 * PS_STRETCH_HOP ? (uint32_t)frames : left;
        if (left <= m->hop) {
            length = left < length ? left : length;
        } else if (left < 2 * m->hop && left / 2 < length) {
            length = left / 2;
        }
    }
    /* The cross-fade into the next segment runs over what this one leads on
     * to, which must not hold the next attack. */
    if (!attack && s->onset_count > 0 &&
        reached(s->onsets[0], onward + PRE) &&
        s->onsets[0] - onward < length) {
        length = s->onsets[0] - onward;
    }
    s->open = s->onset_count == 0;
    s->attacking = attack;
    s->next_ideal = ideal;
    if (attack) {
        s->next_length = length < AFTER ? AFTER : length;
        s->phase = CHOSEN;
        return;
    }
    s->next_length = length;

    uint32_t low = ideal - m->search;
    uint32_t high = ideal + m->search;
    if (s->has_floor && !reached(low, s->floor)) {
        low = s->floor; /* never repeat an attack */
    }
    if (!reached(low, oldest)) {
        low = oldest; /* also the start of the sample */
    }
    if (s->onset_count > 0) {
        /* Neither this segment nor the cross-fade out of it may reach the
         * attack. */
        uint32_t fade = (uint32_t)until <= length ? PRE
                        : (uint32_t)until < 2 * m->hop
                            ? (uint32_t)until - length
                            : m->hop;
        uint32_t stop = s->onsets[0] - length - fade;
        if (!reached(stop, high)) {
            high = stop;
        }
    }
    /* Nor past the end of a one-shot. */
    uint32_t need = left <= 2 * m->hop ? left : 2 * m->hop;
    if (s->total != UINT32_MAX && need <= s->total &&
        !reached(s->total - need, high)) {
        high = s->total - need;
    }
    /* Nor past what has been read, should the ratios have just changed. */
    if (!reached(s->head - m->match, high)) {
        high = s->head - m->match;
    }
    if (!reached(high, low)) {
        /* Fall behind the ideal place rather than skip or repeat. */
        uint32_t back = s->has_floor && !reached(oldest, s->floor) ? s->floor
                                                                   : oldest;
        if (reached(high, back)) {
            low = high;
        } else {
            /* There is nowhere to go back to: with a shorter segment the
             * attack stays out of its way. */
            low = high = back;
            if (s->onset_count > 0 && reached(s->onsets[0], back + 2 * PRE) &&
                s->onsets[0] - back < 2 * s->next_length) {
                s->next_length = (s->onsets[0] - back) / 2;
            }
        }
    }
    s->low = low;
    s->high = high;
    uint32_t first = reached(onward, low) && reached(high, onward) ? onward
                     : reached(ideal, low) && reached(high, ideal) ? ideal
                                                                   : low;
    /* A segment cut short by an attack leaves few frames to search in:
     * search less far, so that each frame's share stays the same. */
    uint32_t over = s->length > s->n + 1 ? s->length - s->n - 1 : 1;
    /* The first segment has less time for it: reading comes first. */
    uint32_t enough = s->blend == 0 ? m->hop / 4 : m->hop / 2;
    if (over < enough) {
        uint32_t near = m->search * over / enough;
        if (!reached(low, first - near)) {
            low = first - near;
        }
        if (!reached(first + near, high)) {
            high = first + near;
        }
    }
    s->best = first;
    /* Carrying straight on is a perfect match: nothing to search for. */
    if (low == high || first == onward) {
        s->next_start = first;
        s->phase = CHOSEN;
        return;
    }
    s->least = UINT64_MAX;
    s->at = first - (first - low) / m->coarse * m->coarse;
    s->phase = COARSE;

    /* Spread the terms over the frames that are left of this segment. */
    uint32_t places = (high - low) / m->coarse + 2;
    uint32_t work = places * (m->match / m->coarse) +
                    2 * m->coarse * (m->match / m->fine);
    s->budget = (work + over - 1) / over;
    s->credit = 0;
}

/* An attack found after the choice, too far on to limit the search, may
 * still set the length of the segment chosen. */
static void shorten(ps_stretch *s) {
    const shape *m = &shapes[s->mode];
    s->open = false;
    if (s->onset_count == 0) {
        return;
    }
    int32_t until = until_attack(s, s->onsets[0], s->next_ideal);
    until = until < PRE ? PRE : until;
    uint32_t length = s->next_length;
    if ((uint32_t)until <= m->hop) {
        length = (uint32_t)until < length ? (uint32_t)until : length;
    } else if ((uint32_t)until < 2 * m->hop) {
        length = (uint32_t)until / 2 < length ? (uint32_t)until / 2 : length;
    }
    s->next_length = s->attacking && length < AFTER ? AFTER : length;
}

/* How badly the sample at `at` continues the segment. */
static uint64_t mismatch(ps_stretch *s, uint32_t at, uint32_t match,
                         uint32_t step) {
    uint64_t sum = 0;
    for (uint32_t i = 0; i < match; i += step) {
        int32_t d = (int32_t)s->match[i] - s->mono[(at + i) & RING_MASK];
        sum += (uint64_t)((int64_t)d * d);
    }
    s->terms += match / step;
    return sum;
}

/* Compares one place. */
static void search_step(ps_stretch *s) {
    const shape *m = &shapes[s->mode];
    if (s->phase == COARSE) {
        /* The first place is compared first, so that it wins ties. */
        bool first = s->least == UINT64_MAX;
        uint32_t at = first ? s->best : s->at;
        uint64_t bad = mismatch(s, at, m->match, m->coarse);
        if (bad < s->least) {
            s->least = bad;
            s->best = at;
        }
        if (!first) {
            s->at += m->coarse;
        }
        if (reached(s->at, s->high + 1)) {
            /* On to the places around the best. */
            s->next_start = s->best;
            s->at = reached(s->best - (m->coarse - 1), s->low)
                        ? s->best - (m->coarse - 1)
                        : s->low;
            if (reached(s->best + (m->coarse - 1), s->high)) {
                s->best = s->high;
            } else {
                s->best += m->coarse - 1;
            }
            s->high = s->best; /* the last place */
            s->best = s->next_start;
            s->least = mismatch(s, s->best, m->match, m->fine);
            s->phase = FINE;
        }
        return;
    }
    uint64_t bad = mismatch(s, s->at, m->match, m->fine);
    if (bad < s->least) {
        s->least = bad;
        s->best = s->at;
    }
    if (s->at == s->high) {
        s->next_start = s->best;
        s->phase = CHOSEN;
    }
    s->at++;
}

/* The share of the reading that goes with one frame. */
static bool read_share(ps_stretch *s) {
    if (reached(s->head, s->target)) {
        return true;
    }
    s->read_credit += s->read_step;
    while (s->read_credit >= 65536 && !reached(s->head, s->target)) {
        if (!read_frame(s)) {
            return false;
        }
        s->read_credit -= 65536;
        /* The first segment and what it leads on to have arrived. */
        if (s->priming && s->head == 2 * s->length) {
            s->priming = false;
            take(s, s->current, 0, s->length);
            take(s, s->onward, s->length, s->length);
            settle(s);
        }
    }
    return true;
}

/* Whether all that decides the places to search has been read. An attack
 * between where the time ratio is and the last of them limits them to places
 * before it, and then nothing beyond it can matter. */
static bool range_read(const ps_stretch *s) {
    if (s->priming) {
        return false;
    }
    if (reached(s->head, s->range)) {
        return true;
    }
    const shape *m = &shapes[s->mode];
    uint32_t ideal =
        (uint32_t)((s->ideal + (s->length - s->n) * s->pace) >> 32);
    return s->onset_count > 0 && reached(s->onsets[0], ideal) &&
           reached(ideal + m->search, s->onsets[0]) &&
           reached(s->head, s->onsets[0] + m->match);
}

/* The share of the work that goes with one frame. */
static bool work(ps_stretch *s) {
    if (!read_share(s)) {
        return false;
    }
    if (s->phase == READING) {
        if (range_read(s)) {
            choose(s);
        }
    } else if (s->phase != CHOSEN) {
        const shape *m = &shapes[s->mode];
        uint32_t cost = m->match / (s->phase == COARSE ? m->coarse : m->fine);
        s->credit += s->budget;
        while (s->phase != CHOSEN && s->credit >= cost) {
            search_step(s);
            s->credit -= cost;
            cost = m->match / (s->phase == COARSE ? m->coarse : m->fine);
        }
    }
    if (s->phase != READING && s->open && reached(s->head, s->target)) {
        shorten(s);
    }
    return true;
}

/* Moves on to the chosen segment. */
static bool next_segment(ps_stretch *s) {
    /* The work is normally done by now. */
    while (s->phase != CHOSEN || !reached(s->head, s->target)) {
        if (!work(s)) {
            return false;
        }
    }
    uint8_t spare = s->tail;
    s->tail = s->onward;
    s->onward = s->current;
    s->current = spare;
    s->start = s->next_start;
    s->length = s->next_length;
    s->blend = s->next_blend ? s->next_blend : s->length;
    return begin_segment(s);
}

/* The first segment is the start of the sample. Nothing is read for it but
 * the frame that sounds now: the rest is read as it plays. */
static bool begin(ps_stretch *s) {
    s->length = shapes[s->mode].hop;
    s->blend = 0;
    s->begun = true;
    s->priming = true;
    s->n = 0;
    plan(s, 2 * s->length / 3);
    return read_frame(s);
}

/* ---- Making frames ---- */

static bool make_frame(ps_stretch *s, int16_t out[2]) {
    if (s->starved) {
        return false;
    }
    if (s->silent > 0 || (s->fading && s->fade_left == 0)) {
        if (s->silent < SILENT_END) {
            s->silent++;
        }
        out[0] = out[1] = 0;
        return true;
    }
    if (!s->begun) {
        if (!begin(s)) {
            return false;
        }
    } else if (s->n == s->length && !next_segment(s)) {
        return false;
    }

    if (s->priming) { /* play from the ring until the buffers are filled */
        take_one(s, s->current, s->n);
    }
    int32_t left = s->buffer[s->current][s->n][0];
    int32_t right = s->buffer[s->current][s->n][1];
    if (s->n < s->blend) {
        /* Q15 weight of the new segment. */
        int32_t w = (int32_t)((s->n << 15) / s->blend);
        left = (s->buffer[s->tail][s->n][0] * (32768 - w) + left * w) >> 15;
        right = (s->buffer[s->tail][s->n][1] * (32768 - w) + right * w) >> 15;
    }
    if (s->silent == 0 && !work(s)) {
        return false;
    }

    if (!s->fading && s->total != UINT32_MAX &&
        (s->ideal + PS_STRETCH_FADE * s->pace) >> 32 >= s->total) {
        s->fading = true;
        s->fade_left = PS_STRETCH_FADE;
    }
    if (s->fading) {
        s->fade_left--;
        left = left * s->fade_left / PS_STRETCH_FADE;
        right = right * s->fade_left / PS_STRETCH_FADE;
    }

    out[0] = (int16_t)left;
    if (s->order.channels == 2) {
        out[1] = (int16_t)right;
    }
    s->ideal += s->pace;
    s->n++;
    return true;
}

static bool stretch_read(void *ctx, uint32_t frame, int16_t out[2]) {
    (void)frame;
    return make_frame(ctx, out);
}

static void stretch_done(void *ctx) {
    ps_stretch *s = ctx;
    if (s->input.done) {
        s->input.done(s->input.ctx);
    }
}

ps_source ps_stretch_source(ps_stretch *s, const ps_source *input) {
    s->input = *input;
    return (ps_source){stretch_read, s, stretch_done, NULL};
}

bool ps_stretch_ended(const ps_stretch *s) {
    return s->silent >= SILENT_END;
}

bool ps_stretch_render(ps_stretch *s, const ps_source *source,
                       ps_block *out) {
    if (!s->rendering) {
        ps_source made = ps_stretch_source(s, source);
        ps_voice_params p = {0};
        p.end = UINT32_MAX;
        p.rate = s->pitch;
        p.level = 1.0f;
        p.channels = s->order.channels;
        s->rendering = true;
        ps_voice_start(&s->voice, &made, &p, 1.0f);
    }
    s->input = *source;
    if (ps_stretch_ended(s)) {
        return false;
    }
    return ps_voice_render(&s->voice, out) && !ps_stretch_ended(s);
}
