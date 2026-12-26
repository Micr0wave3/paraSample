/* Performance effects: they play the last second or so again, cut, slowed down
 * or backwards, on the grid of the song. Each keeps what comes in in its own
 * line and passes the live signal on untouched while it has nothing to do. All
 * are at work from the moment they are inserted; until enough has come in,
 * the live signal goes on. */
#include "fx_long.h"

#define LINE_FRAMES 65536
#define LINE_MOST (LINE_FRAMES - 1024) /* longest piece kept */
#define HEAD_NEAR 3 /* the closest a head comes to the present when it moves */

/* --- What is heard ------------------------------------------------------------ */

/* The live signal or a head on the line. When that changes, the old one fades
 * out as the new one fades in, 5 ms, and the next change waits for the end of
 * the fade: no join can click, however wildly the song jumps. */
#define FADE 240

typedef struct {
    uint32_t id; /* 0 is live; any other number tells pieces apart */
    fx_head head;
    float rate, gain;
} source;

typedef struct {
    source now, old;
    int left; /* frames of the fade still to come */
} voice;

typedef struct {
    fx_params p;
    fx_long line;
    fx_clock clock;
    voice v;
} perf;

static void perf_init(void *state, size_t bytes, ps_q27 *delay) {
    perf *s = state;
    memset(s, 0, bytes);
    fx_params_init(&s->p);
    fx_long_init(&s->line, delay, LINE_FRAMES);
    s->v.now.gain = 1.0f;
}

/* Starts a block. Returns what fx_smooth returns. */
static bool perf_block(perf *s, const ps_fx_ctx *ctx) {
    bool first = fx_smooth(&s->p);
    fx_clock_block(&s->clock, ctx, first);
    if (s->clock.jumped && s->v.now.id != 0) {
        s->v.now.id = 0xFFFFFFFFu; /* no piece has this: starts anew */
    }
    return first;
}

/* Asks for a source. Does nothing if it plays already, or during a fade: so
 * ask again, with the head where it should be by then, at each part of a
 * block. */
static void voice_to(voice *v, uint32_t id, uint32_t frame, float rate) {
    if (id == v->now.id || v->left > 0) {
        return;
    }
    v->old = v->now;
    v->now.id = id;
    v->now.head.frame = frame;
    v->now.head.part = 0.0f;
    v->now.rate = rate;
    v->now.gain = 1.0f;
    v->left = FADE;
}

/* How many frames from frame i of the block on to treat as one: up to the
 * next event and the end of the fade. */
static int voice_part(const voice *v, int i, uint32_t next) {
    int n = PS_BLOCK - i;
    n = next < (uint32_t)n ? (int)next : n;
    return v->left > 0 && v->left < n ? v->left : n;
}

static void source_play(const fx_long *m, source *s, fx_frame *x, float bend,
                        float gain, fx_frame *y, int n) {
    if (s->id == 0) {
        memcpy(y, x, (size_t)n * sizeof *y);
        FX_OPS(2 * n);
        return;
    }
    if (s->gain == 0.0f && gain == 0.0f) {
        memset(y, 0, (size_t)n * sizeof *y);
        return;
    }
    fx_head_play(m, &s->head, s->rate, bend, y, n);
    s->rate += bend * (float)n;
    if (s->gain != 1.0f || gain != 1.0f) {
        float step = (gain - s->gain) / (float)n;
        for (int i = 0; i < n; i++) {
            s->gain += step;
            y[i][0] *= s->gain;
            y[i][1] *= s->gain;
        }
        s->gain = gain;
    }
}

/* Plays n frames; x is the live signal, which must be in the line by now. The
 * speed goes to `rate` and the level to `gain` on the way. */
