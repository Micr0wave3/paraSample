#ifndef PS_LINK_H
#define PS_LINK_H

/* Link between the XU316 main board and the RP2350 panel board. Shared by
 * both chips. messages.md describes every message and its byte layout.
 *
 * On the wire a frame is COBS(type, seq, payload, crc16) followed by 0x00.
 * The CRC is CRC-16/CCITT-FALSE over type, seq and payload. Every multi-byte
 * field is little-endian. There is no global state and no allocation. */

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define PS_LINK_VERSION 1
#define PS_LINK_BAUD 2000000
#define PS_LINK_PAYLOAD_MAX 64
/* Largest frame: COBS code byte, type, seq, payload, CRC, delimiter. */
#define PS_LINK_FRAME_MAX (PS_LINK_PAYLOAD_MAX + 6)

#define PS_LINK_PADS 17
#define PS_LINK_PAD_ALL 255 /* calibrate only */
#define PS_LINK_BUTTONS 32
#define PS_LINK_LEDS 49
#define PS_LINK_KNOBS 4
#define PS_LINK_KNOB_VOLUME 3
#define PS_LINK_LEDS_PER_MSG 16
#define PS_LINK_PARAMS 32
#define PS_LINK_TEXTS 16
#define PS_LINK_TEXT_MAX 24
#define PS_LINK_WAVE_COLUMNS 128
#define PS_LINK_WAVE_PER_MSG 31
#define PS_LINK_MARKS_MAX 64 /* slices of one sample */
#define PS_LINK_MARKS_PER_MSG 31
#define PS_LINK_BLOCK_MAX 60
#define PS_LINK_IMAGE_MAX 0x400000u /* 4 MB, the panel flash */
#define PS_LINK_BOARD_PANEL 0x0001u
#define PS_LINK_BOOT_MAGIC 0x544F4F42u /* "BOOT" */

typedef enum {
    /* both directions */
    PS_LINK_HELLO = 0x01,
    PS_LINK_RESEND = 0x02,
    /* panel to main */
    PS_LINK_PAD_HIT = 0x10,
    PS_LINK_PAD_PRESSURE = 0x11,
    PS_LINK_PAD_RELEASE = 0x12,
    PS_LINK_BUTTON = 0x13,
    PS_LINK_KNOB = 0x14,
    PS_LINK_ENCODER = 0x15,
    PS_LINK_POWER = 0x16,
    PS_LINK_CALIBRATE_STATUS = 0x17,
    /* main to panel */
    PS_LINK_LEDS_BLOCK = 0x20,
    PS_LINK_PAGE = 0x21,
    PS_LINK_PARAM = 0x22,
    PS_LINK_TEXT = 0x23,
    PS_LINK_WAVE = 0x24,
    PS_LINK_PAD_SETTINGS = 0x25,
    PS_LINK_CALIBRATE = 0x26,
    PS_LINK_MARKS = 0x27,
    /* firmware update */
    PS_LINK_ENTER_BOOTLOADER = 0x30,
    PS_LINK_UPDATE_BEGIN = 0x31,
    PS_LINK_UPDATE_BLOCK = 0x32,
    PS_LINK_UPDATE_END = 0x33,
    PS_LINK_UPDATE_STATUS = 0x34
} ps_link_type;

/* ---- framing ---------------------------------------------------------- */

typedef struct {
    uint8_t type;
    uint8_t seq;
    uint8_t len;
    uint8_t payload[PS_LINK_PAYLOAD_MAX];
} ps_link_msg;

/* Receiver for one direction. All zero is a valid starting state. */
typedef struct {
    uint32_t missing; /* frames skipped, going by the sequence numbers */
    uint32_t errors;  /* damaged or oversized frames dropped */
    uint8_t buf[PS_LINK_FRAME_MAX - 1];
    uint8_t len;
    uint8_t last_seq;
    bool have_seq;
    bool overflow;
} ps_link_rx;

void ps_link_rx_init(ps_link_rx *rx);

/* Writes one frame, delimiter included, and returns its length. Returns 0 and
 * writes nothing if n exceeds PS_LINK_PAYLOAD_MAX or cap is too small.
 * PS_LINK_FRAME_MAX is always enough. payload may be NULL when n is 0. */
size_t ps_link_encode(uint8_t *out, size_t cap, uint8_t type, uint8_t seq,
                      const void *payload, size_t n);

/* Takes one received byte. Returns true and fills *out when that byte
 * completes a good frame. Safe for any input. */
bool ps_link_feed(ps_link_rx *rx, uint8_t byte, ps_link_msg *out);

uint16_t ps_link_crc16(const void *data, size_t n);

/* CRC-32 (IEEE, as in zlib) for firmware images. Pass 0 to start, then the
 * previous result to continue. */
