/*
SPDX short identifier: BSD-2-Clause
BSD 2-Clause License

Software-layer LPC I/O bus analyzer (Phase 1 / Option A).
Observer runs in PIO0_IRQ_0 on Core 0 — must stay O(1), lock-free, no USB/printf.
*/
#include <lpc_analyzer.h>

#include <string.h>

#ifndef OOB_HOST_TEST
#include <hardware/sync.h>
#include <modxo/lpc_interface.h>
#include <pico/stdlib.h>
static inline uint32_t analyzer_lock(void) { return save_and_disable_interrupts(); }
static inline void analyzer_unlock(uint32_t irq) { restore_interrupts(irq); }
static inline uint32_t analyzer_now_us(void) { return time_us_32(); }
#else
static uint32_t test_now_us = 0;
static inline uint32_t analyzer_lock(void) { return 0; }
static inline void analyzer_unlock(uint32_t irq) { (void)irq; }
static inline uint32_t analyzer_now_us(void) { return test_now_us; }
#endif

static struct {
    volatile lpc_analyzer_state_t state;
    volatile lpc_freeze_reason_t freeze_reason;
    uint32_t freeze_time_us;

    uint32_t total_reads;
    uint32_t total_writes;
    uint32_t ring_written;
    uint32_t ring_dropped;
    uint32_t ring_head;  /* Next slot to write (0..LPC_IO_RING_SIZE-1) */
    uint32_t ring_count; /* Valid entries (0..LPC_IO_RING_SIZE) */

    uint32_t post_samples;
    uint32_t post_remaining;

    lpc_watch_t watches[LPC_WATCH_SLOTS];
    lpc_io_entry_t ring[LPC_IO_RING_SIZE];
} az;

static void lpc_io_observe_at(uint16_t port, uint8_t data, bool is_write,
                              bool claimed, uint32_t now)
{
    if (is_write) {
        az.total_writes++;
    } else {
        az.total_reads++;
    }

    lpc_analyzer_state_t st = az.state;
    if (st == LPC_ANALYZER_IDLE || st == LPC_ANALYZER_FROZEN) {
        return;
    }

    uint8_t dir_bit = is_write ? LPC_DIR_WRITE : LPC_DIR_READ;
    bool ignored = false;
    bool watch_hit = false;
    bool trigger_hit = false;

    for (uint32_t i = 0; i < LPC_WATCH_SLOTS; i++) {
        lpc_watch_t *w = &az.watches[i];
        if (!w->enabled) {
            continue;
        }
        if ((w->dir_mask & dir_bit) == 0) {
            continue;
        }
        if ((port & w->mask) != (w->port & w->mask)) {
            continue;
        }
        w->hits++;
        if (w->mode == LPC_WATCH_IGNORE) {
            ignored = true;
        } else if (w->mode == LPC_WATCH_TRIGGER) {
            watch_hit = true;
            trigger_hit = true;
        } else {
            watch_hit = true;
        }
    }

    if (ignored && !trigger_hit) {
        return;
    }

    uint8_t flags = 0;
    if (is_write) {
        flags |= LPC_IO_FLAG_WRITE;
    }
    if (claimed) {
        flags |= LPC_IO_FLAG_CLAIMED;
    }
    if (watch_hit) {
        flags |= LPC_IO_FLAG_WATCH_HIT;
    }

    lpc_io_entry_t *slot = &az.ring[az.ring_head];
    slot->time_us = now;
    slot->port = port;
    slot->data = data;
    slot->flags = flags;

    az.ring_head = (az.ring_head + 1u) & LPC_IO_RING_MASK;
    az.ring_written++;
    if (az.ring_count < LPC_IO_RING_SIZE) {
        az.ring_count++;
    } else {
        az.ring_dropped++;
    }

    if (st == LPC_ANALYZER_ARMED_TRIGGER && trigger_hit) {
        if (az.post_samples == 0) {
            az.state = LPC_ANALYZER_FROZEN;
            az.freeze_reason = LPC_FREEZE_TRIGGER;
            az.freeze_time_us = now;
        } else {
            az.post_remaining = az.post_samples;
            az.state = LPC_ANALYZER_TRIGGERED;
        }
    } else if (st == LPC_ANALYZER_TRIGGERED) {
        if (az.post_remaining > 0) {
            az.post_remaining--;
        }
        if (az.post_remaining == 0) {
            az.state = LPC_ANALYZER_FROZEN;
            az.freeze_reason = LPC_FREEZE_TRIGGER;
            az.freeze_time_us = now;
        }
    }
}