static void voice_play(const fx_long *m, voice *v, fx_frame *x, float rate,
                       float gain, fx_frame *y, int n) {
    source_play(m, &v->now, x, (rate - v->now.rate) / (float)n, gain, y, n);
    if (v->left > 0) {
        fx_frame o[PS_BLOCK];
        source_play(m, &v->old, x, 0.0f, v->old.gain, o, n);
        float w = (float)v->left * (1.0f / FADE);
        for (int i = 0; i < n; i++) {
            w -= 1.0f / FADE;
            y[i][0] += w * (o[i][0] - y[i][0]);
            y[i][1] += w * (o[i][1] - y[i][1]);
        }
        v->left -= n;
    }
}

/* --- Rolls -------------------------------------------------------------------- */

/* The first `length` beats of each `hold` are heard live and kept, and then
 * repeated until the next hold begins. Both start on lines of the song's grid.
 * Inserted or changed in the middle of a hold, the roll starts on the next
 * line of `length`. The kept piece goes on being recorded until the memory is
 * full, so that a longer length can be picked while it rolls. */
typedef struct {
    bool have;    /* a piece is being kept or repeated */
    uint64_t hold;
    uint32_t from; /* its first frame */
    uint32_t age;  /* frames since then */
} roll;

/* The part of the block from frame i on. Returns its length in frames;
 * *since gets the frames since the last line of `length`. */
static int roll_part(perf *s, roll *r, int i, uint64_t hold, uint64_t length,
                     bool on, fx_frame *x, fx_frame *y, uint32_t *since) {
    const fx_clock *c = &s->clock;
    uint64_t h, k;
    (void)fx_grid(c, i, hold, &h);
    uint64_t p = fx_grid(c, i, length, &k);
    uint32_t next = fx_grid_next(c, p, length);
    *since = fx_grid_since(c, p);
    if (!on) {
        r->have = false;
    } else if (!r->have || h != r->hold) {
        r->have = p < c->step;
        r->hold = h;
        r->from = s->line.now;
        r->age = 0;
    }
    /* Repeats once the piece is all there: a line has gone by since. */
    bool again = r->have && r->age + 2u >= *since + *since + next;
    voice_to(&s->v, again ? 2u * (uint32_t)k + 1u : 0u, r->from + *since, 1.0f);
    int n = voice_part(&s->v, i, next);
    if (r->have && r->age < LINE_FRAMES - 2 * PS_BLOCK) {
        fx_long_write(&s->line, x, n);
    }
    r->age += (uint32_t)n;
    voice_play(&s->line, &s->v, x, 1.0f, 1.0f, y, n);
    return n;
}

/* --- Loop roll: length, hold, level ------------------------------------------- */

/* Length: off, 2, 1, 1/2, 1/4 (at 0.5), 1/6, 1/8, 1/12, 1/16 beats. Hold: a new
 * piece every 1, 2, 4 (at 0.5), 8, 16 beats, but at least every two lengths.
 * Level: 0.5 repeats at an even level; below, the roll fades over the hold, by
 * 24 dB at 0; above, it comes up from as far down. */
static const fx_note roll_lengths[9] = {{2, 1}, {2, 1}, {1, 1},  {1, 2}, {1, 4},
                                        {1, 6}, {1, 8}, {1, 12}, {1, 16}};

typedef struct {
    perf b;
    roll r;
    fx_ramp level;
} loop_roll;

static void loop_roll_init(void *state, ps_q27 *delay) {
    perf_init(state, sizeof(loop_roll), delay);
}

