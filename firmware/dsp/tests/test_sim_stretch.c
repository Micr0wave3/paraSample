/* Stretched voices in the pool, played from the model card. */
#include <math.h>

#include "stream_sim.h"

#define PERIOD 4800 /* of the sine that every sample is */
#define PEAK 16384
#define LEVEL 0.03125f
#define VOICE_PEAK ((double)PEAK * (1 << 12) * (double)LEVEL)
#define SLOPE (VOICE_PEAK * 6.283185307179586 / PERIOD)

static int16_t sine[PERIOD];

static void fill_sine(uint32_t id, int channels, uint32_t first,
                      uint32_t frames, int16_t *dst) {
    (void)id;
    for (uint32_t i = 0; i < frames; i++) {
        for (int c = 0; c < channels; c++) {
            *dst++ = sine[(first + i) % PERIOD];
        }
    }
}

/* The same samples from memory, never late. */
static int done_count;

static bool ideal_read(void *ctx, uint32_t frame, int16_t out[2]) {
    (void)ctx;
    out[0] = out[1] = sine[frame % PERIOD];
    return true;
}
static void ideal_done(void *ctx) {
    (void)ctx;
    done_count++;
}
static const ps_source ideal = {ideal_read, NULL, ideal_done, NULL};

static ps_pool pool, reference;
static int32_t last;
static double step; /* largest change between samples */

static void reset(void) {
    sim_reset(3);
    S.fill = fill_sine;
    memset(&pool, 0, sizeof pool);
    memset(&reference, 0, sizeof reference);
    done_count = 0;
    last = 0;
    step = 0.0;
}

static void render_one(ps_pool *p, ps_block buses[2]) {
    memset(buses, 0, 2 * sizeof *buses);
    ps_pool_render(p, buses);
    for (int i = 0; i < PS_BLOCK; i++) {
        step = fmax(step, fabs((double)buses[0].l[i] - (double)last));
        last = buses[0].l[i];
    }
}

static void render(int blocks) {
    ps_block buses[2];
    for (int i = 0; i < blocks; i++) {
        render_one(&pool, buses);
    }
}

static ps_voice_params held(uint8_t channels, float rate) {
    ps_voice_params p = sim_params(PS_LOOP, channels, rate, 10 * PERIOD);
    p.start = p.loop = 0;
    p.end = 10 * PERIOD;
    p.level = LEVEL;
    p.attack_s = 0.005f;
    p.release_s = 0.005f;
    return p;
}

static int stretched(const ps_voice_params *p, uint8_t group, float time,
                     float pitch) {
    return ps_pool_trigger_stretched(&pool, &ideal, p, 1.0f, group, time,
                                     pitch, PS_STRETCH_TONAL);
}

/* Voices that are stretched now, fading ones apart. */
static int counted(bool fading) {
    int count = 0;
    for (int i = 0; i < PS_POOL_SLOTS; i++) {
        const ps_pool_slot *slot = &pool.slots[i];
        count += slot->used && slot->stretch && slot->stolen == fading;
    }
    return count;
}

static void the_ninth_plays_without_stretch(void) {
    reset();
    ps_voice_params p = held(1, 1.0f);
    int first = 0;
    for (int i = 0; i < PS_STRETCH_VOICES; i++) {
        int handle = stretched(&p, 0, 2.0f, 1.0f);
        CHECK(handle > 0);
        first = i == 0 ? handle : first;
    }
    render(100);
    CHECK_EQ_I64(counted(false), PS_STRETCH_VOICES);
    CHECK_EQ_I64(pool.unstretched, 0);

    /* It keeps its pitch, costs what a plain voice costs, and all go on. */
    int ninth = stretched(&p, 0, 0.5f, 1.5f);
    CHECK(ninth > 0);
    CHECK_EQ_I64(pool.unstretched, 1);
    CHECK_EQ_I64(counted(false), PS_STRETCH_VOICES);
    ps_pool_slot *slot = &pool.slots[ninth % PS_POOL_SLOTS];
    CHECK(slot->stretch == NULL);
    CHECK(slot->voice.params.rate == 1.5f);
    CHECK_EQ_I64(slot->units, ps_units_q16(1, 1.5f));
    step = 0.0;
    render(100);
    CHECK(step <= 8 * 2.0 * SLOPE + VOICE_PEAK / 48);
    CHECK_EQ_I64(done_count, 0);
    ps_pool_set_stretch(&pool, ninth, 2.0f, 0.5f);
    CHECK(slot->voice.params.rate == 0.5f);
    CHECK_EQ_I64(slot->units, ps_units_q16(1, 0.5f));

    /* Once one has gone, the next note is stretched again. */
    ps_pool_release(&pool, first);
    render(20);
    CHECK(stretched(&p, 0, 2.0f, 1.0f) > 0);
    CHECK_EQ_I64(counted(false), PS_STRETCH_VOICES);
}

