#include <math.h>
#include <stdint.h>
#include <string.h>

#include "ps_stream.h"
#include "stream_sim.h"
#include "test.h"

#define HEAD ((uint32_t)PS_STREAM_HEAD_FRAMES)
#define STEREO_BLOCK 4096u
#define MONO_BLOCK 8192u

/* Plays `frames` frames with a card that keeps up, checking every frame. */
static void check_play(const ps_voice_params *p, uint32_t frames) {
    sim_reset(1);
    sim_voice *v = sim_start(p);
    while (v->alive && frames > 0) {
        sim_serve_all();
        uint32_t n = frames < 100 ? frames : 100;
        n = sim_take(v, n);
        frames -= n;
    }
    CHECK_EQ_I64(S.wrong, 0);
    CHECK_EQ_I64(S.underruns, 0);
    if (S.wrong || S.underruns) {
        fprintf(stderr, "  mode %d reverse %d channels %d %u..%u loop %u\n",
                p->mode, p->reverse, p->channels, p->start, p->end, p->loop);
    }
}

/* All modes, with lengths either side of every size that matters. */
static void every_order_delivers_the_right_frames(void) {
    const uint32_t lengths[] = {
        1, 2, 3, 100, HEAD - 1, HEAD, HEAD + 1, HEAD + 2,
        HEAD + STEREO_BLOCK - 1, HEAD + STEREO_BLOCK, HEAD + STEREO_BLOCK + 1,
        2 * MONO_BLOCK, 3 * MONO_BLOCK - 1, 3 * MONO_BLOCK, 3 * MONO_BLOCK + 1,
        HEAD + 3 * MONO_BLOCK, HEAD + 3 * MONO_BLOCK + 1,
        HEAD + 6 * STEREO_BLOCK + 1, 100000,
    };
    const uint32_t intros[] = {0, 1, HEAD - 10, HEAD, HEAD + 5000, 60000};
    for (size_t i = 0; i < sizeof lengths / sizeof lengths[0]; i++) {
        for (int kind = 0; kind < 12; kind++) {
            for (size_t j = 0; j < sizeof intros / sizeof intros[0]; j++) {
                ps_voice_params p = sim_params((ps_play_mode)(kind % 3),
                                               (uint8_t)(1 + kind / 6), 1.0f,
                                               lengths[i] + intros[j]);
                p.loop = p.start + intros[j];
                p.reverse = kind / 3 % 2;
                check_play(&p, 4 * p.end);
            }
        }
    }
}

static void other_frames_are_refused(void) {
    sim_reset(1);
    ps_voice_params p = sim_params(PS_ONESHOT, 2, 1.0f, 50000);
    sim_voice *v = sim_start(&p);
    int16_t out[2];
    CHECK(!v->source.read(v->source.ctx, p.start + 1, out));
    CHECK(v->source.read(v->source.ctx, p.start, out));
    CHECK(!v->source.read(v->source.ctx, p.start, out));
}

static void short_ranges_need_no_reads(void) {
    for (int kind = 0; kind < 6; kind++) {
        sim_reset(1);
        ps_voice_params p =
            sim_params((ps_play_mode)(kind % 3), 2, 1.0f, HEAD);
        p.reverse = kind / 3;
        sim_voice *v = sim_start(&p);
        ps_read_req req;
        CHECK(!ps_stream_next(&S.stream, &req));
        sim_take(v, 3 * HEAD);
        CHECK(!ps_stream_next(&S.stream, &req));
        CHECK_EQ_I64(S.underruns, 0);
        CHECK(ps_stream_may_write(&S.stream));
    }
}