static void loop_roll_process(void *state, ps_block *b, const ps_fx_ctx *ctx) {
    loop_roll *s = state;
    bool first = perf_block(&s->b, ctx);
    const fx_clock *c = &s->b.clock;
    const float *v = s->b.p.cur;
    int zone = fx_step_index(v[0], 9);
    uint64_t length = fx_note_fit(roll_lengths[zone], c, LINE_MOST);
    uint64_t hold = FX_BEAT << fx_step_index(v[1], 5);
    hold = hold < 2 * length ? 2 * length : hold;
    float tilt = 48.0f * (v[2] - 0.5f);
    tilt = fabsf(tilt) < 0.5f || zone == 0 ? 0.0f : tilt;
    float at = (float)(uint32_t)(fx_grid(c, 0, hold, NULL) >> 16) /
               (float)(uint32_t)(hold >> 16);
    fx_ramp_to(&s->level, fx_db_gain(tilt < 0.0f ? tilt * at : tilt * (at - 1.0f)),
               first);
    fx_frame x[PS_BLOCK], y[PS_BLOCK];
    fx_block_in(b, x);
    uint32_t since;
    for (int i = 0; i < PS_BLOCK;) {
        i += roll_part(&s->b, &s->r, i, hold, length, zone > 0, &x[i], &y[i],
                       &since);
    }
    for (int i = 0; i < PS_BLOCK; i++) {
        float g = fx_next(&s->level);
        y[i][0] *= g;
        y[i][1] *= g;
    }
    fx_block_out(b, y);
}

const ps_fx_desc ps_fx_loop_roll = {
    "Loop roll", PS_FX_PERFORMANCE, 0, 0, 1, sizeof(loop_roll), LINE_FRAMES,
    loop_roll_init, fx_set, loop_roll_process};

/* --- Gate stutter: length, gate, beats ----------------------------------------- */

/* On the beats of the bar that K3 picks, the first piece of the beat repeats
 * until the beat is over. Length: 1/2, 1/3, 1/4 (at 0.5), 1/6, 1/8 beat. Gate:
 * how much of each piece is let through, 0.1 to 1; at the top the gate stays
 * open. Beats: none, 4, 2 and 4 (at 0.5), 2 to 4, all. */
static const fx_note stutter_lengths[5] = {{1, 2}, {1, 3}, {1, 4}, {1, 6}, {1, 8}};
static const uint8_t stutter_beats[5] = {0x0, 0x8, 0xA, 0xE, 0xF};

typedef struct {
    perf b;
    roll r;
    float gate;
} gate_stutter;

static void gate_stutter_init(void *state, ps_q27 *delay) {
    gate_stutter *s = state;
    perf_init(s, sizeof *s, delay);
    s->gate = 1.0f;
}

static void gate_stutter_process(void *state, ps_block *b,
                                 const ps_fx_ctx *ctx) {
    gate_stutter *s = state;
    perf_block(&s->b, ctx);
    const fx_clock *c = &s->b.clock;
    const float *v = s->b.p.cur;
    uint64_t length = fx_note_fit(FX_NOTE_AT(stutter_lengths, v[0]), c, LINE_MOST);
    uint32_t beats = stutter_beats[fx_step_index(v[2], 5)];
    float open = 0.1f + 0.9f * v[1];
    uint32_t most = open > 0.98f ? 0xFFFFFFFFu
                                 : fx_whole(open * (float)(uint32_t)(length / c->step));
    fx_frame x[PS_BLOCK], y[PS_BLOCK];
    fx_block_in(b, x);
    for (int i = 0; i < PS_BLOCK;) {
        uint64_t beat;
        uint32_t since;
        (void)fx_grid(c, i, FX_BEAT, &beat);
        bool on = (beats >> (beat & 3u)) & 1u;
        int n = roll_part(&s->b, &s->r, i, FX_BEAT, length, on, &x[i], &y[i],
                          &since);
        for (int k = i; k < i + n; k++, since++) {
            /* 1 ms from open to shut */
            float to = on && since >= most ? -1.0f / 48.0f : 1.0f / 48.0f;
            s->gate = fx_clamp(s->gate + to, 0.0f, 1.0f);
            y[k][0] *= s->gate;
            y[k][1] *= s->gate;
        }
        i += n;
    }
    fx_block_out(b, y);
}

const ps_fx_desc ps_fx_gate_stutter = {
    "Gate stutter", PS_FX_PERFORMANCE, 0, 0, 1, sizeof(gate_stutter),
    LINE_FRAMES, gate_stutter_init, fx_set, gate_stutter_process};

/* --- Scatter: pattern, amount, step --------------------------------------------- */

