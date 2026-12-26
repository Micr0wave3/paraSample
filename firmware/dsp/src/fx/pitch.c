/* Resonators and the pitch shifter. */
#include "fx_long.h"

/* --- Strings ---------------------------------------------------------------- */

/* A tuned loop of internal memory, one side or voice: a delay of one period,
 * read through four samples so that it can lie between frames, a gentle
 * low-pass and a gain. */
#define STRING_FRAMES 1024 /* 46.9 Hz and up */

/* How a string of this pitch rings: `rt60` is the time its note takes to fall
 * by 60 dB. The low-pass takes a tenth of that loss, so that the overtones go
 * faster, the n-th n * n times as fast, and the delay is shortened by what it
 * adds. The loss is at least `least`. */
typedef struct {
    float back, a, gain, feed;
} string_tune;

static string_tune string_make(float hz, float rt60) {
    string_tune t;
    float period = FX_FS / hz, w = FX_TWO_PI / period;
    float loss = 6.9078f * period / (FX_FS * rt60); /* nepers a round */
    float c = 0.2f * loss / (w * w);
    /* (1 - a) / a^2 = c, but always some top end */
    float a = fmaxf((sqrtf(1.0f + 4.0f * c) - 1.0f) / (2.0f * c), 0.35f);
    float taken = 0.5f * w * w * (1.0f - a) / (a * a);
    t.a = a;
    t.gain = expf(-fmaxf(loss - taken, 0.0f));
    t.back = period - (1.0f - a) / a;
    /* Makes up for the ring, so that noise comes out as loud as it went in; for
     * a tone on the note see string_hold. */
    t.feed = sqrtf(2.0f * loss);
    return t;
}

/* The same as fx_delay_cubic for one voice in float memory; `back` counts from
 * the sample written last. */
static inline float string_read(const float *m, uint32_t pos, float back) {
    uint32_t i = (uint32_t)back;
    float f = back - (float)i;
    float p0 = m[(pos - i + 1u) & (STRING_FRAMES - 1)];
    float p1 = m[(pos - i) & (STRING_FRAMES - 1)];
    float p2 = m[(pos - i - 1u) & (STRING_FRAMES - 1)];
    float p3 = m[(pos - i - 2u) & (STRING_FRAMES - 1)];
    float c1 = 0.5f * (p2 - p0);
    float c2 = p0 - 2.5f * p1 + 2.0f * p2 - 0.5f * p3;
    float c3 = 0.5f * (p3 - p0) + 1.5f * (p1 - p2);
    return p1 + f * (c1 + f * (c2 + f * c3));
}

typedef struct {
    fx_ramp back, gain, feed;
    float a, low;
    float top;  /* the largest it put out in the last block */
    float hold; /* what its input is turned down by, 0..1 */
    float *m;
} string;

/* The peak of the input, falling by 60 dB in 2 s: what the strings may reach
 * a share of. */
static float string_level(float level, fx_frame *x) {
    level = fx_flush(level * 0.99770f);
    for (int i = 0; i < PS_BLOCK; i++) {
        level = fmaxf(level, fmaxf(fabsf(x[i][0]), fabsf(x[i][1])));
    }
    return level;
}

/* Sets up the next block. A steady tone on the note would drive the string up
 * without end, or nearly: its input is turned down as it passes `most`. What
 * already rings is not touched. */
static void string_to(string *s, string_tune t, float most, bool snap) {
    float want = s->top > most ? most / s->top : 1.0f;
    s->hold = snap ? 1.0f : s->hold + 0.1f * (want - s->hold);
    s->top = 0.0f;
    fx_ramp_to(&s->back, t.back, snap);
    fx_ramp_to(&s->gain, t.gain, snap);
    fx_ramp_to(&s->feed, t.feed * s->hold, snap);
    s->a = t.a;
}

/* One sample in, one out; pos is where it is written. The loop is clipped
 * softly, 1 % third harmonic at full scale, never over +6 dBFS. */
