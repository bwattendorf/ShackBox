/* Host check of the contest C interface the way the firmware would call it:
 * a small Field Day log (class 1B, CT, 5 W on batteries) scored by hand,
 * another station's contacts merged in, bonus points, Cabrillo text; then a
 * made-up contest with a state multiplier. The structs going across are the
 * header's, so a layout mismatch shows up as wrong results.
 *   make -C crates/shackbox-ffi/c test_contest && ./test_contest */
#include <stdio.h>
#include <string.h>
#include "shackbox_contest.h"

static int fail;
#define CHECK(c) do { if (!(c)) { printf("FAIL line %d: %s\n", __LINE__, #c); fail++; } } while (0)

static int add(const char *call, uint32_t time, uint32_t khz, const char *mode, const char *rcvd)
{
    sbx_contest_qso q = { call, 20260627, time, khz * 1000, mode, "1B CT", rcvd, 0, 0 };
    return sbx_contest_add(&q);
}

int main(void)
{
    char buf[512];
    sbx_contest_field_day();
    CHECK(sbx_fd_set(1, 'B', 5000, 1) == 1);
    CHECK(sbx_fd_power_mult() == 5);
    CHECK(add("K1ABC", 180100, 14025, "CW", "3A CT") == (2 << 8));
    CHECK(add("K1ABC", 180300, 14030, "CW", "3A CT") == 1);        /* dupe */
    CHECK(add("K1ABC", 180500, 7030, "CW", "3A CT") == (2 << 8));  /* other band */
    CHECK(add("K1ABC", 181000, 14250, "SSB", "3A CT") == (1 << 8)); /* other mode */
    CHECK(add("N3QQ", 182500, 146520, "FM", "2E EPA") == (1 << 8));
    CHECK(add("K4BAD", 183500, 14035, "CW", "3G GA") == 2);         /* bad class */
    CHECK(add("K4BAD", 183600, 14035, "CW", "3F GA") == (2 << 8));
    CHECK(add("X", 183600, 14035, "CW", "3F GA") == -1);
    CHECK(sbx_contest_check("K1ABC", 7031000, "CW", NULL) == 1);
    CHECK(sbx_contest_check("K1ABC", 21025000, "CW", NULL) == 0);
    /* 2 + 2 + 1 + 1 + 2 = 8 points */
    CHECK(sbx_contest_points() == 8);

    /* Station 2 worked W2XYZ on FT8, twice in its batch by mistake, and
     * N3QQ on 2 m FM before we did (ours becomes the dupe). */
    sbx_contest_qso m1 = { "W2XYZ", 20260627, 181500, 14074000, "FT8", "1B CT", "1D ENY", 2, 1 };
    sbx_contest_qso m2 = { "N3QQ", 20260627, 182000, 146550000, "FM", "1B CT", "2E EPA", 2, 1 };
    CHECK(sbx_contest_merge_add(&m1) == 0);
    CHECK(sbx_contest_merge_add(&m1) == 0);
    CHECK(sbx_contest_merge_add(&m2) == 0);
    uint32_t a = 0, r = 0, f = 0;
    CHECK(sbx_contest_merge_done(&a, &r, &f) == 2);
    CHECK(a == 2 && r == 1 && f == 0);
    /* + FT8 2; N3QQ still counts once: 10 */
    CHECK(sbx_contest_points() == 10);
    CHECK(sbx_contest_count() == 9);

    CHECK(sbx_fd_bonus(0, 1) == 100);   /* emergency power, 1 transmitter */
    CHECK(sbx_fd_bonus(1, 0) == 100);   /* media */
    CHECK(sbx_fd_bonus(5, 12) == 100);  /* 12 messages, capped at 10 */
    CHECK(sbx_fd_bonus(15, 3) == 40);   /* youth, class B cap 2 */
    CHECK(sbx_fd_bonus(17, 0) == 0);    /* safety officer: class A only */
    CHECK(sbx_fd_bonus(99, 0) == -1);
    CHECK(sbx_fd_bonus_total() == 340);
    CHECK(sbx_fd_score() == 10 * 5 + 340);
    CHECK(sbx_fd_class_text(buf, sizeof buf) == 2 && strcmp(buf, "1B") == 0);

    sbx_cabrillo_header h = { 0 };
    h.contest = "ARRL-FD"; h.callsign = "W1BAW"; h.location = "CT";
    h.category_power = "QRP"; h.claimed_score = (int32_t)sbx_fd_score();
    uint32_t n = sbx_contest_cabrillo_header(&h, buf, sizeof buf);
    CHECK(n == strlen(buf));
    CHECK(strstr(buf, "START-OF-LOG: 3.0\r\nCONTEST: ARRL-FD\r\n") == buf);
    CHECK(strstr(buf, "CLAIMED-SCORE: 390\r\n") != NULL);
    CHECK(sbx_contest_cabrillo_header(&h, buf, 16) == 0);
    n = sbx_contest_cabrillo_qso(0, "W1BAW", 0, buf, sizeof buf);
    CHECK(strcmp(buf, "QSO: 14025 CW 2026-06-27 1801 W1BAW         1B CT K1ABC         3A CT\r\n") == 0);
    /* The merged FT8 contact, in time order, with its transmitter number. */
    for (uint32_t i = 0; i < sbx_contest_count(); i++) {
        sbx_contest_cabrillo_qso(i, "W1BAW", 1, buf, sizeof buf);
        if (strstr(buf, "W2XYZ")) CHECK(strstr(buf, "QSO: 14074 DG 2026-06-27 1815 ") == buf && strstr(buf, "1D ENY 1\r\n"));
    }
    CHECK(sbx_contest_cabrillo_end(buf, sizeof buf) == 13 && strcmp(buf, "END-OF-LOG:\r\n") == 0);

    /* A made-up contest: RST and state, a state multiplier per band. */
    sbx_contest_rules rules = { "TEST-QP", { SBX_K_RST, SBX_K_STATE }, 2, SBX_SCOPE_BAND, 3, 1, 2, 1, SBX_SCOPE_BAND };
    CHECK(sbx_contest_define(&rules) == 1);
    CHECK(sbx_contest_count() == 0);
    sbx_contest_qso q = { "W1AA", 20260912, 140000, 14030000, "CW", "599 CT", "599 MA", 0, 0 };
    CHECK(sbx_contest_add(&q) == (4 | 3 << 8));
    q.call = "W1AB"; q.time = 140100;
    CHECK(sbx_contest_add(&q) == (3 << 8));
    q.call = "W1AC"; q.time = 140200; q.freq_hz = 7030000;
    CHECK(sbx_contest_add(&q) == (4 | 3 << 8));
    CHECK(sbx_contest_points() == 9 && sbx_contest_mults() == 2 && sbx_contest_score() == 18);
    CHECK(sbx_contest_rate(10, 20260912, 140300) == 60);
    rules.mult_field = 2;
    CHECK(sbx_contest_define(&rules) == 0);
    CHECK(sbx_contest_count() == 3);

    printf("%s\n", fail ? "FAIL" : "ok");
    return fail ? 1 : 0;
}
