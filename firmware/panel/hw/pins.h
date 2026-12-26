#ifndef PS_PINS_H
#define PS_PINS_H

/* The panel's GPIOs. The same table is in firmware/panel/README.md;
 * tools/tests/test_panel_pins.py compares both with the board's netlist. */

#define PIN_UART_TX 0 /* UART_P2M, to the main board */
#define PIN_UART_RX 1 /* UART_M2P */
#define PIN_LCD_SCK 2
#define PIN_LCD_MOSI 3
#define PIN_LCD_DC 4
#define PIN_LCD_CS 5
#define PIN_LCD_RESET 6
#define PIN_LED_DATA 7
#define PIN_MUX_S0 8 /* to 11: S0-S3 */
#define PIN_ROW0 12  /* to 15: ROW0-ROW3 */
#define PIN_COL0 16  /* to 23: COL0-COL7 */
#define PIN_ENC_A 24
#define PIN_ENC_B 25
#define PIN_ENC_SW 26
#define PIN_STATUS_LED 27 /* high is lit */
#define PIN_BACKLIGHT 28  /* high is lit */
#define PIN_ADC_PADS 40   /* pads 0-15 through the multiplexer */
#define PIN_ADC_PAD17 41  /* pad 16, the sub pad */
#define PIN_ADC_KNOB1 42  /* to 45: knobs 1-3 and volume */
#define PIN_ADC_CC1 46
#define PIN_ADC_CC2 47

#endif
