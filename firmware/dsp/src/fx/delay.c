/* Delays. K1 is always the time, or the rhythm, as a note length at the
 * tempo; K3 is the mix, except in the time-control delay. Where a time does
 * not fit the memory at a slow tempo it is halved until it does. All feed back
 * through a DC blocker and fx_loop_limit, with a gain below 1. */
#include "fx_long.h"

#define DELAY_FRAMES 65536u              /* 1.37 s, 512 KB */
#define DELAY_MOST (DELAY_FRAMES - 512u) /* longest delay time */

/* Feedback knob, all delays: 0 to 0.9. */
#define FEEDBACK 0.9f

/* Times of the delays: two beats fit from 89 bpm. */
static const fx_note times[9] = {{1, 8}, {1, 4}, {1, 3}, {1, 2}, {3, 4},
                                 {1, 1}, {4, 3}, {3, 2}, {2, 1}};

typedef struct {
    fx_params p;
    fx_long line;
    fx_ramp fb;
    fx_mix mix;
    fx_dc dc[2];
} delay_base;

static void base_init(delay_base *s, size_t bytes, ps_q27 *delay) {
    memset(s, 0, bytes);
    fx_params_init(&s->p);
    fx_long_init(&s->line, delay, DELAY_FRAMES);
}

/* Feeds y back into the line under the input x. */
static void feed(delay_base *s, fx_frame *x, fx_frame *y, int n) {
    fx_frame w[PS_BLOCK];
    for (int i = 0; i < n; i++) {
        float fb = fx_next(&s->fb);
        for (int ch = 0; ch < 2; ch++) {
            w[i][ch] = fx_loop_limit(x[i][ch] +
                                     fb * fx_dcblock(&s->dc[ch], y[i][ch]));
        }
    }
    fx_long_write(&s->line, w, n);
}

/* --- Sync delay: time, feedback, mix --------------------------------------- */

typedef struct {
    delay_base d;
    fx_tap tap;
} sync_delay;

static void sync_init(void *state, ps_q27 *delay) {
    base_init(state, sizeof(sync_delay), delay);
}

static void sync_process(void *state, ps_block *b, const ps_fx_ctx *ctx) {
    sync_delay *s = state;
    delay_base *d = &s->d;
    bool first = fx_smooth(&d->p);
    fx_note n = FX_NOTE_AT(times, d->p.cur[0]);
    fx_tap_to(&s->tap, fx_whole(fx_note_frames(n, fx_bpm(ctx), DELAY_MOST)),
              first);
    fx_ramp_to(&d->fb, FEEDBACK * d->p.cur[1], first);
    fx_mix_to(&d->mix, d->p.cur[2], 1.0f, first);
    fx_frame x[PS_BLOCK], y[PS_BLOCK];
    fx_block_in(b, x);
    fx_tap_read(&d->line, &s->tap, y);
    feed(d, x, y, PS_BLOCK);
    fx_mix_out(&d->mix, b, x, y);
}

const ps_fx_desc ps_fx_sync_delay = {
    "Sync delay", PS_FX_DELAY, 0, 1, 1, sizeof(sync_delay), DELAY_FRAMES,
    sync_init, fx_set, sync_process};

/* --- Tape echo: time, feedback, mix ---------------------------------------- */

/* One playback head on a tape whose speed cannot change at once: when the
 * time changes the head glides to it and the pitch bends on the way, by at
 * most an octave up or a third of the frequency down. Each pass loses some top
 * and bottom end (two poles at 6 kHz, one at 80 Hz) and is saturated: 1 %
 * third harmonic at full scale, never over +6 dBFS. Wow (0.6 Hz, 12 frames)
 * and flutter (7 Hz, 1 frame) move the time around its centre by up to
 * 0.3 ms, which bends the pitch by up to 3 cents.
 *
 * Above 0.9 of the knob the feedback goes on to 1.15, and from about 0.95 on
 * more comes back than was lost: the echo runs by itself. What is fed back is
 * then saturated once more, at a low level, so that the loop settles below
 * -6 dBFS and leaves room for what is played on top. */
