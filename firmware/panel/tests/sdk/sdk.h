#ifndef SDK_H
#define SDK_H

/* A small stand-in for the Pico SDK, so that hw/main.c and the drivers run on
 * the PC. It has only what they use. Every header of the SDK that they include
 * is, in this build, a file with one line: this one (CMakeLists.txt).
 *
 * It keeps time, does what the chip would do with each call, and counts a
 * fault when a rule is broken: a conversion too soon after the multiplexer
 * changed, flash written with interrupts on, a starved watchdog, a full FIFO.
 * It cannot show that the real chip agrees. */

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "flash_sim.h"

typedef unsigned uint;

/* ---- for the tests ----------------------------------------------------- */

extern uint64_t sdk_ns;
extern int sdk_faults;
extern uint16_t sdk_pad[17], sdk_adc[8]; /* pads; the inputs 2 to 7 */
extern uint32_t sdk_buttons;             /* bit n: button n is pressed */
extern uint8_t sdk_level[48], sdk_function[48];
extern bool sdk_output[48];
extern flash_sim sdk_flash;
extern char sdk_order[64]; /* E and P: flash erased, programmed */
extern bool sdk_xip_started, sdk_rebooted;
extern uint32_t sdk_led[64];
extern int sdk_led_words, sdk_led_frames;
extern uint16_t sdk_pio_code[32];
extern unsigned sdk_backlight; /* PWM level */
extern void (*sdk_core1)(void);
extern void (*sdk_on_put)(uint pin, bool level);
extern void (*sdk_on_uart)(uint8_t byte);
extern void (*sdk_on_spi)(uint bits, uint16_t value);
extern void (*sdk_on_idle)(void); /* a DMA channel has been asked */
extern void (*sdk_on_reboot)(void);

void sdk_reset(void);
void sdk_uart_in(const uint8_t *bytes, size_t n);
void sdk_fault(const char *what);

/* ---- hardware/gpio.h, pwm.h -------------------------------------------- */

enum { GPIO_FUNC_SPI = 1, GPIO_FUNC_UART = 2, GPIO_FUNC_PWM = 4,
       GPIO_FUNC_SIO = 5, GPIO_FUNC_PIO0 = 6, SDK_FUNC_ADC = 99 };
#define GPIO_OUT 1

void gpio_init(uint pin);
void gpio_put(uint pin, bool level);
void gpio_set_dir(uint pin, bool out);
void gpio_set_function(uint pin, int function);
void gpio_put_masked(uint32_t mask, uint32_t value);
uint32_t gpio_get_all(void);
static inline void gpio_disable_pulls(uint pin) { (void)pin; }
static inline void gpio_pull_up(uint pin) { (void)pin; }

typedef struct { float div; uint wrap; } pwm_config;
static inline uint pwm_gpio_to_slice_num(uint pin) { return pin / 2 % 8; }
static inline pwm_config pwm_get_default_config(void)
{
    return (pwm_config){1, 65535};
}
static inline void pwm_config_set_clkdiv(pwm_config *c, float d) { c->div = d; }
static inline void pwm_config_set_wrap(pwm_config *c, uint w) { c->wrap = w; }
void pwm_init(uint slice, pwm_config *c, bool start);
void pwm_set_gpio_level(uint pin, uint16_t level);
static inline void pwm_set_enabled(uint slice, bool on)
{
    (void)slice;
    (void)on;
}

/* ---- hardware/timer.h, clocks.h, pico/platform.h ------------------------ */

uint32_t time_us_32(void);
uint64_t time_us_64(void);
void busy_wait_us_32(uint32_t us);
enum { clk_sys };
static inline uint32_t clock_get_hz(int clock)
{
    (void)clock;
    return 150000000;
}
#define __compiler_memory_barrier() __atomic_signal_fence(__ATOMIC_SEQ_CST)

/* ---- hardware/adc.h ----------------------------------------------------- */

void adc_init(void);
void adc_gpio_init(uint pin);
void adc_select_input(uint input);
uint16_t adc_read(void);
static inline void adc_set_clkdiv(float d) { (void)d; }

/* ---- hardware/dma.h ----------------------------------------------------- */

enum { DMA_SIZE_8, DMA_SIZE_16, DMA_SIZE_32 };
typedef struct {
    int size;
    bool read_up, write_up;
    int ring_bits;
    uint dreq, chain_to;
} dma_channel_config;
typedef struct { uint32_t read_addr, write_addr, al3_read_addr_trig; } sdk_dma_hw;

int dma_claim_unused_channel(bool required);
dma_channel_config dma_channel_get_default_config(uint channel);
static inline void channel_config_set_transfer_data_size(dma_channel_config *c,
                                                         int size)
{
    c->size = size;
}
static inline void channel_config_set_read_increment(dma_channel_config *c,
                                                     bool on)
{
    c->read_up = on;
}
static inline void channel_config_set_write_increment(dma_channel_config *c,
                                                      bool on)
{
    c->write_up = on;
}
static inline void channel_config_set_ring(dma_channel_config *c, bool write,
                                           int bits)
{
    c->ring_bits = write ? bits : -1;
}
static inline void channel_config_set_dreq(dma_channel_config *c, uint dreq)
{
    c->dreq = dreq;
}
static inline void channel_config_set_chain_to(dma_channel_config *c, uint to)
{
    c->chain_to = to;
}
static inline uint32_t dma_encode_endless_transfer_count(void)
{
    return 0xF0000000u;
}
void dma_channel_configure(uint channel, const dma_channel_config *c,
                           volatile void *write, const volatile void *read,
                           uint32_t count, bool start);
void dma_channel_set_trans_count(uint channel, uint32_t count, bool start);
bool dma_channel_is_busy(uint channel);
sdk_dma_hw *dma_channel_hw_addr(uint channel);

