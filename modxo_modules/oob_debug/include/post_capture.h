/*
SPDX short identifier: BSD-2-Clause
BSD 2-Clause License

Step-0 Xbox POST probe: capture LPC I/O writes to port 0x80.
IRQ path only stores code + timestamp + count (no USB/printf).
*/
#pragma once

#include <stdbool.h>
#include <stdint.h>

/* Classic PC/Xbox diagnostic port. */
#define LPC_POST_PORT 0x0080

#define POST_RING_SIZE 64
#define POST_FIRST_SIZE 64

typedef struct {
    uint8_t code;
    uint32_t time_us;
} post_entry_t;

typedef struct {
    uint32_t count;
    uint8_t last_code;
    uint32_t last_write_us;
    bool have_write;

    /* Earliest codes since Modxo boot (or last clear); stops when full. */
    post_entry_t first[POST_FIRST_SIZE];
    uint8_t first_n;

    /* Sliding window of the most recent writes. */
    post_entry_t ring[POST_RING_SIZE];
    uint8_t ring_head; /* next slot to overwrite */
    uint8_t ring_n;    /* valid entries (0..POST_RING_SIZE) */
} post_capture_state_t;

void post_capture_init(void);
void post_capture_clear(void);
const post_capture_state_t *post_capture_get_state(void);

/*
 * Copy a consistent snapshot under brief IRQ lock.
 * ring_out is ordered oldest→newest (up to ring_n entries).
 */
void post_capture_snapshot(post_capture_state_t *out);