/* A loop beyond the head that fits in the blocks is read once. */
static void short_loops_are_kept(void) {
    for (int kind = 0; kind < 2; kind++) {
        sim_reset(1);
        ps_voice_params p = sim_params(kind ? PS_PINGPONG : PS_LOOP, 2, 1.0f,
                                       HEAD + 30000);
        p.loop = p.end - 50;
        sim_voice *v = sim_start(&p);
        for (int i = 0; i < 2000; i++) {
            sim_serve_all();
            sim_take(v, 100);
        }
        CHECK_EQ_I64(S.reads, 30000 / STEREO_BLOCK + 1);
        CHECK(ps_stream_may_write(&S.stream));

        /* Another voice goes through many blocks, but not through these. */
        p.mode = PS_ONESHOT;
        p.end = 1 << 20;
        sim_voice *other = sim_start(&p);
        for (int i = 0; i < 5000; i++) {
            sim_serve_all();
            sim_take(v, 100);
            sim_take(other, 100);
        }
        CHECK_EQ_I64(S.underruns + S.wrong, 0);
    }
}

static void requests_stay_inside_the_range(void) {
    for (int reverse = 0; reverse < 2; reverse++) {
        sim_reset(1);
        ps_voice_params p = sim_params(PS_PINGPONG, 1, 1.0f, 100000);
        p.loop = 30000;
        p.reverse = (uint8_t)reverse;
        sim_voice *v = sim_start(&p);
        for (int i = 0; i < 3000; i++) {
            while (ps_stream_next(&S.stream, &S.req)) {
                CHECK(S.req.first >= p.start && S.req.frames <= MONO_BLOCK);
                CHECK(S.req.first + S.req.frames <= p.end);
                CHECK_EQ_I64(S.req.id, v->id);
                CHECK_EQ_I64(S.req.channels, 1);
                sim_finish_read();
            }
            sim_take(v, 100);
        }
        CHECK_EQ_I64(S.underruns + S.wrong, 0);
    }
}

/* Reads offered to one stream that does not play. */
static int reads_offered(void) {
    int count = 0;
    while (ps_stream_next(&S.stream, &S.req)) {
        sim_finish_read();
        count++;
    }
    return count;
}

static void blocks_follow_stream_units(void) {
    const struct {
        uint8_t channels;
        float rate;
        int blocks;
    } cases[] = {
        {2, 1.0f, 6},  {1, 1.0f, 3},   {1, 0.25f, 3}, {2, 0.25f, 3},
        {1, 1.01f, 4}, {2, 1.5f, 9},   {2, 2.0f, 12}, {2, 1.01f, 7},
        {2, 4.0f, 24}, {2, 50.0f, 24}, {1, 4.0f, 12},
    };
    for (size_t i = 0; i < sizeof cases / sizeof cases[0]; i++) {
        sim_reset(1);
        ps_voice_params p =
            sim_params(PS_ONESHOT, cases[i].channels, cases[i].rate, 1 << 20);
        sim_start(&p);
        CHECK_EQ_I64(reads_offered(), cases[i].blocks);
    }
}

/* At double speed a voice runs out first even with more frames in hand. */
static void the_voice_that_runs_out_first_is_served_first(void) {
    sim_reset(1);
    ps_voice_params p = sim_params(PS_ONESHOT, 2, 1.0f, 1 << 20);
    sim_voice *slow = sim_start(&p);
    p.rate = 2.0f;
    sim_voice *fast = sim_start(&p);
    sim_take(slow, 5000); /* 14200 frames, 296 ms; fast has 200 ms */
    CHECK(ps_stream_next(&S.stream, &S.req));
    CHECK_EQ_I64(S.req.id, fast->id);
    sim_finish_read(); /* 243 ms */
    CHECK(ps_stream_next(&S.stream, &S.req));
    CHECK_EQ_I64(S.req.id, fast->id);
    sim_finish_read(); /* 285 ms */
    CHECK(ps_stream_next(&S.stream, &S.req));
    CHECK_EQ_I64(S.req.id, fast->id);
    sim_finish_read(); /* 328 ms */
    CHECK(ps_stream_next(&S.stream, &S.req));
    CHECK_EQ_I64(S.req.id, slow->id);
    /* While that read is out, the other stream is still served. */
    ps_read_req second;
    CHECK(ps_stream_next(&S.stream, &second));
    CHECK_EQ_I64(second.id, fast->id);
    ps_read_req third;
    CHECK(!ps_stream_next(&S.stream, &third));
    /* Completions may come in any order. */
    S.fill(second.id, 2, second.first, second.frames, second.dst);
    ps_stream_complete(&S.stream, &second);
    sim_finish_read();
    sim_take(slow, HEAD - 5000 + STEREO_BLOCK);
    sim_take(fast, HEAD + 4 * STEREO_BLOCK);
    CHECK_EQ_I64(S.underruns + S.wrong, 0);
}

