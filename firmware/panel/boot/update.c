#include "update.h"

#include <string.h>

void update_init(update *u, const flash_dev *f)
{
    memset(u, 0, sizeof *u);
    u->f = f;
}

static uint32_t image_at(const update *u)
{
    return FLASH_SLOT_AT(u->slot) + SLOT_IMAGE_AT;
}

/* Writes a page and reads it back. */
static bool write_page(const update *u, uint32_t at, const uint8_t *page)
{
    uint8_t back[FLASH_PAGE];
    if (!u->f->program(u->f->ctx, at, page)) {
        return false;
    }
    u->f->read(u->f->ctx, at, back, sizeof back);
    return memcmp(page, back, sizeof back) == 0;
}

/* Writes the page that holds the image byte before `end`; the first page of a
 * sector erases it. */
static bool flush(update *u, uint32_t end)
{
    uint32_t start = (end - 1) / FLASH_PAGE * FLASH_PAGE;
    uint32_t at = image_at(u) + start;
    memset(u->page + (end - start), 0xFF, FLASH_PAGE - (end - start));
    if (start % FLASH_SECTOR == 0 && !u->f->erase(u->f->ctx, at)) {
        return false;
    }
    return write_page(u, at, u->page);
}

static uint8_t begin(update *u, const ps_msg_update_begin *m)
{
    u->open = false;
    u->complete = false;
    u->next = 0;
    if (m->board_id != PS_LINK_BOARD_PANEL) {
        return PS_LINK_UPDATE_BAD_BOARD;
    }
    if (m->size < 8 || m->size > SLOT_IMAGE_MAX) {
        return PS_LINK_UPDATE_BAD_SIZE;
    }
    slot_info kept;
    u->slot = slot_for_update(u->f);
    slot_read(u->f, 1 - u->slot, &kept);
    u->number = kept.valid ? kept.number + 1 : 1;
    u->size = m->size;
    u->crc32 = m->crc32;
    if (!u->f->erase(u->f->ctx, FLASH_SLOT_AT(u->slot))) {
        return PS_LINK_UPDATE_FLASH_ERROR;
    }
    u->open = true;
    return PS_LINK_UPDATE_OK;
}

static uint8_t block(update *u, const ps_msg_update_block *m)
{
    if (!u->open) {
        return PS_LINK_UPDATE_NOT_STARTED;
    }
    uint32_t end = m->offset + m->len;
    if (end > u->size) {
        u->open = false;
        return PS_LINK_UPDATE_BAD_SIZE;
    }
    if (end == u->next) { /* the last one again: its answer was lost */
        return PS_LINK_UPDATE_OK;
    }
    if (m->offset != u->next) {
        return PS_LINK_UPDATE_BAD_OFFSET;
    }
    for (int i = 0; i < m->len; i++) {
        u->page[u->next % FLASH_PAGE] = m->data[i];
        u->next++;
        if (u->next % FLASH_PAGE == 0 && !flush(u, u->next)) {
            u->open = false;
            return PS_LINK_UPDATE_FLASH_ERROR;
        }
    }
    return PS_LINK_UPDATE_OK;
}

static uint8_t end(update *u)
{
    if (u->complete) {
        return PS_LINK_UPDATE_OK;
    }
    if (!u->open) {
        return PS_LINK_UPDATE_NOT_STARTED;
    }
    if (u->next != u->size) {
        return PS_LINK_UPDATE_BAD_OFFSET;
    }
    u->open = false;
    if (u->size % FLASH_PAGE != 0 && !flush(u, u->size)) {
        return PS_LINK_UPDATE_FLASH_ERROR;
    }
    uint8_t b[FLASH_PAGE], first[8];
    uint32_t crc = 0;
    for (uint32_t at = 0; at < u->size; at += sizeof b) {
        uint32_t n = u->size - at < sizeof b ? u->size - at : sizeof b;
        u->f->read(u->f->ctx, image_at(u) + at, b, n);
        if (at == 0) {
            memcpy(first, b, sizeof first);
        }
        crc = ps_link_crc32(crc, b, n);
    }
    if (crc != u->crc32) {
        return PS_LINK_UPDATE_BAD_CRC;
    }
    if (!slot_starts_well(first, u->size)) { /* not a panel image */
        return PS_LINK_UPDATE_BAD_BOARD;
    }
    slot_header(b, u->size, u->crc32, u->number);
    if (!write_page(u, FLASH_SLOT_AT(u->slot), b)) {
        return PS_LINK_UPDATE_FLASH_ERROR;
    }
    u->complete = true;
    return PS_LINK_UPDATE_OK;
}

bool update_receive(update *u, const ps_link_msg *msg,
                    ps_msg_update_status *reply)
{
    ps_msg_update_begin b;
    ps_msg_update_block k;
    /* *reply may hold an answer that still waits to leave */
    ps_msg_update_status r = {.request = msg->type};
    if (ps_link_unpack_update_begin(msg, &b) == PS_LINK_OK) {
        r.code = begin(u, &b);
    } else if (ps_link_unpack_update_block(msg, &k) == PS_LINK_OK) {
        r.code = block(u, &k);
    } else if (ps_link_unpack_update_end(msg) == PS_LINK_OK) {
        r.code = end(u);
    } else {
        return false;
    }
    r.offset = u->next;
    *reply = r;
    return true;
}
