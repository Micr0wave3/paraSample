#include "ps_link.h"

#include <string.h>

/* ---- CRC -------------------------------------------------------------- */

static uint16_t crc16_byte(uint16_t crc, uint8_t byte)
{
    crc ^= (uint16_t)(byte << 8);
    for (int bit = 0; bit < 8; bit++) {
        unsigned poly = (crc & 0x8000u) ? 0x1021u : 0u;
        crc = (uint16_t)(((unsigned)crc << 1) ^ poly);
    }
    return crc;
}

uint16_t ps_link_crc16(const void *data, size_t n)
{
    const uint8_t *p = data;
    uint16_t crc = 0xFFFFu;
    for (size_t i = 0; i < n; i++) {
        crc = crc16_byte(crc, p[i]);
    }
    return crc;
}

uint32_t ps_link_crc32(uint32_t crc, const void *data, size_t n)
{
    const uint8_t *p = data;
    crc = ~crc;
    for (size_t i = 0; i < n; i++) {
        crc ^= p[i];
        for (int bit = 0; bit < 8; bit++) {
            crc = (crc >> 1) ^ (0xEDB88320u & (0u - (crc & 1u)));
        }
    }
    return ~crc;
}

/* ---- framing ---------------------------------------------------------- */

size_t ps_link_encode(uint8_t *out, size_t cap, uint8_t type, uint8_t seq,
                      const void *payload, size_t n)
{
    if (n > PS_LINK_PAYLOAD_MAX || cap < n + 6 || (n > 0 && !payload)) {
        return 0;
    }

    uint8_t body[PS_LINK_PAYLOAD_MAX + 4];
    body[0] = type;
    body[1] = seq;
    if (n > 0) {
        memcpy(body + 2, payload, n);
    }
    uint16_t crc = ps_link_crc16(body, n + 2);
    body[n + 2] = (uint8_t)crc;
    body[n + 3] = (uint8_t)(crc >> 8);

    /* COBS: each code byte counts the distance to the next zero. The body is
     * far shorter than 254 bytes, so there is never more than one group per
     * zero. */
    size_t code_at = 0;
    size_t w = 1;
    for (size_t i = 0; i < n + 4; i++) {
        if (body[i] == 0) {
            out[code_at] = (uint8_t)(w - code_at);
            code_at = w++;
        } else {
            out[w++] = body[i];
        }
    }
    out[code_at] = (uint8_t)(w - code_at);
    out[w++] = 0;
    return w;
}

void ps_link_rx_init(ps_link_rx *rx)
{
    memset(rx, 0, sizeof *rx);
}

/* Undoes COBS in place (buf holds no zeros). Returns the decoded length, or 0
 * if a code byte points past the end. */
static size_t cobs_decode(uint8_t *buf, size_t len)
{
    size_t r = 0;
    size_t w = 0;
    while (r < len) {
        size_t code = buf[r++];
        if (code - 1 > len - r) {
            return 0;
        }
        for (size_t i = 1; i < code; i++) {
            buf[w++] = buf[r++];
        }
        if (code < 0xFF && r < len) {
            buf[w++] = 0;
        }
    }
    return w;
}

static bool decode_frame(ps_link_rx *rx, size_t len, ps_link_msg *out)
{
    size_t n = cobs_decode(rx->buf, len);
    if (n < 4) {
        return false;
    }
    uint16_t crc = (uint16_t)(rx->buf[n - 2] | (rx->buf[n - 1] << 8));
    if (crc != ps_link_crc16(rx->buf, n - 2)) {
        return false;
    }
    /* The buffer size limits n - 4 to PS_LINK_PAYLOAD_MAX. */
    out->type = rx->buf[0];
    out->seq = rx->buf[1];
    out->len = (uint8_t)(n - 4);
    memcpy(out->payload, rx->buf + 2, n - 4);
    return true;
}

bool ps_link_feed(ps_link_rx *rx, uint8_t byte, ps_link_msg *out)
{
    if (byte != 0) {
        if (rx->len < sizeof rx->buf) {
            rx->buf[rx->len++] = byte;
        } else {
            rx->overflow = true;
        }
        return false;
    }

    size_t len = rx->len;
    bool overflow = rx->overflow;
    rx->len = 0;
    rx->overflow = false;
    if (len == 0) {
        return false; /* idle line */
    }
    if (overflow || !decode_frame(rx, len, out)) {
        rx->errors++;
        return false;
    }

    if (rx->have_seq) {
        uint8_t gap = (uint8_t)(out->seq - rx->last_seq - 1u);
        if (gap != 0xFF) { /* 0xFF: the same frame again, nothing lost */
            rx->missing += gap;
        }
    }
    rx->have_seq = true;
    rx->last_seq = out->seq;
    return true;
}

