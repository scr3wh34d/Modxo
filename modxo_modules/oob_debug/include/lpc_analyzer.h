/*
SPDX short identifier: BSD-2-Clause
BSD 2-Clause License

Software-layer LPC I/O bus analyzer (Phase 1 / Option A).
Captures every LPC I/O read/write via lpc_interface's post-dispatch observer
hook into an 8 KB ring buffer with watchpoints, ignore filters, trigger
countdown, and automatic freeze on HB-STALE for hang forensics.
*/
#pragma once

#include <stdbool.h>
#include <stdint.h>

#define LPC_IO_RING_SIZE 1024u /* Power of 2; 1024 * 8B = 8 KB */
#define LPC_IO_RING_MASK (LPC_IO_RING_SIZE - 1u)
#define LPC_WATCH_SLOTS 8u
#define LPC_TRIGGER_DEFAULT_POST 128u

/* lpc_io_entry_t.flags bits */
#define LPC_IO_FLAG_WRITE     (1u << 0)
#define LPC_IO_FLAG_CLAIMED   (1u << 1)
#define LPC_IO_FLAG_WATCH_HIT (1u << 2)

/* lpc_watch_t.dir_mask bits */
#define LPC_DIR_READ  (1u << 0)
#define LPC_DIR_WRITE (1u << 1)
#define LPC_DIR_RW    (LPC_DIR_READ | LPC_DIR_WRITE)

typedef enum {
    LPC_WATCH_LOG = 0,     /* Count + mark watch_hit */
    LPC_WATCH_TRIGGER = 1, /* Start post-trigger countdown, then freeze */
    LPC_WATCH_IGNORE = 2,  /* Suppress matching cycles from ring (still counted) */
} lpc_watch_mode_t;

typedef enum {
    LPC_ANALYZER_IDLE = 0,
    LPC_ANALYZER_RUNNING = 1,
    LPC_ANALYZER_ARMED_HB_STALE = 2,
    LPC_ANALYZER_ARMED_TRIGGER = 3,
    LPC_ANALYZER_TRIGGERED = 4, /* Post-trigger countdown active */
    LPC_ANALYZER_FROZEN = 5,
} lpc_analyzer_state_t;

typedef enum {
    LPC_FREEZE_NONE = 0,
    LPC_FREEZE_MANUAL = 1,
    LPC_FREEZE_TRIGGER = 2,
    LPC_FREEZE_HB_STALE = 3,
} lpc_freeze_reason_t;

typedef struct {
    uint32_t time_us;
    uint16_t port;
    uint8_t data;
    uint8_t flags;
} lpc_io_entry_t;

typedef struct {
    bool enabled;
    uint16_t port;
    uint16_t mask;
    uint8_t dir_mask;
    uint8_t mode; /* lpc_watch_mode_t */
    uint32_t hits;
} lpc_watch_t;

typedef struct {
    lpc_analyzer_state_t state;
    lpc_freeze_reason_t freeze_reason;
    uint32_t freeze_time_us;
    uint32_t total_reads;
    uint32_t total_writes;
    uint32_t ring_written;
    uint32_t ring_dropped;
    uint32_t ring_count; /* Valid entries currently in ring (0..LPC_IO_RING_SIZE) */
    uint32_t post_samples;
    uint32_t post_remaining;
    uint8_t watch_active;
    lpc_watch_t watches[LPC_WATCH_SLOTS];
} lpc_analyzer_status_t;

void lpc_analyzer_init(void);
void lpc_analyzer_clear(void);
void lpc_analyzer_arm(lpc_analyzer_state_t mode, uint32_t post_samples);
void lpc_analyzer_freeze(lpc_freeze_reason_t reason);

/* Called from oob_control.c when HB-STALE fires; returns true if ring froze. */
bool lpc_analyzer_on_hb_stale(void);

/* Watch/filter management. Returns slot index (0..LPC_WATCH_SLOTS-1) or -1 if full. */
int lpc_analyzer_watch_add(uint16_t port, uint16_t mask, uint8_t dir_mask, lpc_watch_mode_t mode);
bool lpc_analyzer_watch_del(uint8_t slot);
void lpc_analyzer_watch_clear(void);

void lpc_analyzer_get_status(lpc_analyzer_status_t *out);

/*
 * Copy a paginated slice of ring entries ordered oldest->newest.
 * offset=0 is the oldest valid entry in the ring; copies up to max_entries.
 * Returns number of entries copied; *total_out (if non-NULL) receives total valid entries.
 */
uint32_t lpc_analyzer_read_log(lpc_io_entry_t *out, uint32_t max_entries,
                               uint32_t offset, uint32_t *total_out);

const char *lpc_analyzer_state_str(lpc_analyzer_state_t s);
const char *lpc_analyzer_freeze_str(lpc_freeze_reason_t r);
const char *lpc_watch_mode_str(lpc_watch_mode_t m);

#ifdef OOB_HOST_TEST
void lpc_analyzer_test_observe(uint16_t port, uint8_t data, bool is_write,
                               bool claimed, uint32_t time_us);
#endif
