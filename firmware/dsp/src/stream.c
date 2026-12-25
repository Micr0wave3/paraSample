#include "ps_stream.h"

#include <string.h>

/* An extent is what one request fetches: consecutive sample frames, cut at
 * block boundaries and at the points where the playing order jumps or turns.
 * Both sides work out the same extents, so only counts pass between them. */

#define BLOCK_RING 32 /* entries in ps_stream_slot.blocks, above the quota */
#define MIN_BLOCKS 3
#define BLOCKS_PER_UNIT 6
#define SAMPLES_PER_MS ((float)PS_FS / 1000.0f)

/* The publish step. Everything written before publish(p, x) is visible to a
 * thread that has read x with observe(p). */
static inline void publish(_Atomic uint32_t *word, uint32_t value) {
    atomic_store_explicit(word, value, memory_order_release);
}

static inline uint32_t observe(const _Atomic uint32_t *word) {
    return atomic_load_explicit(word, memory_order_acquire);
}

/* True if the slot is still in the session that `session` was read from.
 * What was read of the audio side's fields in between is then consistent. */
static inline bool unchanged(const ps_stream_slot *slot, uint32_t session) {
    atomic_thread_fence(memory_order_acquire);
    return atomic_load_explicit(&slot->session, memory_order_relaxed) ==
           session;
}

static uint32_t min_u32(uint32_t a, uint32_t b) {
    return a < b ? a : b;
}

/* ---- The playing order ---- */

static ps_stream_cursor cursor_start(const ps_stream_plan *plan) {
    ps_stream_cursor c = {plan->first, plan->length, plan->dir};
    return c;
}

static void cursor_move(ps_stream_cursor *c, uint32_t frames) {
    c->frame = c->dir > 0 ? c->frame + frames : c->frame - frames;
    c->left -= frames;
}

/* Starts the next pass of a loop. */
static void cursor_turn(const ps_stream_plan *plan, ps_stream_cursor *c) {
    uint32_t skipped = 0;
    if (plan->mode == PS_PINGPONG && plan->end - plan->low > 1) {
        c->dir = (int8_t)-c->dir;
        skipped = 1; /* the turning frame is not repeated */
    }
    c->left = plan->end - plan->low - skipped;
    c->frame = c->dir > 0 ? plan->low + skipped : plan->end - 1 - skipped;
}

/* Frames from the start of the first pass to a frame in it. */
static uint32_t from_start(const ps_stream_plan *plan, uint32_t frame) {
    return plan->dir > 0 ? frame - plan->first : plan->first - frame;
}

/* Length of the extent at card position `at` of the playing order. */
static uint32_t extent(const ps_stream_plan *plan, const ps_stream_cursor *c,
                       uint32_t at) {
    uint32_t block = 1u << plan->shift;
    return min_u32(block - (at & (block - 1)), c->left);
}

/* A rate as 16.16, limited like the pool's, and above 0. */
static uint32_t pace_of(float rate) {
    rate = rate < PS_POOL_MAX_RATE ? rate : PS_POOL_MAX_RATE;
    uint32_t pace = rate > 0.0f ? (uint32_t)(rate * 65536.0f) : 0;
    return pace ? pace : 1;
}

/* Blocks that a stream taking frames at this pace may hold. */
static uint8_t quota_for(uint8_t channels, uint32_t pace) {
    uint32_t units = channels == 2 ? pace : pace / 2;
    uint32_t blocks = (units * BLOCKS_PER_UNIT + 0xFFFFu) >> 16;
    return (uint8_t)(blocks > MIN_BLOCKS ? blocks : MIN_BLOCKS);
}

/* The quota now. A loop that is kept always has room for itself. */
static uint32_t quota_now(const ps_stream_slot *slot,
                          const ps_stream_plan *plan) {
    uint32_t quota = quota_for(
        plan->channels,
        atomic_load_explicit(&slot->pace, memory_order_relaxed));
    bool kept = (plan->mode == PS_LOOP || plan->mode == PS_PINGPONG) &&
                !plan->endless;
    return kept && plan->quota > quota ? plan->quota : quota;
}

/* Output samples that `frames` frames last. */
static float output_time(const ps_stream_slot *slot, uint32_t frames) {
    return (float)frames * 65536.0f /
           (float)atomic_load_explicit(&slot->pace, memory_order_relaxed);
}

