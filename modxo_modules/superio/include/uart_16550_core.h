/*
SPDX short identifier: BSD-2-Clause
BSD 2-Clause License

Copyright (c) 2024, Shalx <Alejandro L. Huitron shalxmva@gmail.com>
Copyright (c) 2026, Modxo contributors

Pure 16550 register / TX-backpressure logic (no TinyUSB, no LPC).
Host unit tests and the firmware glue both use this.
*/
#pragma once

#include <stdbool.h>
#include <stdint.h>

/*
 * When CDC TX stays full longer than this, LSR reports THRE|TEMT so the
 * guest stops spinning on putc. 20 ms is long enough for normal USB full-
 * speed / host drain jitter (1 ms frames; a draining reader frees space
 * well before this), but short enough that holding DTR with no reader
 * cannot freeze the Xbox for a noticeable time. While write_available > 0
 * the guest still sees real backpressure (important for slow drains).
 */
#ifndef UART16550_TX_FULL_GRACE_US
#define UART16550_TX_FULL_GRACE_US 20000u
#endif

/* Classic 16550 register bits we care about. */
#define UART16550_LCR_DLAB 0x80u
#define UART16550_LSR_DR   0x01u
#define UART16550_LSR_THRE 0x20u
#define UART16550_LSR_TEMT 0x40u
#define UART16550_FCR_FIFO_ENABLE 0x01u
#define UART16550_IIR_NO_INT 0x01u
#define UART16550_IIR_FIFOS_ENABLED 0xC0u

typedef struct {
    uint8_t ier;
    uint8_t fcr;
    uint8_t lcr;
    uint8_t mcr;
    uint8_t msr;
    uint8_t scratch;
    uint8_t dll;
    uint8_t dlm;

    /* TX FIFO full-grace / drop state (LPC IRQ must stay O(1)). */
    bool drop_mode;
    uint32_t dropped_bytes;
    uint32_t tx_full_since_us; /* 0 = TX not currently tracked as full */
    uint32_t grace_us;
    uint32_t tx_bufsize;       /* CFG_TUD_CDC_TX_BUFSIZE on device */
} uart16550_state_t;

void uart16550_state_init(uart16550_state_t *s, uint32_t tx_bufsize, uint32_t grace_us);

/* Compute IIR for a read of 0x3FA. No SERIRQ from this UART yet → never pending. */
uint8_t uart16550_compute_iir(const uart16550_state_t *s);

/*
 * Update drop/grace from current TX free space and return LSR TX bits
 * (THRE/TEMT only). Caller ORs in DR separately.
 */
uint8_t uart16550_lsr_tx_bits(uart16550_state_t *s, uint32_t write_avail, uint32_t now_us);

/*
 * Decide what a THR write should do when DLAB is clear.
 * Returns true if the byte should be handed to the host CDC write path.
 * Returns false if the byte is dropped (counted when drop_mode) or refused.
 */
bool uart16550_thr_accept(uart16550_state_t *s, uint32_t write_avail);

void uart16550_clear_dropped(uart16550_state_t *s);
