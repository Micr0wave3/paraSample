#include <stdlib.h>
#include <string.h>

#include "boot_link.h"
#include "flash_sim.h"
#include "slots.h"
#include "test.h"

/* The image slots, the update, and the bootloader's end of the link. The flash
 * is simulated, and the power fails in every single write of an update. */

#define LARGEST SLOT_IMAGE_MAX

static flash_sim sim;
static flash_dev dev;
static uint8_t ram[SLOT_IMAGE_MAX];
static uint8_t image_a[LARGEST], image_b[LARGEST], image_c[LARGEST];

/* A program: stack and entry in RAM, the rest anything. */
static void make_image(uint8_t *image, uint32_t size, unsigned seed)
{
    uint32_t x = seed * 2654435761u + 1;
    for (uint32_t i = 0; i < size; i++) {
        x = x * 1664525u + 1013904223u;
        image[i] = (uint8_t)(x >> 24);
    }
    uint32_t start[2] = {0x20082000u, 0x20000005u};
    memcpy(image, start, 8);
}

static void fresh(void)
{
    sim_flash_init(&sim, FLASH_SLOT_AT(0), FLASH_SLOT_AT(SLOTS));
    dev = sim_flash_dev(&sim);
}

/* As loaded over USB: in slot 0 and confirmed. */
static void install(const uint8_t *image, uint32_t size)
{
    uint8_t page[FLASH_PAGE];
    slot_header(page, size, ps_link_crc32(0, image, size), 1);
    memcpy(sim.cell + FLASH_SLOT_AT(0), page, sizeof page);
    memcpy(sim.cell + FLASH_SLOT_AT(0) + SLOT_IMAGE_AT, image, size);
    CHECK(slot_confirm(&dev, 0));
}

/* Which image starts now: its slot is returned, its content compared. */
static bool starts(const uint8_t *image, uint32_t size)
{
    memset(ram, 0, sizeof ram);
    return slot_choose(&dev, ram) >= 0 && memcmp(ram, image, size) == 0;
}

/* ---- messages, without the link ---------------------------------------- */

static ps_msg_update_status send_begin(update *u, uint32_t size, uint32_t crc,
                                       uint16_t board)
{
    ps_link_msg m = {.type = PS_LINK_UPDATE_BEGIN};
    ps_msg_update_begin b = {size, crc, board};
    ps_msg_update_status reply = {0};
    m.len = (uint8_t)ps_link_pack_update_begin(m.payload, &b);
    CHECK(update_receive(u, &m, &reply));
    CHECK_EQ_I64(reply.request, PS_LINK_UPDATE_BEGIN);
    return reply;
}

static ps_msg_update_status send_block(update *u, const uint8_t *image,
                                       uint32_t offset, uint8_t len)
{
    ps_link_msg m = {.type = PS_LINK_UPDATE_BLOCK};
    ps_msg_update_block b = {.offset = offset, .len = len};
    ps_msg_update_status reply = {0};
    memcpy(b.data, image + offset, len);
    m.len = (uint8_t)ps_link_pack_update_block(m.payload, &b);
    CHECK(update_receive(u, &m, &reply));
    CHECK_EQ_I64(reply.request, PS_LINK_UPDATE_BLOCK);
    return reply;
}

static ps_msg_update_status send_end(update *u)
{
    ps_link_msg m = {.type = PS_LINK_UPDATE_END};
    ps_msg_update_status reply = {0};
    CHECK(update_receive(u, &m, &reply));
    CHECK_EQ_I64(reply.request, PS_LINK_UPDATE_END);
    return reply;
}

/* A whole update. Returns the last code; stops at the first that is not OK. */
static uint8_t send_image(update *u, const uint8_t *image, uint32_t size)
{
    ps_msg_update_status r =
        send_begin(u, size, ps_link_crc32(0, image, size), 1);
    for (uint32_t at = 0; r.code == PS_LINK_UPDATE_OK && at < size;
         at += PS_LINK_BLOCK_MAX) {
        uint32_t n = size - at < PS_LINK_BLOCK_MAX ? size - at
                                                   : PS_LINK_BLOCK_MAX;
        r = send_block(u, image, at, (uint8_t)n);
        CHECK(r.code != PS_LINK_UPDATE_OK || r.offset == at + n);
    }
    return r.code == PS_LINK_UPDATE_OK ? send_end(u).code : r.code;
}

