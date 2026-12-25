/* 32 stereo voices for 600 s while recording. */
#include "stream_sim.h"

int main(void) {
    sim_reset(1);
    S.recording = true;
    for (uint32_t i = 0; i < 32; i++) {
        ps_voice_params p =
            sim_params((ps_play_mode)(1 + i % 2), 2, 1.0f, 400000 + 77777 * i);
        p.reverse = i % 4 == 1;
        sim_start(&p);
    }
    /* One write in 64 stalls, about every 5 s, half of them for the full
     * 250 ms. 32 units leave the card about 28% idle, so each full stall
     * takes some 0.9 s to catch up with: 2 s of buffer absorbs two in close
     * succession. At about 1 stall in 32 writes, 2 s of buffer fails. */
    S.stall_one_in = 64;
    sim_run(600 * SIM_BLOCKS_PER_SECOND);
    sim_report("1 write in 64 stalls");
    CHECK_EQ_I64(S.underruns, 0);
    CHECK_EQ_I64(S.wrong, 0);
    CHECK(S.stalls > 80);
    CHECK(S.most_recorded <= SIM_RECORD_LIMIT);
    return TEST_RESULT();
}
