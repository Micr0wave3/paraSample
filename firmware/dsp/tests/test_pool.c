#include <stdint.h>
#include <string.h>

#include "ps_pool.h"
#include "test.h"

#define NOTES 4096
#define LEVEL 0.03125f /* 1/32, so that 32 voices sum to one */
#define VALUE 16384
#define VOICE_PEAK (VALUE * (1 << 12) / 32) /* one voice, in Q4.27 */
#define FADE_BLOCKS ((PS_VOICE_FADE + PS_BLOCK - 1) / PS_BLOCK)

/* One source per note, so that every note can be followed. */
typedef struct {
    int16_t value;
    uint32_t fail_at;
    long reads;
    int done;
} note;

static note notes[NOTES];
static int note_count;
static ps_pool pool;
static ps_block buses[2];

static bool note_read(void *ctx, uint32_t frame, int16_t out[2]) {
    note *n = ctx;
    n->reads++;
    out[0] = n->value;
    out[1] = n->value;
    return frame < n->fail_at;
}

static void note_done(void *ctx) {
    ((note *)ctx)->done++;
}

static void reset(void) {
    memset(notes, 0, sizeof notes);
    memset(&pool, 0, sizeof pool);
    note_count = 0;
}

/* A held loop with a short attack, so that starts are smooth too. */
static ps_voice_params held(uint8_t channels, float rate) {
    ps_voice_params p = {0};
    p.end = 1000;
    p.rate = rate;
    p.level = LEVEL;
    p.attack_s = 0.005f;
    p.release_s = 0.005f;
    p.mode = PS_LOOP;
    p.channels = channels;
    return p;
}

static int trigger_from(note *n, const ps_voice_params *p, uint8_t group) {
    ps_source source = {note_read, n, note_done, NULL};
    return ps_pool_trigger(&pool, &source, p, 1.0f, group);
}

static note *new_note(void) {
    note *n = &notes[note_count++];
    n->value = VALUE;
    n->fail_at = UINT32_MAX;
    return n;
}

static int trigger(const ps_voice_params *p, uint8_t group) {
    return trigger_from(new_note(), p, group);
}

static void render(int blocks) {
    for (int i = 0; i < blocks; i++) {
        memset(buses, 0, sizeof buses);
        ps_pool_render(&pool, buses);
    }
}

static int playing(void) {
    int count = 0;
    for (int i = 0; i < PS_POOL_SLOTS; i++) {
        count += pool.slots[i].used && !pool.slots[i].stolen;
    }
    return count;
}

/* Renders and returns the largest step between samples of bus 0, starting
 * from *last. */
static long render_step(int blocks, int32_t *last) {
    long worst = 0;
    for (int b = 0; b < blocks; b++) {
        render(1);
        for (int i = 0; i < PS_BLOCK; i++) {
            long step = labs((long)buses[0].l[i] - (long)*last);
            worst = step > worst ? step : worst;
            *last = buses[0].l[i];
        }
    }
    return worst;
}

static void next_stereo_voice_steals_the_oldest(void) {
    reset();
    ps_voice_params p = held(2, 1.0f);
    for (int i = 0; i < 32; i++) {
        CHECK(trigger(&p, 0) > 0);
    }
    CHECK_EQ_I64(playing(), 32);
    CHECK(ps_pool_units(&pool) == 32.0f);
    int32_t last = 0;
    render_step(20, &last);
    CHECK(labs((long)last - 32L * VOICE_PEAK) < 64);

    for (int i = 32; i < 35; i++) {
        CHECK(trigger(&p, 0) > 0);
        CHECK_EQ_I64(playing(), 32);
        CHECK(ps_pool_units(&pool) == 32.0f);
        CHECK_EQ_I64(notes[i - 32].done, 0); /* still fading */
        /* One voice fades out while another fades in. */
        CHECK(render_step(FADE_BLOCKS, &last) <= VOICE_PEAK / 240 + 64);
        CHECK_EQ_I64(notes[i - 32].done, 1);
        CHECK_EQ_I64(notes[i - 31].done, 0);
    }
    CHECK_EQ_I64(pool.dropped, 0);
    CHECK_EQ_I64(pool.underruns, 0);
}

static void mono_stops_at_32_voices(void) {
    reset();
    ps_voice_params p = held(1, 1.0f);
    for (int i = 0; i < 64; i++) {
        CHECK(trigger(&p, 0) > 0);
        render(FADE_BLOCKS);
        CHECK_EQ_I64(playing(), i < 32 ? i + 1 : 32);
        CHECK(ps_pool_units(&pool) == 0.5f * (float)playing());
    }
    for (int i = 0; i < 64; i++) {
        CHECK_EQ_I64(notes[i].done, i < 32);
    }
    CHECK_EQ_I64(pool.dropped, 0);
}

