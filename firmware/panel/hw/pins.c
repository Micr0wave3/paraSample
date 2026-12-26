#include "hardware/gpio.h"

#include "hw.h"
#include "pins.h"

static void output(unsigned pin, bool level)
{
    gpio_init(pin); /* an input until its level is set */
    gpio_put(pin, level);
    gpio_set_dir(pin, GPIO_OUT);
}

void pins_init(void)
{
    output(PIN_LED_DATA, false);
    output(PIN_BACKLIGHT, false);
    output(PIN_LCD_RESET, false);
    output(PIN_LCD_CS, true);
    output(PIN_LCD_DC, true);
    output(PIN_STATUS_LED, false);
}

void status_led(bool on)
{
    gpio_put(PIN_STATUS_LED, on);
}
