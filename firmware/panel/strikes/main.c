#include <stdio.h>

#include "hardware/adc.h"
#include "hardware/timer.h"
#include "pico/stdlib.h"

#include "strikes.h"

/* Strike recorder for one test pad on a Raspberry Pi Pico 2, before the panel
 * exists: firmware/panel/README.md, "Measuring the first test pad". */

#define PAD_PIN 26 /* ADC0 */

static strikes recorder;

int main(void)
{
    stdio_init_all();
    adc_init();
    adc_gpio_init(PAD_PIN);
    adc_select_input(0);
    uint32_t number = 0, next = time_us_32();
    for (;;) {
        while ((int32_t)(time_us_32() - next) < 0) {
        }
        next += STRIKES_US;
        if (!strikes_feed(&recorder, adc_read())) {
            continue;
        }
        printf("strike,%lu,rest,%u,peak,%u,rise_us,%lu,curve",
               (unsigned long)++number, recorder.rest, recorder.peak,
               (unsigned long)recorder.rise_us);
        for (int i = 0; i < STRIKES_LENGTH; i++) {
            printf(",%u", recorder.curve[i]);
        }
        printf("\n");
        next = time_us_32(); /* printing takes a few ms */
    }
}
