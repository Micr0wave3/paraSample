#include <math.h>
#include <stdint.h>
#include <string.h>

#include "ps_voice.h"
#include "test.h"

#define SRC_MAX 48000
#define OUT_MAX 96000
#define LSB (1 << 12) /* one int16 step in Q4.27 */

/* In-memory source that records how it was read. */
typedef struct {
    int16_t data[SRC_MAX][2];
    uint32_t lo, hi;   /* allowed range, [lo, hi) */
    uint32_t base;     /* frame held in data[0] */
    uint32_t fail_at;  /* this frame and later ones are not ready */
    long reads, outside, failures;
} mem;

static mem m;
static int32_t out_l[OUT_MAX], out_r[OUT_MAX];
static int32_t ref_l[OUT_MAX];

static bool mem_read(void *ctx, uint32_t frame, int16_t out[2]) {
    mem *s = ctx;
    s->reads++;
    if (frame < s->lo || frame >= s->hi || frame - s->base >= SRC_MAX) {
        s->outside++;
        return false;
    }
    if (frame >= s->fail_at) {
        s->failures++;
        return false;
    }
    out[0] = s->data[frame - s->base][0];
    out[1] = s->data[frame - s->base][1];
    return true;
}

static const ps_source source = {mem_read, &m, NULL, NULL};

static void reset_source(void) {
    memset(&m, 0, sizeof m);
    m.hi = SRC_MAX;
    m.fail_at = UINT32_MAX;
}

static void fill_ramp(void) {
    reset_source();
    for (int i = 0; i < SRC_MAX; i++) {
        m.data[i][0] = (int16_t)i;
        m.data[i][1] = (int16_t)-i;
    }
}

static void fill_constant(int16_t value) {
    reset_source();
    for (int i = 0; i < SRC_MAX; i++) {
        m.data[i][0] = value;
        m.data[i][1] = value;
    }
}

static void fill_sine(double period) {
    reset_source();
    for (int i = 0; i < SRC_MAX; i++) {
        int16_t x = (int16_t)lround(20000.0 * sin(6.283185307179586 * i / period));
        m.data[i][0] = x;
        m.data[i][1] = x;
    }
}

static ps_voice_params params(uint32_t start, uint32_t end) {
    ps_voice_params p = {0};
    p.start = start;
    p.end = end;
    p.loop = start;
    p.rate = 1.0f;
    p.level = 1.0f;
    p.channels = 1;
    m.lo = start;
    m.hi = end;
    return p;
}

/* Renders up to n samples (whole blocks) into out_l/out_r from offset.
 * Returns the offset after the last block rendered. */
static int render(ps_voice *v, int offset, int n) {
    for (int done = 0; done < n; done += PS_BLOCK) {
        ps_block mix;
        memset(&mix, 0, sizeof mix);
        bool alive = ps_voice_render(v, &mix);
        memcpy(&out_l[offset], mix.l, sizeof mix.l);
        memcpy(&out_r[offset], mix.r, sizeof mix.r);
        offset += PS_BLOCK;
        if (!alive) {
            break;
        }
    }
    return offset;
}

static void clear_out(void) {
    memset(out_l, 0, sizeof out_l);
    memset(out_r, 0, sizeof out_r);
}

static int play(const ps_voice_params *p, float velocity, int n) {
    ps_voice v;
    clear_out();
    ps_voice_start(&v, &source, p, velocity);
    return render(&v, 0, n);
}

/* Index one past the last non-zero left sample. */
static int sounding_length(int n) {
    while (n > 0 && out_l[n - 1] == 0) {
        n--;
    }
    return n;
}

static long max_delta(const int32_t *x, int from, int to) {
    long worst = 0;
    for (int i = from + 1; i < to; i++) {
        long d = labs((long)x[i] - (long)x[i - 1]);
        if (d > worst) {
            worst = d;
        }
    }
    return worst;
}

/* Plays frames at rate 1 and compares them with an expected frame order. */
static void check_order(const ps_voice_params *p, const int *frames, int count) {
    play(p, 1.0f, count);
    for (int i = 0; i < count; i++) {
        CHECK_EQ_I64(out_l[i], frames[i] * LSB);
    }
    CHECK_EQ_I64(m.outside, 0);
}

