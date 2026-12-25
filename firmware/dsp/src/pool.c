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

/* The playing voice that started first, or NULL if none plays. */
static ps_pool_slot *oldest_playing(ps_pool *pool) {
    ps_pool_slot *oldest = NULL;
    for (int i = 0; i < PS_POOL_SLOTS; i++) {
        ps_pool_slot *slot = &pool->slots[i];
        if (playing(slot) &&
            (!oldest || pool->triggers - slot->started >
                            pool->triggers - oldest->started)) {
            oldest = slot;
        }
    }
    return oldest;
}

/* Steals the oldest voices until `units` more and one more voice fit. */
static void make_room(ps_pool *pool, uint32_t units) {
    uint32_t total = units;
    int voices = 1;
    for (int i = 0; i < PS_POOL_SLOTS; i++) {
        if (playing(&pool->slots[i])) {
            total += pool->slots[i].units;
            voices++;
        }
    }
    while (voices > PS_VOICES || total > (uint32_t)PS_POOL_UNITS << 16) {
        ps_pool_slot *oldest = oldest_playing(pool);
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

int ps_pool_trigger(ps_pool *pool, const ps_source *source,
                    const ps_voice_params *params, float vel,
                    uint8_t mute_group) {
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
    ps_voice_start(&slot->voice, source, &limited, vel);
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
    slot->units = ps_units_q16(limited.channels, limited.rate);
    make_room(pool, slot->units);

    slot->used = true;
    slot->stolen = false;
    slot->mute_group = mute_group;
    slot->started = pool->triggers++;
    slot->generation =
        slot->generation < MAX_GENERATION ? slot->generation + 1 : 1;
    return (int)slot->generation * PS_POOL_SLOTS + (int)(slot - pool->slots);
}

void ps_pool_release(ps_pool *pool, int handle) {
    if (handle < PS_POOL_SLOTS) {
        return;
    }
    ps_pool_slot *slot = &pool->slots[handle % PS_POOL_SLOTS];
    if (slot->used &&
        slot->generation == (uint32_t)(handle / PS_POOL_SLOTS)) {
        ps_voice_release(&slot->voice);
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
        if (!ps_voice_render(v, &buses[v->params.bus])) {
            slot->used = false;
            pool->underruns += v->underruns;
            if (v->source.done) {
                v->source.done(v->source.ctx);
            }
        }
    }
}
