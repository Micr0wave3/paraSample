#include "ps_pool.h"

/* A handle is generation * PS_POOL_SLOTS + slot. */
#define MAX_GENERATION (INT32_MAX / PS_POOL_SLOTS - 1)

static bool playing(const ps_pool_slot *slot) {
    return slot->used && !slot->stolen;
}

static void steal(ps_pool_slot *slot) {
    ps_voice_steal(&slot->voice);
    slot->stolen = true;
}

static ps_pool_slot *free_slot(ps_pool *pool) {
    for (int i = 0; i < PS_POOL_SLOTS; i++) {
        if (!pool->slots[i].used) {
            return &pool->slots[i];
        }
    }
    return NULL;
}

/* The playing voice other than `spare` that started first, or NULL. */
static ps_pool_slot *oldest_playing(ps_pool *pool, const ps_pool_slot *spare) {
    ps_pool_slot *oldest = NULL;
    for (int i = 0; i < PS_POOL_SLOTS; i++) {
        ps_pool_slot *slot = &pool->slots[i];
        if (slot != spare && playing(slot) &&
            (!oldest || pool->triggers - slot->started >
                            pool->triggers - oldest->started)) {
            oldest = slot;
        }
    }
    return oldest;
}

/* Steals the oldest voices until `units` more and one more voice fit, besides
 * the voice in `self`, which is left out. */
static void make_room(ps_pool *pool, const ps_pool_slot *self,
                      uint32_t units) {
    uint32_t total = units;
    int voices = 1;
    for (int i = 0; i < PS_POOL_SLOTS; i++) {
        if (&pool->slots[i] != self && playing(&pool->slots[i])) {
            total += pool->slots[i].units;
            voices++;
        }
    }
    while (voices > PS_VOICES || total > (uint32_t)PS_POOL_UNITS << 16) {
        ps_pool_slot *oldest = oldest_playing(pool, self);
        if (!oldest) {
            return;
        }
        steal(oldest);
        total -= oldest->units;
        voices--;
    }
}

static int refuse(const ps_source *source) {
    if (source->done) {
        source->done(source->ctx);
    }
    return -1;
}

/* A stretch state for a note of this mute group, or NULL if there is none. */
static ps_stretch *free_stretch(ps_pool *pool, uint8_t mute_group) {
    int count = 0;
    for (int i = 0; i < PS_POOL_SLOTS; i++) {
        const ps_pool_slot *slot = &pool->slots[i];
        if (playing(slot) && slot->stretch &&
            !(mute_group != 0 && slot->mute_group == mute_group)) {
            count++;
        }
    }
    if (count >= PS_STRETCH_VOICES) {
        return NULL;
    }
    for (int i = 0; i < PS_STRETCH_STATES; i++) {
        bool taken = false;
        for (int j = 0; j < PS_POOL_SLOTS && !taken; j++) {
            taken = pool->slots[j].used &&
                    pool->slots[j].stretch == &pool->stretch[i];
        }
        if (!taken) {
            return &pool->stretch[i];
        }
    }
    return NULL;
}

/* The ratios as a voice of this rate can use them. */
static void limit_ratios(float rate, float *time_ratio, float *pitch_ratio) {
    float t = *time_ratio, p = *pitch_ratio;
    t = !(t >= PS_STRETCH_MIN) ? (t < PS_STRETCH_MIN ? PS_STRETCH_MIN : 1.0f)
        : t > PS_STRETCH_MAX   ? PS_STRETCH_MAX
                               : t;
    p = !(p >= PS_STRETCH_MIN) ? (p < PS_STRETCH_MIN ? PS_STRETCH_MIN : 1.0f)
        : p > PS_STRETCH_MAX   ? PS_STRETCH_MAX
                               : p;
    if (rate * p > PS_STRETCH_MAX_RATE) {
        p = PS_STRETCH_MAX_RATE / rate;
    }
    *time_ratio = t;
    *pitch_ratio = p;
}

typedef struct {
    float time, pitch;
    ps_stretch_mode mode;
} ratios;

