#include "hardware/gpio.h"

#include "hw.h"
#include "pins.h"

#define ROWS 4u
#define ROW_MASK (0xFu << PIN_ROW0)

static uint8_t row;

/* The diodes' cathodes are at the rows: the row being read is low, the others
 * high, and a pressed button pulls its column low. */
static void drive(uint8_t r)
{
    row = r;
    gpio_put_masked(ROW_MASK, ROW_MASK & ~(1u << (PIN_ROW0 + r)));
}

void matrix_init(void)
{
    for (unsigned i = 0; i < ROWS; i++) {
        gpio_init(PIN_ROW0 + i);
        gpio_put(PIN_ROW0 + i, true);
        gpio_set_dir(PIN_ROW0 + i, GPIO_OUT);
    }
    for (unsigned i = 0; i < 8; i++) { /* pulled up by 10k on the board */
        gpio_init(PIN_COL0 + i);
        gpio_disable_pulls(PIN_COL0 + i);
    }
    static const uint8_t encoder[] = {PIN_ENC_A, PIN_ENC_B, PIN_ENC_SW};
    for (unsigned i = 0; i < 3; i++) { /* these too */
        gpio_init(encoder[i]);
        gpio_disable_pulls(encoder[i]);
    }
    drive(0);
}

void matrix_read(controls_input *c)
{
    uint32_t in = gpio_get_all();
    c->row = row;
    c->columns = (uint8_t)(in >> PIN_COL0);
    c->enc_a = in >> PIN_ENC_A & 1;
    c->enc_b = in >> PIN_ENC_B & 1;
    c->enc_sw = in >> PIN_ENC_SW & 1;
    drive((uint8_t)((row + 1) % ROWS)); /* has 0.5 ms to settle */
}