/* ---- tests ------------------------------------------------------------- */

/* The bytes that tools/panel_image.py writes; tools/tests/test_panel_image.py
 * has the same ones. */
static void test_record(void)
{
    static const uint8_t want[SLOT_HEADER_BYTES] = {
        0x50, 0x53, 0x53, 0x49, 0x01, 0x00, 0x00, 0x00, 0x01, 0x00,
        0x00, 0x00, 0x10, 0x00, 0x00, 0x00, 0x88, 0xE2, 0xCE, 0xCE,
        0x07, 0x00, 0x00, 0x00, 0x8B, 0x95, 0xC5, 0xAF};
    uint8_t image[16], page[FLASH_PAGE];
    for (int i = 0; i < 16; i++) {
        image[i] = (uint8_t)i;
    }
    slot_header(page, 16, ps_link_crc32(0, image, 16), 7);
    CHECK(memcmp(page, want, sizeof want) == 0);
    CHECK(page[SLOT_HEADER_BYTES] == 0xFF && page[FLASH_PAGE - 1] == 0xFF);
}

static void test_nothing_to_start(void)
{
    fresh();
    CHECK_EQ_I64(slot_choose(&dev, ram), -1);
    memset(sim.cell, 0, sizeof sim.cell);
    CHECK_EQ_I64(slot_choose(&dev, ram), -1);
}

static void test_sizes(void)
{
    static const uint32_t sizes[] = {8, 60, 255, 256, 257, 4095, 4096, 4097,
                                     8192, 61440, 100001, LARGEST};
    update u;
    make_image(image_a, 5000, 1);
    for (size_t i = 0; i < sizeof sizes / sizeof sizes[0]; i++) {
        fresh();
        install(image_a, 5000);
        make_image(image_b, sizes[i], 2);
        update_init(&u, &dev);
        CHECK_EQ_I64(send_image(&u, image_b, sizes[i]), PS_LINK_UPDATE_OK);
        CHECK(u.complete);
        CHECK(starts(image_b, sizes[i]));
        CHECK_EQ_I64(sim.broken, 0);
    }
}

/* Updates go to the two slots in turn, and the one before stays. */
static void test_turns(void)
{
    update u;
    fresh();
    install(image_a, 5000);
    for (unsigned n = 0; n < 5; n++) {
        slot_info s;
        make_image(image_b, 6000, 10 + n);
        update_init(&u, &dev);
        CHECK_EQ_I64(send_image(&u, image_b, 6000), PS_LINK_UPDATE_OK);
        CHECK_EQ_I64(u.slot, n % 2 ? 0 : 1);
        CHECK(starts(image_b, 6000));
        CHECK(slot_confirm(&dev, u.slot));
        slot_read(&dev, u.slot, &s);
        CHECK(s.confirmed);
        CHECK_EQ_I64(s.number, n + 2);
    }
}

/* The power fails in write number `cut` of an update; then the panel starts
 * the old image, or the new one if its record was already whole, and the next
 * update works. */
static void test_cut_in_every_write(void)
{
    const uint32_t size = 3 * FLASH_SECTOR + 700;
    static uint8_t before[FLASH_BYTES];
    update u;
    make_image(image_a, 9000, 3);
    make_image(image_b, size, 4);
    make_image(image_c, size, 5);
    for (int rounds = 0; rounds < 2; rounds++) {
        fresh();
        install(image_a, 9000);
        if (rounds == 1) { /* the target holds an older image */
            update_init(&u, &dev);
            CHECK_EQ_I64(send_image(&u, image_c, size), PS_LINK_UPDATE_OK);
            CHECK(slot_confirm(&dev, 1));
            update_init(&u, &dev);
            CHECK_EQ_I64(send_image(&u, image_a, 9000), PS_LINK_UPDATE_OK);
            CHECK(slot_confirm(&dev, 0));
        }
        memcpy(before, sim.cell, sizeof before);
        unsigned long start = sim.writes, all, old = 0, new = 0;
        update_init(&u, &dev);
        CHECK_EQ_I64(send_image(&u, image_b, size), PS_LINK_UPDATE_OK);
        all = sim.writes - start;
        CHECK_EQ_I64(all, 1 + 4 + (size + 255) / 256 + 1);
        for (unsigned long cut = 1; cut <= all; cut++) {
            for (int kind = 0; kind < SIM_CUTS; kind++) {
                memcpy(sim.cell, before, sizeof before);
                sim.writes = 0;
                sim.cut_at = cut;
                sim.cut_kind = kind;
                update_init(&u, &dev);
                CHECK(send_image(&u, image_b, size) != PS_LINK_UPDATE_OK);
                CHECK(sim.off);
                sim_power_on(&sim);
                bool is_old = starts(image_a, 9000);
                bool is_new = !is_old && starts(image_b, size);
                CHECK(is_old || is_new);
                old += is_old;
                new += is_new;
                update_init(&u, &dev);
                CHECK_EQ_I64(send_image(&u, image_c, size),
                             PS_LINK_UPDATE_OK);
                CHECK(starts(image_c, size));
            }
        }
        /* Only the last write makes it new, once the record's 28 bytes are
         * through. */
        CHECK_EQ_I64(new, 2);
        CHECK_EQ_I64(old, SIM_CUTS * all - 2);
        CHECK_EQ_I64(sim.broken, 0);
    }
}