/* Eight steps go round. Each may play, in place of the live signal, the last
 * step or the one before it again, forward, backward, at half speed or only
 * its first half twice. Pattern: one of 8. Amount: how many of the steps do so,
 * 0 to 8, always in the same order. Step: 3/4, 1/2, 1/4 (at 0.5), 1/6, 1/8 beat;
 * the memory holds three. */
typedef enum { AGAIN, BEFORE, BACK, HALF, TWICE } scatter_kind;

static const uint8_t scatter_patterns[8][8] = {
    {AGAIN, AGAIN, AGAIN, AGAIN, AGAIN, AGAIN, AGAIN, AGAIN},
    {BACK, AGAIN, BACK, AGAIN, BACK, AGAIN, BACK, AGAIN},
    {TWICE, AGAIN, TWICE, BEFORE, TWICE, AGAIN, TWICE, BEFORE},
    {BEFORE, BACK, AGAIN, TWICE, BACK, BEFORE, TWICE, AGAIN},
    {AGAIN, TWICE, BACK, HALF, AGAIN, TWICE, BACK, HALF}, /* at 0.5 */
    {HALF, AGAIN, HALF, TWICE, HALF, AGAIN, HALF, TWICE},
    {BACK, BACK, BACK, BACK, BACK, BACK, BACK, BACK},
    {BACK, HALF, TWICE, HALF, BACK, HALF, TWICE, HALF},
};
/* A step is altered when the amount is above its number here. */
static const uint8_t scatter_order[8] = {7, 3, 5, 1, 6, 2, 4, 0};
static const fx_note scatter_steps[5] = {{3, 4}, {1, 2}, {1, 4}, {1, 6}, {1, 8}};

typedef struct {
    perf b;
} scatter;

static void scatter_init(void *state, ps_q27 *delay) {
    perf_init(state, sizeof(scatter), delay);
}

static void scatter_process(void *state, ps_block *b, const ps_fx_ctx *ctx) {
    perf *s = state;
    perf_block(s, ctx);
    const fx_clock *c = &s->clock;
    const uint8_t *pattern = scatter_patterns[fx_step_index(s->p.cur[0], 8)];
    int amount = (int)(8.0f * s->p.cur[1] + 0.5f);
    uint64_t half = fx_note_fit(FX_NOTE_AT(scatter_steps, s->p.cur[2]), c,
                                LINE_MOST / 3) / 2;
    uint32_t half_frames = (uint32_t)((half + c->step / 2) / c->step);
    fx_frame x[PS_BLOCK], y[PS_BLOCK];
    fx_block_in(b, x);
    for (int i = 0; i < PS_BLOCK;) {
        uint64_t k;
        uint64_t p = fx_grid(c, i, half, &k);
        uint32_t next = fx_grid_next(c, p, half);
        uint32_t since = fx_grid_since(c, p), in_half = since;
        since += k & 1u ? half_frames : 0u; /* since the step began */
        uint32_t step = (uint32_t)(k >> 1), start = s->line.now - since;
        int kind = pattern[step & 7u];
        uint32_t id = 2u * step + 1u, frame = start - 2u * half_frames + since;
        float rate = 1.0f;
        if (kind == BEFORE) {
            frame -= 2u * half_frames;
        } else if (kind == BACK) {
            frame = start - 1u - since;
            rate = -1.0f;
        } else if (kind == HALF) {
            frame = start - 2u * half_frames + since / 2u;
            rate = 0.5f;
        } else if (kind == TWICE) {
            id = 2u * (uint32_t)k + 1u + 0x80000000u;
            frame = start - 2u * half_frames + in_half;
        }
        uint32_t need = since + (kind == BEFORE ? 4u : 2u) * half_frames;
        bool live = scatter_order[step & 7u] >= amount || s->line.filled < need;
        voice_to(&s->v, live ? 0u : id, frame, rate);
        int n = voice_part(&s->v, i, next);
        fx_long_write(&s->line, &x[i], n);
        voice_play(&s->line, &s->v, &x[i], s->v.now.rate, 1.0f, &y[i], n);
        i += n;
    }
    fx_block_out(b, y);
}

