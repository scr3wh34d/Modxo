/*
SPDX short identifier: BSD-2-Clause
BSD 2-Clause License

Copyright (c) 2024, Shalx <Alejandro L. Huitron shalxmva@gmail.com>
Copyright (c) 2026, Modxo contributors

Host-testable 16550 register / TX grace logic. No blocking; O(1).
*/
#include <uart_16550_core.h>

#include <string.h>

void uart16550_state_init(uart16550_state_t *s, uint32_t tx_bufsize, uint32_t grace_us)
{
    memset(s, 0, sizeof(*s));
    s->tx_bufsize = tx_bufsize ? tx_bufsize : 512u;
    s->grace_us = grace_us ? grace_us : UART16550_TX_FULL_GRACE_US;
    /* MSR left at 0: no modem-line mapping from CDC (unchanged vs prior). */
}

uint8_t uart16550_compute_iir(const uart16550_state_t *s)
{
    /*
     * Real 16550: write 0x3FA is FCR; read is IIR.
     * Bit0=1 means "no interrupt pending". This firmware does not raise
     * UART SERIRQ/IRQ4 from the 16550 path, so IIR never reports a pending
     * interrupt. When FCR bit0 enables FIFOs, bits 7:6 read as 11b (0xC0).
     */
    uint8_t iir = UART16550_IIR_NO_INT;
    if (s->fcr & UART16550_FCR_FIFO_ENABLE) {
        iir |= UART16550_IIR_FIFOS_ENABLED;
    }
    return iir;
}

uint8_t uart16550_lsr_tx_bits(uart16550_state_t *s, uint32_t write_avail, uint32_t now_us)
{
    if (write_avail > 0) {
        /* Space returned: leave drop mode and restart the grace timer. */
        s->drop_mode = false;
        s->tx_full_since_us = 0;
        uint8_t bits = UART16550_LSR_THRE;
        if (write_avail >= s->tx_bufsize) {
            bits |= UART16550_LSR_TEMT;
        }
        return bits;
    }

    /* TX FIFO completely full. */
    if (s->tx_full_since_us == 0) {
        s->tx_full_since_us = now_us;
    }

    /* Wrap-safe elapsed check via unsigned subtract. */
    if (s->drop_mode || (uint32_t)(now_us - s->tx_full_since_us) >= s->grace_us) {
        s->drop_mode = true;
        return (uint8_t)(UART16550_LSR_THRE | UART16550_LSR_TEMT);
    }

    /* Still within grace: guest sees backpressure (THRE clear). */
    return 0;
}

bool uart16550_thr_accept(uart16550_state_t *s, uint32_t write_avail)
{
    if (write_avail > 0) {
        /* Host has room again; end drop mode if a prior LSR read did not. */
        if (s->drop_mode) {
            s->drop_mode = false;
            s->tx_full_since_us = 0;
        }
        return true;
    }

    /* FIFO full: never call the host write path (would silently drop). */
    if (s->drop_mode) {
        s->dropped_bytes++;
    }
    return false;
}

void uart16550_clear_dropped(uart16550_state_t *s)
{
    s->dropped_bytes = 0;
}