static void test_refused(void)
{
    update u;
    const uint32_t size = 6000;
    make_image(image_a, 5000, 6);
    make_image(image_b, size, 7);
    uint32_t crc = ps_link_crc32(0, image_b, size);
    fresh();
    install(image_a, 5000);
    unsigned long writes = sim.writes;

    /* another board, or a size that cannot be: nothing is touched */
    update_init(&u, &dev);
    CHECK_EQ_I64(send_begin(&u, size, crc, 2).code, PS_LINK_UPDATE_BAD_BOARD);
    CHECK_EQ_I64(send_block(&u, image_b, 0, 60).code,
                 PS_LINK_UPDATE_NOT_STARTED);
    CHECK_EQ_I64(send_end(&u).code, PS_LINK_UPDATE_NOT_STARTED);
    CHECK_EQ_I64(send_begin(&u, LARGEST + 1, crc, 1).code,
                 PS_LINK_UPDATE_BAD_SIZE);
    CHECK_EQ_I64(send_begin(&u, PS_LINK_IMAGE_MAX, crc, 1).code,
                 PS_LINK_UPDATE_BAD_SIZE);
    CHECK_EQ_I64(send_begin(&u, 7, crc, 1).code, PS_LINK_UPDATE_BAD_SIZE);
    CHECK_EQ_I64(sim.writes, writes);

    /* more bytes than announced */
    CHECK_EQ_I64(send_begin(&u, 100, crc, 1).code, PS_LINK_UPDATE_OK);
    CHECK_EQ_I64(send_block(&u, image_b, 0, 60).code, PS_LINK_UPDATE_OK);
    CHECK_EQ_I64(send_block(&u, image_b, 60, 60).code,
                 PS_LINK_UPDATE_BAD_SIZE);
    CHECK_EQ_I64(send_end(&u).code, PS_LINK_UPDATE_NOT_STARTED);
    CHECK(starts(image_a, 5000));

    /* a wrong CRC, found at the end */
    CHECK_EQ_I64(send_begin(&u, size, crc ^ 1, 1).code, PS_LINK_UPDATE_OK);
    for (uint32_t at = 0; at < size; at += 60) {
        send_block(&u, image_b, at, 60);
    }
    CHECK_EQ_I64(send_end(&u).code, PS_LINK_UPDATE_BAD_CRC);
    CHECK(!u.complete);
    CHECK(starts(image_a, 5000));

    /* a file that is no panel program, although the message says so */
    static const uint32_t bad[][2] = {{0x20082000u, 0x10000101u},
                                      {0x20082000u, 0x20000100u},
                                      {0x20082000u, 0x20002001u},
                                      {0x20082004u, 0x20000101u},
                                      {0x08001000u, 0x20000101u},
                                      {0x20001002u, 0x20000101u}};
    for (size_t i = 0; i < sizeof bad / sizeof bad[0]; i++) {
        memcpy(image_c, image_b, size);
        memcpy(image_c, bad[i], 8);
        CHECK_EQ_I64(send_image(&u, image_c, size), PS_LINK_UPDATE_BAD_BOARD);
        CHECK(starts(image_a, 5000));
    }
}