const ps_fx_desc ps_fx_scatter = {
    "Scatter", PS_FX_PERFORMANCE, 0, 0, 1, sizeof(scatter), LINE_FRAMES,
    scatter_init, fx_set, scatter_process};

/* --- Tape stop: time, every, start ----------------------------------------------- */

/* The tape slows down to a halt that falls on a line of the song's grid, every
 * so many beats, and there the live signal is back. Time: 1/4, 1/2, 1 (at 0.5),
 * 2, 4 beats, at most three quarters of the cycle. Every: 1, 2, 4 (at 0.5), 8
 * beats, or hold: at the top the tape stops at once and stands until the knob
 * is turned down. Start: after the halt the tape takes this long to come up to
 * speed again, 0 to 1 beat but no longer than there is until the next stop; it
 * plays what comes in from then on, and ends late by half that time, from
 * where it fades to the live signal. */
static const fx_note stop_times[5] = {{1, 4}, {1, 2}, {1, 1}, {2, 1}, {4, 1}};

enum { LIVE, STOPPING, STARTING };

typedef struct {
    perf b;
    int phase;
    uint32_t age, length; /* of the phase, frames */
    uint32_t turn;        /* numbers the phases */
    float speed;          /* back spin only */
    fx_svf lp[2][2];
} stopper;

static void stopper_init(void *state, ps_q27 *delay) {
    perf_init(state, sizeof(stopper), delay);
}

/* Cycle and stop of K2 and K1, on the grid. */
typedef struct {
    uint64_t cycle, stop; /* cycle 0: hold */
} stop_plan;

static stop_plan stop_make(const fx_clock *c, fx_note time, float every,
                           uint32_t most) {
    stop_plan g;
    int zone = fx_step_index(every, 5);
    g.cycle = zone < 4 ? FX_BEAT << zone : 0;
    g.stop = fx_note_fit(time, c, most);
    if (g.cycle && g.stop > g.cycle / 4 * 3) {
        g.stop = g.cycle / 4 * 3;
    }
    return g;
}

/* Whether the stop is on at frame i; *next gets the frames until that changes
 * and *length those it has left. */
static bool stop_at(const fx_clock *c, const stop_plan *g, int i, uint32_t *next,
                    uint32_t *length) {
    if (!g->cycle) {
        *next = PS_BLOCK;
        *length = (uint32_t)(g->stop / c->step);
        return true;
    }
    uint64_t p = fx_grid(c, i, g->cycle, NULL), from = g->cycle - g->stop;
    *length = fx_grid_next(c, p, g->cycle);
    *next = p < from ? fx_grid_next(c, p, from) : *length;
    return p >= from;
}

static void stopper_phase(stopper *s, int phase, uint32_t length, float rate) {
    s->phase = phase;
    s->age = 0;
    s->length = length;
    s->turn++;
    voice_to(&s->b.v, phase == LIVE ? 0u : 2u * s->turn + 1u,
             s->b.line.now - HEAD_NEAR, rate);
}

