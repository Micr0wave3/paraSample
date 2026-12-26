#include "power.h"

static int active_cc(uint16_t cc1_mv, uint16_t cc2_mv)
{
    int a = cc1_mv <= POWER_CC_MAX_MV ? cc1_mv : 0;
    int b = cc2_mv <= POWER_CC_MAX_MV ? cc2_mv : 0;
    return a > b ? a : b;
}

static uint8_t level_of(int mv)
{
    return mv >= POWER_3A_MV    ? PS_LINK_POWER_3A
           : mv >= POWER_1A5_MV ? PS_LINK_POWER_1A5
                                : PS_LINK_POWER_DEFAULT;
}

uint8_t power_level(uint16_t cc1_mv, uint16_t cc2_mv)
{
    return level_of(active_cc(cc1_mv, cc2_mv));
}

uint8_t power_update(power *p, uint16_t cc1_mv, uint16_t cc2_mv,
                     uint32_t now_ms)
{
    int mv = active_cc(cc1_mv, cc2_mv);
    uint8_t up = level_of(mv - POWER_HYSTERESIS_MV);
    uint8_t down = level_of(mv + POWER_HYSTERESIS_MV);
    uint8_t way = up > p->level ? 1 : down < p->level ? 2 : 0;
    uint8_t seen = way == 1 ? up : down;
    if (way != p->changing) {
        p->changing = way;
        p->next = seen;
        p->since_ms = now_ms;
    } else if (way == 1 ? seen < p->next : seen > p->next) {
        p->next = seen;
    }
    if (way != 0 && now_ms - p->since_ms >=
                        (way == 1 ? POWER_UP_MS : POWER_DOWN_MS)) {
        p->level = p->next;
        p->changing = 0;
    }
    return p->level;
}
