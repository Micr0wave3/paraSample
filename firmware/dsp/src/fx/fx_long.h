#ifndef PS_FX_LONG_H
#define PS_FX_LONG_H

/* Long memory and musical time, shared by the delays, reverbs, the pitch
 * shifter and the performance effects. Private to src/fx.
 *
 * On the device a long line lies in the external PSRAM, which is quick for a
 * run of consecutive words and slow for single ones. So every access goes
 * through the four functions marked "external" below: they move runs, at most
 * a block's worth or so at a time, between the line and buffers on the stack,
 * and all other work is done on those buffers. */

#include "fx_util.h"

/* Work on integers and external traffic, counted by test_fx_ops.c, which
 * defines these; the arithmetic on floats is counted there by itself. */
#ifndef FX_OPS
#define FX_OPS(n) ((void)0)
#define FX_EXTERNAL(words) ((void)0)
#endif

typedef float fx_frame[2]; /* left, right */

#define FX_Q27_INV 7.4505806e-9f /* 1 / PS_Q27_ONE */

/* --- Long line ------------------------------------------------------------- */

/* Stereo, a power of two frames long. Frame number t since init lies at
 * t & mask; `now` is the number of the next frame to be written. */
typedef struct {
    ps_q27 *mem;
    uint32_t mask, now;
    uint32_t filled; /* unbroken frames before `now`, at most the size */
} fx_long;

static inline void fx_long_init(fx_long *m, ps_q27 *mem, uint32_t frames) {
    m->mem = mem;
    m->mask = frames - 1;
    m->now = m->filled = 0;
    memset(mem, 0, (size_t)frames * 2 * sizeof *mem);
}

/* External. Appends n frames. */
static inline void fx_long_write(fx_long *m, fx_frame *x, int n) {
    int i = 0;
    while (i < n) {
        uint32_t at = (m->now + (uint32_t)i) & m->mask;
        int run = (int)(m->mask + 1 - at);
        run = run < n - i ? run : n - i;
        FX_EXTERNAL(2 * run);
        ps_q27 *to = &m->mem[2 * at];
        for (int k = 0; k < run; k++, i++) {
            to[2 * k] = fx_store(x[i][0]);
            to[2 * k + 1] = fx_store(x[i][1]);
        }
    }
    m->now += (uint32_t)n;
    m->filled += (uint32_t)n;
    if (m->filled > m->mask + 1) {
        m->filled = m->mask + 1;
    }
}

/* External. Copies the n frames from number `from` on. */
static inline void fx_long_read(const fx_long *m, uint32_t from, fx_frame *x,
                                int n) {
    int i = 0;
    while (i < n) {
        uint32_t at = (from + (uint32_t)i) & m->mask;
        int run = (int)(m->mask + 1 - at);
        run = run < n - i ? run : n - i;
        FX_EXTERNAL(2 * run);
        const ps_q27 *p = &m->mem[2 * at];
        for (int k = 0; k < run; k++, i++) {
            x[i][0] = (float)p[2 * k] * FX_Q27_INV;
            x[i][1] = (float)p[2 * k + 1] * FX_Q27_INV;
        }
    }
}

static inline int fx_floor(float x) {
    int i = (int)x;
    return (float)i > x ? i - 1 : i;
}

/* A playback position between frames, 0 <= part < 1. */
typedef struct {
    uint32_t frame;
    float part;
} fx_head;

/* Fastest playback, and the frames a block can then span. */
#define FX_HEAD_MOST 4
#define FX_HEAD_SPAN (FX_HEAD_MOST * PS_BLOCK + 6)

/* Plays n frames (at most a block) from the head, which moves by `rate` a
 * frame; the rate itself changes by `bend` a frame and must keep its sign.
 * Between frames through four of them (Catmull-Rom), so the head must stay
 * two frames behind the last one written. At a whole position and a rate of
 * exactly 1 or -1 the frames come out unchanged. */
