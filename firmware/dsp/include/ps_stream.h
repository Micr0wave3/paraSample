#ifndef PS_STREAM_H
#define PS_STREAM_H

#include <stdatomic.h>
#include <stdbool.h>
#include <stdint.h>

#include "ps_pool.h"
#include "ps_voice.h"

/* Keeps playing voices supplied with sample data from the card.
 *
 * Each voice gets a stream, which follows its playing order: forward,
 * reverse, loop and ping-pong. The first frames come from the head, a stretch
 * of the sample already in memory; the rest is read ahead into blocks shared
 * by all streams. A stream may hold 6 blocks per stream unit, at least 3. A
 * range or loop that fits in the head needs no reads, and a loop that fits in
 * the head and the stream's blocks is read once and kept.
 *
 * Threads. The two sides may run on different hardware threads of one tile.
 * There are no locks; every shared word has one writer.
 *
 *   Audio side: ps_stream_open, and the read, done and speed functions of
 *               the ps_source it returns. This is the thread that owns the
 *               pool.
 *   Card side:  ps_stream_next, ps_stream_complete, ps_stream_may_write.
 *
 *   word      writer  meaning
 *   session   audio   odd while open; the plan is written before it turns odd
 *   played    audio   frames taken; blocks behind it may be reused
 *   pace      audio   rate at which they are being taken
 *   adopted   card    the session that `filled` and `blocks` belong to
 *   filled    card    frames ready; data and block numbers are written first
 *
 * Call ps_stream_init before either side starts. */

#define PS_STREAM_SLOTS PS_POOL_SLOTS
#define PS_STREAM_BLOCKS 288
#define PS_STREAM_BLOCK_BYTES 16384
#define PS_STREAM_BLOCK_WORDS (PS_STREAM_BLOCK_BYTES / 2)
#define PS_STREAM_HEAD_FRAMES (PS_FS * 2 / 5) /* 400 ms */

/* A write may start only while every stream that still needs card data has
 * this much in hand, in output time. It covers a 250 ms stall, the write
 * itself and one 16 KB read for each of 32 voices. Where a stream's next read
 * is cut short, at a loop point, it needs a second one soon after, so SPLIT
 * is added: 32 more reads of 0.5 ms each. The sum stays below 341 ms, the
 * least that a stream with all its blocks full can have in hand. With a limit
 * well above that, voices that empty their blocks in turn would keep
 * recording locked out for good. */
#define PS_STREAM_WRITE_MS 320
#define PS_STREAM_SPLIT_MS 16

/* What the stream needs to know about a sample. The head must contain the
 * first frames in playing order: from start going forward, or down from end-1
 * in reverse. It must stay valid until the stream's done(). */
typedef struct {
    uint32_t id;           /* caller's number, copied into each request */
    const int16_t *head;   /* interleaved if stereo */
    uint32_t head_first;   /* sample frame held in head[0] */
    uint32_t head_frames;
} ps_stream_sample;

/* One card read: `frames` frames of sample `id` from frame `first`, at most
 * 16 KB, to be stored at dst in file order. Requests are in frames of the
 * sample. They are not aligned to card sectors: that is the card driver's
 * job. */
typedef struct {
    uint32_t id;
    uint32_t first, frames;
    uint8_t channels;
    int16_t *dst;

    /* For ps_stream_complete. */
    uint8_t slot;
    uint16_t block;
    uint32_t session;
} ps_read_req;

/* Fixed description of one playing order, worked out by ps_stream_open. */
typedef struct {
    ps_stream_sample sample;
    uint32_t first;      /* first frame played */
    uint32_t low, end;   /* the loop, or the whole range of a one-shot */
    uint32_t length;     /* frames in the first pass */
    uint32_t in_head;    /* how many of those come from the head */
    int8_t dir;          /* of the first pass */
    uint8_t mode;        /* ps_play_mode */
    uint8_t channels;
    uint8_t shift;       /* log2 of the frames in a block */
    uint8_t quota;       /* blocks this stream may hold at its first rate */
    bool endless;        /* a loop too long to keep; reads never stop */
    uint32_t keep;       /* blocks from this one on are kept, for a loop that
                            is not endless */
} ps_stream_plan;