static void unity_rate_is_bit_exact(void) {
    reset_source();
    uint32_t seed = 1;
    for (int i = 0; i < 1000; i++) {
        seed = seed * 1103515245u + 12345u;
        m.data[i][0] = (int16_t)(seed >> 16);
        m.data[i][1] = (int16_t)seed;
    }
    m.data[0][0] = INT16_MIN;
    m.data[1][0] = INT16_MAX;
    m.data[2][0] = INT16_MIN;

    for (int channels = 1; channels <= 2; channels++) {
        ps_voice_params p = params(0, 1000);
        p.channels = (uint8_t)channels;
        m.reads = 0;
        int n = play(&p, 1.0f, 2000);
        for (int i = 0; i < 1000; i++) {
            CHECK_EQ_I64(out_l[i], m.data[i][0] * LSB);
            CHECK_EQ_I64(out_r[i], m.data[i][channels - 1] * LSB);
        }
        CHECK(n <= 1024);
        CHECK_EQ_I64(sounding_length(n) <= 1000, 1);
        CHECK_EQ_I64(m.reads, 1000); /* each frame once */
        CHECK_EQ_I64(m.outside, 0);
    }
}

static void render_adds_into_mix(void) {
    fill_constant(100);
    ps_voice_params p = params(0, 1000);
    ps_voice v;
    ps_voice_start(&v, &source, &p, 1.0f);
    ps_block mix;
    for (int i = 0; i < PS_BLOCK; i++) {
        mix.l[i] = 5;
        mix.r[i] = INT32_MAX;
    }
    CHECK(ps_voice_render(&v, &mix));
    CHECK_EQ_I64(mix.l[3], 100 * LSB + 5);
    CHECK_EQ_I64(mix.r[3], INT32_MAX);
}

static void level_velocity_and_pan(void) {
    fill_constant(1000);
    const struct {
        float level, velocity, pan, l, r;
    } cases[] = {
        {1.0f, 1.0f, 0.0f, 1.0f, 1.0f},   {0.5f, 1.0f, 0.0f, 0.5f, 0.5f},
        {0.5f, 0.5f, 0.0f, 0.25f, 0.25f}, {1.0f, 1.0f, -1.0f, 1.0f, 0.0f},
        {1.0f, 1.0f, 1.0f, 0.0f, 1.0f},   {1.0f, 1.0f, 0.5f, 0.5f, 1.0f},
        {2.0f, 1.0f, 0.0f, 2.0f, 2.0f},
    };
    for (size_t i = 0; i < sizeof cases / sizeof cases[0]; i++) {
        ps_voice_params p = params(0, 1000);
        p.level = cases[i].level;
        p.pan = cases[i].pan;
        play(&p, cases[i].velocity, PS_BLOCK);
        CHECK_EQ_I64(out_l[4], (long)(cases[i].l * 1000.0f) * LSB);
        CHECK_EQ_I64(out_r[4], (long)(cases[i].r * 1000.0f) * LSB);
    }
}

static void octave_up_1k_gives_2k(void) {
    fill_sine(48.0);
    ps_voice_params p = params(0, SRC_MAX);
    p.rate = 2.0f;
    int n = play(&p, 1.0f, SRC_MAX);
    n = sounding_length(n);
    CHECK(n >= 23990 && n <= 24000);

    double first = -1.0, last = -1.0;
    int cycles = 0;
    for (int i = 1; i < n; i++) {
        if (out_l[i - 1] < 0 && out_l[i] >= 0) {
            double t = i - 1 +
                       (double)-out_l[i - 1] / ((double)out_l[i] - out_l[i - 1]);
            if (first < 0.0) {
                first = t;
            } else {
                cycles++;
            }
            last = t;
        }
    }
    double hz = cycles * 48000.0 / (last - first);
    CHECK(fabs(hz - 2000.0) < 1.0);
}

static void reverse_mirrors_forward(void) {
    const float rates[] = {1.0f, 0.5f};
    fill_sine(37.3);
    for (int k = 0; k < 2; k++) {
        ps_voice_params p = params(100, 1100);
        p.rate = rates[k];
        int n = sounding_length(play(&p, 1.0f, 4000));
        memcpy(ref_l, out_l, sizeof ref_l);
        p.reverse = 1;
        play(&p, 1.0f, 4000);
        CHECK(n > 900);
        /* Forward sample i sits at position i * rate, so reverse sample j
         * matches it when j = 999 / rate - i. */
        int last = (int)(999.0f / rates[k]);
        long tolerance = rates[k] == 1.0f ? 0 : 4;
        long worst = 0;
        for (int i = 0; i <= last; i++) {
            long d = labs((long)out_l[last - i] - (long)ref_l[i]);
            worst = d > worst ? d : worst;
        }
        CHECK(worst <= tolerance);
        CHECK_EQ_I64(m.outside, 0);
    }
}