static int start_note(ps_pool *pool, const ps_source *source,
                      const ps_voice_params *params, float vel,
                      uint8_t mute_group, const ratios *wanted) {
    if (params->bus > 1) {
        return refuse(source);
    }
    ps_pool_slot *slot = free_slot(pool);
    if (!slot) {
        pool->dropped++;
        return refuse(source);
    }

    ps_voice_params limited = *params;
    if (limited.rate > PS_POOL_MAX_RATE) {
        limited.rate = PS_POOL_MAX_RATE;
    }
    float rate = limited.rate;   /* without the pitch ratio */
    float taken = limited.rate;  /* sample frames per output sample */
    ps_source from = *source;
    ps_stretch *stretch = NULL;
    if (wanted && ps_voice_playable(&limited)) {
        if (rate > PS_STRETCH_MAX_RATE) {
            rate = PS_STRETCH_MAX_RATE;
        }
        float time = wanted->time, pitch = wanted->pitch;
        limit_ratios(rate, &time, &pitch);
        limited.rate = rate * pitch;
        stretch = free_stretch(pool, mute_group);
        if (stretch) {
            taken = rate / time;
            ps_stretch_init(stretch, time, pitch);
            ps_stretch_set_mode(stretch, wanted->mode);
            ps_stretch_range(stretch, &limited);
            from = ps_stretch_source(stretch, source);
            limited.start = limited.loop = 0;
            limited.end = UINT32_MAX;
            limited.mode = ps_voice_looping(&limited) ? PS_LOOP : PS_ONESHOT;
            limited.reverse = 0;
            limited.declick = 0;
        } else {
            taken = limited.rate;
            limited.declick = 1; /* as the stretch would have ended it */
        }
    }

    ps_voice_start(&slot->voice, &from, &limited, vel);
    if (!slot->voice.active) {
        pool->underruns += slot->voice.underruns;
        return refuse(source);
    }

    if (mute_group != 0) {
        for (int i = 0; i < PS_POOL_SLOTS; i++) {
            if (playing(&pool->slots[i]) &&
                pool->slots[i].mute_group == mute_group) {
                steal(&pool->slots[i]);
            }
        }
    }
    slot->units = ps_units_q16(limited.channels, taken);
    make_room(pool, slot, slot->units);
    if (wanted && source->speed) {
        source->speed(source->ctx, taken);
    }
    pool->unstretched += wanted && !stretch;

    slot->used = true;
    slot->stolen = false;
    slot->stretch = stretch;
    slot->shifted = wanted != NULL;
    slot->rate = rate;
    slot->mute_group = mute_group;
    slot->started = pool->triggers++;
    slot->generation =
        slot->generation < MAX_GENERATION ? slot->generation + 1 : 1;
    return (int)slot->generation * PS_POOL_SLOTS + (int)(slot - pool->slots);
}

int ps_pool_trigger(ps_pool *pool, const ps_source *source,
                    const ps_voice_params *params, float vel,
                    uint8_t mute_group) {
    return start_note(pool, source, params, vel, mute_group, NULL);
}

int ps_pool_trigger_stretched(ps_pool *pool, const ps_source *source,
                              const ps_voice_params *params, float vel,
                              uint8_t mute_group, float time_ratio,
                              float pitch_ratio, ps_stretch_mode mode) {
    ratios wanted = {time_ratio, pitch_ratio, mode};
    return start_note(pool, source, params, vel, mute_group, &wanted);
}

/* The slot of the note with this handle, or NULL if it is over. */
static ps_pool_slot *find(ps_pool *pool, int handle) {
    if (handle < PS_POOL_SLOTS) {
        return NULL;
    }
    ps_pool_slot *slot = &pool->slots[handle % PS_POOL_SLOTS];
    return slot->used &&
                   slot->generation == (uint32_t)(handle / PS_POOL_SLOTS)
               ? slot
               : NULL;
}

void ps_pool_release(ps_pool *pool, int handle) {
    ps_pool_slot *slot = find(pool, handle);
    if (slot) {
        ps_voice_release(&slot->voice);
    }
}

void ps_pool_set_stretch(ps_pool *pool, int handle, float time_ratio,
                         float pitch_ratio) {
    ps_pool_slot *slot = find(pool, handle);
    if (!slot || !slot->shifted) {
        return;
    }
    limit_ratios(slot->rate, &time_ratio, &pitch_ratio);
    float rate = slot->rate * pitch_ratio;
    float taken = rate;
    ps_source source = slot->voice.source;
    if (slot->stretch) {
        taken = slot->rate / time_ratio;
        ps_stretch_set(slot->stretch, time_ratio, pitch_ratio);
        source = slot->stretch->input;
    }
    ps_voice_set_rate(&slot->voice, rate);
    slot->units = ps_units_q16(slot->voice.params.channels, taken);
    if (!slot->stolen) {
        make_room(pool, slot, slot->units);
    }
    if (source.speed) {
        source.speed(source.ctx, taken);
    }
}

float ps_pool_units(const ps_pool *pool) {
    uint32_t total = 0;
    for (int i = 0; i < PS_POOL_SLOTS; i++) {
        if (playing(&pool->slots[i])) {
            total += pool->slots[i].units;
        }
    }
    return (float)total / 65536.0f;
}

void ps_pool_render(ps_pool *pool, ps_block buses[2]) {
    for (int i = 0; i < PS_POOL_SLOTS; i++) {
        ps_pool_slot *slot = &pool->slots[i];
        if (!slot->used) {
            continue;
        }
        ps_voice *v = &slot->voice;
        if (!ps_voice_render(v, &buses[v->params.bus]) ||
            (slot->stretch && ps_stretch_ended(slot->stretch))) {
            slot->used = false;
            pool->underruns += v->underruns;
            if (v->source.done) {
                v->source.done(v->source.ctx);
            }
        }
    }
}