static inline float string_run(string *s, uint32_t pos, float x) {
    float y = string_read(s->m, pos - 1u, fx_next(&s->back) - 1.0f);
    float v = fx_next(&s->feed) * x + fx_next(&s->gain) * fx_lp(&s->low, s->a, y);
    s->m[pos & (STRING_FRAMES - 1)] = 2.0f * fx_soft(v * (1.0f / 3.0f));
    s->top = fmaxf(s->top, fabsf(y));
    return y;
}

/* Brings the strings up, or down, to nearly the level of what drives them: how
 * much of a sound they answer to depends on where its partials lie. Compares
 * the power of both over the last half second or so. Moves only as sound comes
 * in, so that a ring dies away by itself; and stops at once where the strings
 * would come out more than 3 dB over the input's peak. */
typedef struct {
    float in, out; /* power */
    float up;      /* the make-up */
    float limit;   /* 0..1, on top of it */
    float low[2];
    fx_ramp gain;
} makeup;

#define MAKEUP_START 2.0f
#define MAKEUP_MOST 32.0f

static void makeup_init(makeup *m) {
    memset(m, 0, sizeof *m);
    m->up = m->gain.v = MAKEUP_START;
    m->limit = 1.0f;
}

/* y: the strings, scaled here; level: the input's peak, of string_level. A
 * string also rings at 0 Hz, which cannot be heard but would count as much as
 * the note: what is far below the lowest note, hz, is taken off first. */
static void makeup_run(makeup *m, fx_frame *x, fx_frame *y, float level, float hz) {
    float in = 0.0f, out = 0.0f, top = 0.0f, a = 0.3f * FX_TWO_PI / FX_FS * hz;
    for (int i = 0; i < PS_BLOCK; i++) {
        y[i][0] -= fx_lp(&m->low[0], a, y[i][0]);
        y[i][1] -= fx_lp(&m->low[1], a, y[i][1]);
        in += x[i][0] * x[i][0] + x[i][1] * x[i][1];
        out += y[i][0] * y[i][0] + y[i][1] * y[i][1];
        top = fmaxf(top, fmaxf(fabsf(y[i][0]), fabsf(y[i][1])));
    }
    m->in = fx_flush(m->in + 0.0015f * (in - m->in));
    m->out = fx_flush(m->out + 0.0015f * (out - m->out));
    if (in > PS_BLOCK * 2e-7f) {
        /* -2 dB, and the more of the input's power is in this block the faster */
        float want = sqrtf(0.63f * m->in / (m->out + 1e-12f));
        want = fx_clamp(want, 0.25f, MAKEUP_MOST);
        m->up += 0.02f * fminf(in / m->in, 1.0f) * (want - m->up);
        float most = fminf(1.41f * level, 1.5f), high = top * m->up;
        m->limit = fminf(m->limit + 0.02f * (1.0f - m->limit),
                         high > most ? most / high : 1.0f);
    }
    /* never over +6 dBFS, not even as it takes hold */
    m->gain.v = fminf(m->gain.v, 2.0f / fmaxf(top, 1e-3f));
    fx_ramp_to(&m->gain, m->up * m->limit, false);
    for (int i = 0; i < PS_BLOCK; i++) {
        float g = fx_next(&m->gain);
        y[i][0] *= g;
        y[i][1] *= g;
    }
}

/* A note knob moves in semitones; the pitch glides to the next in 20 ms,
 * so that a leap of octaves does not chirp. */
static float note_glide(float *note, float to, bool first) {
    float d = to - *note;
    *note = first || fabsf(d) < 1e-3f ? to : *note + 0.5f * FX_SMOOTH * d;
    return *note;
}

/* --- Resonator: note, ring, mix --------------------------------------------- */

/* One string a side. Note: A1 (55 Hz) to A5 (880 Hz) in semitones, A3 at 0.5.
 * Ring: 0.1 to 8 s, 0.9 s at 0.5. */
