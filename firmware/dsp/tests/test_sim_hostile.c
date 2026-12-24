/* The worst moments for a 250 ms stall. */
#include "stream_mixes.h"

#define PHASES 20

static float least_in_hand; /* ms, over all streams that need the card */

static void run_measured(int blocks) {
    for (int b = 0; b < blocks; b++) {
        sim_block();
        for (int i = 0; i < PS_STREAM_SLOTS; i++) {
            const ps_stream_slot *slot = &S.stream.slots[i];
            if (S.voices[i].alive && !slot->complete) {
                float ms = (float)(slot->filled - slot->played) *
                           slot->plan.samples_per_frame * 1000.0f / PS_FS;
                least_in_hand = ms < least_in_hand ? ms : least_in_hand;
            }
        }
    }
}

/* Lets the voices run down until the last moment at which a write may still
 * start, by going back one block from where it no longer may. No read ends
 * in between, so S is all there is to put back. */
static void run_down_to_the_gate(void) {
    static sim before;
    do {
        sim_block();
        S.hold_reads = ps_stream_may_write(&S.stream);
    } while (S.op != SIM_IDLE || !S.hold_reads);
    do {
        before = S;
        sim_block();
    } while (ps_stream_may_write(&S.stream));
    S = before;
    S.hold_reads = false;
}

/* The longest stall starts at the lowest fill allowed, at many points of the
 * voices' progress. At every other point, half of the voices are replaced by
 * new ones at that same moment. */
static void stall_at_the_lowest_fill(void) {
    for (int i = 0; i < MIXES; i++) {
        const mix *m = &mixes[i];
        least_in_hand = 1000.0f;
        for (int phase = 0; phase < PHASES; phase++) {
            bool replace = phase % 2 == 1 && m->rate <= SIM_SAFE_RATE;
            sim_reset(1);
            start(m, m->count);
            sim_run(SIM_BLOCKS_PER_SECOND / 2 +
                    phase * SIM_BLOCKS_PER_SECOND / 20);
            run_down_to_the_gate();
            sim_begin_write(SIM_FULL_STALL);
            for (int v = 0; replace && v < m->count / 2; v++) {
                sim_stop(&S.voices[v]);
            }
            if (replace) {
                start(m, m->count / 2);
            }
            run_measured(SIM_BLOCKS_PER_SECOND);
            check_played("stall at the lowest fill", m);
        }
        printf("stall at the lowest fill, %s: %.1f ms left at worst\n",
               m->name, (double)least_in_hand);
    }
}

/* All voices are triggered just as the longest stall starts. */
static void triggers_as_a_stall_starts(void) {
    for (int i = 0; i < MIXES; i++) {
        const mix *m = &mixes[i];
        if (m->rate > SIM_SAFE_RATE) {
            continue;
        }
        sim_reset(1);
        least_in_hand = 1000.0f;
        CHECK(ps_stream_may_write(&S.stream));
        sim_begin_write(SIM_FULL_STALL);
        start(m, m->count);
        run_measured(2 * SIM_BLOCKS_PER_SECOND);
        check_played("triggers as a stall starts", m);
        printf("triggers as a stall starts, %s: %.1f ms left at worst\n",
               m->name, (double)least_in_hand);
    }
}

int main(void) {
    stall_at_the_lowest_fill();
    triggers_as_a_stall_starts();
    return TEST_RESULT();
}