static void loop_has_no_discontinuity(void) {
    /* Frame order first: intro once, then the loop region. */
    fill_ramp();
    ps_voice_params p = params(10, 16);
    p.loop = 13;
    p.mode = PS_LOOP;
    const int forward[] = {10, 11, 12, 13, 14, 15, 13, 14, 15, 13, 14, 15, 13};
    check_order(&p, forward, 13);
    p.reverse = 1;
    const int backward[] = {15, 14, 13, 15, 14, 13, 15, 14, 13, 15};
    check_order(&p, backward, 10);

    /* A whole number of periods in the loop gives a smooth wave. */
    fill_sine(100.0);
    p = params(0, 700);
    p.loop = 200;
    p.mode = PS_LOOP;
    p.rate = 1.3f;
    int n = play(&p, 1.0f, 24000);
    CHECK_EQ_I64(n, 24000);
    double slope = 20000.0 * LSB * 6.283185307179586 / 100.0 * 1.3;
    CHECK(max_delta(out_l, 0, n) < (long)(slope * 1.01));
    CHECK_EQ_I64(m.outside, 0);
}

static void pingpong_turns_at_both_ends(void) {
    fill_ramp();
    ps_voice_params p = params(10, 16);
    p.loop = 12;
    p.mode = PS_PINGPONG;
    const int forward[] = {10, 11, 12, 13, 14, 15, 14, 13, 12,
                           13, 14, 15, 14, 13, 12, 13};
    check_order(&p, forward, 16);
    p.reverse = 1;
    const int backward[] = {15, 14, 13, 12, 13, 14, 15, 14, 13, 12, 13};
    check_order(&p, backward, 11);

    /* A one-frame loop region holds that frame. */
    p.reverse = 0;
    p.loop = 15;
    const int held[] = {10, 11, 12, 13, 14, 15, 15, 15, 15, 15};
    check_order(&p, held, 10);
    p.mode = PS_LOOP;
    check_order(&p, held, 10);
}

static void short_samples_play_their_length(void) {
    fill_constant(100);
    for (uint32_t len = 1; len <= 5; len++) {
        ps_voice_params p = params(7, 7 + len);
        int n = play(&p, 1.0f, 4 * PS_BLOCK);
        CHECK_EQ_I64(n, PS_BLOCK);
        CHECK_EQ_I64(sounding_length(n), len);
        CHECK_EQ_I64(m.outside, 0);
    }
}

static void fast_rates_read_no_more_than_needed(void) {
    fill_ramp();
    ps_voice_params p = params(0, 3200);
    p.rate = 10.0f;
    int n = play(&p, 1.0f, 4000);
    CHECK_EQ_I64(sounding_length(n), 320);
    CHECK_EQ_I64(out_l[7], 70 * LSB);
    CHECK(m.reads <= 4 * 321);
    CHECK_EQ_I64(m.outside, 0);

    p.rate = 1e30f; /* limited to PS_VOICE_MAX_RATE */
    CHECK_EQ_I64(sounding_length(play(&p, 1.0f, 4000)), 50);

    p.rate = 1e-30f; /* crawls, still playing */
    CHECK_EQ_I64(play(&p, 1.0f, 640), 640);

    p.rate = 0.25f;
    m.reads = 0;
    play(&p, 1.0f, 640);
    CHECK_EQ_I64(m.reads, 4 - 1 + 640 / 4);
}

static void attack_ramps_linearly(void) {
    fill_constant(16000);
    ps_voice_params p = params(0, 40000);
    p.attack_s = 0.01f;
    play(&p, 1.0f, 640);
    CHECK_EQ_I64(out_l[0], 0);
    CHECK(labs((long)out_l[240] - 8000 * LSB) < 2 * LSB);
    CHECK_EQ_I64(out_l[480], 16000 * LSB);
    CHECK_EQ_I64(out_l[600], 16000 * LSB);
}

/* Starts a voice, renders one block, releases it and renders on. Returns the
 * number of samples that sounded after the release. */
