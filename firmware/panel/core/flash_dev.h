#ifndef PS_FLASH_DEV_H
#define PS_FLASH_DEV_H

/* The panel's 4 MB flash chip as the portable code sees it, and what lies
 * where. The driver is hw/flash.c; tests/flash_sim.h stands in on the PC.
 *
 *   0x000000  64 KB   bootloader; never written by the firmware
 *   0x010000  4 KB    pad calibration, copy 0
 *   0x011000  4 KB    pad calibration, copy 1
 *   0x040000  512 KB  image slot 0
 *   0x0C0000  512 KB  image slot 1
 *
 * Everything else is unused. */

#include <stdbool.h>
#include <stdint.h>

#define FLASH_BYTES 0x400000u
#define FLASH_SECTOR 4096u /* smallest erase */
#define FLASH_PAGE 256u    /* largest program */

#define FLASH_BOOT_BYTES 0x10000u
#define FLASH_STORE_AT 0x10000u
#define FLASH_SLOT_AT(i) (0x40000u + (uint32_t)(i) * 0x80000u)
#define FLASH_SLOT_BYTES 0x80000u

typedef struct {
    void (*read)(void *ctx, uint32_t at, void *to, uint32_t n);
    /* Both refuse the bootloader's area and return false on failure. */
    bool (*erase)(void *ctx, uint32_t at); /* one sector, to 0xFF */
    bool (*program)(void *ctx, uint32_t at, const uint8_t page[FLASH_PAGE]);
    void *ctx;
} flash_dev;

#endif
