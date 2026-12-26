#include "outbox.h"

#include <string.h>

bool outbox_put(outbox *o, const outbox_msg *m)
{
    if (o->count == OUTBOX_MAX) {
        return false;
    }
    o->msg[o->count++] = *m;
    return true;
}

static void drop(outbox *o, int i)
{
    o->count--;
    memmove(&o->msg[i], &o->msg[i + 1],
            (size_t)(o->count - i) * sizeof o->msg[0]);
}

bool outbox_take(outbox *o, outbox_msg *m)
{
    if (o->count == 0) {
        return false;
    }
    *m = o->msg[0];
    drop(o, 0);
    return true;
}

outbox_msg *outbox_find(outbox *o, uint8_t type, uint8_t first)
{
    for (int i = o->count - 1; i >= 0; i--) {
        if (o->msg[i].type == type && o->msg[i].data[0] == first) {
            return &o->msg[i];
        }
    }
    return NULL;
}

void outbox_remove(outbox *o, uint8_t type, uint8_t first)
{
    for (int i = o->count - 1; i >= 0; i--) {
        if (o->msg[i].type == type && o->msg[i].data[0] == first) {
            drop(o, i);
        }
    }
}

void outbox_remove_type(outbox *o, uint8_t type)
{
    for (int i = o->count - 1; i >= 0; i--) {
        if (o->msg[i].type == type) {
            drop(o, i);
        }
    }
}