static void test_blocks_out_of_turn(void)
{
    update u;
    ps_msg_update_status r;
    fresh();
    install(image_a, 5000);
    update_init(&u, &dev);
    uint32_t crc = ps_link_crc32(0, image_b, 6000);
    send_begin(&u, 6000, crc, 1);
    r = send_block(&u, image_b, 60, 60); /* the first is missing */
    CHECK(r.code == PS_LINK_UPDATE_BAD_OFFSET && r.offset == 0);
    for (uint32_t at = 0; at < 6000; at += 60) {
        r = send_block(&u, image_b, at, 60);
        CHECK(r.code == PS_LINK_UPDATE_OK && r.offset == at + 60);
        r = send_block(&u, image_b, at, 60); /* again */
        CHECK(r.code == PS_LINK_UPDATE_OK && r.offset == at + 60);
        if (at >= 60) {
            r = send_block(&u, image_b, at - 60, 60); /* an old one */
            CHECK(r.code == PS_LINK_UPDATE_BAD_OFFSET && r.offset == at + 60);
            r = send_block(&u, image_b, at + 30, 60 - (at + 30 + 60 > 6000) * 30);
            CHECK(r.offset == at + 60);
        }
        if (at + 120 < 6000) {
            r = send_block(&u, image_b, at + 120, 60); /* one left out */
            CHECK(r.code == PS_LINK_UPDATE_BAD_OFFSET && r.offset == at + 60);
            r = send_end(&u); /* too early */
            CHECK(r.code == PS_LINK_UPDATE_BAD_OFFSET && r.offset == at + 60);
        }
    }
    CHECK_EQ_I64(send_end(&u).code, PS_LINK_UPDATE_OK);
    CHECK_EQ_I64(send_end(&u).code, PS_LINK_UPDATE_OK); /* asked again */
    CHECK(starts(image_b, 6000));
    CHECK_EQ_I64(sim.broken, 0);

    /* a second BEGIN in the middle starts over */
    send_begin(&u, 6000, crc, 1);
    send_block(&u, image_b, 0, 60);
    CHECK_EQ_I64(send_image(&u, image_b, 6000), PS_LINK_UPDATE_OK);
}

/* Each flash write in turn reports a fault. */
static void test_flash_faults(void)
{
    update u;
    for (unsigned long fault = 1; fault <= 1 + 2 + 24 + 1; fault++) {
        fresh();
        install(image_a, 5000);
        sim.fail_at = sim.writes + fault;
        update_init(&u, &dev);
        CHECK_EQ_I64(send_image(&u, image_b, 6000),
                     PS_LINK_UPDATE_FLASH_ERROR);
        CHECK(!u.complete);
        CHECK(starts(image_a, 5000));
        CHECK_EQ_I64(send_image(&u, image_b, 6000), PS_LINK_UPDATE_OK);
        CHECK(starts(image_b, 6000));
    }
}

static void test_roll_back(void)
{
    update u;
    fresh();
    install(image_a, 5000);
    update_init(&u, &dev);
    send_image(&u, image_b, 6000);
    for (int i = 0; i < SLOT_TRIES; i++) {
        CHECK(starts(image_b, 6000)); /* and never says that it works */
    }
    for (int i = 0; i < 3; i++) {
        CHECK(starts(image_a, 5000));
    }
    /* the next update takes the place of the bad one */
    make_image(image_c, 7000, 8);
    update_init(&u, &dev);
    CHECK_EQ_I64(send_image(&u, image_c, 7000), PS_LINK_UPDATE_OK);
    CHECK_EQ_I64(u.slot, 1);
    CHECK(starts(image_c, 7000));
    CHECK(slot_confirm(&dev, 1));
    for (int i = 0; i < 2 * SLOT_TRIES; i++) {
        CHECK(starts(image_c, 7000));
    }
    /* a new image that is not confirmed yet is no reason to give up the
     * confirmed one: the next update replaces the new one */
    update_init(&u, &dev);
    send_image(&u, image_b, 6000);
    CHECK_EQ_I64(u.slot, 0);
    update_init(&u, &dev);
    send_image(&u, image_a, 5000);
    CHECK_EQ_I64(u.slot, 0);
    for (int i = 0; i < SLOT_TRIES; i++) {
        CHECK(starts(image_a, 5000));
    }
    CHECK(starts(image_c, 7000));
}