static void writes_wait_for_320_ms_in_hand(void) {
    const uint32_t limit = PS_FS / 1000 * PS_STREAM_WRITE_MS;
    for (int served = 0; served < 2; served++) {
        for (int kind = 0; kind < 3; kind++) {
            const float rate = kind == 0 ? 1.0f : kind == 1 ? 0.5f : 2.0f;
            sim_reset(1);
            CHECK(ps_stream_may_write(&S.stream)); /* nothing plays */
            ps_voice_params p = sim_params(PS_ONESHOT, 2, rate, 1 << 20);
            sim_voice *v = sim_start(&p);
            uint32_t in_hand = HEAD;
            if (served) {
                in_hand += STEREO_BLOCK * (uint32_t)reads_offered();
            }
            uint32_t needed = (uint32_t)((float)limit * rate);
            if (in_hand < needed) {
                CHECK(!ps_stream_may_write(&S.stream));
                continue;
            }
            CHECK(ps_stream_may_write(&S.stream));
            sim_take(v, in_hand - needed);
            CHECK(ps_stream_may_write(&S.stream));
            sim_take(v, 1);
            CHECK(!ps_stream_may_write(&S.stream));
            sim_stop(v);
            CHECK(ps_stream_may_write(&S.stream));
            CHECK_EQ_I64(S.underruns, 0);
        }
    }
}

/* Streams with everything fetched do not hold a write back. */
static void finished_streams_do_not_block_writes(void) {
    sim_reset(1);
    ps_voice_params p = sim_params(PS_ONESHOT, 2, 1.0f, HEAD + 5000);
    sim_voice *v = sim_start(&p);
    sim_take(v, HEAD - 100);
    CHECK(!ps_stream_may_write(&S.stream));
    CHECK(ps_stream_next(&S.stream, &S.req));
    sim_finish_read();
    CHECK(!ps_stream_may_write(&S.stream)); /* 904 frames to come */
    CHECK(ps_stream_next(&S.stream, &S.req));
    CHECK(!ps_stream_may_write(&S.stream)); /* not here yet */
    sim_finish_read();
    CHECK(ps_stream_may_write(&S.stream));
    sim_take(v, 5000);
    CHECK(ps_stream_may_write(&S.stream));
    CHECK_EQ_I64(S.underruns + S.wrong, 0);
}

/* The number of blocks that the streams can still take, with nothing
 * playing. Every block must come back in the end. */
static int blocks_available(void) {
    sim_stop_all();
    ps_voice_params p = sim_params(PS_ONESHOT, 2, 4.0f, 1 << 20);
    for (int i = 0; i < 14; i++) {
        sim_start(&p); /* wants 24 */
    }
    int count = reads_offered();
    sim_stop_all();
    return count;
}

