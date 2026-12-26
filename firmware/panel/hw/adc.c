#include "hardware/adc.h"
#include "hardware/gpio.h"
#include "hardware/timer.h"

#include "hw.h"
#include "pins.h"

/* One scan, in microseconds:
 *
 *   for each of the 16 multiplexer channels
 *     3 conversions of 2 us               6
 *     switch the multiplexer, wait       10   not after the last one
 *   sub pad, 3 conversions                6
 *   buttons and encoder                   1
 *   together                    16*6 + 15*10 + 7 = 253
 *
 * In the waits the other inputs are converted, one in each. The ADC is at rest
 * whenever the multiplexer or a button row is switched (hardware/panel/
 * README.md, "Firmware rule for the pads"). The encoder's lines run beside
 * those of the pads, hence the middle one of three conversions. */

/* How long the pad line needs after the multiplexer has switched, calculated
 * and not measured: about 60 pF at the multiplexer's output (50 pF from its data
 * sheet, the rest tracks) keep the last pad's voltage. They empty through 1 k and
 * the switch into the new pad's line (at most about 65 pF) and its 10 k. From a
 * pad at 3.3 V to an open one there is left, in counts of 4096:
 * 200 after 3 us, 42 after 5 us, 1 after 10 us. */
#define SETTLE_US 10
#define CHANNELS 16u
#define MUX_MASK (0xFu << PIN_MUX_S0)

#define INPUT(pin) ((pin) - PIN_ADC_PADS)

static void mux(unsigned channel)
{
    gpio_put_masked(MUX_MASK, channel << PIN_MUX_S0);
}

static uint16_t middle_of_3(unsigned input)
{
    adc_select_input(input);
    uint16_t a = adc_read(), b = adc_read(), c = adc_read();
    uint16_t low = a < b ? a : b, high = a < b ? b : a;
    return c < low ? low : c > high ? high : c;
}

static uint16_t millivolts(uint16_t counts)
{
    return (uint16_t)(counts * 3300u / 4096u); /* reference is +3V3A */
}

void scan_init(void)
{
    matrix_init();
    for (unsigned i = 0; i < 4; i++) {
        gpio_init(PIN_MUX_S0 + i);
        gpio_put(PIN_MUX_S0 + i, false);
        gpio_set_dir(PIN_MUX_S0 + i, GPIO_OUT);
    }
    adc_init();
    adc_set_clkdiv(0); /* 96 cycles of 48 MHz: 2 us */
    for (unsigned pin = PIN_ADC_PADS; pin <= PIN_ADC_CC2; pin++) {
        adc_gpio_init(pin);
    }
    busy_wait_us_32(SETTLE_US);
}

/* What is converted in the pause after channel n. */
static void read_other(app_reading *r, unsigned n)
{
    if (n < CONTROLS_KNOBS) {
        adc_select_input(INPUT(PIN_ADC_KNOB1) + n);
        r->controls.knob[n] = adc_read();
    } else if (n < CONTROLS_KNOBS + 2) {
        adc_select_input(INPUT(PIN_ADC_CC1) + n - CONTROLS_KNOBS);
        r->cc_mv[n - CONTROLS_KNOBS] = millivolts(adc_read());
    }
}

void scan_read(app_reading *r, void (*idle)(void))
{
    for (unsigned n = 0; n < CHANNELS; n++) {
        r->pad[n] = middle_of_3(INPUT(PIN_ADC_PADS));
        if (n + 1 < CHANNELS) {
            mux(n + 1);
            uint32_t switched = time_us_32();
            read_other(r, n);
            idle();
            /* one more: the timer counts whole microseconds */
            while (time_us_32() - switched < SETTLE_US + 1) {
            }
        }
    }
    r->pad[CHANNELS] = middle_of_3(INPUT(PIN_ADC_PAD17));
    mux(0); /* settles until the next scan */
    matrix_read(&r->controls);
}
