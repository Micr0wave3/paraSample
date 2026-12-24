#ifndef PS_STREAM_MIXES_H
#define PS_STREAM_MIXES_H

#include "stream_sim.h"

/* Mixes of voices that are hard on the card. */

#define HEAD ((uint32_t)PS_STREAM_HEAD_FRAMES)
#define LONG 10000000u

typedef struct {
    const char *name;
    int count;
    uint8_t channels;
    float rate;
    ps_play_mode mode;
    uint8_t reverse;
    uint32_t loop, length; /* from the start of the range */
} mix;

/* All use the whole budget of units or voices. The loops are one frame too
 * long to be kept, so that one read in every pass is a single frame, and all
 * voices reach it together. */
static const mix mixes[] = {
    {"32 stereo", 32, 2, 1.0f, PS_ONESHOT, 0, 0, LONG},
    {"32 stereo in reverse", 32, 2, 1.0f, PS_ONESHOT, 1, 0, LONG},
    {"32 mono", 32, 1, 1.0f, PS_ONESHOT, 0, 0, LONG},
    {"32 stereo at half speed", 32, 2, 0.5f, PS_ONESHOT, 0, 0, LONG},
    {"32 mono an octave up", 32, 1, 2.0f, PS_ONESHOT, 0, 0, LONG},
    {"16 stereo an octave up", 16, 2, 2.0f, PS_ONESHOT, 0, 0, LONG},
    {"8 stereo two octaves up", 8, 2, 4.0f, PS_ONESHOT, 0, 0, LONG},
    {"25 stereo at the safe rate", 25, 2, 1.25f, PS_ONESHOT, 0, 0, LONG},
    {"32 stereo loops", 32, 2, 1.0f, PS_LOOP, 0, HEAD, HEAD + 6 * 4096 + 1},
    {"32 stereo loops in reverse", 32, 2, 1.0f, PS_LOOP, 1, 0,
     HEAD + 6 * 4096 + 1},
    {"32 stereo ping-pong", 32, 2, 1.0f, PS_PINGPONG, 0, HEAD,
     HEAD + 6 * 4096 + 1},
    {"32 mono loops", 32, 1, 1.0f, PS_LOOP, 0, HEAD, HEAD + 3 * 8192 + 1},
    {"32 mono ping-pong", 32, 1, 1.0f, PS_PINGPONG, 0, HEAD,
     HEAD + 3 * 8192 + 1},
    {"32 slow stereo loops", 32, 2, 0.5f, PS_LOOP, 0, HEAD,
     HEAD + 3 * 4096 + 1},
    {"16 fast stereo loops", 16, 2, 2.0f, PS_LOOP, 0, HEAD,
     HEAD + 12 * 4096 + 1},
};
#define MIXES (int)(sizeof mixes / sizeof mixes[0])

static inline void start(const mix *m, int count) {
    ps_voice_params p =
        sim_params(m->mode, m->channels, m->rate, m->length);
    p.loop = p.start + m->loop;
    p.reverse = m->reverse;
    for (int i = 0; i < count; i++) {
        sim_start(&p);
    }
}

static inline void check_played(const char *what, const mix *m) {
    CHECK_EQ_I64(S.underruns, 0);
    CHECK_EQ_I64(S.wrong, 0);
    if (S.underruns || S.wrong) {
        fprintf(stderr, "  %s: %s\n", what, m->name);
    }
}

#endif
