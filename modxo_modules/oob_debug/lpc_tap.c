/*
SPDX short identifier: BSD-2-Clause
BSD 2-Clause License

Passive PIO1 full-cycle LPC tap with chained ping-pong DMA and CDC1 streaming.
*/
#include <lpc_tap.h>

#include <string.h>

#ifndef OOB_HOST_TEST
#include <hardware/dma.h>
#include <hardware/irq.h>
#include <hardware/pio.h>
#include <hardware/sync.h>
#include <lpc_tap.pio.h>
#include <pico/stdlib.h>
#include <tusb.h>
#include <ws2812.h>

#define TAP_PIO pio1
#define TAP_SM  0u /* Uses ws2812 SM0 while ws2812 is suspended; serirq stays on SM2 */
#define OOB_CDC_ITF 1
#endif

static lpc_tap_record_t tap_buf[2][LPC_TAP_HALF_RECORDS];

static struct {
    volatile lpc_tap_state_t state;
    uint8_t cyc_mask;
    bool filter_enabled;
    uint32_t filter_addr;
    uint32_t filter_mask;

    volatile uint32_t half_flips;
    volatile uint32_t dma_overruns;
    volatile bool buf_ready[2];
    uint32_t stream_frames;
    uint32_t stream_drops;
    uint16_t stream_seq;

    uint32_t frozen_valid;
    uint32_t frozen_write_idx; /* 0..LPC_TAP_TOTAL_RECORDS-1 */

#ifndef OOB_HOST_TEST
    uint pio_offset;
    bool pio_loaded;
    int dma_ch[2];
    bool dma_claimed;
    bool irq_installed;
#endif
} tap;

uint16_t lpc_tap_crc16(const uint8_t *data, uint32_t len)
{
    uint16_t crc = 0xFFFFu;
    for (uint32_t i = 0; i < len; i++) {
        crc ^= (uint16_t)data[i] << 8;
        for (int b = 0; b < 8; b++) {
            if (crc & 0x8000u) {
                crc = (uint16_t)((crc << 1) ^ 0x1021u);
            } else {
                crc <<= 1;
            }
        }
    }
    return crc;
}

static inline bool record_matches_filter(const lpc_tap_record_t *rec)
{
    uint8_t cyc = (uint8_t)(rec->meta >> 28);
    bool is_mem = (cyc & 0x4u) != 0;
    if (is_mem && !(tap.cyc_mask & LPC_TAP_CYC_MEM)) {
        return false;
    }
    if (!is_mem && !(tap.cyc_mask & LPC_TAP_CYC_IO)) {
        return false;
    }
    if (tap.filter_enabled) {
        if ((rec->addr & tap.filter_mask) != (tap.filter_addr & tap.filter_mask)) {
            return false;
        }
    }
    return true;
}

#ifndef OOB_HOST_TEST
static void __isr lpc_tap_dma_irq_handler(void)
{
    for (int i = 0; i < 2; i++) {
        if (tap.dma_ch[i] < 0) {
            continue;
        }
        uint32_t mask = 1u << (uint32_t)tap.dma_ch[i];
        if (dma_hw->ints1 & mask) {
            dma_hw->ints1 = mask;
            /* Re-arm write address for next chained pass before the peer finishes. */
            dma_channel_set_write_addr((uint)tap.dma_ch[i], tap_buf[i], false);
            dma_channel_set_trans_count((uint)tap.dma_ch[i], LPC_TAP_HALF_RECORDS * 2u, false);
            tap.half_flips++;
            if (tap.state == LPC_TAP_STREAM) {
                if (tap.buf_ready[i]) {
                    tap.dma_overruns++;
                }
                tap.buf_ready[i] = true;
            }
        }
    }
}

