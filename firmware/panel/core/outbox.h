#ifndef PS_OUTBOX_H
#define PS_OUTBOX_H

/* A short list of messages waiting to be sent, first in, first out. Messages
 * can be found, replaced and removed while they wait. Portable. */

#include <stdbool.h>
#include <stdint.h>

#define OUTBOX_MAX 48
#define OUTBOX_DATA 3 /* the panel's own messages are this short */

typedef struct {
    uint8_t type, len;
    uint8_t data[OUTBOX_DATA];
} outbox_msg;

/* All zero is empty. */
typedef struct {
    outbox_msg msg[OUTBOX_MAX];
    int count;
} outbox;

/* False if it is full. */
bool outbox_put(outbox *o, const outbox_msg *m);

/* Takes the oldest. False if it is empty. */
bool outbox_take(outbox *o, outbox_msg *m);

/* The newest message of this type whose first byte is this; NULL if none. */
outbox_msg *outbox_find(outbox *o, uint8_t type, uint8_t first);

/* Removes every message of this type whose first byte is this. */
void outbox_remove(outbox *o, uint8_t type, uint8_t first);

/* Removes every message of this type. */
void outbox_remove_type(outbox *o, uint8_t type);

#endif