static void late_reads_are_discarded(void) {
    sim_reset(1);
    CHECK_EQ_I64(blocks_available(), PS_STREAM_BLOCKS);
    ps_voice_params p = sim_params(PS_ONESHOT, 2, 1.0f, 1 << 20);

    /* The voice ends while its read is out. */
    sim_voice *v = sim_start(&p);
    CHECK(ps_stream_next(&S.stream, &S.req));
    ps_read_req late = S.req;
    sim_stop(v);
    CHECK_EQ_I64(blocks_available(), PS_STREAM_BLOCKS - 1); /* reserved */

    /* Its slot now belongs to another voice, which has a read out too. */
    p.reverse = 1;
    v = sim_start(&p);
    CHECK(ps_stream_next(&S.stream, &S.req));
    CHECK_EQ_I64(S.req.slot, late.slot);
    CHECK(S.req.block != late.block);
    S.fill(late.id, 2, late.first, late.frames, late.dst);
    ps_stream_complete(&S.stream, &late);
    ps_stream_complete(&S.stream, &late); /* once too often */
    sim_finish_read();
    for (int i = 0; i < 1000; i++) {
        sim_serve_all();
        sim_take(v, 100);
    }
    CHECK_EQ_I64(S.underruns + S.wrong, 0);
    CHECK_EQ_I64(blocks_available(), PS_STREAM_BLOCKS);

    /* The voice ends, and the card side hears of it only on completion. */
    v = sim_start(&p);
    CHECK(ps_stream_next(&S.stream, &S.req));
    sim_stop(v);
    v = sim_start(&p);
    sim_finish_read();
    int16_t out[2];
    sim_take(v, HEAD);
    CHECK(!v->source.read(v->source.ctx, v->next, out)); /* not its data */
    CHECK_EQ_I64(S.underruns + S.wrong, 0);
    CHECK_EQ_I64(blocks_available(), PS_STREAM_BLOCKS);
}

/* A slot can be closed and opened many times while the card is busy. */
static void slots_are_reused_during_a_stall(void) {
    sim_reset(1);
    ps_voice_params p = sim_params(PS_LOOP, 2, 1.0f, 1 << 20);
    for (int i = 0; i < 32; i++) {
        sim_start(&p);
    }
    sim_serve_all();
    sim_voice *v = NULL;
    for (int i = 0; i < 200; i++) {
        sim_stop(&S.voices[i % 32]);
        v = sim_start(&p);
        sim_take(v, 10);
    }
    for (int i = 0; i < 1000; i++) {
        sim_serve_all();
        for (int j = 0; j < 32; j++) {
            sim_take(&S.voices[j], 100);
        }
    }
    CHECK_EQ_I64(S.underruns + S.wrong, 0);
    CHECK_EQ_I64(blocks_available(), PS_STREAM_BLOCKS);
}

/* With most blocks held elsewhere, a stream starts with what is free and
 * takes the rest later. */
static void a_short_supply_of_blocks_is_made_up(void) {
    sim_reset(1);
    ps_voice_params p = sim_params(PS_ONESHOT, 2, 4.0f, 1 << 20);
    for (int i = 0; i < 11; i++) {
        sim_start(&p);
    }
    CHECK_EQ_I64(reads_offered(), 11 * 24); /* leaves 24 */
    p.rate = 2.0f;
    sim_start(&p);
    sim_start(&p);
    p.rate = 1.0f;
    sim_voice *v = sim_start(&p);
    CHECK_EQ_I64(reads_offered(), 24);
    sim_take(v, 10000);
    CHECK_EQ_I64(reads_offered(), 0);
    sim_stop(&S.voices[0]);
    int count = reads_offered();
    CHECK_EQ_I64(count, 6); /* the 6 that were missing */
    for (int i = 0; i < 1000; i++) {
        sim_serve_all();
        sim_take(v, 100);
    }
    CHECK_EQ_I64(S.underruns + S.wrong, 0);
}

/* A voice in an early slot needs a block, and only a voice in a later slot
 * has one to give: by ending, or by having played it. */
static void a_block_freed_by_a_later_slot_is_used_at_once(void) {
    for (int ends = 0; ends < 2; ends++) {
        sim_reset(1);
        ps_voice_params p = sim_params(PS_ONESHOT, 2, 4.0f, 1 << 20);
        ps_voice_params slow = sim_params(PS_ONESHOT, 2, 1.0f, 1 << 20);
        sim_voice *first = sim_start(&slow); /* holds slot 0 for now */
        for (int i = 0; i < PS_STREAM_BLOCKS / 24; i++) {
            sim_start(&p);
        }
        sim_stop(first);
        CHECK_EQ_I64(reads_offered(), PS_STREAM_BLOCKS);
        sim_voice *late = sim_start(&slow); /* slot 0, nothing left for it */
        CHECK_EQ_I64(reads_offered(), 0);
        if (ends) {
            sim_stop(&S.voices[1]);
        } else {
            sim_take(&S.voices[1], HEAD + STEREO_BLOCK);
        }
        CHECK(ps_stream_next(&S.stream, &S.req));
        CHECK_EQ_I64(S.req.id, late->id); /* it runs out first */
        CHECK_EQ_I64(S.underruns + S.wrong, 0);
    }
}

