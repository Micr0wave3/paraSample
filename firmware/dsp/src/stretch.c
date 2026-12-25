#include "ps_stretch.h"

#include <string.h>

#define RING_MASK (PS_STRETCH_RING - 1)
#define COARSE 4         /* step of the first search, in lags and frames */
#define GUARD 128        /* frames of an attack that play straight */
#define MAX_REACH 1000   /* how far past the ideal place attacks are sought */
#define DETECT_BLOCK 64
#define DETECT_FLOOR 8192 /* sum of differences over a block */
#define SILENT_END 8     /* silent frames made before the end is reported */

/* How a segment is made. */
enum {
    FIRST,   /* straight from the ring */
    BLEND,   /* from the tail into the ring at `start` */
    STRAIGHT /* the tail: the last segment carries on unchanged */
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

void ps_stretch_init(ps_stretch *s, float time_ratio, float pitch_ratio) {
    memset(s, 0, sizeof *s);
    ps_voice_params all = {0};
    all.end = UINT32_MAX;
    all.channels = 2;
    ps_stretch_range(s, &all);
    s->length = PS_STRETCH_HOP;
    s->segment = FIRST;
    ps_stretch_set(s, time_ratio, pitch_ratio);
}

/* ---- Reading the sample ---- */

/* Looks for a jump in how fast the signal changes. */
static void detect(ps_stretch *s, int32_t mono) {
    int32_t change = mono - s->previous;
    change = change < 0 ? -change : change;
    s->previous = mono;
    s->energy += change;
    /* An attack that has left the ring is of no further concern, and frame
     * numbers wrap. */
    if (s->has_onset && s->head - s->onset > 4 * PS_STRETCH_RING) {
        s->has_onset = false;
    }
    if (!s->has_loud && change > (s->average >> 4) + 256) {
        s->loud = s->head;
        s->has_loud = true;
    }
    if (s->rearm > 0) {
        s->rearm--;
    } else if (!s->fired && s->energy > 4 * s->average + DETECT_FLOOR) {
        s->onset = s->has_loud ? s->loud : s->head;
        s->has_onset = true;
        s->fired = true;
        /* The start of the sample does not hide an attack just after it. */
        s->rearm = s->head < DETECT_BLOCK ? 0 : PS_STRETCH_REARM;
    }
    if (s->head % DETECT_BLOCK == DETECT_BLOCK - 1) {
        s->average += (s->energy - s->average) >> 2;
        s->energy = 0;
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
    detect(s, ((int32_t)frame[0] + frame[1]) >> 1);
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

/* How badly the sample at `at` continues the tail. */
static uint64_t mismatch(const ps_stretch *s, uint32_t at, uint32_t step) {
    uint64_t sum = 0;
    for (uint32_t i = 0; i < PS_STRETCH_MATCH; i += step) {
        const int16_t *a = s->tail[i];
        const int16_t *b = s->ring[(at + i) & RING_MASK];
        int32_t d = (((int32_t)a[0] + a[1]) >> 1) -
                    (((int32_t)b[0] + b[1]) >> 1);
        sum += (uint64_t)((int64_t)d * d);
    }
    return sum;
}

/* The best place from low to high. `first` is tried first and wins ties. */
static uint32_t search(const ps_stretch *s, uint32_t low, uint32_t high,
                       uint32_t first) {
    uint32_t best = first;
    uint64_t least = mismatch(s, first, COARSE);
    uint32_t at = first - (first - low) / COARSE * COARSE;
    for (; reached(high, at); at += COARSE) {
        uint64_t m = mismatch(s, at, COARSE);
        if (m < least) {
            least = m;
            best = at;
        }
    }
    uint32_t from = reached(best - (COARSE - 1), low) ? best - (COARSE - 1)
                                                       : low;
    uint32_t to = reached(high, best + (COARSE - 1)) ? best + (COARSE - 1)
                                                     : high;
    least = mismatch(s, best, 1);
    for (at = from; reached(to, at); at++) {
        uint64_t m = mismatch(s, at, 1);
        if (m < least) {
            least = m;
            best = at;
        }
    }
    return best;
}

/* An attack that has not yet played through, from frame `from` on. */
static bool attack_ahead(const ps_stretch *s, uint32_t from) {
    return s->has_onset && reached(s->onset + GUARD, from);
}

/* Starts the next segment. */
static bool next_segment(ps_stretch *s) {
    uint32_t onward = s->start + s->length; /* where the last one leads */
    if (!fill(s, onward + PS_STRETCH_HOP)) {
        return false;
    }
    for (uint32_t i = 0; i < PS_STRETCH_HOP; i++) {
        memcpy(s->tail[i], s->ring[(onward + i) & RING_MASK],
               sizeof s->tail[i]);
    }
    s->n = 0;
    s->length = PS_STRETCH_HOP;

    uint32_t ideal = (uint32_t)(s->ideal >> 32);
    uint32_t high = ideal + PS_STRETCH_SEARCH;
    /* Near the end of a one-shot, a segment must not run past it. One that
     * reaches the end is the last and takes all that is left. */
    uint32_t latest = UINT32_MAX;
    uint64_t end = (uint64_t)s->total << 32;
    if (s->total != UINT32_MAX && end > s->ideal) {
        uint64_t left = (end - s->ideal + s->pace - 1) / s->pace;
        uint32_t need = 2 * PS_STRETCH_HOP;
        if (left <= need) {
            need = (uint32_t)left;
            s->length = need;
        }
        if (need <= s->total) {
            latest = s->total - need;
        }
    }
    /* How far the ideal place moves in a segment and a half. An attack
     * closer than that is due in the next segment. */
    uint32_t due =
        (uint32_t)(((uint64_t)(PS_STRETCH_HOP * 3 / 2) * s->pace) >> 32);
    uint32_t reach = due < PS_STRETCH_SEARCH ? PS_STRETCH_SEARCH
                     : due < MAX_REACH       ? due
                                             : MAX_REACH;
    /* Read far enough to know of any attack in reach, and no further. */
    while (!attack_ahead(s, onward) &&
           !reached(s->head, ideal + reach + 2 * PS_STRETCH_HOP)) {
        if (!read_frame(s)) {
            return false;
        }
    }
    bool attack = attack_ahead(s, onward);
    if (attack && !reached(s->onset, onward + PS_STRETCH_HOP)) {
        s->segment = STRAIGHT; /* it is in the tail */
        s->start = onward;
        return true;
    }

    s->segment = BLEND;
    uint32_t low = ideal - PS_STRETCH_SEARCH;
    if (!reached(low, s->head - s->kept)) {
        low = s->head - s->kept; /* also the start of the sample */
    }
    if (s->has_onset && !attack && !reached(low, s->onset + GUARD)) {
        low = s->onset + GUARD; /* never repeat an attack */
    }
    if (attack) {
        bool slower = s->pace < (uint64_t)1 << 32;
        uint32_t before = s->onset - PS_STRETCH_HOP;
        if (!reached(s->onset, ideal + due) &&
            !(slower && reached(before, ideal))) {
            s->start = before; /* so that the next segment starts on it */
            return true;
        }
        /* Not due yet. When stretching, the segment after this one must not
         * reach it either, or it would sound far too soon. */
        uint32_t stop = slower ? before - PS_STRETCH_HOP : before;
        if (!reached(stop, high)) {
            high = stop;
            if (!reached(high, low)) {
                low = reached(high, s->head - s->kept) ? high
                                                       : s->head - s->kept;
            }
        }
    }
    if (latest != UINT32_MAX && !reached(latest, high)) {
        high = latest;
        if (!reached(high, low)) {
            low = reached(high, s->head - s->kept) ? high : s->head - s->kept;
        }
    }
    if (!reached(high, low)) {
        high = low;
    }
    if (!fill(s, high + PS_STRETCH_HOP)) {
        return false;
    }
    uint32_t first = reached(onward, low) && reached(high, onward) ? onward
                     : reached(ideal, low) && reached(high, ideal) ? ideal
                                                                   : low;
    s->start = search(s, low, high, first);
    return true;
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
    if (s->n == s->length && !next_segment(s)) {
        return false;
    }

    int32_t left, right;
    if (s->segment == STRAIGHT && s->n < PS_STRETCH_HOP) {
        left = s->tail[s->n][0];
        right = s->tail[s->n][1];
    } else {
        uint32_t at = s->start + s->n; /* for STRAIGHT, beyond the tail */
        if (!fill(s, at + 1)) {
            return false;
        }
        left = s->ring[at & RING_MASK][0];
        right = s->ring[at & RING_MASK][1];
        if (s->segment == BLEND && s->n < PS_STRETCH_HOP) {
            /* Q15 weight, 32768 / PS_STRETCH_HOP per frame. */
            int32_t w = (int32_t)((s->n * ((32768u << 8) / PS_STRETCH_HOP)) >>
                                  8);
            left = (s->tail[s->n][0] * (32768 - w) + left * w) >> 15;
            right = (s->tail[s->n][1] * (32768 - w) + right * w) >> 15;
        }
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
