/*
SPDX short identifier: BSD-2-Clause
BSD 2-Clause License

Copyright (c) 2024, Shalx <Alejandro L. Huitron shalxmva@gmail.com>
Copyright (c) 2026, Modxo contributors
*/
#pragma once

#include <stdbool.h>
#include <stdint.h>

#include <modxo.h>

extern MODXO_TASK uart_16550_hdlr;

/* Snapshot for OOB `com1` / status (LPC IRQ-safe reads of scalars). */
typedef struct {
    uint8_t ier;
    uint8_t fcr;
    uint8_t lcr;
    uint8_t mcr;
    uint8_t msr;
    uint8_t dll;
    uint8_t dlm;
    bool drop_mode;
    uint32_t dropped_bytes;
} uart_16550_regs_t;

uint32_t uart_16550_get_dropped_bytes(void);
bool uart_16550_get_drop_mode(void);
void uart_16550_clear_dropped_bytes(void);
void uart_16550_get_regs(uart_16550_regs_t *out);
