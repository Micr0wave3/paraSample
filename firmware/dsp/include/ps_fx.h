#ifndef PS_FX_H
#define PS_FX_H

#include <stdbool.h>
#include <stdint.h>

#include "ps_types.h"

/* Effects. Every effect is a descriptor in one registry; the caller owns all
 * memory and drives it like this:
 *
 *   const ps_fx_desc *fx = ps_fx_get(id);
 *   fx->init(state, delay);        state: fx->state_bytes, 8-byte aligned
 *   fx->set(state, param, value);  the three parameters, 0..1
 *   fx->process(state, block, ctx);
 *
 * Levels. Audio is Q4.27 and full scale (0 dBFS, a full-scale 16-bit sample)
 * is PS_Q27_ONE, which leaves 24 dB of headroom. process works in place on the
 * block. Inside, effects compute in single-precision float (the XU316 has a
 * hardware FPU, one instruction per multiply-accumulate; its vector unit is
 * fixed point and suits block operations, not filters with feedback). Values
 * are converted back with saturation at the Q4.27 limits, about +/-16 full
 * scale, which is the only place the framework clips. Effects with a shaper
 * or a limiter also clip inside, by design. Recursive state is flushed to
 * zero below 1e-18, so no denormals build up, and no input can produce a NaN.
 *
 * Parameters. init sets all three to 0.5. A value set before the first
 * process call applies at once. Later changes are smoothed with a one-pole of
 * time constant 10 ms (99 % after 46 ms), evaluated per block and ramped per
 * sample, so turning a knob makes no zipper noise. Values outside 0..1 are
 * limited, NaN counts as 0. Stepped parameters (note divisions, patterns)
 * step while the smoothed value passes; what they switch is itself smoothed.
 * The bit crusher's word length and rate are the exception: they cross-fade
 * from the old setting to the new one over 10 ms.
 *
 * Latency, in frames from input to output (effects not listed: 0; a chorus or
 * flanger's delayed voice is its effect, not latency):
 *   Filter + drive, Overdrive, Distortion, Saturator, Vinyl B   15
 *   Vinyl A                                                    144
 *   Cassette                                                   159
 * Because of it, and because an effect starts from empty memory, the mixer
 * must cross-fade from the dry signal (10 ms is enough) when it inserts or
 * removes one: switched in abruptly they click at about -20 dBFS.
 *
 * Delay memory. init takes delay_frames frames of two words each (left,
 * right), so 2 * delay_frames values of ps_q27, and clears it. Effects with
 * delay_frames 0 ignore the pointer, which may then be NULL.
 *
 * Which memory. The state must be internal memory, always. So must the delay
 * memory of an effect whose delay_frames is PS_FX_INTERNAL_FRAMES or less: it
 * is read sample by sample. Longer delay memory is meant for the external
 * PSRAM: the effect moves runs of consecutive frames between it and the
 * stack, through the functions marked "external" in fx_long.h, and never
 * touches a single word. A stereo block is a run of 64 words, 256 bytes; what
 * each effect moves is given below in words a block (1000 words a block are
 * 6 MB/s) as the mean at its busiest, with knobs turned, tempo changing.
 *
 * Stack. process needs, counted for a Cortex-M4 with everything it calls:
 *   Chromatic pitch shifter                                 4.2 KB
 *   the other delays, reverbs, pitch and performance effects, up to 2.5 KB
 *   filters, drive, dynamics, modulation                    under 0.3 KB
 * Another compiler may need half as much again. init and set need next to
 * nothing.
 *
 * Tempo and position. Modulation rates are note lengths taken from ctx->bpm
 * (limited to 20..300; not a number counts as 120). While ctx->running is
 * set, beat and beat_frac give the song position at the first frame of the
 * block and every tempo effect is held to it: a cycle or a pattern starts at
 * beat 0 and repeats from there. The longest cycle is 32 beats, far longer
 * than a pattern may be, so the caller's beat count must go on across pattern
 * loops and not start again at 0; if it did, long cycles would be cut short
 * and pulled back at every loop. A jump of the position is taken up without a
 * click (oscillators glide onto it, within a second or so, slower the wider
 * their sweep so that the pitch does not dive; the slicer's gate edges cover
 * it). While the song is stopped the oscillators run free from
 * where they are. The ring modulator's carrier is not tied to anything.
 * How exact: while the song runs, beat + beat_frac must be given at every
 * block, within 4 frames of where the song is, and bpm within 0.5 % of its
 * tempo; errors may differ from block to block. The delays and performance
 * effects then meet every line of their grid once, within a frame or two: they
 * go on at the tempo and make up a thirty-second of what they are off in each
 * block. More than 1 ms (48 frames) off counts as a jump of the song. A tempo
 * that changes slowly, as from a MIDI clock, needs nothing special.
 * Delay times and the lengths of the performance effects are note lengths too,
 * within a frame of the tempo. One that does not fit the effect's memory at a
 * slow tempo is halved until it does. When the tempo or the knob changes a
 * time, the old one cross-fades to the new one in 20 ms and the pitch stays;
 * only the tape echo glides, and bends the pitch on the way. */

