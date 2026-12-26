#include "sdk.h"

#include <stdio.h>
#include <string.h>

#include "pins.h"

uint64_t sdk_ns;
int sdk_faults;
uint16_t sdk_pad[17], sdk_adc[8];
uint32_t sdk_buttons;
uint8_t sdk_level[48], sdk_function[48];
bool sdk_output[48];
flash_sim sdk_flash;
char sdk_order[64];
bool sdk_xip_started, sdk_rebooted;
uint32_t sdk_led[64];
int sdk_led_words, sdk_led_frames;
uint16_t sdk_pio_code[32];
unsigned sdk_backlight;
void (*sdk_core1)(void);
void (*sdk_on_put)(uint pin, bool level);
void (*sdk_on_uart)(uint8_t byte);
void (*sdk_on_spi)(uint bits, uint16_t value);
void (*sdk_on_idle)(void);
void (*sdk_on_reboot)(void);
sdk_port sdk_uart[2], sdk_spi[2];
uint32_t sdk_baud[2], sdk_spi_hz[2];
sdk_pio sdk_pios[3];
pio_sm_config sdk_sm;
sdk_watchdog sdk_dog;

typedef struct {
    dma_channel_config c;
    volatile uint8_t *write;
    const volatile uint8_t *read;
    uint32_t count;
    uint64_t done_ns;
    sdk_dma_hw hw;
} channel;

static channel dma[16];
static int channels;
static uint64_t mux_ns, row_ns, uart_done_ns, spi_done_ns, fed_ns;
static uint32_t watchdog_ms, rx_at;
static int rx_channel;
static uint adc_input, conversions, spi_bits;
static bool irq_off;

void sdk_reset(void)
{
    memset(dma, 0, sizeof dma);
    memset(sdk_level, 0, sizeof sdk_level);
    memset(sdk_function, 0, sizeof sdk_function);
    memset(sdk_output, 0, sizeof sdk_output);
    memset(sdk_pad, 0, sizeof sdk_pad);
    memset(sdk_adc, 0, sizeof sdk_adc);
    memset(sdk_order, 0, sizeof sdk_order);
    memset(sdk_baud, 0, sizeof sdk_baud);
    memset(sdk_spi_hz, 0, sizeof sdk_spi_hz);
    memset(&sdk_dog, 0, sizeof sdk_dog);
    sdk_buttons = 0;
    channels = sdk_led_words = sdk_led_frames = 0;
    rx_channel = -1;
    sdk_ns = 1000000;
    mux_ns = row_ns = uart_done_ns = spi_done_ns = 0;
    watchdog_ms = rx_at = 0;
    sdk_backlight = 0;
    sdk_xip_started = sdk_rebooted = irq_off = false;
    sdk_core1 = NULL;
    sdk_on_put = NULL;
    sdk_on_uart = NULL;
    sdk_on_spi = NULL;
    sdk_on_idle = NULL;
    sdk_on_reboot = NULL;
}

void sdk_fault(const char *what)
{
    if (sdk_faults++ < 10) {
        fprintf(stderr, "%.3f ms: %s\n", (double)sdk_ns / 1e6, what);
    }
}

static void rule(bool kept, const char *what)
{
    if (!kept) {
        sdk_fault(what);
    }
}

static void pass(uint64_t ns)
{
    sdk_ns += ns;
    if (watchdog_ms > 0 && sdk_ns - fed_ns > watchdog_ms * 1000000ull) {
        sdk_fault("the watchdog was not fed");
        fed_ns = sdk_ns;
    }
}

/* ---- pins --------------------------------------------------------------- */

void gpio_init(uint pin)
{
    sdk_function[pin] = GPIO_FUNC_SIO;
    sdk_output[pin] = false;
}

static void put(uint pin, bool level)
{
    if (sdk_level[pin] != level) {
        if (pin >= PIN_MUX_S0 && pin < PIN_MUX_S0 + 4) {
            mux_ns = sdk_ns;
        }
        if (pin >= PIN_ROW0 && pin < PIN_ROW0 + 4) {
            row_ns = sdk_ns;
        }
        if (pin == PIN_LCD_CS || pin == PIN_LCD_DC) {
            rule(sdk_ns >= spi_done_ns, "CS or DC changed while SPI sends");
        }
    }
    sdk_level[pin] = level;
}