static void tap_stop_hw(void)
{
    if (tap.dma_claimed) {
        for (int i = 0; i < 2; i++) {
            dma_channel_set_irq1_enabled((uint)tap.dma_ch[i], false);
        }
        /* Snapshot write position before aborting DMA. */
        uint32_t active_idx = 0;
        uint32_t active_done = 0;
        for (int i = 0; i < 2; i++) {
            if (dma_channel_is_busy((uint)tap.dma_ch[i])) {
                uint32_t rem_words = dma_hw->ch[tap.dma_ch[i]].transfer_count;
                uint32_t total_words = LPC_TAP_HALF_RECORDS * 2u;
                active_idx = (uint32_t)i;
                active_done = (rem_words <= total_words) ? ((total_words - rem_words) / 2u) : 0u;
                break;
            }
        }
        for (int i = 0; i < 2; i++) {
            dma_channel_abort((uint)tap.dma_ch[i]);
        }
        uint32_t pos = active_idx * LPC_TAP_HALF_RECORDS + active_done;
        if (pos >= LPC_TAP_TOTAL_RECORDS) {
            pos = 0;
        }
        tap.frozen_write_idx = pos;
        if (tap.half_flips >= 2u) {
            tap.frozen_valid = LPC_TAP_TOTAL_RECORDS;
        } else {
            uint32_t approx = tap.half_flips * LPC_TAP_HALF_RECORDS + active_done;
            tap.frozen_valid = approx > LPC_TAP_TOTAL_RECORDS ? LPC_TAP_TOTAL_RECORDS : approx;
        }
    }

    pio_sm_set_enabled(TAP_PIO, TAP_SM, false);
    pio_sm_clear_fifos(TAP_PIO, TAP_SM);

    if (tap.pio_loaded) {
        pio_remove_program(TAP_PIO, &lpc_tap_program, tap.pio_offset);
        tap.pio_loaded = false;
    }
}
#endif

void lpc_tap_init(void)
{
    memset(&tap, 0, sizeof(tap));
    tap.state = LPC_TAP_IDLE;
    tap.cyc_mask = LPC_TAP_CYC_ALL;
#ifndef OOB_HOST_TEST
    tap.dma_ch[0] = -1;
    tap.dma_ch[1] = -1;
#endif
}

bool lpc_tap_start(uint8_t cyc_mask, bool stream_mode)
{
    if (cyc_mask == 0) {
        cyc_mask = LPC_TAP_CYC_ALL;
    }
    if (tap.state == LPC_TAP_RING || tap.state == LPC_TAP_STREAM) {
        lpc_tap_stop(false);
    }

    tap.cyc_mask = cyc_mask;
    tap.half_flips = 0;
    tap.dma_overruns = 0;
    tap.buf_ready[0] = false;
    tap.buf_ready[1] = false;
    tap.stream_frames = 0;
    tap.stream_drops = 0;
    tap.stream_seq = 0;
    tap.frozen_valid = 0;
    tap.frozen_write_idx = 0;

#ifndef OOB_HOST_TEST
    /* Suspend WS2812 to free PIO1 SM0/SM1 + 4 instruction slots (serirq stays on SM2). */
    ws2812_suspend_for_capture();

    if (!pio_can_add_program(TAP_PIO, &lpc_tap_program)) {
        ws2812_resume_after_capture();
        return false;
    }
    tap.pio_offset = pio_add_program(TAP_PIO, &lpc_tap_program);
    tap.pio_loaded = true;

    if (!tap.dma_claimed) {
        tap.dma_ch[0] = dma_claim_unused_channel(false);
        tap.dma_ch[1] = dma_claim_unused_channel(false);
        if (tap.dma_ch[0] < 0 || tap.dma_ch[1] < 0) {
            if (tap.dma_ch[0] >= 0) dma_channel_unclaim((uint)tap.dma_ch[0]);
            if (tap.dma_ch[1] >= 0) dma_channel_unclaim((uint)tap.dma_ch[1]);
            tap.dma_ch[0] = -1;
            tap.dma_ch[1] = -1;
            pio_remove_program(TAP_PIO, &lpc_tap_program, tap.pio_offset);
            tap.pio_loaded = false;
            ws2812_resume_after_capture();
            return false;
        }
        tap.dma_claimed = true;
    }

    if (!tap.irq_installed) {
        irq_add_shared_handler(DMA_IRQ_1, lpc_tap_dma_irq_handler, PICO_SHARED_IRQ_HANDLER_DEFAULT_ORDER_PRIORITY);
        irq_set_enabled(DMA_IRQ_1, true);
        tap.irq_installed = true;
    }

    lpc_tap_program_init(TAP_PIO, TAP_SM, tap.pio_offset);

    for (int i = 0; i < 2; i++) {
        dma_channel_config c = dma_channel_get_default_config((uint)tap.dma_ch[i]);
        channel_config_set_transfer_data_size(&c, DMA_SIZE_32);
        channel_config_set_read_increment(&c, false);
        channel_config_set_write_increment(&c, true);
        channel_config_set_dreq(&c, pio_get_dreq(TAP_PIO, TAP_SM, false));
        channel_config_set_chain_to(&c, (uint)tap.dma_ch[1 - i]);

        dma_channel_configure(
            (uint)tap.dma_ch[i],
            &c,
            tap_buf[i],
            &TAP_PIO->rxf[TAP_SM],
            LPC_TAP_HALF_RECORDS * 2u,
            false);
        dma_hw->ints1 = 1u << (uint32_t)tap.dma_ch[i];
        dma_channel_set_irq1_enabled((uint)tap.dma_ch[i], true);
    }

    tap.state = stream_mode ? LPC_TAP_STREAM : LPC_TAP_RING;
    dma_channel_start((uint)tap.dma_ch[0]);
    pio_sm_set_enabled(TAP_PIO, TAP_SM, true);
#else
    tap.state = stream_mode ? LPC_TAP_STREAM : LPC_TAP_RING;
#endif
    return true;
}