uint32_t ps_link_crc32(uint32_t crc, const void *data, size_t n);

/* ---- messages --------------------------------------------------------- */

typedef enum {
    PS_LINK_OK = 0,
    PS_LINK_UNKNOWN_TYPE,     /* from a newer version: ignore it */
    PS_LINK_WRONG_TYPE,       /* a different unpack function is needed */
    PS_LINK_BAD_LENGTH,
    PS_LINK_BAD_VALUE,
    PS_LINK_VERSION_MISMATCH  /* hello only */
} ps_link_status;

typedef enum { PS_LINK_MAIN, PS_LINK_PANEL, PS_LINK_PANEL_BOOT } ps_link_role;

typedef enum {
    PS_LINK_HELLO_HEARTBEAT,
    PS_LINK_HELLO_ASK,   /* "I have just started: answer me" */
    PS_LINK_HELLO_ANSWER
} ps_link_hello_kind;

typedef struct {
    uint8_t protocol; /* PS_LINK_VERSION */
    uint8_t role;     /* ps_link_role */
    uint8_t fw_major, fw_minor;
    uint8_t kind; /* ps_link_hello_kind */
} ps_msg_hello;

#define PS_LINK_RESEND_LEDS 0x01u
#define PS_LINK_RESEND_SCREEN 0x02u
#define PS_LINK_RESEND_PAD_SETTINGS 0x04u
#define PS_LINK_RESEND_CONTROLS 0x08u
#define PS_LINK_RESEND_ALL 0x0Fu

typedef struct {
    uint8_t what; /* PS_LINK_RESEND_* bits, at least one */
} ps_msg_resend;

typedef struct {
    uint8_t pad;      /* 0-16 */
    uint8_t velocity; /* 1-127 */
    uint8_t hit;      /* rolls over, counted per pad */
} ps_msg_pad_hit;

typedef struct {
    uint8_t pad;
    uint8_t pressure; /* 0-127 */
} ps_msg_pad_pressure;

typedef struct {
    uint8_t pad;
    uint8_t hit; /* the hit being released */
} ps_msg_pad_release;

typedef struct {
    uint8_t button; /* 0-31 */
    bool down;
} ps_msg_button;

typedef struct {
    uint8_t knob;  /* 0-3, 3 is volume */
    uint8_t value; /* 0-127 */
} ps_msg_knob;

typedef struct {
    uint16_t position; /* detents turned, rolls over */
    bool pushed;
} ps_msg_encoder;

typedef enum {
    PS_LINK_POWER_DEFAULT,
    PS_LINK_POWER_1A5,
    PS_LINK_POWER_3A
} ps_link_power_level;

typedef struct {
    uint8_t level; /* ps_link_power_level */
} ps_msg_power;

typedef enum {
    PS_LINK_LED_STEADY,
    PS_LINK_LED_BLINK,
    PS_LINK_LED_PULSE,
    PS_LINK_LED_FLASH_ON_HIT
} ps_link_led_effect;

typedef struct {
    uint16_t colour; /* RGB565 */
    uint8_t effect;  /* ps_link_led_effect */
} ps_link_led;

typedef struct {
    uint8_t first; /* 0-48 */
    uint8_t count; /* 1-16, first + count at most 49 */
    ps_link_led led[PS_LINK_LEDS_PER_MSG];
} ps_msg_leds;

typedef enum {
    PS_LINK_PAGE_PLAY,
    PS_LINK_PAGE_SAMPLE_EDIT,
    PS_LINK_PAGE_EFFECT,
    PS_LINK_PAGE_PATTERN,
    PS_LINK_PAGE_STEP,
    PS_LINK_PAGE_MIXER,
    PS_LINK_PAGE_DJ,
    PS_LINK_PAGE_FILES,
    PS_LINK_PAGE_SETTINGS,
    PS_LINK_PAGE_MESSAGE,
    PS_LINK_PAGE_SAMPLE,
    PS_LINK_PAGE_LOOPER,
    PS_LINK_PAGE_COUNT
} ps_link_page;

typedef struct {
    uint8_t page; /* ps_link_page */
} ps_msg_page;

/* Values that some screen slots carry; messages.md, "Screen slots". */
#define PS_LINK_PLAYING 1 /* transport flags */
#define PS_LINK_RECORDING 2

typedef enum {
    PS_LINK_CARD_NONE,
    PS_LINK_CARD_READY,
    PS_LINK_CARD_BUSY,
    PS_LINK_CARD_ERROR
} ps_link_card;

typedef enum {
    PS_LINK_FX_BUS1,
    PS_LINK_FX_BUS2,
    PS_LINK_FX_MASTER1,
    PS_LINK_FX_MASTER2,
    PS_LINK_FX_INPUT
} ps_link_fx_slot;

