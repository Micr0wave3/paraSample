/* Time-stretch and pitch-shift on its own. */
#include <math.h>
#include <stdint.h>
#include <string.h>

#include "ps_stretch.h"
#include "test.h"

#define TWO_PI 6.283185307179586
#define LONGEST 200000
#define UNIT 4096.0 /* Q4.27 of one int16 step */

static int16_t data[LONGEST];
static uint32_t data_frames;
static double right_gain = 1.0; /* of the right channel against the left */
static uint32_t fail_at;
static long reads;

static bool mem_read(void *ctx, uint32_t frame, int16_t out[2]) {
    int channels = *(const int *)ctx;
    CHECK(frame < data_frames);
    reads++;
    if (frame >= data_frames || frame >= fail_at) {
        return false;
    }
    out[0] = data[frame];
    if (channels == 2) {
        out[1] = (int16_t)(data[frame] * right_gain);
    }
    return true;
}
static int mono = 1, stereo = 2;

/* The result, in int16 units. */
static double out_l[4 * LONGEST], out_r[4 * LONGEST];
static ps_stretch stretch;

static ps_voice_params range(uint32_t frames, uint8_t channels,
                             ps_play_mode mode) {
    ps_voice_params p = {0};
    p.end = frames;
    p.rate = 1.0f;
    p.channels = channels;
    p.mode = (uint8_t)mode;
    data_frames = frames;
    return p;
}

static void start(const ps_voice_params *p, float time, float pitch) {
    fail_at = UINT32_MAX;
    reads = 0;
    ps_stretch_init(&stretch, time, pitch);
    ps_stretch_range(&stretch, p);
}

/* Renders up to `blocks` blocks to out_l and out_r from sample `at` on.
 * Returns the samples written so far. */
static uint32_t render(const ps_voice_params *p, uint32_t at, int blocks) {
    ps_source source = {mem_read, p->channels == 2 ? &stereo : &mono, NULL,
                        NULL};
    for (int b = 0; b < blocks && at + PS_BLOCK <= 4 * LONGEST; b++) {
        ps_block mix;
        memset(&mix, 0, sizeof mix);
        bool more = ps_stretch_render(&stretch, &source, &mix);
        for (int i = 0; i < PS_BLOCK; i++, at++) {
            out_l[at] = mix.l[i] / UNIT;
            out_r[at] = mix.r[i] / UNIT;
        }
        if (!more) {
            break;
        }
    }
    return at;
}

static uint32_t render_all(const ps_voice_params *p) {
    return render(p, 0, 4 * LONGEST / PS_BLOCK);
}

/* Samples up to the last one that is not silent. */
static uint32_t sounding(uint32_t n) {
    while (n > 0 && fabs(out_l[n - 1]) < 1.0) {
        n--;
    }
    return n;
}

static void sine(uint32_t frames, double hz, double peak) {
    for (uint32_t i = 0; i < frames; i++) {
        data[i] = (int16_t)lround(peak * sin(TWO_PI * hz * i / PS_FS));
    }
}

/* From the rising zero crossings between `from` and `to`. */
static double frequency(const double *x, uint32_t from, uint32_t to) {
    double first = -1.0, last = 0.0;
    int count = 0;
    for (uint32_t i = from + 1; i < to; i++) {
        if (x[i - 1] < 0.0 && x[i] >= 0.0) {
            last = (i - 1) + x[i - 1] / (x[i - 1] - x[i]);
            if (first < 0.0) {
                first = last;
            } else {
                count++;
            }
        }
    }
    return count ? count * (double)PS_FS / (last - first) : 0.0;
}

static double rms(const double *x, uint32_t from, uint32_t to) {
    double sum = 0.0;
    for (uint32_t i = from; i < to; i++) {
        sum += x[i] * x[i];
    }
    return sqrt(sum / (to - from));
}

/* The largest change from one sample to the next. */
static double largest_step(const double *x, uint32_t n) {
    double worst = 0.0;
    for (uint32_t i = 1; i < n; i++) {
        worst = fmax(worst, fabs(x[i] - x[i - 1]));
    }
    return worst;
}

/* The same for a sine of this peak and frequency. */
static double slope(double peak, double hz) {
    return peak * TWO_PI * hz / PS_FS;
}

/* How large a step is beside what a sine may make, the end fade allowed for:
 * PS_STRETCH_FADE frames, played at up to twice the rate. */
