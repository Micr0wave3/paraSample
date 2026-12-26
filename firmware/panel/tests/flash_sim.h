#ifndef FLASH_SIM_H
#define FLASH_SIM_H

/* The flash chip on the PC. It keeps the rules of NOR flash: programming only
 * clears bits, a page does not cross its border, erasing takes a whole sector.
 * The power can fail during any one write, which is then done in part: a part
 * of the bytes or, for the byte on the border, a part of its bits. From then on
 * nothing is written until the test turns the power on again. */

#include <stdio.h>
#include <string.h>

#include "flash_dev.h"

#define SIM_CUTS 4 /* kinds of cut */

typedef struct {
    uint8_t cell[FLASH_BYTES];
    unsigned long writes; /* erases and programs so far */
    unsigned long cut_at; /* the power fails in this one, from 1; 0 never */
    int cut_kind;         /* what is done of it, see sim_done */
    unsigned long fail_at; /* this one reports a fault, and does nothing */
    bool off;
    int broken; /* rules broken */
    uint32_t low, high; /* the only area that may be written */
} flash_sim;

static inline void sim_flash_read(void *ctx, uint32_t at, void *to, uint32_t n)
{
    flash_sim *s = ctx;
    if (n > FLASH_BYTES || at > FLASH_BYTES - n) {
        s->broken++;
        return;
    }
    memcpy(to, s->cell + at, n);
}

static inline void sim_rule(flash_sim *s, bool kept, uint32_t at)
{
    if (!kept) {
        fprintf(stderr, "flash rule broken at %06x\n", (unsigned)at);
        s->broken++;
    }
}

/* How many bytes of a write get done; the length if the power stays. */
static inline uint32_t sim_done(flash_sim *s, uint32_t n)
{
    s->writes++;
    if (s->cut_at != s->writes) {
        return n;
    }
    const uint32_t part[SIM_CUTS] = {0, 10, n / 3, n - 1};
    return part[s->cut_kind];
}

static inline bool sim_flash_erase(void *ctx, uint32_t at)
{
    flash_sim *s = ctx;
    bool fine = at % FLASH_SECTOR == 0 && at >= s->low && at < s->high;
    sim_rule(s, fine, at);
    if (!fine) {
        return false;
    }
    if (s->off) {
        return false;
    }
    if (s->fail_at == s->writes + 1) {
        s->writes++;
        return false;
    }
    uint32_t done = sim_done(s, FLASH_SECTOR);
    memset(s->cell + at, 0xFF, done);
    if (s->cut_at == s->writes) {
        s->cell[at + done] |= 0x5A;
        s->off = true;
        return false;
    }
    return true;
}

static inline bool sim_flash_program(void *ctx, uint32_t at,
                              const uint8_t page[FLASH_PAGE])
{
    flash_sim *s = ctx;
    bool fine = at % FLASH_PAGE == 0 && at >= s->low && at < s->high;
    sim_rule(s, fine, at);
    if (!fine) {
        return false;
    }
    if (s->off) {
        return false;
    }
    if (s->fail_at == s->writes + 1) {
        s->writes++;
        return false;
    }
    uint32_t done = sim_done(s, FLASH_PAGE);
    for (uint32_t i = 0; i < done; i++) {
        s->cell[at + i] &= page[i];
    }
    if (s->cut_at == s->writes) {
        s->cell[at + done] &= (uint8_t)(page[done] | 0x5A);
        s->off = true;
        return false;
    }
    return true;
}

static inline void sim_power_on(flash_sim *s)
{
    s->off = false;
    s->cut_at = 0;
}

static inline flash_dev sim_flash_dev(flash_sim *s)
{
    return (flash_dev){sim_flash_read, sim_flash_erase, sim_flash_program, s};
}

static inline void sim_flash_init(flash_sim *s, uint32_t low, uint32_t high)
{
    memset(s, 0, sizeof *s);
    memset(s->cell, 0xFF, sizeof s->cell);
    s->low = low;
    s->high = high;
}

#endif