void gpio_put(uint pin, bool level)
{
    put(pin, level);
    if (sdk_on_put) {
        sdk_on_put(pin, level);
    }
}

void gpio_set_dir(uint pin, bool out)
{
    sdk_output[pin] = out;
}

void gpio_set_function(uint pin, int function)
{
    sdk_function[pin] = (uint8_t)function;
}

void gpio_put_masked(uint32_t mask, uint32_t value)
{
    for (uint i = 0; i < 32; i++) {
        if (mask >> i & 1) {
            put(i, value >> i & 1);
        }
    }
}

/* Buttons pull their column low while their row is low. */
uint32_t gpio_get_all(void)
{
    uint32_t in = 0xFFu << PIN_COL0 | 7u << PIN_ENC_A;
    rule(sdk_ns - row_ns >= 10000, "columns read too soon after a new row");
    for (uint b = 0; b < 32; b++) {
        if (sdk_buttons >> b & 1 && !sdk_level[PIN_ROW0 + b / 8] &&
            sdk_output[PIN_ROW0 + b / 8]) {
            in &= ~(1u << (PIN_COL0 + b % 8));
        }
    }
    return in;
}

void pwm_init(uint slice, pwm_config *c, bool start)
{
    (void)start;
    rule(slice == 6 && c->wrap == 999, "backlight: slice 6, 1000 steps");
}

void pwm_set_gpio_level(uint pin, uint16_t level)
{
    rule(pin == PIN_BACKLIGHT, "PWM on another pin than the backlight");
    sdk_backlight = level;
}

/* ---- time --------------------------------------------------------------- */

uint64_t time_us_64(void)
{
    pass(250);
    return sdk_ns / 1000;
}

uint32_t time_us_32(void)
{
    return (uint32_t)time_us_64();
}

void busy_wait_us_32(uint32_t us)
{
    pass(us * 1000ull);
}

/* ---- ADC ---------------------------------------------------------------- */

void adc_init(void)
{
    conversions = 0;
}

void adc_gpio_init(uint pin)
{
    rule(pin >= 40 && pin <= 47, "the RP2350B's ADC is on GPIO 40 to 47");
    sdk_function[pin] = SDK_FUNC_ADC;
}

void adc_select_input(uint input)
{
    rule(input < 8 && sdk_function[40 + input] == SDK_FUNC_ADC,
         "ADC input without a pin");
    adc_input = input;
}

/* One in three readings is disturbed, as by a turn of the encoder. */
uint16_t adc_read(void)
{
    if (adc_input < 2) {
        rule(sdk_ns - row_ns >= 10000, "pad converted too soon after a row");
    }
    if (adc_input == 0) {
        rule(sdk_ns - mux_ns >= 10000,
             "pad converted less than 10 us after the multiplexer");
    }
    pass(2000);
    if (adc_input >= 2) {
        return sdk_adc[adc_input];
    }
    uint channel = 16;
    if (adc_input == 0) {
        channel = 0;
        for (uint i = 0; i < 4; i++) {
            channel |= (uint)sdk_level[PIN_MUX_S0 + i] << i;
        }
    }
    return conversions++ % 3 == 1 ? 4095 : sdk_pad[channel];
}

/* ---- UART --------------------------------------------------------------- */

void uart_init(sdk_port *u, uint baud)
{
    sdk_baud[u - sdk_uart] = baud;
}

sdk_port *uart_get_hw(sdk_port *u)
{
    pass(20);
    /* the FIFO is empty while the last byte is still being sent */
    u->fr = (sdk_ns + 5000 >= uart_done_ns ? UART_UARTFR_TXFE_BITS : 0) |
            (sdk_ns < uart_done_ns ? UART_UARTFR_BUSY_BITS : 0);
    return u;
}

uint uart_get_dreq(sdk_port *u, bool tx)
{
    return u == uart0 && !tx ? SDK_DREQ_UART_RX : 0;
}

void uart_putc_raw(sdk_port *u, char c)
{
    rule(sdk_baud[u - sdk_uart] > 0, "UART used before it was started");
    if (uart_done_ns < sdk_ns) {
        uart_done_ns = sdk_ns;
    }
    uart_done_ns += 5000;
    rule(uart_done_ns - sdk_ns <= 32 * 5000, "more than the FIFO holds");
    if (sdk_on_uart) {
        sdk_on_uart((uint8_t)c);
    }
}