typedef struct {
    fx_params p;
    fx_mix mix;
    fx_dc dc[2];
    float note, level;
    makeup up;
    uint32_t pos;
    string s[2];
    float m[2][STRING_FRAMES];
} resonator;

static void resonator_init(void *state, ps_q27 *delay) {
    resonator *s = state;
    (void)delay;
    memset(s, 0, sizeof *s);
    fx_params_init(&s->p);
    makeup_init(&s->up);
    s->s[0].m = s->m[0];
    s->s[1].m = s->m[1];
}

static void resonator_process(void *state, ps_block *b, const ps_fx_ctx *ctx) {
    resonator *s = state;
    (void)ctx;
    bool first = fx_smooth(&s->p);
    float note = note_glide(&s->note, (float)fx_step_index(s->p.cur[0], 49),
                            first);
    float hz = 55.0f * fx_exp2(note * (1.0f / 12.0f));
    string_tune t = string_make(hz, 0.1f * fx_exp2(6.3219f * s->p.cur[1]));
    fx_mix_to(&s->mix, s->p.cur[2], 1.0f, first);
    fx_frame x[PS_BLOCK], y[PS_BLOCK];
    fx_block_in(b, x);
    s->level = string_level(s->level, x);
    for (int ch = 0; ch < 2; ch++) {
        string_to(&s->s[ch], t, 0.08f * s->level, first);
        for (int i = 0; i < PS_BLOCK; i++) {
            y[i][ch] = string_run(&s->s[ch], s->pos + (uint32_t)i,
                                  fx_dcblock(&s->dc[ch], x[i][ch]));
        }
    }
    s->pos += PS_BLOCK;
    makeup_run(&s->up, x, y, s->level, hz);
    fx_mix_out(&s->mix, b, x, y);
}

const ps_fx_desc ps_fx_resonator = {
    "Resonator", PS_FX_PITCH, 0, 0, 1, sizeof(resonator), 0,
    resonator_init, fx_set, resonator_process};

/* --- Chord resonator: root, chord, resonance -------------------------------- */

/* Four strings, fed with both sides added up and spread over the sides. Root:
 * A2 (110 Hz) to A4 (440 Hz), A3 at 0.5. Resonance: the ring grows from 0.1 to
 * 6 s, 0.77 s at 0.5, and the mix from 0.3 to 0.8. */
#define STRINGS 4
static const int8_t chords[9][STRINGS] = {
    {-12, 0, 7, 12}, /* fifth */
    {0, 5, 7, 12},   /* suspended fourth */
    {0, 3, 7, 12},   /* minor */
    {0, 3, 7, 10},   /* minor seventh */
    {0, 4, 7, 12},   /* major, at 0.5 */
    {0, 4, 7, 11},   /* major seventh */
    {0, 4, 7, 10},   /* seventh */
    {0, 4, 7, 14},   /* added ninth */
    {0, 3, 6, 9},    /* diminished */
};

typedef struct {
    fx_params p;
    fx_mix mix;
    fx_dc dc;
    float note[STRINGS], level;
    makeup up;
    uint32_t pos;
    string s[STRINGS];
    float m[STRINGS][STRING_FRAMES];
} chord_resonator;

static void chord_init(void *state, ps_q27 *delay) {
    chord_resonator *s = state;
    (void)delay;
    memset(s, 0, sizeof *s);
    fx_params_init(&s->p);
    makeup_init(&s->up);
    for (int k = 0; k < STRINGS; k++) {
        s->s[k].m = s->m[k];
    }
}

