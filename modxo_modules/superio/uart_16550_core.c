/*
SPDX short identifier: BSD-2-Clause
BSD 2-Clause License

Copyright (c) 2024, Shalx <Alejandro L. Huitron shalxmva@gmail.com>
Copyright (c) 2026, Modxo contributors

Host-testable 16550 register / TX grace / gap-marker logic. No blocking; O(1).
*/
#include <uart_16550_core.h>

#include <string.h>

/* Fixed ASCII pieces of "\r\n[modxo: dropped N bytes]\r\n" */
static const char k_marker_prefix[UART16550_MARKER_PREFIX_LEN] =
    {'\r', '\n', '[', 'm', 'o', 'd', 'x', 'o', ':', ' ',
     'd', 'r', 'o', 'p', 'p', 'e', 'd', ' '};
static const char k_marker_suffix[UART16550_MARKER_SUFFIX_LEN] =
    {' ', 'b', 'y', 't', 'e', 's', ']', '\r', '\n'};

static uint8_t u32_decimal_digits(uint32_t n)
{
    uint8_t d = 1;
    while (n >= 10u) {
        n /= 10u;
        d++;
    }
    return d;
}

/* Write decimal digits of n into dst (exactly digs chars). No NUL. */
static void u32_write_decimal(uint32_t n, char *dst, uint8_t digs)
{
    for (uint8_t i = digs; i > 0; i--) {
        dst[i - 1] = (char)('0' + (n % 10u));
        n /= 10u;
    }
}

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

uint8_t uart16550_marker_len_for(uint32_t n)
{
    if (n == 0) {
        return 0;
    }
    return (uint8_t)(UART16550_MARKER_PREFIX_LEN + u32_decimal_digits(n) +
                     UART16550_MARKER_SUFFIX_LEN);
}

uint8_t uart16550_format_marker(uint32_t n, char *buf, uint8_t bufsize)
{
    uint8_t digs;
    uint8_t len;

    if (!buf || n == 0) {
        return 0;
    }
    digs = u32_decimal_digits(n);
    len = (uint8_t)(UART16550_MARKER_PREFIX_LEN + digs + UART16550_MARKER_SUFFIX_LEN);
    if (bufsize < len) {
        return 0;
    }
    memcpy(buf, k_marker_prefix, UART16550_MARKER_PREFIX_LEN);
    u32_write_decimal(n, buf + UART16550_MARKER_PREFIX_LEN, digs);
    memcpy(buf + UART16550_MARKER_PREFIX_LEN + digs, k_marker_suffix,
           UART16550_MARKER_SUFFIX_LEN);
    return len;
}

static uint8_t lsr_with_room(const uart16550_state_t *s, uint32_t write_avail)
{
    uint8_t bits = UART16550_LSR_THRE;
    if (write_avail >= s->tx_bufsize) {
        bits |= UART16550_LSR_TEMT;
    }
    return bits;
}

void uart16550_tx_poll(uart16550_state_t *s, uint32_t write_avail, uint32_t now_us,
                       uart16550_tx_poll_t *out)
{
    out->lsr_tx = 0;
    out->emit_marker = false;
    out->marker_len = 0;

    if (write_avail == 0) {
        /* TX FIFO completely full — grace then drop mode. */
        if (s->tx_full_since_us == 0) {
            s->tx_full_since_us = now_us;
        }
        if (s->drop_mode ||
            (uint32_t)(now_us - s->tx_full_since_us) >= s->grace_us) {
            s->drop_mode = true;
            /*
             * Re-stall before a pending marker fits: stay in the same
             * episode (episode_dropped / marker_pending kept) so one later
             * marker covers the combined count.
             */
            out->lsr_tx = (uint8_t)(UART16550_LSR_THRE | UART16550_LSR_TEMT);
        }
        return;
    }

    /* Some TX space exists. */
    s->tx_full_since_us = 0;

    if (s->drop_mode) {
        s->drop_mode = false;
        /* Only announce a gap if the guest actually lost bytes. */
        if (s->episode_dropped > 0) {
            s->marker_pending = true;
        }
    }

    if (s->marker_pending) {
        uint8_t need = uart16550_marker_len_for(s->episode_dropped);
        if (need == 0) {
            /* Defensive: nothing to announce. */
            s->marker_pending = false;
        } else if (write_avail < need) {
            /*
             * Defer: keep THRE clear so the guest does not race ahead of
             * the marker. Do not drop; wait for room or another full stall.
             */
            out->lsr_tx = 0;
            return;
        } else {
            out->marker_len = uart16550_format_marker(s->episode_dropped, out->marker,
                                                      UART16550_MARKER_BUF_SIZE);
            if (out->marker_len == 0) {
                out->lsr_tx = 0;
                return;
            }
            out->emit_marker = true;
            /*
             * Hold THRE clear until glue commits the marker write. Glue
             * re-polls after commit before accepting guest bytes.
             */
            out->lsr_tx = 0;
            return;
        }
    }

    out->lsr_tx = lsr_with_room(s, write_avail);
}

void uart16550_marker_committed(uart16550_state_t *s)
{
    s->marker_pending = false;
    s->episode_dropped = 0;
}

uart16550_thr_action_t uart16550_thr_action(uart16550_state_t *s, uint32_t write_avail)
{
    if (write_avail == 0) {
        /* FIFO full: never call the host write path (would silently drop). */
        if (s->drop_mode) {
            /* Still count during a re-stall while a marker is pending. */
            s->episode_dropped++;
            s->dropped_bytes++;
            return UART16550_THR_DROP;
        }
        return UART16550_THR_REFUSE;
    }

    if (s->drop_mode) {
        /* Space returned on THR without a prior poll — close drop mode. */
        s->drop_mode = false;
        s->tx_full_since_us = 0;
        if (s->episode_dropped > 0) {
            s->marker_pending = true;
        }
    }

    if (s->marker_pending) {
        /* Marker must leave CDC before any new guest byte. */
        return UART16550_THR_REFUSE;
    }
    return UART16550_THR_ACCEPT;
}

void uart16550_clear_dropped(uart16550_state_t *s)
{
    /* Cumulative only; in-flight episode / marker state is left alone. */
    s->dropped_bytes = 0;
}