static int release_after_one_block(const ps_voice_params *p, bool *alive) {
    ps_voice v;
    clear_out();
    ps_voice_start(&v, &source, p, 1.0f);
    render(&v, 0, PS_BLOCK);
    ps_voice_release(&v);
    int n = render(&v, PS_BLOCK, 1600);
    ps_block mix;
    memset(&mix, 0, sizeof mix);
    *alive = ps_voice_render(&v, &mix);
    return sounding_length(n) - PS_BLOCK;
}

static void gate_off_releases(void) {
    fill_constant(16000);
    ps_voice_params p = params(0, 40000);
    p.release_s = 0.01f;
    p.gate = 1;
    bool alive;
    CHECK_EQ_I64(release_after_one_block(&p, &alive), 480);
    CHECK(!alive);
    CHECK(labs((long)out_l[PS_BLOCK + 240] - 8000 * LSB) < 2 * LSB);
    CHECK(max_delta(out_l, 0, 1000) <= 16000 * LSB / 480 + 16);

    p.gate = 0; /* one-shot: release is ignored */
    release_after_one_block(&p, &alive);
    CHECK(alive);
    CHECK_EQ_I64(out_l[1000], 16000 * LSB);

    p.mode = PS_LOOP; /* loops always release */
    CHECK_EQ_I64(release_after_one_block(&p, &alive), 480);
    p.mode = PS_PINGPONG;
    CHECK_EQ_I64(release_after_one_block(&p, &alive), 480);

    p.release_s = 0.0f; /* still no click */
    CHECK_EQ_I64(release_after_one_block(&p, &alive), PS_VOICE_MIN_RELEASE);

    p.release_s = 0.01f;
    p.attack_s = 0.1f; /* released during the attack, from where it was */
    CHECK_EQ_I64(release_after_one_block(&p, &alive), 480);
    CHECK(max_delta(out_l, 0, 1000) <= 16000 * LSB / 4800 + 16);
    CHECK(!alive);
}

/* Steals after `before` samples and checks the 5 ms fade. */
static void check_steal(const ps_voice_params *p, int before, bool release) {
    ps_voice v;
    clear_out();
    ps_voice_start(&v, &source, p, 1.0f);
    render(&v, 0, before);
    if (release) {
        ps_voice_release(&v);
        render(&v, before, PS_BLOCK);
        before += PS_BLOCK;
    }
    long from = out_l[before - 1];
    ps_voice_steal(&v);
    int n = render(&v, before, 640);
    CHECK_EQ_I64(n, before + 256); /* finished in the eighth block */
    CHECK(from > 0);
    CHECK(out_l[before] > 0);
    for (int i = before; i < before + 240; i++) {
        CHECK(out_l[i] <= out_l[i - 1] + from / 100);
    }
    CHECK(max_delta(out_l, before - 1, n) <= from / 240 + 2 * from / 100);
    for (int i = before + 240; i < n; i++) {
        CHECK_EQ_I64(out_l[i], 0);
    }
}

static void steal_is_silent_within_5ms(void) {
    fill_constant(16000);
    ps_voice_params p = params(0, 40000);
    check_steal(&p, 64, false);
    p.attack_s = 0.1f;
    check_steal(&p, 640, false);
    p.attack_s = 0.0f;
    p.release_s = 0.5f;
    p.gate = 1;
    check_steal(&p, 640, true);

    /* A second steal or a release does not restart or stretch the fade. */
    ps_voice v;
    clear_out();
    ps_voice_start(&v, &source, &p, 1.0f);
    ps_voice_steal(&v);
    render(&v, 0, 128);
    ps_voice_steal(&v);
    ps_voice_release(&v);
    CHECK_EQ_I64(render(&v, 128, 640), 256);
    CHECK_EQ_I64(sounding_length(256), 240);

    /* Nor does a steal stretch a shorter release. */
    p.release_s = 0.001f;
    clear_out();
    ps_voice_start(&v, &source, &p, 1.0f);
    ps_voice_release(&v);
    render(&v, 0, PS_BLOCK);
    ps_voice_steal(&v);
    render(&v, PS_BLOCK, 640);
    CHECK_EQ_I64(sounding_length(640), PS_VOICE_MIN_RELEASE);
}

