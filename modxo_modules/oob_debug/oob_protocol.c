/*
SPDX short identifier: BSD-2-Clause
BSD 2-Clause License

Line-oriented control protocol. This file is written to also build on a host
(with OOB_HOST_TEST) so parsing / confirm gating can be unit-tested without
hardware.
*/
#include <oob_debug.h>
#include <lpc_analyzer.h>
#include <lpc_tap.h>

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

#ifndef OOB_HOST_TEST
#include <pico/stdlib.h>
#include <modxo_pinout.h>
#include <post_capture.h>
#include <uart_16550.h>
#ifndef XBOX_SMBUS_SDA
#define XBOX_SMBUS_SDA EXPANSION_PORT_I2C_SDA
#endif
#ifndef XBOX_SMBUS_SCL
#define XBOX_SMBUS_SCL EXPANSION_PORT_I2C_SCL
#endif
#endif

static const char *smbus_err_str(smbus_result_t r)
{
    switch (r) {
    case SMBUS_OK: return "ok";
    case SMBUS_ERR_TIMEOUT: return "timeout";
    case SMBUS_ERR_NACK: return "nack";
    case SMBUS_ERR_ARB_LOST: return "arb_lost";
    case SMBUS_ERR_BUS_BUSY: return "bus_busy";
    case SMBUS_ERR_INVALID: return "invalid";
    default: return "error";
    }
}

static void skip_ws(const char **p)
{
    while (**p && isspace((unsigned char)**p)) {
        (*p)++;
    }
}

static int match_cmd(const char **p, const char *cmd)
{
    size_t n = strlen(cmd);
    if (strncasecmp(*p, cmd, n) != 0) {
        return 0;
    }
    char next = (*p)[n];
    if (next != '\0' && !isspace((unsigned char)next)) {
        return 0;
    }
    *p += n;
    skip_ws(p);
    return 1;
}

static int parse_u8(const char **p, uint8_t *out)
{
    char *end = NULL;
    skip_ws(p);
    unsigned long v = strtoul(*p, &end, 0);
    if (end == *p || v > 0xFFul) {
        return 0;
    }
    *out = (uint8_t)v;
    *p = end;
    skip_ws(p);
    return 1;
}

static int parse_u16(const char **p, uint16_t *out)
{
    char *end = NULL;
    skip_ws(p);
    unsigned long v = strtoul(*p, &end, 0);
    if (end == *p || v > 0xFFFFul) {
        return 0;
    }
    *out = (uint16_t)v;
    *p = end;
    skip_ws(p);
    return 1;
}

static int parse_u32(const char **p, uint32_t *out)
{
    char *end = NULL;
    skip_ws(p);
    unsigned long v = strtoul(*p, &end, 0);
    if (end == *p) {
        return 0;
    }
    *out = (uint32_t)v;
    *p = end;
    skip_ws(p);
    return 1;
}

static bool has_confirm(const char *p)
{
    skip_ws(&p);
    if (*p == '\0') {
        return false;
    }
    if (strcasecmp(p, OOB_CONFIRM_TOKEN) == 0) {
        return true;
    }
    /* Also accept --confirm as a flag-style token */
    if (strcasecmp(p, "--confirm") == 0) {
        return true;
    }
    return false;
}

static void fill_help(oob_cmd_result_t *out)
{
    snprintf(out->reply, sizeof(out->reply),
             "OK commands:\r\n"
             "  help\r\n"
             "  status\r\n"
             "  heartbeat\r\n"
             "  hb-stale <ms>     (0 disables unsolicited HB-STALE)\r\n"
             "  post             (dump port 0x80 POST capture)\r\n"
             "  post clear       (reset first+recent buffers)\r\n"
             "  com1             (COM1 drop counters + UART regs)\r\n"
             "  com1 clear       (reset COM1 dropped-byte counter)\r\n"
             "  lpc status|log|watch|arm|freeze|clear|count\r\n"
             "  lpc tap start|stop|status|filter|dump\r\n"
             "  smbus scan\r\n"
             "  smbus read <addr7> <reg>\r\n"
             "  smbus write <addr7> <reg> <val>\r\n"
             "  reset CONFIRM    (PIC 0x10 reg 0x02 = 0x01)\r\n"
             "  cycle CONFIRM    (PIC 0x10 reg 0x02 = 0x40)\r\n"
             "  off CONFIRM      (PIC 0x10 reg 0x02 = 0x80)\r\n"
             "Notes: addr is 7-bit hex/dec; destructive cmds need CONFIRM.\r\n"
             "Heartbeat LPC port: 0x%04X; POST LPC port: 0x%04X\r\n",
             LPC_HEARTBEAT_PORT, 0x0080);
    out->ok = true;
}

