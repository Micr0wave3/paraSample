#ifndef PS_POOL_H
#define PS_POOL_H

#include <stdbool.h>
#include <stdint.h>

#include "ps_stretch.h"
#include "ps_types.h"
#include "ps_voice.h"

/* The voices that play at once, and which of them make way for a new note.
 *
 * At most PS_VOICES voices and PS_POOL_UNITS stream units play. A mono voice
 * costs 0.5 units and a stereo voice 1.0, times its playback rate. When a new
 * note would break either limit, the oldest voices are stolen until both
 * hold. A stolen or muted voice fades out over 5 ms in its slot and counts
 * towards neither limit. If every slot is taken, the new note is dropped; a
 * voice is never cut dead.
 *
 * A voice may be time-stretched and pitch-shifted, see ps_stretch.h. At most
 * PS_STRETCH_VOICES are, not counting stolen ones. A further note that asks
 * for it is played without the stretch: at its pitch, so its length changes
 * with it, and pool.unstretched counts it. The new note gives way rather than
 * the oldest stretched one, which is likely to be a loop that the others are
 * played over, and whose stretch is still needed while it fades. There is one
 * spare stretch state for a stolen voice's 5 ms fade; a note that finds none
 * free is also played without.
 *
 * A stretched one-shot always fades at its end, and so does one that got no
 * stretch. mode says what the sample is, see ps_stretch.h.
 *
 * A stretched voice reads its sample at rate / time_ratio, and costs stream
 * units at that rate. Its own rate is limited to PS_STRETCH_MAX_RATE, and so
 * is rate times pitch_ratio, by lowering the pitch ratio.
 *
 * All functions on one pool belong to one thread, the audio thread. */

#define PS_POOL_SLOTS 48       /* 32 playing and 16 fading out */
#define PS_POOL_UNITS 32       /* stream units */
#define PS_POOL_MAX_RATE 4.0f  /* faster rates are limited to this */
#define PS_STRETCH_VOICES 8
#define PS_STRETCH_STATES (PS_STRETCH_VOICES + 1)
#define PS_STRETCH_MAX_RATE 2.0f

typedef struct {
    ps_voice voice;
    uint32_t units;      /* 16.16 */
    uint32_t started;    /* value of ps_pool.triggers at the start */
    uint32_t generation; /* of the handle, 0 before the first note */
    uint8_t mute_group;
    bool used;
    bool stolen;         /* fading out; counts towards no limit */
    ps_stretch *stretch; /* NULL if the voice is not stretched */
    bool shifted;        /* started with ratios, stretched or not */
    float rate;          /* of the params, without the pitch ratio */
} ps_pool_slot;

/* The caller owns the storage. A zeroed pool is empty and ready. underruns
 * and dropped are meant to be read from outside. */
typedef struct {
    uint32_t underruns;  /* notes that ran out of data, added as they finish */
    uint32_t dropped;    /* notes refused because no slot was free */
    uint32_t unstretched; /* notes that asked for a stretch and got none */

    uint32_t triggers;
    ps_pool_slot slots[PS_POOL_SLOTS];
    ps_stretch stretch[PS_STRETCH_STATES];
} ps_pool;

/* Stream units of a voice in 16.16, for a rate above 0. */
static inline uint32_t ps_units_q16(uint8_t channels, float rate) {
    float limited = rate < PS_POOL_MAX_RATE ? rate : PS_POOL_MAX_RATE;
    return (uint32_t)(limited * (channels == 2 ? 65536.0f : 32768.0f));
}

/* Starts a note. A non-zero mute_group first cuts every voice of that group.
 * Returns a handle above 0, or -1 if the note was refused: no free slot, a
 * bus above 1, or a range or source that cannot start. A refused note leaves
 * the other voices alone.
 *
 * source->done is called exactly once: when the voice has finished, or before
 * this returns if the note is refused. It must not call the pool. */
int ps_pool_trigger(ps_pool *pool, const ps_source *source,
                    const ps_voice_params *params, float vel,
                    uint8_t mute_group);

/* The same, time-stretched by time_ratio and pitch-shifted by pitch_ratio,
 * in the given mode (PS_STRETCH_TONAL unless the pad says otherwise).
 * params->declick is ignored: a stretched one-shot always fades at its end. */
int ps_pool_trigger_stretched(ps_pool *pool, const ps_source *source,
                              const ps_voice_params *params, float vel,
                              uint8_t mute_group, float time_ratio,
                              float pitch_ratio, ps_stretch_mode mode);

/* Changes the ratios of a note started with ps_pool_trigger_stretched; one
 * that plays without the stretch follows the pitch ratio only. If the note
 * now needs more stream units than are free, the oldest others are stolen.
 * A handle whose note is over does nothing. */
void ps_pool_set_stretch(ps_pool *pool, int handle, float time_ratio,
                         float pitch_ratio);

/* Note off, see ps_voice_release. A handle whose note is over does nothing. */
void ps_pool_release(ps_pool *pool, int handle);

/* Stream units of the voices now playing. */
float ps_pool_units(const ps_pool *pool);

/* Adds one block of every voice into the bus named by its params. The buses
 * are not cleared. */
void ps_pool_render(ps_pool *pool, ps_block buses[2]);

#endif