#define TAPE_OWN 0.9f  /* of the knob; the feedback there is 0.9 too */
#define TAPE_MOST 0.4f /* what is fed back then */
typedef struct {
    delay_base d;
    fx_ramp own; /* how much of the second saturation, 0..1 */
    fx_head head;
    float back, speed; /* centre of the delay, and frames it moves per frame */
    uint32_t wow, flutter;
    float lp[2][2], hp[2];
    float lp_a, hp_a;
} tape_echo;

static void tape_init(void *state, ps_q27 *delay) {
    tape_echo *s = state;
    base_init(&s->d, sizeof *s, delay);
    s->lp_a = fx_onepole_a(6000.0f);
    s->hp_a = fx_onepole_a(80.0f);
}

static void tape_process(void *state, ps_block *b, const ps_fx_ctx *ctx) {
    tape_echo *s = state;
    delay_base *d = &s->d;
    bool first = fx_smooth(&d->p);
    float over = fmaxf(d->p.cur[1] - TAPE_OWN, 0.0f);
    fx_ramp_to(&d->fb, d->p.cur[1] + 1.5f * over, first);
    fx_ramp_to(&s->own, fminf(25.0f * over, 1.0f), first);
    fx_mix_to(&d->mix, d->p.cur[2], 1.0f, first);

    float to = fx_note_frames(FX_NOTE_AT(times, d->p.cur[0]), fx_bpm(ctx),
                              DELAY_MOST);
    if (first) {
        s->back = to;
        s->head.frame = d->line.now - fx_whole(to);
    }
    /* Towards the new time within about 100 ms, but no faster than the pitch
     * limits allow; the speed itself changes over some milliseconds. */
    float speed = fx_clamp((to - s->back) * (1.0f / 4800.0f), -1.0f, 0.33f);
    s->speed += 0.15f * (speed - s->speed);
    if (fabsf(to - s->back) < 0.02f && fabsf(s->speed) < 1e-3f) {
        s->back = to;
        s->speed = 0.0f;
    }
    s->back = fx_clamp(s->back + s->speed * PS_BLOCK, 256.0f, DELAY_MOST);
    s->wow += fx_phase_step(0.6f) * PS_BLOCK;
    s->flutter += fx_phase_step(7.0f) * PS_BLOCK;
    float end = s->back + 12.0f * fx_sin(s->wow) + fx_sin(s->flutter);
    /* The delay now, and the rate that makes it `end` a block later. */
    float at = (float)(d->line.now - s->head.frame) - s->head.part;
    float rate = fx_clamp(1.0f - (end - at) * (1.0f / PS_BLOCK), 0.5f, 2.2f);

    fx_frame x[PS_BLOCK], y[PS_BLOCK], w[PS_BLOCK];
    fx_block_in(b, x);
    fx_head_play(&d->line, &s->head, rate, 0.0f, y, PS_BLOCK);
    for (int i = 0; i < PS_BLOCK; i++) {
        float fb = fx_next(&d->fb), own = fx_next(&s->own);
        for (int ch = 0; ch < 2; ch++) {
            float v = fx_lp(&s->lp[ch][0], s->lp_a, y[i][ch]);
            v = fx_lp(&s->lp[ch][1], s->lp_a, v);
            v -= fx_lp(&s->hp[ch], s->hp_a, v);
            y[i][ch] = v;
            v *= fb;
            v += own * (TAPE_MOST * fx_soft(v * (1.0f / (1.5f * TAPE_MOST))) - v);
            w[i][ch] = 2.0f * fx_soft((x[i][ch] + v) * (1.0f / 3.0f));
        }
    }
    fx_long_write(&d->line, w, PS_BLOCK);
    fx_mix_out(&d->mix, b, x, y);
}