static void tape_stop_process(void *state, ps_block *b, const ps_fx_ctx *ctx) {
    stopper *s = state;
    perf_block(&s->b, ctx);
    const fx_clock *c = &s->b.clock;
    const float *v = s->b.p.cur;
    /* The head falls back by half the time. */
    stop_plan g = stop_make(c, FX_NOTE_AT(stop_times, v[0]), v[1], 2 * LINE_MOST);
    uint64_t start = (uint64_t)(uint32_t)(v[2] * 1024.0f) * (FX_BEAT / 1024);
    if (g.cycle && start > g.cycle - g.stop) {
        start = g.cycle - g.stop;
    }
    uint32_t start_frames = (uint32_t)(start / c->step);
    fx_frame x[PS_BLOCK], y[PS_BLOCK];
    fx_block_in(b, x);
    for (int i = 0; i < PS_BLOCK;) {
        uint32_t next, length;
        bool stop = stop_at(c, &g, i, &next, &length);
        if (s->b.v.left == 0) {
            if (stop && s->phase != STOPPING) {
                stopper_phase(s, STOPPING, length, 1.0f);
            } else if (!stop && s->phase == STOPPING && start_frames >= FADE) {
                stopper_phase(s, STARTING, start_frames, 0.0f);
            } else if (!stop && (s->phase == STOPPING ||
                                 (s->phase == STARTING && s->age >= s->length))) {
                stopper_phase(s, LIVE, 0, 0.0f);
            }
        }
        if (s->phase != LIVE && s->age < s->length && s->length - s->age < next) {
            next = s->length - s->age;
        }
        int n = voice_part(&s->b.v, i, next);
        s->age += s->age < s->length ? (uint32_t)n : 0u;
        fx_long_write(&s->b.line, &x[i], n);
        float rate = s->age < s->length ? (float)s->age / (float)s->length : 1.0f;
        rate = s->phase == STOPPING ? 1.0f - rate : rate;
        /* Below an eighth of the speed the sound fades. */
        voice_play(&s->b.line, &s->b.v, &x[i], rate, fx_clamp(8.0f * rate, 0.0f, 1.0f),
                   &y[i], n);
        i += n;
    }
    fx_block_out(b, y);
}

const ps_fx_desc ps_fx_tape_stop = {
    "Tape stop", PS_FX_PERFORMANCE, 0, 0, 1, sizeof(stopper), LINE_FRAMES,
    stopper_init, fx_set, tape_stop_process};

/* --- Back spin: length, every, speed ---------------------------------------------- */

/* The record is pulled back: it runs backwards from the present, at first at
 * the speed K3 and then slower, down to a quarter of that, and at the line the
 * live signal is back. Length: 1/4, 1/3, 1/2 (at 0.5), 3/4, 1 beat, at most
 * three quarters of the cycle. Every: 1, 2, 4 (at 0.5), 8 beats, or hold: spins
 * back at once and stays silent until the knob is turned down. Speed: 1 to 4,
 * or as much as the memory holds and has taken in; with less than it takes at
 * speed 1, the live signal goes on. What the speed would alias is taken off. */
static const fx_note spin_lengths[5] = {{1, 4}, {1, 3}, {1, 2}, {3, 4}, {1, 1}};
#define SPIN_MEAN 0.625f /* mean speed against the first */
#define SPIN_SPARE 512

static void back_spin_process(void *state, ps_block *b, const ps_fx_ctx *ctx) {
    stopper *s = state;
    perf_block(&s->b, ctx);
    const fx_clock *c = &s->b.clock;
    const float *v = s->b.p.cur;
    /* Going back and recording go apart: 1.625 lengths must fit. */
    stop_plan g = stop_make(c, FX_NOTE_AT(spin_lengths, v[0]), v[1], 39000);
    float speed = 1.0f + 3.0f * v[2];
    float cut = fx_svf_g(20000.0f / speed);
    fx_svf_coef c1 = fx_svf_make(cut, 1.8477591f);
    fx_svf_coef c2 = fx_svf_make(cut, 0.76536686f);
    fx_frame x[PS_BLOCK], w[PS_BLOCK], y[PS_BLOCK];
    fx_block_in(b, x);
    for (int i = 0; i < PS_BLOCK; i++) {
        for (int ch = 0; ch < 2; ch++) {
            float low;
            fx_svf_run(&s->lp[ch][0], &c1, x[i][ch], &low);
            fx_svf_run(&s->lp[ch][1], &c2, low, &w[i][ch]);
        }
    }
    for (int i = 0; i < PS_BLOCK;) {
        uint32_t next, length;
        bool stop = stop_at(c, &g, i, &next, &length);
        if (s->b.v.left == 0) {
            float path = SPIN_MEAN * (float)length;
            float room = fminf((float)s->b.line.filled,
                               (float)(LINE_FRAMES - length)) - SPIN_SPARE;
            if (stop && s->phase != STOPPING && room > path) {
                s->speed = fminf(speed, room / path);
                stopper_phase(s, STOPPING, length, -s->speed);
            } else if (!stop && s->phase == STOPPING) {
                stopper_phase(s, LIVE, 0, 0.0f);
            }
        }
        if (s->phase != LIVE && s->age < s->length && s->length - s->age < next) {
            next = s->length - s->age;
        }
        int n = voice_part(&s->b.v, i, next);
        s->age += s->age < s->length ? (uint32_t)n : 0u;
        fx_long_write(&s->b.line, &w[i], n);
        float left = s->age < s->length ? (float)(s->length - s->age) : 0.0f;
        float rate = -s->speed;
        if (s->phase == STOPPING) {
            rate *= 0.25f + 0.75f * left / (float)s->length;
        }
        voice_play(&s->b.line, &s->b.v, &x[i], rate,
                   fx_clamp(left * (1.0f / FADE), 0.0f, 1.0f), &y[i], n);
        i += n;
    }
    fx_block_out(b, y);
}