/* Works out the plan. Returns false if the voice could not play it. */
static bool make_plan(ps_stream_plan *plan, const ps_stream_sample *sample,
                      const ps_voice_params *p) {
    bool looping = p->mode == PS_LOOP || p->mode == PS_PINGPONG;
    if (p->end <= p->start || !(p->rate > 0.0f) ||
        (looping && (p->loop < p->start || p->loop >= p->end))) {
        return false;
    }
    memset(plan, 0, sizeof *plan);
    plan->sample = *sample;
    plan->mode = p->mode;
    plan->dir = p->reverse ? -1 : 1;
    plan->low = looping ? p->loop : p->start;
    plan->end = p->end;
    plan->first = p->reverse ? p->end - 1 : p->start;
    plan->length = p->end - (p->reverse ? plan->low : p->start);
    plan->channels = p->channels == 2 ? 2 : 1;
    plan->shift = p->channels == 2 ? 12 : 13;
    plan->quota = quota_for(plan->channels, pace_of(p->rate));

    uint32_t offset = plan->first - sample->head_first;
    if (plan->first >= sample->head_first && offset < sample->head_frames) {
        plan->in_head =
            min_u32(plan->length,
                    p->reverse ? offset + 1 : sample->head_frames - offset);
    }

    /* A loop is kept if the blocks it touches in its first pass fit. */
    if (looping && plan->in_head < plan->length) {
        uint32_t loop_from = plan->length - (plan->end - plan->low);
        uint32_t last =
            (plan->length - plan->in_head - 1) >> plan->shift;
        plan->keep = loop_from > plan->in_head
                         ? (loop_from - plan->in_head) >> plan->shift
                         : 0;
        plan->endless = last - plan->keep >= plan->quota;
    }
    return true;
}

/* ---- Audio side ---- */

/* Finds the next stretch of frames that lie side by side in memory. */
static bool next_run(ps_stream_slot *slot) {
    const ps_stream_plan *plan = &slot->plan;
    ps_stream_cursor *c = &slot->out;
    bool looping = plan->mode == PS_LOOP || plan->mode == PS_PINGPONG;
    if (c->left == 0) {
        if (!looping) {
            return false;
        }
        cursor_turn(plan, c);
        slot->turned = true;
    }

    /* Loops that are kept are found by frame number after the first pass,
     * and may be crossed in either direction. */
    bool kept = slot->turned && !plan->endless;
    bool back = kept && c->dir != plan->dir;
    uint32_t place = from_start(plan, c->frame);
    if ((!slot->turned || kept) && place < plan->in_head) {
        slot->at = plan->sample.head +
                   (size_t)(c->frame - plan->sample.head_first) *
                       plan->channels;
        slot->run = back ? place + 1 : plan->in_head - place;
    } else {
        if (observe(&slot->adopted) !=
            atomic_load_explicit(&slot->session, memory_order_relaxed)) {
            return false;
        }
        uint32_t mask = (1u << plan->shift) - 1;
        uint32_t at, first_in_block, frames;
        if (kept) {
            at = place - plan->in_head;
            uint32_t offset = at & mask;
            uint32_t size = min_u32(
                mask + 1, plan->length - plan->in_head - (at - offset));
            first_in_block = plan->dir > 0 ? offset : size - 1 - offset;
            frames = back ? offset + 1 : size - offset;
        } else {
            /* Data arrives in whole extents, and this is the start of one. */
            at = atomic_load_explicit(&slot->played, memory_order_relaxed);
            if (observe(&slot->filled) == at) {
                return false;
            }
            frames = extent(plan, c, at);
            first_in_block = (at & mask) + (c->dir > 0 ? 0 : frames - 1);
        }
        uint32_t block = slot->blocks[(at >> plan->shift) % BLOCK_RING];
        slot->at = slot->storage + (size_t)block * PS_STREAM_BLOCK_WORDS +
                   (size_t)first_in_block * plan->channels;
        slot->run = frames;
    }
    slot->run = min_u32(slot->run, c->left);
    c->left -= slot->run;
    return true;
}

static bool stream_read(void *ctx, uint32_t frame, int16_t out[2]) {
    ps_stream_slot *slot = ctx;
    if (slot->run == 0 && !next_run(slot)) {
        return false;
    }
    if (frame != slot->out.frame) {
        return false; /* the voice does not follow this playing order */
    }
    out[0] = slot->at[0];
    if (slot->plan.channels == 2) {
        out[1] = slot->at[1];
    }
    slot->run--;
    if (slot->out.dir > 0) {
        slot->out.frame++;
        slot->at += slot->run ? slot->plan.channels : 0;
    } else {
        slot->out.frame--;
        slot->at -= slot->run ? slot->plan.channels : 0;
    }
    publish(&slot->played,
            atomic_load_explicit(&slot->played, memory_order_relaxed) + 1);
    return true;
}

