#ifndef PS_HW_H
#define PS_HW_H

/* The panel's hardware behind small functions. Nothing here decides anything:
 * all that can be tested on a PC is in core/ and boot/. NOT PROVEN ON HARDWARE.
 *
 * Who may call what, once both cores run:
 *   core 0  scan_*, uart_*, flash_panel, status_led, watchdog
 *   core 1  lcd_*, leds_*, backlight_set */

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "app.h"
#include "flash_dev.h"
#include "gfx.h"

/* All outputs to a safe level: LED data low, backlight off, screen in reset. */
void pins_init(void);
void status_led(bool on);

/* adc.c, matrix.c: one scan of all pads and controls, about 0.26 ms. `idle` is
 * called in the pauses after each multiplexer change; it must return within
 * 5 us as a rule, longer calls only delay the scan. */
void scan_init(void);
void scan_read(app_reading *r, void (*idle)(void));

/* Row to drive for the next call, and columns, encoder now. */
void matrix_init(void);
void matrix_read(controls_input *c);

/* uart.c: 2 Mbaud. Received bytes go to a 1024-byte ring by DMA, 5 ms worth,
 * also while flash is written. */
void uart_start(void);
bool uart_get(uint8_t *byte);
void uart_drop_received(void);
bool uart_ready(void); /* the FIFO is empty: a frame of up to 32 bytes fits */
void uart_put(const uint8_t *frame, size_t n);
bool uart_sent(void); /* the last bit has left */

/* leds_pio.c */
void leds_start(void);
bool leds_ready(void); /* the frame before has been sent */
void leds_send(const uint32_t word[LEDS_COUNT]);

/* lcd.c. lcd_start takes 0.4 s; it calls `wait` to let time pass. */
void lcd_start(void (*wait)(uint32_t ms));
bool lcd_ready(void);
/* Sends a rectangle by DMA; leave it alone until lcd_ready. */
void lcd_send(const uint16_t fb[GFX_W * GFX_H], gfx_rect box);
void backlight_set(uint8_t percent);

/* flash.c. No code may run from flash on either core during erase and program:
 * the application runs from RAM, the bootloader calls RAM functions of the
 * SDK. Each call feeds the watchdog first. */
flash_dev flash_panel(void);

/* How the bootloader and the application talk: watchdog scratch registers,
 * which survive a restart but not a power cut. */
#define SCRATCH_ORDER 0 /* to the bootloader */
#define ORDER_UPDATE 0x55504454u
#define SCRATCH_SLOT 1  /* to the application: which slot it came from */
#define SLOT_NOTE 0x534C4F00u /* plus the slot */

#endif