/* The power fails while a start or the confirmation is marked. */
static void test_cut_in_marks(void)
{
    update u;
    for (int kind = 0; kind < SIM_CUTS; kind++) {
        for (int at = 0; at <= SLOT_TRIES; at++) {
            fresh();
            install(image_a, 5000);
            update_init(&u, &dev);
            send_image(&u, image_b, 6000);
            for (int i = 0; i < at; i++) {
                CHECK(starts(image_b, 6000));
            }
            sim.cut_at = sim.writes + 1;
            sim.cut_kind = kind;
            if (at < SLOT_TRIES) {
                slot_choose(&dev, ram);
            } else {
                slot_confirm(&dev, 1);
            }
            CHECK(sim.off);
            sim_power_on(&sim);
            int more = 0;
            while (more < 10 && starts(image_b, 6000)) {
                more++;
            }
            if (at < SLOT_TRIES) { /* never more starts than allowed */
                CHECK(more == SLOT_TRIES - at || more == SLOT_TRIES - at - 1);
            } else { /* confirmed or not, nothing between */
                CHECK(more == 0 || more == 10);
            }
            CHECK(more == 10 || starts(image_a, 5000));
        }
    }
    CHECK_EQ_I64(sim.broken, 0);
}

/* Bits that turn over in a stored image: the other one starts. */
static void test_damaged_image(void)
{
    update u;
    fresh();
    install(image_a, 5000);
    update_init(&u, &dev);
    send_image(&u, image_b, 6000);
    slot_confirm(&dev, 1);
    for (uint32_t at = 0; at < 6000; at += 37) {
        uint8_t *cell = sim.cell + FLASH_SLOT_AT(1) + SLOT_IMAGE_AT + at;
        *cell ^= 0x10;
        CHECK(starts(image_a, 5000));
        *cell ^= 0x10;
    }
    for (uint32_t bit = 0; bit < SLOT_HEADER_BYTES * 8; bit++) {
        sim.cell[FLASH_SLOT_AT(1) + bit / 8] ^= (uint8_t)(1u << bit % 8);
        CHECK(starts(image_a, 5000));
        sim.cell[FLASH_SLOT_AT(1) + bit / 8] ^= (uint8_t)(1u << bit % 8);
    }
    CHECK(starts(image_b, 6000));
    /* and an update then keeps the one that is whole */
    sim.cell[FLASH_SLOT_AT(1) + SLOT_IMAGE_AT + 99] ^= 1;
    CHECK_EQ_I64(slot_for_update(&dev), 1);
}

/* The only image starts for ever, even if nobody ever confirms it. */
static void test_only_image(void)
{
    update u;
    fresh();
    update_init(&u, &dev);
    CHECK_EQ_I64(send_image(&u, image_b, 6000), PS_LINK_UPDATE_OK);
    for (int i = 0; i < 10; i++) {
        CHECK(starts(image_b, 6000));
    }
}

/* ---- over a bad line --------------------------------------------------- */

typedef struct {
    ps_link_rx rx;
    uint8_t seq;
    unsigned bad; /* one frame in this many is lost or damaged; 0 none */
    uint32_t dice;
} main_board;

static unsigned roll(main_board *m, unsigned sides)
{
    m->dice = m->dice * 1664525u + 1013904223u;
    return (m->dice >> 16) % sides;
}

/* A frame on its way: whole, lost, damaged, or twice. */
static int spoil(main_board *m, uint8_t *frame, size_t n)
{
    if (m->bad == 0 || roll(m, m->bad) != 0) {
        return 1;
    }
    switch (roll(m, 3)) {
    case 0:
        return 0;
    case 1:
        frame[roll(m, (unsigned)n)] ^= (uint8_t)(1u << roll(m, 8));
        return 1;
    default:
        return 2;
    }
}

static void to_panel(main_board *m, boot_link *b, uint8_t type,
                     const uint8_t *payload, size_t len)
{
    uint8_t frame[PS_LINK_FRAME_MAX];
    size_t n = ps_link_encode(frame, sizeof frame, type, m->seq++, payload,
                              len);
    for (int copies = spoil(m, frame, n); copies > 0; copies--) {
        for (size_t i = 0; i < n; i++) {
            boot_link_receive(b, frame[i]);
        }
    }
}