/* The delays, reverbs, pitch and performance effects. "Mix": up to 0.5 the wet
 * signal comes in beside the untouched dry one (6 dB down at 0.5); from there
 * it goes on to full level while the dry one goes away.
 *
 * Delays. 65536 frames (512 KB) each, external; latency 0 (dry signal).
 * Feedback is 0 to 0.9 and passes a DC blocker and a limiter that leaves
 * everything up to +6 dBFS alone and never lets it pass +12. At 0.9 an echo
 * takes 66 rounds to fall by 60 dB and about 190 to fall silent.
 *   Sync delay          K1 time: 1/8 1/4 1/3 1/2 3/4 1 4/3 3/2 2 beats
 *                       K2 feedback  K3 mix                  192 words a block
 *   Tape echo           K1 time, as above; glides, by at most an octave up and
 *                       7 semitones down. K2 feedback, darker with each round;
 *                       it is as large as the knob up to 0.9, above that it
 *                       goes on to 1.15, and from about 0.95 the echo runs by
 *                       itself, at -14 to -7 dBFS, until the knob is turned
 *                       down again: it does not end when the input does.
 *                       K3 mix. Wow moves the time by up to 13 frames.
 *                                                                175 words
 *   Time-control delay  K1 time of the left side, 13 steps: as above and 1/6
 *                       3/8 2/3 5/4 beats. K2 feedback. K3 time of the right
 *                       side: 1/4 1/3 1/2 2/3 3/4 1 4/3 3/2 2 times that of the
 *                       left. The mix is fixed as if at 0.5.     320 words
 *   Pattern delay       K1 one of 8 rhythms of 8 sixteenth notes. K2 feedback
 *                       of the whole rhythm. K3 mix.             576 words,
 *                       640 while the tempo changes: the echoes then move to
 *                       their new times one after the other, within 0.2 s
 *   Reverse delay       K1 length that plays backwards: 1/8 1/4 1/3 1/2 2/3 3/4
 *                       1 beat, on the grid of the song. K2 feedback K3 mix
 *                                                                188 words
 *   Cloud delay, heavy  K1 time, as the sync delay. K2 cloud: 0 is a plain
 *                       echo; up from there more grains, spread in time, over
 *                       the sides and an octave up, and more feedback (0.25 to
 *                       0.65). K3 mix.                           765 words
 *
 * Reverbs. Latency 0 (dry signal); the first of the wet comes after 16 ms
 * (room) and 27 ms. RT60 is at 1 kHz, within 10 %; the state holds 13 KB of
 * short lines. The wet sound is as loud at every decay. Two unlike sides: in
 * mono the tail is 3 dB down and nothing cancels.
 *   Room                K1 decay 0.4 to 2 s (0.89 s at 0.5). K2 tone: at 4 kHz
 *                       the decay is a quarter, half, 0.8 of that at 0, 0.5, 1.
 *                       K3 mix. 16384 frames (128 KB), external.  520 words
 *   Plate               K1 decay 0.5 to 6 s (1.73 s at 0.5). K2 tone, as above.
 *                       K3 mix. 32768 frames (256 KB), external.  520 words
 *   Shimmer, heavy      K1 decay 1 to 10 s (3.16 s at 0.5). K2 how much of the
 *                       sound goes back in an octave up, 0 to -2 dB. K3 mix.
 *                       40960 frames (320 KB), external.          680 words
 *
 * Pitch and resonance. Latency 0 for the resonators. Their strings are brought
 * to about the loudness of the input, by -12 to +30 dB, whatever it has in
 * common with the notes: within half a second, and only while sound comes in,
 * so that what rings dies away by itself.
 *   Resonator           One string a side. K1 note: A1 (55 Hz) to A5 (880 Hz)
 *                       in semitones, A3 at 0.5. K2 ring: 60 dB in 0.1 to 8 s,
 *                       0.9 s at 0.5. K3 mix. The state holds 8 KB of line.
 *   Chord resonator     Four strings, spread over the sides. K1 root: A2 to A4
 *                       in semitones, A3 at 0.5. K2 chord: fifth, sus 4, minor,
 *                       minor 7, major, major 7, 7, add 9, diminished. K3
 *                       resonance: ring 0.1 to 6 s and more of the wet signal.
 *                       The state holds 16 KB of line.
 *   Chromatic pitch shifter, heavy
 *                       K1 -12 to +12 semitones; 0 (at 0.5) passes the signal
 *                       untouched. K2 window 12 to 70 ms, 29 at 0.5: short
 *                       for drums, long for chords and basses; half a window
 *                       must hold a cycle. K3 mix. The wet signal is late by
 *                       between 2 ms and one window, an attack by up to 1.6.
 *                       No attack is jumped over. The state holds 4 KB of
 *                       search memory. 8192 frames (64 KB), external. 230 words
 *
 * Performance. 65536 frames (512 KB) each, external; latency 0: the live
 * signal passes untouched while nothing is played again. They are at work from
 * the moment they are inserted, on the song's grid: insert one, or turn the
 * knob named below, to play it. They play only what came in since they were
 * inserted; until that is enough, the live signal goes on. All joins, also the
 * return to the live signal, are cross-fades of 5 ms that end on the line, so
 * that a hit on the line keeps its attack. What plays backwards, the start of
 * a tape stop and the start after it, and any join after a jump of the song
 * begin on the line instead.
 *   Loop roll           The first length of each hold is heard live and then
 *                       repeats, sample for sample, until the hold is over.
 *                       K1 length: off, 2, 1, 1/2, 1/4, 1/6, 1/8, 1/12, 1/16
 *                       beats; off at 0 is the way to have it stand ready. K2
 *                       hold: 1, 2, 4, 8, 16 beats, at least two lengths. K3
 *                       level: even at 0.5, below the roll fades by up to 24 dB
 *                       over the hold, above it comes up from there. 162 words
 *   Scatter             Steps play the last one or two steps again: forward,
 *                       backward, at half speed, or a half of one twice. K1 one
 *                       of 8 patterns of 8 steps. K2 how many of the 8 do so; 0
 *                       is off. K3 step: 3/4 1/2 1/4 1/6 1/8 beat. 133 words
 *   Tape stop           Slows down evenly to a halt on a line of the grid. K1
 *                       time: 1/4 1/2 1 2 4 beats, at most 3/4 of the cycle.
 *                       K2 every 1, 2, 4, 8 beats, or at the top at once, and
 *                       silent until it is turned down. K3 time to come up to
 *                       speed after the halt, 0 to 1 beat.        120 words
 *   Downer              The pitch falls through each cycle. K1 cycle: 1/4 1/2 1
 *                       2 4 beats. K2 depth 0 (off) to 18 semitones. K3 curve:
 *                       late, even at 0.5, soon.                  163 words
 *   Back spin           Runs backwards from the present and slows down, up to a
 *                       line of the grid. K1 length: 1/4 1/3 1/2 3/4 1 beat. K2
 *                       every, as the tape stop. K3 first speed 1 to 4, as far
 *                       as the sound taken in reaches.             97 words
 *   Gate stutter        On the beats that K3 picks (none, 4, 2 and 4, 2 to 4,
 *                       all) the first piece of the beat repeats. K1 length:
 *                       1/2 1/3 1/4 1/6 1/8 beat. K2 how much of each piece is
 *                       let through, 0.1 to 1.                    125 words
 *
 * Memory of the largest set of five: five delays or performance effects, 5 x
 * 512 KB = 2.62 MB external; heavy or not makes no difference to that. */