#ifndef OOB_HOST_TEST
/* Append "CODE@+RELUS " entries; RELUS is us since the first sample in the list. */
static char *append_post_list(char *p, size_t *left, const post_entry_t *entries, uint8_t n)
{
    if (n == 0 || *left == 0) {
        return p;
    }
    uint32_t t0 = entries[0].time_us;
    for (uint8_t i = 0; i < n; i++) {
        uint32_t rel = entries[i].time_us - t0;
        int w = snprintf(p, *left, "%02X@+%u%s",
                         entries[i].code, rel, (i + 1 < n) ? " " : "");
        if (w < 0 || (size_t)w >= *left) {
            *left = 0;
            return p;
        }
        p += w;
        *left -= (size_t)w;
    }
    return p;
}

static void fill_post(oob_cmd_result_t *out)
{
    post_capture_state_t snap;
    post_capture_snapshot(&snap);
    uint32_t now = time_us_32();
    uint32_t age_ms = snap.have_write ? (now - snap.last_write_us) / 1000u : 0xFFFFFFFFu;

    char *p = out->reply;
    size_t left = sizeof(out->reply);
    int n = snprintf(p, left,
                     "OK post count=%u last=0x%02X age_ms=%u\r\n"
                     "first n=%u: ",
                     snap.count, snap.last_code, age_ms, snap.first_n);
    if (n < 0 || (size_t)n >= left) {
        out->ok = false;
        return;
    }
    p += n;
    left -= (size_t)n;
    p = append_post_list(p, &left, snap.first, snap.first_n);
    if (left < 32) {
        out->ok = false;
        return;
    }
    n = snprintf(p, left, "\r\nrecent n=%u: ", snap.ring_n);
    if (n < 0 || (size_t)n >= left) {
        out->ok = false;
        return;
    }
    p += n;
    left -= (size_t)n;
    p = append_post_list(p, &left, snap.ring, snap.ring_n);
    if (left < 8) {
        out->ok = false;
        return;
    }
    snprintf(p, left, "\r\nOK\r\n");
    out->ok = true;
}

static void fill_status(oob_cmd_result_t *out)
{
    const heartbeat_state_t *hb = heartbeat_get_state();
    const post_capture_state_t *post = post_capture_get_state();
    uint32_t now = time_us_32();
    uint32_t hb_age = hb->have_write ? (now - hb->last_write_us) / 1000u : 0xFFFFFFFFu;
    uint32_t lpc_age = (now - hb->last_lpc_activity_us) / 1000u;

    uint8_t pic_ver = 0;
    uint8_t tcpu = 0;
    uint8_t tamb = 0;
    smbus_result_t rv = smbus_read_byte(XBOX_PIC_ADDR, PIC_REG_VERSION, &pic_ver);
    smbus_result_t rc = smbus_read_byte(XBOX_PIC_ADDR, PIC_REG_TEMP_CPU, &tcpu);
    smbus_result_t ra = smbus_read_byte(XBOX_PIC_ADDR, PIC_REG_TEMP_AMB, &tamb);

    /* Append new fields only at the end; keep prior order for oob.py parsers. */
    snprintf(out->reply, sizeof(out->reply),
             "OK status\r\n"
             "  pic_version=0x%02X (%s)\r\n"
             "  temp_cpu=%u (%s) temp_amb=%u (%s)\r\n"
             "  heartbeat_port=0x%04X last=0x%02X age_ms=%u have=%u\r\n"
             "  lpc_age_ms=%u hb_stale_ms=%u\r\n"
             "  smbus_pins=GP%u/GP%u (open-drain, no pico pull-ups)\r\n"
             "  post_count=%u post_last=0x%02X\r\n"
             "  com1_dropped=%u com1_drop_mode=%u\r\n",
             pic_ver, smbus_err_str(rv),
             tcpu, smbus_err_str(rc), tamb, smbus_err_str(ra),
             LPC_HEARTBEAT_PORT, hb->last_value, hb_age, (unsigned)hb->have_write,
             lpc_age, hb->stale_timeout_ms,
             (unsigned)XBOX_SMBUS_SDA, (unsigned)XBOX_SMBUS_SCL,
             post->count, post->last_code,
             (unsigned)uart_16550_get_dropped_bytes(),
             (unsigned)uart_16550_get_drop_mode());
    out->ok = true;
    out->needs_smbus = true;
}

static void fill_com1(oob_cmd_result_t *out)
{
    uart_16550_regs_t r;
    uart_16550_get_regs(&r);
    snprintf(out->reply, sizeof(out->reply),
             "OK com1 dropped=%u drop_mode=%u\r\n"
             "  LCR=0x%02X IER=0x%02X FCR=0x%02X DLL=0x%02X DLM=0x%02X\r\n",
             (unsigned)r.dropped_bytes, (unsigned)r.drop_mode,
             r.lcr, r.ier, r.fcr, r.dll, r.dlm);
    out->ok = true;
}

static void fill_heartbeat(oob_cmd_result_t *out)
{
    const heartbeat_state_t *hb = heartbeat_get_state();
    uint32_t now = time_us_32();
    uint32_t hb_age = hb->have_write ? (now - hb->last_write_us) / 1000u : 0xFFFFFFFFu;
    uint32_t lpc_age = (now - hb->last_lpc_activity_us) / 1000u;
    snprintf(out->reply, sizeof(out->reply),
             "OK heartbeat last=0x%02X age_ms=%u have=%u lpc_age_ms=%u stale_ms=%u\r\n",
             hb->last_value, hb_age, (unsigned)hb->have_write, lpc_age, hb->stale_timeout_ms);
    out->ok = true;
}