static void a_full_pool_drops_the_new_note(void) {
    reset();
    ps_voice_params p = held(1, 1.0f);
    int32_t last = 0;
    /* All 32 sound at full level before 32 more arrive at once. */
    p.attack_s = 0.0f;
    for (int i = 0; i < 32; i++) {
        trigger(&p, 0);
    }
    render_step(4, &last);
    p.attack_s = 0.005f;
    for (int i = 32; i < 64; i++) {
        int handle = trigger(&p, 0);
        CHECK_EQ_I64(handle > 0, i < 48);
        CHECK_EQ_I64(notes[i].done, i >= 48);
        CHECK_EQ_I64(playing(), 32);
    }
    CHECK_EQ_I64(pool.dropped, 16);
    CHECK(render_step(FADE_BLOCKS, &last) <= 16L * (VOICE_PEAK / 240 + 8));
    for (int i = 0; i < 64; i++) {
        CHECK_EQ_I64(notes[i].done, i < 16 || i >= 48);
    }
    CHECK(trigger(&p, 0) > 0); /* slots are free again */
}

static void units_follow_rate_and_channels(void) {
    const struct {
        uint8_t channels;
        float rate, units;
    } cases[] = {
        {2, 1.0f, 1.0f}, {2, 2.0f, 2.0f}, {1, 1.0f, 0.5f},
        {1, 0.5f, 0.25f}, {2, 4.0f, 4.0f}, {2, 9.0f, 4.0f}, {1, 64.0f, 2.0f},
    };
    for (size_t i = 0; i < sizeof cases / sizeof cases[0]; i++) {
        reset();
        ps_voice_params p = held(cases[i].channels, cases[i].rate);
        CHECK(trigger(&p, 0) > 0);
        CHECK(ps_pool_units(&pool) == cases[i].units);
    }
}

static void rate_is_limited_to_four(void) {
    reset();
    ps_voice_params p = held(1, 16.0f);
    p.mode = PS_ONESHOT;
    p.end = 1280;
    p.attack_s = 0.0f;
    trigger(&p, 0);
    render(1280 / 4 / PS_BLOCK - 1);
    CHECK_EQ_I64(notes[0].done, 0);
    render(2);
    CHECK_EQ_I64(notes[0].done, 1);
    CHECK_EQ_I64(notes[0].reads, 1280); /* no frame is skipped */
}

static void one_note_may_steal_several(void) {
    reset();
    ps_voice_params small = held(2, 1.0f), large = held(2, 4.0f);
    for (int i = 0; i < 31; i++) {
        trigger(&small, 0);
    }
    CHECK(trigger(&large, 0) > 0);
    CHECK_EQ_I64(playing(), 29); /* 28 + 4 units */
    CHECK(ps_pool_units(&pool) == 32.0f);
    render(FADE_BLOCKS);
    for (int i = 0; i < 32; i++) {
        CHECK_EQ_I64(notes[i].done, i < 3);
    }
}

static void mute_group_cuts_its_partner(void) {
    reset();
    ps_voice_params p = held(2, 1.0f);
    trigger(&p, 0);
    trigger(&p, 1);
    trigger(&p, 2);
    trigger(&p, 0);
    int32_t last = 0;
    render_step(10, &last);
    trigger(&p, 1);
    CHECK_EQ_I64(playing(), 4);
    CHECK(ps_pool_units(&pool) == 4.0f);
    CHECK(render_step(FADE_BLOCKS, &last) <= VOICE_PEAK / 240 + 64);
    const int done[] = {0, 1, 0, 0, 0};
    for (int i = 0; i < 5; i++) {
        CHECK_EQ_I64(notes[i].done, done[i]);
    }
    trigger(&p, 0); /* group 0 mutes nothing */
    CHECK_EQ_I64(playing(), 5);
}

static void handles_release_their_own_note_only(void) {
    reset();
    ps_voice_params p = held(1, 1.0f);
    int first = trigger(&p, 0);
    render(10);
    ps_pool_release(&pool, -1);
    ps_pool_release(&pool, 0);
    ps_pool_release(&pool, first + 1); /* a slot never used */
    render(FADE_BLOCKS + 1);
    CHECK_EQ_I64(notes[0].done, 0);
    ps_pool_release(&pool, first);
    CHECK_EQ_I64(playing(), 1); /* counts until it ends */
    render(FADE_BLOCKS + 1);
    CHECK_EQ_I64(notes[0].done, 1);
    CHECK_EQ_I64(playing(), 0);

    int second = trigger(&p, 0); /* reuses the slot */
    CHECK(second > 0 && second != first);
    render(10);
    ps_pool_release(&pool, first);
    render(FADE_BLOCKS + 1);
    CHECK_EQ_I64(notes[1].done, 0);
    ps_pool_release(&pool, second);
    render(FADE_BLOCKS + 1);
    CHECK_EQ_I64(notes[1].done, 1);
}