const ps_fx_desc ps_fx_tape_echo = {
    "Tape echo", PS_FX_DELAY, 0, 0, 1, sizeof(tape_echo), DELAY_FRAMES,
    tape_init, fx_set, tape_process};

/* --- Time-control delay: time, feedback, right side ------------------------- */

/* A delay to be played by its times: K1 is that of the left side, in finer
 * steps than the others have, and K3 sets that of the right side as a
 * fraction or multiple of it. The mix is fixed, 6 dB under the dry signal. */
static const fx_note fine_times[13] = {
    {1, 8}, {1, 6}, {1, 4}, {1, 3}, {3, 8}, {1, 2}, {2, 3},
    {3, 4}, {1, 1}, {5, 4}, {4, 3}, {3, 2}, {2, 1}};
static const fx_note ratios[9] = {{1, 4}, {1, 3}, {1, 2}, {2, 3}, {3, 4},
                                  {1, 1}, {4, 3}, {3, 2}, {2, 1}};

typedef struct {
    delay_base d;
    fx_tap tap[2];
} control_delay;

static void control_init(void *state, ps_q27 *delay) {
    base_init(state, sizeof(control_delay), delay);
}

static void control_process(void *state, ps_block *b, const ps_fx_ctx *ctx) {
    control_delay *s = state;
    delay_base *d = &s->d;
    bool first = fx_smooth(&d->p);
    fx_note n[2] = {FX_NOTE_AT(fine_times, d->p.cur[0]),
                    FX_NOTE_AT(ratios, d->p.cur[2])};
    n[1].num = (uint8_t)(n[1].num * n[0].num);
    n[1].den = (uint8_t)(n[1].den * n[0].den);
    fx_ramp_to(&d->fb, FEEDBACK * d->p.cur[1], first);
    fx_mix_to(&d->mix, 0.5f, 1.0f, first);
    fx_frame x[PS_BLOCK], y[PS_BLOCK], side[PS_BLOCK];
    fx_block_in(b, x);
    for (int ch = 0; ch < 2; ch++) {
        fx_tap_to(&s->tap[ch],
                  fx_whole(fx_note_frames(n[ch], fx_bpm(ctx), DELAY_MOST)),
                  first);
        fx_tap_read(&d->line, &s->tap[ch], side);
        for (int i = 0; i < PS_BLOCK; i++) {
            y[i][ch] = side[i][ch];
        }
    }
    feed(d, x, y, PS_BLOCK);
    fx_mix_out(&d->mix, b, x, y);
}

const ps_fx_desc ps_fx_control_delay = {
    "Time-control delay", PS_FX_DELAY, 0, 0, 1, sizeof(control_delay),
    DELAY_FRAMES, control_init, fx_set, control_process};

/* --- Pattern delay: rhythm, feedback, mix ----------------------------------- */

/* Eight sixteenth notes; an echo falls on each that the rhythm has set, the
 * first bit being one sixteenth after the sound. They lean to the left and
 * the right in turn and get quieter towards the end. The last sixteenth feeds
 * back, so that the whole rhythm comes again. When the tempo changes, the
 * echoes go to their new times one after the other: a tap that cross-fades
 * reads the line twice, and all eight at once would double the traffic. */
static const uint8_t rhythms[8] = {
    0x88, /* ...x...x */
    0xA4, /* ..x..x.x */
    0xAA, /* .x.x.x.x */
    0x92, /* .x..x..x */
    0x2D, /* x.xx.x.. */
    0xB6, /* .xx.xx.x */
    0x57, /* xxx.x.x. */
    0xFF, /* xxxxxxxx */
};

typedef struct {
    delay_base d;
    fx_tap tap[8];
    fx_ramp gain[8];
    int turn; /* the tap that moves, or may be the next to */
} pattern_delay;

static void pattern_init(void *state, ps_q27 *delay) {
    base_init(state, sizeof(pattern_delay), delay);
}