/* ---- field helpers ---------------------------------------------------- */

static void put16(uint8_t *p, uint16_t v)
{
    p[0] = (uint8_t)v;
    p[1] = (uint8_t)(v >> 8);
}

static void put32(uint8_t *p, uint32_t v)
{
    put16(p, (uint16_t)v);
    put16(p + 2, (uint16_t)(v >> 16));
}

static uint16_t get16(const uint8_t *p)
{
    return (uint16_t)(p[0] | (p[1] << 8));
}

static uint32_t get32(const uint8_t *p)
{
    return get16(p) | ((uint32_t)get16(p + 2) << 16);
}

/* Two's complement from the wire, without implementation-defined casts. */
static int8_t get_i8(uint8_t v)
{
    return (int8_t)(v < 0x80 ? (int)v : (int)v - 0x100);
}

static int16_t get_i16(const uint8_t *p)
{
    int32_t v = get16(p);
    return (int16_t)(v < 0x8000 ? v : v - 0x10000);
}

static ps_link_status expect(const ps_link_msg *msg, ps_link_type type,
                             size_t len)
{
    if (msg->type != type) {
        return PS_LINK_WRONG_TYPE;
    }
    return msg->len == len ? PS_LINK_OK : PS_LINK_BAD_LENGTH;
}

#define EXPECT(msg, type, len)                                               \
    do {                                                                     \
        ps_link_status st_ = expect((msg), (type), (len));                   \
        if (st_ != PS_LINK_OK) {                                             \
            return st_;                                                      \
        }                                                                    \
    } while (0)

/* ---- both directions -------------------------------------------------- */

#define HELLO_LEN 5

static bool hello_valid(const ps_msg_hello *m)
{
    return m->protocol != 0 && m->role <= PS_LINK_PANEL_BOOT &&
           m->kind <= PS_LINK_HELLO_ANSWER;
}

size_t ps_link_pack_hello(uint8_t *p, const ps_msg_hello *m)
{
    if (!hello_valid(m)) {
        return 0;
    }
    p[0] = m->protocol;
    p[1] = m->role;
    p[2] = m->fw_major;
    p[3] = m->fw_minor;
    p[4] = m->kind;
    return HELLO_LEN;
}

ps_link_status ps_link_unpack_hello(const ps_link_msg *msg, ps_msg_hello *out)
{
    if (msg->type != PS_LINK_HELLO) {
        return PS_LINK_WRONG_TYPE;
    }
    if (msg->len < 1) {
        return PS_LINK_BAD_LENGTH;
    }
    const uint8_t *p = msg->payload;
    bool other = p[0] != PS_LINK_VERSION && p[0] != 0;
    if (other) {
        /* Another version may be longer. The first five bytes never change
         * meaning; report whatever of them arrived. */
        ps_msg_hello m = {p[0], 0, 0, 0, 0};
        if (msg->len >= HELLO_LEN) {
            m.role = p[1];
            m.fw_major = p[2];
            m.fw_minor = p[3];
            m.kind = p[4];
        }
        *out = m;
        return PS_LINK_VERSION_MISMATCH;
    }
    if (msg->len != HELLO_LEN) {
        return PS_LINK_BAD_LENGTH;
    }
    ps_msg_hello m = {p[0], p[1], p[2], p[3], p[4]};
    if (!hello_valid(&m)) {
        return PS_LINK_BAD_VALUE;
    }
    *out = m;
    return PS_LINK_OK;
}

static bool resend_valid(const ps_msg_resend *m)
{
    return m->what != 0 && (m->what & ~PS_LINK_RESEND_ALL) == 0;
}

size_t ps_link_pack_resend(uint8_t *p, const ps_msg_resend *m)
{
    if (!resend_valid(m)) {
        return 0;
    }
    p[0] = m->what;
    return 1;
}

ps_link_status ps_link_unpack_resend(const ps_link_msg *msg,
                                     ps_msg_resend *out)
{
    EXPECT(msg, PS_LINK_RESEND, 1);
    ps_msg_resend m = {msg->payload[0]};
    if (!resend_valid(&m)) {
        return PS_LINK_BAD_VALUE;
    }
    *out = m;
    return PS_LINK_OK;
}