/* A loop held for days: moves the counters to just before 2^32 frames. */
static void counters_may_wrap(void) {
    for (int channels = 1; channels <= 2; channels++) {
        sim_reset(1);
        ps_voice_params p =
            sim_params(PS_PINGPONG, (uint8_t)channels, 1.0f, 300001);
        sim_voice *v = sim_start(&p);
        ps_stream_slot *slot = &S.stream.slots[0];
        CHECK(ps_stream_next(&S.stream, &S.req));
        CHECK_EQ_I64(slot->given, 1);
        const uint32_t ring = 32u << slot->plan.shift; /* one ring of blocks */
        const uint32_t moved = 0u - 2 * ring;
        slot->played += moved;
        slot->filled += moved;
        slot->given += moved >> slot->plan.shift;
        slot->returned += moved >> slot->plan.shift;
        sim_finish_read();
        for (int i = 0; i < 20000; i++) {
            sim_serve_all();
            sim_take(v, 100);
            CHECK(ps_stream_may_write(&S.stream));
        }
        CHECK(slot->played < moved); /* it did wrap */
        CHECK_EQ_I64(S.underruns + S.wrong, 0);
        CHECK_EQ_I64(blocks_available(), PS_STREAM_BLOCKS);
    }
}

static void what_cannot_play_is_refused(void) {
    sim_reset(1);
    const ps_voice_params good = sim_params(PS_LOOP, 2, 1.0f, 50000);
    ps_voice_params bad[6];
    for (int i = 0; i < 6; i++) {
        bad[i] = good;
    }
    bad[0].end = bad[0].start;
    bad[1].rate = 0.0f;
    bad[2].rate = -1.0f;
    bad[3].loop = bad[3].end;
    bad[4].loop = bad[4].start - 1;
    bad[5].rate = NAN;
    static ps_pool pool;
    memset(&pool, 0, sizeof pool);
    ps_stream_sample sample = {1, sim_heads[0], 1000, HEAD};
    ps_source source;
    for (int i = 0; i < 6; i++) {
        CHECK(!ps_stream_open(&S.stream, &sample, &bad[i], &source));
        CHECK_EQ_I64(ps_pool_trigger(&pool, &source, &bad[i], 1.0f, 0), -1);
    }
    CHECK_EQ_I64(pool.underruns + pool.dropped, 0);

    for (int i = 0; i < PS_STREAM_SLOTS; i++) {
        CHECK(sim_start(&good) != NULL);
    }
    CHECK(!ps_stream_open(&S.stream, &sample, &good, &source));
    CHECK_EQ_I64(ps_pool_trigger(&pool, &source, &good, 1.0f, 0), -1);
    CHECK_EQ_I64(pool.underruns, 1);
    sim_stop(&S.voices[5]);
    CHECK(ps_stream_open(&S.stream, &sample, &good, &source));
    CHECK(ps_pool_trigger(&pool, &source, &good, 1.0f, 0) > 0);
}

int main(void) {
    every_order_delivers_the_right_frames();
    other_frames_are_refused();
    short_ranges_need_no_reads();
    short_loops_are_kept();
    requests_stay_inside_the_range();
    blocks_follow_stream_units();
    the_voice_that_runs_out_first_is_served_first();
    writes_wait_for_320_ms_in_hand();
    finished_streams_do_not_block_writes();
    late_reads_are_discarded();
    slots_are_reused_during_a_stall();
    a_short_supply_of_blocks_is_made_up();
    a_block_freed_by_a_later_slot_is_used_at_once();
    counters_may_wrap();
    what_cannot_play_is_refused();
    return TEST_RESULT();
}