static void chord_process(void *state, ps_block *b, const ps_fx_ctx *ctx) {
    static const float left[STRINGS] = {0.7f, 0.9f, 0.4f, 0.55f};
    static const float right[STRINGS] = {0.7f, 0.4f, 0.9f, 0.55f};
    chord_resonator *s = state;
    (void)ctx;
    bool first = fx_smooth(&s->p);
    int root = fx_step_index(s->p.cur[0], 25);
    const int8_t *chord = chords[fx_step_index(s->p.cur[1], 9)];
    float amount = s->p.cur[2];
    fx_mix_to(&s->mix, 0.3f + 0.5f * amount, 1.0f, first);
    fx_frame x[PS_BLOCK], y[PS_BLOCK];
    float in[PS_BLOCK];
    fx_block_in(b, x);
    for (int i = 0; i < PS_BLOCK; i++) {
        in[i] = fx_dcblock(&s->dc, 0.5f * (x[i][0] + x[i][1]));
    }
    s->level = string_level(s->level, x);
    memset(y, 0, sizeof y);
    for (int k = 0; k < STRINGS; k++) {
        float note = note_glide(&s->note[k], (float)(root + chord[k]), first);
        string_to(&s->s[k],
                  string_make(110.0f * fx_exp2(note * (1.0f / 12.0f)),
                              0.1f * fx_exp2(5.907f * amount)),
                  0.07f * s->level, first);
        for (int i = 0; i < PS_BLOCK; i++) {
            float v = string_run(&s->s[k], s->pos + (uint32_t)i, in[i]);
            y[i][0] += left[k] * v;
            y[i][1] += right[k] * v;
        }
    }
    s->pos += PS_BLOCK;
    makeup_run(&s->up, x, y, s->level,
               110.0f * fx_exp2(s->note[0] * (1.0f / 12.0f)));
    fx_mix_out(&s->mix, b, x, y);
}

const ps_fx_desc ps_fx_chord_resonator = {
    "Chord resonator", PS_FX_PITCH, 0, 0, 1, sizeof(chord_resonator), 0,
    chord_init, fx_set, chord_process};

/* --- Chromatic pitch shifter (heavy): pitch, window, mix --------------------- */

/* A head that plays the line at another speed drifts towards its start or
 * away from it. When it has gone far enough it jumps by about one window, back
 * or ahead, with a short cross-fade. The jump goes to where the sound is most
 * like what plays now: the best of the shifts between half a window and a whole
 * one, by normalised correlation of 11 ms of the sum of both sides at 6 kHz,
 * and then to the frame at the full rate. Both sides jump together, so the
 * picture stays put. The search is spread over up to five blocks.
 *
 * Pitch: -12 to +12 semitones; at 0 the signal passes untouched. Window:
 * 12 to 70 ms, 29 ms at 0.5. Short windows keep drums tight, long ones keep
 * chords and basses smooth: half a window must hold a cycle of the lowest
 * note. Content that would pass 20 kHz is taken off before going up. */
#define SHIFT_FRAMES 8192
#define SHIFT_NEAR 72     /* closest the head comes to the present, frames */
#define SHIFT_LEAST 128   /* shortest jump ahead */
#define SHIFT_LOW 8       /* the search works on every eighth frame */
#define SHIFT_RING 1024   /* of those: 171 ms */
#define SHIFT_MATCH 64    /* and compares so many of them */
#define SHIFT_TRIES 64    /* shifts looked at in a block */

typedef struct {
    fx_params p;
    fx_long line;
    fx_mix mix;
    fx_svf lp[2][2];
    fx_ramp cut;
    float note, rate;
    fx_ramp direct;   /* how much of the output is the input: all of it at 0 */
    fx_head head, old;
    int left, fade;   /* frames of the cross-fade: still to come, in all */
    float alike;      /* how alike its two sides are, 0..1 */
    /* The search: shifts from `next` to `last` are still to be tried. */
    int next, last, best;
    int way;          /* -1 to jump back, 1 to jump ahead */
    uint32_t match;   /* low sample where the pattern to be matched ends */
    float top;
    bool found;       /* the search is over, the jump comes next */
    uint32_t attack;  /* the frame the last attack came in at */
    bool struck;      /* there was one within the memory */
    float calm;       /* largest energy of a block, falling by 3 % a block */
    uint32_t lows;    /* low samples so far */
    float low[SHIFT_RING];
} shifter;