/* The ninth note ends without a cut, whatever its params say about it. */
static void the_ninth_one_shot_ends_without_a_click(void) {
    reset();
    ps_voice_params held_note = held(1, 1.0f);
    ps_pool_trigger_stretched(&reference, &ideal, &held_note, 1.0f, 0, 1.0f,
                              1.0f, PS_STRETCH_TONAL);
    for (int i = 0; i < PS_STRETCH_VOICES; i++) {
        stretched(&held_note, 0, 1.0f, 1.0f);
    }
    for (int i = 0; i < PS_POOL_SLOTS; i++) {
        pool.slots[i].voice.gain_l = pool.slots[i].voice.gain_r = 0;
    }
    ps_voice_params p = held(1, 1.0f);
    p.mode = PS_ONESHOT;
    p.end = PERIOD + PERIOD / 4; /* ends on a peak */
    p.declick = 0;
    stretched(&p, 0, 1.0f, 1.0f);
    CHECK_EQ_I64(pool.unstretched, 1);
    step = 0.0;
    render(300);
    CHECK_EQ_I64(done_count, 1);
    CHECK(last == 0);
    CHECK(step <= VOICE_PEAK / 40);
}

/* Cutting a stretched note with another needs the spare state. */
static void one_spare_state_covers_a_fade(void) {
    reset();
    ps_voice_params p = held(2, 1.0f);
    for (int i = 0; i < PS_STRETCH_VOICES; i++) {
        stretched(&p, (uint8_t)(i + 1), 1.5f, 1.0f);
    }
    render(50);
    stretched(&p, 3, 1.5f, 1.0f);
    CHECK_EQ_I64(pool.unstretched, 0);
    CHECK_EQ_I64(counted(false), PS_STRETCH_VOICES);
    CHECK_EQ_I64(counted(true), 1);
    stretched(&p, 4, 1.5f, 1.0f); /* the spare is still fading */
    CHECK_EQ_I64(pool.unstretched, 1);
    CHECK_EQ_I64(counted(true), 2);
    render(20);
    CHECK_EQ_I64(counted(true), 0);
    stretched(&p, 5, 1.5f, 1.0f);
    CHECK_EQ_I64(pool.unstretched, 1);
    CHECK_EQ_I64(done_count, 2);
}

static void notes_end_once_and_without_a_click(void) {
    const float ratios[][2] = {{0.5f, 1.0f}, {2.0f, 2.0f}, {1.0f, 0.5f}};
    for (int r = 0; r < 3; r++) {
        for (int kind = 0; kind < 3; kind++) {
            reset();
            ps_voice_params p = held(1, 1.0f);
            if (kind == 0) { /* runs out, ending on a peak */
                p.mode = PS_ONESHOT;
                p.end = PERIOD + PERIOD / 4;
            } else if (kind == 1) { /* a one-shot that ignores note off */
                p.mode = PS_ONESHOT;
                p.end = 4 * PERIOD;
            } else {
                p.gate = 1;
            }
            int handle = stretched(&p, 0, ratios[r][0], ratios[r][1]);
            render(20);
            ps_pool_release(&pool, handle);
            int blocks = 0;
            while (done_count == 0 && blocks < 3000) {
                render(1);
                blocks++;
            }
            render(10);
            CHECK_EQ_I64(done_count, 1);
            CHECK_EQ_I64(pool.underruns, 0);
            CHECK_EQ_I64(counted(false) + counted(true), 0);
            CHECK(last == 0);
            CHECK(step <= VOICE_PEAK / 40);
            if (kind == 1) { /* it played to its end */
                double length = 4.0 * PERIOD * (double)ratios[r][0];
                CHECK(fabs((blocks + 20) * PS_BLOCK - length) <
                      0.02 * length);
            } else if (kind == 2) {
                CHECK(blocks <= 9);
            }
        }
    }
}