static inline void fx_head_play(const fx_long *m, fx_head *h, float rate,
                                float bend, fx_frame *out, int n) {
    if (h->part == 0.0f && bend == 0.0f && rate == 1.0f) {
        fx_long_read(m, h->frame, out, n);
        h->frame += (uint32_t)n;
        return;
    }
    fx_frame x[FX_HEAD_SPAN];
    if (h->part == 0.0f && bend == 0.0f && rate == -1.0f) {
        fx_long_read(m, h->frame - (uint32_t)(n - 1), x, n);
        for (int i = 0; i < n; i++) {
            out[i][0] = x[n - 1 - i][0];
            out[i][1] = x[n - 1 - i][1];
        }
        h->frame -= (uint32_t)n;
        return;
    }
    float at[PS_BLOCK], p = h->part;
    for (int i = 0; i < n; i++) {
        at[i] = p;
        p += rate;
        rate += bend;
    }
    /* Positions count from `low`, so that all are positive. */
    int low = fx_floor(at[0] < at[n - 1] ? at[0] : at[n - 1]) - 1;
    int count = fx_floor(at[0] < at[n - 1] ? at[n - 1] : at[0]) + 4 - low;
    count = count < FX_HEAD_SPAN ? count : FX_HEAD_SPAN;
    fx_long_read(m, h->frame + (uint32_t)low, x, count);
    for (int i = 0; i < n; i++) {
        float q = at[i] - (float)low;
        int k = (int)q;
        float f = q - (float)k;
        const fx_frame *s = &x[k - 1];
        for (int ch = 0; ch < 2; ch++) {
            float c1 = 0.5f * (s[2][ch] - s[0][ch]);
            float c2 = s[0][ch] - 2.5f * s[1][ch] + 2.0f * s[2][ch] -
                       0.5f * s[3][ch];
            float c3 = 0.5f * (s[3][ch] - s[0][ch]) +
                       1.5f * (s[1][ch] - s[2][ch]);
            out[i][ch] = s[1][ch] + f * (c1 + f * (c2 + f * c3));
        }
    }
    int whole = fx_floor(p);
    h->frame += (uint32_t)whole;
    h->part = fx_clamp(p - (float)whole, 0.0f, 0.99999994f);
}

/* --- Note lengths ----------------------------------------------------------- */

/* A note length in beats, as a fraction, so that triplets meet the beat. */
typedef struct {
    uint8_t num, den;
} fx_note;

/* Its length in frames, not rounded, halved until it is `most` or less. */
static inline float fx_note_frames(fx_note n, float bpm, float most) {
    float frames = 60.0f * FX_FS * (float)n.num / ((float)n.den * bpm);
    while (frames > most) {
        frames *= 0.5f;
    }
    return frames;
}

/* A whole number of frames from the length above. */
static inline uint32_t fx_whole(float frames) {
    return (uint32_t)(frames + 0.5f);
}

/* The note a knob at v picks out of a table, slow steps at the top. */
#define FX_NOTE_AT(table, v) \
    ((table)[fx_step_index((v), (int)(sizeof(table) / sizeof((table)[0])))])

/* --- Delay tap -------------------------------------------------------------- */

/* One delay time, a whole number of frames and at least a block. When it
 * changes, the old tap fades out as the new one fades in over FX_TAP_FADE, so
 * nothing clicks and the pitch stays; a change during a fade waits for its
 * end. */
#define FX_TAP_FADE 960 /* 20 ms */

typedef struct {
    uint32_t back, old;
    int left; /* frames of the fade still to come */
} fx_tap;

static inline void fx_tap_to(fx_tap *t, uint32_t back, bool snap) {
    if (snap) {
        t->back = back;
        t->left = 0;
    } else if (t->left == 0 && back != t->back) {
        t->old = t->back;
        t->back = back;
        t->left = FX_TAP_FADE;
    }
}

/* The block that is `back` frames older than the one about to be written. */
static inline void fx_tap_read(const fx_long *m, fx_tap *t, fx_frame *y) {
    fx_long_read(m, m->now - t->back, y, PS_BLOCK);
    if (t->left > 0) {
        fx_frame o[PS_BLOCK];
        fx_long_read(m, m->now - t->old, o, PS_BLOCK);
        float w = (float)t->left * (1.0f / FX_TAP_FADE);
        for (int i = 0; i < PS_BLOCK; i++) {
            w -= 1.0f / FX_TAP_FADE;
            y[i][0] += w * (o[i][0] - y[i][0]);
            y[i][1] += w * (o[i][1] - y[i][1]);
        }
        t->left -= PS_BLOCK;
    }
}

/* --- Loops ------------------------------------------------------------------ */

/* Limits what goes round a loop: untouched up to +6 dBFS, never over +12. */
static inline float fx_loop_limit(float x) {
    if (fabsf(x) <= 2.0f) {
        return x;
    }
    return x > 0.0f ? 4.0f - 4.0f / x : -4.0f - 4.0f / x;
}

/* The mix knob of the delays, reverbs and pitch effects: up to 0.5 the wet
 * signal comes in, 6 dB down at 0.5, beside the untouched dry one; from there
 * on it goes on to full level while the dry one goes away. */
typedef struct {
    fx_ramp dry, wet;
} fx_mix;

static inline void fx_mix_to(fx_mix *m, float v, float gain, bool snap) {
    fx_ramp_to(&m->dry, fx_clamp(2.0f - 2.0f * v, 0.0f, 1.0f), snap);
    fx_ramp_to(&m->wet, v * gain, snap);
}

