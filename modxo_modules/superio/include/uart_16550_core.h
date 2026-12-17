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

/*
 * Gap marker: "\r\n[modxo: dropped N bytes]\r\n"
 * Prefix 18 + up to 10 decimal digits + suffix 9 = 37 max.
 */
#define UART16550_MARKER_BUF_SIZE 40u
#define UART16550_MARKER_PREFIX_LEN 18u /* \r\n[modxo: dropped  */
#define UART16550_MARKER_SUFFIX_LEN 9u  /*  bytes]\r\n */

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
    uint32_t dropped_bytes;     /* cumulative (status / com1) */
    uint32_t episode_dropped;   /* this gap only; feeds marker N */
    bool marker_pending;        /* emit marker before next guest byte */
    uint32_t tx_full_since_us;  /* 0 = TX not currently tracked as full */
    uint32_t grace_us;
    uint32_t tx_bufsize;        /* CFG_TUD_CDC_TX_BUFSIZE on device */
} uart16550_state_t;

/* Result of an O(1) TX poll on LSR read or before a THR write. */
typedef struct {
    uint8_t lsr_tx; /* THRE/TEMT only */
    bool emit_marker;
    char marker[UART16550_MARKER_BUF_SIZE];
    uint8_t marker_len;
} uart16550_tx_poll_t;

typedef enum {
    UART16550_THR_ACCEPT = 0, /* hand guest byte to CDC */
    UART16550_THR_REFUSE,     /* backpressure; do not count */
    UART16550_THR_DROP        /* drop guest byte; counted */
} uart16550_thr_action_t;

void uart16550_state_init(uart16550_state_t *s, uint32_t tx_bufsize, uint32_t grace_us);

/* Compute IIR for a read of 0x3FA. No SERIRQ from this UART yet → never pending. */
uint8_t uart16550_compute_iir(const uart16550_state_t *s);

/* Exact on-wire length of the gap marker for a given episode N. */
uint8_t uart16550_marker_len_for(uint32_t n);

/* Format marker for N into buf; returns length (0 if N==0 or buf too small). */
uint8_t uart16550_format_marker(uint32_t n, char *buf, uint8_t bufsize);

/*
 * Update drop/grace/marker state from current TX free space.
 * If a whole marker fits, sets emit_marker and fills marker[] for the glue
 * to write once (no split). Glue must call uart16550_marker_committed()
 * after a successful CDC write of that buffer.
 */
void uart16550_tx_poll(uart16550_state_t *s, uint32_t write_avail, uint32_t now_us,
                       uart16550_tx_poll_t *out);

/* After glue writes the marker from a poll result. */
void uart16550_marker_committed(uart16550_state_t *s);

/* THR write decision after any pending marker has been handled for this avail. */
uart16550_thr_action_t uart16550_thr_action(uart16550_state_t *s, uint32_t write_avail);

void uart16550_clear_dropped(uart16550_state_t *s);