static void pattern_process(void *state, ps_block *b, const ps_fx_ctx *ctx) {
    pattern_delay *s = state;
    delay_base *d = &s->d;
    static const fx_note whole = {2, 1};
    bool first = fx_smooth(&d->p);
    unsigned rhythm = rhythms[fx_step_index(d->p.cur[0], 8)];
    float step = 0.125f * fx_note_frames(whole, fx_bpm(ctx), DELAY_MOST);
    fx_ramp_to(&d->fb, FEEDBACK * d->p.cur[1], first);
    fx_mix_to(&d->mix, d->p.cur[2], 1.0f, first);
    float power = 0.0f;
    for (int k = 0; k < 8; k++) {
        float level = (rhythm >> k) & 1u ? 1.0f - 0.06f * (float)k : 0.0f;
        power += level * level;
    }
    float norm = 1.1f / sqrtf(power);
    for (int k = 0; k < 8 && s->tap[s->turn].left == 0; k++) {
        int next = (s->turn + 1) & 7;
        s->turn = next;
        if (fx_whole(step * (float)(next + 1)) != s->tap[next].back) {
            break;
        }
    }

    fx_frame x[PS_BLOCK], y[PS_BLOCK], t[PS_BLOCK];
    fx_block_in(b, x);
    memset(y, 0, sizeof y);
    for (int k = 0; k < 8; k++) {
        float level = (rhythm >> k) & 1u ? norm * (1.0f - 0.06f * (float)k)
                                         : 0.0f;
        fx_ramp *g = &s->gain[k];
        /* An echo that is not wanted fades out in 10 ms and then rests. */
        float next = g->v + FX_SMOOTH * (level - g->v);
        bool rest = level == 0.0f && next < 1e-5f;
        fx_ramp_to(g, rest ? 0.0f : next, first || rest);
        /* The last one feeds back even while it does not sound. */
        bool snap = first || (rest && k < 7);
        if (snap || k == s->turn) {
            fx_tap_to(&s->tap[k], fx_whole(step * (float)(k + 1)), snap);
        }
        if (rest && k < 7) {
            continue;
        }
        fx_tap_read(&d->line, &s->tap[k], t);
        float left = k == 7 ? 0.8f : k & 1 ? 0.45f : 1.0f;
        float right = k == 7 ? 0.8f : k & 1 ? 1.0f : 0.45f;
        for (int i = 0; i < PS_BLOCK; i++) {
            float v = fx_next(g);
            y[i][0] += left * v * t[i][0];
            y[i][1] += right * v * t[i][1];
        }
    }
    feed(d, x, t, PS_BLOCK); /* t is now the last sixteenth */
    fx_mix_out(&d->mix, b, x, y);
}

const ps_fx_desc ps_fx_pattern_delay = {
    "Pattern delay", PS_FX_DELAY, 0, 0, 1, sizeof(pattern_delay), DELAY_FRAMES,
    pattern_init, fx_set, pattern_process};

/* --- Reverse delay: length, feedback, mix ----------------------------------- */

/* On every line of a grid of the length K1 the sound of the last such length
 * starts to play backwards; the grid is that of the song. The joins are
 * cross-fades of 10 ms. If a new piece is due before the last fade is over,
 * because the song has jumped or the length has changed, it waits for that and
 * then starts where it would be by now. The memory must hold two lengths. The wet signal is
 * 1 dB down, as it overlaps the dry one more than an echo does. */
static const fx_note reverse_lengths[7] = {{1, 8}, {1, 4}, {1, 3}, {1, 2},
                                           {2, 3}, {3, 4}, {1, 1}};
#define REVERSE_MOST (DELAY_FRAMES / 2u - 1024u)
#define REVERSE_FADE 480

typedef struct {
    delay_base d;
    fx_clock clock;
    fx_head head, old;
    int left;        /* frames of the cross-fade still to come */
    uint32_t age;    /* frames since the line the present piece began on */
    uint64_t line;   /* number of that line */
    uint64_t length; /* of the grid it is in */
} reverse_delay;

static void reverse_init(void *state, ps_q27 *delay) {
    base_init(state, sizeof(reverse_delay), delay);
}