typedef enum {
    PS_LINK_MESSAGE_INFO,
    PS_LINK_MESSAGE_WARNING,
    PS_LINK_MESSAGE_ERROR
} ps_link_message_kind;

typedef enum {
    PS_LINK_SOURCE_LINE,
    PS_LINK_SOURCE_MIC,
    PS_LINK_SOURCE_USB,
    PS_LINK_SOURCE_RESAMPLE,
    PS_LINK_SOURCE_SKIP_BACK
} ps_link_source;

typedef enum {
    PS_LINK_SAMPLING_READY,
    PS_LINK_SAMPLING_WAITING, /* for the input to pass the threshold */
    PS_LINK_SAMPLING_RECORDING,
    PS_LINK_SAMPLING_DONE
} ps_link_sampling;

typedef enum {
    PS_LINK_LOOPER_EMPTY,
    PS_LINK_LOOPER_RECORDING,
    PS_LINK_LOOPER_PLAYING,
    PS_LINK_LOOPER_OVERDUBBING,
    PS_LINK_LOOPER_STOPPED
} ps_link_looper;

typedef enum {
    PS_LINK_UNDO_NONE,
    PS_LINK_UNDO_UNDO, /* a layer can be taken back */
    PS_LINK_UNDO_REDO  /* or put back */
} ps_link_undo;

typedef struct {
    uint8_t slot; /* 0-31, meaning set by the page */
    int16_t value;
} ps_msg_param;

typedef struct {
    uint8_t slot; /* 0-15, meaning set by the page */
    uint8_t len;  /* 0-24 */
    char text[PS_LINK_TEXT_MAX + 1]; /* printable ASCII; unpack adds NUL */
} ps_msg_text;

typedef struct {
    uint8_t first; /* 0-127 */
    uint8_t count; /* 1-31, first + count at most 128 */
    int8_t min[PS_LINK_WAVE_PER_MSG];
    int8_t max[PS_LINK_WAVE_PER_MSG]; /* never below min */
} ps_msg_wave;

/* Chop marks: where the slices begin, as far as they are in view. */
typedef struct {
    uint8_t total; /* 0-64 marks in all; 0 removes them */
    uint8_t first; /* index of at[0], first + count at most total */
    uint8_t count; /* 0-31 */
    uint16_t at[PS_LINK_MARKS_PER_MSG]; /* 0-1000 of the view */
} ps_msg_marks;

typedef enum {
    PS_LINK_CURVE_LINEAR,
    PS_LINK_CURVE_SOFT,
    PS_LINK_CURVE_HARD
} ps_link_curve;

typedef struct {
    uint8_t pad;
    uint8_t sensitivity;    /* 0-127 */
    uint8_t curve;          /* ps_link_curve */
    uint8_t fixed_velocity; /* 0 = velocity sensitive, else 1-127 */
    bool pressure;          /* send pressure messages */
} ps_msg_pad_settings;

typedef enum {
    PS_LINK_CALIBRATE_START,
    PS_LINK_CALIBRATE_RESET /* back to the default calibration */
} ps_link_calibrate_action;

typedef struct {
    uint8_t pad;    /* 0-16, or PS_LINK_PAD_ALL */
    uint8_t action; /* ps_link_calibrate_action */
} ps_msg_calibrate;

typedef enum {
    PS_LINK_CALIBRATE_RUNNING,
    PS_LINK_CALIBRATE_DONE,
    PS_LINK_CALIBRATE_FAILED,
    PS_LINK_CALIBRATE_WEAK, /* done, but pressed far weaker than the others */
    PS_LINK_CALIBRATE_NOT_STORED /* in use, but writing it to flash failed */
} ps_link_calibrate_state;

typedef struct {
    uint8_t pad;   /* 0-16 */
    uint8_t state; /* ps_link_calibrate_state */
} ps_msg_calibrate_status;

typedef struct {
    uint32_t size; /* 1 to PS_LINK_IMAGE_MAX */
    uint32_t crc32;
    uint16_t board_id;
} ps_msg_update_begin;

typedef struct {
    uint32_t offset;
    uint8_t len; /* 1-60, offset + len at most PS_LINK_IMAGE_MAX */
    uint8_t data[PS_LINK_BLOCK_MAX];
} ps_msg_update_block;

typedef enum {
    PS_LINK_UPDATE_OK,
    PS_LINK_UPDATE_BAD_BOARD,
    PS_LINK_UPDATE_BAD_SIZE,
    PS_LINK_UPDATE_BAD_OFFSET,
    PS_LINK_UPDATE_BAD_CRC,
    PS_LINK_UPDATE_FLASH_ERROR,
    PS_LINK_UPDATE_NOT_STARTED
} ps_link_update_code;

typedef struct {
    uint8_t request; /* type answered: UPDATE_BEGIN, _BLOCK or _END */
    uint8_t code;    /* ps_link_update_code */
    uint32_t offset; /* next image byte expected */
} ps_msg_update_status;