static void shifter_init(void *state, ps_q27 *delay) {
    shifter *s = state;
    memset(s, 0, sizeof *s);
    fx_params_init(&s->p);
    fx_long_init(&s->line, delay, SHIFT_FRAMES);
}

/* Writes a block into the line, without what would alias, and its sum into
 * the low ring. Notes when an attack comes in: a block with four times the
 * energy of any in the 20 ms or so before. */
static void shifter_write(shifter *s, fx_frame *x) {
    fx_frame w[PS_BLOCK];
    for (int i = 0; i < PS_BLOCK; i++) {
        float g = fx_next(&s->cut);
        fx_svf_coef c1 = fx_svf_make(g, 1.8477591f);
        fx_svf_coef c2 = fx_svf_make(g, 0.76536686f);
        for (int ch = 0; ch < 2; ch++) {
            float v;
            fx_svf_run(&s->lp[ch][0], &c1, x[i][ch], &v);
            fx_svf_run(&s->lp[ch][1], &c2, v, &w[i][ch]);
        }
    }
    fx_long_write(&s->line, w, PS_BLOCK);
    float energy = 0.0f;
    for (int i = 0; i < PS_BLOCK; i += SHIFT_LOW) {
        float sum = 0.0f;
        for (int k = i; k < i + SHIFT_LOW; k++) {
            sum += w[k][0] + w[k][1];
        }
        s->low[s->lows++ & (SHIFT_RING - 1)] = sum;
        energy += sum * sum;
    }
    bool attack = energy > 4.0f * s->calm + 1e-3f;
    s->calm = fx_flush(fmaxf(energy, 0.97f * s->calm));
    s->struck = attack || (s->struck && s->line.now - s->attack < SHIFT_FRAMES);
    s->attack = attack ? s->line.now - PS_BLOCK : s->attack;
}

/* Tries the next shifts. */
static void shifter_search(shifter *s) {
    const uint32_t mask = SHIFT_RING - 1;
    const int way = s->way;
    int end = s->next + SHIFT_TRIES;
    end = end < s->last ? end : s->last;
    uint32_t from = s->match - SHIFT_MATCH;
    float energy = 1e-9f;
    for (int k = 0; k < SHIFT_MATCH; k++) {
        float v = s->low[(from + (uint32_t)(way * s->next + k)) & mask];
        energy += v * v;
    }
    for (int j = s->next; j < end; j++) {
        uint32_t at = from + (uint32_t)(way * j);
        float sum = 0.0f;
        for (int k = 0; k < SHIFT_MATCH; k++) {
            sum += s->low[(from + (uint32_t)k) & mask] *
                   s->low[(at + (uint32_t)k) & mask];
        }
        float score = sum / sqrtf(energy);
        if (score > s->top) {
            s->top = score;
            s->best = j;
        }
        /* Slide the energy on to the next shift. */
        float gone = s->low[(way > 0 ? at : at + SHIFT_MATCH - 1) & mask];
        float come = s->low[(way > 0 ? at + SHIFT_MATCH : at - 1) & mask];
        energy = fmaxf(energy + come * come - gone * gone, 1e-9f);
    }
    s->next = end;
    if (end >= s->last) {
        s->last = 0;
        s->found = true;
    }
}

/* Matches the best shift to the frame, by up to SHIFT_LOW - 1 frames either
 * way, and to a fraction of one: at the full rate, so that high notes line up
 * too. Returns the correction. */