static void do_scan(oob_cmd_result_t *out)
{
    char *p = out->reply;
    size_t left = sizeof(out->reply);
    int n = snprintf(p, left, "OK smbus scan:");
    if (n < 0 || (size_t)n >= left) {
        out->ok = false;
        return;
    }
    p += n;
    left -= (size_t)n;

    for (uint8_t addr = 0x08; addr < 0x78; addr++) {
        if (smbus_probe(addr) == SMBUS_OK) {
            n = snprintf(p, left, " 0x%02X", addr);
            if (n < 0 || (size_t)n >= left) {
                break;
            }
            p += n;
            left -= (size_t)n;
        }
    }
    snprintf(p, left, "\r\n");
    out->ok = true;
    out->needs_smbus = true;
}

static void do_power(oob_cmd_result_t *out, uint8_t cmd, const char *name, const char *rest)
{
    if (!has_confirm(rest)) {
        snprintf(out->reply, sizeof(out->reply),
                 "ERR %s requires CONFIRM (e.g. '%s CONFIRM')\r\n", name, name);
        out->ok = false;
        return;
    }
    /* PIC SMBus power command only — do not touch LPC (quiet mode broke PrometheOS). */
    smbus_result_t r = smbus_write_byte(XBOX_PIC_ADDR, PIC_REG_POWER_CTRL, cmd);
    if (r == SMBUS_OK) {
        snprintf(out->reply, sizeof(out->reply),
                 "OK %s wrote PIC 0x%02X reg 0x%02X val 0x%02X\r\n",
                 name, XBOX_PIC_ADDR, PIC_REG_POWER_CTRL, cmd);
        out->ok = true;
    } else {
        snprintf(out->reply, sizeof(out->reply), "ERR %s failed: %s\r\n", name, smbus_err_str(r));
        out->ok = false;
    }
    out->needs_smbus = true;
}
#else
/* Host-test stubs: no SMBus, still exercise confirm gating and parsing. */
static void fill_status(oob_cmd_result_t *out)
{
    snprintf(out->reply, sizeof(out->reply), "OK status (host-test stub)\r\n");
    out->ok = true;
}
static void fill_heartbeat(oob_cmd_result_t *out)
{
    snprintf(out->reply, sizeof(out->reply), "OK heartbeat (host-test stub)\r\n");
    out->ok = true;
}
static void fill_post(oob_cmd_result_t *out)
{
    snprintf(out->reply, sizeof(out->reply),
             "OK post count=0 last=0x00 age_ms=4294967295\r\n"
             "first n=0: \r\n"
             "recent n=0: \r\n"
             "OK\r\n");
    out->ok = true;
}
static void fill_com1(oob_cmd_result_t *out)
{
    snprintf(out->reply, sizeof(out->reply),
             "OK com1 dropped=0 drop_mode=0\r\n"
             "  LCR=0x00 IER=0x00 FCR=0x00 DLL=0x00 DLM=0x00\r\n");
    out->ok = true;
}
static void do_scan(oob_cmd_result_t *out)
{
    snprintf(out->reply, sizeof(out->reply), "OK smbus scan: (host-test stub)\r\n");
    out->ok = true;
}
static void do_power(oob_cmd_result_t *out, uint8_t cmd, const char *name, const char *rest)
{
    (void)cmd;
    if (!has_confirm(rest)) {
        snprintf(out->reply, sizeof(out->reply),
                 "ERR %s requires CONFIRM (e.g. '%s CONFIRM')\r\n", name, name);
        out->ok = false;
        return;
    }
    snprintf(out->reply, sizeof(out->reply), "OK %s (host-test stub)\r\n", name);
    out->ok = true;
}
#endif

static void fill_lpc_status(oob_cmd_result_t *out)
{
    lpc_analyzer_status_t st;
    lpc_analyzer_get_status(&st);

    char *p = out->reply;
    size_t left = sizeof(out->reply);
    int n = snprintf(p, left,
                     "OK lpc status state=%s freeze=%s ring=%u/%u written=%u dropped=%u "
                     "reads=%u writes=%u post=%u rem=%u watches=%u\r\n",
                     lpc_analyzer_state_str(st.state),
                     lpc_analyzer_freeze_str(st.freeze_reason),
                     st.ring_count, (unsigned)LPC_IO_RING_SIZE,
                     st.ring_written, st.ring_dropped,
                     st.total_reads, st.total_writes,
                     st.post_samples, st.post_remaining,
                     (unsigned)st.watch_active);
    if (n < 0 || (size_t)n >= left) {
        out->ok = false;
        return;
    }
    p += n;
    left -= (size_t)n;

    for (uint32_t i = 0; i < LPC_WATCH_SLOTS; i++) {
        if (!st.watches[i].enabled) {
            continue;
        }
        const char *dir = (st.watches[i].dir_mask == LPC_DIR_READ) ? "r" :
                          (st.watches[i].dir_mask == LPC_DIR_WRITE) ? "w" : "rw";
        n = snprintf(p, left, "  watch[%u] port=0x%04X mask=0x%04X dir=%s mode=%s hits=%u\r\n",
                     i, st.watches[i].port, st.watches[i].mask, dir,
                     lpc_watch_mode_str((lpc_watch_mode_t)st.watches[i].mode),
                     st.watches[i].hits);
        if (n < 0 || (size_t)n >= left) {
            break;
        }
        p += n;
        left -= (size_t)n;
    }
    out->ok = true;
}

