#include <setjmp.h>
#include <string.h>

#include "pins.h"
#include "sdk.h"
#include "test.h"

/* The self-test build of the real main program: whatever the open CC pins
 * read, the panel keeps to what a 500 mA source gives. */

#define PANEL_SELF_TEST
#define main panel_main
int panel_main(void);
#include "main.c"
#undef main

static jmp_buf stop;
static int passes;
static int i; /* survives the jump */

static void each_pass(uint pin, bool level)
{
    (void)level;
    if (pin != PIN_STATUS_LED || sdk_core1 == NULL) {
        return;
    }
    beat = beat + 1;
    take_items();
    if (++passes == 2000) {
        longjmp(stop, 1);
    }
}

int main(void)
{
    static const uint16_t floating[] = {0, 1117, 1986, 4095};
    for (i = 0; i < 4; i++) { /* 0, 0.9, 1.6 and 3.3 V */
        uint32_t words[LEDS_COUNT] = {0};
        sdk_reset();
        sim_flash_init(&sdk_flash, FLASH_STORE_AT, FLASH_BYTES);
        sdk_adc[6] = floating[i];
        sdk_adc[7] = floating[3 - i];
        sdk_on_put = each_pass;
        passes = 0;
        ui_init(&interface);
        if (setjmp(stop) == 0) {
            panel_main();
        }
        CHECK(application.linked);
        CHECK_EQ_I64(application.power.level, PS_LINK_POWER_DEFAULT);
        CHECK_EQ_I64(interface.leds.power, PS_LINK_POWER_DEFAULT);
        CHECK(ui_leds(&interface, now_ms(), words));
        for (int n = 0; n < LEDS_COUNT; n++) {
            CHECK((words[n] & 0xF0F0F000) == 0);
        }
        CHECK(strcmp(interface.screen.text[0], "SELF TEST") == 0);
    }
    CHECK_EQ_I64(sdk_faults, 0);
    return TEST_RESULT();
}
