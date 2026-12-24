/* 600 s of random playing while recording: mono and stereo, rates from 0.25
 * to 2, reverse, ping-pong and loops of all lengths, with new notes stealing
 * the oldest to stay within 32 voices and 32 units. */
#include "stream_sim.h"

static void make_room(uint32_t units) {
    for (;;) {
        sim_voice *oldest = NULL;
        int voices = 1;
        uint32_t total = units;
        for (int i = 0; i < PS_STREAM_SLOTS; i++) {
            sim_voice *v = &S.voices[i];
            if (v->alive) {
                voices++;
                total += ps_units_q16(v->params.channels, v->params.rate);
                if (!oldest || v->id < oldest->id) {
                    oldest = v;
                }
            }
        }
        if (voices <= PS_VOICES && total <= PS_POOL_UNITS << 16) {
            return;
        }
        sim_stop(oldest);
    }
}

int main(void) {
    sim_reset(1);
    S.recording = true;
    S.stall_one_in = 64;
    uint32_t seed = 99;
    int wait = 0, notes = 0;
    double units = 0.0;
    const int blocks = 600 * SIM_BLOCKS_PER_SECOND;
    for (int b = 0; b < blocks; b++) {
        while (wait-- == 0) {
            /* Notes too fast for their head to outlast a stall are not
             * started during one; test_sim_audio.c shows what happens. */
            ps_voice_params p = sim_random_params(
                &seed, S.op == SIM_WRITE ? SIM_SAFE_RATE : 2.0f, 1);
            make_room(ps_units_q16(p.channels, p.rate));
            sim_start(&p);
            notes++;
            /* Up to half a second apart, with some chords. */
            wait = sim_random(&seed) % 4 == 0
                       ? 0
                       : (int)(sim_random(&seed) % (SIM_BLOCKS_PER_SECOND / 2));
        }
        sim_block();
        for (int i = 0; b % 100 == 0 && i < PS_STREAM_SLOTS; i++) {
            if (S.voices[i].alive) {
                const ps_voice_params *p = &S.voices[i].params;
                units += ps_units_q16(p->channels, p->rate) / 65536.0;
            }
        }
    }
    sim_report("random playing");
    units /= blocks / 100;
    printf("%d notes, %.1f units on average\n", notes, units);
    CHECK(units > 20.0);
    CHECK_EQ_I64(S.underruns, 0);
    CHECK_EQ_I64(S.wrong, 0);
    CHECK(S.stalls > 80);
    CHECK(S.most_recorded <= SIM_RECORD_LIMIT);
    CHECK(sim_gate_shut() < SIM_SECOND);
    return TEST_RESULT();
}