void lpc_tap_stop(bool resume_leds)
{
    if (tap.state == LPC_TAP_RING || tap.state == LPC_TAP_STREAM) {
#ifndef OOB_HOST_TEST
        tap_stop_hw();
        if (resume_leds) {
            ws2812_resume_after_capture();
        }
#else
        (void)resume_leds;
#endif
        tap.state = LPC_TAP_FROZEN;
    } else if (resume_leds) {
#ifndef OOB_HOST_TEST
        ws2812_resume_after_capture();
#endif
    }
}

void lpc_tap_on_hb_stale(void)
{
    if (tap.state == LPC_TAP_RING) {
        lpc_tap_stop(true);
    }
}

void lpc_tap_set_filter(uint32_t addr, uint32_t mask, bool enable)
{
    tap.filter_addr = addr;
    tap.filter_mask = mask;
    tap.filter_enabled = enable;
}

void lpc_tap_get_status(lpc_tap_status_t *out)
{
    if (!out) {
        return;
    }
    out->state = tap.state;
    out->cyc_mask = tap.cyc_mask;
    out->filter_enabled = tap.filter_enabled;
    out->filter_addr = tap.filter_addr;
    out->filter_mask = tap.filter_mask;
    out->half_flips = tap.half_flips;
    out->dma_overruns = tap.dma_overruns;
    out->stream_frames = tap.stream_frames;
    out->stream_drops = tap.stream_drops;
    out->valid_records = tap.frozen_valid;
#ifndef OOB_HOST_TEST
    out->ws2812_suspended = ws2812_is_suspended();
#else
    out->ws2812_suspended = (tap.state == LPC_TAP_RING || tap.state == LPC_TAP_STREAM);
#endif
}

bool lpc_tap_is_streaming(void)
{
    return tap.state == LPC_TAP_STREAM;
}