#define PS_FX_PARAMS 3 /* K1 to K3 */
#define PS_FX_BUS_MAX 41
#define PS_FX_INPUT_MAX 17
#define PS_FX_MAX 50   /* distinct effects: 41 bus and 9 input only */

/* Delay memory of up to this many frames (16 KB) must be internal. */
#define PS_FX_INTERNAL_FRAMES 2048

typedef enum {
    PS_FX_FILTER = 0,
    PS_FX_DRIVE,
    PS_FX_DYNAMICS,
    PS_FX_MODULATION,
    PS_FX_DELAY,
    PS_FX_REVERB,
    PS_FX_PITCH,
    PS_FX_PERFORMANCE,
    PS_FX_INPUT
} ps_fx_group;

typedef struct {
    float bpm;
    const ps_block *sidechain; /* key signal for the ducker; may be NULL */
    uint32_t beat;   /* song position at the first frame of the block: */
    float beat_frac; /* whole beats, and the fraction of a beat, 0..1;
                      * 1.0 may come of rounding and counts */
    bool running;    /* whether the song is running; if not, both are ignored */
} ps_fx_ctx;

typedef struct {
    const char *name;
    uint8_t group;  /* ps_fx_group */
    uint8_t heavy;  /* at most two heavy effects run at once */
    uint8_t input_ok, bus_ok;
    uint32_t state_bytes;
    uint32_t delay_frames;
    void (*init)(void *state, ps_q27 *delay);
    void (*set)(void *state, int param, float value01);
    void (*process)(void *state, ps_block *block, const ps_fx_ctx *ctx);
} ps_fx_desc;

/* Effect number id, counting from 0; NULL outside the registry. */
const ps_fx_desc *ps_fx_get(int id);

/* How many effects can be used on the input (true) or on a bus (false). An
 * effect can be both, so these do not add up to the number of ids. */
int ps_fx_count(bool input);

#endif