static float shifter_refine(shifter *s, int shift) {
    enum { N = 96, SIDE = SHIFT_LOW - 1 };
    fx_frame a[N], b[N + 2 * SIDE];
    float ma[N], mb[N + 2 * SIDE], score[2 * SIDE + 1];
    uint32_t from = s->head.frame - N;
    fx_long_read(&s->line, from, a, N);
    fx_long_read(&s->line, from + (uint32_t)(shift - SIDE), b, N + 2 * SIDE);
    for (int k = 0; k < N; k++) {
        ma[k] = a[k][0] + a[k][1];
    }
    for (int k = 0; k < N + 2 * SIDE; k++) {
        mb[k] = b[k][0] + b[k][1];
    }
    int best = SIDE;
    for (int j = 0; j <= 2 * SIDE; j++) {
        score[j] = 0.0f;
        for (int k = 0; k < N; k++) {
            score[j] += ma[k] * mb[j + k];
        }
        best = score[j] > score[best] ? j : best;
    }
    float off = 0.0f;
    if (best > 0 && best < 2 * SIDE) { /* the top of a parabola through three */
        float l = score[best - 1], r = score[best + 1];
        float bend = l - 2.0f * score[best] + r;
        off = bend < 0.0f ? fx_clamp(0.5f * (l - r) / bend, -0.5f, 0.5f) : 0.0f;
    }
    return (float)(best - SIDE) + off;
}

/* Starts the cross-fade to the best shift found. */
static void shifter_jump(shifter *s) {
    float own = 1e-9f;
    for (int k = 1; k <= SHIFT_MATCH; k++) {
        float v = s->low[(s->match - (uint32_t)k) & (SHIFT_RING - 1)];
        own += v * v;
    }
    s->alike = fx_clamp(s->top / sqrtf(own), 0.0f, 1.0f);
    int shift = s->way * SHIFT_LOW * s->best;
    float to = s->head.part + shifter_refine(s, shift);
    int whole = fx_floor(to);
    s->old = s->head;
    s->head.frame += (uint32_t)(shift + whole);
    s->head.part = to - (float)whole;
    s->left = s->fade;
    s->found = false;
}

/* Frames from the head to the first one of the block that `start` begins. */
static float shifter_back(const fx_head *h, uint32_t start) {
    return (float)(int32_t)(start - h->frame) - h->part;
}

/* Plays a block. A head that would run into the present, because the pitch has
 * just been turned up, goes along with it until the jump takes over. */
static void shifter_play(shifter *s, fx_head *h, float rate, float bend,
                         fx_frame *y) {
    float most = shifter_back(h, s->line.now - PS_BLOCK) - 36.0f;
    if ((fmaxf(rate, rate + PS_BLOCK * bend) - 1.0f) * PS_BLOCK > most) {
        rate = 1.0f;
        bend = 0.0f;
    }
    fx_head_play(&s->line, h, rate, bend, y, PS_BLOCK);
}