void lpc_tap_poll(void)
{
#ifndef OOB_HOST_TEST
    if (tap.state != LPC_TAP_STREAM) {
        return;
    }
    if (!tud_cdc_n_connected(OOB_CDC_ITF)) {
        lpc_tap_stop(true);
        return;
    }

    /* Any 'q' or Ctrl-C from host exits stream mode back to OOB text prompt. */
    while (tud_cdc_n_available(OOB_CDC_ITF)) {
        char c = 0;
        if (tud_cdc_n_read(OOB_CDC_ITF, &c, 1) == 1) {
            if (c == 'q' || c == 'Q' || c == 0x03) {
                lpc_tap_stop(true);
                const char *bye = "\r\nOK lpc tap stop\r\n";
                tud_cdc_n_write(OOB_CDC_ITF, bye, strlen(bye));
                tud_cdc_n_write_flush(OOB_CDC_ITF);
                return;
            }
        }
    }

    /* Drain any completed half-buffer into framed binary chunks (max 32 records/frame). */
    for (int b = 0; b < 2; b++) {
        if (!tap.buf_ready[b]) {
            continue;
        }
        enum { CHUNK_RECS = 32 };
        uint8_t frame[8 + CHUNK_RECS * sizeof(lpc_tap_record_t) + 2];
        uint16_t count = 0;

        for (uint32_t i = 0; i < LPC_TAP_HALF_RECORDS; i++) {
            const lpc_tap_record_t *rec = &tap_buf[b][i];
            if (!record_matches_filter(rec)) {
                continue;
            }
            memcpy(&frame[8 + count * sizeof(lpc_tap_record_t)], rec, sizeof(lpc_tap_record_t));
            count++;

            if (count == CHUNK_RECS || i + 1u == LPC_TAP_HALF_RECORDS) {
                uint32_t payload_bytes = (uint32_t)count * sizeof(lpc_tap_record_t);
                uint32_t total_bytes = 8u + payload_bytes + 2u;
                if (tud_cdc_n_write_available(OOB_CDC_ITF) >= total_bytes) {
                    frame[0] = LPC_TAP_FRAME_MAGIC_0;
                    frame[1] = LPC_TAP_FRAME_MAGIC_1;
                    frame[2] = (uint8_t)(tap.stream_seq & 0xFFu);
                    frame[3] = (uint8_t)(tap.stream_seq >> 8);
                    frame[4] = (uint8_t)(count & 0xFFu);
                    frame[5] = (uint8_t)(count >> 8);
                    uint16_t drops16 = tap.stream_drops > 0xFFFFu ? 0xFFFFu : (uint16_t)tap.stream_drops;
                    frame[6] = (uint8_t)(drops16 & 0xFFu);
                    frame[7] = (uint8_t)(drops16 >> 8);
                    uint16_t crc = lpc_tap_crc16(frame, 8u + payload_bytes);
                    frame[8u + payload_bytes] = (uint8_t)(crc & 0xFFu);
                    frame[8u + payload_bytes + 1u] = (uint8_t)(crc >> 8);
                    tud_cdc_n_write(OOB_CDC_ITF, frame, total_bytes);
                    tud_cdc_n_write_flush(OOB_CDC_ITF);
                    tap.stream_seq++;
                    tap.stream_frames++;
                } else {
                    tap.stream_drops += count;
                }
                count = 0;
            }
        }
        tap.buf_ready[b] = false;
    }
#endif
}

uint32_t lpc_tap_read_records(lpc_tap_record_t *out, uint32_t max_records,
                              uint32_t offset, uint32_t *total_out)
{
    uint32_t valid = tap.frozen_valid;
    if (total_out) {
        *total_out = valid;
    }
    if (!out || max_records == 0 || offset >= valid) {
        return 0;
    }

    uint32_t oldest = (tap.frozen_write_idx + LPC_TAP_TOTAL_RECORDS - valid) % LPC_TAP_TOTAL_RECORDS;
    uint32_t copied = 0;
    uint32_t matched = 0;

    for (uint32_t i = 0; i < valid && copied < max_records; i++) {
        uint32_t pos = (oldest + i) % LPC_TAP_TOTAL_RECORDS;
        const lpc_tap_record_t *rec = &tap_buf[pos / LPC_TAP_HALF_RECORDS][pos % LPC_TAP_HALF_RECORDS];
        if (!record_matches_filter(rec)) {
            continue;
        }
        if (matched >= offset) {
            out[copied++] = *rec;
        }
        matched++;
    }
    return copied;
}

const char *lpc_tap_state_str(lpc_tap_state_t s)
{
    switch (s) {
    case LPC_TAP_IDLE: return "idle";
    case LPC_TAP_RING: return "ring";
    case LPC_TAP_STREAM: return "stream";
    case LPC_TAP_FROZEN: return "frozen";
    default: return "unknown";
    }
}