static void stretched_voices_cost_what_they_read(void) {
    reset();
    ps_voice_params p = held(2, 1.0f);
    int first = stretched(&p, 0, 0.5f, 1.0f); /* 2 units */
    CHECK(ps_pool_units(&pool) == 2.0f);
    for (int i = 0; i < 30; i++) {
        ps_pool_trigger(&pool, &ideal, &p, 1.0f, 0);
    }
    CHECK(ps_pool_units(&pool) == 32.0f);
    CHECK_EQ_I64(done_count, 0);

    /* Slower takes less; faster again steals the oldest others. */
    ps_pool_set_stretch(&pool, first, 2.0f, 2.0f);
    CHECK(ps_pool_units(&pool) == 30.5f);
    ps_pool_set_stretch(&pool, first, 0.5f, 1.0f);
    CHECK(ps_pool_units(&pool) == 32.0f);
    ps_pool_trigger(&pool, &ideal, &p, 1.0f, 0); /* steals the first */
    CHECK(pool.slots[first % PS_POOL_SLOTS].stolen);
    CHECK(ps_pool_units(&pool) == 31.0f);
    int second = stretched(&p, 0, 1.0f, 1.0f);
    CHECK(ps_pool_units(&pool) == 32.0f);
    ps_pool_set_stretch(&pool, second, 0.5f, 1.0f);
    CHECK(ps_pool_units(&pool) == 32.0f);
    CHECK(!pool.slots[second % PS_POOL_SLOTS].stolen);

    /* A rate of 4 is brought down to 2, so consumption stays within 4. */
    reset();
    p.rate = 4.0f;
    int fast = stretched(&p, 0, 0.5f, 2.0f);
    CHECK(pool.slots[fast % PS_POOL_SLOTS].voice.params.rate == 2.0f);
    CHECK(ps_pool_units(&pool) == 4.0f);
}

/* The stream is told how fast the stretch takes its frames. */
static void the_stream_follows_the_time_ratio(void) {
    const float times[] = {1.0f, 0.5f, 2.0f};
    const int blocks[] = {6, 12, 3};
    for (int t = 0; t < 3; t++) {
        reset();
        ps_voice_params p = sim_params(PS_ONESHOT, 2, 1.0f, 1 << 20);
        ps_source source;
        sim_open(&p, sim_heads[0], 1, &source);
        ps_pool_trigger_stretched(&pool, &source, &p, 1.0f, 0, times[t],
                                  1.0f, PS_STRETCH_TONAL);
        /* 400 ms of head: enough for a write only at half consumption. */
        CHECK(ps_stream_may_write(&S.stream) == (times[t] >= 1.0f));
        int reads = 0;
        while (ps_stream_next(&S.stream, &S.req)) {
            sim_finish_read();
            reads++;
        }
        CHECK_EQ_I64(reads, blocks[t]);
    }
}

static int trigger_both(const ps_voice_params *p, uint8_t group, float time,
                        float pitch) {
    ps_source source;
    int slot = 0;
    while (slot < PS_STREAM_SLOTS - 1 &&
           S.stream.slots[slot].session % 2 != 0) {
        slot++;
    }
    sim_open(p, sim_heads[slot], 1, &source);
    int handle = ps_pool_trigger_stretched(&pool, &source, p, 1.0f, group,
                                           time, pitch, PS_STRETCH_TONAL);
    ps_pool_trigger_stretched(&reference, &ideal, p, 1.0f, group, time,
                              pitch, PS_STRETCH_TONAL);
    return handle;
}

