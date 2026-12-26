#include <string.h>

#include "ps_link.h"
#include "test.h"

/* ---- helpers ---------------------------------------------------------- */

static uint32_t rng_state = 0x9E3779B9u;

static uint32_t rng(void)
{
    uint32_t x = rng_state;
    x ^= x << 13;
    x ^= x >> 17;
    x ^= x << 5;
    rng_state = x;
    return x;
}

/* Feeds n bytes; returns the number of messages, keeping the last one. */
static int feed(ps_link_rx *rx, const uint8_t *b, size_t n, ps_link_msg *last)
{
    ps_link_msg m;
    int got = 0;
    for (size_t i = 0; i < n; i++) {
        if (ps_link_feed(rx, b[i], &m)) {
            got++;
            if (last) {
                *last = m;
            }
        }
    }
    return got;
}

static int same_msg(const ps_link_msg *a, const ps_link_msg *b)
{
    return a->type == b->type && a->seq == b->seq && a->len == b->len &&
           memcmp(a->payload, b->payload, a->len) == 0;
}

/* Sends a payload through the wire format and returns what arrives. */
static ps_link_msg deliver(uint8_t type, const uint8_t *p, size_t n)
{
    static uint8_t seq;
    uint8_t wire[PS_LINK_FRAME_MAX];
    ps_link_rx rx;
    ps_link_msg m;
    memset(&m, 0, sizeof m);
    ps_link_rx_init(&rx);
    size_t len = ps_link_encode(wire, sizeof wire, type, ++seq, p, n);
    CHECK(len > 0);
    CHECK_EQ_I64(feed(&rx, wire, len, &m), 1);
    CHECK_EQ_I64(m.type, type);
    CHECK_EQ_I64(m.seq, seq);
    CHECK_EQ_I64(m.len, n);
    CHECK(ps_link_check(&m) == PS_LINK_OK);
    return m;
}

/* ---- one valid example of every message ------------------------------- */

typedef struct {
    uint8_t type;
    uint8_t len;
    uint8_t p[PS_LINK_PAYLOAD_MAX];
} sample;

#define SAMPLE_COUNT 23

static void make_samples(sample s[SAMPLE_COUNT])
{
    int i = 0;
#define ADD(code, name, ...)                                                 \
    do {                                                                     \
        const ps_msg_##name v = __VA_ARGS__;                                 \
        s[i].type = (code);                                                  \
        s[i].len = (uint8_t)ps_link_pack_##name(s[i].p, &v);                 \
        CHECK(s[i].len > 0);                                                 \
        i++;                                                                 \
    } while (0)
    ADD(PS_LINK_HELLO, hello, {PS_LINK_VERSION, PS_LINK_PANEL, 1, 2, PS_LINK_HELLO_ANSWER});
    ADD(PS_LINK_RESEND, resend, {PS_LINK_RESEND_ALL});
    ADD(PS_LINK_PAD_HIT, pad_hit, {16, 127, 0});
    ADD(PS_LINK_PAD_PRESSURE, pad_pressure, {3, 0});
    ADD(PS_LINK_PAD_RELEASE, pad_release, {0, 255});
    ADD(PS_LINK_BUTTON, button, {31, true});
    ADD(PS_LINK_KNOB, knob, {PS_LINK_KNOB_VOLUME, 127});
    ADD(PS_LINK_ENCODER, encoder, {0xFFFF, true});
    ADD(PS_LINK_POWER, power, {PS_LINK_POWER_3A});
    ADD(PS_LINK_LEDS_BLOCK, leds,
        {33, 16, {{0xFFFF, PS_LINK_LED_FLASH_ON_HIT}, {0, 0}}});
    ADD(PS_LINK_PAGE, page, {PS_LINK_PAGE_LOOPER});
    ADD(PS_LINK_PARAM, param, {31, -32768});
    ADD(PS_LINK_TEXT, text, {15, 24, "abcdefghijklmnopqrstuvw~"});
    ADD(PS_LINK_WAVE, wave, {97, 31, {-128, 0}, {127, 0}});
    ADD(PS_LINK_PAD_SETTINGS, pad_settings,
        {16, 127, PS_LINK_CURVE_HARD, 127, true});
    ADD(PS_LINK_UPDATE_BEGIN, update_begin,
        {PS_LINK_IMAGE_MAX, 0xDEADBEEFu, PS_LINK_BOARD_PANEL});
    ADD(PS_LINK_UPDATE_BLOCK, update_block,
        {PS_LINK_IMAGE_MAX - 60, 60, {0, 1, 2, 0, 255}});
    ADD(PS_LINK_UPDATE_STATUS, update_status,
        {PS_LINK_UPDATE_END, PS_LINK_UPDATE_NOT_STARTED, PS_LINK_IMAGE_MAX});
    ADD(PS_LINK_CALIBRATE, calibrate,
        {PS_LINK_PAD_ALL, PS_LINK_CALIBRATE_RESET});
    ADD(PS_LINK_CALIBRATE_STATUS, calibrate_status,
        {16, PS_LINK_CALIBRATE_NOT_STORED});
    ADD(PS_LINK_MARKS, marks, {64, 62, 2, {0, 1000}});
#undef ADD
    s[i].type = PS_LINK_ENTER_BOOTLOADER;
    s[i].len = (uint8_t)ps_link_pack_enter_bootloader(s[i].p);
    i++;
    s[i].type = PS_LINK_UPDATE_END;
    s[i].len = (uint8_t)ps_link_pack_update_end(s[i].p);
    i++;
    CHECK_EQ_I64(i, SAMPLE_COUNT);
}

/* ---- tests ------------------------------------------------------------ */

static void test_crc(void)
{
    CHECK_EQ_I64(ps_link_crc16("123456789", 9), 0x29B1);
    CHECK_EQ_I64(ps_link_crc32(0, "123456789", 9), 0xCBF43926u);
    CHECK_EQ_I64(ps_link_crc32(ps_link_crc32(0, "1234", 4), "56789", 5),
                 0xCBF43926u);
}

static void test_wire_format(void)
{
    uint8_t wire[PS_LINK_FRAME_MAX];
    const uint8_t p[3] = {5, 0, 7};
    size_t n = ps_link_encode(wire, sizeof wire, PS_LINK_PAD_HIT, 0, p, 3);
    const uint8_t body[5] = {PS_LINK_PAD_HIT, 0, 5, 0, 7};
    uint16_t crc = ps_link_crc16(body, 5);
    const uint8_t expect[9] = {2, PS_LINK_PAD_HIT, 2, 5, 4, 7,
                               (uint8_t)crc, (uint8_t)(crc >> 8), 0};
    CHECK((crc & 0xFF) != 0 && (crc >> 8) != 0);
    CHECK_EQ_I64(n, 9);
    CHECK(memcmp(wire, expect, 9) == 0);
}

