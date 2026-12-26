#ifndef PS_HELLO_H
#define PS_HELLO_H

/* Sends the HELLOs of one end of the link: one every 200 ms, answers and
 * questions at once, a lone 0x00 before each question. Used by the application
 * and by the bootloader. Portable. */

#include "ps_link.h"

#define HELLO_EVERY_MS 200

typedef struct {
    ps_link_greet greet;
    uint8_t role, major, minor;
    bool answer, soon; /* to be sent without waiting for the 200 ms */
    uint32_t last_ms;
} hello;

/* role: ps_link_role. The first HELLO is due at once. */
void hello_init(hello *h, uint8_t role, uint8_t major, uint8_t minor);

/* Takes the other side's HELLO. True if it has just started: forget what is
 * remembered about it. */
bool hello_receive(hello *h, const ps_msg_hello *m);

/* Writes a HELLO that is due and returns its length on the wire, else 0. out
 * holds PS_LINK_FRAME_MAX + 1 bytes; *seq counts the frames sent. */
size_t hello_send(hello *h, uint32_t now_ms, uint8_t *seq, uint8_t *out);

#endif
