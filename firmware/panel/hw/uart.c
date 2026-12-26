#include "hardware/dma.h"
#include "hardware/gpio.h"
#include "hardware/uart.h"

#include "hw.h"
#include "pins.h"

#define BAUD 2000000u /* 150 MHz / (16 * 4.6875): exact */
#define RING_BITS 10
#define RING (1u << RING_BITS)

static uint8_t ring[RING] __attribute__((aligned(RING)));
static uint32_t taken;
static unsigned rx_dma;

void uart_start(void)
{
    uart_init(uart0, BAUD); /* 8N1, FIFOs on, both DMA requests on */
    gpio_set_function(PIN_UART_TX, GPIO_FUNC_UART);
    gpio_set_function(PIN_UART_RX, GPIO_FUNC_UART);
    gpio_pull_up(PIN_UART_RX); /* quiet while the main board is off */

    rx_dma = (unsigned)dma_claim_unused_channel(true);
    dma_channel_config c = dma_channel_get_default_config(rx_dma);
    channel_config_set_transfer_data_size(&c, DMA_SIZE_8);
    channel_config_set_read_increment(&c, false);
    channel_config_set_write_increment(&c, true);
    channel_config_set_ring(&c, true, RING_BITS);
    channel_config_set_dreq(&c, uart_get_dreq(uart0, false));
    dma_channel_configure(rx_dma, &c, ring, &uart_get_hw(uart0)->dr,
                          dma_encode_endless_transfer_count(), true);
}

static uint32_t written(void)
{
    return dma_channel_hw_addr(rx_dma)->write_addr - (uint32_t)ring;
}

bool uart_get(uint8_t *byte)
{
    if (taken == written()) {
        return false;
    }
    __compiler_memory_barrier();
    *byte = ((volatile uint8_t *)ring)[taken];
    taken = (taken + 1) % RING;
    return true;
}

void uart_drop_received(void)
{
    taken = written();
}

bool uart_ready(void)
{
    return uart_get_hw(uart0)->fr & UART_UARTFR_TXFE_BITS;
}

void uart_put(const uint8_t *frame, size_t n)
{
    for (size_t i = 0; i < n; i++) {
        uart_putc_raw(uart0, (char)frame[i]); /* waits only if it is full */
    }
}

bool uart_sent(void)
{
    return !(uart_get_hw(uart0)->fr & UART_UARTFR_BUSY_BITS);
}