static inline void fx_block_in(const ps_block *b, fx_frame *x) {
    for (int i = 0; i < PS_BLOCK; i++) {
        x[i][0] = (float)b->l[i] * FX_Q27_INV;
        x[i][1] = (float)b->r[i] * FX_Q27_INV;
    }
}

static inline void fx_block_out(ps_block *b, fx_frame *x) {
    for (int i = 0; i < PS_BLOCK; i++) {
        b->l[i] = fx_out(x[i][0]);
        b->r[i] = fx_out(x[i][1]);
    }
}

/* Mixes x (dry) and y (wet) into the block. */
static inline void fx_mix_out(fx_mix *m, ps_block *b, fx_frame *x,
                              fx_frame *y) {
    for (int i = 0; i < PS_BLOCK; i++) {
        float dry = fx_next(&m->dry), wet = fx_next(&m->wet);
        b->l[i] = fx_out(dry * x[i][0] + wet * y[i][0]);
        b->r[i] = fx_out(dry * x[i][1] + wet * y[i][1]);
    }
}

/* --- Song clock ------------------------------------------------------------- */

/* The position in beats as a 64-bit number with 40 bits of fraction: that of
 * the song while it runs, and going on by itself while it does not. Unless the
 * song jumps, each block goes on exactly where the last one ended, so that
 * every line of a grid is met once; where the song is up to a millisecond
 * away, a clock or its rounding being what they are, a thirty-second of that is
 * made up in each block. */
#define FX_BEAT ((uint64_t)1 << 40)

typedef struct {
    uint64_t pos;  /* at the first frame of the block */
    uint64_t next; /* expected at the first frame of the next one */
    uint32_t step; /* per frame, in this block */
    uint32_t tempo; /* per frame, by the tempo alone: for lengths */
    bool jumped;   /* the song has moved by more than a millisecond */
} fx_clock;

static inline void fx_clock_block(fx_clock *c, const ps_fx_ctx *ctx,
                                  bool first) {
    c->tempo = (uint32_t)(fx_bpm(ctx) * 381774.87f); /* 2^40 / 60 / PS_FS */
    c->step = c->tempo;
    c->pos = c->next;
    c->jumped = false;
    if (ctx->running) {
        float f = ctx->beat_frac; /* 1.0 counts: see fx_song_phase */
        if (!(f >= 0.0f && f <= 1.0f)) {
            f = 0.0f;
        }
        uint64_t to = ((uint64_t)ctx->beat << 40) +
                      ((uint64_t)(uint32_t)(f * 16777216.0f) << 16);
        int64_t off = (int64_t)(to - c->pos);
        int64_t most = (int64_t)c->tempo * (PS_FS / 1000);
        if (first || off > most || off < -most) {
            c->jumped = !first;
            c->pos = to;
        } else {
            c->step = (uint32_t)((int64_t)c->tempo + off / (32 * PS_BLOCK));
        }
    }
    c->next = c->pos + (uint64_t)c->step * PS_BLOCK;
    FX_OPS(20);
}

/* The clock as it will be some frames from now, if the tempo stays. */
static inline fx_clock fx_clock_ahead(const fx_clock *c, uint32_t frames) {
    fx_clock a = *c;
    a.pos += (uint64_t)c->tempo * frames;
    FX_OPS(4);
    return a;
}

static inline uint64_t fx_note_beats(fx_note n) {
    return ((uint64_t)n.num * FX_BEAT) / n.den;
}

/* The note's length in beats, halved until it takes `most` frames or less. */
static inline uint64_t fx_note_fit(fx_note n, const fx_clock *c,
                                   uint32_t most) {
    uint64_t length = fx_note_beats(n);
    while (length > (uint64_t)c->tempo * most) {
        length >>= 1;
    }
    FX_OPS(10);
    return length;
}

/* A stretch of beats in frames, rounded down. */
static inline uint32_t fx_beats_frames(const fx_clock *c, uint64_t beats) {
    FX_OPS(10);
    return (uint32_t)(beats / c->tempo);
}

/* Where frame i of the block lies in a grid of `length`: beats since the last
 * line, which is taken to be on the frame nearest to it. *index, if not NULL,
 * gets the number of that line. */
static inline uint64_t fx_grid(const fx_clock *c, int i, uint64_t length,
                               uint64_t *index) {
    uint64_t p = c->pos + (uint64_t)c->step * (uint64_t)i + c->step / 2;
    FX_OPS(20);
    if (index) {
        *index = p / length;
    }
    return p % length;
}

/* Frames from frame i to the next line, at least 1, when `since` beats have
 * gone by since the last; exact if the line lies in this block. */
static inline uint32_t fx_grid_next(const fx_clock *c, uint64_t since,
                                    uint64_t length) {
    FX_OPS(10);
    return (uint32_t)((length - since + c->step - 1) / c->step);
}



#endif
