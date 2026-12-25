/* Whether any mix of voices can keep recording locked out. */
#include "stream_mixes.h"

/* With the longest stall in every write, the card can do no worse. Playback
 * must not suffer, and the gate must keep opening. */
static void check_recording(int seconds, const char *what, const mix *m) {
    S.recording = true;
    S.next_stall = SIM_FULL_STALL;
    long before = S.writes;
    sim_run(seconds * SIM_BLOCKS_PER_SECOND);
    check_played(what, m);
    CHECK(S.writes - before >= seconds);
    CHECK(sim_gate_shut() < SIM_SECOND);
}

static void no_mix_locks_recording_out(void) {
    int64_t longest = 0;
    for (int i = 0; i < MIXES; i++) {
        for (int spread = 0; spread < 2; spread++) {
            sim_reset(1);
            for (int v = 0; v < mixes[i].count; v++) {
                start(&mixes[i], 1);
                sim_run(spread * 11);
            }
            sim_run(SIM_BLOCKS_PER_SECOND / 2);
            check_recording(5, "recording", &mixes[i]);
            longest = sim_gate_shut() > longest ? sim_gate_shut() : longest;
        }
    }
    printf("recording, fixed mixes: gate shut %.0f ms at most\n",
           (double)longest / SIM_MS);

    static const mix random_mix = {.name = "random"};
    uint32_t seed = 7;
    longest = 0;
    for (int i = 0; i < 60; i++) {
        sim_reset(1);
        uint32_t units = 0;
        for (int v = 0; v < PS_VOICES; v++) {
            /* Any rate up to 4, and mostly low ones in every other mix. */
            float rate = (float)(1 + sim_random(&seed) % 1000) / 250.0f;
            if (i % 2 == 0) {
                rate *= 0.3f;
            }
            ps_voice_params p = sim_random_params(&seed, 2.0f, 1);
            p.rate = rate;
            p.mode = p.mode == PS_ONESHOT ? PS_LOOP : p.mode;
            units += ps_units_q16(p.channels, p.rate);
            if (units > PS_POOL_UNITS << 16) {
                break;
            }
            sim_start(&p);
            sim_run((int)(sim_random(&seed) % 30));
        }
        sim_run(SIM_BLOCKS_PER_SECOND / 2);
        check_recording(5, "recording", &random_mix);
        longest = sim_gate_shut() > longest ? sim_gate_shut() : longest;
    }
    printf("recording, random mixes: gate shut %.0f ms at most\n",
           (double)longest / SIM_MS);
}

/* A roll of 32nd notes at 120 bpm an octave up, over 30 units of others.
 * Every new note has only 200 ms in hand, so the gate shuts each time. */
static void a_roll_does_not_lock_recording_out(void) {
    sim_reset(1);
    start(&mixes[0], 30);
    sim_run(SIM_BLOCKS_PER_SECOND / 2);
    S.recording = true;
    S.next_stall = 0;
    ps_voice_params p = sim_params(PS_ONESHOT, 2, 2.0f, LONG);
    sim_voice *v = NULL;
    for (int i = 0; i < 100; i++) {
        if (v) {
            sim_stop(v);
        }
        v = sim_start(&p);
        sim_run(94); /* 62.7 ms */
    }
    check_played("roll", &mixes[0]);
    printf("roll: gate shut %.0f ms at most\n",
           (double)sim_gate_shut() / SIM_MS);
    CHECK(sim_gate_shut() < SIM_SECOND);
    CHECK(S.most_recorded <= SIM_RECORD_LIMIT);
}

/* A roll in which each note keeps ringing when the next one starts, with all
 * 32 units in use: a new note stops the oldest ones, as the pool would. */
static void an_overlapping_roll_does_not_lock_recording_out(void) {
    static const struct {
        float rate;
        int ms; /* between hits */
    } rolls[] = {{2.0f, 24}, {4.0f, 76}};
    for (int r = 0; r < 2; r++) {
        sim_reset(1);
        start(&mixes[0], 32);
        sim_run(SIM_BLOCKS_PER_SECOND / 2);
        S.recording = true;
        S.next_stall = 0;
        ps_voice_params p = sim_params(PS_ONESHOT, 2, rolls[r].rate, LONG);
        const int units = (int)rolls[r].rate; /* of one stereo note */
        sim_voice *ringing[32];
        int hits = 0, stopped = 0, used = 32, background = 0;
        while (hits * rolls[r].ms < 8000) {
            while (used + units > PS_POOL_UNITS) {
                if (background < 32) {
                    sim_stop(&S.voices[background++]);
                    used--;
                } else {
                    sim_stop(ringing[stopped++ % 32]);
                    used -= units;
                }
            }
            ringing[hits++ % 32] = sim_start(&p);
            used += units;
            sim_run(rolls[r].ms * SIM_BLOCKS_PER_SECOND / 1000);
        }
        check_played("overlapping roll", &mixes[0]);
        printf("overlapping roll at %.0fx every %d ms: gate shut %.0f ms at "
               "most\n",
               (double)rolls[r].rate, rolls[r].ms,
               (double)sim_gate_shut() / SIM_MS);
        CHECK(sim_gate_shut() < SIM_SECOND);
        CHECK(S.most_recorded <= SIM_RECORD_LIMIT);
    }
}

int main(void) {
    no_mix_locks_recording_out();
    a_roll_does_not_lock_recording_out();
    an_overlapping_roll_does_not_lock_recording_out();
    return TEST_RESULT();
}