/* A place in the playing order. */
typedef struct {
    uint32_t frame;
    uint32_t left;       /* frames before the next loop point or turn */
    int8_t dir;
} ps_stream_cursor;

/* Positions count frames in playing order from the end of the head, modulo
 * 2^32, so a stream starts at -in_head. Only differences are compared. */
typedef struct {
    /* Written by the audio side. */
    _Atomic uint32_t session;
    _Atomic uint32_t played;
    _Atomic uint32_t pace; /* rate, 16.16; may change while open */
    ps_stream_plan plan;
    const int16_t *storage;
    ps_stream_cursor out;
    const int16_t *at;     /* the next frame's data */
    uint32_t run;          /* frames left at `at` */
    bool turned;           /* past the first pass */

    /* Written by the card side. */
    _Atomic uint32_t adopted;
    _Atomic uint32_t filled;
    uint16_t blocks[32];   /* block numbers, by position / block size */
    ps_stream_plan card_plan;
    ps_stream_cursor in;
    uint32_t given;        /* blocks taken since the start */
    uint32_t returned;     /* blocks given back since the start */
    bool reading;          /* a request is with the card */
    bool complete;         /* nothing left to fetch */
} ps_stream_slot;

/* The caller owns all storage. */
typedef struct {
    int16_t *storage;
    ps_stream_slot slots[PS_STREAM_SLOTS];

    /* Card side only. */
    uint16_t free_blocks[PS_STREAM_BLOCKS];
    uint16_t free_count;
    bool in_flight[PS_STREAM_BLOCKS];
} ps_stream;

/* storage holds PS_STREAM_BLOCKS blocks of PS_STREAM_BLOCK_WORDS words. */
void ps_stream_init(ps_stream *s, int16_t *storage);

/* Audio side. Opens a stream for a voice that is about to start with these
 * params, and stores its source in *out. Pass that to ps_pool_trigger, which
 * closes the stream through done().
 *
 * Returns false if the range or rate cannot be played, or every slot is open.
 * *out is then a source with no data and may still be passed on: the pool
 * refuses the note and counts it if need be. */
bool ps_stream_open(ps_stream *s, const ps_stream_sample *sample,
                    const ps_voice_params *params, ps_source *out);

/* Card side. Stores the most urgent card read in *req, that of the voice
 * which would run out first. Returns false if there is nothing to read now.
 * It may be called again before the read completes; each stream has at most
 * one read outstanding. */
bool ps_stream_next(ps_stream *s, ps_read_req *req);

/* Card side. The data of req is in place. Every request must be completed
 * once, even if its voice has ended: its block stays reserved until then, and
 * late data is discarded here. A failed read must be tried again, not
 * completed; meanwhile the voice fades out if it runs dry. */
void ps_stream_complete(ps_stream *s, const ps_read_req *req);

/* Card side. Whether a write that may stall for 250 ms can start now. Ask
 * before every write of up to 16 KB.
 *
 * A note above 1.25 times the original pitch starts with less than 320 ms in
 * hand. The gate shuts until its first reads are done, and if it starts
 * during a stall it may run dry and fade out. A large chord of such notes
 * started during a stall can, very rarely, also delay reads long enough for
 * voices at normal pitch to drop out. In a roll of such notes where each
 * keeps ringing when the next starts, with all 32 stereo units in use, the
 * gate stays usable from about 24 ms between hits an octave up and 76 ms two
 * octaves up; in a faster roll it may stay shut while the roll lasts.
 *
 * For a time-stretched voice the pitch that counts here is how fast it reads,
 * rate / time_ratio. It also reads up to 40 ms ahead of what it plays, so
 * that much less of the head is in hand. */
bool ps_stream_may_write(const ps_stream *s);

#endif