/* A ratio from low to 2. */
static float random_ratio(uint32_t *seed, float low) {
    low = low < 0.5f ? 0.5f : low;
    return low + (2.0f - low) * (float)(sim_random(seed) % 101) / 100.0f;
}

/* Random notes and ratio changes for a minute while recording: the card
 * keeps up, and the output is that of samples from memory. */
static void random_playing_from_the_card_is_exact(void) {
    reset();
    S.recording = true;
    S.stall_one_in = 32;
    uint32_t seed = 11;
    int wait = 0, notes = 0, handle = 0;
    float rate = 1.0f;
    bool same = true;
    for (int b = 0; b < 60 * SIM_BLOCKS_PER_SECOND; b++) {
        while (wait-- == 0) {
            /* As in test_sim_audio, no note that reads fast starts during a
             * write. */
            float fastest = S.op == SIM_WRITE ? SIM_SAFE_RATE : 2.0f;
            ps_voice_params p = sim_random_params(&seed, SIM_SAFE_RATE,
                                                  PERIOD);
            p.level = LEVEL;
            p.attack_s = 0.005f;
            rate = p.rate;
            float time = random_ratio(&seed, rate / fastest);
            float pitch = random_ratio(&seed, 0.5f);
            if (rate * pitch > fastest) {
                pitch = fastest / rate;
            }
            handle = trigger_both(&p, sim_random(&seed) % 8 == 0, time,
                                  pitch);
            CHECK(handle > 0);
            notes++;
            wait = (int)(sim_random(&seed) % (SIM_BLOCKS_PER_SECOND / 4));
        }
        if (sim_random(&seed) % 100 == 0 && S.op != SIM_WRITE) {
            float time = random_ratio(&seed, rate / SIM_SAFE_RATE);
            float pitch = random_ratio(&seed, 0.5f);
            if (rate * pitch > SIM_SAFE_RATE) {
                pitch = SIM_SAFE_RATE / rate;
            }
            ps_pool_set_stretch(&pool, handle, time, pitch);
            ps_pool_set_stretch(&reference, handle, time, pitch);
        }
        ps_block buses[2], expected[2];
        render_one(&reference, expected);
        render_one(&pool, buses);
        same = same && memcmp(buses, expected, sizeof expected) == 0;
        sim_pass();
    }
    sim_report("random stretched playing");
    printf("%d notes, %u of them without stretch\n", notes,
           (unsigned)pool.unstretched);
    CHECK_EQ_I64(pool.underruns, 0);
    CHECK_EQ_I64(pool.dropped, 0);
    CHECK(same);
}

/* The most that any voice compares in one block, and all of them. */
static void measure_search(ps_stretch_mode mode, int apart, float time,
                           float pitch, uint32_t *voice, uint32_t *all) {
    reset();
    ps_voice_params p = held(2, 1.0f);
    uint32_t before[PS_STRETCH_STATES] = {0};
    uint32_t seed = 21;
    int started = 0, wait = 0;
    *voice = *all = 0;
    for (int b = 0; b < 6000; b++) {
        while (started < PS_STRETCH_VOICES && wait == 0) {
            ps_pool_trigger_stretched(&pool, &ideal, &p, 1.0f, 0, time,
                                      pitch, mode);
            started++;
            wait = apart ? 1 + (int)(sim_random(&seed) % 40) : 0;
        }
        wait -= wait > 0;
        render(1);
        uint32_t block = 0;
        for (int i = 0; i < PS_STRETCH_STATES; i++) {
            uint32_t terms = pool.stretch[i].terms - before[i];
            before[i] = pool.stretch[i].terms;
            *voice = terms > *voice ? terms : *voice;
            block += terms;
        }
        *all = block > *all ? block : *all;
    }
}