/* ---- panel to main ---------------------------------------------------- */

static bool pad_hit_valid(const ps_msg_pad_hit *m)
{
    return m->pad < PS_LINK_PADS && m->velocity >= 1 && m->velocity <= 127;
}

size_t ps_link_pack_pad_hit(uint8_t *p, const ps_msg_pad_hit *m)
{
    if (!pad_hit_valid(m)) {
        return 0;
    }
    p[0] = m->pad;
    p[1] = m->velocity;
    p[2] = m->hit;
    return 3;
}

ps_link_status ps_link_unpack_pad_hit(const ps_link_msg *msg,
                                      ps_msg_pad_hit *out)
{
    EXPECT(msg, PS_LINK_PAD_HIT, 3);
    ps_msg_pad_hit m = {msg->payload[0], msg->payload[1], msg->payload[2]};
    if (!pad_hit_valid(&m)) {
        return PS_LINK_BAD_VALUE;
    }
    *out = m;
    return PS_LINK_OK;
}

static bool pad_pressure_valid(const ps_msg_pad_pressure *m)
{
    return m->pad < PS_LINK_PADS && m->pressure <= 127;
}

size_t ps_link_pack_pad_pressure(uint8_t *p, const ps_msg_pad_pressure *m)
{
    if (!pad_pressure_valid(m)) {
        return 0;
    }
    p[0] = m->pad;
    p[1] = m->pressure;
    return 2;
}

ps_link_status ps_link_unpack_pad_pressure(const ps_link_msg *msg,
                                           ps_msg_pad_pressure *out)
{
    EXPECT(msg, PS_LINK_PAD_PRESSURE, 2);
    ps_msg_pad_pressure m = {msg->payload[0], msg->payload[1]};
    if (!pad_pressure_valid(&m)) {
        return PS_LINK_BAD_VALUE;
    }
    *out = m;
    return PS_LINK_OK;
}

size_t ps_link_pack_pad_release(uint8_t *p, const ps_msg_pad_release *m)
{
    if (m->pad >= PS_LINK_PADS) {
        return 0;
    }
    p[0] = m->pad;
    p[1] = m->hit;
    return 2;
}

ps_link_status ps_link_unpack_pad_release(const ps_link_msg *msg,
                                          ps_msg_pad_release *out)
{
    EXPECT(msg, PS_LINK_PAD_RELEASE, 2);
    ps_msg_pad_release m = {msg->payload[0], msg->payload[1]};
    if (m.pad >= PS_LINK_PADS) {
        return PS_LINK_BAD_VALUE;
    }
    *out = m;
    return PS_LINK_OK;
}

size_t ps_link_pack_button(uint8_t *p, const ps_msg_button *m)
{
    if (m->button >= PS_LINK_BUTTONS) {
        return 0;
    }
    p[0] = m->button;
    p[1] = m->down;
    return 2;
}

ps_link_status ps_link_unpack_button(const ps_link_msg *msg,
                                     ps_msg_button *out)
{
    EXPECT(msg, PS_LINK_BUTTON, 2);
    const uint8_t *p = msg->payload;
    if (p[0] >= PS_LINK_BUTTONS || p[1] > 1) {
        return PS_LINK_BAD_VALUE;
    }
    out->button = p[0];
    out->down = p[1] != 0;
    return PS_LINK_OK;
}

static bool knob_valid(const ps_msg_knob *m)
{
    return m->knob < PS_LINK_KNOBS && m->value <= 127;
}

size_t ps_link_pack_knob(uint8_t *p, const ps_msg_knob *m)
{
    if (!knob_valid(m)) {
        return 0;
    }
    p[0] = m->knob;
    p[1] = m->value;
    return 2;
}

ps_link_status ps_link_unpack_knob(const ps_link_msg *msg, ps_msg_knob *out)
{
    EXPECT(msg, PS_LINK_KNOB, 2);
    ps_msg_knob m = {msg->payload[0], msg->payload[1]};
    if (!knob_valid(&m)) {
        return PS_LINK_BAD_VALUE;
    }
    *out = m;
    return PS_LINK_OK;
}

size_t ps_link_pack_encoder(uint8_t *p, const ps_msg_encoder *m)
{
    put16(p, m->position);
    p[2] = m->pushed;
    return 3;
}

