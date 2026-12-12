/*
SPDX short identifier: BSD-2-Clause
BSD 2-Clause License

LPC I/O port 0x80 POST capture for OOB debug.
Written fresh for this probe; keep the IRQ path O(1) and side-effect free.
*/
#include <post_capture.h>

#include <hardware/sync.h>
#include <modxo/lpc_interface.h>
#include <pico/stdlib.h>
#include <string.h>

static post_capture_state_t post_state;

/*
 * Unclaimed I/O reads leave the stack result_data untouched in
 * lpc_read_handler. Do not write *data so port 0x80 reads stay the same.
 */
static void post_read_handler(uint16_t address, uint8_t *data)
{
    (void)address;
    (void)data;
}

/* Runs from PIO0_IRQ_0 via io_write_hdlr — store only, no USB/printf. */
static void post_write_handler(uint16_t address, uint8_t *data)
{
    (void)address;
    uint8_t code = *data;
    uint32_t now = time_us_32();

    post_state.count++;
    post_state.last_code = code;
    post_state.last_write_us = now;
    post_state.have_write = true;

    if (post_state.first_n < POST_FIRST_SIZE) {
        post_state.first[post_state.first_n].code = code;
        post_state.first[post_state.first_n].time_us = now;
        post_state.first_n++;
    }

    post_state.ring[post_state.ring_head].code = code;
    post_state.ring[post_state.ring_head].time_us = now;
    post_state.ring_head++;
    if (post_state.ring_head >= POST_RING_SIZE) {
        post_state.ring_head = 0;
    }
    if (post_state.ring_n < POST_RING_SIZE) {
        post_state.ring_n++;
    }
}

void post_capture_init(void)
{
    memset(&post_state, 0, sizeof(post_state));
    /* Room in SUPERIO_HANDLER_MAX_ENTRIES (32); this is one more entry. */
    lpc_interface_add_io_handler(LPC_POST_PORT, 0xFFFF,
                                 post_read_handler, post_write_handler);
}

void post_capture_clear(void)
{
    uint32_t irq = save_and_disable_interrupts();
    memset(&post_state, 0, sizeof(post_state));
    restore_interrupts(irq);
}

const post_capture_state_t *post_capture_get_state(void)
{
    return &post_state;
}

void post_capture_snapshot(post_capture_state_t *out)
{
    if (!out) {
        return;
    }

    uint32_t irq = save_and_disable_interrupts();
    *out = post_state;
    restore_interrupts(irq);

    /* Rewrite ring[] so index 0 is the oldest valid sample. */
    if (out->ring_n == 0) {
        return;
    }

    post_entry_t ordered[POST_RING_SIZE];
    uint8_t start;
    if (out->ring_n < POST_RING_SIZE) {
        start = 0;
    } else {
        start = out->ring_head; /* head points at oldest when full */
    }
    for (uint8_t i = 0; i < out->ring_n; i++) {
        uint8_t idx = (uint8_t)((start + i) % POST_RING_SIZE);
        ordered[i] = out->ring[idx];
    }
    memcpy(out->ring, ordered, sizeof(post_entry_t) * out->ring_n);
    out->ring_head = out->ring_n % POST_RING_SIZE;
}