static void the_search_is_spread_out(void) {
    const float ratios[][2] = {
        {1.0f, 1.0f}, {0.5f, 2.0f}, {2.0f, 2.0f}, {0.5f, 0.5f}, {1.25f, 0.8f}};
    for (int mode = PS_STRETCH_TONAL; mode <= PS_STRETCH_BEATS; mode++) {
        uint32_t most_voice = 0, most_all = 0;
        for (int r = 0; r < 5; r++) {
            for (int apart = 0; apart < 2; apart++) {
                uint32_t voice, all;
                measure_search((ps_stretch_mode)mode, apart, ratios[r][0],
                               ratios[r][1], &voice, &all);
                most_voice = voice > most_voice ? voice : most_voice;
                most_all = all > most_all ? all : most_all;
            }
        }
        printf("search, mode %d: at most %u terms in a block for a voice, %u "
               "for all\n",
               mode, (unsigned)most_voice, (unsigned)most_all);
        CHECK(most_voice > 0 && most_voice <= 3200);
        CHECK(most_all <= 8 * 3200);
    }
}

/* One source per state, so that reads can be counted. */
static uint32_t frames_read;

static bool counted_read(void *ctx, uint32_t frame, int16_t out[2]) {
    (void)ctx;
    frames_read++;
    /* With an attack every 900 frames, which cuts segments short. */
    out[0] = out[1] = frame % 900 < 60 ? (int16_t)((frame & 1) ? 20000 : -20000)
                                       : (int16_t)(sine[frame % PERIOD] / 4);
    return true;
}

/* What eight voices together may read in a block, trigger calls included, and
 * what reads and search terms may add up to in one; see ps_stretch.h. */
#define TRIGGER_READS 64
#define BLOCK_READS 2000
#define BLOCK_WORK 19600

typedef struct {
    uint32_t trigger, reads, terms, both, both_reads;
} load;

/* Eight voices, started together or at random times and started again as
 * they end, for 400 blocks. */
static void measure_load(int mix, float time, float pitch, float rate,
                         int apart, uint32_t seed, load *most) {
    static const struct {
        uint32_t frames, loop;
        ps_play_mode mode;
    } samples[] = {
        {100000, 0, PS_ONESHOT}, {200, 0, PS_ONESHOT},
        {1500, 0, PS_ONESHOT},   {50000, 0, PS_LOOP},
        {5000, 4700, PS_LOOP},   {700, 100, PS_PINGPONG},
    };
    static const ps_source counted = {counted_read, NULL, NULL, NULL};
    reset();
    uint32_t before[PS_STRETCH_STATES] = {0};
    int started = 0, wait = 0;
    for (int b = 0; b < 400; b++) {
        uint32_t reads = frames_read;
        int live = 0;
        for (int i = 0; i < PS_POOL_SLOTS; i++) {
            live += pool.slots[i].used && pool.slots[i].stretch;
        }
        while (live < PS_STRETCH_VOICES && wait == 0) {
            int k = apart ? (int)(sim_random(&seed) % 6) : started % 6;
            ps_voice_params p =
                sim_params(samples[k].mode, 2, rate, samples[k].frames);
            p.start = 0;
            p.loop = samples[k].loop;
            p.end = samples[k].frames;
            p.level = LEVEL;
            ps_stretch_mode mode =
                (ps_stretch_mode)(mix < 2 ? mix : started % 2);
            uint32_t at = frames_read;
            ps_pool_trigger_stretched(&pool, &counted, &p, 1.0f, 0, time,
                                      pitch, mode);
            at = frames_read - at;
            most->trigger = at > most->trigger ? at : most->trigger;
            started++;
            live++;
            wait = apart ? (int)(sim_random(&seed) % 12) : 0;
        }
        wait -= wait > 0;
        render(1);
        reads = frames_read - reads;
        uint32_t terms = 0;
        for (int i = 0; i < PS_STRETCH_STATES; i++) {
            uint32_t now = pool.stretch[i].terms;
            terms += now >= before[i] ? now - before[i] : now; /* reused */
            before[i] = now;
        }
        most->reads = reads > most->reads ? reads : most->reads;
        most->terms = terms > most->terms ? terms : most->terms;
        if (reads + terms > most->both) {
            most->both = reads + terms;
            most->both_reads = reads;
        }
    }
}

