#include "hardware/dma.h"
#include "hardware/gpio.h"
#include "hardware/pwm.h"
#include "hardware/spi.h"
#include "pico/platform.h"

#include "hw.h"
#include "pins.h"

/* ILI9341V on SPI0, write only.
 *
 * Its data sheet (V1.09, 18.3.4) wants a write cycle of at least 100 ns: 10 MHz.
 * From 150 MHz the nearest rate below is 9.375 MHz, and it is enough for 30
 * updates a second: the most that a page changes at once when all its parts
 * move, 24,800 bytes, takes 21 ms. Only a new page, 153,600 bytes, takes
 * 131 ms. Many modules work several times faster, but that is outside the data
 * sheet; try it with -DPANEL_LCD_HZ=37500000 once this one works.
 *
 * Commands and settings follow the module maker's example for the ILI9341V. */

#ifndef PANEL_LCD_HZ
#define PANEL_LCD_HZ 10000000u
#endif
#ifndef PANEL_LCD_FLIP /* 1 turns the picture by 180 degrees */
#define PANEL_LCD_FLIP 0
#endif

#define MADCTL (PANEL_LCD_FLIP ? 0xA8 : 0x68) /* landscape, BGR panel */

#define PWM_WRAP 999u /* 150 MHz / 7.5 / 1000 = 20 kHz */

static unsigned pixel_dma, row_dma;
static uint32_t row_at[GFX_H + 1]; /* addresses of the rows, then 0 */
static unsigned rows;

/* Bytes after a command; the counts are in front of the data. */
static const uint8_t setup[] = {
    0xCF, 3, 0x00, 0xC1, 0x30,
    0xED, 4, 0x64, 0x03, 0x12, 0x81,
    0xE8, 3, 0x85, 0x00, 0x78,
    0xCB, 5, 0x39, 0x2C, 0x00, 0x34, 0x02,
    0xF7, 1, 0x20,
    0xEA, 2, 0x00, 0x00,
    0xC0, 1, 0x13,             /* power */
    0xC1, 1, 0x13,
    0xC5, 2, 0x1C, 0x35,       /* VCOM */
    0xC7, 1, 0xC8,
    0x21, 0,                   /* inversion on: an IPS panel */
    0x36, 1, MADCTL,
    0xB6, 2, 0x0A, 0xA2,
    0x3A, 1, 0x55,             /* 16 bits a pixel */
    0xF6, 2, 0x01, 0x30,
    0xB1, 2, 0x00, 0x1B,       /* 70 frames a second */
    0xF2, 1, 0x00,
    0x26, 1, 0x01,             /* gamma */
    0xE0, 15, 0x0F, 0x35, 0x31, 0x0B, 0x0E, 0x06, 0x49, 0xA7, 0x33, 0x07,
              0x0F, 0x03, 0x0C, 0x0A, 0x00,
    0xE1, 15, 0x00, 0x0A, 0x0F, 0x04, 0x11, 0x08, 0x36, 0x58, 0x4D, 0x07,
              0x10, 0x0C, 0x32, 0x34, 0x0F,
};

static void command(uint8_t code, const uint8_t *data, size_t n)
{
    spi_set_format(spi0, 8, SPI_CPOL_0, SPI_CPHA_0, SPI_MSB_FIRST);
    gpio_put(PIN_LCD_DC, false);
    gpio_put(PIN_LCD_CS, false);
    spi_write_blocking(spi0, &code, 1); /* returns when the last bit is out */
    gpio_put(PIN_LCD_DC, true);
    if (n > 0) {
        spi_write_blocking(spi0, data, n);
    }
    gpio_put(PIN_LCD_CS, true);
}