static void shifter_process(void *state, ps_block *b, const ps_fx_ctx *ctx) {
    shifter *s = state;
    (void)ctx;
    bool first = fx_smooth(&s->p);
    float to = (float)(fx_step_index(s->p.cur[0], 25) - 12);
    float note = note_glide(&s->note, to, first);
    float rate = fx_exp2(note * (1.0f / 12.0f)), last_rate = first ? rate : s->rate;
    float window = 576.0f * fx_exp2(2.545f * s->p.cur[1]);
    bool up = rate > 1.0f;
    s->rate = rate;
    fx_ramp_to(&s->cut, fx_svf_g(20000.0f / fmaxf(rate, 1.0f)), first);
    fx_ramp_to(&s->direct, note == 0.0f ? 1.0f : 0.0f, first);
    fx_mix_to(&s->mix, s->p.cur[2], 1.0f, first);

    fx_frame x[PS_BLOCK], y[PS_BLOCK], o[PS_BLOCK];
    fx_block_in(b, x);
    shifter_write(s, x);
    uint32_t start = s->line.now - PS_BLOCK;
    bool rest = note == 0.0f && s->direct.v > 0.9999f;
    if (rest || first) {
        s->head.frame = start - SHIFT_NEAR - fx_whole(0.5f * window);
        s->head.part = 0.0f;
        s->left = s->last = 0;
        s->found = false;
    }
    if (rest) {
        return; /* the block stays as it is */
    }

    float back = shifter_back(&s->head, start);
    /* How far the head drifts during the search and the cross-fade. */
    float drift = fabsf(rate - 1.0f);
    int fade = (int)fx_clamp(0.25f * window, 144.0f, 480.0f);
    float room = SHIFT_NEAR + drift * (float)(fade + 6 * PS_BLOCK);
    /* An attack must not play twice. Going up, the head falls back at once
     * when one comes in, so that it has some way to go behind it, and after it
     * the jumps are too short to reach it again, if they can be. Nor must one
     * be left out: going down, a jump ends a block before it at the latest,
     * and if that is too near to be worth it, waits until it has played. */
    float since = (float)(int32_t)(s->head.frame - s->attack);
    bool early = up && s->struck && since <= 0.0f && back < 0.6f * window;
    float far = window;
    if (s->struck && !early) {
        if (up && since > 0.0f && since < window + PS_BLOCK) {
            far = fmaxf(since - PS_BLOCK, fminf(window, room));
        } else if (!up && since < 0.0f) {
            far = fminf(-since - PS_BLOCK, window);
        }
    }
    bool due = up ? early || back < room
                  : back > SHIFT_NEAR + window && far >= SHIFT_LEAST;
    if (s->left <= 0 && s->last == 0 && !s->found && due) {
        fade = early ? 96 : fade;
        s->fade = fade;
        s->way = up ? -1 : 1;
        s->next = (int)(0.5f * far) / SHIFT_LOW;
        s->last = (int)far / SHIFT_LOW;
        s->best = s->next;
        s->top = -1e9f;
        /* The pattern reaches ahead of the head as far as there is sound, also
         * after the longest shift. */
        int ahead = (int)(up ? back : back - window) / SHIFT_LOW;
        ahead = ahead < SHIFT_MATCH / 2 ? ahead : SHIFT_MATCH / 2;
        s->match = s->lows - (uint32_t)((int)back / SHIFT_LOW) -
                   PS_BLOCK / SHIFT_LOW + (uint32_t)ahead;
    }
    if (s->found) {
        shifter_jump(s);
    } else if (s->last > 0) {
        shifter_search(s);
    }

    float bend = (rate - last_rate) * (1.0f / PS_BLOCK);
    shifter_play(s, &s->head, last_rate, bend, y);
    if (s->left > 0) {
        shifter_play(s, &s->old, last_rate, bend, o);
        float t = (float)s->left / (float)s->fade, step = 1.0f / (float)s->fade;
        for (int i = 0; i < PS_BLOCK; i++) {
            /* Even in power however alike the two are. */
            t = fmaxf(t - step, 0.0f);
            float q = 1.0f - t;
            float g = 1.0f / sqrtf(t * t + q * q + 2.0f * s->alike * t * q);
            y[i][0] = g * (t * o[i][0] + q * y[i][0]);
            y[i][1] = g * (t * o[i][1] + q * y[i][1]);
        }
        s->left -= PS_BLOCK;
    }
    for (int i = 0; i < PS_BLOCK; i++) {
        float d = fx_next(&s->direct);
        float dry = fx_next(&s->mix.dry) * (1.0f - d) + d;
        float wet = fx_next(&s->mix.wet) * (1.0f - d);
        b->l[i] = fx_out(dry * x[i][0] + wet * y[i][0]);
        b->r[i] = fx_out(dry * x[i][1] + wet * y[i][1]);
    }
}

const ps_fx_desc ps_fx_pitch_shifter = {
    "Chromatic pitch shifter", PS_FX_PITCH, 1, 1, 1, sizeof(shifter),
    SHIFT_FRAMES, shifter_init, fx_set, shifter_process};