/* Pack: writes the payload into p, which must hold PS_LINK_PAYLOAD_MAX bytes,
 * and returns its length. Returns 0 and writes nothing if a field is out of
 * range. The caller passes the length and type to ps_link_encode.
 *
 * Unpack: checks type, length and every range. *out is written only on
 * PS_LINK_OK (and, for hello, on PS_LINK_VERSION_MISMATCH). */
#define PS_LINK_DECLARE(name)                                                 \
    size_t ps_link_pack_##name(uint8_t *p, const ps_msg_##name *m);           \
    ps_link_status ps_link_unpack_##name(const ps_link_msg *msg,              \
                                         ps_msg_##name *out)

PS_LINK_DECLARE(hello);
PS_LINK_DECLARE(resend);
PS_LINK_DECLARE(pad_hit);
PS_LINK_DECLARE(pad_pressure);
PS_LINK_DECLARE(pad_release);
PS_LINK_DECLARE(button);
PS_LINK_DECLARE(knob);
PS_LINK_DECLARE(encoder);
PS_LINK_DECLARE(power);
PS_LINK_DECLARE(leds);
PS_LINK_DECLARE(page);
PS_LINK_DECLARE(param);
PS_LINK_DECLARE(text);
PS_LINK_DECLARE(wave);
PS_LINK_DECLARE(marks);
PS_LINK_DECLARE(pad_settings);
PS_LINK_DECLARE(update_begin);
PS_LINK_DECLARE(update_block);
PS_LINK_DECLARE(update_status);
PS_LINK_DECLARE(calibrate);
PS_LINK_DECLARE(calibrate_status);

/* Enter-bootloader and update-end have no fields. Enter-bootloader carries a
 * fixed magic word so that damage cannot easily restart the panel. */
size_t ps_link_pack_enter_bootloader(uint8_t *p);
ps_link_status ps_link_unpack_enter_bootloader(const ps_link_msg *msg);
size_t ps_link_pack_update_end(uint8_t *p); /* always 0: empty payload */
ps_link_status ps_link_unpack_update_end(const ps_link_msg *msg);

/* Validates any received message: PS_LINK_OK means the matching unpack
 * function will succeed. */
ps_link_status ps_link_check(const ps_link_msg *msg);

/* ---- receiver helpers ------------------------------------------------- */

/* Remembers the last hit number of each pad. All zero is a valid start. */
typedef struct {
    uint8_t hit[PS_LINK_PADS];
    bool seen[PS_LINK_PADS];
} ps_link_hits;

/* Forget everything: call when the panel says it has just started. */
void ps_link_hits_init(ps_link_hits *h);

/* False if this hit was already taken, or the pad is out of range. */
bool ps_link_hit_is_new(ps_link_hits *h, const ps_msg_pad_hit *m);

/* Whether a release should let the pad go. True unless it is for an older hit
 * than the last one taken, "older" meaning 1 to 127 behind it, counting
 * modulo 256. False if the pad is out of range. */
bool ps_link_release_applies(const ps_link_hits *h,
                             const ps_msg_pad_release *m);

/* The start-up exchange of one end. All zero is a valid start: asking. */
typedef struct {
    bool asked;    /* this run has sent its question */
    bool answered; /* and the peer has answered it */
} ps_link_greet;

/* What to send when a HELLO arrives. Both ANSWER values also mean that the
 * peer has just started: forget what is remembered about it. */
typedef enum {
    PS_LINK_GREET_NOTHING,
    PS_LINK_GREET_ANSWER,         /* a HELLO of kind ANSWER */
    PS_LINK_GREET_ANSWER_THEN_ASK /* and then the next HELLO, without waiting
                                   * for its 200 ms tick */
} ps_link_greet_reply;

void ps_link_greet_init(ps_link_greet *g);

/* The kind for the next HELLO: ASK until answered, then HEARTBEAT. Call it
 * only when sending that HELLO: answers count from the first ASK on. Send a
 * single 0x00 before each ASK. */
ps_link_hello_kind ps_link_greet_next(ps_link_greet *g);

/* False until the peer has answered: send no pad messages before that. */
bool ps_link_greet_ready(const ps_link_greet *g);

/* Takes a received HELLO and says what to send back, at once. */
ps_link_greet_reply ps_link_greet_receive(ps_link_greet *g,
                                          const ps_msg_hello *m);

/* Keeps the top 5, 6 and 5 bits. */
uint16_t ps_link_rgb565(uint8_t r, uint8_t g, uint8_t b);
/* Expands to 8 bits per channel, so full scale stays full scale. */
void ps_link_rgb888(uint16_t colour, uint8_t *r, uint8_t *g, uint8_t *b);

#endif