#ifndef OOB_HOST_TEST
static void lpc_io_observer_cb(uint16_t port, uint8_t data, bool is_write, bool claimed)
{
    lpc_io_observe_at(port, data, is_write, claimed, analyzer_now_us());
}
#else
void lpc_analyzer_test_observe(uint16_t port, uint8_t data, bool is_write,
                               bool claimed, uint32_t time_us)
{
    test_now_us = time_us;
    lpc_io_observe_at(port, data, is_write, claimed, time_us);
}
#endif

void lpc_analyzer_init(void)
{
    uint32_t irq = analyzer_lock();
    memset(&az, 0, sizeof(az));
    /* Default to ARMED_HB_STALE so hang forensics work out of the box. */
    az.state = LPC_ANALYZER_ARMED_HB_STALE;
    az.post_samples = LPC_TRIGGER_DEFAULT_POST;
    analyzer_unlock(irq);

#ifndef OOB_HOST_TEST
    lpc_interface_set_io_observer(lpc_io_observer_cb);
#endif
}

void lpc_analyzer_clear(void)
{
    uint32_t irq = analyzer_lock();
    az.total_reads = 0;
    az.total_writes = 0;
    az.ring_written = 0;
    az.ring_dropped = 0;
    az.ring_head = 0;
    az.ring_count = 0;
    az.post_remaining = 0;
    az.freeze_reason = LPC_FREEZE_NONE;
    az.freeze_time_us = 0;
    for (uint32_t i = 0; i < LPC_WATCH_SLOTS; i++) {
        az.watches[i].hits = 0;
    }
    if (az.state == LPC_ANALYZER_FROZEN || az.state == LPC_ANALYZER_TRIGGERED) {
        az.state = LPC_ANALYZER_RUNNING;
    }
    analyzer_unlock(irq);
}

void lpc_analyzer_arm(lpc_analyzer_state_t mode, uint32_t post_samples)
{
    uint32_t irq = analyzer_lock();
    az.ring_written = 0;
    az.ring_dropped = 0;
    az.ring_head = 0;
    az.ring_count = 0;
    az.freeze_reason = LPC_FREEZE_NONE;
    az.freeze_time_us = 0;
    az.post_samples = post_samples;
    az.post_remaining = 0;
    for (uint32_t i = 0; i < LPC_WATCH_SLOTS; i++) {
        az.watches[i].hits = 0;
    }
    az.state = mode;
    analyzer_unlock(irq);
}

void lpc_analyzer_freeze(lpc_freeze_reason_t reason)
{
    uint32_t irq = analyzer_lock();
    if (az.state != LPC_ANALYZER_FROZEN) {
        az.state = LPC_ANALYZER_FROZEN;
        az.freeze_reason = reason;
        az.freeze_time_us = analyzer_now_us();
    }
    analyzer_unlock(irq);
}

bool lpc_analyzer_on_hb_stale(void)
{
    bool froze = false;
    uint32_t irq = analyzer_lock();
    if (az.state == LPC_ANALYZER_ARMED_HB_STALE) {
        az.state = LPC_ANALYZER_FROZEN;
        az.freeze_reason = LPC_FREEZE_HB_STALE;
        az.freeze_time_us = analyzer_now_us();
        froze = true;
    }
    analyzer_unlock(irq);
    return froze;
}

