#ifndef PS_STREAM_SIM_H
#define PS_STREAM_SIM_H

#include <stdint.h>
#include <string.h>

#include "ps_stream.h"
#include "test.h"

/* A model of the card, a recording, and voices that read their streams
 * without rendering audio.
 *
 * The card does one operation at a time: 12 MB/s plus 0.5 ms each. A write
 * can also stall. Time is counted in thirds of a microsecond, in which a
 * block of audio (2000) and the time per byte (1/4) are both exact. */

#define SIM_BLOCK 2000              /* PS_BLOCK samples */
#define SIM_MS 3000
#define SIM_SECOND (1000 * SIM_MS)
#define SIM_BLOCKS_PER_SECOND 1500
#define SIM_OVERHEAD (SIM_MS / 2)
#define SIM_FULL_STALL (250 * SIM_MS)
#define SIM_PIECE PS_STREAM_BLOCK_BYTES
#define SIM_RECORD_BYTES_PER_BLOCK (PS_BLOCK * 4) /* stereo, 16-bit */
#define SIM_RECORD_LIMIT (2 * PS_FS * 4)          /* 2 s */

static int16_t sim_storage[PS_STREAM_BLOCKS * PS_STREAM_BLOCK_WORDS];
static int16_t sim_heads[PS_STREAM_SLOTS][2 * PS_STREAM_HEAD_FRAMES];

/* Sample contents: the frame number and the sample's id can be told from the
 * data. Stereo holds all 32 bits; mono a 16-bit mix of them. */
static inline void sim_frame(uint32_t id, int channels, uint32_t frame,
                             int16_t out[2]) {
    uint32_t salt = id * 0x9E37u;
    if (channels == 2) {
        out[0] = (int16_t)(uint16_t)(frame ^ salt);
        out[1] = (int16_t)(uint16_t)((frame >> 16) ^ salt);
    } else {
        out[0] = (int16_t)(uint16_t)(frame ^ ((frame >> 16) * 0x6255u) ^ salt);
    }
}

typedef void (*sim_fill_fn)(uint32_t id, int channels, uint32_t first,
                            uint32_t frames, int16_t *dst);

static inline void sim_fill_numbers(uint32_t id, int channels, uint32_t first,
                                    uint32_t frames, int16_t *dst) {
    for (uint32_t i = 0; i < frames; i++) {
        sim_frame(id, channels, first + i, &dst[i * (uint32_t)channels]);
    }
}

typedef struct {
    ps_source source;
    ps_voice_params params;
    uint32_t id;
    bool alive;
    uint64_t step, phase;  /* 32.32 */
    /* Reference playing order, worked out apart from the stream. */
    uint32_t next;
    int dir;
} sim_voice;

typedef enum { SIM_IDLE, SIM_READ, SIM_WRITE } sim_op;

typedef struct {
    ps_stream stream;
    sim_fill_fn fill;
    int64_t now;       /* start of the current audio block */
    int64_t card_free; /* when the current operation ends */
    int64_t card_time;
    sim_op op;
    ps_read_req req;
    bool hold_reads;

    bool recording;
    int64_t recorded;      /* bytes waiting, the piece being written included */
    int64_t most_recorded;
    int64_t waiting_since; /* a piece is waiting since then, or -1 */
    int64_t longest_wait;  /* for the gate, with the card's current operation */
    int64_t next_stall;    /* fixed stall for every write, or -1 for random */
    uint32_t stall_one_in; /* random: how many writes stall */
    uint32_t seed;

    sim_voice voices[PS_STREAM_SLOTS];
    uint32_t next_id;
    long underruns, wrong, reads, writes, stalls;
    int64_t card_busy;     /* total, stalls included */
} sim;

static sim S;

static inline uint32_t sim_random(uint32_t *seed) {
    uint32_t x = *seed;
    x ^= x << 13;
    x ^= x >> 17;
    x ^= x << 5;
    return *seed = x;
}

static inline void sim_reset(uint32_t seed) {
    memset(&S, 0, sizeof S);
    memset(sim_storage, 0x55, sizeof sim_storage);
    ps_stream_init(&S.stream, sim_storage);
    S.fill = sim_fill_numbers;
    S.seed = seed;
    S.next_stall = -1;
    S.stall_one_in = 1;
    S.waiting_since = -1;
}

/* Half of the stalls take the full 250 ms, the others anything up to it. */
static inline int64_t sim_stall(void) {
    if (S.next_stall >= 0) {
        return S.next_stall;
    }
    if (sim_random(&S.seed) % S.stall_one_in != 0) {
        return 0;
    }
    uint32_t r = sim_random(&S.seed);
    return r & 1 ? SIM_FULL_STALL : (int64_t)((r >> 1) % SIM_FULL_STALL);
}