static void stream_done(void *ctx) {
    ps_stream_slot *slot = ctx;
    publish(&slot->session,
            atomic_load_explicit(&slot->session, memory_order_relaxed) + 1);
}

static void stream_speed(void *ctx, float rate) {
    ps_stream_slot *slot = ctx;
    atomic_store_explicit(&slot->pace, pace_of(rate), memory_order_relaxed);
}

static bool no_data(void *ctx, uint32_t frame, int16_t out[2]) {
    (void)ctx;
    (void)frame;
    (void)out;
    return false;
}

bool ps_stream_open(ps_stream *s, const ps_stream_sample *sample,
                    const ps_voice_params *params, ps_source *out) {
    *out = (ps_source){no_data, NULL, NULL, NULL};
    ps_stream_slot *slot = NULL;
    uint32_t session = 0;
    for (int i = 0; i < PS_STREAM_SLOTS && !slot; i++) {
        session = atomic_load_explicit(&s->slots[i].session,
                                       memory_order_relaxed);
        if (session % 2 == 0) {
            slot = &s->slots[i];
        }
    }
    /* The card side may be looking at the old plan; it checks the session
     * again afterwards, so the slot must be seen closed before this. */
    atomic_thread_fence(memory_order_release);
    if (!slot || !make_plan(&slot->plan, sample, params)) {
        return false;
    }
    slot->storage = s->storage;
    slot->out = cursor_start(&slot->plan);
    slot->run = 0;
    slot->turned = false;
    atomic_store_explicit(&slot->played, 0u - slot->plan.in_head,
                          memory_order_relaxed);
    atomic_store_explicit(&slot->pace, pace_of(params->rate),
                          memory_order_relaxed);
    publish(&slot->session, session + 1);
    *out = (ps_source){stream_read, slot, stream_done, stream_speed};
    return true;
}

/* ---- Card side ---- */

void ps_stream_init(ps_stream *s, int16_t *storage) {
    memset(s, 0, sizeof *s);
    s->storage = storage;
    for (int i = 0; i < PS_STREAM_BLOCKS; i++) {
        s->free_blocks[s->free_count++] = (uint16_t)i;
    }
}

static void return_block(ps_stream *s, ps_stream_slot *slot) {
    uint16_t block = slot->blocks[slot->returned++ % BLOCK_RING];
    if (!s->in_flight[block]) { /* else ps_stream_complete returns it */
        s->free_blocks[s->free_count++] = block;
    }
}

/* Follows the audio side when it has closed or reopened the slot. */
static void adopt(ps_stream *s, ps_stream_slot *slot) {
    uint32_t session = observe(&slot->session);
    if (session == atomic_load_explicit(&slot->adopted,
                                        memory_order_relaxed)) {
        return;
    }
    while (slot->returned != slot->given) {
        return_block(s, slot);
    }
    /* From here on, reads for the old session are recognised as late. */
    publish(&slot->adopted, session & ~1u);
    if (session % 2 != 0) {
        slot->card_plan = slot->plan;
        if (!unchanged(slot, session)) {
            return; /* closed meanwhile; look again next time */
        }
        const ps_stream_plan *plan = &slot->card_plan;
        slot->in = cursor_start(plan);
        cursor_move(&slot->in, plan->in_head);
        slot->given = 0;
        slot->returned = 0;
        slot->reading = false;
        slot->complete = slot->in.left == 0;
        atomic_store_explicit(&slot->filled, 0, memory_order_relaxed);
        publish(&slot->adopted, session);
    }
}

/* Takes back the blocks that have been played. */
static void collect(ps_stream *s, ps_stream_slot *slot, uint32_t played) {
    const ps_stream_plan *plan = &slot->card_plan;
    bool looping = plan->mode == PS_LOOP || plan->mode == PS_PINGPONG;
    while (slot->returned != slot->given) {
        uint32_t end = (slot->returned + 1) << plan->shift;
        if ((int32_t)(played - end) < 0 ||
            (looping && !plan->endless && slot->returned >= plan->keep)) {
            return;
        }
        return_block(s, slot);
    }
}

/* Adopts new sessions and collects played blocks in every slot, so that all
 * the blocks that are free can be counted on when a read is chosen. */
static void tidy(ps_stream *s) {
    for (int i = 0; i < PS_STREAM_SLOTS; i++) {
        ps_stream_slot *slot = &s->slots[i];
        adopt(s, slot);
        uint32_t session =
            atomic_load_explicit(&slot->adopted, memory_order_relaxed);
        if (session % 2 == 0) {
            continue;
        }
        uint32_t played = observe(&slot->played);
        if (unchanged(slot, session)) {
            collect(s, slot, played);
        }
    }
}

