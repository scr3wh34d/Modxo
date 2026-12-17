/*
 * Host-side unit tests for the OOB control protocol parser.
 * Build: cc -DOOB_HOST_TEST -I modxo_modules/oob_debug/include \
 *          host/oob_protocol_test.c modxo_modules/oob_debug/oob_protocol.c -o oob_protocol_test
 */
#include <oob_debug.h>
#include <lpc_analyzer.h>
#include <lpc_tap.h>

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

static void expect_contains(const char *name, const char *hay, const char *needle)
{
    if (!hay || !strstr(hay, needle)) {
        printf("FAIL: %s (missing '%s' in '%s')\n", name, needle, hay ? hay : "(null)");
        failures++;
    } else {
        printf("PASS: %s\n", name);
    }
}

int main(void)
{
    oob_cmd_result_t r;

    expect_true("help recognized", oob_parse_and_dispatch("help", &r, false));
    expect_true("help ok", r.ok);

    expect_true("status recognized", oob_parse_and_dispatch("status", &r, false));
    expect_true("reset without confirm fails", oob_parse_and_dispatch("reset", &r, false));
    expect_true("reset without confirm not ok", !r.ok);
    expect_contains("reset err text", r.reply, "CONFIRM");

    expect_true("reset with CONFIRM", oob_parse_and_dispatch("reset CONFIRM", &r, false));
    expect_true("reset confirm ok", r.ok);

    expect_true("cycle with --confirm", oob_parse_and_dispatch("cycle --confirm", &r, false));
    expect_true("cycle confirm ok", r.ok);

    expect_true("off without token fails", oob_parse_and_dispatch("off", &r, false));
    expect_true("off fails", !r.ok);

    expect_true("smbus read parse", oob_parse_and_dispatch("smbus read 0x10 0x01", &r, false));
    expect_true("smbus read ok", r.ok);

    expect_true("smbus write parse", oob_parse_and_dispatch("smbus write 0x10 0x02 0x01", &r, false));
    expect_true("smbus write ok", r.ok);

    expect_true("unknown cmd", oob_parse_and_dispatch("reboot", &r, false));
    expect_true("unknown not ok", !r.ok);

    expect_true("hb-stale parse", oob_parse_and_dispatch("hb-stale 3000", &r, false));
    expect_true("hb-stale ok", r.ok);

    expect_true("post recognized", oob_parse_and_dispatch("post", &r, false));
    expect_true("post ok", r.ok);
    expect_true("post clear recognized", oob_parse_and_dispatch("post clear", &r, true));
    expect_true("post clear ok", r.ok);
    expect_contains("post clear text", r.reply, "OK post clear");
    expect_true("post bad subcmd", oob_parse_and_dispatch("post foo", &r, false));
    expect_true("post bad not ok", !r.ok);

    expect_true("com1 recognized", oob_parse_and_dispatch("com1", &r, false));
    expect_true("com1 ok", r.ok);
    expect_true("com1 clear recognized", oob_parse_and_dispatch("com1 clear", &r, true));
    expect_true("com1 clear ok", r.ok);
    expect_contains("com1 clear text", r.reply, "OK com1 clear");
    expect_true("com1 bad subcmd", oob_parse_and_dispatch("com1 foo", &r, false));
    expect_true("com1 bad not ok", !r.ok);
    /* Phase 1: LPC software IO analyzer tests */
    lpc_analyzer_init();
    expect_true("lpc status", oob_parse_and_dispatch("lpc status", &r, true));
    expect_true("lpc status ok", r.ok);
    expect_contains("lpc default armed_hb_stale", r.reply, "state=armed_hb_stale");

    /* Ignore UART 0x3F8..0x3FF, observe POST + UART + unclaimed */
    expect_true("lpc watch ignore", oob_parse_and_dispatch("lpc watch 0x3F8 0xFFF8 rw ignore", &r, true));
    expect_true("lpc watch ignore ok", r.ok);
    lpc_analyzer_test_observe(0x0080, 0xA1, true, true, 1000);
    lpc_analyzer_test_observe(0x03F8, 0x41, true, true, 1050); /* ignored */
    lpc_analyzer_test_observe(0x0071, 0x55, false, false, 1200);

    expect_true("lpc log", oob_parse_and_dispatch("lpc log 10 0", &r, true));
    expect_true("lpc log ok", r.ok);
    expect_contains("lpc log total=2", r.reply, "total=2");
    expect_contains("lpc log POST entry", r.reply, "0 +0 W 0080 A1 C-");
    expect_contains("lpc log RTC entry", r.reply, "1 +200 R 0071 55 --");

    /* HB-STALE freezes ring */
    expect_true("hb_stale freezes armed ring", lpc_analyzer_on_hb_stale());
    lpc_analyzer_test_observe(0x0080, 0xFF, true, true, 2000); /* dropped while frozen */
    expect_true("lpc status frozen", oob_parse_and_dispatch("lpc status", &r, true));
    expect_contains("lpc frozen state", r.reply, "state=frozen");
    expect_contains("lpc freeze hb_stale", r.reply, "freeze=hb_stale");
    expect_contains("lpc frozen ring still 2", r.reply, "ring=2/");

    /* Trigger mode with post_n=1 */
    expect_true("lpc watch clear", oob_parse_and_dispatch("lpc watch clear", &r, true));
    expect_true("lpc watch trigger", oob_parse_and_dispatch("lpc watch 0x0070 0xFFFF w trigger", &r, true));
    expect_true("lpc arm trigger", oob_parse_and_dispatch("lpc arm trigger 1", &r, true));
    lpc_analyzer_test_observe(0x0070, 0x0A, true, false, 3000); /* triggers; post_rem=1 */
    lpc_analyzer_test_observe(0x0071, 0x26, false, false, 3010); /* post_rem=0 -> freezes */
    lpc_analyzer_test_observe(0x0080, 0x99, true, true, 3020); /* ignored after freeze */
    expect_true("lpc status after trigger", oob_parse_and_dispatch("lpc status", &r, true));
    expect_contains("lpc trigger froze", r.reply, "freeze=trigger");
    expect_contains("lpc trigger ring=2", r.reply, "ring=2/");

    expect_true("lpc bad subcmd", oob_parse_and_dispatch("lpc nope", &r, false));
    expect_true("lpc bad not ok", !r.ok);

    /* Phase 2: Passive PIO1 LPC tap tests */
    lpc_tap_init();
    expect_true("lpc tap status", oob_parse_and_dispatch("lpc tap status", &r, true));
    expect_true("lpc tap status ok", r.ok);
    expect_contains("lpc tap idle", r.reply, "state=idle");

    expect_true("lpc tap filter", oob_parse_and_dispatch("lpc tap filter 0xFFF00000 0xFFF00000", &r, true));
    expect_true("lpc tap filter ok", r.ok);
    expect_true("lpc tap start mem ring", oob_parse_and_dispatch("lpc tap start mem ring", &r, true));
    expect_true("lpc tap start ok", r.ok);
    expect_true("lpc tap status ring", oob_parse_and_dispatch("lpc tap status", &r, true));
    expect_contains("lpc tap ring state", r.reply, "state=ring cyc=mem");
    expect_contains("lpc tap led off", r.reply, "led_off=1");
    expect_true("lpc tap stop", oob_parse_and_dispatch("lpc tap stop", &r, true));
    expect_true("lpc tap stop ok", r.ok);
    expect_true("lpc tap dump", oob_parse_and_dispatch("lpc tap dump 16 0", &r, true));
    expect_true("lpc tap dump ok", r.ok);
    expect_contains("lpc tap dump hdr", r.reply, "OK lpc tap dump total=0");
    expect_true("lpc tap bad subcmd", oob_parse_and_dispatch("lpc tap bogus", &r, false));
    expect_true("lpc tap bad not ok", !r.ok);

    /* Standard CRC-16/CCITT-FALSE check vector "123456789" == 0x29B1 */
    const uint8_t vec[] = "123456789";
    expect_true("lpc_tap_crc16 check vector", lpc_tap_crc16(vec, 9) == 0x29B1u);

    if (failures) {
        printf("%d failure(s)\n", failures);
        return 1;
    }
    printf("all tests passed\n");
    return 0;
}
