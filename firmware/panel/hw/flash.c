#include <string.h>

#include "hardware/flash.h"
#include "hardware/regs/addressmap.h"
#include "hardware/sync.h"
#include "hardware/watchdog.h"

#include "hw.h"

_Static_assert(FLASH_SECTOR == FLASH_SECTOR_SIZE &&
                   FLASH_PAGE == FLASH_PAGE_SIZE &&
                   FLASH_BYTES == PICO_FLASH_SIZE_BYTES,
               "the chip is the one flash_dev.h describes");

static void read_at(void *ctx, uint32_t at, void *to, uint32_t n)
{
    (void)ctx;
    /* past the cache, so that what was written is what is read */
    memcpy(to, (const void *)(XIP_NOCACHE_NOALLOC_NOTRANSLATE_BASE + at), n);
}

static bool allowed(uint32_t at, uint32_t unit)
{
    return at >= FLASH_BOOT_BYTES && at < FLASH_BYTES && at % unit == 0;
}

static bool erase_at(void *ctx, uint32_t at)
{
    (void)ctx;
    if (!allowed(at, FLASH_SECTOR)) {
        return false;
    }
    watchdog_update(); /* up to 0.4 s */
    uint32_t irq = save_and_disable_interrupts();
    flash_range_erase(at, FLASH_SECTOR);
    restore_interrupts(irq);
    return true;
}

static bool program_at(void *ctx, uint32_t at, const uint8_t page[FLASH_PAGE])
{
    (void)ctx;
    if (!allowed(at, FLASH_PAGE)) {
        return false;
    }
    watchdog_update();
    uint32_t irq = save_and_disable_interrupts();
    flash_range_program(at, page, FLASH_PAGE);
    restore_interrupts(irq);
    return true;
}

flash_dev flash_panel(void)
{
    return (flash_dev){read_at, erase_at, program_at, NULL};
}