const ps_fx_desc ps_fx_back_spin = {
    "Back spin", PS_FX_PERFORMANCE, 0, 0, 1, sizeof(stopper), LINE_FRAMES,
    stopper_init, fx_set, back_spin_process};

/* --- Downer: cycle, depth, curve --------------------------------------------------- */

/* The pitch falls all through the cycle and is back at the start of the next.
 * Cycle: 1/4, 1/2, 1 (at 0.5), 2, 4 beats. Depth: 0 to 18 semitones, 9 at 0.5.
 * Curve: at 0.5 it falls evenly; towards 0 later and later, towards 1 sooner.
 * The head falls back by at most 0.65 of a cycle. */
#define DOWNER_MOST 98000

typedef struct {
    perf b;
} downer;

static void downer_init(void *state, ps_q27 *delay) {
    perf_init(state, sizeof(downer), delay);
}

/* The speed when t of the cycle, 0..1, is over. */
static float downer_rate(float t, float octaves, float curve) {
    float late = t * t * t, u = 1.0f - t, soon = 1.0f - u * u * u;
    float shape = curve < 0.5f ? late + 2.0f * curve * (t - late)
                               : t + (2.0f * curve - 1.0f) * (soon - t);
    return fx_exp2(-octaves * shape);
}

static void downer_process(void *state, ps_block *b, const ps_fx_ctx *ctx) {
    perf *s = state;
    perf_block(s, ctx);
    const fx_clock *c = &s->clock;
    uint64_t cycle = fx_note_fit(FX_NOTE_AT(stop_times, s->p.cur[0]), c, DOWNER_MOST);
    float octaves = 1.5f * s->p.cur[1], whole = (float)(uint32_t)(cycle / c->step);
    fx_frame x[PS_BLOCK], y[PS_BLOCK];
    fx_block_in(b, x);
    for (int i = 0; i < PS_BLOCK;) {
        uint64_t k;
        uint64_t p = fx_grid(c, i, cycle, &k);
        uint32_t since = fx_grid_since(c, p);
        voice_to(&s->v, octaves > 0.0f ? 2u * (uint32_t)k + 1u : 0u,
                 s->line.now - HEAD_NEAR, 1.0f);
        int n = voice_part(&s->v, i, fx_grid_next(c, p, cycle));
        fx_long_write(&s->line, &x[i], n);
        float t = fx_clamp((float)(since + (uint32_t)n) / whole, 0.0f, 1.0f);
        voice_play(&s->line, &s->v, &x[i],
                   downer_rate(t, octaves, s->p.cur[2]), 1.0f, &y[i], n);
        i += n;
    }
    fx_block_out(b, y);
}

const ps_fx_desc ps_fx_downer = {
    "Downer", PS_FX_PERFORMANCE, 0, 0, 1, sizeof(downer), LINE_FRAMES,
    downer_init, fx_set, downer_process};