static inline void sim_begin(sim_op op, int64_t bytes, int64_t stall) {
    int64_t time = SIM_OVERHEAD + bytes / 4 + stall;
    S.op = op;
    S.card_free = S.card_time + time;
    S.card_busy += time;
}

static inline void sim_begin_write(int64_t stall) {
    if (S.waiting_since >= 0) {
        int64_t wait = S.card_time - S.waiting_since;
        S.longest_wait = wait > S.longest_wait ? wait : S.longest_wait;
        S.waiting_since = -1;
    }
    S.writes++;
    S.stalls += stall > 0;
    sim_begin(SIM_WRITE, SIM_PIECE, stall);
}

/* The transfer writes to memory for as long as the request is out, whatever
 * has become of the voice. */
static inline void sim_finish_read(void) {
    const ps_read_req *r = &S.req;
    S.fill(r->id, r->channels, r->first, r->frames, r->dst);
    ps_stream_complete(&S.stream, r);
}

/* Runs the card up to time `until`. A waiting piece is written as soon as
 * the gate allows, before any read, which is the hardest order. */
static inline void sim_card(int64_t until) {
    for (;;) {
        if (S.op != SIM_IDLE) {
            if (S.card_free > until) {
                return;
            }
            S.card_time = S.card_free;
            if (S.op == SIM_READ) {
                sim_finish_read();
            } else {
                S.recorded -= SIM_PIECE;
            }
            S.op = SIM_IDLE;
        }
        if (S.recording && S.recorded >= SIM_PIECE) {
            if (S.waiting_since < 0) {
                S.waiting_since = S.card_time;
            }
            if (ps_stream_may_write(&S.stream)) {
                sim_begin_write(sim_stall());
                continue;
            }
        }
        if (!S.hold_reads && ps_stream_next(&S.stream, &S.req)) {
            uint32_t words = S.req.frames * S.req.channels;
            CHECK(words > 0 && words <= PS_STREAM_BLOCK_WORDS);
            for (uint32_t i = 0; i < words; i++) {
                S.req.dst[i] = 0x5555;
            }
            S.reads++;
            sim_begin(SIM_READ, (int64_t)words * 2, 0);
            continue;
        }
        S.card_time = until;
        return;
    }
}

/* The model card without its timing: serves everything there is to read. */
static inline void sim_serve_all(void) {
    while (ps_stream_next(&S.stream, &S.req)) {
        S.reads++;
        sim_finish_read();
    }
}

/* Opens a stream with a 400 ms head for its playing order. */
static inline bool sim_open(const ps_voice_params *p, int16_t *head,
                            uint32_t id, ps_source *out) {
    uint32_t frames = p->end - p->start;
    if (frames > PS_STREAM_HEAD_FRAMES) {
        frames = PS_STREAM_HEAD_FRAMES;
    }
    ps_stream_sample sample = {
        .id = id,
        .head = head,
        .head_first = p->reverse ? p->end - frames : p->start,
        .head_frames = frames,
    };
    S.fill(id, p->channels, sample.head_first, frames, head);
    return ps_stream_open(&S.stream, &sample, p, out);
}

/* Starts a voice that reads its stream but renders nothing. */
static inline sim_voice *sim_start(const ps_voice_params *p) {
    for (int i = 0; i < PS_STREAM_SLOTS; i++) {
        sim_voice *v = &S.voices[i];
        if (v->alive) {
            continue;
        }
        memset(v, 0, sizeof *v);
        v->params = *p;
        v->id = ++S.next_id;
        if (!sim_open(p, sim_heads[i], v->id, &v->source)) {
            CHECK(false);
            return NULL;
        }
        v->alive = true;
        v->step = (uint64_t)(p->rate * 4294967296.0f);
        v->dir = p->reverse ? -1 : 1;
        v->next = p->reverse ? p->end - 1 : p->start;
        return v;
    }
    CHECK(false);
    return NULL;
}

static inline void sim_stop(sim_voice *v) {
    if (v->alive) {
        v->source.done(v->source.ctx);
        v->alive = false;
    }
}

/* Moves the reference to the next frame. False at the end of a one-shot. */
static inline bool sim_advance(sim_voice *v) {
    const ps_voice_params *p = &v->params;
    uint32_t low = p->mode == PS_ONESHOT ? p->start : p->loop;
    if (v->dir > 0 ? v->next + 1 < p->end : v->next > low) {
        v->next += (uint32_t)v->dir;
        return true;
    }
    if (p->mode == PS_PINGPONG && p->end - low > 1) {
        v->dir = -v->dir;
        v->next += (uint32_t)v->dir;
    } else {
        v->next = v->dir > 0 ? low : p->end - 1;
    }
    return p->mode != PS_ONESHOT;
}