ps_link_status ps_link_unpack_encoder(const ps_link_msg *msg,
                                      ps_msg_encoder *out)
{
    EXPECT(msg, PS_LINK_ENCODER, 3);
    if (msg->payload[2] > 1) {
        return PS_LINK_BAD_VALUE;
    }
    out->position = get16(msg->payload);
    out->pushed = msg->payload[2] != 0;
    return PS_LINK_OK;
}

size_t ps_link_pack_power(uint8_t *p, const ps_msg_power *m)
{
    if (m->level > PS_LINK_POWER_3A) {
        return 0;
    }
    p[0] = m->level;
    return 1;
}

ps_link_status ps_link_unpack_power(const ps_link_msg *msg, ps_msg_power *out)
{
    EXPECT(msg, PS_LINK_POWER, 1);
    if (msg->payload[0] > PS_LINK_POWER_3A) {
        return PS_LINK_BAD_VALUE;
    }
    out->level = msg->payload[0];
    return PS_LINK_OK;
}

/* ---- main to panel ---------------------------------------------------- */

static bool led_range_valid(unsigned first, unsigned count)
{
    return count >= 1 && count <= PS_LINK_LEDS_PER_MSG &&
           first + count <= PS_LINK_LEDS;
}

size_t ps_link_pack_leds(uint8_t *p, const ps_msg_leds *m)
{
    if (!led_range_valid(m->first, m->count)) {
        return 0;
    }
    for (unsigned i = 0; i < m->count; i++) {
        if (m->led[i].effect > PS_LINK_LED_FLASH_ON_HIT) {
            return 0;
        }
    }
    p[0] = m->first;
    p[1] = m->count;
    for (unsigned i = 0; i < m->count; i++) {
        put16(p + 2 + 3 * i, m->led[i].colour);
        p[4 + 3 * i] = m->led[i].effect;
    }
    return 2 + 3u * m->count;
}

ps_link_status ps_link_unpack_leds(const ps_link_msg *msg, ps_msg_leds *out)
{
    if (msg->type != PS_LINK_LEDS_BLOCK) {
        return PS_LINK_WRONG_TYPE;
    }
    if (msg->len < 2) {
        return PS_LINK_BAD_LENGTH;
    }
    const uint8_t *p = msg->payload;
    unsigned first = p[0];
    unsigned count = p[1];
    if (!led_range_valid(first, count)) {
        return PS_LINK_BAD_VALUE;
    }
    if (msg->len != 2 + 3 * count) {
        return PS_LINK_BAD_LENGTH;
    }
    for (unsigned i = 0; i < count; i++) {
        if (p[4 + 3 * i] > PS_LINK_LED_FLASH_ON_HIT) {
            return PS_LINK_BAD_VALUE;
        }
    }
    out->first = p[0];
    out->count = p[1];
    for (unsigned i = 0; i < count; i++) {
        out->led[i].colour = get16(p + 2 + 3 * i);
        out->led[i].effect = p[4 + 3 * i];
    }
    return PS_LINK_OK;
}

size_t ps_link_pack_page(uint8_t *p, const ps_msg_page *m)
{
    if (m->page >= PS_LINK_PAGE_COUNT) {
        return 0;
    }
    p[0] = m->page;
    return 1;
}

ps_link_status ps_link_unpack_page(const ps_link_msg *msg, ps_msg_page *out)
{
    EXPECT(msg, PS_LINK_PAGE, 1);
    if (msg->payload[0] >= PS_LINK_PAGE_COUNT) {
        return PS_LINK_BAD_VALUE;
    }
    out->page = msg->payload[0];
    return PS_LINK_OK;
}

size_t ps_link_pack_param(uint8_t *p, const ps_msg_param *m)
{
    if (m->slot >= PS_LINK_PARAMS) {
        return 0;
    }
    p[0] = m->slot;
    put16(p + 1, (uint16_t)m->value);
    return 3;
}

ps_link_status ps_link_unpack_param(const ps_link_msg *msg, ps_msg_param *out)
{
    EXPECT(msg, PS_LINK_PARAM, 3);
    if (msg->payload[0] >= PS_LINK_PARAMS) {
        return PS_LINK_BAD_VALUE;
    }
    out->slot = msg->payload[0];
    out->value = get_i16(msg->payload + 1);
    return PS_LINK_OK;
}