/* Every kind of ratio, in one mode or half in each. */
static void eight_together_stay_within_the_load(void) {
    const float ratios[] = {0.5f, 0.6f, 0.8f, 1.0f, 1.25f, 1.6f, 2.0f};
    for (int mix = 0; mix < 3; mix++) { /* TONAL, BEATS, both */
        load most = {0, 0, 0, 0, 0};
        for (int t = 0; t < 7; t++) {
            for (int q = 0; q < 7; q++) {
                measure_load(mix, ratios[t], ratios[q], 1.0f, 0, 1, &most);
                measure_load(mix, ratios[t], ratios[q], 1.0f, 1,
                             (uint32_t)(7 * t + q + 3), &most);
            }
        }
        printf("all voices, %s: at most %u frames in a trigger call; in a "
               "block %u frames read, %u search terms, and %u of both together "
               "(%u frames)\n",
               mix == 0 ? "tonal" : mix == 1 ? "beats" : "mixed",
               (unsigned)most.trigger, (unsigned)most.reads,
               (unsigned)most.terms, (unsigned)most.both,
               (unsigned)most.both_reads);
        CHECK(most.trigger <= TRIGGER_READS);
        CHECK(most.reads <= BLOCK_READS);
        CHECK(most.both <= BLOCK_WORK);
    }
}

/* Eight voices at twice the reading speed, while recording. */
static void eight_fast_stretched_voices_keep_up(void) {
    reset();
    S.stall_one_in = 32;
    ps_voice_params p = sim_params(PS_ONESHOT, 2, 1.0f, 10000000);
    p.level = LEVEL;
    for (int i = 0; i < PS_STRETCH_VOICES; i++) {
        trigger_both(&p, 0, 0.5f, 1.0f);
    }
    ps_block buses[2], expected[2];
    bool same = true;
    for (int b = 0; b < 10 * SIM_BLOCKS_PER_SECOND; b++) {
        S.recording = b >= SIM_BLOCKS_PER_SECOND / 2;
        render_one(&reference, expected);
        render_one(&pool, buses);
        same = same && memcmp(buses, expected, sizeof expected) == 0;
        sim_pass();
    }
    CHECK(S.writes > 50);
    CHECK_EQ_I64(pool.underruns, 0);
    CHECK(same);
}

/* The card stops delivering: each voice fades out and is counted. */
static void an_underrun_fades_out(void) {
    reset();
    ps_voice_params p = sim_params(PS_ONESHOT, 2, 1.0f, 10000000);
    p.level = LEVEL;
    p.attack_s = 0.005f;
    for (int i = 0; i < 4; i++) {
        trigger_both(&p, 0, i < 2 ? 0.5f : 2.0f, i % 2 ? 1.5f : 1.0f);
    }
    S.hold_reads = true;
    for (int b = 0; b < 2 * SIM_BLOCKS_PER_SECOND; b++) {
        render(1);
        sim_pass();
    }
    CHECK_EQ_I64(pool.underruns, 4);
    CHECK_EQ_I64(counted(false) + counted(true), 0);
    CHECK(last == 0);
    CHECK(step <= 4 * (1.5 * SLOPE + VOICE_PEAK / PS_VOICE_FADE) + 8);
    for (int i = 0; i < PS_STREAM_SLOTS; i++) {
        CHECK(S.stream.slots[i].session % 2 == 0); /* all closed */
    }
}

int main(void) {
    for (int i = 0; i < PERIOD; i++) {
        sine[i] = (int16_t)lround(PEAK * sin(6.283185307179586 * i / PERIOD));
    }
    the_ninth_plays_without_stretch();
    the_ninth_one_shot_ends_without_a_click();
    one_spare_state_covers_a_fade();
    notes_end_once_and_without_a_click();
    stretched_voices_cost_what_they_read();
    the_stream_follows_the_time_ratio();
    random_playing_from_the_card_is_exact();
    eight_fast_stretched_voices_keep_up();
    the_search_is_spread_out();
    eight_together_stay_within_the_load();
    an_underrun_fades_out();
    return TEST_RESULT();
}