/* Waits up to a second for an answer that counts, as messages.md says. */
static bool answer(main_board *m, boot_link *b, uint32_t *now, uint8_t type,
                   uint32_t end, ps_msg_update_status *s)
{
    for (int ms = 0; ms < 1000; ms++, ++*now) {
        uint8_t out[PS_LINK_FRAME_MAX + 1];
        size_t n = boot_link_send(b, *now, out);
        for (int copies = n ? spoil(m, out, n) : 0; copies > 0; copies--) {
            for (size_t i = 0; i < n; i++) {
                ps_link_msg msg;
                if (ps_link_feed(&m->rx, out[i], &msg) &&
                    ps_link_unpack_update_status(&msg, s) == PS_LINK_OK &&
                    s->request == type &&
                    (s->code != PS_LINK_UPDATE_OK ||
                     type != PS_LINK_UPDATE_BLOCK || s->offset == end)) {
                    return true;
                }
            }
        }
    }
    return false;
}

/* One attempt by the main board, following its rules. */
static bool attempt(main_board *m, boot_link *b, uint32_t *now,
                    const uint8_t *image, uint32_t size)
{
    uint8_t p[PS_LINK_PAYLOAD_MAX];
    ps_msg_update_status s;
    ps_msg_update_begin begin = {size, ps_link_crc32(0, image, size), 1};
    size_t len = ps_link_pack_update_begin(p, &begin);
    int tries = 0;
    do {
        if (++tries > 5) {
            return false;
        }
        to_panel(m, b, PS_LINK_UPDATE_BEGIN, p, len);
    } while (!answer(m, b, now, PS_LINK_UPDATE_BEGIN, 0, &s));
    if (s.code != PS_LINK_UPDATE_OK) {
        return false;
    }
    tries = 0;
    for (uint32_t at = 0; at < size;) {
        ps_msg_update_block k = {.offset = at};
        k.len = (uint8_t)(size - at < 60 ? size - at : 60);
        memcpy(k.data, image + at, k.len);
        len = ps_link_pack_update_block(p, &k);
        if (++tries > 5) {
            return false;
        }
        to_panel(m, b, PS_LINK_UPDATE_BLOCK, p, len);
        if (!answer(m, b, now, PS_LINK_UPDATE_BLOCK, at + k.len, &s)) {
            continue;
        }
        if (s.code == PS_LINK_UPDATE_OK) {
            at += k.len;
            tries = 0;
        } else if (s.code == PS_LINK_UPDATE_BAD_OFFSET) {
            at = s.offset;
        } else {
            return false;
        }
    }
    for (tries = 0; tries < 5; tries++) {
        to_panel(m, b, PS_LINK_UPDATE_END, NULL, 0);
        if (answer(m, b, now, PS_LINK_UPDATE_END, 0, &s)) {
            return s.code == PS_LINK_UPDATE_OK;
        }
        if (boot_link_done(b)) {
            return true; /* it has restarted and says HELLO with role 1 */
        }
    }
    return false;
}

static void test_over_the_link(void)
{
    static const unsigned bads[] = {0, 40, 10};
    make_image(image_a, 5000, 11);
    make_image(image_b, 40000, 12);
    for (int k = 0; k < 3; k++) {
        for (uint32_t seed = 1; seed <= (k ? 12u : 1u); seed++) {
            main_board m = {.bad = bads[k], .dice = seed};
            boot_link b;
            uint32_t now = 0;
            fresh();
            install(image_a, 5000);
            boot_link_init(&b, &dev, 0, 1);
            bool good = false;
            for (int i = 0; i < 3 && !good; i++) {
                good = attempt(&m, &b, &now, image_b, 40000);
            }
            CHECK(good);
            CHECK(boot_link_done(&b));
            CHECK(starts(image_b, 40000));
        }
    }
    CHECK_EQ_I64(sim.broken, 0);
}

/* A main board can hold the panel in its bootloader. */
static void test_asked_to_stay(void)
{
    boot_link b;
    main_board m = {0};
    uint8_t p[PS_LINK_PAYLOAD_MAX];
    fresh();
    boot_link_init(&b, &dev, 0, 1);
    to_panel(&m, &b, PS_LINK_UPDATE_END, NULL, 0);
    CHECK(!b.asked);
    to_panel(&m, &b, PS_LINK_ENTER_BOOTLOADER, p,
             ps_link_pack_enter_bootloader(p));
    CHECK(b.asked);
}