static bool text_valid(unsigned slot, unsigned len, const uint8_t *chars)
{
    if (slot >= PS_LINK_TEXTS || len > PS_LINK_TEXT_MAX) {
        return false;
    }
    for (unsigned i = 0; i < len; i++) {
        if (chars[i] < 0x20 || chars[i] > 0x7E) {
            return false;
        }
    }
    return true;
}

size_t ps_link_pack_text(uint8_t *p, const ps_msg_text *m)
{
    if (!text_valid(m->slot, m->len, (const uint8_t *)m->text)) {
        return 0;
    }
    p[0] = m->slot;
    p[1] = m->len;
    memcpy(p + 2, m->text, m->len);
    return 2u + m->len;
}

ps_link_status ps_link_unpack_text(const ps_link_msg *msg, ps_msg_text *out)
{
    if (msg->type != PS_LINK_TEXT) {
        return PS_LINK_WRONG_TYPE;
    }
    if (msg->len < 2) {
        return PS_LINK_BAD_LENGTH;
    }
    const uint8_t *p = msg->payload;
    if (p[1] > PS_LINK_TEXT_MAX) {
        return PS_LINK_BAD_VALUE;
    }
    if (msg->len != 2 + p[1]) {
        return PS_LINK_BAD_LENGTH;
    }
    if (!text_valid(p[0], p[1], p + 2)) {
        return PS_LINK_BAD_VALUE;
    }
    out->slot = p[0];
    out->len = p[1];
    memcpy(out->text, p + 2, p[1]);
    out->text[p[1]] = '\0';
    return PS_LINK_OK;
}

static bool wave_range_valid(unsigned first, unsigned count)
{
    return count >= 1 && count <= PS_LINK_WAVE_PER_MSG &&
           first + count <= PS_LINK_WAVE_COLUMNS;
}

size_t ps_link_pack_wave(uint8_t *p, const ps_msg_wave *m)
{
    if (!wave_range_valid(m->first, m->count)) {
        return 0;
    }
    for (unsigned i = 0; i < m->count; i++) {
        if (m->min[i] > m->max[i]) {
            return 0;
        }
    }
    p[0] = m->first;
    p[1] = m->count;
    for (unsigned i = 0; i < m->count; i++) {
        p[2 + 2 * i] = (uint8_t)m->min[i];
        p[3 + 2 * i] = (uint8_t)m->max[i];
    }
    return 2 + 2u * m->count;
}

ps_link_status ps_link_unpack_wave(const ps_link_msg *msg, ps_msg_wave *out)
{
    if (msg->type != PS_LINK_WAVE) {
        return PS_LINK_WRONG_TYPE;
    }
    if (msg->len < 2) {
        return PS_LINK_BAD_LENGTH;
    }
    const uint8_t *p = msg->payload;
    unsigned count = p[1];
    if (!wave_range_valid(p[0], count)) {
        return PS_LINK_BAD_VALUE;
    }
    if (msg->len != 2 + 2 * count) {
        return PS_LINK_BAD_LENGTH;
    }
    for (unsigned i = 0; i < count; i++) {
        if (get_i8(p[2 + 2 * i]) > get_i8(p[3 + 2 * i])) {
            return PS_LINK_BAD_VALUE;
        }
    }
    out->first = p[0];
    out->count = p[1];
    for (unsigned i = 0; i < count; i++) {
        out->min[i] = get_i8(p[2 + 2 * i]);
        out->max[i] = get_i8(p[3 + 2 * i]);
    }
    return PS_LINK_OK;
}

static bool marks_range_valid(unsigned total, unsigned first, unsigned count)
{
    return total <= PS_LINK_MARKS_MAX && count <= PS_LINK_MARKS_PER_MSG &&
           first + count <= total;
}

size_t ps_link_pack_marks(uint8_t *p, const ps_msg_marks *m)
{
    if (!marks_range_valid(m->total, m->first, m->count)) {
        return 0;
    }
    for (unsigned i = 0; i < m->count; i++) {
        if (m->at[i] > 1000) {
            return 0;
        }
    }
    p[0] = m->total;
    p[1] = m->first;
    for (unsigned i = 0; i < m->count; i++) {
        put16(p + 2 + 2 * i, m->at[i]);
    }
    return 2 + 2u * m->count;
}