/* A piece whose line was `since` frames ago. */
static void reverse_start(reverse_delay *s, uint32_t since) {
    s->old = s->head;
    s->head.frame = s->d.line.now - 1 - 2 * since;
    s->left = REVERSE_FADE;
    s->age = since;
}

static void reverse_process(void *state, ps_block *b, const ps_fx_ctx *ctx) {
    reverse_delay *s = state;
    delay_base *d = &s->d;
    bool first = fx_smooth(&d->p);
    fx_clock_block(&s->clock, ctx, first);
    uint64_t length = fx_note_fit(FX_NOTE_AT(reverse_lengths, d->p.cur[0]),
                                  &s->clock, REVERSE_MOST);
    fx_ramp_to(&d->fb, FEEDBACK * d->p.cur[1], first);
    fx_mix_to(&d->mix, d->p.cur[2], 0.9f, first);
    fx_frame x[PS_BLOCK], y[PS_BLOCK], o[PS_BLOCK];
    fx_block_in(b, x);
    for (int i = 0; i < PS_BLOCK;) {
        uint64_t line, since = fx_grid(&s->clock, i, length, &line);
        /* Past a line, or when the line is so far off, the song having jumped
         * back, that this piece would run out of memory. */
        if (s->left == 0 && (first || line != s->line || length != s->length ||
                             s->age > REVERSE_MOST)) {
            reverse_start(s, fx_beats_frames(&s->clock, since));
            s->line = line;
            s->length = length;
            first = false;
        }
        uint32_t next = fx_grid_next(&s->clock, since, length);
        int n = next < (uint32_t)(PS_BLOCK - i) ? (int)next : PS_BLOCK - i;
        fx_head_play(&d->line, &s->head, -1.0f, 0.0f, &y[i], n);
        if (s->left > 0) {
            fx_head_play(&d->line, &s->old, -1.0f, 0.0f, o, n);
            for (int k = 0; k < n && s->left > 0; k++, s->left--) {
                float w = (float)s->left * (1.0f / REVERSE_FADE);
                y[i + k][0] += w * (o[k][0] - y[i + k][0]);
                y[i + k][1] += w * (o[k][1] - y[i + k][1]);
            }
        }
        feed(d, &x[i], &y[i], n);
        s->age += (uint32_t)n;
        i += n;
    }
    fx_mix_out(&d->mix, b, x, y);
}

const ps_fx_desc ps_fx_reverse_delay = {
    "Reverse delay", PS_FX_DELAY, 0, 0, 1, sizeof(reverse_delay), DELAY_FRAMES,
    reverse_init, fx_set, reverse_process};

/* --- Cloud delay (heavy): time, cloud, mix ---------------------------------- */

/* The echo is made of grains of 120 ms that overlap. With K2 at 0 two at a
 * time follow each other so that they add up to the plain echo, at the time
 * K1 sets. Turned up, the grains become more (up to eight at a time), start
 * up to a quarter of a second or one delay time early or late, lie left and
 * right, up to a third of them play an octave up, and the feedback grows from
 * 0.25 to 0.65. New grains take a new time, so changes make no click. */
#define GRAIN 5760 /* frames, 180 blocks */
#define GRAINS 12

typedef struct {
    uint32_t frame; /* next to read */
    int age;        /* GRAIN when over */
    int rate;       /* 1 or 2 */
    float left, right;
} grain;

typedef struct {
    delay_base d;
    grain g[GRAINS];
    int wait; /* frames until the next grain */
    uint32_t seed;
} cloud_delay;

static void cloud_init(void *state, ps_q27 *delay) {
    cloud_delay *s = state;
    base_init(&s->d, sizeof *s, delay);
    s->seed = 0x2545F491u;
    s->wait = PS_BLOCK; /* the first grain comes at once */
    for (int k = 0; k < GRAINS; k++) {
        s->g[k].age = GRAIN;
    }
}