static void fill_lpc_count(oob_cmd_result_t *out)
{
    lpc_analyzer_status_t st;
    lpc_analyzer_get_status(&st);

    char *p = out->reply;
    size_t left = sizeof(out->reply);
    int n = snprintf(p, left, "OK lpc count reads=%u writes=%u ring=%u dropped=%u\r\n",
                     st.total_reads, st.total_writes, st.ring_count, st.ring_dropped);
    if (n < 0 || (size_t)n >= left) {
        out->ok = false;
        return;
    }
    p += n;
    left -= (size_t)n;

    for (uint32_t i = 0; i < LPC_WATCH_SLOTS; i++) {
        if (!st.watches[i].enabled) {
            continue;
        }
        n = snprintf(p, left, "  watch[%u] port=0x%04X mask=0x%04X hits=%u\r\n",
                     i, st.watches[i].port, st.watches[i].mask, st.watches[i].hits);
        if (n < 0 || (size_t)n >= left) {
            break;
        }
        p += n;
        left -= (size_t)n;
    }
    out->ok = true;
}

static void fill_lpc_log(oob_cmd_result_t *out, uint32_t req_count, bool has_offset, uint32_t offset)
{
    /* Cap per-page entries so formatted output fits inside reply[2048]. */
    enum { MAX_PAGE = 48 };
    if (req_count == 0) {
        req_count = 32;
    }
    if (req_count > MAX_PAGE) {
        req_count = MAX_PAGE;
    }

    uint32_t total = 0;
    lpc_analyzer_read_log(NULL, 0, 0, &total);
    if (!has_offset) {
        offset = (total > req_count) ? (total - req_count) : 0;
    }

    lpc_io_entry_t page[MAX_PAGE];
    uint32_t got = lpc_analyzer_read_log(page, req_count, offset, &total);

    char *p = out->reply;
    size_t left = sizeof(out->reply);
    int n = snprintf(p, left, "OK lpc log total=%u offset=%u n=%u\r\n", total, offset, got);
    if (n < 0 || (size_t)n >= left) {
        out->ok = false;
        return;
    }
    p += n;
    left -= (size_t)n;

    uint32_t t0 = got ? page[0].time_us : 0;
    for (uint32_t i = 0; i < got; i++) {
        uint32_t rel = page[i].time_us - t0;
        char dir = (page[i].flags & LPC_IO_FLAG_WRITE) ? 'W' : 'R';
        char clm = (page[i].flags & LPC_IO_FLAG_CLAIMED) ? 'C' : '-';
        char hit = (page[i].flags & LPC_IO_FLAG_WATCH_HIT) ? '*' : '-';
        n = snprintf(p, left, "%u +%u %c %04X %02X %c%c\r\n",
                     offset + i, rel, dir, page[i].port, page[i].data, clm, hit);
        if (n < 0 || (size_t)n >= left) {
            break;
        }
        p += n;
        left -= (size_t)n;
    }
    if (left >= 5) {
        snprintf(p, left, "OK\r\n");
    }
    out->ok = true;
}

static void fill_lpc_tap_status(oob_cmd_result_t *out)
{
    lpc_tap_status_t st;
    lpc_tap_get_status(&st);
    const char *cyc = (st.cyc_mask == LPC_TAP_CYC_IO) ? "io" :
                      (st.cyc_mask == LPC_TAP_CYC_MEM) ? "mem" : "all";
    snprintf(out->reply, sizeof(out->reply),
             "OK lpc tap state=%s cyc=%s valid=%u flips=%u overruns=%u "
             "frames=%u drops=%u led_off=%u filter=%u(0x%08X/0x%08X)\r\n",
             lpc_tap_state_str(st.state), cyc, st.valid_records, st.half_flips,
             st.dma_overruns, st.stream_frames, st.stream_drops,
             (unsigned)st.ws2812_suspended, (unsigned)st.filter_enabled,
             st.filter_addr, st.filter_mask);
    out->ok = true;
}

