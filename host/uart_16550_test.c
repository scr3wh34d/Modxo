/*
 * Host-side unit tests for uart_16550_core register / TX grace logic.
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

int main(void)
{
    uart16550_state_t s;
    const uint32_t buf = 64;
    const uint32_t grace = 20000;

    uart16550_state_init(&s, buf, grace);

    /* IIR: no interrupt pending; FIFOs off → 0x01 */
    expect_u8("iir default", uart16550_compute_iir(&s), 0x01);
    s.fcr = 0x01;
    expect_u8("iir fifos on", uart16550_compute_iir(&s), 0xC1);
    s.fcr = 0;

    /* Room in TX: THRE; full empty buffer → TEMT too */
    expect_u8("lsr empty fifo", uart16550_lsr_tx_bits(&s, buf, 1000), 0x60);
    expect_true("not dropping when empty", !s.drop_mode);
    expect_u8("lsr partial", uart16550_lsr_tx_bits(&s, 10, 1000), 0x20);

    /* Full FIFO within grace: no THRE */
    expect_u8("lsr full in grace", uart16550_lsr_tx_bits(&s, 0, 5000), 0x00);
    expect_true("still not drop mode", !s.drop_mode);
    expect_true("thr refuse in grace", !uart16550_thr_accept(&s, 0));
    expect_u32("no drop count in grace", s.dropped_bytes, 0);

    /* Past grace: THRE|TEMT and drop mode */
    expect_u8("lsr full past grace", uart16550_lsr_tx_bits(&s, 0, 5000 + grace), 0x60);
    expect_true("drop mode on", s.drop_mode);
    expect_true("thr drop", !uart16550_thr_accept(&s, 0));
    expect_u32("dropped 1", s.dropped_bytes, 1);
    (void)uart16550_thr_accept(&s, 0);
    expect_u32("dropped 2", s.dropped_bytes, 2);

    /* Space returns: exit drop mode, reset grace */
    expect_u8("lsr after drain", uart16550_lsr_tx_bits(&s, 8, 90000), 0x20);
    expect_true("drop mode off", !s.drop_mode);
    expect_true("thr accept again", uart16550_thr_accept(&s, 8));

    /* Fresh full starts a new grace window (no immediate drop) */
    expect_u8("new full in grace", uart16550_lsr_tx_bits(&s, 0, 100000), 0x00);
    expect_true("not drop yet", !s.drop_mode);

    uart16550_clear_dropped(&s);
    expect_u32("clear dropped", s.dropped_bytes, 0);

    /* DLAB fields are plain storage in the state (glue tests ownership). */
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
