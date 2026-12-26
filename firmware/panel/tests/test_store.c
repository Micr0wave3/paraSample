#include <string.h>

#include "flash_sim.h"
#include "store.h"
#include "test.h"

static flash_sim sim;

static void make_cal(pad_cal cal[PADS_COUNT], int n)
{
    pads_cal_defaults(cal);
    for (int i = 0; i < PADS_COUNT; i++) {
        cal[i].full = (uint16_t)(3000 * 16 + n * 16 + i);
    }
}

static bool same(const pad_cal *a, const pad_cal *b)
{
    for (int i = 0; i < PADS_COUNT; i++) {
        if (a[i].rest != b[i].rest || a[i].noise != b[i].noise ||
            a[i].full != b[i].full) {
            return false;
        }
    }
    return true;
}

static void fresh(void)
{
    sim_flash_init(&sim, FLASH_STORE_AT, FLASH_STORE_AT + 2 * FLASH_SECTOR);
}

static void test_empty_gives_defaults(void)
{
    flash_dev f = sim_flash_dev(&sim);
    pad_cal cal[PADS_COUNT], defaults[PADS_COUNT];
    fresh();
    pads_cal_defaults(defaults);
    memset(cal, 0x55, sizeof cal);
    CHECK(!store_load(&f, cal));
    CHECK(same(cal, defaults));
}

static void test_newest_wins(void)
{
    flash_dev f = sim_flash_dev(&sim);
    pad_cal cal[PADS_COUNT], back[PADS_COUNT];
    fresh();
    for (int n = 0; n < 9; n++) {
        make_cal(cal, n);
        CHECK(store_save(&f, cal));
        CHECK(store_load(&f, back));
        CHECK(same(cal, back));
    }
    CHECK_EQ_I64(sim.writes, 18); /* one sector each time */
}

/* Whatever part of whichever write is lost, what comes back is the new
 * calibration or the one before it, and the next save works. */
static void test_power_cuts(void)
{
    flash_dev f = sim_flash_dev(&sim);
    pad_cal old[PADS_COUNT], new[PADS_COUNT], back[PADS_COUNT];
    int lost = 0, kept = 0;
    for (int before = 1; before <= 2; before++) {
        for (int cut = 1; cut <= 2; cut++) {
            for (int kind = 0; kind < SIM_CUTS; kind++) {
                fresh();
                for (int n = 0; n < before; n++) {
                    make_cal(old, n);
                    CHECK(store_save(&f, old));
                }
                make_cal(new, 50);
                sim.cut_at = sim.writes + (unsigned long)cut;
                sim.cut_kind = kind;
                store_save(&f, new);
                CHECK(sim.off);
                sim_power_on(&sim);
                CHECK(store_load(&f, back));
                CHECK(same(back, old) || same(back, new));
                *(same(back, new) ? &kept : &lost) += 1;
                CHECK(store_save(&f, new));
                CHECK(store_load(&f, back));
                CHECK(same(back, new));
            }
        }
    }
    CHECK(lost > 0 && kept > 0);
    CHECK_EQ_I64(sim.broken, 0);
}

static void test_damage_and_faults(void)
{
    flash_dev f = sim_flash_dev(&sim);
    pad_cal a[PADS_COUNT], b[PADS_COUNT], back[PADS_COUNT];
    make_cal(a, 1);
    make_cal(b, 2);
    for (uint32_t bit = 0; bit < 120 * 8; bit++) {
        fresh();
        store_save(&f, a);
        store_save(&f, b); /* in the second sector */
        sim.cell[FLASH_STORE_AT + FLASH_SECTOR + bit / 8] ^=
            (uint8_t)(1u << bit % 8);
        CHECK(store_load(&f, back));
        CHECK(same(back, a));
    }
    for (int fault = 1; fault <= 2; fault++) {
        fresh();
        store_save(&f, a);
        sim.fail_at = sim.writes + (unsigned long)fault;
        CHECK(!store_save(&f, b));
        CHECK(store_load(&f, back));
        CHECK(same(back, a));
    }
}

/* The counter rolls over. */
static void test_counter_rolls_over(void)
{
    flash_dev f = sim_flash_dev(&sim);
    pad_cal cal[PADS_COUNT], back[PADS_COUNT];
    fresh();
    make_cal(cal, 0);
    store_save(&f, cal);
    uint8_t *p = sim.cell + FLASH_STORE_AT;
    memset(p + 4, 0xFF, 4); /* counter 4294967295 */
    uint32_t crc = ps_link_crc32(0, p, 8 + PADS_CAL_BYTES);
    for (int i = 0; i < 4; i++) {
        p[8 + PADS_CAL_BYTES + i] = (uint8_t)(crc >> 8 * i);
    }
    for (int n = 1; n < 4; n++) {
        make_cal(cal, n);
        CHECK(store_save(&f, cal));
        CHECK(store_load(&f, back));
        CHECK(same(back, cal));
    }
}

int main(void)
{
    test_empty_gives_defaults();
    test_newest_wins();
    test_power_cuts();
    test_damage_and_faults();
    test_counter_rolls_over();
    return TEST_RESULT();
}