static void cloud_grain(cloud_delay *s, float back, float cloud) {
    grain *g = NULL;
    for (int k = 0; k < GRAINS && !g; k++) {
        g = s->g[k].age >= GRAIN ? &s->g[k] : NULL;
    }
    if (!g) {
        return;
    }
    float most = back < 12000.0f ? back : 12000.0f;
    float at = back + cloud * most * fx_noise(&s->seed);
    float pan = 0.8f * cloud * fx_noise(&s->seed);
    g->rate = fx_noise(&s->seed) > 1.0f - 0.66f * cloud ? 2 : 1;
    /* An octave up a grain gains on the input by its own length. */
    at = fx_clamp(at, (float)PS_BLOCK, DELAY_MOST) +
         (g->rate == 2 ? (float)GRAIN : 0.0f);
    at = fx_clamp(at, 0.0f, DELAY_MOST);
    g->frame = s->d.line.now - fx_whole(at);
    g->age = 0;
    g->left = 1.0f - pan;
    g->right = 1.0f + pan;
}

/* Smooth 0 to 1 and back over a grain; two half a grain apart add up to 1. */
static inline float cloud_window(int age) {
    float t = 1.0f - fabsf((float)(2 * age + 1 - GRAIN) * (1.0f / GRAIN));
    return t * t * (3.0f - 2.0f * t);
}

static void cloud_process(void *state, ps_block *b, const ps_fx_ctx *ctx) {
    cloud_delay *s = state;
    delay_base *d = &s->d;
    bool first = fx_smooth(&d->p);
    float cloud = d->p.cur[1];
    float back = fx_note_frames(FX_NOTE_AT(times, d->p.cur[0]), fx_bpm(ctx),
                                DELAY_MOST);
    /* Grains at a time, and the level that keeps the sum about even: they add
     * up in amplitude when they are alike, in power when they are not. */
    float density = 2.0f + 6.0f * cloud;
    float alike = fx_clamp(1.0f - 4.0f * cloud, 0.0f, 1.0f);
    float level = alike * 2.0f / density +
                  (1.0f - alike) * 1.5f / sqrtf(density);
    fx_ramp_to(&d->fb, 0.25f + 0.4f * cloud, first);
    fx_mix_to(&d->mix, d->p.cur[2], level, first);
    fx_frame x[PS_BLOCK], y[PS_BLOCK], r[2 * PS_BLOCK];
    fx_block_in(b, x);
    memset(y, 0, sizeof y);
    s->wait -= PS_BLOCK;
    if (s->wait <= 0) {
        s->wait += (int)((float)GRAIN / density);
        cloud_grain(s, back, cloud);
    }
    for (int k = 0; k < GRAINS; k++) {
        grain *g = &s->g[k];
        if (g->age >= GRAIN) {
            continue;
        }
        fx_long_read(&d->line, g->frame, r, g->rate * PS_BLOCK);
        for (int i = 0; i < PS_BLOCK; i++) {
            float w = cloud_window(g->age + i);
            float l = r[i][0], q = r[i][1];
            if (g->rate == 2) { /* the mean of two: some top end goes */
                l = 0.5f * (r[2 * i][0] + r[2 * i + 1][0]);
                q = 0.5f * (r[2 * i][1] + r[2 * i + 1][1]);
            }
            y[i][0] += w * g->left * l;
            y[i][1] += w * g->right * q;
        }
        g->frame += (uint32_t)(g->rate * PS_BLOCK);
        g->age += PS_BLOCK;
    }
    fx_mix_out(&d->mix, b, x, y);
    for (int i = 0; i < PS_BLOCK; i++) {
        y[i][0] *= level;
        y[i][1] *= level;
    }
    feed(d, x, y, PS_BLOCK);
}

const ps_fx_desc ps_fx_cloud_delay = {
    "Cloud delay", PS_FX_DELAY, 1, 0, 1, sizeof(cloud_delay), DELAY_FRAMES,
    cloud_init, fx_set, cloud_process};
