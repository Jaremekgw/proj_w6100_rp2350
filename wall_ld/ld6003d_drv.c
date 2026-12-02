#include "ld6003d_drv.h"
#include "ld6003d_parser.h"
#include "pico/stdlib.h"
#include "hardware/gpio.h"
#include "hardware/irq.h"

#define RX_RING_SIZE 8192u
static uart_inst_t *s_uart;
static ld6003d_parser_t s_parser;
static ld6003d_frame_callback_t s_callback;
static uint8_t s_rx[RX_RING_SIZE];
static volatile uint32_t s_head, s_tail, s_dropped;
static uint32_t s_seen_dropped;
static uint16_t s_tx_id;

static void uart_rx_irq(void)
{
    while (uart_is_readable(s_uart)) {
        uint8_t b = (uint8_t)uart_getc(s_uart);
        uint32_t next = (s_head + 1u) & (RX_RING_SIZE - 1u);
        if (next == s_tail) ++s_dropped;
        else { s_rx[s_head] = b; __compiler_memory_barrier(); s_head = next; }
    }
}

bool ld6003d_drv_init(const ld6003d_uart_cfg_t *cfg, ld6003d_frame_callback_t callback)
{
    if (!cfg || !cfg->instance || !cfg->baudrate) return false;
    s_uart = cfg->instance; s_callback = callback;
    s_head = s_tail = s_dropped = s_seen_dropped = 0; s_tx_id = 0x8001;
    ld6003d_parser_init(&s_parser);
    uart_init(s_uart, cfg->baudrate);
    gpio_set_function(cfg->tx_pin, cfg->func); gpio_set_function(cfg->rx_pin, cfg->func);
    uart_set_format(s_uart, 8, 1, UART_PARITY_NONE);
    uart_set_hw_flow(s_uart, false, false); uart_set_fifo_enabled(s_uart, true);
    uint irq = s_uart == uart0 ? UART0_IRQ : UART1_IRQ;
    irq_set_exclusive_handler(irq, uart_rx_irq); irq_set_enabled(irq, true);
    uart_set_irq_enables(s_uart, true, false);
    return true;
}

void ld6003d_drv_poll(void)
{
    if (!s_uart) return;
    for (;;) {
        if (s_seen_dropped != s_dropped) {
            s_seen_dropped = s_dropped; s_tail = s_head; s_parser.used = 0;
        }
        if (s_tail == s_head) break;
        __compiler_memory_barrier();
        uint8_t b = s_rx[s_tail]; s_tail = (s_tail + 1u) & (RX_RING_SIZE - 1u);
        size_t len = 0;
        if (ld6003d_parser_feed(&s_parser, b, &len) &&
            s_seen_dropped == s_dropped && s_callback) s_callback(s_parser.data, len);
    }
}

void ld6003d_drv_get_diagnostics(ld6003d_diagnostics_t *out)
{
    if (!out) return;
    *out = (ld6003d_diagnostics_t){s_parser.valid_frames, s_parser.invalid_frames, s_dropped};
}

bool ld6003d_drv_handshake(void)
{
    if (!s_uart) return false;
    uint8_t b[8]; size_t n = ld6003d_make_frame(b, sizeof(b), 0x8000, 0xffff, NULL, 0);
    uart_write_blocking(s_uart, b, n); s_tx_id = 0x8001; return true;
}

bool ld6003d_drv_control(uint32_t command)
{
    if (!s_uart) return false;
    uint8_t payload[4] = {(uint8_t)command, (uint8_t)(command >> 8),
                          (uint8_t)(command >> 16), (uint8_t)(command >> 24)};
    uint8_t b[13]; size_t n = ld6003d_make_frame(b, sizeof(b), s_tx_id, 0x0201, payload, 4);
    uart_write_blocking(s_uart, b, n);
    s_tx_id = s_tx_id == 0xffff ? 0x8001 : (uint16_t)(s_tx_id + 1u);
    return true;
}