static void test_encode_limits(void)
{
    uint8_t wire[PS_LINK_FRAME_MAX + 1];
    uint8_t p[PS_LINK_PAYLOAD_MAX + 1];
    memset(p, 0xAB, sizeof p);
    memset(wire, 0x55, sizeof wire);
    CHECK_EQ_I64(ps_link_encode(wire, sizeof wire, 1, 1, p, 65), 0);
    CHECK_EQ_I64(ps_link_encode(wire, 69, 1, 1, p, 64), 0);
    CHECK_EQ_I64(ps_link_encode(wire, 0, 1, 1, NULL, 0), 0);
    CHECK_EQ_I64(ps_link_encode(wire, sizeof wire, 1, 1, NULL, 1), 0);
    CHECK_EQ_I64(wire[0], 0x55);
    CHECK_EQ_I64(ps_link_encode(wire, 70, 1, 1, p, 64), 70);
    CHECK_EQ_I64(wire[70], 0x55);

    /* Every length, with all-zero and all-0xFF payloads, round trips. */
    for (int fill = 0; fill < 256; fill += 255) {
        memset(p, fill, sizeof p);
        for (size_t n = 0; n <= PS_LINK_PAYLOAD_MAX; n++) {
            ps_link_rx rx;
            ps_link_msg m;
            ps_link_rx_init(&rx);
            size_t len = ps_link_encode(wire, sizeof wire, 0, 0, p, n);
            CHECK_EQ_I64(len, n + 6);
            CHECK(memchr(wire, 0, len - 1) == NULL);
            CHECK_EQ_I64(wire[len - 1], 0);
            CHECK_EQ_I64(feed(&rx, wire, len, &m), 1);
            CHECK_EQ_I64(m.len, n);
            CHECK(memcmp(m.payload, p, n) == 0);
        }
    }
}