ps_link_status ps_link_unpack_marks(const ps_link_msg *msg, ps_msg_marks *out)
{
    if (msg->type != PS_LINK_MARKS) {
        return PS_LINK_WRONG_TYPE;
    }
    if (msg->len < 2 || msg->len % 2 != 0 ||
        msg->len > PS_LINK_PAYLOAD_MAX) {
        return PS_LINK_BAD_LENGTH;
    }
    const uint8_t *p = msg->payload;
    unsigned count = (msg->len - 2u) / 2;
    if (!marks_range_valid(p[0], p[1], count)) {
        return PS_LINK_BAD_VALUE;
    }
    for (unsigned i = 0; i < count; i++) {
        if (get16(p + 2 + 2 * i) > 1000) {
            return PS_LINK_BAD_VALUE;
        }
    }
    out->total = p[0];
    out->first = p[1];
    out->count = (uint8_t)count;
    for (unsigned i = 0; i < count; i++) {
        out->at[i] = get16(p + 2 + 2 * i);
    }
    return PS_LINK_OK;
}

static bool pad_settings_valid(const ps_msg_pad_settings *m)
{
    return m->pad < PS_LINK_PADS && m->sensitivity <= 127 &&
           m->curve <= PS_LINK_CURVE_HARD && m->fixed_velocity <= 127;
}

size_t ps_link_pack_pad_settings(uint8_t *p, const ps_msg_pad_settings *m)
{
    if (!pad_settings_valid(m)) {
        return 0;
    }
    p[0] = m->pad;
    p[1] = m->sensitivity;
    p[2] = m->curve;
    p[3] = m->fixed_velocity;
    p[4] = m->pressure;
    return 5;
}

ps_link_status ps_link_unpack_pad_settings(const ps_link_msg *msg,
                                           ps_msg_pad_settings *out)
{
    EXPECT(msg, PS_LINK_PAD_SETTINGS, 5);
    const uint8_t *p = msg->payload;
    ps_msg_pad_settings m = {p[0], p[1], p[2], p[3], p[4] != 0};
    if (!pad_settings_valid(&m) || p[4] > 1) {
        return PS_LINK_BAD_VALUE;
    }
    *out = m;
    return PS_LINK_OK;
}

/* ---- firmware update -------------------------------------------------- */

size_t ps_link_pack_enter_bootloader(uint8_t *p)
{
    put32(p, PS_LINK_BOOT_MAGIC);
    return 4;
}

ps_link_status ps_link_unpack_enter_bootloader(const ps_link_msg *msg)
{
    EXPECT(msg, PS_LINK_ENTER_BOOTLOADER, 4);
    return get32(msg->payload) == PS_LINK_BOOT_MAGIC ? PS_LINK_OK
                                                     : PS_LINK_BAD_VALUE;
}

static bool image_size_valid(uint32_t size)
{
    return size >= 1 && size <= PS_LINK_IMAGE_MAX;
}

size_t ps_link_pack_update_begin(uint8_t *p, const ps_msg_update_begin *m)
{
    if (!image_size_valid(m->size)) {
        return 0;
    }
    put32(p, m->size);
    put32(p + 4, m->crc32);
    put16(p + 8, m->board_id);
    return 10;
}

ps_link_status ps_link_unpack_update_begin(const ps_link_msg *msg,
                                           ps_msg_update_begin *out)
{
    EXPECT(msg, PS_LINK_UPDATE_BEGIN, 10);
    const uint8_t *p = msg->payload;
    if (!image_size_valid(get32(p))) {
        return PS_LINK_BAD_VALUE;
    }
    out->size = get32(p);
    out->crc32 = get32(p + 4);
    out->board_id = get16(p + 8);
    return PS_LINK_OK;
}

/* Written so that a huge offset cannot wrap round. */
static bool block_range_valid(uint32_t offset, size_t len)
{
    return len >= 1 && len <= PS_LINK_BLOCK_MAX &&
           offset <= PS_LINK_IMAGE_MAX - len;
}

size_t ps_link_pack_update_block(uint8_t *p, const ps_msg_update_block *m)
{
    if (!block_range_valid(m->offset, m->len)) {
        return 0;
    }
    put32(p, m->offset);
    memcpy(p + 4, m->data, m->len);
    return 4u + m->len;
}