int lpc_analyzer_watch_add(uint16_t port, uint16_t mask, uint8_t dir_mask, lpc_watch_mode_t mode)
{
    int assigned = -1;
    uint32_t irq = analyzer_lock();
    for (uint32_t i = 0; i < LPC_WATCH_SLOTS; i++) {
        if (!az.watches[i].enabled) {
            az.watches[i].enabled = true;
            az.watches[i].port = port;
            az.watches[i].mask = mask;
            az.watches[i].dir_mask = dir_mask ? dir_mask : LPC_DIR_RW;
            az.watches[i].mode = (uint8_t)mode;
            az.watches[i].hits = 0;
            assigned = (int)i;
            break;
        }
    }
    analyzer_unlock(irq);
    return assigned;
}

bool lpc_analyzer_watch_del(uint8_t slot)
{
    if (slot >= LPC_WATCH_SLOTS) {
        return false;
    }
    uint32_t irq = analyzer_lock();
    bool was = az.watches[slot].enabled;
    memset(&az.watches[slot], 0, sizeof(az.watches[slot]));
    analyzer_unlock(irq);
    return was;
}

void lpc_analyzer_watch_clear(void)
{
    uint32_t irq = analyzer_lock();
    memset(az.watches, 0, sizeof(az.watches));
    analyzer_unlock(irq);
}

void lpc_analyzer_get_status(lpc_analyzer_status_t *out)
{
    if (!out) {
        return;
    }
    uint32_t irq = analyzer_lock();
    out->state = az.state;
    out->freeze_reason = az.freeze_reason;
    out->freeze_time_us = az.freeze_time_us;
    out->total_reads = az.total_reads;
    out->total_writes = az.total_writes;
    out->ring_written = az.ring_written;
    out->ring_dropped = az.ring_dropped;
    out->ring_count = az.ring_count;
    out->post_samples = az.post_samples;
    out->post_remaining = az.post_remaining;
    out->watch_active = 0;
    for (uint32_t i = 0; i < LPC_WATCH_SLOTS; i++) {
        out->watches[i] = az.watches[i];
        if (az.watches[i].enabled) {
            out->watch_active++;
        }
    }
    analyzer_unlock(irq);
}

uint32_t lpc_analyzer_read_log(lpc_io_entry_t *out, uint32_t max_entries,
                               uint32_t offset, uint32_t *total_out)
{
    uint32_t copied = 0;
    uint32_t irq = analyzer_lock();
    uint32_t count = az.ring_count;
    if (total_out) {
        *total_out = count;
    }
    if (out && max_entries > 0 && offset < count) {
        uint32_t oldest = (az.ring_head - count) & LPC_IO_RING_MASK;
        uint32_t avail = count - offset;
        uint32_t n = avail < max_entries ? avail : max_entries;
        for (uint32_t i = 0; i < n; i++) {
            uint32_t idx = (oldest + offset + i) & LPC_IO_RING_MASK;
            out[i] = az.ring[idx];
        }
        copied = n;
    }
    analyzer_unlock(irq);
    return copied;
}

const char *lpc_analyzer_state_str(lpc_analyzer_state_t s)
{
    switch (s) {
    case LPC_ANALYZER_IDLE: return "idle";
    case LPC_ANALYZER_RUNNING: return "running";
    case LPC_ANALYZER_ARMED_HB_STALE: return "armed_hb_stale";
    case LPC_ANALYZER_ARMED_TRIGGER: return "armed_trigger";
    case LPC_ANALYZER_TRIGGERED: return "triggered";
    case LPC_ANALYZER_FROZEN: return "frozen";
    default: return "unknown";
    }
}

const char *lpc_analyzer_freeze_str(lpc_freeze_reason_t r)
{
    switch (r) {
    case LPC_FREEZE_NONE: return "none";
    case LPC_FREEZE_MANUAL: return "manual";
    case LPC_FREEZE_TRIGGER: return "trigger";
    case LPC_FREEZE_HB_STALE: return "hb_stale";
    default: return "unknown";
    }
}

const char *lpc_watch_mode_str(lpc_watch_mode_t m)
{
    switch (m) {
    case LPC_WATCH_LOG: return "log";
    case LPC_WATCH_TRIGGER: return "trigger";
    case LPC_WATCH_IGNORE: return "ignore";
    default: return "unknown";
    }
}
