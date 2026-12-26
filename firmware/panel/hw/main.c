#include "hardware/exception.h"
#include "hardware/flash.h"
#include "hardware/sync.h"
#include "hardware/timer.h"
#include "hardware/watchdog.h"
#include "pico/multicore.h"

#include "hw.h"
#ifdef PANEL_SELF_TEST
#include "selftest.h"
#endif
#include "slots.h"
#include "store.h"

/* The panel application. It runs entirely from RAM, where the bootloader has
 * put it, so either core goes on while flash is written.
 *
 * Core 0, every 500 us: read all pads and controls, turn them into messages,
 *   take what has arrived, feed the watchdog if core 1 is alive too. Between
 *   scans, and in the pauses inside one, it hands frames to the UART.
 * Core 1: screen, LEDs, backlight.
 * They share only `queue` (core 0 writes, core 1 reads) and `beat` (core 1
 * writes, core 0 reads). */

#ifndef PANEL_VERSION_MAJOR
#define PANEL_VERSION_MAJOR 0
#define PANEL_VERSION_MINOR 1
#endif

#define SCAN_US 500u
#define WATCHDOG_MS 1000 /* twice what one flash erase takes at most */

static app application;  /* core 0 */
static ui interface;     /* core 1 */
static uint16_t frame_buffer[GFX_W * GFX_H]; /* core 1 and its DMA */
static spsc queue;
static ui_item queue_store[UI_QUEUE];
static volatile uint32_t beat;
static uint32_t core1_stack[1024]; /* 4 KB */

/* For the debugger: the longest scan with all its work so far, in us. It must
 * stay below 500. Set it to 0 to measure again. */
volatile uint32_t worst_us;

static uint32_t now_ms(void)
{
    return (uint32_t)(time_us_64() / 1000);
}

/* ---- core 1 ------------------------------------------------------------ */

static void take_items(void)
{
    ui_item item;
    while (spsc_take(&queue, &item)) {
        ui_take(&interface, &item, now_ms());
    }
}

static void show_leds(void)
{
    uint32_t words[LEDS_COUNT];
    if (leds_ready() && ui_leds(&interface, now_ms(), words)) {
        leds_send(words);
    }
}

/* LEDs and the queue go on while the screen starts. */
static void core1_wait(uint32_t ms)
{
    uint32_t from = now_ms();
    while (now_ms() - from <= ms) {
        beat = beat + 1;
        take_items();
        show_leds();
    }
}

static void core1_main(void)
{
    ui_init(&interface);
    leds_start();
    lcd_start(core1_wait);
    uint8_t light = 0;
    for (;;) {
        gfx_rect box;
        beat = beat + 1;
        take_items();
        show_leds();
        if (lcd_ready() && ui_draw(&interface, now_ms(), frame_buffer, &box)) {
            lcd_send(frame_buffer, box);
        }
        if (light != ui_backlight(&interface)) {
            light = ui_backlight(&interface);
            backlight_set(light);
        }
    }
}

/* ---- core 0 ------------------------------------------------------------ */

#ifdef PANEL_SELF_TEST
static selftest main_board; /* instead of the real one */
#endif

static void put_frame(const uint8_t *frame, size_t n)
{
#ifdef PANEL_SELF_TEST
    selftest_take(&main_board, frame, n, now_ms());
#endif
    uart_put(frame, n);
}

static void send_next(void)
{
    uint8_t frame[PS_LINK_FRAME_MAX + 1];
    if (uart_ready()) {
        put_frame(frame, app_send(&application, now_ms(), frame));
    }
}

static void take_bytes(void)
{
#ifdef PANEL_SELF_TEST
    selftest_run(&main_board, now_ms());
#else
    uint8_t byte;
    while (uart_get(&byte)) {
        app_receive(&application, byte, now_ms());
    }
#endif
}

/* Sends all that waits, at most for `ms`. */
static void send_all(uint32_t ms)
{
    uint32_t from = now_ms();
    uint8_t frame[PS_LINK_FRAME_MAX + 1];
    while (now_ms() - from < ms) {
        if (uart_ready()) {
            size_t n = app_send(&application, now_ms(), frame);
            if (n == 0) {
                break;
            }
            put_frame(frame, n);
        }
    }
    while (!uart_sent()) {
    }
}

/* The slot this image was started from, -1 if it came another way (debugger). */
static int own_slot(void)
{
    uint32_t note = watchdog_hw->scratch[SCRATCH_SLOT];
    return (note & ~1u) == SLOT_NOTE ? (int)(note & 1) : -1;
}

/* Writes what is due to flash; the pads rest meanwhile. */
static void write_flash(const flash_dev *f, bool save, bool confirm)
{
    app_flash_begin(&application);
    send_all(20);
    if (save) {
        store_save(f, application.pads.cal); /* else the old one stays */
        app_saved(&application);
    }
    if (confirm) {
        slot_confirm(f, own_slot());
    }
    uart_drop_received();
    app_flash_end(&application, now_ms());
}

static bool pads_quiet(void)
{
    for (int i = 0; i < PADS_COUNT; i++) {
        if (application.held[i]) {
            return false;
        }
    }
    return true;
}

static void enter_bootloader(void)
{
    send_all(20);
    watchdog_hw->scratch[SCRATCH_ORDER] = ORDER_UPDATE;
    watchdog_reboot(0, 0, 0);
    for (;;) {
    }
}

int main(void)
{
    pins_init();
    flash_start_xip(); /* a RAM program has to do this itself */
    const flash_dev flash = flash_panel();
    pad_cal cal[PADS_COUNT];
    store_load(&flash, cal);
    int slot = own_slot();
    slot_info s = {.confirmed = true};
    if (slot >= 0) {
        slot_read(&flash, slot, &s);
    }
    bool confirmed = s.confirmed;

    scan_init();
    uart_start();
    spsc_init(&queue, queue_store, UI_QUEUE, sizeof queue_store[0]);
    app_init(&application, cal, &queue, PANEL_VERSION_MAJOR,
             PANEL_VERSION_MINOR, now_ms());
#ifdef PANEL_SELF_TEST
    selftest_init(&main_board, &application);
#endif
    watchdog_enable(WATCHDOG_MS, true);
    multicore_launch_core1_with_stack(core1_main, core1_stack,
                                      sizeof core1_stack);

    static app_reading reading;
    uint32_t next = time_us_32();
    for (;;) {
        while ((int32_t)(time_us_32() - next) < 0) {
            send_next();
        }
        uint32_t began = time_us_32();
        next += SCAN_US;
        if ((int32_t)(time_us_32() - next) > 0) {
            next = time_us_32(); /* late, after writing flash */
        }
        scan_read(&reading, send_next);
        app_pads(&application, &reading, now_ms());
        send_next(); /* a hit goes out before anything else is done */
        app_controls(&application, &reading, now_ms());
        take_bytes();
        if (app_alive(&application, beat, now_ms())) {
            watchdog_update();
        }
        status_led(application.linked || (now_ms() & 512));
        uint32_t took = time_us_32() - began;
        if (took > worst_us) {
            worst_us = took;
        }

        bool confirm = !confirmed && app_healthy(&application, now_ms()) &&
                       pads_quiet();
        if (app_save_due(&application) || confirm) {
            write_flash(&flash, app_save_due(&application), confirm);
            confirmed |= confirm;
        }
        if (app_boot_wanted(&application)) {
            enter_bootloader();
        }
    }
}