ps_link_status ps_link_unpack_update_block(const ps_link_msg *msg,
                                           ps_msg_update_block *out)
{
    if (msg->type != PS_LINK_UPDATE_BLOCK) {
        return PS_LINK_WRONG_TYPE;
    }
    if (msg->len < 5 || msg->len > 4 + PS_LINK_BLOCK_MAX) {
        return PS_LINK_BAD_LENGTH;
    }
    size_t len = msg->len - 4u;
    uint32_t offset = get32(msg->payload);
    if (!block_range_valid(offset, len)) {
        return PS_LINK_BAD_VALUE;
    }
    out->offset = offset;
    out->len = (uint8_t)len;
    memcpy(out->data, msg->payload + 4, len);
    return PS_LINK_OK;
}

size_t ps_link_pack_update_end(uint8_t *p)
{
    (void)p;
    return 0;
}

ps_link_status ps_link_unpack_update_end(const ps_link_msg *msg)
{
    EXPECT(msg, PS_LINK_UPDATE_END, 0);
    return PS_LINK_OK;
}

static bool status_valid(const ps_msg_update_status *m)
{
    return m->request >= PS_LINK_UPDATE_BEGIN &&
           m->request <= PS_LINK_UPDATE_END &&
           m->code <= PS_LINK_UPDATE_NOT_STARTED &&
           m->offset <= PS_LINK_IMAGE_MAX;
}

size_t ps_link_pack_update_status(uint8_t *p, const ps_msg_update_status *m)
{
    if (!status_valid(m)) {
        return 0;
    }
    p[0] = m->request;
    p[1] = m->code;
    put32(p + 2, m->offset);
    return 6;
}

ps_link_status ps_link_unpack_update_status(const ps_link_msg *msg,
                                            ps_msg_update_status *out)
{
    EXPECT(msg, PS_LINK_UPDATE_STATUS, 6);
    ps_msg_update_status m = {msg->payload[0], msg->payload[1],
                              get32(msg->payload + 2)};
    if (!status_valid(&m)) {
        return PS_LINK_BAD_VALUE;
    }
    *out = m;
    return PS_LINK_OK;
}

/* ---- calibration ------------------------------------------------------ */

static bool calibrate_valid(const ps_msg_calibrate *m)
{
    return (m->pad < PS_LINK_PADS || m->pad == PS_LINK_PAD_ALL) &&
           m->action <= PS_LINK_CALIBRATE_RESET;
}

size_t ps_link_pack_calibrate(uint8_t *p, const ps_msg_calibrate *m)
{
    if (!calibrate_valid(m)) {
        return 0;
    }
    p[0] = m->pad;
    p[1] = m->action;
    return 2;
}

ps_link_status ps_link_unpack_calibrate(const ps_link_msg *msg,
                                        ps_msg_calibrate *out)
{
    EXPECT(msg, PS_LINK_CALIBRATE, 2);
    ps_msg_calibrate m = {msg->payload[0], msg->payload[1]};
    if (!calibrate_valid(&m)) {
        return PS_LINK_BAD_VALUE;
    }
    *out = m;
    return PS_LINK_OK;
}

static bool calibrate_status_valid(const ps_msg_calibrate_status *m)
{
    return m->pad < PS_LINK_PADS && m->state <= PS_LINK_CALIBRATE_NOT_STORED;
}

size_t ps_link_pack_calibrate_status(uint8_t *p,
                                     const ps_msg_calibrate_status *m)
{
    if (!calibrate_status_valid(m)) {
        return 0;
    }
    p[0] = m->pad;
    p[1] = m->state;
    return 2;
}

ps_link_status ps_link_unpack_calibrate_status(const ps_link_msg *msg,
                                               ps_msg_calibrate_status *out)
{
    EXPECT(msg, PS_LINK_CALIBRATE_STATUS, 2);
    ps_msg_calibrate_status m = {msg->payload[0], msg->payload[1]};
    if (!calibrate_status_valid(&m)) {
        return PS_LINK_BAD_VALUE;
    }
    *out = m;
    return PS_LINK_OK;
}

/* ---- any message ------------------------------------------------------ */

#define CHECK_WITH(code, name)                                               \
    case code: {                                                             \
        ps_msg_##name m;                                                     \
        return ps_link_unpack_##name(msg, &m);                               \
    }

