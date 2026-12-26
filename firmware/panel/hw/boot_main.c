#include <string.h>

#include "hardware/dma.h"
#include "hardware/resets.h"
#include "hardware/structs/nvic.h"
#include "hardware/structs/scb.h"
#include "hardware/sync.h"
#include "hardware/timer.h"
#include "hardware/watchdog.h"

#include "boot_link.h"
#include "hw.h"
#include "pins.h"

/* The panel's bootloader: 64 KB at the start of flash, never written by an
 * update. It darkens the LEDs, listens for 50 ms, copies the image that
 * slot_choose picks to RAM and jumps to it. Asked for an update, or without an
 * image that can run, it stays and receives one. Its own RAM lies above the
 * image (CMakeLists.txt). */

#ifndef PANEL_VERSION_MAJOR
#define PANEL_VERSION_MAJOR 0
#define PANEL_VERSION_MINOR 1
#endif

#define LISTEN_MS 50 /* for a main board that wants to replace a broken image */
#define START_MS 2000 /* the image must feed the watchdog within this time */

static boot_link panel_link;

static uint32_t now_ms(void)
{
    return (uint32_t)(time_us_64() / 1000);
}

/* The LEDs keep their last colours through a restart. */
static void darken(void)
{
    static const uint32_t dark[LEDS_COUNT];
    leds_start();
    busy_wait_us_32(300); /* the chain takes the next bits as a new frame */
    leds_send(dark);
}

static void receive(void)
{
    uint8_t byte;
    while (uart_get(&byte)) {
        boot_link_receive(&panel_link, byte);
    }
}

static void receive_image(void)
{
    uint8_t frame[PS_LINK_FRAME_MAX + 1];
    while (!boot_link_done(&panel_link)) {
        watchdog_update();
        receive();
        if (uart_ready()) {
            uart_put(frame, boot_link_send(&panel_link, now_ms(), frame));
        }
        status_led(now_ms() & 128);
    }
    while (!uart_sent()) {
    }
    watchdog_reboot(0, 0, 0);
    for (;;) {
    }
}

/* Leaves the chip as after a restart, except clocks and flash, and enters the
 * image through its vector table. */
static void __attribute__((noreturn)) start(int slot)
{
    watchdog_hw->scratch[SCRATCH_SLOT] = SLOT_NOTE | (uint32_t)slot;
    watchdog_enable(START_MS, true);
    save_and_disable_interrupts();
    dma_hw->abort = 0xFFFF;
    while (dma_hw->abort) {
    }
    reset_block_mask(1u << RESET_DMA | 1u << RESET_UART0 | 1u << RESET_PIO0);
    for (int i = 0; i < 2; i++) { /* all 52 interrupts off, none waiting */
        nvic_hw->icer[i] = 0xFFFFFFFFu;
        nvic_hw->icpr[i] = 0xFFFFFFFFu;
    }
    const uint32_t *vectors = (const uint32_t *)SLOT_RAM_BASE;
    scb_hw->vtor = SLOT_RAM_BASE;
    __asm volatile("msr msplim, %0\n"
                   "msr msp, %1\n"
                   "dsb\n"
                   "isb\n"
                   "cpsie i\n" /* as after a restart */
                   "bx %2\n"
                   :
                   : "r"(0), "r"(vectors[0]), "r"(vectors[1]));
    __builtin_unreachable();
}

int main(void)
{
    bool ordered = watchdog_hw->scratch[SCRATCH_ORDER] == ORDER_UPDATE;
    watchdog_hw->scratch[SCRATCH_ORDER] = 0;
    watchdog_hw->scratch[SCRATCH_SLOT] = 0;
    watchdog_enable(START_MS, true);
    pins_init();
    darken();
    uart_start();
    const flash_dev flash = flash_panel();
    boot_link_init(&panel_link, &flash, PANEL_VERSION_MAJOR, PANEL_VERSION_MINOR);

    for (uint32_t from = now_ms(); now_ms() - from < LISTEN_MS;) {
        receive();
    }
    if (!ordered && !panel_link.asked) {
        int slot = slot_choose(&flash, (uint8_t *)SLOT_RAM_BASE);
        if (slot >= 0) {
            start(slot);
        }
    }
    receive_image();
}
