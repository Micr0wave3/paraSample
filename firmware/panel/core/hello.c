#include "hello.h"

#include <string.h>

void hello_init(hello *h, uint8_t role, uint8_t major, uint8_t minor)
{
    memset(h, 0, sizeof *h);
    ps_link_greet_init(&h->greet);
    h->role = role;
    h->major = major;
    h->minor = minor;
    h->soon = true;
}

bool hello_receive(hello *h, const ps_msg_hello *m)
{
    ps_link_greet_reply reply = ps_link_greet_receive(&h->greet, m);
    if (reply == PS_LINK_GREET_NOTHING) {
        return false;
    }
    h->answer = true;
    if (reply == PS_LINK_GREET_ANSWER_THEN_ASK) {
        h->soon = true;
    }
    return true;
}

size_t hello_send(hello *h, uint32_t now_ms, uint8_t *seq, uint8_t *out)
{
    ps_msg_hello m = {.protocol = PS_LINK_VERSION, .role = h->role,
                      .fw_major = h->major, .fw_minor = h->minor};
    size_t n = 0;
    if (h->answer) {
        h->answer = false;
        m.kind = PS_LINK_HELLO_ANSWER;
    } else if (h->soon || now_ms - h->last_ms >= HELLO_EVERY_MS) {
        h->soon = false;
        h->last_ms = now_ms;
        m.kind = (uint8_t)ps_link_greet_next(&h->greet);
        if (m.kind == PS_LINK_HELLO_ASK) {
            out[n++] = 0;
        }
    } else {
        return 0;
    }
    uint8_t payload[PS_LINK_PAYLOAD_MAX];
    size_t len = ps_link_pack_hello(payload, &m);
    return n + ps_link_encode(out + n, PS_LINK_FRAME_MAX, PS_LINK_HELLO,
                              (*seq)++, payload, len);
}
