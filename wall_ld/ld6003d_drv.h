#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "hardware/uart.h"

typedef void (*ld6003d_frame_callback_t)(const uint8_t *frame, size_t len);
typedef struct {
    uart_inst_t *instance;
    uint8_t func;
    uint rx_pin, tx_pin;
    uint32_t baudrate;
} ld6003d_uart_cfg_t;
typedef struct { uint32_t frames, invalid_frames, rx_dropped; } ld6003d_diagnostics_t;
bool ld6003d_drv_init(const ld6003d_uart_cfg_t *cfg, ld6003d_frame_callback_t callback);
void ld6003d_drv_poll(void);
void ld6003d_drv_get_diagnostics(ld6003d_diagnostics_t *out);
bool ld6003d_drv_handshake(void);
bool ld6003d_drv_control(uint32_t command);