static void underrun_fades_and_counts(void) {
    fill_sine(200.0);
    ps_voice_params p = params(0, 40000);
    m.fail_at = 1050; /* near a crest */
    ps_voice v;
    clear_out();
    ps_voice_start(&v, &source, &p, 1.0f);
    int n = render(&v, 0, 4000);
    CHECK_EQ_I64(v.underruns, 1);
    CHECK_EQ_I64(m.failures, 1); /* no reads after the failure */
    for (int i = 0; i < 1048; i++) {
        CHECK_EQ_I64(out_l[i], m.data[i][0] * LSB);
    }
    CHECK(out_l[1100] != 0); /* fading, not cut */
    CHECK(sounding_length(n) <= 1049 + 240);
    CHECK(n <= 1049 + 240 + PS_BLOCK);
    double slope = 20000.0 * LSB * 6.283185307179586 / 200.0;
    CHECK(max_delta(out_l, 0, n) <= (long)slope + 20000 * LSB / 240);

    /* Nothing was ever ready: silent, counted once. */
    m.fail_at = 0;
    m.failures = 0;
    clear_out();
    ps_voice_start(&v, &source, &p, 1.0f);
    n = render(&v, 0, 640);
    CHECK_EQ_I64(sounding_length(n), 0);
    CHECK_EQ_I64(n, PS_BLOCK);
    CHECK_EQ_I64(v.underruns, 1);
    CHECK_EQ_I64(m.failures, 1);
}

/* A failure just before the end at a fast rate still gets the whole fade. */
static void fast_underrun_fades_fully(void) {
    fill_constant(16000);
    ps_voice_params p = params(0, 3200);
    p.rate = 10.0f;
    m.fail_at = 3100;
    ps_voice v;
    clear_out();
    ps_voice_start(&v, &source, &p, 1.0f);
    int n = render(&v, 0, 1000);
    CHECK_EQ_I64(v.underruns, 1);
    CHECK(sounding_length(n) >= 309 + 240);
    CHECK(max_delta(out_l, 0, n) <= 16000 * LSB / 240 + 16);
}

static void oneshot_ignores_loop(void) {
    fill_ramp();
    const uint32_t loops[] = {0, 9, 10, 15, 16, 1000, UINT32_MAX};
    const int forward[] = {10, 11, 12, 13, 14, 15};
    const int backward[] = {15, 14, 13, 12, 11, 10};
    for (size_t i = 0; i < sizeof loops / sizeof loops[0]; i++) {
        ps_voice_params p = params(10, 16);
        p.loop = loops[i];
        check_order(&p, forward, 6);
        p.reverse = 1;
        check_order(&p, backward, 6);
    }
}

/* With declick, a one-shot matches the plain one until its last `fade`
 * samples, which ramp linearly towards zero. */
static void check_declick(uint32_t len, float rate, int reverse) {
    fill_constant(16000);
    ps_voice_params p = params(100, 100 + len);
    p.rate = rate;
    p.reverse = (uint8_t)reverse;
    int total = sounding_length(play(&p, 1.0f, 4000));
    memcpy(ref_l, out_l, sizeof ref_l);
    p.declick = 1;
    int n = play(&p, 1.0f, 4000);
    int fade = total < PS_VOICE_DECLICK ? total : PS_VOICE_DECLICK;
    CHECK_EQ_I64(sounding_length(n), total);
    for (int i = 0; i < total - fade; i++) {
        CHECK_EQ_I64(out_l[i], ref_l[i]);
    }
    for (int k = 0; k < fade; k++) {
        long want = (long)(16000.0 * LSB * (fade - k) / fade);
        CHECK(labs((long)out_l[total - fade + k] - want) <= 16);
    }
    CHECK_EQ_I64(m.outside, 0);
}

static void declick_fades_the_end_of_a_oneshot(void) {
    const float rates[] = {1.0f, 0.5f, 1.3f, 3.0f, 10.0f};
    const uint32_t lengths[] = {1000, 1, 10, 47, 48, 49};
    for (size_t r = 0; r < sizeof rates / sizeof rates[0]; r++) {
        for (size_t i = 0; i < sizeof lengths / sizeof lengths[0]; i++) {
            check_declick(lengths[i], rates[r], 0);
            check_declick(lengths[i], rates[r], 1);
        }
    }

    /* Loops never end by themselves, so declick changes nothing. */
    fill_constant(16000);
    ps_voice_params p = params(0, 100);
    p.declick = 1;
    p.mode = PS_LOOP;
    play(&p, 1.0f, 640);
    CHECK_EQ_I64(out_l[639], 16000 * LSB);
}

/* A release or steal that ends before the sample does wins; one that would
 * run past the end is cut to the declick. */