/* What else the main board sends does not touch the answer that waits to
 * leave: every other type, also an unknown one or one with a bad length. */
static void test_answer_outlives_other_messages(void)
{
    const ps_msg_update_begin begin = {5000, 0, PS_LINK_BOARD_PANEL};
    int lost = 0;
    for (int type = 0; type < 256; type++) {
        if (type >= PS_LINK_UPDATE_BEGIN && type <= PS_LINK_UPDATE_END) {
            continue;
        }
        boot_link b;
        main_board m = {0};
        uint8_t p[PS_LINK_PAYLOAD_MAX] = {0}, out[PS_LINK_FRAME_MAX + 1];
        uint32_t now = 0;
        ps_msg_update_status s = {0};
        fresh();
        boot_link_init(&b, &dev, 0, 1);
        CHECK(boot_link_send(&b, now, out) > 0); /* its first HELLO */
        to_panel(&m, &b, PS_LINK_UPDATE_BEGIN, p,
                 ps_link_pack_update_begin(p, &begin));
        to_panel(&m, &b, (uint8_t)type, p, 1);
        lost += !answer(&m, &b, &now, PS_LINK_UPDATE_BEGIN, 0, &s) ||
                s.code != PS_LINK_UPDATE_OK;
    }
    CHECK_EQ_I64(lost, 0);
}

/* HELLO with role 2, the question until it is answered, and answers. */
static void test_hello(void)
{
    boot_link b;
    ps_link_rx rx = {0};
    ps_link_msg msg;
    main_board m = {0};
    fresh();
    boot_link_init(&b, &dev, 3, 7);
    int asks = 0, answers = 0, beats = 0;
    for (uint32_t now = 0; now < 2000; now++) {
        uint8_t out[PS_LINK_FRAME_MAX + 1], p[PS_LINK_PAYLOAD_MAX];
        if (now == 1000) {
            ps_msg_hello h = {PS_LINK_VERSION, PS_LINK_MAIN, 1, 0,
                              PS_LINK_HELLO_ASK};
            size_t len = ps_link_pack_hello(p, &h);
            to_panel(&m, &b, PS_LINK_HELLO, p, len);
            h.kind = PS_LINK_HELLO_ANSWER;
            len = ps_link_pack_hello(p, &h);
            to_panel(&m, &b, PS_LINK_HELLO, p, len);
        }
        size_t n = boot_link_send(&b, now, out);
        for (size_t i = 0; i < n; i++) {
            ps_msg_hello h;
            if (ps_link_feed(&rx, out[i], &msg)) {
                CHECK(ps_link_unpack_hello(&msg, &h) == PS_LINK_OK);
                CHECK(h.role == PS_LINK_PANEL_BOOT && h.fw_major == 3 &&
                      h.fw_minor == 7);
                asks += h.kind == PS_LINK_HELLO_ASK;
                answers += h.kind == PS_LINK_HELLO_ANSWER;
                beats += h.kind == PS_LINK_HELLO_HEARTBEAT;
            }
        }
    }
    CHECK_EQ_I64(asks, 5);
    CHECK_EQ_I64(answers, 1);
    CHECK(beats >= 4);
}

/* Any bytes at all: nothing outside the slots is written, and the old image
 * still starts. */
static void test_noise(void)
{
    boot_link b;
    fresh();
    install(image_a, 5000);
    boot_link_init(&b, &dev, 0, 1);
    srand(5);
    for (int i = 0; i < 300000; i++) {
        uint8_t out[PS_LINK_FRAME_MAX + 1];
        boot_link_receive(&b, (uint8_t)(rand() >> 3));
        if (i % 50 == 0) {
            boot_link_send(&b, (uint32_t)i / 50, out);
        }
    }
    CHECK(!boot_link_done(&b));
    CHECK(starts(image_a, 5000));
    CHECK_EQ_I64(sim.broken, 0);
}

int main(void)
{
    test_record();
    test_nothing_to_start();
    test_sizes();
    test_turns();
    test_cut_in_every_write();
    test_refused();
    test_blocks_out_of_turn();
    test_flash_faults();
    test_roll_back();
    test_cut_in_marks();
    test_damaged_image();
    test_only_image();
    test_over_the_link();
    test_asked_to_stay();
    test_answer_outlives_other_messages();
    test_hello();
    test_noise();
    return TEST_RESULT();
}