/* Takes up to `frames` frames and checks each one. Returns how many came. */
static inline uint32_t sim_take(sim_voice *v, uint32_t frames) {
    for (uint32_t i = 0; i < frames; i++) {
        int16_t got[2] = {0, 0}, want[2] = {0, 0};
        if (!v->source.read(v->source.ctx, v->next, got)) {
            S.underruns++;
            sim_stop(v);
            return i;
        }
        sim_frame(v->id, v->params.channels, v->next, want);
        if (got[0] != want[0] || got[1] != want[1]) {
            S.wrong++;
        }
        if (!sim_advance(v)) {
            sim_stop(v);
            return i + 1;
        }
    }
    return frames;
}

/* Lets one block of audio time pass for the recording and the card. */
static inline void sim_pass(void) {
    if (S.recording) {
        S.recorded += SIM_RECORD_BYTES_PER_BLOCK;
        if (S.recorded > S.most_recorded) {
            S.most_recorded = S.recorded;
        }
    }
    S.now += SIM_BLOCK;
    sim_card(S.now);
}

/* One block: the voices take their frames, then the card runs until the next
 * block is due. */
static inline void sim_block(void) {
    for (int i = 0; i < PS_STREAM_SLOTS; i++) {
        sim_voice *v = &S.voices[i];
        if (v->alive) {
            v->phase += v->step * PS_BLOCK;
            uint32_t frames = (uint32_t)(v->phase >> 32);
            v->phase &= UINT32_MAX;
            sim_take(v, frames);
        }
    }
    sim_pass();
}

static inline void sim_run(int blocks) {
    for (int i = 0; i < blocks; i++) {
        sim_block();
    }
}

static inline void sim_stop_all(void) {
    for (int i = 0; i < PS_STREAM_SLOTS; i++) {
        sim_stop(&S.voices[i]);
    }
}

/* The longest that a piece has waited for the gate, up to now. */
static inline int64_t sim_gate_shut(void) {
    int64_t wait = S.waiting_since < 0 ? 0 : S.now - S.waiting_since;
    return wait > S.longest_wait ? wait : S.longest_wait;
}

/* Measurements go to the log; the test runner shows it on failure only. */
static inline void sim_report(const char *name) {
    printf("%s: %.0f s, %ld underruns, %ld wrong frames, %ld reads, "
           "card %.1f%% busy",
           name, (double)S.now / SIM_SECOND, S.underruns, S.wrong, S.reads,
           100.0 * (double)S.card_busy / (double)S.now);
    if (S.recording) {
        printf(", %ld writes, %ld stalls, recording buffer %.0f ms at most, "
               "gate shut %.0f ms at most",
               S.writes, S.stalls,
               1000.0 * (double)S.most_recorded / (PS_FS * 4),
               (double)sim_gate_shut() / SIM_MS);
    }
    printf("\n");
}

static inline ps_voice_params sim_params(ps_play_mode mode, uint8_t channels,
                                         float rate, uint32_t length) {
    ps_voice_params p = {0};
    p.start = 1000;
    p.loop = 1000;
    p.end = 1000 + length;
    p.rate = rate;
    p.level = 1.0f;
    p.mode = (uint8_t)mode;
    p.channels = channels;
    return p;
}

/* The fastest rate at which a 400 ms head outlasts a stall: it then holds
 * PS_STREAM_WRITE_MS. A faster note started during a stall may run dry. */
#define SIM_SAFE_RATE 1.25f

/* A random note of any kind. Places in the sample are multiples of `grid`. */
static inline ps_voice_params sim_random_params(uint32_t *seed, float max_rate,
                                                uint32_t grid) {
    static const float rates[] = {0.25f, 0.5f,    0.707107f, 0.890899f, 1.0f,
                                  1.0f,  1.0594631f, 1.25f,  1.5f,      2.0f};
    float rate;
    do {
        rate = rates[sim_random(seed) % (sizeof rates / sizeof rates[0])];
    } while (rate > max_rate);
    uint32_t longest = PS_FS / 2; /* half a second, 4 s or 2 minutes */
    uint32_t kind = sim_random(seed) % 4;
    if (kind > 0) {
        longest *= kind == 1 ? 8 : 240;
    }
    uint32_t length = (1 + sim_random(seed) % (longest / grid)) * grid;
    ps_voice_params p =
        sim_params((ps_play_mode)(sim_random(seed) % 3),
                   (uint8_t)(1 + sim_random(seed) % 2), rate, length);
    p.start = sim_random(seed) % (10000000 / grid) * grid;
    p.end = p.start + length;
    p.loop = p.start + sim_random(seed) % (length / grid) * grid;
    p.reverse = sim_random(seed) % 3 == 0;
    return p;
}

#endif