static void declick_with_release_and_steal(void) {
    fill_constant(16000);
    ps_voice_params p = params(0, 100);
    p.declick = 1;
    p.gate = 1;
    ps_voice v;

    clear_out();
    ps_voice_start(&v, &source, &p, 1.0f); /* 1 ms release, ends at 48 */
    ps_voice_release(&v);
    CHECK_EQ_I64(sounding_length(render(&v, 0, 640)), 48);

    p.release_s = 0.5f;
    clear_out();
    ps_voice_start(&v, &source, &p, 1.0f);
    ps_voice_release(&v);
    CHECK_EQ_I64(sounding_length(render(&v, 0, 640)), 100);
    CHECK(max_delta(out_l, 0, 128) <= 16000 * LSB / 48 + 16);

    clear_out();
    ps_voice_start(&v, &source, &p, 1.0f);
    ps_voice_steal(&v);
    CHECK_EQ_I64(sounding_length(render(&v, 0, 640)), 100);
    CHECK(max_delta(out_l, 0, 128) <= 16000 * LSB / 48 + 16);

    p.end = 1000;
    m.hi = 1000;
    clear_out();
    ps_voice_start(&v, &source, &p, 1.0f);
    ps_voice_steal(&v);
    CHECK_EQ_I64(sounding_length(render(&v, 0, 1600)), 240);
}

/* The source frame played at step n of a looping voice, counted from the
 * definition and independently of the voice. */
static uint32_t looped_frame(const ps_voice_params *p, uint64_t n) {
    uint32_t region = p->end - p->loop;
    uint32_t intro = p->end - p->start; /* forward only */
    if (p->mode == PS_LOOP) {
        if (p->reverse) {
            return p->end - 1 - (uint32_t)(n % region);
        }
        return n < intro ? p->start + (uint32_t)n
                         : p->loop + (uint32_t)((n - intro) % region);
    }
    if (!p->reverse) {
        if (n < intro) {
            return p->start + (uint32_t)n;
        }
        n -= intro - 1; /* steps since the first turn at end - 1 */
    }
    uint32_t period = 2 * (region - 1);
    uint32_t j = (uint32_t)(n % period);
    return p->end - 1 - (j < region ? j : period - j);
}

/* At whole-number rates every output is exactly one source frame. */
static void check_looped(const ps_voice_params *p, int rate) {
    int n = play(p, 1.0f, 320);
    CHECK_EQ_I64(n, 320);
    for (int i = 0; i < n; i++) {
        uint32_t frame = looped_frame(p, (uint64_t)i * (uint64_t)rate);
        CHECK_EQ_I64(out_l[i], m.data[frame - m.base][0] * LSB);
    }
    CHECK_EQ_I64(m.outside, 0);
}

static void fast_rates_wrap_loops(void) {
    const int rates[] = {5, 7, 10, 64};
    for (int mode = PS_LOOP; mode <= PS_PINGPONG; mode++) {
        for (int reverse = 0; reverse <= 1; reverse++) {
            for (size_t r = 0; r < sizeof rates / sizeof rates[0]; r++) {
                fill_ramp();
                ps_voice_params p = params(10, 16);
                p.loop = 13; /* three frames: several wraps per output */
                p.mode = (uint8_t)mode;
                p.reverse = (uint8_t)reverse;
                p.rate = (float)rates[r];
                check_looped(&p, rates[r]);
                CHECK(m.reads <= 4 * 321);
            }
        }
    }
}

static void two_frame_loop(void) {
    fill_ramp();
    ps_voice_params p = params(10, 14);
    p.loop = 12;
    const int forward[] = {10, 11, 12, 13, 12, 13, 12, 13, 12};
    const int backward[] = {13, 12, 13, 12, 13, 12, 13};
    for (int mode = PS_LOOP; mode <= PS_PINGPONG; mode++) {
        p.mode = (uint8_t)mode;
        p.reverse = 0;
        check_order(&p, forward, 9);
        p.reverse = 1;
        check_order(&p, backward, 7);
    }
}