void sdk_uart_in(const uint8_t *bytes, size_t n)
{
    if (rx_channel < 0) {
        return;
    }
    channel *d = &dma[rx_channel];
    for (size_t i = 0; i < n; i++) {
        d->write[rx_at] = bytes[i];
        rx_at = (rx_at + 1) % (1u << d->c.ring_bits);
    }
    d->hw.write_addr = (uint32_t)(uintptr_t)d->write + rx_at;
}

/* ---- SPI ---------------------------------------------------------------- */

void spi_init(sdk_port *s, uint hz)
{
    sdk_spi_hz[s - sdk_spi] = hz;
}

void spi_set_format(sdk_port *s, uint bits, int cpol, int cpha, int order)
{
    (void)s;
    rule(cpol == SPI_CPOL_0 && cpha == SPI_CPHA_0 && order == SPI_MSB_FIRST,
         "the screen wants SPI mode 0");
    rule(sdk_ns >= spi_done_ns, "SPI set up anew while it sends");
    spi_bits = bits;
}

static uint64_t spi_time(uint32_t frames)
{
    return frames * (uint64_t)spi_bits * 1000000000u / sdk_spi_hz[0];
}

bool spi_is_busy(sdk_port *s)
{
    return s == spi0 && sdk_ns < spi_done_ns;
}

int spi_write_blocking(sdk_port *s, const uint8_t *data, size_t n)
{
    rule(s == spi0 && sdk_spi_hz[0] > 0 && spi_bits == 8, "SPI not set up");
    for (size_t i = 0; i < n; i++) {
        if (sdk_on_spi) {
            sdk_on_spi(8, data[i]);
        }
    }
    pass(spi_time((uint32_t)n));
    return (int)n;
}

uint spi_get_dreq(sdk_port *s, bool tx)
{
    return s == spi0 && tx ? SDK_DREQ_SPI_TX : 0;
}

/* ---- DMA ---------------------------------------------------------------- */

int dma_claim_unused_channel(bool required)
{
    (void)required;
    return channels++;
}

dma_channel_config dma_channel_get_default_config(uint channel)
{
    return (dma_channel_config){DMA_SIZE_32, true, false, -1, 0, channel};
}

sdk_dma_hw *dma_channel_hw_addr(uint channel)
{
    return &dma[channel].hw;
}

void dma_channel_set_trans_count(uint channel, uint32_t count, bool start)
{
    rule(!start, "set only");
    dma[channel].count = count;
}

/* Rows of pixels, one after the other, until the address 0. The list holds the
 * low halves of addresses; the upper half is that of the list itself. */
static void send_rows(channel *list, channel *pixels)
{
    const volatile uint32_t *at = (const volatile uint32_t *)list->read;
    uintptr_t upper = (uintptr_t)at & ~(uintptr_t)0xFFFFFFFFu;
    rule(pixels->c.dreq == SDK_DREQ_SPI_TX && pixels->c.size == DMA_SIZE_16 &&
             pixels->write == (volatile uint8_t *)&sdk_spi[0].dr &&
             pixels->c.chain_to == (uint)(list - dma),
         "pixel DMA set up wrongly");
    uint32_t frames = 0;
    for (; *at != 0; at++) {
        const uint16_t *row = (const uint16_t *)(upper | *at);
        for (uint32_t i = 0; i < pixels->count; i++) {
            if (sdk_on_spi) {
                sdk_on_spi(spi_bits, row[i]);
            }
        }
        frames += pixels->count;
    }
    /* the DMA is through when the last 8 are in the FIFO */
    spi_done_ns = sdk_ns + spi_time(frames);
    pixels->done_ns = sdk_ns + spi_time(frames > 8 ? frames - 8 : 0);
    list->hw.read_addr = (uint32_t)(uintptr_t)(at + 1);
}