static double relative_step(double step, double peak, double hz) {
    return step / (slope(peak, hz) + peak / (PS_STRETCH_FADE / 2));
}

static void ratios_of_one_give_the_sample_itself(void) {
    for (uint32_t i = 0; i < 60000; i++) {
        data[i] = (int16_t)(lround(9000 * sin(i * 0.031) +
                                   5000 * sin(i * 0.0077 + 1.0)) +
                            (i % 9000 < 40 ? 12000 : 0));
    }
    ps_voice_params p = range(60000, 1, PS_ONESHOT);
    start(&p, 1.0f, 1.0f);
    uint32_t n = render_all(&p);
    uint32_t wrong = 0;
    for (uint32_t i = 0; i < 60000 - PS_STRETCH_FADE; i++) {
        wrong += out_l[i] != data[i] || out_r[i] != data[i];
    }
    CHECK_EQ_I64(wrong, 0);
    CHECK(n >= 60000 && n < 60000 + 2 * PS_BLOCK);
    CHECK_EQ_I64(reads, 60000);
}

static void length_pitch_and_level_follow_the_ratios(void) {
    const float ratios[] = {0.5f, 0.75f, 1.0f, 1.5f, 2.0f};
    const double tones[] = {110.0, 440.0, 1000.0};
    const uint32_t frames = 96000;
    double worst_hz = 0.0, worst_db = 0.0, worst_step = 0.0;
    for (int f = 0; f < 3; f++) {
        sine(frames, tones[f], 16000);
        for (int t = 0; t < 5; t++) {
            for (int q = 0; q < 5; q++) {
                ps_voice_params p = range(frames, 1, PS_ONESHOT);
                start(&p, ratios[t], ratios[q]);
                uint32_t n = sounding(render_all(&p));
                double expected = frames * (double)ratios[t];
                CHECK(fabs(n - expected) <= 0.01 * expected);
                double hz = tones[f] * (double)ratios[q];
                CHECK(fabs(out_l[0]) < 1.0);
                uint32_t from = 2000, to = n - 2000;
                double off = fabs(frequency(out_l, from, to) - hz);
                double db = fabs(20.0 * log10(rms(out_l, from, to) /
                                              (16000 / sqrt(2.0))));
                double step =
                    relative_step(largest_step(out_l, n), 16000, hz);
                worst_hz = fmax(worst_hz, off / hz * 440.0);
                worst_db = fmax(worst_db, db);
                worst_step = fmax(worst_step, step);
                if (off > 2.0 * hz / 440.0 || db > 0.5 || step > 1.2) {
                    fprintf(stderr,
                            "  %.0f Hz time %.2f pitch %.2f: off %.2f Hz, "
                            "%.2f dB, step %.2f\n",
                            tones[f], (double)ratios[t], (double)ratios[q],
                            off, db, step);
                }
            }
        }
    }
    printf("tones: off by %.2f Hz at 440 at most, %.2f dB, largest step %.2f "
           "of what is allowed\n",
           worst_hz, worst_db, worst_step);
    CHECK(worst_hz <= 2.0);
    CHECK(worst_db <= 0.5);
    CHECK(worst_step <= 1.2);
}

/* Counts the clicks in the result and how far they are from their times. */
static void click_track_keeps_every_transient(void) {
    const float ratios[] = {0.5f, 0.707f, 0.9f, 1.0f, 1.1f, 1.5f, 2.0f};
    const uint32_t spacing = 6007, frames = 10 * spacing;
    double worst = 0.0;
    for (int bed = 0; bed < 2; bed++) {
        /* Silence between the clicks, or a quiet tone. */
        sine(frames, 220.0, bed ? 1500 : 0);
        for (uint32_t c = 0; c < 10; c++) {
            for (uint32_t i = 0; i < 24; i++) {
                data[500 + c * spacing + i] =
                    (int16_t)((i % 2 ? -1 : 1) * (24000 - 900 * (int)i));
            }
        }
        for (int t = 0; t < 7; t++) {
            for (int q = 0; q < 7; q++) {
                ps_voice_params p = range(frames, 1, PS_ONESHOT);
                start(&p, ratios[t], ratios[q]);
                uint32_t n = render_all(&p);
                int clicks = 0;
                double late = 0.0, weakest = 1e9;
                for (uint32_t i = 0; i < n; i++) {
                    if (fabs(out_l[i]) > 8000) {
                        double due = (500 + clicks * spacing) *
                                     (double)ratios[t];
                        late = fmax(late, fabs(i - due));
                        double peak = 0.0;
                        for (uint32_t k = i; k < i + 100 && k < n; k++) {
                            peak = fmax(peak, fabs(out_l[k]));
                        }
                        weakest = fmin(weakest, peak);
                        clicks++;
                        i += 600; /* longer than any click, twice over */
                    }
                }
                CHECK_EQ_I64(clicks, 10);
                if (ratios[q] == 1.0f) {
                    CHECK(weakest > 22000); /* never faded */
                }
                if (clicks != 10) {
                    fprintf(stderr, "  bed %d time %.3f pitch %.3f\n", bed,
                            (double)ratios[t], (double)ratios[q]);
                } else {
                    worst = fmax(worst, late);
                }
            }
        }
    }
    printf("clicks: %.1f ms from their times at most\n", worst / 48.0);
    CHECK(worst <= 0.016 * PS_FS);
}

