#ifndef BOARDS_PARASAMPLE_PANEL_H
#define BOARDS_PARASAMPLE_PANEL_H

/* The panel board for the Pico SDK: RP2350B, W25Q32JV flash, 12 MHz crystal. */

pico_board_cmake_set(PICO_PLATFORM, rp2350)

#define PICO_RP2350A 0

pico_board_cmake_set_default(PICO_FLASH_SIZE_BYTES, (4 * 1024 * 1024))
#ifndef PICO_FLASH_SIZE_BYTES
#define PICO_FLASH_SIZE_BYTES (4 * 1024 * 1024)
#endif

#define PICO_BOOT_STAGE2_CHOOSE_W25Q080 1
#define PICO_FLASH_SPI_CLKDIV 4 /* 37.5 MHz: nothing is in a hurry here */

/* Some crystals start slowly. */
#define PICO_XOSC_STARTUP_DELAY_MULTIPLIER 64

#endif