void dma_channel_configure(uint channel_number, const dma_channel_config *c,
                           volatile void *write, const volatile void *read,
                           uint32_t count, bool start)
{
    channel *d = &dma[channel_number];
    d->c = *c;
    d->write = write;
    d->read = read;
    d->count = count;
    d->hw.write_addr = (uint32_t)(uintptr_t)write;
    if (!start) {
        return;
    }
    if (read == &sdk_uart[0].dr) {
        rule(c->dreq == SDK_DREQ_UART_RX && c->size == DMA_SIZE_8 &&
                 !c->read_up && c->write_up && c->ring_bits > 0 &&
                 (uintptr_t)write % (1u << c->ring_bits) == 0 &&
                 count == dma_encode_endless_transfer_count(),
             "receiving DMA set up wrongly");
        rx_channel = (int)channel_number;
        rx_at = 0;
        return;
    }
    if (write == &sdk_pios[0].txf[0]) {
        rule(c->dreq == SDK_DREQ_PIO && c->size == DMA_SIZE_32 && c->read_up &&
                 !c->write_up, "LED DMA set up wrongly");
        memcpy(sdk_led, (const void *)read, count * sizeof sdk_led[0]);
        sdk_led_words = (int)count;
        sdk_led_frames++;
        d->done_ns = sdk_ns + count * 24 * 1250ull;
        return;
    }
    for (int i = 0; i < channels; i++) {
        if (write == &dma[i].hw.al3_read_addr_trig) {
            rule(count == 1 && c->size == DMA_SIZE_32 && c->read_up &&
                     !c->write_up, "row DMA set up wrongly");
            send_rows(d, &dma[i]);
            return;
        }
    }
    sdk_fault("a DMA to nowhere");
}

bool dma_channel_is_busy(uint channel)
{
    if (sdk_on_idle) {
        sdk_on_idle();
    }
    pass(100);
    return sdk_ns < dma[channel].done_ns;
}

/* ---- PIO ---------------------------------------------------------------- */

int pio_add_program(sdk_pio *p, const pio_program_t *program)
{
    rule(p == pio0 && program->origin == 0, "program at 0 of PIO 0");
    memcpy(sdk_pio_code, program->instructions, 2u * program->length);
    return 0;
}

void pio_gpio_init(sdk_pio *p, uint pin)
{
    rule(p == pio0 && pin < 32, "PIO 0 reaches GPIO 0 to 31");
    sdk_function[pin] = GPIO_FUNC_PIO0;
}

void pio_sm_init(sdk_pio *p, uint sm, uint pc, const pio_sm_config *c)
{
    rule(p == pio0 && sm == 0 && pc == 0, "state machine 0 from 0");
    sdk_sm = *c;
}

uint pio_get_dreq(sdk_pio *p, uint sm, bool tx)
{
    return p == pio0 && sm == 0 && tx ? SDK_DREQ_PIO : 0;
}

/* ---- flash, watchdog, cores --------------------------------------------- */

void flash_start_xip(void)
{
    sdk_xip_started = true;
}

static void flash_step(char what, uint64_t ns)
{
    size_t at = strlen(sdk_order);
    if (at + 1 < sizeof sdk_order) {
        sdk_order[at] = what;
    }
    rule(irq_off, "flash written with interrupts on");
    rule(sdk_xip_started, "flash used before it was set up");
    rule(sdk_ns >= uart_done_ns, "flash written while a frame is being sent");
    pass(ns);
}

void flash_range_erase(uint32_t at, size_t n)
{
    flash_dev f = sim_flash_dev(&sdk_flash);
    flash_step('E', 400000000); /* the longest */
    rule(n == FLASH_SECTOR, "one sector at a time");
    f.erase(f.ctx, at); /* a fault shows only in what is read back */
}

void flash_range_program(uint32_t at, const uint8_t *data, size_t n)
{
    flash_dev f = sim_flash_dev(&sdk_flash);
    flash_step('P', 3000000);
    rule(n == FLASH_PAGE, "one page at a time");
    f.program(f.ctx, at, data);
}

uint32_t save_and_disable_interrupts(void)
{
    bool before = irq_off;
    irq_off = true;
    return before;
}

void restore_interrupts(uint32_t before)
{
    irq_off = before;
}

void watchdog_enable(uint32_t ms, bool pause)
{
    (void)pause;
    watchdog_ms = ms;
    fed_ns = sdk_ns;
}

void watchdog_update(void)
{
    fed_ns = sdk_ns;
}

void watchdog_reboot(uint32_t pc, uint32_t sp, uint32_t ms)
{
    (void)pc;
    (void)sp;
    (void)ms;
    sdk_rebooted = true;
    if (sdk_on_reboot) {
        sdk_on_reboot();
    }
}

void multicore_launch_core1_with_stack(void (*entry)(void), uint32_t *stack,
                                       size_t bytes)
{
    rule(stack != NULL && bytes == 4096, "core 1 has a stack of 4 KB");
    sdk_core1 = entry;
}
