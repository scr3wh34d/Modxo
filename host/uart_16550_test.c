/*
 * Host-side unit tests for uart_16550_core register / TX grace / gap markers.
 * Build via host/CMakeLists.txt (uart_16550_test target).
 */
#include <uart_16550_core.h>

#include <stdio.h>
#include <string.h>

static int failures = 0;

static void expect_true(const char *name, bool cond)
{
    if (!cond) {
        printf("FAIL: %s\n", name);
        failures++;
    } else {
        printf("PASS: %s\n", name);
    }
}

static void expect_u8(const char *name, uint8_t got, uint8_t want)
{
    if (got != want) {
        printf("FAIL: %s (got 0x%02X want 0x%02X)\n", name, got, want);
        failures++;
    } else {
        printf("PASS: %s\n", name);
    }
}

static void expect_u32(const char *name, uint32_t got, uint32_t want)
{
    if (got != want) {
        printf("FAIL: %s (got %u want %u)\n", name, got, want);
        failures++;
    } else {
        printf("PASS: %s\n", name);
    }
}

static void expect_str(const char *name, const char *got, uint8_t got_len, const char *want)
{
    size_t want_len = strlen(want);
    if (got_len != want_len || memcmp(got, want, want_len) != 0) {
        printf("FAIL: %s (got len=%u)\n", name, got_len);
        failures++;
    } else {
        printf("PASS: %s\n", name);
    }
}

static void enter_drop(uart16550_state_t *s, uint32_t t0, uint32_t grace)
{
    uart16550_tx_poll_t p;
    uart16550_tx_poll(s, 0, t0, &p);
    expect_u8("grace hold THRE", p.lsr_tx, 0x00);
    uart16550_tx_poll(s, 0, t0 + grace, &p);
    expect_u8("drop mode LSR", p.lsr_tx, 0x60);
    expect_true("drop mode on", s->drop_mode);
}