static void fill_lpc_tap_dump(oob_cmd_result_t *out, uint32_t req_count,
                              bool has_offset, uint32_t offset)
{
    enum { MAX_PAGE = 48 };
    if (req_count == 0) {
        req_count = 32;
    }
    if (req_count > MAX_PAGE) {
        req_count = MAX_PAGE;
    }

    uint32_t total = 0;
    lpc_tap_read_records(NULL, 0, 0, &total);
    if (!has_offset) {
        offset = (total > req_count) ? (total - req_count) : 0;
    }

    lpc_tap_record_t page[MAX_PAGE];
    uint32_t got = lpc_tap_read_records(page, req_count, offset, &total);

    char *p = out->reply;
    size_t left = sizeof(out->reply);
    int n = snprintf(p, left, "OK lpc tap dump total=%u offset=%u n=%u\r\n", total, offset, got);
    if (n < 0 || (size_t)n >= left) {
        out->ok = false;
        return;
    }
    p += n;
    left -= (size_t)n;

    for (uint32_t i = 0; i < got; i++) {
        n = snprintf(p, left, "%u %08X %08X\r\n", offset + i, page[i].addr, page[i].meta);
        if (n < 0 || (size_t)n >= left) {
            break;
        }
        p += n;
        left -= (size_t)n;
    }
    if (left >= 5) {
        snprintf(p, left, "OK\r\n");
    }
    out->ok = true;
}

static bool handle_lpc_tap_cmd(const char *p, oob_cmd_result_t *out, bool execute)
{
    if (*p == '\0' || match_cmd(&p, "status")) {
        if (execute) {
            fill_lpc_tap_status(out);
        } else {
            snprintf(out->reply, sizeof(out->reply), "OK lpc tap status\r\n");
            out->ok = true;
        }
        return true;
    }

    if (match_cmd(&p, "stop")) {
        if (execute) {
            lpc_tap_stop(true);
        }
        snprintf(out->reply, sizeof(out->reply), "OK lpc tap stop\r\n");
        out->ok = true;
        return true;
    }

    if (match_cmd(&p, "start")) {
        uint8_t cyc_mask = LPC_TAP_CYC_ALL;
        bool stream_mode = false;
        while (*p != '\0') {
            if (match_cmd(&p, "all")) {
                cyc_mask = LPC_TAP_CYC_ALL;
            } else if (match_cmd(&p, "mem")) {
                cyc_mask = LPC_TAP_CYC_MEM;
            } else if (match_cmd(&p, "io")) {
                cyc_mask = LPC_TAP_CYC_IO;
            } else if (match_cmd(&p, "ring")) {
                stream_mode = false;
            } else if (match_cmd(&p, "stream")) {
                stream_mode = true;
            } else {
                snprintf(out->reply, sizeof(out->reply),
                         "ERR usage: lpc tap start [all|mem|io] [ring|stream]\r\n");
                out->ok = false;
                return true;
            }
        }
        if (execute) {
            if (!lpc_tap_start(cyc_mask, stream_mode)) {
                snprintf(out->reply, sizeof(out->reply), "ERR lpc tap start failed (PIO1/DMA busy)\r\n");
                out->ok = false;
                return true;
            }
        }
        snprintf(out->reply, sizeof(out->reply), "OK lpc tap start %s\r\n",
                 stream_mode ? "stream" : "ring");
        out->ok = true;
        return true;
    }

    if (match_cmd(&p, "filter")) {
        if (match_cmd(&p, "clear")) {
            if (execute) {
                lpc_tap_set_filter(0, 0, false);
            }
            snprintf(out->reply, sizeof(out->reply), "OK lpc tap filter clear\r\n");
            out->ok = true;
            return true;
        }
        uint32_t addr = 0, mask = 0xFFFFFFFFu;
        if (!parse_u32(&p, &addr)) {
            snprintf(out->reply, sizeof(out->reply),
                     "ERR usage: lpc tap filter <addr> [mask] | clear\r\n");
            out->ok = false;
            return true;
        }
        if (*p != '\0' && !parse_u32(&p, &mask)) {
            snprintf(out->reply, sizeof(out->reply),
                     "ERR usage: lpc tap filter <addr> [mask] | clear\r\n");
            out->ok = false;
            return true;
        }
        if (execute) {
            lpc_tap_set_filter(addr, mask, true);
        }
        snprintf(out->reply, sizeof(out->reply), "OK lpc tap filter 0x%08X 0x%08X\r\n", addr, mask);
        out->ok = true;
        return true;
    }

    if (match_cmd(&p, "dump")) {
        uint32_t count = 32;
        uint32_t offset = 0;
        bool has_offset = false;
        if (*p != '\0') {
            if (!parse_u32(&p, &count)) {
                snprintf(out->reply, sizeof(out->reply), "ERR usage: lpc tap dump [count] [offset]\r\n");
                out->ok = false;
                return true;
            }
            if (*p != '\0') {
                if (!parse_u32(&p, &offset)) {
                    snprintf(out->reply, sizeof(out->reply), "ERR usage: lpc tap dump [count] [offset]\r\n");
                    out->ok = false;
                    return true;
                }
                has_offset = true;
            }
        }
        if (execute) {
            fill_lpc_tap_dump(out, count, has_offset, offset);
        } else {
            snprintf(out->reply, sizeof(out->reply), "OK lpc tap dump\r\n");
            out->ok = true;
        }
        return true;
    }

    snprintf(out->reply, sizeof(out->reply),
             "ERR usage: lpc tap start|stop|status|filter|dump\r\n");
    out->ok = false;
    return true;
}

