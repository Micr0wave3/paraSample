#ifndef PS_UPDATE_H
#define PS_UPDATE_H

/* Receives an image into the free slot; messages.md, "Firmware update".
 *
 * The slot's record is erased at UPDATE_BEGIN and written again only after the
 * whole image has been read back from flash with the right CRC-32. So whenever
 * the update breaks off, the slot holds no image and the other one starts.
 * Portable. NOT PROVEN ON HARDWARE. */

#include "ps_link.h"
#include "slots.h"

typedef struct {
    const flash_dev *f;
    bool open;     /* between a good BEGIN and the end or a failure */
    bool complete; /* the new image is in place: restart */
    int slot;
    uint32_t size, crc32, number;
    uint32_t next; /* image byte expected next */
    uint8_t page[FLASH_PAGE]; /* not yet written */
} update;

void update_init(update *u, const flash_dev *f);

/* Takes a message. True if *reply has to be sent; other messages than the
 * three of the update give none and leave *reply as it is. Every message is
 * answered after at most one erase and two programs. */
bool update_receive(update *u, const ps_link_msg *msg,
                    ps_msg_update_status *reply);

#endif