static void positions_far_into_a_source(void) {
    const uint32_t base = 46000000u;
    for (int mode = PS_LOOP; mode <= PS_PINGPONG; mode++) {
        for (int reverse = 0; reverse <= 1; reverse++) {
            fill_ramp();
            m.base = base;
            ps_voice_params p = params(base, base + 200);
            p.loop = base + 150;
            p.mode = (uint8_t)mode;
            p.reverse = (uint8_t)reverse;
            check_looped(&p, 1);

            /* Between frames, the same audio as at the start of a source. */
            p.rate = 1.3f;
            play(&p, 1.0f, 960);
            memcpy(ref_l, out_l, sizeof ref_l);
            m.base = 0;
            p = params(0, 200);
            p.loop = 150;
            p.mode = (uint8_t)mode;
            p.reverse = (uint8_t)reverse;
            p.rate = 1.3f;
            play(&p, 1.0f, 960);
            CHECK(memcmp(ref_l, out_l, 960 * sizeof out_l[0]) == 0);
            CHECK_EQ_I64(m.outside, 0);
        }
    }
}

static void empty_range_finishes_at_once(void) {
    fill_constant(16000);
    ps_voice_params bad[10];
    for (int i = 0; i < 10; i++) {
        bad[i] = params(100, 200);
        bad[i].mode = PS_LOOP;
    }
    bad[0].end = 100;
    bad[1].end = 50;
    bad[2].loop = 200;
    bad[3].loop = 99;
    bad[4].rate = 0.0f;
    bad[5].rate = -1.0f;
    bad[6].rate = NAN;
    bad[7].rate = INFINITY;
    bad[8].end = 100;
    bad[8].mode = PS_ONESHOT;
    bad[9].start = bad[9].end = bad[9].loop = 0;
    bad[9].mode = PS_PINGPONG;
    for (int i = 0; i < 10; i++) {
        ps_voice v;
        ps_voice_start(&v, &source, &bad[i], 1.0f);
        ps_voice_release(&v);
        ps_voice_steal(&v);
        ps_block mix;
        memset(&mix, 0, sizeof mix);
        CHECK(!ps_voice_render(&v, &mix));
        CHECK_EQ_I64(mix.l[0], 0);
        CHECK_EQ_I64(v.underruns, 0);
    }
    CHECK_EQ_I64(m.reads, 0);

    ps_voice zeroed = {0};
    ps_block mix;
    memset(&mix, 0, sizeof mix);
    CHECK(!ps_voice_render(&zeroed, &mix));
}

/* The end fade of a one-shot moves with its end when the rate changes. */
static void rate_changes_keep_the_end_fade(void) {
    const float rates[] = {0.3f, 0.5f, 1.0f, 1.7f, 3.0f};
    for (int a = 0; a < 5; a++) {
        for (int b = 0; b < 5; b++) {
            fill_constant(16000);
            ps_voice_params p = params(0, 3000);
            p.declick = 1;
            p.rate = rates[a];
            ps_voice v;
            ps_voice_start(&v, &source, &p, 1.0f);
            int n = render(&v, 0, 320);
            ps_voice_set_rate(&v, rates[b]);
            n = render(&v, n, OUT_MAX - 4 * PS_BLOCK - n);
            CHECK(!v.active);
            double left = (3000 - 320 * (double)rates[a]) / (double)rates[b];
            int last = n - 1;
            while (last > 0 && out_l[last] == 0) {
                last--;
            }
            double early = (double)rates[a] / (double)rates[b] + 2.0;
            CHECK(last + 1 <= 320 + left + 1.0);
            CHECK(last + 1 >= 320 + left - early);
            int32_t worst = 0;
            for (int i = 1; i < n; i++) {
                int32_t fall = out_l[i - 1] - out_l[i];
                worst = fall > worst ? fall : worst;
            }
            CHECK(worst <= 16000 * LSB / (PS_VOICE_DECLICK - 2));
        }
    }
}

int main(void) {
    unity_rate_is_bit_exact();
    render_adds_into_mix();
    level_velocity_and_pan();
    octave_up_1k_gives_2k();
    reverse_mirrors_forward();
    loop_has_no_discontinuity();
    pingpong_turns_at_both_ends();
    short_samples_play_their_length();
    fast_rates_read_no_more_than_needed();
    attack_ramps_linearly();
    gate_off_releases();
    steal_is_silent_within_5ms();
    underrun_fades_and_counts();
    fast_underrun_fades_fully();
    oneshot_ignores_loop();
    declick_fades_the_end_of_a_oneshot();
    declick_with_release_and_steal();
    fast_rates_wrap_loops();
    two_frame_loop();
    positions_far_into_a_source();
    empty_range_finishes_at_once();
    rate_changes_keep_the_end_fade();
    return TEST_RESULT();
}