static void voices_go_to_their_bus(void) {
    reset();
    ps_voice_params p = held(1, 1.0f);
    p.attack_s = 0.0f;
    trigger(&p, 0);
    p.bus = 1;
    trigger(&p, 0);
    trigger(&p, 0);
    for (int i = 0; i < PS_BLOCK; i++) {
        buses[0].l[i] = 7;
        buses[1].l[i] = 9;
    }
    ps_pool_render(&pool, buses); /* adds, does not clear */
    CHECK_EQ_I64(buses[0].l[5], VOICE_PEAK + 7);
    CHECK_EQ_I64(buses[1].l[5], 2 * VOICE_PEAK + 9);

    p.bus = 2;
    CHECK_EQ_I64(trigger(&p, 0), -1);
    CHECK_EQ_I64(notes[3].done, 1);
    CHECK_EQ_I64(playing(), 3);
}

static void a_note_that_cannot_start_disturbs_nothing(void) {
    reset();
    ps_voice_params p = held(2, 1.0f);
    for (int i = 0; i < 32; i++) {
        trigger(&p, 1);
    }
    CHECK_EQ_I64(playing(), 1); /* each cut the one before it */
    reset();
    for (int i = 0; i < 32; i++) {
        trigger(&p, 0);
    }
    ps_voice_params empty = p;
    empty.end = 0;
    CHECK_EQ_I64(trigger(&empty, 0), -1);
    CHECK_EQ_I64(notes[32].done, 1);
    CHECK_EQ_I64(pool.underruns, 0);

    note *n = new_note();
    n->fail_at = 0;
    CHECK_EQ_I64(trigger_from(n, &p, 0), -1);
    CHECK_EQ_I64(n->done, 1);
    CHECK_EQ_I64(pool.underruns, 1);

    ps_source plain = {note_read, new_note(), NULL, NULL};
    CHECK_EQ_I64(ps_pool_trigger(&pool, &plain, &empty, 1.0f, 0), -1);
    CHECK_EQ_I64(playing(), 32);
    CHECK_EQ_I64(pool.dropped, 0);
}

static void underruns_add_up(void) {
    reset();
    ps_voice_params p = held(1, 1.0f);
    for (int i = 0; i < 3; i++) {
        note *n = new_note();
        n->fail_at = 100 + 100 * (uint32_t)i;
        trigger_from(n, &p, 0);
    }
    trigger(&p, 0);
    render(30);
    CHECK_EQ_I64(pool.underruns, 3);
    CHECK_EQ_I64(playing(), 1);
}

/* Random notes, releases and pauses against the pool's promises. */
static void random_playing_keeps_the_limits(void) {
    reset();
    uint32_t seed = 12345;
    int handles[NOTES];
    int32_t last = 0;
    int refused = 0;
    for (int i = 0; i < NOTES; i++) {
        seed = seed * 1664525u + 1013904223u;
        uint32_t r = seed >> 8;
        ps_voice_params p =
            held((uint8_t)(1 + (r & 1)), 0.25f * (float)(1 + (r >> 1) % 16));
        if ((r >> 5) % 4 == 0) {
            p.mode = PS_ONESHOT;
            p.end = 40 + (r >> 7) % 960;
            p.declick = 1;
        }
        handles[i] = trigger(&p, (r >> 6) % 8 == 0 ? 1 : 0);
        refused += handles[i] < 0;
        if (r % 3 == 0) {
            ps_pool_release(&pool, handles[r % (uint32_t)(i + 1)]);
        }
        CHECK(playing() <= PS_VOICES);
        CHECK(ps_pool_units(&pool) <= 32.0f);
        /* Every one of 48 voices ramping at once is the most there can be;
         * a one-shot's end fade is the steepest ramp. */
        CHECK(render_step((int)((r >> 9) % 4), &last) <=
              48L * (VOICE_PEAK / PS_VOICE_DECLICK + 8));
    }
    CHECK_EQ_I64(pool.dropped, refused);
    for (int i = 0; i < NOTES; i++) {
        ps_pool_release(&pool, handles[i]);
    }
    render(60);
    for (int i = 0; i < NOTES; i++) {
        CHECK_EQ_I64(notes[i].done, 1);
    }
    CHECK_EQ_I64(playing(), 0);
    CHECK_EQ_I64(pool.underruns, 0);
}

int main(void) {
    next_stereo_voice_steals_the_oldest();
    mono_stops_at_32_voices();
    a_full_pool_drops_the_new_note();
    units_follow_rate_and_channels();
    rate_is_limited_to_four();
    one_note_may_steal_several();
    mute_group_cuts_its_partner();
    handles_release_their_own_note_only();
    voices_go_to_their_bus();
    a_note_that_cannot_start_disturbs_nothing();
    underruns_add_up();
    random_playing_keeps_the_limits();
    return TEST_RESULT();
}