#define ROUND_TRIP(code, name, in, ...)                                      \
    do {                                                                     \
        uint8_t p_[PS_LINK_PAYLOAD_MAX];                                     \
        size_t n_ = ps_link_pack_##name(p_, &(in));                          \
        ps_link_msg m_ = deliver((code), p_, n_);                            \
        ps_msg_##name o;                                                     \
        memset(&o, 0, sizeof o);                                             \
        CHECK(ps_link_unpack_##name(&m_, &o) == PS_LINK_OK);                 \
        __VA_ARGS__;                                                         \
    } while (0)

static void test_round_trips(void)
{
    const ps_msg_hello hello = {PS_LINK_VERSION, PS_LINK_PANEL_BOOT, 3, 9,
                               PS_LINK_HELLO_ASK};
    ROUND_TRIP(PS_LINK_HELLO, hello, hello,
               CHECK(o.protocol == PS_LINK_VERSION &&
                     o.role == PS_LINK_PANEL_BOOT && o.fw_major == 3 &&
                     o.fw_minor == 9 && o.kind == PS_LINK_HELLO_ASK));
    const ps_msg_resend resend = {PS_LINK_RESEND_SCREEN};
    ROUND_TRIP(PS_LINK_RESEND, resend, resend,
               CHECK(o.what == PS_LINK_RESEND_SCREEN));
    const ps_msg_pad_hit hit = {16, 1, 200};
    ROUND_TRIP(PS_LINK_PAD_HIT, pad_hit, hit,
               CHECK(o.pad == 16 && o.velocity == 1 && o.hit == 200));
    const ps_msg_pad_pressure pr = {7, 127};
    ROUND_TRIP(PS_LINK_PAD_PRESSURE, pad_pressure, pr,
               CHECK(o.pad == 7 && o.pressure == 127));
    const ps_msg_pad_release rel = {9, 254};
    ROUND_TRIP(PS_LINK_PAD_RELEASE, pad_release, rel,
               CHECK(o.pad == 9 && o.hit == 254));
    const ps_msg_button btn = {31, false};
    ROUND_TRIP(PS_LINK_BUTTON, button, btn,
               CHECK(o.button == 31 && !o.down));
    const ps_msg_knob knob = {2, 64};
    ROUND_TRIP(PS_LINK_KNOB, knob, knob, CHECK(o.knob == 2 && o.value == 64));
    const ps_msg_encoder enc = {0xABCD, true};
    ROUND_TRIP(PS_LINK_ENCODER, encoder, enc,
               CHECK(o.position == 0xABCD && o.pushed));
    const ps_msg_power pow = {PS_LINK_POWER_1A5};
    ROUND_TRIP(PS_LINK_POWER, power, pow,
               CHECK(o.level == PS_LINK_POWER_1A5));

    ps_msg_leds leds = {0};
    leds.first = 33;
    leds.count = 16;
    for (int i = 0; i < 16; i++) {
        leds.led[i].colour = (uint16_t)(i * 4099);
        leds.led[i].effect = (uint8_t)(i & 3);
    }
    ROUND_TRIP(PS_LINK_LEDS_BLOCK, leds, leds, {
        CHECK(o.first == 33 && o.count == 16);
        for (int i = 0; i < 16; i++) {
            CHECK_EQ_I64(o.led[i].colour, leds.led[i].colour);
            CHECK_EQ_I64(o.led[i].effect, leds.led[i].effect);
        }
    });
    const ps_msg_page page = {PS_LINK_PAGE_DJ};
    ROUND_TRIP(PS_LINK_PAGE, page, page, CHECK(o.page == PS_LINK_PAGE_DJ));
    const int16_t values[] = {-32768, -1, 0, 1, 32767};
    for (int i = 0; i < 5; i++) {
        const ps_msg_param param = {5, values[i]};
        ROUND_TRIP(PS_LINK_PARAM, param, param,
                   CHECK(o.slot == 5 && o.value == values[i]));
    }
    const ps_msg_marks marks = {16, 3, 2, {250, 1000}};
    ROUND_TRIP(PS_LINK_MARKS, marks, marks,
               CHECK(o.total == 16 && o.first == 3 && o.count == 2 &&
                     o.at[0] == 250 && o.at[1] == 1000));
    const ps_msg_marks no_marks = {0, 0, 0, {0}};
    ROUND_TRIP(PS_LINK_MARKS, marks, no_marks,
               CHECK(o.total == 0 && o.count == 0));
    const ps_msg_page looper = {PS_LINK_PAGE_LOOPER};
    ROUND_TRIP(PS_LINK_PAGE, page, looper, CHECK(o.page == 11));
    const ps_msg_text text = {2, 4, "Kick"};
    ROUND_TRIP(PS_LINK_TEXT, text, text,
               CHECK(o.slot == 2 && o.len == 4 && strcmp(o.text, "Kick") == 0));
    const ps_msg_text empty = {0, 0, ""};
    ROUND_TRIP(PS_LINK_TEXT, text, empty,
               CHECK(o.len == 0 && o.text[0] == '\0'));

    ps_msg_wave wave = {0};
    wave.first = 97;
    wave.count = 31;
    for (int i = 0; i < 31; i++) {
        wave.min[i] = (int8_t)(-128 + i);
        wave.max[i] = (int8_t)(127 - i);
    }
    ROUND_TRIP(PS_LINK_WAVE, wave, wave, {
        CHECK(o.first == 97 && o.count == 31);
        CHECK(memcmp(o.min, wave.min, 31) == 0);
        CHECK(memcmp(o.max, wave.max, 31) == 0);
    });
    const ps_msg_pad_settings cfg = {4, 90, PS_LINK_CURVE_SOFT, 0, false};
    ROUND_TRIP(PS_LINK_PAD_SETTINGS, pad_settings, cfg,
               CHECK(o.pad == 4 && o.sensitivity == 90 &&
                     o.curve == PS_LINK_CURVE_SOFT && o.fixed_velocity == 0 &&
                     !o.pressure));
    const ps_msg_update_begin begin = {0x123456, 0x89ABCDEFu, 0xBEEF};
    ROUND_TRIP(PS_LINK_UPDATE_BEGIN, update_begin, begin,
               CHECK(o.size == 0x123456 && o.crc32 == 0x89ABCDEFu &&
                     o.board_id == 0xBEEF));
    ps_msg_update_block block = {0};
    block.offset = 0x3ABCDE;
    block.len = 60;
    for (int i = 0; i < 60; i++) {
        block.data[i] = (uint8_t)(i * 5);
    }
    ROUND_TRIP(PS_LINK_UPDATE_BLOCK, update_block, block,
               CHECK(o.offset == 0x3ABCDE && o.len == 60 &&
                     memcmp(o.data, block.data, 60) == 0));
    const ps_msg_update_status st = {PS_LINK_UPDATE_BLOCK,
                                     PS_LINK_UPDATE_BAD_CRC, 0x10000};
    ROUND_TRIP(PS_LINK_UPDATE_STATUS, update_status, st,
               CHECK(o.request == PS_LINK_UPDATE_BLOCK &&
                     o.code == PS_LINK_UPDATE_BAD_CRC && o.offset == 0x10000));
    const ps_msg_calibrate cal = {0, PS_LINK_CALIBRATE_START};
    ROUND_TRIP(PS_LINK_CALIBRATE, calibrate, cal,
               CHECK(o.pad == 0 && o.action == PS_LINK_CALIBRATE_START));
    const ps_msg_calibrate_status cs = {3, PS_LINK_CALIBRATE_DONE};
    ROUND_TRIP(PS_LINK_CALIBRATE_STATUS, calibrate_status, cs,
               CHECK(o.pad == 3 && o.state == PS_LINK_CALIBRATE_DONE));

    uint8_t p[PS_LINK_PAYLOAD_MAX];
    ps_link_msg m =
        deliver(PS_LINK_ENTER_BOOTLOADER, p, ps_link_pack_enter_bootloader(p));
    CHECK(ps_link_unpack_enter_bootloader(&m) == PS_LINK_OK);
    m = deliver(PS_LINK_UPDATE_END, p, ps_link_pack_update_end(p));
    CHECK(ps_link_unpack_update_end(&m) == PS_LINK_OK);
}

/* Little-endian, byte by byte. */
static void test_byte_order(void)
{
    uint8_t p[PS_LINK_PAYLOAD_MAX];
    const ps_msg_update_begin begin = {0x00030201, 0x07060504, 0x0908};
    const uint8_t expect[10] = {1, 2, 3, 0, 4, 5, 6, 7, 8, 9};
    CHECK_EQ_I64(ps_link_pack_update_begin(p, &begin), 10);
    CHECK(memcmp(p, expect, 10) == 0);
}

#define PACK_BAD(name, ...)                                                  \
    do {                                                                     \
        const ps_msg_##name v_ = __VA_ARGS__;                                \
        memset(p, 0x55, sizeof p);                                           \
        CHECK_EQ_I64(ps_link_pack_##name(p, &v_), 0);                        \
        CHECK_EQ_I64(p[0], 0x55);                                            \
    } while (0)

static void test_pack_rejects(void)
{
    uint8_t p[PS_LINK_PAYLOAD_MAX];
    PACK_BAD(hello, {0, PS_LINK_PANEL, 0, 0, 0});
    PACK_BAD(hello, {1, 3, 0, 0, 0});
    PACK_BAD(hello, {1, PS_LINK_PANEL, 0, 0, 3});
    PACK_BAD(resend, {0});
    PACK_BAD(resend, {0x10});
    PACK_BAD(pad_hit, {17, 1, 0});
    PACK_BAD(pad_hit, {0, 0, 0});
    PACK_BAD(pad_hit, {0, 128, 0});
    PACK_BAD(pad_pressure, {17, 0});
    PACK_BAD(pad_pressure, {0, 128});
    PACK_BAD(pad_release, {17, 0});
    PACK_BAD(button, {32, true});
    PACK_BAD(knob, {4, 0});
    PACK_BAD(knob, {0, 128});
    PACK_BAD(power, {3});
    PACK_BAD(leds, {0, 0, {{0, 0}}});
    PACK_BAD(leds, {0, 17, {{0, 0}}});
    PACK_BAD(leds, {34, 16, {{0, 0}}});
    PACK_BAD(leds, {49, 1, {{0, 0}}});
    PACK_BAD(leds, {0, 1, {{0, 4}}});
    PACK_BAD(page, {PS_LINK_PAGE_COUNT});
    PACK_BAD(param, {32, 0});
    PACK_BAD(text, {16, 0, ""});
    PACK_BAD(text, {0, 25, ""});
    PACK_BAD(text, {0, 1, "\n"});
    PACK_BAD(text, {0, 1, "\x7f"});
    PACK_BAD(text, {0, 2, "a"});
    PACK_BAD(wave, {0, 0, {0}, {0}});
    PACK_BAD(wave, {0, 32, {0}, {0}});
    PACK_BAD(wave, {98, 31, {0}, {0}});
    PACK_BAD(wave, {0, 1, {1}, {0}});
    PACK_BAD(marks, {65, 0, 0, {0}});
    PACK_BAD(marks, {4, 0, 32, {0}});
    PACK_BAD(marks, {4, 3, 2, {0}});
    PACK_BAD(marks, {4, 5, 0, {0}});
    PACK_BAD(marks, {4, 0, 1, {1001}});
    PACK_BAD(pad_settings, {17, 0, 0, 0, false});
    PACK_BAD(pad_settings, {0, 128, 0, 0, false});
    PACK_BAD(pad_settings, {0, 0, 3, 0, false});
    PACK_BAD(pad_settings, {0, 0, 0, 128, false});
    PACK_BAD(update_begin, {0, 0, 0});
    PACK_BAD(update_begin, {PS_LINK_IMAGE_MAX + 1, 0, 0});
    PACK_BAD(update_block, {0, 0, {0}});
    PACK_BAD(update_block, {0, 61, {0}});
    PACK_BAD(update_block, {PS_LINK_IMAGE_MAX, 1, {0}});
    PACK_BAD(update_block, {0xFFFFFFFFu, 60, {0}});
    PACK_BAD(update_status, {PS_LINK_UPDATE_BLOCK, 7, 0});
    PACK_BAD(update_status, {PS_LINK_UPDATE_BLOCK, 0, PS_LINK_IMAGE_MAX + 1});
    PACK_BAD(update_status, {0, 0, 0});
    PACK_BAD(update_status, {PS_LINK_UPDATE_STATUS, 0, 0});
    PACK_BAD(update_status, {PS_LINK_ENTER_BOOTLOADER, 0, 0});
    PACK_BAD(calibrate, {17, 0});
    PACK_BAD(calibrate, {254, 0});
    PACK_BAD(calibrate, {0, 2});
    PACK_BAD(calibrate_status, {17, 0});
    PACK_BAD(calibrate_status, {PS_LINK_PAD_ALL, 0});
    PACK_BAD(calibrate_status, {0, 5});
}

/* Bad bytes from the other side are refused, and the output is untouched. */
static void test_unpack_rejects(void)
{
    ps_link_msg m = {PS_LINK_PAD_HIT, 0, 3, {17, 100, 1}};
    ps_msg_pad_hit hit = {99, 99, 99};
    CHECK(ps_link_unpack_pad_hit(&m, &hit) == PS_LINK_BAD_VALUE);
    CHECK(ps_link_check(&m) == PS_LINK_BAD_VALUE);
    m.payload[0] = 0;
    m.len = 2;
    CHECK(ps_link_unpack_pad_hit(&m, &hit) == PS_LINK_BAD_LENGTH);
    CHECK(ps_link_check(&m) == PS_LINK_BAD_LENGTH);
    m.len = 4;
    CHECK(ps_link_unpack_pad_hit(&m, &hit) == PS_LINK_BAD_LENGTH);
    m.len = 3;
    m.type = PS_LINK_KNOB;
    CHECK(ps_link_unpack_pad_hit(&m, &hit) == PS_LINK_WRONG_TYPE);
    CHECK(hit.pad == 99 && hit.velocity == 99 && hit.hit == 99);

    /* booleans other than 0 and 1 */
    ps_link_msg b = {PS_LINK_BUTTON, 0, 2, {0, 2}};
    CHECK(ps_link_check(&b) == PS_LINK_BAD_VALUE);
    ps_link_msg boot = {PS_LINK_ENTER_BOOTLOADER, 0, 4, {'B', 'O', 'O', 'U'}};
    CHECK(ps_link_check(&boot) == PS_LINK_BAD_VALUE);
    ps_link_msg wave = {PS_LINK_WAVE, 0, 4, {0, 2, 0, 0}};
    CHECK(ps_link_check(&wave) == PS_LINK_BAD_LENGTH);
    ps_link_msg text = {PS_LINK_TEXT, 0, 3, {0, 2, 'a'}};
    CHECK(ps_link_check(&text) == PS_LINK_BAD_LENGTH);

    /* half a position, one position too high, and new page numbers */
    ps_link_msg half = {PS_LINK_MARKS, 0, 3, {2, 0, 5}};
    CHECK(ps_link_check(&half) == PS_LINK_BAD_LENGTH);
    ps_link_msg high = {PS_LINK_MARKS, 0, 4, {2, 0, 0xE9, 0x03}};
    CHECK(ps_link_check(&high) == PS_LINK_BAD_VALUE);
    ps_link_msg many = {PS_LINK_MARKS, 0, 2, {65, 0}};
    CHECK(ps_link_check(&many) == PS_LINK_BAD_VALUE);
    ps_link_msg over = {PS_LINK_MARKS, 0, 6, {4, 3, 1, 0, 2, 0}};
    CHECK(ps_link_check(&over) == PS_LINK_BAD_VALUE);
    ps_msg_marks untouched = {.total = 99};
    CHECK(ps_link_unpack_marks(&many, &untouched) == PS_LINK_BAD_VALUE);
    CHECK(ps_link_unpack_marks(&over, &untouched) == PS_LINK_BAD_VALUE);
    CHECK(untouched.total == 99);
    ps_link_msg past = {PS_LINK_PAGE, 0, 1, {12}};
    CHECK(ps_link_check(&past) == PS_LINK_BAD_VALUE);
    CHECK_EQ_I64(PS_LINK_PAGE_MESSAGE, 9);
    CHECK_EQ_I64(PS_LINK_PAGE_SAMPLE, 10);
    CHECK_EQ_I64(PS_LINK_PAGE_LOOPER, 11);
    CHECK_EQ_I64(PS_LINK_MARKS, 0x27);
}

static void test_unknown_type_is_ignored(void)
{
    uint8_t wire[PS_LINK_FRAME_MAX];
    ps_link_rx rx;
    ps_link_msg m;
    ps_link_rx_init(&rx);
    size_t n = ps_link_encode(wire, sizeof wire, 0x7E, 1, "new", 3);
    CHECK_EQ_I64(feed(&rx, wire, n, &m), 1);
    CHECK(ps_link_check(&m) == PS_LINK_UNKNOWN_TYPE);
}

static void test_version_mismatch(void)
{
    uint8_t p[PS_LINK_PAYLOAD_MAX];
    const ps_msg_hello v2 = {PS_LINK_VERSION + 1, PS_LINK_PANEL, 4, 5,
                             PS_LINK_HELLO_ASK};
    size_t n = ps_link_pack_hello(p, &v2);
    ps_link_msg m = {PS_LINK_HELLO, 0, (uint8_t)n, {0}};
    memcpy(m.payload, p, n);
    ps_msg_hello o;
    memset(&o, 0, sizeof o);
    CHECK(ps_link_unpack_hello(&m, &o) == PS_LINK_VERSION_MISMATCH);
    CHECK(o.protocol == PS_LINK_VERSION + 1);
    CHECK(o.role == PS_LINK_PANEL && o.kind == PS_LINK_HELLO_ASK);
    CHECK(ps_link_check(&m) == PS_LINK_VERSION_MISMATCH);

    /* A newer hello may be longer, or shorter: still reported. */
    m.len = 12;
    CHECK(ps_link_unpack_hello(&m, &o) == PS_LINK_VERSION_MISMATCH);
    m.len = 1;
    CHECK(ps_link_unpack_hello(&m, &o) == PS_LINK_VERSION_MISMATCH);
    m.len = 0;
    CHECK(ps_link_unpack_hello(&m, &o) == PS_LINK_BAD_LENGTH);
}

/* 10 bits per byte at 2 Mbaud is 5 us a byte. */
static void test_wire_sizes(void)
{
    uint8_t p[PS_LINK_PAYLOAD_MAX], wire[PS_LINK_FRAME_MAX];
    const ps_msg_pad_hit hit = {0, 127, 0};
    size_t n = ps_link_pack_pad_hit(p, &hit);
    size_t len =
        ps_link_encode(wire, sizeof wire, PS_LINK_PAD_HIT, 0, p, n);
    CHECK(len <= 12);
    CHECK_EQ_I64(len, 9);

    /* all 49 LEDs in at most 1 ms: 200 bytes */
    size_t total = 0;
    for (int first = 0; first < PS_LINK_LEDS; first += PS_LINK_LEDS_PER_MSG) {
        ps_msg_leds leds = {0};
        int left = PS_LINK_LEDS - first;
        leds.first = (uint8_t)first;
        leds.count = (uint8_t)(left < 16 ? left : 16);
        n = ps_link_pack_leds(p, &leds);
        CHECK(n > 0 && n <= PS_LINK_PAYLOAD_MAX);
        total += ps_link_encode(wire, sizeof wire, PS_LINK_LEDS_BLOCK, 0, p, n);
    }
    CHECK_EQ_I64(total, 179);

    /* sizes quoted in messages.md */
    sample s[SAMPLE_COUNT];
    make_samples(s);
    const uint8_t size[SAMPLE_COUNT] = {11, 7, 9, 8, 8, 8, 8, 9, 7, 56,
                                        7,  9, 32, 70, 11, 16, 70, 12, 8,  8,
                                        12, 10, 6};
    for (int i = 0; i < SAMPLE_COUNT; i++) {
        CHECK_EQ_I64(ps_link_encode(wire, sizeof wire, s[i].type, 0, s[i].p,
                                    s[i].len),
                     size[i]);
    }
}

static void test_missing_frames(void)
{
    uint8_t wire[PS_LINK_FRAME_MAX];
    ps_link_rx rx;
    ps_link_rx_init(&rx);
    const int seqs[] = {250, 251, 254, 255, 0, 3, 3, 4};
    const int missing[] = {0, 0, 2, 2, 2, 4, 4, 4};
    for (int i = 0; i < 8; i++) {
        size_t n = ps_link_encode(wire, sizeof wire, 1, (uint8_t)seqs[i],
                                  NULL, 0);
        CHECK_EQ_I64(feed(&rx, wire, n, NULL), 1);
        CHECK_EQ_I64(rx.missing, missing[i]);
    }
}

static void test_recovery(void)
{
    uint8_t good[PS_LINK_FRAME_MAX], bad[PS_LINK_FRAME_MAX];
    ps_link_rx rx;
    ps_link_msg m;
    ps_link_rx_init(&rx);
    size_t n = ps_link_encode(good, sizeof good, 0x13, 1, "\x05\x01", 2);

    /* damaged body */
    memcpy(bad, good, n);
    bad[3] ^= 0x40;
    CHECK_EQ_I64(feed(&rx, bad, n, NULL), 0);
    CHECK_EQ_I64(feed(&rx, good, n, &m), 1);
    CHECK_EQ_I64(rx.errors, 1);

    /* truncated, then the delimiter of the noise ends it */
    CHECK_EQ_I64(feed(&rx, good, 4, NULL), 0);
    CHECK_EQ_I64(feed(&rx, (const uint8_t *)"", 1, NULL), 0);
    CHECK_EQ_I64(feed(&rx, good, n, &m), 1);

    /* a lost delimiter costs that frame and the next, no more */
    CHECK_EQ_I64(feed(&rx, good, n - 1, NULL), 0);
    CHECK_EQ_I64(feed(&rx, good, n, NULL), 0);
    CHECK_EQ_I64(feed(&rx, good, n, &m), 1);

    /* a long burst with no delimiter */
    for (int i = 0; i < 1000; i++) {
        CHECK(!ps_link_feed(&rx, 0x42, &m));
    }
    CHECK(!ps_link_feed(&rx, 0, &m));
    CHECK_EQ_I64(feed(&rx, good, n, &m), 1);
    CHECK_EQ_I64(m.len, 2);

    /* idle delimiters are not errors */
    uint32_t errors = rx.errors;
    for (int i = 0; i < 10; i++) {
        CHECK(!ps_link_feed(&rx, 0, &m));
    }
    CHECK_EQ_I64(rx.errors, errors);
}

/* Flip each bit of one frame of every type. The damaged frame must never be
 * delivered, and the receiver must be back within two good frames (two only
 * when the flipped bit was in the delimiter). */
static void test_single_bit_errors(void)
{
    sample s[SAMPLE_COUNT];
    make_samples(s);
    for (int i = 0; i < SAMPLE_COUNT; i++) {
        uint8_t wire[PS_LINK_FRAME_MAX], bad[PS_LINK_FRAME_MAX];
        size_t n = ps_link_encode(wire, sizeof wire, s[i].type, 7, s[i].p,
                                  s[i].len);
        ps_link_msg good = {s[i].type, 7, s[i].len, {0}};
        memcpy(good.payload, s[i].p, s[i].len);
        for (size_t bit = 0; bit < n * 8; bit++) {
            ps_link_rx rx;
            ps_link_msg m;
            ps_link_rx_init(&rx);
            memcpy(bad, wire, n);
            bad[bit / 8] ^= (uint8_t)(1u << (bit % 8));
            CHECK_EQ_I64(feed(&rx, bad, n, NULL), 0);
            int first = feed(&rx, wire, n, &m);
            CHECK_EQ_I64(first, bit / 8 == n - 1 ? 0 : 1);
            CHECK_EQ_I64(feed(&rx, wire, n, &m), 1);
            CHECK(same_msg(&m, &good));
        }
    }
}

/* Random bytes: the CRC lets through about 1 in 65536 of the runs that look
 * like a frame, so a false message or two is the most that can be expected.
 * zero_one_in sets how often a delimiter turns up. */
static void random_bytes(uint32_t zero_one_in, int max_false)
{
    struct {
        uint8_t before[16];
        ps_link_rx rx;
        uint8_t after[16];
    } box;
    ps_link_msg m;
    int false_messages = 0;
    memset(&box, 0xA5, sizeof box);
    ps_link_rx_init(&box.rx);
    for (int i = 0; i < 1000000; i++) {
        uint32_t r = rng();
        uint8_t byte = (uint8_t)(r >> 24);
        if (zero_one_in && r % zero_one_in == 0) {
            byte = 0;
        }
        if (ps_link_feed(&box.rx, byte, &m)) {
            false_messages++;
            CHECK(m.len <= PS_LINK_PAYLOAD_MAX);
            (void)ps_link_check(&m);
        }
    }
    CHECK(false_messages <= max_false);
    for (int i = 0; i < 16; i++) {
        CHECK(box.before[i] == 0xA5 && box.after[i] == 0xA5);
    }

    uint8_t wire[PS_LINK_FRAME_MAX];
    size_t n = ps_link_encode(wire, sizeof wire, 1, 1, "ok", 2);
    CHECK(!ps_link_feed(&box.rx, 0, &m));
    CHECK_EQ_I64(feed(&box.rx, wire, n, &m), 1);
}

/* Any payload of any length and type: check agrees with the unpackers, and
 * whatever is accepted is in range (it packs back to the same bytes). */
static void test_random_payloads(void)
{
    sample s[SAMPLE_COUNT];
    make_samples(s);
    int accepted = 0;
    for (int i = 0; i < 400000; i++) {
        ps_link_msg m;
        const sample *base = &s[rng() % SAMPLE_COUNT];
        memset(&m, 0, sizeof m);
        m.type = base->type;
        memcpy(m.payload, base->p, base->len);
        m.len = base->len;
        if (rng() % 4 == 0) {
            m.len = (uint8_t)(rng() % 256); /* includes impossible lengths */
        }
        for (uint32_t k = rng() % 4; k > 0; k--) {
            m.payload[rng() % (base->len ? base->len : 1)] = (uint8_t)rng();
        }
        ps_link_status st = ps_link_check(&m);
        if (m.len > PS_LINK_PAYLOAD_MAX) {
            CHECK(st == PS_LINK_BAD_LENGTH);
        }
        if (st != PS_LINK_OK) {
            continue;
        }
        accepted++;
        uint8_t p[PS_LINK_PAYLOAD_MAX];
        size_t n = 0;
#define REPACK(code, name)                                                   \
    case code: {                                                             \
        ps_msg_##name o;                                                     \
        memset(&o, 0, sizeof o);                                             \
        CHECK(ps_link_unpack_##name(&m, &o) == PS_LINK_OK);                  \
        n = ps_link_pack_##name(p, &o);                                      \
    } break
        switch (m.type) {
            REPACK(PS_LINK_HELLO, hello);
            REPACK(PS_LINK_RESEND, resend);
            REPACK(PS_LINK_PAD_HIT, pad_hit);
            REPACK(PS_LINK_PAD_PRESSURE, pad_pressure);
            REPACK(PS_LINK_PAD_RELEASE, pad_release);
            REPACK(PS_LINK_BUTTON, button);
            REPACK(PS_LINK_KNOB, knob);
            REPACK(PS_LINK_ENCODER, encoder);
            REPACK(PS_LINK_POWER, power);
            REPACK(PS_LINK_LEDS_BLOCK, leds);
            REPACK(PS_LINK_PAGE, page);
            REPACK(PS_LINK_PARAM, param);
            REPACK(PS_LINK_TEXT, text);
            REPACK(PS_LINK_WAVE, wave);
            REPACK(PS_LINK_MARKS, marks);
            REPACK(PS_LINK_PAD_SETTINGS, pad_settings);
            REPACK(PS_LINK_UPDATE_BEGIN, update_begin);
            REPACK(PS_LINK_UPDATE_BLOCK, update_block);
            REPACK(PS_LINK_UPDATE_STATUS, update_status);
            REPACK(PS_LINK_CALIBRATE, calibrate);
            REPACK(PS_LINK_CALIBRATE_STATUS, calibrate_status);
        case PS_LINK_ENTER_BOOTLOADER:
            n = ps_link_pack_enter_bootloader(p);
            break;
        default:
            n = ps_link_pack_update_end(p);
            break;
        }
#undef REPACK
        CHECK_EQ_I64(n, m.len);
        CHECK(memcmp(p, m.payload, n) == 0);
    }
    CHECK(accepted > 10000);
}

static void test_repeated_hits(void)
{
    ps_link_hits h;
    ps_link_hits_init(&h);
    ps_msg_pad_hit a = {0, 100, 0};
    ps_msg_pad_hit b = {16, 100, 0};
    CHECK(ps_link_hit_is_new(&h, &a));
    CHECK(!ps_link_hit_is_new(&h, &a));
    CHECK(ps_link_hit_is_new(&h, &b));
    CHECK(!ps_link_hit_is_new(&h, &a));
    a.hit = 1;
    CHECK(ps_link_hit_is_new(&h, &a));
    ps_link_hits_init(&h);
    CHECK(ps_link_hit_is_new(&h, &a));
    a.pad = 17;
    CHECK(!ps_link_hit_is_new(&h, &a));
}

static void test_colour(void)
{
    uint8_t r, g, b;
    CHECK_EQ_I64(ps_link_rgb565(255, 255, 255), 0xFFFF);
    CHECK_EQ_I64(ps_link_rgb565(255, 0, 0), 0xF800);
    CHECK_EQ_I64(ps_link_rgb565(0, 255, 0), 0x07E0);
    CHECK_EQ_I64(ps_link_rgb565(0, 0, 255), 0x001F);
    ps_link_rgb888(0xFFFF, &r, &g, &b);
    CHECK(r == 255 && g == 255 && b == 255);
    ps_link_rgb888(0, &r, &g, &b);
    CHECK(r == 0 && g == 0 && b == 0);
    for (uint32_t c = 0; c <= 0xFFFF; c++) {
        ps_link_rgb888((uint16_t)c, &r, &g, &b);
        CHECK(ps_link_rgb565(r, g, b) == c);
    }
}

/* A full-size frame with one byte too many must not be cut down to fit. */
static void test_overflow_by_one(void)
{
    uint8_t p[PS_LINK_PAYLOAD_MAX], wire[PS_LINK_FRAME_MAX + 1];
    ps_link_rx rx;
    ps_link_msg m;
    memset(p, 0x11, sizeof p);
    ps_link_rx_init(&rx);
    size_t n = ps_link_encode(wire, PS_LINK_FRAME_MAX, 1, 1, p, sizeof p);
    CHECK_EQ_I64(n, PS_LINK_FRAME_MAX);
    wire[n - 1] = 0x22;
    wire[n] = 0;
    CHECK_EQ_I64(feed(&rx, wire, n + 1, NULL), 0);
    CHECK_EQ_I64(rx.errors, 1);
    wire[n - 1] = 0;
    CHECK_EQ_I64(feed(&rx, wire, n, &m), 1);
    CHECK_EQ_I64(m.len, PS_LINK_PAYLOAD_MAX);
}

static void test_releases(void)
{
    ps_link_hits h;
    ps_link_hits_init(&h);
    ps_msg_pad_release r = {4, 77};
    CHECK(ps_link_release_applies(&h, &r)); /* no hit known: let go */

    const ps_msg_pad_hit hit = {4, 100, 2};
    CHECK(ps_link_hit_is_new(&h, &hit));
    /* every possible number, with the last hit at 2, so that it wraps */
    for (int n = 0; n < 256; n++) {
        r.hit = (uint8_t)n;
        int behind = (2 - n) & 0xFF;
        CHECK_EQ_I64(ps_link_release_applies(&h, &r),
                     behind == 0 || behind >= 128);
    }
    r.hit = 2;
    CHECK(ps_link_release_applies(&h, &r));
    r.hit = 1;
    CHECK(!ps_link_release_applies(&h, &r));
    r.hit = 255; /* three behind, across the wrap */
    CHECK(!ps_link_release_applies(&h, &r));
    r.hit = 3; /* its hit was lost on the way: still let go */
    CHECK(ps_link_release_applies(&h, &r));
    r.pad = 5; /* other pads are unaffected */
    r.hit = 1;
    CHECK(ps_link_release_applies(&h, &r));
    r.pad = 17;
    CHECK(!ps_link_release_applies(&h, &r));
}

/* ---- restarts ---------------------------------------------------------
 * Two ends of a link, run by the rules in messages.md. */

typedef struct {
    ps_link_rx rx;
    ps_link_greet greet;
    ps_link_hits hits; /* main: hit numbers taken */
    uint8_t seq;
    uint8_t counter; /* panel: hit number of pad 0 */
    int restarts_seen;
    int accepted;
} end;

typedef struct {
    uint8_t b[2 * (PS_LINK_FRAME_MAX + 1)]; /* two frames, each after a zero */
    size_t n;
} wire_bytes;

static wire_bytes make_hello(end *e, uint8_t kind)
{
    wire_bytes w = {{0}, 0};
    uint8_t p[PS_LINK_PAYLOAD_MAX];
    const ps_msg_hello m = {PS_LINK_VERSION, PS_LINK_PANEL, 0, 1, kind};
    size_t n = ps_link_pack_hello(p, &m);
    if (kind == PS_LINK_HELLO_ASK) {
        w.b[w.n++] = 0; /* clears whatever the peer had half received */
    }
    w.n += ps_link_encode(w.b + w.n, PS_LINK_FRAME_MAX, PS_LINK_HELLO,
                          e->seq++, p, n);
    return w;
}

/* The periodic HELLO: asks until answered, then is a heartbeat. */
static wire_bytes tick(end *e)
{
    return make_hello(e, ps_link_greet_next(&e->greet));
}

static void append(wire_bytes *w, wire_bytes more)
{
    memcpy(w->b + w->n, more.b, more.n);
    w->n += more.n;
}

/* A hit on pad 0; nothing is sent until the start-up HELLO is answered. */
static wire_bytes hit_pad(end *e)
{
    wire_bytes w = {{0}, 0};
    uint8_t p[PS_LINK_PAYLOAD_MAX];
    if (!ps_link_greet_ready(&e->greet)) {
        return w;
    }
    const ps_msg_pad_hit m = {0, 100, e->counter++};
    size_t n = ps_link_pack_pad_hit(p, &m);
    w.n = ps_link_encode(w.b, sizeof w.b, PS_LINK_PAD_HIT, e->seq++, p, n);
    return w;
}

/* Delivers bytes to an end, which answers into *reply (may be NULL: lost). */
static void receive(end *to, const wire_bytes *w, wire_bytes *reply)
{
    ps_link_msg m;
    if (reply) {
        reply->n = 0;
    }
    for (size_t i = 0; i < w->n; i++) {
        if (!ps_link_feed(&to->rx, w->b[i], &m)) {
            continue;
        }
        ps_msg_hello hello;
        ps_msg_pad_hit hit;
        if (ps_link_unpack_hello(&m, &hello) == PS_LINK_OK) {
            ps_link_greet_reply r = ps_link_greet_receive(&to->greet, &hello);
            if (r == PS_LINK_GREET_NOTHING) {
                continue;
            }
            to->restarts_seen++;
            ps_link_hits_init(&to->hits);
            wire_bytes a = make_hello(to, PS_LINK_HELLO_ANSWER);
            if (r == PS_LINK_GREET_ANSWER_THEN_ASK) {
                append(&a, tick(to));
            }
            if (reply) {
                append(reply, a);
            }
        } else if (ps_link_unpack_pad_hit(&m, &hit) == PS_LINK_OK) {
            to->accepted += ps_link_hit_is_new(&to->hits, &hit);
        }
    }
}

static void restart(end *e)
{
    memset(e, 0, sizeof *e);
    ps_link_greet_init(&e->greet);
}

/* Start both ends and get one hit, number 0, across. */
static wire_bytes link_up(end *mainb, end *panel)
{
    wire_bytes w, reply;
    restart(mainb);
    restart(panel);
    w = tick(panel);
    receive(mainb, &w, &reply);
    receive(panel, &reply, &w);
    receive(mainb, &w, NULL);
    CHECK(ps_link_greet_ready(&mainb->greet));
    CHECK(ps_link_greet_ready(&panel->greet));
    w = hit_pad(panel);
    receive(mainb, &w, NULL);
    CHECK_EQ_I64(mainb->accepted, 1);
    return w;
}

/* The panel restarts with a hit cut off after `left` bytes still in the main
 * board's receiver, and its first HELLO is lost. */
static void panel_restart(size_t left)
{
    end mainb, panel;
    wire_bytes old = link_up(&mainb, &panel);
    wire_bytes w, reply;
    for (size_t i = 0; i < left; i++) {
        ps_link_msg m;
        CHECK(!ps_link_feed(&mainb.rx, old.b[i], &m));
    }
    restart(&panel);
    w = tick(&panel); /* lost */
    w = tick(&mainb); /* a heartbeat is not an answer */
    CHECK_EQ_I64(ps_link_greet_next(&mainb.greet), PS_LINK_HELLO_HEARTBEAT);
    receive(&panel, &w, &reply);
    CHECK_EQ_I64(reply.n, 0);
    CHECK(!ps_link_greet_ready(&panel.greet));
    CHECK_EQ_I64(hit_pad(&panel).n, 0); /* held back, not sent to be dropped */

    w = tick(&panel);
    int before = mainb.accepted;
    receive(&mainb, &w, &reply);
    CHECK_EQ_I64(mainb.restarts_seen, 2);
    CHECK_EQ_I64(mainb.accepted, before); /* the old hit is not replayed */

    /* The answer is lost too: the panel asks again. */
    w = tick(&panel);
    receive(&mainb, &w, &reply);
    receive(&panel, &reply, NULL);
    CHECK(ps_link_greet_ready(&panel.greet));
    CHECK_EQ_I64(ps_link_greet_next(&panel.greet), PS_LINK_HELLO_HEARTBEAT);

    w = hit_pad(&panel); /* number 0 again, as before the restart */
    receive(&mainb, &w, NULL);
    CHECK_EQ_I64(mainb.accepted, before + 1);
    receive(&mainb, &w, NULL);
    CHECK_EQ_I64(mainb.accepted, before + 1);
}

/* An answer to a question asked before the restart proves nothing. */
static void test_early_answer(void)
{
    ps_link_greet g;
    ps_msg_hello m = {PS_LINK_VERSION, PS_LINK_MAIN, 0, 1,
                      PS_LINK_HELLO_ANSWER};
    ps_link_greet_init(&g);
    CHECK_EQ_I64(ps_link_greet_receive(&g, &m), PS_LINK_GREET_NOTHING);
    CHECK(!ps_link_greet_ready(&g));
    CHECK_EQ_I64(ps_link_greet_next(&g), PS_LINK_HELLO_ASK);
    m.kind = PS_LINK_HELLO_HEARTBEAT;
    CHECK_EQ_I64(ps_link_greet_receive(&g, &m), PS_LINK_GREET_NOTHING);
    CHECK(!ps_link_greet_ready(&g));
    m.kind = PS_LINK_HELLO_ANSWER;
    CHECK_EQ_I64(ps_link_greet_receive(&g, &m), PS_LINK_GREET_NOTHING);
    CHECK(ps_link_greet_ready(&g));
    m.kind = PS_LINK_HELLO_ASK;
    CHECK_EQ_I64(ps_link_greet_receive(&g, &m), PS_LINK_GREET_ANSWER);
}

/* One question is enough to bring up both ends, without waiting for the
 * second end's tick, and the exchange then stops. */
static void test_ask_at_once(void)
{
    end mainb, panel;
    wire_bytes w, reply;
    restart(&mainb);
    restart(&panel);
    w = tick(&panel);
    receive(&mainb, &w, &reply); /* answer, then its own question */
    CHECK(!ps_link_greet_ready(&mainb.greet));
    receive(&panel, &reply, &w); /* answers only: it has been answered */
    CHECK(ps_link_greet_ready(&panel.greet));
    receive(&mainb, &w, &reply);
    CHECK(ps_link_greet_ready(&mainb.greet));
    CHECK_EQ_I64(reply.n, 0);

    /* An end that is up answers a question and does not ask. */
    restart(&panel);
    w = tick(&panel);
    receive(&mainb, &w, &reply);
    receive(&panel, &reply, &w);
    CHECK(ps_link_greet_ready(&panel.greet));
    CHECK_EQ_I64(w.n, 0);
}

static void test_restarts(void)
{
    wire_bytes w, reply;
    end mainb, panel;

    /* nothing, part of a frame, and a whole frame but its delimiter */
    for (size_t left = 0; left < 9; left++) {
        panel_restart(left);
    }

    /* main restarts; its first HELLO is lost and a heartbeat arrives */
    link_up(&mainb, &panel);
    restart(&mainb);
    w = tick(&mainb);
    w = tick(&panel);
    receive(&mainb, &w, &reply);
    CHECK(!ps_link_greet_ready(&mainb.greet));
    w = tick(&mainb);
    receive(&panel, &w, &reply);
    CHECK_EQ_I64(panel.restarts_seen, 2);
    receive(&mainb, &reply, NULL);
    CHECK(ps_link_greet_ready(&mainb.greet));
    w = hit_pad(&panel);
    receive(&mainb, &w, NULL);
    CHECK_EQ_I64(mainb.accepted, 1);

    /* both restart at once, their questions crossing on the wire */
    link_up(&mainb, &panel);
    restart(&mainb);
    restart(&panel);
    wire_bytes from_panel = tick(&panel);
    wire_bytes from_main = tick(&mainb);
    wire_bytes to_panel, to_main;
    receive(&mainb, &from_panel, &to_panel);
    receive(&panel, &from_main, &to_main);
    receive(&panel, &to_panel, &from_panel);
    receive(&mainb, &to_main, &from_main);
    CHECK(ps_link_greet_ready(&mainb.greet));
    CHECK(ps_link_greet_ready(&panel.greet));
    receive(&mainb, &from_panel, &to_panel);
    receive(&panel, &from_main, &to_main);
    CHECK_EQ_I64(to_panel.n + to_main.n, 0); /* the exchange ends */
    w = hit_pad(&panel);
    receive(&mainb, &w, NULL);
    CHECK_EQ_I64(mainb.accepted, 1);
}

int main(void)
{
    test_crc();
    test_wire_format();
    test_encode_limits();
    test_round_trips();
    test_byte_order();
    test_pack_rejects();
    test_unpack_rejects();
    test_unknown_type_is_ignored();
    test_version_mismatch();
    test_wire_sizes();
    test_missing_frames();
    test_recovery();
    test_single_bit_errors();
    random_bytes(0, 1);  /* uniform: a zero every 256 bytes */
    random_bytes(24, 2); /* delimiter-rich: many frame-sized runs */
    test_random_payloads();
    test_repeated_hits();
    test_overflow_by_one();
    test_releases();
    test_early_answer();
    test_ask_at_once();
    test_restarts();
    test_colour();
    return TEST_RESULT();
}