void lcd_start(void (*wait)(uint32_t ms))
{
    spi_init(spi0, PANEL_LCD_HZ);
    gpio_set_function(PIN_LCD_SCK, GPIO_FUNC_SPI);
    gpio_set_function(PIN_LCD_MOSI, GPIO_FUNC_SPI);

    gpio_put(PIN_LCD_RESET, true);
    wait(50);
    gpio_put(PIN_LCD_RESET, false);
    wait(100);
    gpio_put(PIN_LCD_RESET, true);
    wait(125); /* 120 ms before Sleep Out */
    for (size_t i = 0; i < sizeof setup; i += 2u + setup[i + 1]) {
        command(setup[i], &setup[i + 2], setup[i + 1]);
    }
    command(0x11, NULL, 0); /* Sleep Out */
    wait(125);
    command(0x29, NULL, 0); /* on; the backlight is still off */

    gpio_set_function(PIN_BACKLIGHT, GPIO_FUNC_PWM);
    unsigned slice = pwm_gpio_to_slice_num(PIN_BACKLIGHT);
    pwm_config p = pwm_get_default_config();
    pwm_config_set_clkdiv(&p, 7.5f);
    pwm_config_set_wrap(&p, PWM_WRAP);
    pwm_init(slice, &p, false);
    pwm_set_gpio_level(PIN_BACKLIGHT, 0);
    pwm_set_enabled(slice, true);

    /* row_dma writes the address of each row into pixel_dma, which starts it;
     * the 0 at the end does not. */
    pixel_dma = (unsigned)dma_claim_unused_channel(true);
    row_dma = (unsigned)dma_claim_unused_channel(true);
    dma_channel_config c = dma_channel_get_default_config(pixel_dma);
    channel_config_set_transfer_data_size(&c, DMA_SIZE_16);
    channel_config_set_dreq(&c, spi_get_dreq(spi0, true));
    channel_config_set_chain_to(&c, row_dma);
    dma_channel_configure(pixel_dma, &c, &spi_get_hw(spi0)->dr, NULL, 0,
                          false);
}

bool lcd_ready(void)
{
    if (rows > 0) {
        if (dma_channel_hw_addr(row_dma)->read_addr !=
                (uint32_t)&row_at[rows + 1] ||
            dma_channel_is_busy(row_dma) || dma_channel_is_busy(pixel_dma) ||
            spi_is_busy(spi0)) {
            return false;
        }
        gpio_put(PIN_LCD_CS, true);
        rows = 0;
    }
    return true;
}

static void range(uint8_t code, unsigned from, unsigned to)
{
    const uint8_t b[4] = {(uint8_t)(from >> 8), (uint8_t)from,
                          (uint8_t)(to >> 8), (uint8_t)to};
    command(code, b, sizeof b);
}

void lcd_send(const uint16_t fb[GFX_W * GFX_H], gfx_rect box)
{
    if (box.w <= 0 || box.h <= 0) {
        return;
    }
    range(0x2A, (unsigned)box.x, (unsigned)(box.x + box.w - 1));
    range(0x2B, (unsigned)box.y, (unsigned)(box.y + box.h - 1));
    command(0x2C, NULL, 0); /* memory write; the pixels follow as its data. CS
                             * may be high in between (7.1.10, data pause) */
    rows = (unsigned)box.h;
    for (unsigned i = 0; i < rows; i++) {
        row_at[i] = (uint32_t)&fb[((unsigned)box.y + i) * GFX_W +
                                  (unsigned)box.x];
    }
    row_at[rows] = 0;
    __compiler_memory_barrier();

    /* 16-bit frames: the high byte of a pixel goes out first. */
    spi_set_format(spi0, 16, SPI_CPOL_0, SPI_CPHA_0, SPI_MSB_FIRST);
    gpio_put(PIN_LCD_CS, false);
    dma_channel_set_trans_count(pixel_dma, (uint32_t)box.w, false);
    dma_channel_config c = dma_channel_get_default_config(row_dma);
    dma_channel_configure(row_dma, &c,
                          &dma_channel_hw_addr(pixel_dma)->al3_read_addr_trig,
                          row_at, 1, true);
    /* Each later chain takes the next address: read_addr goes on. */
}

void backlight_set(uint8_t percent)
{
    pwm_set_gpio_level(PIN_BACKLIGHT,
                       (uint16_t)((PWM_WRAP + 1) * percent / 100));
}
