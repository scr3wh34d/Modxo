/*
SPDX short identifier: BSD-2-Clause
BSD 2-Clause License

Passive PIO1 full-cycle LPC tap with DMA ping-pong ring and CDC1 streaming
(Phase 2 / Option B). Suspends WS2812 during capture; leaves pio0 emulation
and pio1 SERIRQ (SM2) completely untouched.
*/
#pragma once

#include <stdbool.h>
#include <stdint.h>

#define LPC_TAP_HALF_RECORDS 1024u /* 1024 * 8B = 8 KB per half; 16 KB total */
#define LPC_TAP_TOTAL_RECORDS (LPC_TAP_HALF_RECORDS * 2u)

/* Cycle type filter bitmask */
#define LPC_TAP_CYC_IO  (1u << 0)
#define LPC_TAP_CYC_MEM (1u << 1)
#define LPC_TAP_CYC_ALL (LPC_TAP_CYC_IO | LPC_TAP_CYC_MEM)

/* Binary stream frame magic (little-endian 0x55AA -> bytes AA 55) */
#define LPC_TAP_FRAME_MAGIC_0 0xAAu
#define LPC_TAP_FRAME_MAGIC_1 0x55u

typedef enum {
    LPC_TAP_IDLE = 0,
    LPC_TAP_RING = 1,   /* Ping-pong SRAM ring; dump via `lpc tap dump` */
    LPC_TAP_STREAM = 2, /* Live framed binary stream over CDC1 */
    LPC_TAP_FROZEN = 3, /* Stopped/frozen with valid SRAM capture buffer */
} lpc_tap_state_t;

typedef struct {
    uint32_t addr; /* 16-bit IO port or 32-bit Mem/Flash address */
    uint32_t meta; /* [31:28]=CYCTYPE+DIR, [27:0]=7 post-addr nibbles */
} lpc_tap_record_t;

typedef struct {
    lpc_tap_state_t state;
    uint8_t cyc_mask;
    bool filter_enabled;
    uint32_t filter_addr;
    uint32_t filter_mask;
    uint32_t half_flips;
    uint32_t dma_overruns;
    uint32_t stream_frames;
    uint32_t stream_drops;
    uint32_t valid_records;
    bool ws2812_suspended;
} lpc_tap_status_t;

void lpc_tap_init(void);
bool lpc_tap_start(uint8_t cyc_mask, bool stream_mode);
void lpc_tap_stop(bool resume_leds);
void lpc_tap_on_hb_stale(void);
void lpc_tap_set_filter(uint32_t addr, uint32_t mask, bool enable);
void lpc_tap_get_status(lpc_tap_status_t *out);

bool lpc_tap_is_streaming(void);
void lpc_tap_poll(void);

/*
 * Read up to max_records from the captured ping-pong SRAM buffer (oldest->newest).
 * Best called when stopped/frozen; safe to call anytime.
 */
uint32_t lpc_tap_read_records(lpc_tap_record_t *out, uint32_t max_records,
                              uint32_t offset, uint32_t *total_out);

/* Helper: CRC-16/CCITT-FALSE for stream frames. */
uint16_t lpc_tap_crc16(const uint8_t *data, uint32_t len);

const char *lpc_tap_state_str(lpc_tap_state_t s);
