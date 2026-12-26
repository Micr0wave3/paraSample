#include <stddef.h>

#include "fx_util.h"

/* Ids follow this order. New effects go at the end of their group or of the
 * list; projects store ids, so an order once released must not change. */
static const ps_fx_desc *const effects[] = {
    &ps_fx_filter_drive,
    &ps_fx_morph_filter,
    &ps_fx_isolator,
    &ps_fx_eq3,
    &ps_fx_wah,
};

#define COUNT ((int)(sizeof effects / sizeof effects[0]))

_Static_assert(sizeof effects / sizeof effects[0] <= PS_FX_MAX,
               "too many effects");

const ps_fx_desc *ps_fx_get(int id) {
    return id >= 0 && id < COUNT ? effects[id] : NULL;
}

int ps_fx_count(bool input) {
    int n = 0;
    for (int i = 0; i < COUNT; i++) {
        n += input ? effects[i]->input_ok : effects[i]->bus_ok;
    }
    return n;
}
