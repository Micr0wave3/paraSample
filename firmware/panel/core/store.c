#include "store.h"

#include <string.h>

#include "bytes.h"

#define MAGIC 0x4C414350u /* "PCAL" */
#define CAL_AT 8          /* after magic and counter */
#define CRC_AT (CAL_AT + PADS_CAL_BYTES)
#define COPY_AT(i) (FLASH_STORE_AT + (uint32_t)(i) * FLASH_SECTOR)

_Static_assert(CRC_AT + 4 <= FLASH_PAGE, "a copy fits one page");

typedef struct {
    bool whole;
    uint32_t count;
    pad_cal cal[PADS_COUNT];
} copy;

static void read_copy(const flash_dev *f, int i, copy *c)
{
    uint8_t b[CRC_AT + 4];
    f->read(f->ctx, COPY_AT(i), b, sizeof b);
    c->count = get_u32(b + 4);
    c->whole = get_u32(b) == MAGIC &&
               get_u32(b + CRC_AT) == ps_link_crc32(0, b, CRC_AT) &&
               pads_cal_load(c->cal, b + CAL_AT);
}

/* The newest whole copy, or -1. */
static int newest(const flash_dev *f, copy *c)
{
    copy other;
    read_copy(f, 0, c);
    read_copy(f, 1, &other);
    if (other.whole &&
        (!c->whole || (int32_t)(other.count - c->count) > 0)) {
        *c = other;
        return 1;
    }
    return c->whole ? 0 : -1;
}

bool store_load(const flash_dev *f, pad_cal cal[PADS_COUNT])
{
    copy c;
    if (newest(f, &c) < 0) {
        pads_cal_defaults(cal);
        return false;
    }
    memcpy(cal, c.cal, sizeof c.cal);
    return true;
}

bool store_save(const flash_dev *f, const pad_cal cal[PADS_COUNT])
{
    copy c;
    int now = newest(f, &c);
    uint32_t at = COPY_AT(now == 0 ? 1 : 0);
    uint8_t page[FLASH_PAGE], back[FLASH_PAGE];
    memset(page, 0xFF, sizeof page);
    put_u32(page, MAGIC);
    put_u32(page + 4, now < 0 ? 1 : c.count + 1);
    pads_cal_save(page + CAL_AT, cal);
    put_u32(page + CRC_AT, ps_link_crc32(0, page, CRC_AT));
    if (!f->erase(f->ctx, at) || !f->program(f->ctx, at, page)) {
        return false;
    }
    f->read(f->ctx, at, back, sizeof back);
    return memcmp(page, back, sizeof page) == 0;
}