static bool handle_lpc_cmd(const char *p, oob_cmd_result_t *out, bool execute)
{
    if (match_cmd(&p, "tap")) {
        return handle_lpc_tap_cmd(p, out, execute);
    }

    if (match_cmd(&p, "status") || *p == '\0') {
        if (execute) {
            fill_lpc_status(out);
        } else {
            snprintf(out->reply, sizeof(out->reply), "OK lpc status\r\n");
            out->ok = true;
        }
        return true;
    }

    if (match_cmd(&p, "count")) {
        if (execute) {
            fill_lpc_count(out);
        } else {
            snprintf(out->reply, sizeof(out->reply), "OK lpc count\r\n");
            out->ok = true;
        }
        return true;
    }

    if (match_cmd(&p, "clear")) {
        if (execute) {
            lpc_analyzer_clear();
        }
        snprintf(out->reply, sizeof(out->reply), "OK lpc clear\r\n");
        out->ok = true;
        return true;
    }

    if (match_cmd(&p, "freeze")) {
        if (execute) {
            lpc_analyzer_freeze(LPC_FREEZE_MANUAL);
        }
        snprintf(out->reply, sizeof(out->reply), "OK lpc freeze\r\n");
        out->ok = true;
        return true;
    }

    if (match_cmd(&p, "log")) {
        uint32_t count = 32;
        uint32_t offset = 0;
        bool has_offset = false;
        if (*p != '\0') {
            if (!parse_u32(&p, &count)) {
                snprintf(out->reply, sizeof(out->reply), "ERR usage: lpc log [count] [offset]\r\n");
                out->ok = false;
                return true;
            }
            if (*p != '\0') {
                if (!parse_u32(&p, &offset)) {
                    snprintf(out->reply, sizeof(out->reply), "ERR usage: lpc log [count] [offset]\r\n");
                    out->ok = false;
                    return true;
                }
                has_offset = true;
            }
        }
        if (execute) {
            fill_lpc_log(out, count, has_offset, offset);
        } else {
            snprintf(out->reply, sizeof(out->reply), "OK lpc log\r\n");
            out->ok = true;
        }
        return true;
    }

    if (match_cmd(&p, "arm")) {
        lpc_analyzer_state_t mode = LPC_ANALYZER_ARMED_HB_STALE;
        uint32_t post_n = LPC_TRIGGER_DEFAULT_POST;
        if (*p == '\0' || match_cmd(&p, "hb-stale")) {
            mode = LPC_ANALYZER_ARMED_HB_STALE;
        } else if (match_cmd(&p, "free")) {
            mode = LPC_ANALYZER_RUNNING;
        } else if (match_cmd(&p, "idle")) {
            mode = LPC_ANALYZER_IDLE;
        } else if (match_cmd(&p, "trigger")) {
            mode = LPC_ANALYZER_ARMED_TRIGGER;
            if (*p != '\0' && !parse_u32(&p, &post_n)) {
                snprintf(out->reply, sizeof(out->reply),
                         "ERR usage: lpc arm [hb-stale|free|idle|trigger [post_n]]\r\n");
                out->ok = false;
                return true;
            }
        } else {
            snprintf(out->reply, sizeof(out->reply),
                     "ERR usage: lpc arm [hb-stale|free|idle|trigger [post_n]]\r\n");
            out->ok = false;
            return true;
        }
        if (execute) {
            lpc_analyzer_arm(mode, post_n);
        }
        snprintf(out->reply, sizeof(out->reply), "OK lpc arm %s post=%u\r\n",
                 lpc_analyzer_state_str(mode), post_n);
        out->ok = true;
        return true;
    }

    if (match_cmd(&p, "watch")) {
        if (*p == '\0' || match_cmd(&p, "list")) {
            if (execute) {
                fill_lpc_status(out);
            } else {
                snprintf(out->reply, sizeof(out->reply), "OK lpc watch list\r\n");
                out->ok = true;
            }
            return true;
        }
        if (match_cmd(&p, "clear")) {
            if (execute) {
                lpc_analyzer_watch_clear();
            }
            snprintf(out->reply, sizeof(out->reply), "OK lpc watch clear\r\n");
            out->ok = true;
            return true;
        }
        if (match_cmd(&p, "del")) {
            uint8_t slot = 0;
            if (!parse_u8(&p, &slot) || slot >= LPC_WATCH_SLOTS) {
                snprintf(out->reply, sizeof(out->reply), "ERR usage: lpc watch del <0..%u>\r\n",
                         (unsigned)(LPC_WATCH_SLOTS - 1u));
                out->ok = false;
                return true;
            }
            if (execute) {
                lpc_analyzer_watch_del(slot);
            }
            snprintf(out->reply, sizeof(out->reply), "OK lpc watch del %u\r\n", (unsigned)slot);
            out->ok = true;
            return true;
        }

        uint16_t port = 0, mask = 0xFFFF;
        if (!parse_u16(&p, &port)) {
            snprintf(out->reply, sizeof(out->reply),
                     "ERR usage: lpc watch <port> [mask] [r|w|rw] [log|trigger|ignore]\r\n");
            out->ok = false;
            return true;
        }
        if (*p != '\0' && isdigit((unsigned char)*p)) {
            if (!parse_u16(&p, &mask)) {
                snprintf(out->reply, sizeof(out->reply), "ERR invalid mask\r\n");
                out->ok = false;
                return true;
            }
        }
        uint8_t dir_mask = LPC_DIR_RW;
        lpc_watch_mode_t wmode = LPC_WATCH_LOG;
        while (*p != '\0') {
            if (match_cmd(&p, "r")) {
                dir_mask = LPC_DIR_READ;
            } else if (match_cmd(&p, "w")) {
                dir_mask = LPC_DIR_WRITE;
            } else if (match_cmd(&p, "rw")) {
                dir_mask = LPC_DIR_RW;
            } else if (match_cmd(&p, "log")) {
                wmode = LPC_WATCH_LOG;
            } else if (match_cmd(&p, "trigger")) {
                wmode = LPC_WATCH_TRIGGER;
            } else if (match_cmd(&p, "ignore")) {
                wmode = LPC_WATCH_IGNORE;
            } else {
                snprintf(out->reply, sizeof(out->reply),
                         "ERR usage: lpc watch <port> [mask] [r|w|rw] [log|trigger|ignore]\r\n");
                out->ok = false;
                return true;
            }
        }
        if (!execute) {
            snprintf(out->reply, sizeof(out->reply), "OK lpc watch 0x%04X 0x%04X\r\n", port, mask);
            out->ok = true;
            return true;
        }
        int slot = lpc_analyzer_watch_add(port, mask, dir_mask, wmode);
        if (slot < 0) {
            snprintf(out->reply, sizeof(out->reply), "ERR watch table full (max %u)\r\n",
                     (unsigned)LPC_WATCH_SLOTS);
            out->ok = false;
            return true;
        }
        snprintf(out->reply, sizeof(out->reply), "OK lpc watch[%d] 0x%04X/0x%04X %s\r\n",
                 slot, port, mask, lpc_watch_mode_str(wmode));
        out->ok = true;
        return true;
    }

    snprintf(out->reply, sizeof(out->reply),
             "ERR usage: lpc status|log|watch|arm|freeze|clear|count\r\n");
    out->ok = false;
    return true;
}

