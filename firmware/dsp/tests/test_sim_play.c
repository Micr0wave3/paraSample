/* 32 stereo voices for 600 s, all started at once. */
#include "stream_sim.h"

int main(void) {
    sim_reset(1);
    for (uint32_t i = 0; i < 32; i++) {
        ps_voice_params p =
            sim_params((ps_play_mode)(i % 3), 2, 1.0f,
                       i % 3 == 0 ? 601 * PS_FS : 400000 + 77777 * i);
        p.reverse = i % 4 == 1;
        sim_start(&p);
    }
    sim_run(600 * SIM_BLOCKS_PER_SECOND);
    sim_report("32 stereo voices");
    CHECK_EQ_I64(S.underruns, 0);
    CHECK_EQ_I64(S.wrong, 0);
    CHECK(S.reads > 600L * 375); /* 6.1 MB/s in 16 KB reads */
    for (int i = 0; i < 32; i++) {
        CHECK(S.voices[i].alive);
    }
    return TEST_RESULT();
}