int main(void)
{
    uart16550_state_t s;
    uart16550_tx_poll_t poll;
    const uint32_t buf = 64;
    const uint32_t grace = 20000;
    char expect_marker[UART16550_MARKER_BUF_SIZE];

    uart16550_state_init(&s, buf, grace);

    /* IIR: no interrupt pending; FIFOs off → 0x01 */
    expect_u8("iir default", uart16550_compute_iir(&s), 0x01);
    s.fcr = 0x01;
    expect_u8("iir fifos on", uart16550_compute_iir(&s), 0xC1);
    s.fcr = 0;

    /* Room in TX: THRE; full empty buffer → TEMT too */
    uart16550_tx_poll(&s, buf, 1000, &poll);
    expect_u8("lsr empty fifo", poll.lsr_tx, 0x60);
    expect_true("not dropping when empty", !s.drop_mode);
    uart16550_tx_poll(&s, 10, 1000, &poll);
    expect_u8("lsr partial", poll.lsr_tx, 0x20);

    /* Full FIFO within grace: no THRE */
    uart16550_tx_poll(&s, 0, 5000, &poll);
    expect_u8("lsr full in grace", poll.lsr_tx, 0x00);
    expect_true("still not drop mode", !s.drop_mode);
    expect_true("thr refuse in grace",
                uart16550_thr_action(&s, 0) == UART16550_THR_REFUSE);
    expect_u32("no drop count in grace", s.dropped_bytes, 0);

    /* Past grace: drop mode; guest writes count episode + cumulative */
    uart16550_tx_poll(&s, 0, 5000 + grace, &poll);
    expect_u8("lsr full past grace", poll.lsr_tx, 0x60);
    expect_true("drop mode on", s.drop_mode);
    expect_true("thr drop", uart16550_thr_action(&s, 0) == UART16550_THR_DROP);
    expect_u32("dropped 1", s.dropped_bytes, 1);
    expect_u32("episode 1", s.episode_dropped, 1);
    (void)uart16550_thr_action(&s, 0);
    expect_u32("dropped 2", s.dropped_bytes, 2);
    expect_u32("episode 2", s.episode_dropped, 2);

    /* Space returns with room for marker → emit once with N=2 */
    {
        const char *want = "\r\n[modxo: dropped 2 bytes]\r\n";
        uint8_t need = uart16550_marker_len_for(2);
        expect_u8("marker len 2", need, (uint8_t)strlen(want));
        uart16550_tx_poll(&s, need, 90000, &poll);
        expect_true("emit marker", poll.emit_marker);
        expect_str("marker text N=2", poll.marker, poll.marker_len, want);
        expect_true("THRE clear until commit", poll.lsr_tx == 0);
        expect_true("thr refuse while pending",
                    uart16550_thr_action(&s, need) == UART16550_THR_REFUSE);
        uart16550_marker_committed(&s);
        expect_true("pending cleared", !s.marker_pending);
        expect_u32("episode cleared", s.episode_dropped, 0);
        expect_u32("cumulative kept", s.dropped_bytes, 2);
        uart16550_tx_poll(&s, need, 90001, &poll);
        expect_true("no second marker", !poll.emit_marker);
        expect_u8("THRE after commit", poll.lsr_tx, 0x20);
        expect_true("thr accept after marker",
                    uart16550_thr_action(&s, need) == UART16550_THR_ACCEPT);
    }

    /* Deferral: insufficient space keeps THRE clear; no emit */
    uart16550_state_init(&s, buf, grace);
    enter_drop(&s, 1000, grace);
    expect_true("drop a", uart16550_thr_action(&s, 0) == UART16550_THR_DROP);
    expect_true("drop b", uart16550_thr_action(&s, 0) == UART16550_THR_DROP);
    expect_u32("cumul 2 again", s.dropped_bytes, 2);
    {
        uint8_t need = uart16550_marker_len_for(2);
        uart16550_tx_poll(&s, need - 1, 50000, &poll);
        expect_true("no emit when short", !poll.emit_marker);
        expect_u8("THRE clear while deferred", poll.lsr_tx, 0x00);
        expect_true("still pending", s.marker_pending);
        expect_true("thr refuse deferred",
                    uart16550_thr_action(&s, need - 1) == UART16550_THR_REFUSE);
        expect_u32("no extra drop while deferred", s.dropped_bytes, 2);

        /* Ordering: marker must be ready before guest accept */
        uart16550_tx_poll(&s, need, 50001, &poll);
        expect_true("emit after enough space", poll.emit_marker);
        expect_true("guest still blocked",
                    uart16550_thr_action(&s, need) == UART16550_THR_REFUSE);
        uart16550_marker_committed(&s);
        expect_true("guest after marker",
                    uart16550_thr_action(&s, need) == UART16550_THR_ACCEPT);
    }

    /* Re-stall before marker fits: combined episode count in one marker */
    uart16550_state_init(&s, buf, grace);
    enter_drop(&s, 2000, grace);
    (void)uart16550_thr_action(&s, 0);
    (void)uart16550_thr_action(&s, 0);
    expect_u32("episode before restall", s.episode_dropped, 2);
    {
        uint8_t need2 = uart16550_marker_len_for(2);
        /* Space returns but not enough for marker */
        uart16550_tx_poll(&s, need2 - 1, 80000, &poll);
        expect_true("pending after partial drain", s.marker_pending);
        expect_true("left drop mode", !s.drop_mode);

        /* Host stalls again → grace → drop; stay in episode */
        uart16550_tx_poll(&s, 0, 80000, &poll);
        expect_u8("restall in grace", poll.lsr_tx, 0x00);
        uart16550_tx_poll(&s, 0, 80000 + grace, &poll);
        expect_true("drop again", s.drop_mode);
        expect_true("pending kept across restall", s.marker_pending);
        (void)uart16550_thr_action(&s, 0);
        (void)uart16550_thr_action(&s, 0);
        (void)uart16550_thr_action(&s, 0);
        expect_u32("episode combined", s.episode_dropped, 5);
        expect_u32("cumul combined", s.dropped_bytes, 5);

        uint8_t need5 = uart16550_marker_len_for(5);
        const char *want5 = "\r\n[modxo: dropped 5 bytes]\r\n";
        expect_u8("format len 5", uart16550_format_marker(5, expect_marker,
                                                           sizeof(expect_marker)),
                  (uint8_t)strlen(want5));
        expect_str("format text 5", expect_marker, (uint8_t)strlen(want5), want5);

        uart16550_tx_poll(&s, need5, 200000, &poll);
        expect_true("one marker for combined", poll.emit_marker);
        expect_str("marker N=5", poll.marker, poll.marker_len, want5);
        uart16550_marker_committed(&s);
        expect_u32("cumul after combined marker", s.dropped_bytes, 5);
        expect_u32("episode after combined marker", s.episode_dropped, 0);
    }

    /* Grace expired but guest wrote nothing → no marker */
    uart16550_state_init(&s, buf, grace);
    enter_drop(&s, 3000, grace);
    expect_u32("episode zero", s.episode_dropped, 0);
    uart16550_tx_poll(&s, buf, 100000, &poll);
    expect_true("no marker when N=0", !poll.emit_marker);
    expect_true("not pending", !s.marker_pending);
    expect_u8("THRE after empty episode", poll.lsr_tx, 0x60);
    expect_true("accept after empty episode",
                uart16550_thr_action(&s, buf) == UART16550_THR_ACCEPT);

    /* clear_dropped only clears cumulative */
    s.dropped_bytes = 9;
    s.episode_dropped = 3;
    s.marker_pending = true;
    uart16550_clear_dropped(&s);
    expect_u32("clear cumulative only", s.dropped_bytes, 0);
    expect_u32("episode untouched by clear", s.episode_dropped, 3);
    expect_true("pending untouched by clear", s.marker_pending);

    /* DLAB fields are plain storage in the state */
    s.lcr = UART16550_LCR_DLAB;
    s.dll = 0x12;
    s.dlm = 0x34;
    s.ier = 0xAB;
    expect_u8("dll latched", s.dll, 0x12);
    expect_u8("dlm latched", s.dlm, 0x34);
    expect_u8("ier untouched by dlab fields", s.ier, 0xAB);

    if (failures) {
        printf("%d failure(s)\n", failures);
        return 1;
    }
    printf("all uart_16550 tests passed\n");
    return 0;
}