bool oob_parse_and_dispatch(const char *line, oob_cmd_result_t *out, bool execute)
{
    if (!line || !out) {
        return false;
    }
    memset(out, 0, sizeof(*out));

    const char *p = line;
    skip_ws(&p);
    if (*p == '\0') {
        return false;
    }

    if (match_cmd(&p, "help") || match_cmd(&p, "?")) {
        if (execute) {
            fill_help(out);
        } else {
            snprintf(out->reply, sizeof(out->reply), "OK help\r\n");
            out->ok = true;
        }
        return true;
    }

    if (match_cmd(&p, "status")) {
        if (execute) {
            fill_status(out);
        } else {
            snprintf(out->reply, sizeof(out->reply), "OK status\r\n");
            out->ok = true;
        }
        return true;
    }

    if (match_cmd(&p, "heartbeat")) {
        if (execute) {
            fill_heartbeat(out);
        } else {
            snprintf(out->reply, sizeof(out->reply), "OK heartbeat\r\n");
            out->ok = true;
        }
        return true;
    }

    if (match_cmd(&p, "hb-stale")) {
        uint32_t ms = 0;
        if (!parse_u32(&p, &ms)) {
            snprintf(out->reply, sizeof(out->reply), "ERR usage: hb-stale <ms>\r\n");
            out->ok = false;
            return true;
        }
        if (execute) {
#ifndef OOB_HOST_TEST
            heartbeat_set_stale_timeout_ms(ms);
#endif
        }
        snprintf(out->reply, sizeof(out->reply), "OK hb-stale %u\r\n", ms);
        out->ok = true;
        return true;
    }

    if (match_cmd(&p, "post")) {
        if (*p == '\0') {
            if (execute) {
                fill_post(out);
            } else {
                snprintf(out->reply, sizeof(out->reply), "OK post\r\n");
                out->ok = true;
            }
            return true;
        }
        if (match_cmd(&p, "clear")) {
            if (execute) {
#ifndef OOB_HOST_TEST
                post_capture_clear();
#endif
            }
            snprintf(out->reply, sizeof(out->reply), "OK post clear\r\n");
            out->ok = true;
            return true;
        }
        snprintf(out->reply, sizeof(out->reply), "ERR usage: post | post clear\r\n");
        out->ok = false;
        return true;
    }

    if (match_cmd(&p, "lpc")) {
        return handle_lpc_cmd(p, out, execute);
    }

    if (match_cmd(&p, "com1")) {
        if (*p == '\0') {
            if (execute) {
                fill_com1(out);
            } else {
                snprintf(out->reply, sizeof(out->reply), "OK com1\r\n");
                out->ok = true;
            }
            return true;
        }
        if (match_cmd(&p, "clear")) {
            if (execute) {
#ifndef OOB_HOST_TEST
                uart_16550_clear_dropped_bytes();
#endif
            }
            snprintf(out->reply, sizeof(out->reply), "OK com1 clear\r\n");
            out->ok = true;
            return true;
        }
        snprintf(out->reply, sizeof(out->reply), "ERR usage: com1 | com1 clear\r\n");
        out->ok = false;
        return true;
    }

    if (match_cmd(&p, "smbus")) {
        if (match_cmd(&p, "scan")) {
            if (execute) {
                do_scan(out);
            } else {
                snprintf(out->reply, sizeof(out->reply), "OK smbus scan\r\n");
                out->ok = true;
            }
            return true;
        }
        if (match_cmd(&p, "read")) {
            uint8_t addr = 0, reg = 0;
            if (!parse_u8(&p, &addr) || !parse_u8(&p, &reg)) {
                snprintf(out->reply, sizeof(out->reply), "ERR usage: smbus read <addr> <reg>\r\n");
                out->ok = false;
                return true;
            }
            if (!execute) {
                snprintf(out->reply, sizeof(out->reply), "OK smbus read 0x%02X 0x%02X\r\n", addr, reg);
                out->ok = true;
                return true;
            }
#ifndef OOB_HOST_TEST
            uint8_t val = 0;
            smbus_result_t r = smbus_read_byte(addr, reg, &val);
            if (r == SMBUS_OK) {
                snprintf(out->reply, sizeof(out->reply), "OK read 0x%02X 0x%02X = 0x%02X\r\n", addr, reg, val);
                out->ok = true;
            } else {
                snprintf(out->reply, sizeof(out->reply), "ERR read: %s\r\n", smbus_err_str(r));
                out->ok = false;
            }
            out->needs_smbus = true;
#else
            snprintf(out->reply, sizeof(out->reply), "OK read 0x%02X 0x%02X = 0x00\r\n", addr, reg);
            out->ok = true;
#endif
            return true;
        }
        if (match_cmd(&p, "write")) {
            uint8_t addr = 0, reg = 0, val = 0;
            if (!parse_u8(&p, &addr) || !parse_u8(&p, &reg) || !parse_u8(&p, &val)) {
                snprintf(out->reply, sizeof(out->reply),
                         "ERR usage: smbus write <addr> <reg> <val>\r\n");
                out->ok = false;
                return true;
            }
            if (!execute) {
                snprintf(out->reply, sizeof(out->reply),
                         "OK smbus write 0x%02X 0x%02X 0x%02X\r\n", addr, reg, val);
                out->ok = true;
                return true;
            }
#ifndef OOB_HOST_TEST
            smbus_result_t r = smbus_write_byte(addr, reg, val);
            if (r == SMBUS_OK) {
                snprintf(out->reply, sizeof(out->reply),
                         "OK write 0x%02X 0x%02X = 0x%02X\r\n", addr, reg, val);
                out->ok = true;
            } else {
                snprintf(out->reply, sizeof(out->reply), "ERR write: %s\r\n", smbus_err_str(r));
                out->ok = false;
            }
            out->needs_smbus = true;
#else
            snprintf(out->reply, sizeof(out->reply),
                     "OK write 0x%02X 0x%02X = 0x%02X\r\n", addr, reg, val);
            out->ok = true;
#endif
            return true;
        }
        snprintf(out->reply, sizeof(out->reply), "ERR smbus subcommand\r\n");
        out->ok = false;
        return true;
    }

    if (match_cmd(&p, "reset")) {
        if (execute) {
            do_power(out, PIC_CMD_RESET, "reset", p);
        } else if (!has_confirm(p)) {
            snprintf(out->reply, sizeof(out->reply), "ERR reset requires CONFIRM\r\n");
            out->ok = false;
        } else {
            snprintf(out->reply, sizeof(out->reply), "OK reset\r\n");
            out->ok = true;
        }
        return true;
    }
    if (match_cmd(&p, "cycle")) {
        if (execute) {
            do_power(out, PIC_CMD_CYCLE, "cycle", p);
        } else if (!has_confirm(p)) {
            snprintf(out->reply, sizeof(out->reply), "ERR cycle requires CONFIRM\r\n");
            out->ok = false;
        } else {
            snprintf(out->reply, sizeof(out->reply), "OK cycle\r\n");
            out->ok = true;
        }
        return true;
    }
    if (match_cmd(&p, "off")) {
        if (execute) {
            do_power(out, PIC_CMD_OFF, "off", p);
        } else if (!has_confirm(p)) {
            snprintf(out->reply, sizeof(out->reply), "ERR off requires CONFIRM\r\n");
            out->ok = false;
        } else {
            snprintf(out->reply, sizeof(out->reply), "OK off\r\n");
            out->ok = true;
        }
        return true;
    }

    snprintf(out->reply, sizeof(out->reply), "ERR unknown command (try help)\r\n");
    out->ok = false;
    return true;
}
