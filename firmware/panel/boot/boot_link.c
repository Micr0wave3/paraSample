#include "boot_link.h"

#include <string.h>

void boot_link_init(boot_link *b, const flash_dev *f, uint8_t major,
                    uint8_t minor)
{
    memset(b, 0, sizeof *b);
    ps_link_rx_init(&b->rx);
    hello_init(&b->hello, PS_LINK_PANEL_BOOT, major, minor);
    update_init(&b->update, f);
}

void boot_link_receive(boot_link *b, uint8_t byte)
{
    ps_link_msg msg;
    if (!ps_link_feed(&b->rx, byte, &msg)) {
        return;
    }
    /* A main board of another protocol version can still update the panel:
     * the start of HELLO keeps its layout. */
    ps_msg_hello h;
    ps_link_status s = ps_link_unpack_hello(&msg, &h);
    if (s == PS_LINK_OK || s == PS_LINK_VERSION_MISMATCH) {
        if (h.role == PS_LINK_MAIN) {
            hello_receive(&b->hello, &h);
        }
    } else if (ps_link_unpack_enter_bootloader(&msg) == PS_LINK_OK) {
        b->asked = true;
    } else if (update_receive(&b->update, &msg, &b->status)) {
        b->status_due = true;
    }
}

size_t boot_link_send(boot_link *b, uint32_t now_ms, uint8_t *out)
{
    size_t n = hello_send(&b->hello, now_ms, &b->seq, out);
    if (n > 0 || !b->status_due) {
        return n;
    }
    uint8_t payload[PS_LINK_PAYLOAD_MAX];
    b->status_due = false;
    n = ps_link_pack_update_status(payload, &b->status);
    return ps_link_encode(out, PS_LINK_FRAME_MAX, PS_LINK_UPDATE_STATUS,
                          b->seq++, payload, n);
}

bool boot_link_done(const boot_link *b)
{
    return b->update.complete && !b->status_due;
}