static void stereo_keeps_its_image(void) {
    for (uint32_t i = 0; i < 50000; i++) {
        data[i] = (int16_t)lround(9000 * sin(i * 0.05) +
                                  7000 * sin(i * 0.0113));
    }
    right_gain = 0.5;
    ps_voice_params p = range(50000, 2, PS_ONESHOT);
    start(&p, 1.6f, 0.8f);
    uint32_t n = render_all(&p);
    double worst = 0.0;
    for (uint32_t i = 0; i < n; i++) {
        worst = fmax(worst, fabs(out_r[i] - 0.5 * out_l[i]));
    }
    CHECK(worst <= 3.0); /* rounding */
    right_gain = 1.0;
}

/* Left and right of opposite sign: their sum says nothing. */
static void channels_out_of_phase_are_still_matched(void) {
    sine(96000, 230.0, 12000);
    right_gain = -1.0;
    for (int r = 0; r < 2; r++) {
        ps_voice_params p = range(96000, 2, PS_ONESHOT);
        start(&p, r ? 0.8f : 1.25f, 1.0f);
        uint32_t n = sounding(render_all(&p));
        CHECK(fabs(frequency(out_l, 4000, n - 4000) - 230.0) < 1.0);
        CHECK(rms(out_l, 4000, n - 4000) > 0.95 * 12000 / sqrt(2.0));
        double worst = 0.0;
        for (uint32_t i = 0; i < n; i++) {
            worst = fmax(worst, fabs(out_r[i] + out_l[i]));
        }
        CHECK(worst <= 2.0);
    }
    right_gain = 1.0;
}

/* How far the level over windows of `window` samples moves, in dB. */
static double ripple(uint32_t from, uint32_t to, uint32_t window) {
    double low = 1e30, high = 0.0;
    for (uint32_t i = from; i + window < to; i += window / 4) {
        double level = rms(out_l, i, i + window);
        low = fmin(low, level);
        high = fmax(high, level);
    }
    return 20.0 * log10(high / (low + 1e-9));
}

/* The largest second difference: a click stands out in it. */
static double roughness(uint32_t n) {
    double worst = 0.0;
    for (uint32_t i = 2; i < n; i++) {
        worst = fmax(worst, fabs(out_l[i] - 2.0 * out_l[i - 1] + out_l[i - 2]));
    }
    return worst;
}

/* A vowel with vibrato and a chord of detuned notes, TONAL: the level stays
 * as steady as the sample's and no join stands out. */
