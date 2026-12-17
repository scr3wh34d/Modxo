/*
SPDX short identifier: BSD-2-Clause
BSD 2-Clause License

Copyright (c) 2024, Shalx <Alejandro L. Huitron shalxmva@gmail.com>
Copyright (c) 2026, Modxo contributors

Redistribution and use in source and binary forms, with or without
modification, are permitted provided that the following conditions are met:

1. Redistributions of source code must retain the above copyright notice, this
   list of conditions and the following disclaimer.

2. Redistributions in binary form must reproduce the above copyright notice,
   this list of conditions and the following disclaimer in the documentation
   and/or other materials provided with the distribution.

THIS SOFTWARE IS PROVIDED BY THE COPYRIGHT HOLDERS AND CONTRIBUTORS "AS IS"
AND ANY EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT LIMITED TO, THE
IMPLIED WARRANTIES OF MERCHANTABILITY AND FITNESS FOR A PARTICULAR PURPOSE ARE
DISCLAIMED. IN NO EVENT SHALL THE COPYRIGHT HOLDER OR CONTRIBUTORS BE LIABLE
FOR ANY DIRECT, INDIRECT, INCIDENTAL, SPECIAL, EXEMPLARY, OR CONSEQUENTIAL
DAMAGES (INCLUDING, BUT NOT LIMITED TO, PROCUREMENT OF SUBSTITUTE GOODS OR
SERVICES; LOSS OF USE, DATA, OR PROFITS; OR BUSINESS INTERRUPTION) HOWEVER
CAUSED AND ON ANY THEORY OF LIABILITY, WHETHER IN CONTRACT, STRICT LIABILITY,
OR TORT (INCLUDING NEGLIGENCE OR OTHERWISE) ARISING IN ANY WAY OUT OF THE USE
OF THIS SOFTWARE, EVEN IF ADVISED OF THE POSSIBILITY OF SUCH DAMAGE.
*/
#include <stdio.h>
#include "pico/stdlib.h"
#include "hardware/irq.h"
#include "pico/multicore.h"
#include "hardware/structs/bus_ctrl.h"

#include <modxo.h>
#include <modxo/lpc_interface.h>
#include <uart_16550.h>
#include <uart_16550_core.h>
#include "tusb.h"

/*
 * Handlers run from the PIO0 IRQ on core 0 (see lpc_interface.c). Keep this
 * O(1): time_us_32(), TinyUSB avail/write, no busy-wait.
 */
static uart16550_state_t uart_state;

/*
 * If a whole gap marker fits, write it in one CDC call then commit.
 * Returns updated write_available (after flush when a marker was sent).
 */
static uint32_t uart_try_gap_marker(uint32_t avail, uint32_t now_us, uint8_t *lsr_tx)
{
    uart16550_tx_poll_t poll;

    uart16550_tx_poll(&uart_state, avail, now_us, &poll);
    if (poll.emit_marker && poll.marker_len > 0) {
        tud_cdc_write(poll.marker, poll.marker_len);
        tud_cdc_write_flush();
        uart16550_marker_committed(&uart_state);
        avail = tud_cdc_write_available();
        uart16550_tx_poll(&uart_state, avail, now_us, &poll);
    }
    if (lsr_tx) {
        *lsr_tx = poll.lsr_tx;
    }
    return avail;
}

static void uart_16550_port_write(uint16_t address, uint8_t *data)
{
    if (!tud_cdc_connected()) {
        return;
    }

    switch (address) {
    case 0x3F8:
        if (uart_state.lcr & UART16550_LCR_DLAB) {
            /* Divisor latch low — never send to the host as data. */
            uart_state.dll = *data;
        } else {
            uint32_t now = time_us_32();
            uint32_t avail = uart_try_gap_marker(tud_cdc_write_available(), now, NULL);
            if (uart16550_thr_action(&uart_state, avail) == UART16550_THR_ACCEPT) {
                tud_cdc_write(data, 1);
                tud_cdc_write_flush();
            }
        }
        break;
    case 0x3F9:
        if (uart_state.lcr & UART16550_LCR_DLAB) {
            /* Divisor latch high — must not clobber IER. */
            uart_state.dlm = *data;
        } else {
            uart_state.ier = *data;
        }
        break;
    case 0x3FA:
        /* FCR on write; IIR is computed on read (separate storage). */
        uart_state.fcr = *data;
        break;
    case 0x3FB:
        uart_state.lcr = *data;
        break;
    case 0x3FC:
        uart_state.mcr = *data;
        break;
    case 0x3FF:
        uart_state.scratch = *data;
        break;
    default:
        break;
    }
}

static void uart_16550_port_read(uint16_t address, uint8_t *data)
{
    if (tud_cdc_connected()) {
        switch (address) {
        case 0x3F8:
            if (uart_state.lcr & UART16550_LCR_DLAB) {
                *data = uart_state.dll;
            } else {
                tud_cdc_read(data, 1);
            }
            break;
        case 0x3F9:
            if (uart_state.lcr & UART16550_LCR_DLAB) {
                *data = uart_state.dlm;
            } else {
                *data = uart_state.ier;
            }
            break;
        case 0x3FA:
            *data = uart16550_compute_iir(&uart_state);
            break;
        case 0x3FB:
            *data = uart_state.lcr;
            break;
        case 0x3FC:
            *data = uart_state.mcr;
            break;
        case 0x3FD: {
            uint8_t lsr_tx = 0;
            (void)uart_try_gap_marker(tud_cdc_write_available(), time_us_32(), &lsr_tx);
            *data = lsr_tx;
            if (tud_cdc_available()) {
                *data |= UART16550_LSR_DR;
            }
            break;
        }
        case 0x3FE:
            /* MSR unchanged: always 0; no CDC modem-line mapping. */
            *data = uart_state.msr;
            break;
        case 0x3FF:
            *data = uart_state.scratch;
            break;
        default:
            break;
        }
    } else {
        /* Disconnected path unchanged: LSR=0xFF unblocks guest putc. */
        if (address == 0x3FD) {
            *data = 0xff;
        } else {
            *data = 0;
        }
    }
}

static void powerup(void)
{
    uart16550_state_init(&uart_state, CFG_TUD_CDC_TX_BUFSIZE, UART16550_TX_FULL_GRACE_US);
    if (tud_cdc_connected()) {
        tud_cdc_write_clear();
        tud_cdc_read_flush();
    }
}

static void uart_16550_init(void)
{
    uart16550_state_init(&uart_state, CFG_TUD_CDC_TX_BUFSIZE, UART16550_TX_FULL_GRACE_US);
    lpc_interface_add_io_handler(0x03F8, 0xFFF8, uart_16550_port_read, uart_16550_port_write);
}

uint32_t uart_16550_get_dropped_bytes(void)
{
    return uart_state.dropped_bytes;
}

bool uart_16550_get_drop_mode(void)
{
    return uart_state.drop_mode;
}

void uart_16550_clear_dropped_bytes(void)
{
    uart16550_clear_dropped(&uart_state);
}

void uart_16550_get_regs(uart_16550_regs_t *out)
{
    if (!out) {
        return;
    }
    out->ier = uart_state.ier;
    out->fcr = uart_state.fcr;
    out->lcr = uart_state.lcr;
    out->mcr = uart_state.mcr;
    out->msr = uart_state.msr;
    out->dll = uart_state.dll;
    out->dlm = uart_state.dlm;
    out->drop_mode = uart_state.drop_mode;
    out->dropped_bytes = uart_state.dropped_bytes;
}

MODXO_TASK uart_16550_hdlr = {
    .init = uart_16550_init,
    .powerup = powerup,
};