ps_link_status ps_link_check(const ps_link_msg *msg)
{
    if (msg->len > PS_LINK_PAYLOAD_MAX) {
        return PS_LINK_BAD_LENGTH;
    }
    switch (msg->type) {
        CHECK_WITH(PS_LINK_HELLO, hello)
        CHECK_WITH(PS_LINK_RESEND, resend)
        CHECK_WITH(PS_LINK_PAD_HIT, pad_hit)
        CHECK_WITH(PS_LINK_PAD_PRESSURE, pad_pressure)
        CHECK_WITH(PS_LINK_PAD_RELEASE, pad_release)
        CHECK_WITH(PS_LINK_BUTTON, button)
        CHECK_WITH(PS_LINK_KNOB, knob)
        CHECK_WITH(PS_LINK_ENCODER, encoder)
        CHECK_WITH(PS_LINK_POWER, power)
        CHECK_WITH(PS_LINK_LEDS_BLOCK, leds)
        CHECK_WITH(PS_LINK_PAGE, page)
        CHECK_WITH(PS_LINK_PARAM, param)
        CHECK_WITH(PS_LINK_TEXT, text)
        CHECK_WITH(PS_LINK_WAVE, wave)
        CHECK_WITH(PS_LINK_MARKS, marks)
        CHECK_WITH(PS_LINK_PAD_SETTINGS, pad_settings)
        CHECK_WITH(PS_LINK_UPDATE_BEGIN, update_begin)
        CHECK_WITH(PS_LINK_UPDATE_BLOCK, update_block)
        CHECK_WITH(PS_LINK_UPDATE_STATUS, update_status)
        CHECK_WITH(PS_LINK_CALIBRATE, calibrate)
        CHECK_WITH(PS_LINK_CALIBRATE_STATUS, calibrate_status)
    case PS_LINK_ENTER_BOOTLOADER:
        return ps_link_unpack_enter_bootloader(msg);
    case PS_LINK_UPDATE_END:
        return ps_link_unpack_update_end(msg);
    default:
        return PS_LINK_UNKNOWN_TYPE;
    }
}

/* ---- receiver helpers ------------------------------------------------- */

void ps_link_hits_init(ps_link_hits *h)
{
    memset(h, 0, sizeof *h);
}

bool ps_link_hit_is_new(ps_link_hits *h, const ps_msg_pad_hit *m)
{
    if (m->pad >= PS_LINK_PADS ||
        (h->seen[m->pad] && h->hit[m->pad] == m->hit)) {
        return false;
    }
    h->seen[m->pad] = true;
    h->hit[m->pad] = m->hit;
    return true;
}

bool ps_link_release_applies(const ps_link_hits *h,
                             const ps_msg_pad_release *m)
{
    if (m->pad >= PS_LINK_PADS) {
        return false;
    }
    if (!h->seen[m->pad]) {
        return true;
    }
    uint8_t behind = (uint8_t)(h->hit[m->pad] - m->hit);
    return behind == 0 || behind >= 128;
}

void ps_link_greet_init(ps_link_greet *g)
{
    g->asked = false;
    g->answered = false;
}

ps_link_hello_kind ps_link_greet_next(ps_link_greet *g)
{
    if (g->answered) {
        return PS_LINK_HELLO_HEARTBEAT;
    }
    g->asked = true;
    return PS_LINK_HELLO_ASK;
}

bool ps_link_greet_ready(const ps_link_greet *g)
{
    return g->answered;
}

ps_link_greet_reply ps_link_greet_receive(ps_link_greet *g,
                                          const ps_msg_hello *m)
{
    if (m->kind == PS_LINK_HELLO_ANSWER && g->asked) {
        g->answered = true;
    }
    if (m->kind != PS_LINK_HELLO_ASK) {
        return PS_LINK_GREET_NOTHING;
    }
    return g->answered ? PS_LINK_GREET_ANSWER : PS_LINK_GREET_ANSWER_THEN_ASK;
}

uint16_t ps_link_rgb565(uint8_t r, uint8_t g, uint8_t b)
{
    return (uint16_t)(((r >> 3) << 11) | ((g >> 2) << 5) | (b >> 3));
}

void ps_link_rgb888(uint16_t colour, uint8_t *r, uint8_t *g, uint8_t *b)
{
    unsigned r5 = colour >> 11;
    unsigned g6 = (colour >> 5) & 0x3Fu;
    unsigned b5 = colour & 0x1Fu;
    *r = (uint8_t)((r5 << 3) | (r5 >> 2));
    *g = (uint8_t)((g6 << 2) | (g6 >> 4));
    *b = (uint8_t)((b5 << 3) | (b5 >> 2));
}
