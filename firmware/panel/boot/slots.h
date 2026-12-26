#ifndef PS_SLOTS_H
#define PS_SLOTS_H

/* The two image slots, and which image starts.
 *
 * An image is a program that runs from RAM: the bootloader copies it to the
 * start of RAM, checks the CRC-32 of that copy and jumps to it. So the same
 * image fits either slot, what was checked is what runs, and no program runs
 * from flash while flash is written.
 *
 * A slot's first sector holds only its record, one page each:
 *   page 0      header, with its own CRC-32; written last, so a slot without
 *               a whole image has no valid header
 *   pages 1-3   "tried": the first page still blank is written before each
 *               start of an image that is not confirmed yet
 *   page 4      "confirmed": written by the application once it works
 * The image follows from the second sector on.
 *
 * A new image that is not confirmed within SLOT_TRIES starts is given up, and
 * the other slot starts again. An update never writes to the slot that would
 * then be needed. Portable. NOT PROVEN ON HARDWARE. */

#include "flash_dev.h"

#define SLOTS 2
#define SLOT_TRIES 3
#define SLOT_RAM_BASE 0x20000000u
#define SLOT_IMAGE_AT FLASH_SECTOR
/* What the bootloader can load: RAM below its own (hw/CMakeLists.txt). */
#define SLOT_IMAGE_MAX 0x70000u

_Static_assert(SLOT_IMAGE_AT + SLOT_IMAGE_MAX <= FLASH_SLOT_BYTES,
               "the largest image fits a slot");

#define SLOT_MAGIC 0x49535350u /* "PSSI" */
#define SLOT_FORMAT 1
#define SLOT_HEADER_BYTES 28

typedef struct {
    bool valid; /* the header is whole and for this board */
    uint32_t size, crc32;
    uint32_t number; /* counts up with every update */
    uint8_t tries;   /* starts so far without being confirmed */
    bool confirmed;
} slot_info;

/* What a page 0 looks like; also used by tools/panel_image.py. */
void slot_header(uint8_t page[FLASH_PAGE], uint32_t size, uint32_t crc32,
                 uint32_t number);

void slot_read(const flash_dev *f, int slot, slot_info *out);

/* Whether this can be the start of an image: its stack and its first
 * instruction lie in RAM. */
bool slot_starts_well(const uint8_t first[8], uint32_t size);

/* Picks the image to start and copies it to ram, which holds SLOT_IMAGE_MAX
 * bytes. Returns its slot, or -1 if there is no image that can run. */
int slot_choose(const flash_dev *f, uint8_t *ram);

/* The slot an update may overwrite. */
int slot_for_update(const flash_dev *f);

/* Called by the application when it is sure that it works. */
bool slot_confirm(const flash_dev *f, int slot);

#endif