static void vowels_and_pads_stay_smooth(void) {
    const uint32_t frames = 96000;
    const float ratios[] = {0.5f, 0.8f, 0.9f, 1.1f, 1.25f, 1.5f, 2.0f};
    for (int k = 0; k < 4; k++) {
        const double note = k == 0 ? 110.0 : k == 1 ? 150.0 : 220.0;
        double phase = 0.0;
        for (uint32_t i = 0; i < frames; i++) {
            double x = 0.0;
            if (k < 3) {
                double f = note * (1.0 + 0.01 * sin(TWO_PI * 5.5 * i / PS_FS));
                phase += TWO_PI * f / PS_FS;
                for (int h = 1; h * note < 4000.0; h++) {
                    const double formant[] = {700, 1100, 2600};
                    double gain = 0.02;
                    for (int j = 0; j < 3; j++) {
                        double d = (h * note - formant[j]) / 120.0;
                        gain += 1.0 / (1.0 + d * d) / (j + 1);
                    }
                    x += gain * sin(h * phase + 0.7 * h * h);
                }
                x *= 5000.0;
            } else {
                const double chord[] = {130.81, 164.81, 196.0, 246.94};
                for (int c = 0; c < 4; c++) {
                    for (int h = 1; h <= 5; h++) {
                        x += 2200.0 / h *
                             sin(TWO_PI * chord[c] * 1.003 * h * i / PS_FS +
                                 c + h * h);
                    }
                }
            }
            data[i] = (int16_t)x;
            out_l[i] = data[i];
        }
        uint32_t window = k < 3 ? (uint32_t)(3 * PS_FS / note + 0.5) : 4800;
        double level = ripple(4800, frames - 4800, window);
        double rough = roughness(frames);
        double most_level = 0.0, most_rough = 0.0;
        for (int r = 0; r < 7; r++) {
            ps_voice_params p = range(frames, 1, PS_ONESHOT);
            start(&p, ratios[r], 1.0f);
            uint32_t n = sounding(render_all(&p));
            most_level =
                fmax(most_level, ripple(4800, n - 4800, window) - level);
            most_rough = fmax(most_rough, roughness(n - 200) / rough);
        }
        printf("%s %.0f: level moves %.1f dB more than the sample's, largest "
               "bend %.2f of its\n",
               k < 3 ? "vowel" : "pad", k < 3 ? note : 131.0, most_level,
               most_rough);
        CHECK(most_level <= (k < 3 ? 0.3 : 1.0));
        CHECK(most_rough <= 1.7);
    }
}

/* Loops of whole periods, which join smoothly. */
static void loops_and_reverse_are_click_free(void) {
    const float ratios[][2] = {{0.5f, 1.0f}, {2.0f, 1.0f}, {1.0f, 1.5f},
                               {1.7f, 0.6f}, {0.6f, 2.0f}};
    const uint32_t period = 120, frames = 100 * period; /* 400 Hz */
    sine(frames, 400.0, 16000);
    for (int mode = PS_ONESHOT; mode <= PS_PINGPONG; mode++) {
        for (int reverse = 0; reverse < 2; reverse++) {
            for (int r = 0; r < 5; r++) {
                ps_voice_params p =
                    range(frames, 1, (ps_play_mode)mode);
                p.loop = 40 * period;
                p.reverse = (uint8_t)reverse;
                if (mode == PS_PINGPONG) { /* turn at the sine's peaks */
                    p.loop += period / 4;
                    p.end -= 3 * period / 4 - 1;
                }
                start(&p, ratios[r][0], ratios[r][1]);
                uint32_t n = render(&p, 0, 3000); /* 2 s */
                if (mode == PS_ONESHOT) {
                    n = sounding(n);
                    CHECK(fabs(n - frames * (double)ratios[r][0]) <=
                          0.01 * frames * (double)ratios[r][0]);
                } else {
                    CHECK_EQ_I64(n, 3000 * PS_BLOCK);
                    CHECK(rms(out_l, n - 4800, n) > 8000);
                }
                double step = relative_step(largest_step(out_l, n), 16000,
                                            400.0 * (double)ratios[r][1]);
                CHECK(step <= 1.2);
                if (step > 1.2) {
                    fprintf(stderr, "  mode %d reverse %d ratios %d: %.2f\n",
                            mode, reverse, r, step);
                }
            }
        }
    }
}

static void short_samples_end_cleanly(void) {
    const uint32_t lengths[] = {1,   2,   3,   10,  48,   100,
                                383, 384, 385, 767, 1023, 2500};
    const float ratios[][2] = {
        {0.5f, 0.5f}, {0.5f, 2.0f}, {1.0f, 1.0f}, {2.0f, 0.5f}, {2.0f, 2.0f}};
    for (size_t i = 0; i < sizeof lengths / sizeof lengths[0]; i++) {
        for (int r = 0; r < 5; r++) {
            for (uint32_t j = 0; j < lengths[i]; j++) {
                data[j] = 12000; /* the worst thing to cut short */
            }
            ps_voice_params p = range(lengths[i], 1, PS_ONESHOT);
            start(&p, ratios[r][0], ratios[r][1]);
            uint32_t n = render(&p, 0, 2000);
            CHECK(n < 2000 * PS_BLOCK); /* it finishes */
            CHECK(sounding(n) <=
                  lengths[i] * ratios[r][0] + PS_STRETCH_FADE * 2 + 4);
            CHECK(reads <= (long)lengths[i]);
            /* From full level to silence in no less than 24 samples. */
            double fall = 0.0;
            for (uint32_t j = 1; j < n; j++) {
                fall = fmax(fall, out_l[j - 1] - out_l[j]);
            }
            if (lengths[i] >= 100) {
                CHECK(fall <= 12000.0 / 20);
            }
            CHECK(out_l[n - 1] == 0.0);
        }
    }
    /* Nothing to play. */
    ps_voice_params empty = range(0, 1, PS_ONESHOT);
    CHECK(!ps_voice_playable(&empty));
}