/* ---- hardware/uart.h, spi.h --------------------------------------------- */

typedef struct { uint32_t dr, fr; } sdk_port;
extern sdk_port sdk_uart[2], sdk_spi[2];
#define uart0 (&sdk_uart[0])
#define uart1 (&sdk_uart[1])
#define spi0 (&sdk_spi[0])
#define spi1 (&sdk_spi[1])
#define UART_UARTFR_TXFE_BITS 0x80u
#define UART_UARTFR_BUSY_BITS 0x08u
enum { SPI_CPOL_0, SPI_CPHA_0, SPI_MSB_FIRST };
enum { SDK_DREQ_UART_RX = 1, SDK_DREQ_SPI_TX = 3, SDK_DREQ_PIO = 5 };

extern uint32_t sdk_baud[2], sdk_spi_hz[2]; /* 0: not started */
void uart_init(sdk_port *u, uint baud);
sdk_port *uart_get_hw(sdk_port *u);
uint uart_get_dreq(sdk_port *u, bool tx);
void uart_putc_raw(sdk_port *u, char c);
void spi_init(sdk_port *s, uint hz);
void spi_set_format(sdk_port *s, uint bits, int cpol, int cpha, int order);
int spi_write_blocking(sdk_port *s, const uint8_t *data, size_t n);
static inline sdk_port *spi_get_hw(sdk_port *s) { return s; }
uint spi_get_dreq(sdk_port *s, bool tx);
static inline bool spi_is_busy(sdk_port *s) { (void)s; return false; }

/* ---- hardware/pio.h, pio_instructions.h ---------------------------------- */

typedef struct { uint32_t txf[4]; } sdk_pio;
extern sdk_pio sdk_pios[3];
#define pio0 (&sdk_pios[0])
typedef struct { const uint16_t *instructions; uint8_t length; int8_t origin; }
    pio_program_t;
typedef struct { uint side_pin, wrap, pull_bits; bool right; float div; }
    pio_sm_config;
extern pio_sm_config sdk_sm;
enum { pio_x = 1, PIO_FIFO_JOIN_TX };

/* RP2350 datasheet, 11.4: the codes themselves. */
static inline uint pio_encode_out(int to, uint n)
{
    return 0x6000u | (uint)to << 5 | n;
}
static inline uint pio_encode_jmp(uint a) { return a; }
static inline uint pio_encode_jmp_not_x(uint a) { return 0x20u | a; }
static inline uint pio_encode_nop(void) { return 0xA042u; }
static inline uint pio_encode_sideset(uint bits, uint v)
{
    return v << (13 - bits);
}
static inline uint pio_encode_delay(uint n) { return n << 8; }

int pio_add_program(sdk_pio *p, const pio_program_t *program);
void pio_gpio_init(sdk_pio *p, uint pin);
void pio_sm_init(sdk_pio *p, uint sm, uint pc, const pio_sm_config *c);
static inline void pio_sm_claim(sdk_pio *p, uint sm) { (void)p; (void)sm; }
static inline pio_sm_config pio_get_default_sm_config(void)
{
    return (pio_sm_config){0};
}
static inline void sm_config_set_wrap(pio_sm_config *c, uint from, uint to)
{
    (void)from;
    c->wrap = to;
}
static inline void sm_config_set_sideset(pio_sm_config *c, uint n, bool o,
                                         bool d)
{
    (void)c; (void)n; (void)o; (void)d;
}
static inline void sm_config_set_sideset_pins(pio_sm_config *c, uint pin)
{
    c->side_pin = pin;
}
static inline void sm_config_set_out_shift(pio_sm_config *c, bool right,
                                           bool pull, uint bits)
{
    c->right = right;
    c->pull_bits = pull ? bits : 0;
}
static inline void sm_config_set_fifo_join(pio_sm_config *c, int j)
{
    (void)c; (void)j;
}
static inline void sm_config_set_clkdiv(pio_sm_config *c, float d)
{
    c->div = d;
}
static inline void pio_sm_set_pins_with_mask(sdk_pio *p, uint sm, uint32_t v,
                                             uint32_t mask)
{
    (void)p; (void)sm; (void)v; (void)mask;
}
static inline void pio_sm_set_consecutive_pindirs(sdk_pio *p, uint sm,
                                                  uint pin, uint n, bool out)
{
    (void)p; (void)sm; (void)n;
    sdk_output[pin] = out;
}
static inline void pio_sm_set_enabled(sdk_pio *p, uint sm, bool on)
{
    (void)p; (void)sm; (void)on;
}
uint pio_get_dreq(sdk_pio *p, uint sm, bool tx);

/* ---- hardware/flash.h, sync.h, watchdog.h, pico/multicore.h -------------- */

#define FLASH_SECTOR_SIZE 4096u
#define FLASH_PAGE_SIZE 256u
#define PICO_FLASH_SIZE_BYTES (4u * 1024 * 1024)
#define XIP_NOCACHE_NOALLOC_NOTRANSLATE_BASE ((uintptr_t)sdk_flash.cell)
void flash_start_xip(void);
void flash_range_erase(uint32_t at, size_t n);
void flash_range_program(uint32_t at, const uint8_t *data, size_t n);
uint32_t save_and_disable_interrupts(void);
void restore_interrupts(uint32_t before);

typedef struct { uint32_t scratch[8]; } sdk_watchdog;
extern sdk_watchdog sdk_dog;
#define watchdog_hw (&sdk_dog)
void watchdog_enable(uint32_t ms, bool pause);
void watchdog_update(void);
void watchdog_reboot(uint32_t pc, uint32_t sp, uint32_t ms);
void multicore_launch_core1_with_stack(void (*entry)(void), uint32_t *stack,
                                       size_t bytes);

#endif
