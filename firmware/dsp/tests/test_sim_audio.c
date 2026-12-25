/* The voice pool, the streams and the model card together, with the audio
 * itself checked. */
#include <math.h>

#include "stream_sim.h"

/* Every sample is a 10 Hz sine that is zero at multiples of 4800 frames, so
 * that loops of whole periods join smoothly and a click stands out. */
#define PERIOD 4800
#define PEAK 16384
#define VOICE_PEAK ((double)PEAK * (1 << 12) * (double)LEVEL)
#define LEVEL 0.03125f
#define ATTACK_S 0.005f
/* The most one voice can change by from one sample to the next, for a given
 * rate, without a ramp. */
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
static bool ideal_read(void *ctx, uint32_t frame, int16_t out[2]) {
    (void)ctx;
    out[0] = out[1] = sine[frame % PERIOD];
    return true;
}
static const ps_source ideal = {ideal_read, NULL, NULL, NULL};

static ps_pool pool, reference;
static int32_t last[2];     /* newest sample of each bus */
static double step[2];      /* largest step seen on each bus */
static bool same;           /* the two pools gave the same output */
static int slot_of_head;

static void reset(uint32_t seed) {
    sim_reset(seed);
    S.fill = fill_sine;
    memset(&pool, 0, sizeof pool);
    memset(&reference, 0, sizeof reference);
    memset(last, 0, sizeof last);
    memset(step, 0, sizeof step);
    same = true;
}

/* Triggers a note from the card, and the same one from memory. The head
 * belongs to the stream's slot, which is free when a new stream gets it. */
static int trigger(const ps_voice_params *p, uint8_t group) {
    ps_source source;
    slot_of_head = 0;
    while (slot_of_head < PS_STREAM_SLOTS - 1 &&
           S.stream.slots[slot_of_head].session % 2 != 0) {
        slot_of_head++;
    }
    sim_open(p, sim_heads[slot_of_head], 1, &source);
    int handle = ps_pool_trigger(&pool, &source, p, 1.0f, group);
    ps_pool_trigger(&reference, &ideal, p, 1.0f, group);
    return handle;
}

static void render_block(ps_block buses[2]) {
    ps_block expected[2];
    memset(buses, 0, 2 * sizeof *buses);
    memset(expected, 0, sizeof expected);
    ps_pool_render(&pool, buses);
    ps_pool_render(&reference, expected);
    same = same && memcmp(buses, expected, sizeof expected) == 0;
    for (int bus = 0; bus < 2; bus++) {
        for (int i = 0; i < PS_BLOCK; i++) {
            step[bus] = fmax(step[bus], fabs((double)buses[bus].l[i] -
                                             (double)last[bus]));
            last[bus] = buses[bus].l[i];
        }
    }
    sim_pass();
}

/* Random notes, stealing and mute groups for a minute while recording. Here
 * 1 write in 32 stalls, and fast notes are held back: a note that starts
 * during a write is no faster than SIM_SAFE_RATE. */
static void random_playing_is_exact(void) {
    reset(3);
    S.recording = true;
    S.stall_one_in = 32;
    uint32_t seed = 5;
    int wait = 0, notes = 0, group_notes = 0;
    for (int b = 0; b < 60 * SIM_BLOCKS_PER_SECOND; b++) {
        while (wait-- == 0) {
            ps_voice_params p = sim_random_params(
                &seed, S.op == SIM_WRITE ? SIM_SAFE_RATE : 2.0f, PERIOD);
            p.level = LEVEL;
            p.attack_s = ATTACK_S;
            p.declick = 1;
            p.bus = (uint8_t)(notes % 2);
            uint8_t group = sim_random(&seed) % 8 == 0;
            CHECK(trigger(&p, group) > 0);
            notes++;
            group_notes += group;
            wait = sim_random(&seed) % 4 == 0
                       ? 0
                       : (int)(sim_random(&seed) %
                               (SIM_BLOCKS_PER_SECOND / 4));
        }
        ps_block buses[2];
        render_block(buses);
    }
    sim_report("random playing through the pool");
    printf("%d notes, %d of them in a mute group, largest step %.3f of a "
           "voice's peak\n",
           notes, group_notes, fmax(step[0], step[1]) / VOICE_PEAK);
    CHECK_EQ_I64(pool.underruns, 0);
    CHECK_EQ_I64(pool.dropped, 0);
    CHECK(same);
    /* 32 units are at most 64 of rate; add 16 ramps of 1 ms at once. A voice
     * cut dead near its peak would make a step of 1 by itself. */
    double limit = 64.0 * SLOPE + 16.0 * VOICE_PEAK / PS_VOICE_DECLICK;
    CHECK(limit < 0.5 * VOICE_PEAK);
    CHECK(fmax(step[0], step[1]) <= limit);
}

/* A 400 ms head lasts 200 ms at double speed, less than the longest stall.
 * That voice, and only that one, must fade out cleanly and be counted. */
static void an_octave_up_during_a_stall_fades_out(void) {
    reset(1);
    ps_voice_params p =
        sim_params(PS_LOOP, 2, 1.0f, 250 * PERIOD);
    p.level = LEVEL;
    p.attack_s = ATTACK_S;
    for (int i = 0; i < 30; i++) {
        CHECK(trigger(&p, 0) > 0);
    }
    ps_block buses[2];
    for (int b = 0; b < SIM_BLOCKS_PER_SECOND || S.op != SIM_IDLE ||
                    !ps_stream_may_write(&S.stream);
         b++) {
        render_block(buses);
    }
    sim_begin_write(SIM_FULL_STALL);

    p.rate = 2.0f;
    p.bus = 1;
    CHECK(trigger(&p, 0) > 0);
    int sounding = 0;
    for (int b = 0; b < SIM_BLOCKS_PER_SECOND; b++) {
        render_block(buses);
        for (int i = 0; i < PS_BLOCK; i++) {
            if (buses[1].l[i] != 0) {
                sounding = b * PS_BLOCK + i + 1;
            }
        }
    }
    printf("octave up in a stall: sounds for %.1f ms, largest step %.4f of "
           "its peak\n",
           sounding / 48.0, step[1] / VOICE_PEAK);
    CHECK_EQ_I64(pool.underruns, 1);
    CHECK(ps_pool_units(&pool) == 30.0f);
    CHECK(sounding > PS_STREAM_HEAD_FRAMES / 2);
    CHECK(sounding <= PS_STREAM_HEAD_FRAMES / 2 + PS_VOICE_FADE);
    CHECK(step[1] <= 2.0 * SLOPE + VOICE_PEAK / PS_VOICE_FADE + 8.0);
}

int main(void) {
    for (int i = 0; i < PERIOD; i++) {
        sine[i] = (int16_t)lround(PEAK * sin(6.283185307179586 * i / PERIOD));
    }
    random_playing_is_exact();
    an_octave_up_during_a_stall_fades_out();
    return TEST_RESULT();
}