static void ratios_may_change_while_playing(void) {
    sine(LONGEST, 200.0, 16000);
    ps_voice_params p = range(100 * 240, 1, PS_LOOP);
    start(&p, 1.0f, 1.0f);
    uint32_t n = 0;
    uint32_t seed = 9;
    for (int i = 0; i < 300; i++) {
        seed = seed * 1664525u + 1013904223u;
        ps_stretch_set(&stretch, 0.5f + (float)((seed >> 8) % 151) / 100.0f,
                       0.5f + (float)((seed >> 20) % 151) / 100.0f);
        n = render(&p, n, 1 + (int)((seed >> 4) % 20));
    }
    double step = largest_step(out_l, n) / slope(16000, 400.0);
    printf("changing ratios: largest step %.2f of the fastest sine's\n", step);
    CHECK(step <= 1.2);
    CHECK(rms(out_l, 0, n) > 8000);

    /* The new ratios take hold. */
    ps_stretch_set(&stretch, 1.0f, 1.5f);
    uint32_t end = render(&p, 0, 1500);
    CHECK(fabs(frequency(out_l, 4000, end) - 300.0) < 2.0);

    /* A one-shot that is slowed down half way lasts that much longer. */
    p = range(48000, 1, PS_ONESHOT);
    start(&p, 1.0f, 1.0f);
    n = render(&p, 0, 750); /* half of it */
    ps_stretch_set(&stretch, 2.0f, 1.0f);
    n = sounding(render(&p, n, 10000));
    CHECK(fabs(n - 72000.0) <= 720.0);
}

static void ratios_are_limited(void) {
    sine(24000, 440.0, 16000);
    const float wild[][2] = {
        {0.01f, 1.0f}, {50.0f, 1.0f}, {NAN, NAN}, {-1.0f, INFINITY}};
    const double lengths[] = {12000, 48000, 24000, 12000};
    const double tones[] = {440, 440, 440, 880};
    for (int i = 0; i < 4; i++) {
        ps_voice_params p = range(24000, 1, PS_ONESHOT);
        start(&p, wild[i][0], wild[i][1]);
        uint32_t n = sounding(render_all(&p));
        CHECK(fabs(n - lengths[i]) <= 0.01 * lengths[i]);
        CHECK(fabs(frequency(out_l, 1000, n - 1000) - tones[i]) < 3.0);
    }
}

/* The voice holds what it has and fades; it does not cut or ask again. */
static void a_source_that_runs_dry_fades_out(void) {
    sine(48000, 440.0, 16000);
    for (uint32_t at = 0; at <= 20000; at += 997) {
        ps_voice_params p = range(48000, 1, PS_ONESHOT);
        start(&p, 0.7f, 1.3f);
        fail_at = at;
        uint32_t n = render(&p, 0, 4000);
        CHECK(n < 30000);
        CHECK_EQ_I64(reads, at + 1);
        CHECK(largest_step(out_l, n) <= 1.3 * slope(16000, 572.0));
        CHECK(n == 0 || fabs(out_l[n - 1]) <= slope(16000, 572.0));
        CHECK_EQ_I64(stretch.voice.underruns, 1);
    }
}

static void one_voice_fits_its_budget(void) {
    printf("one stretched voice: %u bytes\n", (unsigned)sizeof(ps_stretch));
    CHECK(9 * sizeof(ps_stretch) <= 160 * 1024);
}

int main(void) {
    ratios_of_one_give_the_sample_itself();
    length_pitch_and_level_follow_the_ratios();
    click_track_keeps_every_transient();
    stereo_keeps_its_image();
    channels_out_of_phase_are_still_matched();
    vowels_and_pads_stay_smooth();
    loops_and_reverse_are_click_free();
    short_samples_end_cleanly();
    ratios_may_change_while_playing();
    ratios_are_limited();
    a_source_that_runs_dry_fades_out();
    one_voice_fits_its_budget();
    return TEST_RESULT();
}