bool ps_stream_next(ps_stream *s, ps_read_req *req) {
    ps_stream_slot *best = NULL;
    float least = 0.0f;
    tidy(s);
    for (int i = 0; i < PS_STREAM_SLOTS; i++) {
        ps_stream_slot *slot = &s->slots[i];
        uint32_t session =
            atomic_load_explicit(&slot->adopted, memory_order_relaxed);
        if (session % 2 == 0) {
            continue;
        }
        uint32_t played = observe(&slot->played);
        if (!unchanged(slot, session)) {
            continue;
        }
        if (slot->complete || slot->reading) {
            continue;
        }
        const ps_stream_plan *plan = &slot->card_plan;
        uint32_t filled =
            atomic_load_explicit(&slot->filled, memory_order_relaxed);
        bool new_block = filled % (1u << plan->shift) == 0;
        if (new_block && (s->free_count == 0 ||
                          slot->given - slot->returned >=
                              quota_now(slot, plan))) {
            continue;
        }
        float in_hand = output_time(slot, filled - played);
        if (!best || in_hand < least) {
            best = slot;
            least = in_hand;
        }
    }
    if (!best) {
        return false;
    }

    const ps_stream_plan *plan = &best->card_plan;
    uint32_t filled =
        atomic_load_explicit(&best->filled, memory_order_relaxed);
    uint32_t offset = filled % (1u << plan->shift);
    if (offset == 0) {
        best->blocks[best->given++ % BLOCK_RING] =
            s->free_blocks[--s->free_count];
    }
    uint16_t block = best->blocks[(best->given - 1) % BLOCK_RING];
    uint32_t frames = extent(plan, &best->in, filled);
    best->reading = true;
    s->in_flight[block] = true;

    req->id = plan->sample.id;
    req->first =
        best->in.dir > 0 ? best->in.frame : best->in.frame - (frames - 1);
    req->frames = frames;
    req->channels = plan->channels;
    req->dst = s->storage + (size_t)block * PS_STREAM_BLOCK_WORDS +
               (size_t)offset * plan->channels;
    req->slot = (uint8_t)(best - s->slots);
    req->block = block;
    req->session = atomic_load_explicit(&best->adopted, memory_order_relaxed);
    return true;
}

void ps_stream_complete(ps_stream *s, const ps_read_req *req) {
    if (!s->in_flight[req->block]) {
        return;
    }
    s->in_flight[req->block] = false;
    ps_stream_slot *slot = &s->slots[req->slot];
    if (req->session !=
        atomic_load_explicit(&slot->adopted, memory_order_relaxed)) {
        s->free_blocks[s->free_count++] = req->block;
        return;
    }
    slot->reading = false;
    cursor_move(&slot->in, req->frames);
    if (slot->in.left == 0) {
        if (slot->card_plan.endless) {
            cursor_turn(&slot->card_plan, &slot->in);
        } else {
            slot->complete = true;
        }
    }
    publish(&slot->filled,
            atomic_load_explicit(&slot->filled, memory_order_relaxed) +
                req->frames);
}

bool ps_stream_may_write(const ps_stream *s) {
    for (int i = 0; i < PS_STREAM_SLOTS; i++) {
        const ps_stream_slot *slot = &s->slots[i];
        uint32_t session = observe(&slot->session);
        if (session % 2 == 0) {
            continue;
        }
        ps_stream_plan plan;
        ps_stream_cursor in;
        uint32_t filled = 0;
        bool complete;
        if (atomic_load_explicit(&slot->adopted, memory_order_relaxed) ==
            session) {
            plan = slot->card_plan;
            in = slot->in;
            filled = atomic_load_explicit(&slot->filled, memory_order_relaxed);
            complete = slot->complete;
        } else { /* opened since the last ps_stream_next */
            plan = slot->plan;
            in = cursor_start(&plan);
            cursor_move(&in, plan.in_head);
            complete = in.left == 0;
        }
        uint32_t played = observe(&slot->played);
        if (!unchanged(slot, session)) {
            return false;
        }
        if (complete) {
            continue;
        }
        uint32_t frames = extent(&plan, &in, filled);
        bool split = frames < 1u << plan.shift &&
                     (plan.endless || frames < in.left);
        float needed = SAMPLES_PER_MS *
                       (float)(PS_STREAM_WRITE_MS +
                               (split ? PS_STREAM_SPLIT_MS : 0));
        if (output_time(slot, filled - played) < needed) {
            return false;
        }
    }
    return true;
}
