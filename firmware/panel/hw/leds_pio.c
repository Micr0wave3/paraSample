#include "hardware/clocks.h"
#include "hardware/dma.h"
#include "hardware/pio.h"
#include "hardware/pio_instructions.h"

#include "hw.h"
#include "pins.h"

/* One bit is 20 cycles of 16 MHz, 1.25 us: high for 5 (0.31 us) as 0 or for 11
 * (0.69 us) as 1. That suits both kinds in the chain:
 *
 *                 0 high         1 high        after a frame
 *   SK6812MINI    0.2-0.4 us     0.6-1.0 us    80 us low
 *   WS2812B-2020  0.22-0.38 us   0.58-1.0 us   280 us low
 *
 * A frame takes 49 * 24 * 1.25 us = 1.47 ms, and the next one starts at the
 * earliest 16 ms after it, so the pause is long enough. */

#define CYCLES 20u
#define BIT_HZ 800000u
#define SM 0u
#define LED_PIO pio0

#define STEP(instruction, side, cycles)                                       \
    (uint16_t)((instruction) | pio_encode_sideset(1, side) |                  \
               pio_encode_delay((cycles) - 1))

static unsigned tx_dma;

void leds_start(void)
{
    const uint16_t code[] = {
        STEP(pio_encode_out(pio_x, 1), 0, 9),  /* 0: next bit; waits low */
        STEP(pio_encode_jmp_not_x(3), 1, 5),   /* 1: a 0 is done */
        STEP(pio_encode_jmp(0), 1, 6),         /* 2: a 1 lasts longer */
        STEP(pio_encode_nop(), 0, 6),          /* 3: a 0 is low instead */
    };
    const pio_program_t program = {.instructions = code, .length = 4,
                                   .origin = 0};
    pio_add_program(LED_PIO, &program);
    pio_sm_claim(LED_PIO, SM);
    pio_sm_config c = pio_get_default_sm_config();
    sm_config_set_wrap(&c, 0, 3);
    sm_config_set_sideset(&c, 1, false, false);
    sm_config_set_sideset_pins(&c, PIN_LED_DATA);
    sm_config_set_out_shift(&c, false, true, 24); /* bit 31 first */
    sm_config_set_fifo_join(&c, PIO_FIFO_JOIN_TX);
    sm_config_set_clkdiv(&c, (float)clock_get_hz(clk_sys) /
                                 (float)(CYCLES * BIT_HZ));
    pio_sm_set_pins_with_mask(LED_PIO, SM, 0, 1u << PIN_LED_DATA);
    pio_sm_set_consecutive_pindirs(LED_PIO, SM, PIN_LED_DATA, 1, true);
    pio_gpio_init(LED_PIO, PIN_LED_DATA);
    pio_sm_init(LED_PIO, SM, 0, &c);
    pio_sm_set_enabled(LED_PIO, SM, true);

    tx_dma = (unsigned)dma_claim_unused_channel(true);
}

bool leds_ready(void)
{
    return !dma_channel_is_busy(tx_dma);
}

void leds_send(const uint32_t word[LEDS_COUNT])
{
    static uint32_t frame[LEDS_COUNT];
    for (int i = 0; i < LEDS_COUNT; i++) {
        frame[i] = word[i];
    }
    dma_channel_config c = dma_channel_get_default_config(tx_dma);
    channel_config_set_dreq(&c, pio_get_dreq(LED_PIO, SM, true));
    dma_channel_configure(tx_dma, &c, &LED_PIO->txf[SM], frame, LEDS_COUNT,
                          true);
}
