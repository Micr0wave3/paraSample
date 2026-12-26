#ifndef PS_BOOT_LINK_H
#define PS_BOOT_LINK_H

/* The bootloader's end of the board link: HELLO with role 2 and the update.
 * Portable: bytes in, frames out. NOT PROVEN ON HARDWARE. */

#include "hello.h"
#include "update.h"

typedef struct {
    ps_link_rx rx;
    hello hello;
    update update;
    ps_msg_update_status status;
    bool status_due;
    bool asked; /* ENTER_BOOTLOADER has arrived */
    uint8_t seq;
} boot_link;

void boot_link_init(boot_link *b, const flash_dev *f, uint8_t major,
                    uint8_t minor);

/* Takes one received byte. It may erase and write flash before it returns. */
void boot_link_receive(boot_link *b, uint8_t byte);

/* The next frame, once the one before has left; 0 if there is none. out holds
 * PS_LINK_FRAME_MAX + 1 bytes. */
size_t boot_link_send(boot_link *b, uint32_t now_ms, uint8_t *out);

/* The new image is in place and the main board has been told: restart as soon
 * as the last frame has left. */
bool boot_link_done(const boot_link *b);

#endif
