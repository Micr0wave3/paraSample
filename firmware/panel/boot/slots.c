#include "slots.h"

#include <string.h>

#include "bytes.h"
#include "ps_link.h"

#define TRIED_PAGE(n) (1u + (uint32_t)(n))
#define CONFIRMED_PAGE (1u + SLOT_TRIES)
#define CONFIRMED_WORD 0x4B4F4B4Fu /* "OKOK" */

void slot_header(uint8_t page[FLASH_PAGE], uint32_t size, uint32_t crc32,
                 uint32_t number)
{
    memset(page, 0xFF, FLASH_PAGE);
    put_u32(page, SLOT_MAGIC);
    put_u32(page + 4, SLOT_FORMAT);
    put_u32(page + 8, PS_LINK_BOARD_PANEL);
    put_u32(page + 12, size);
    put_u32(page + 16, crc32);
    put_u32(page + 20, number);
    put_u32(page + 24, ps_link_crc32(0, page, SLOT_HEADER_BYTES - 4));
}

static uint32_t page_at(int slot, uint32_t page)
{
    return FLASH_SLOT_AT(slot) + page * FLASH_PAGE;
}

void slot_read(const flash_dev *f, int slot, slot_info *out)
{
    uint8_t h[SLOT_HEADER_BYTES], mark[4];
    f->read(f->ctx, page_at(slot, 0), h, sizeof h);
    memset(out, 0, sizeof *out);
    out->size = get_u32(h + 12);
    out->crc32 = get_u32(h + 16);
    out->number = get_u32(h + 20);
    out->valid = get_u32(h) == SLOT_MAGIC &&
                 get_u32(h + 4) == SLOT_FORMAT &&
                 get_u32(h + 8) == PS_LINK_BOARD_PANEL &&
                 get_u32(h + 24) == ps_link_crc32(0, h, sizeof h - 4) &&
                 out->size > 0 && out->size <= SLOT_IMAGE_MAX;
    /* A mark that was cut off while it was written counts as a try, */
    for (int n = 0; n < SLOT_TRIES; n++) {
        f->read(f->ctx, page_at(slot, TRIED_PAGE(n)), mark, sizeof mark);
        out->tries += get_u32(mark) != 0xFFFFFFFFu;
    }
    /* but only a whole one confirms. */
    f->read(f->ctx, page_at(slot, CONFIRMED_PAGE), mark, sizeof mark);
    out->confirmed = get_u32(mark) == CONFIRMED_WORD;
}

/* Writes one mark and checks it. */
static bool write_mark(const flash_dev *f, int slot, uint32_t page,
                       uint32_t word)
{
    uint8_t b[FLASH_PAGE], back[4];
    memset(b, 0xFF, sizeof b);
    put_u32(b, word);
    if (!f->program(f->ctx, page_at(slot, page), b)) {
        return false;
    }
    f->read(f->ctx, page_at(slot, page), back, sizeof back);
    return get_u32(back) == word;
}

bool slot_confirm(const flash_dev *f, int slot)
{
    slot_info s;
    slot_read(f, slot, &s);
    return s.confirmed ||
           write_mark(f, slot, CONFIRMED_PAGE, CONFIRMED_WORD);
}

static bool in_ram(uint32_t address, uint32_t end)
{
    return address >= SLOT_RAM_BASE && address <= SLOT_RAM_BASE + end;
}

bool slot_starts_well(const uint8_t first[8], uint32_t size)
{
    uint32_t stack = get_u32(first), entry = get_u32(first + 4);
    return size >= 8 && in_ram(stack, 0x82000) && (stack & 3) == 0 &&
           in_ram(entry, size - 1) && (entry & 1) == 1;
}

/* The CRC-32 of the image in flash. */
static uint32_t image_crc(const flash_dev *f, int slot, uint32_t size)
{
    uint8_t b[FLASH_PAGE];
    uint32_t crc = 0;
    for (uint32_t at = 0; at < size; at += sizeof b) {
        uint32_t n = size - at < sizeof b ? size - at : sizeof b;
        f->read(f->ctx, FLASH_SLOT_AT(slot) + SLOT_IMAGE_AT + at, b, n);
        crc = ps_link_crc32(crc, b, n);
    }
    return crc;
}

static bool may_start(const slot_info *s)
{
    return s->confirmed || s->tries < SLOT_TRIES;
}

/* The slot to look at first: one that may still start before one that was
 * given up, then the newer one. */
static int first_choice(const slot_info s[SLOTS])
{
    if (s[0].valid != s[1].valid) {
        return s[1].valid;
    }
    if (may_start(&s[0]) != may_start(&s[1])) {
        return may_start(&s[1]);
    }
    return (int32_t)(s[1].number - s[0].number) > 0;
}

/* An image that was given up still starts if it is the only one: it may only
 * have lacked a main board to confirm it. */
int slot_choose(const flash_dev *f, uint8_t *ram)
{
    slot_info s[SLOTS];
    for (int i = 0; i < SLOTS; i++) {
        slot_read(f, i, &s[i]);
    }
    int first = first_choice(s);
    for (int k = 0; k < SLOTS; k++) {
        int i = k ? 1 - first : first;
        if (!s[i].valid) {
            continue;
        }
        f->read(f->ctx, FLASH_SLOT_AT(i) + SLOT_IMAGE_AT, ram, s[i].size);
        if (ps_link_crc32(0, ram, s[i].size) != s[i].crc32 ||
            !slot_starts_well(ram, s[i].size)) {
            continue;
        }
        if (!s[i].confirmed && s[i].tries < SLOT_TRIES) {
            /* The first blank page: a cut-off mark may have left a gap. */
            for (int n = 0; n < SLOT_TRIES; n++) {
                uint8_t mark[4];
                f->read(f->ctx, page_at(i, TRIED_PAGE(n)), mark, sizeof mark);
                if (get_u32(mark) == 0xFFFFFFFFu) {
                    write_mark(f, i, TRIED_PAGE(n), 0);
                    break;
                }
            }
        }
        return i;
    }
    return -1;
}

int slot_for_update(const flash_dev *f)
{
    slot_info s[SLOTS];
    bool whole[SLOTS];
    for (int i = 0; i < SLOTS; i++) {
        slot_read(f, i, &s[i]);
        whole[i] = s[i].valid && image_crc(f, i, s[i].size) == s[i].crc32;
    }
    /* Keep a whole one, rather a confirmed one, rather the newer one. */
    if (whole[0] != whole[1]) {
        return whole[0];
    }
    if (s[0].confirmed != s[1].confirmed) {
        return s[0].confirmed;
    }
    return (int32_t)(s[1].number - s[0].number) > 0 ? 0 : 1;
}
