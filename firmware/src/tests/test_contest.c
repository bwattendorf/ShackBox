/* contest.c and contest_lib.c, MENU > DIGITAL > CONTEST's logic:
 *
 * - the contests offered (Field Day first, its rules as the library's);
 * - each exchange field checked as the library checks it (the crate's own
 *   cases, crates/contest/tests/contest.rs), garbage typed or on the card
 *   never taken and never a crash;
 * - what is typed split into call and exchange, a left-out RST filled in,
 *   our part checked;
 * - modes grouped as the library groups them; seconds since 2000 against
 *   Python's calendar.timegm (leap days, 2100);
 * - the page's book, the serial numbers sent, the rates over the last 10
 *   and 60 minutes (a clock set back, bad dates);
 * - the journal: each line written and read back, a changed byte or a
 *   line cut at any byte skipped, the next line after a cut one read, a
 *   zero-filled tail, random files and random changes to a good one;
 * - ADIF records with the exchange, read back by pota.c's reader;
 * - the card's names;
 * - with the library (built for this PC: src/Makefile SBX_MODES_HOST_LIB):
 *   the crate's hand-scored Field Day log (13 points, 5 W on batteries x5)
 *   through the journal, the book and contest_lib.c, its Cabrillo lines
 *   character by character as the crate's test has them, the live dupe
 *   check, a removal; a state QSO party scored by hand. Without it the
 *   simulator's stand-in (sim/fake_contest.c) runs the export's parts
 *   only, and the test says so.
 *
 * Calls are made up (K1ABC, N0CALL style); the Field Day sections are the
 * crate's test's. */
#include <stdlib.h>
#include <stdio.h>
#include "host.h"
#include "lib.h"
#include "contest.h"
#include "contest_card.h"
#include "contest_lib.h"
#include "lang.h"
#include "pota.h"
#include "radio.h"

#define W contest_lib_work()       /* the engine's log the page lent */

static uint32_t seed = 12345;

static uint32_t rnd(void)
{
    seed = seed * 1103515245u + 12345u;
    return seed >> 8;
}

static void append(char *d, const char *s)
{
    strcpy(d + strlen(d), s);
}

static const char *find(const char *s, const char *w)
{
    int n = (int)strlen(w);

    for (; *s; s++)
        if (!strncmp(s, w, n))
            return s;
    return 0;
}

/* ------------------------------------------------------------ presets */

static void presets(void)
{
    const struct contest_preset *fd = contest_preset(CONTEST_FD);

    CHECK_EQ(CONTEST_FD, 0);                    /* Field Day first */
    CHECK(fd != 0);
    CHECK_STR(fd->rules.name, "ARRL-FD");
    CHECK_STR(fd->code, "FD");
    CHECK_STR(tr_id(fd->name), "FIELD DAY");
    /* crates/contest/src/fieldday.rs rules(): class and section, once per
     * band and kind of mode, CW 2, phone 1, data 2, no multiplier */
    CHECK_EQ(fd->rules.fields, 2);
    CHECK_EQ(fd->rules.kinds[0], SBX_K_CLASS);
    CHECK_EQ(fd->rules.kinds[1], SBX_K_SECTION);
    CHECK_EQ(fd->rules.dupe_scope, SBX_SCOPE_BAND_MODE);
    CHECK_EQ(fd->rules.points_cw, 2);
    CHECK_EQ(fd->rules.points_phone, 1);
    CHECK_EQ(fd->rules.points_data, 2);
    CHECK_EQ(fd->rules.mult_field, -1);
    CHECK(contest_preset(-1) == 0 && contest_preset(CONTEST_PRESETS) == 0);
    for (int i = 0; i < CONTEST_PRESETS; i++) {
        const struct contest_preset *p = contest_preset(i);

        CHECK(p != 0 && strlen(p->code) == 2);
        CHECK_EQ(contest_preset_of(p->code), i);
        CHECK(p->rules.fields >= 1 && p->rules.fields <= 6);
        CHECK(p->rules.mult_field < (int)p->rules.fields);
        CHECK(strlen(p->rules.name) < 24);
        CHECK(strlen(tr_id(p->name)) > 0 && strlen(tr_id(p->rcvd_hint)) <= 12);   /* a keyboard's title */
        for (int k = 0; k < i; k++)
            CHECK(strcmp(contest_preset(k)->code, p->code) != 0);
        CHECK_EQ(p->rst, p->rules.kinds[0] == SBX_K_RST);
    }
    CHECK_EQ(contest_preset_of("XX"), -1);
    CHECK_EQ(contest_preset_of(""), -1);
    CHECK_EQ(contest_preset_of(0), -1);
    /* fieldday.rs power_multiplier: 5 W on batteries x5, else 2 to 100 W, 1 above */
    CHECK_EQ(contest_power_mult(CONTEST_PWR_QRP_NATURAL), 5);
    CHECK_EQ(contest_power_mult(CONTEST_PWR_QRP), 2);
    CHECK_EQ(contest_power_mult(CONTEST_PWR_LOW), 2);
    CHECK_EQ(contest_power_mult(CONTEST_PWR_HIGH), 1);
    CHECK_EQ(contest_power_mw(CONTEST_PWR_QRP_NATURAL), 5000);
    CHECK_EQ(contest_power_mw(CONTEST_PWR_LOW), 100000);
    CHECK(contest_power_mw(CONTEST_PWR_HIGH) > 100000);
    CHECK(contest_power_natural(CONTEST_PWR_QRP_NATURAL) && !contest_power_natural(CONTEST_PWR_QRP));
    CHECK_EQ(contest_power_mult(99), 1);        /* out of range: the least */
}

/* ------------------------------------------------------------ fields */

static int ok(int kind, const char *t)
{
    return contest_kind_ok(kind, t, (int)strlen(t));
}

static void kinds(void)
{
    /* crates/contest/tests/contest.rs class_text_and_exchange_checks */
    CHECK(ok(SBX_K_RST, "599") && ok(SBX_K_RST, "59") && !ok(SBX_K_RST, "609") && !ok(SBX_K_RST, "590"));
    CHECK(ok(SBX_K_SERIAL, "1") && ok(SBX_K_SERIAL, "99999") && !ok(SBX_K_SERIAL, "0") && !ok(SBX_K_SERIAL, "100000"));
    CHECK(ok(SBX_K_GRID, "FN42") && !ok(SBX_K_GRID, "FZ42") && !ok(SBX_K_GRID, "FN4"));
    CHECK(ok(SBX_K_ZONE, "5") && !ok(SBX_K_ZONE, "0") && !ok(SBX_K_ZONE, "91"));
    /* and lib.rs Kind::accepts's edges */
    CHECK(ok(SBX_K_RST, "111") && ok(SBX_K_RST, "11") && !ok(SBX_K_RST, "5") && !ok(SBX_K_RST, "5999"));
    CHECK(!ok(SBX_K_RST, "059") && !ok(SBX_K_RST, "699") && !ok(SBX_K_RST, "5A9") && !ok(SBX_K_RST, ""));
    CHECK(ok(SBX_K_SERIAL, "00001") && !ok(SBX_K_SERIAL, "000000") && !ok(SBX_K_SERIAL, "1A"));
    CHECK(ok(SBX_K_CLASS, "1A") && ok(SBX_K_CLASS, "99F") && ok(SBX_K_CLASS, "12F"));
    CHECK(!ok(SBX_K_CLASS, "0A") && !ok(SBX_K_CLASS, "100A") && !ok(SBX_K_CLASS, "A") && !ok(SBX_K_CLASS, "3G"));
    CHECK(!ok(SBX_K_CLASS, "3a") && !ok(SBX_K_CLASS, "A3") && !ok(SBX_K_CLASS, "") && !ok(SBX_K_CLASS, "1AA"));
    CHECK(ok(SBX_K_SECTION, "CT") && ok(SBX_K_SECTION, "ENY") && ok(SBX_K_SECTION, "DX") && ok(SBX_K_SECTION, "WCFL"));
    CHECK(!ok(SBX_K_SECTION, "C") && !ok(SBX_K_SECTION, "CT5") && !ok(SBX_K_SECTION, "ABCDE") && !ok(SBX_K_SECTION, "ct"));
    CHECK(ok(SBX_K_STATE, "MA") && !ok(SBX_K_STATE, "NYC") && !ok(SBX_K_STATE, "M"));
    CHECK(ok(SBX_K_ZONE, "90") && ok(SBX_K_ZONE, "05") && !ok(SBX_K_ZONE, "100") && !ok(SBX_K_ZONE, "5A"));
    CHECK(ok(SBX_K_GRID, "AA00") && ok(SBX_K_GRID, "RR99") && !ok(SBX_K_GRID, "SA00") && !ok(SBX_K_GRID, "FN42AA"));
    CHECK(!ok(SBX_K_GRID, "fn42") && !ok(SBX_K_GRID, "F N4"));
    CHECK(ok(SBX_K_NAME, "BOB") && !ok(SBX_K_NAME, "BOB1"));
    CHECK(ok(SBX_K_POWER, "100") && ok(SBX_K_POWER, "KW") && !ok(SBX_K_POWER, "1KW"));
    CHECK(ok(SBX_K_ANY, "X") && !ok(SBX_K_ANY, ""));
    CHECK(!ok(99, "599") && !ok(-1, "599"));
    CHECK(!contest_kind_ok(SBX_K_SERIAL, "123456789012", 12));  /* no overflow into "1" */
}

static void exchanges(void)
{
    const struct contest_preset *fd = contest_preset(CONTEST_FD), *sn = contest_preset(CONTEST_SERIAL);
    static const char *const good[] = { "3A CT", "12F ENY", "1B DX", "  2E   EPA " };
    static const char *const bad[] = { "3A CT X", "0A CT", "3G CT", "100A CT", "A CT", "3A C", "3A CT5" };
    char t[64];
    int at;

    /* the crate's: good and bad Field Day exchanges */
    for (unsigned i = 0; i < sizeof good / sizeof good[0]; i++)
        CHECK_EQ(contest_exch_check(fd, good[i], &at), CONTEST_EX_OK);
    for (unsigned i = 0; i < sizeof bad / sizeof bad[0]; i++)
        CHECK(contest_exch_check(fd, bad[i], &at) != CONTEST_EX_OK);
    CHECK_EQ(contest_exch_check(fd, "3A", &at), CONTEST_EX_SHORT);
    CHECK_EQ(contest_exch_check(fd, "3A CT X", &at), CONTEST_EX_LONG);
    CHECK_EQ(contest_exch_check(fd, "3G CT", &at), CONTEST_EX_BAD);
    CHECK_EQ(at, 0);
    CHECK_EQ(contest_exch_check(fd, "3A C", &at), CONTEST_EX_BAD);
    CHECK_EQ(at, 1);
    CHECK_EQ(contest_exch_check(fd, "", &at), CONTEST_EX_EMPTY);
    CHECK_EQ(contest_exch_check(fd, "    ", &at), CONTEST_EX_EMPTY);
    CHECK_EQ(contest_exch_check(fd, 0, &at), CONTEST_EX_EMPTY);
    CHECK_EQ(contest_exch_check(0, "3A CT", &at), CONTEST_EX_EMPTY);
    CHECK_EQ(contest_exch_check(fd, "3A\tCT", 0), CONTEST_EX_BAD);  /* a tab is not a space: as the crate */
    CHECK_EQ(contest_exch_check(sn, "599 12", 0), CONTEST_EX_OK);
    CHECK_EQ(contest_exch_check(sn, "12", 0), CONTEST_EX_SHORT);     /* an RST alone (the page fills it first) */
    CHECK_EQ(contest_exch_check(sn, "599 0", &at), CONTEST_EX_BAD);
    CHECK_EQ(at, 1);
    /* garbage: never past the text, always one of the answers */
    for (int k = 0; k < 20000; k++) {
        int n = (int)(rnd() % 40), r;

        for (int i = 0; i < n; i++)
            t[i] = (char)(rnd() % 6 ? (int)(rnd() % 96 + 32) : (int)(rnd() % 256));
        t[n] = 0;
        r = contest_exch_check(contest_preset((int)(rnd() % CONTEST_PRESETS)), t, &at);
        CHECK(r >= CONTEST_EX_OK && r <= CONTEST_EX_BAD);
        if (r == CONTEST_EX_BAD)
            CHECK(at >= 0 && at < 6);
    }
}

/* ------------------------------------------------------------ typing */

static void typing(void)
{
    const struct contest_preset *fd = contest_preset(CONTEST_FD), *sn = contest_preset(CONTEST_SERIAL),
                                *stp = contest_preset(CONTEST_STATE), *gr = contest_preset(CONTEST_GRID),
                                *zn = contest_preset(CONTEST_ZONE);
    char call[CONTEST_CALL_MAX + 1], exch[CONTEST_TYPED_MAX + 1], t[64];
    int n, l;

    CHECK_EQ(contest_norm("  k1abc \t 3a   ct  ", t, sizeof t), 11);
    CHECK_STR(t, "K1ABC 3A CT");
    CHECK_EQ(contest_norm("a|b*c\r\nd\x01\xff", t, sizeof t), 4);   /* the journal's own, controls, bytes over 126 */
    CHECK_STR(t, "ABCD");
    CHECK_EQ(contest_norm("ABCDEFGH", t, 5), 4);
    CHECK_STR(t, "ABCD");
    CHECK_EQ(contest_norm("AB CD", t, 3), 2);                       /* no space left at the end */
    CHECK_STR(t, "AB");
    CHECK_EQ(contest_norm(0, t, sizeof t), 0);
    CHECK_EQ(contest_norm("X", t, 0), 0);

    CHECK(contest_split(" k1abc  3a ct", call, sizeof call, exch, sizeof exch));
    CHECK_STR(call, "K1ABC");
    CHECK_STR(exch, "3A CT");
    CHECK(contest_split("N0CALL", call, sizeof call, exch, sizeof exch));
    CHECK_STR(call, "N0CALL");
    CHECK_STR(exch, "");
    CHECK(!contest_split("   ", call, sizeof call, exch, sizeof exch));
    CHECK(!contest_split("", call, sizeof call, exch, sizeof exch));
    CHECK(contest_split("ABCDEFGHIJKLMNOPQRS 1A CT", call, sizeof call, exch, sizeof exch));
    CHECK_EQ((int)strlen(call), CONTEST_CALL_MAX);                 /* cut to fit; contest_call_ok says no */

    /* crates/logbook Qso::validate */
    CHECK(contest_call_ok("K1ABC") && contest_call_ok("N0CALL") && contest_call_ok("K1ABC/P"));
    CHECK(contest_call_ok("W1AW/VE3XYZ") && contest_call_ok("k1abc"));
    CHECK(!contest_call_ok("XX") && !contest_call_ok("K1") && !contest_call_ok("ABC") && !contest_call_ok("123"));
    CHECK(!contest_call_ok("K1-ABC") && !contest_call_ok("K1 ABC") && !contest_call_ok("") && !contest_call_ok(0));
    CHECK(contest_call_ok("ABCDEFGHIJKL1") && !contest_call_ok("ABCDEFGHIJKLM1"));   /* 13, 14 */

    /* the RST left out */
    CHECK_EQ(contest_rcvd_fill(sn, "CW", "12", t, sizeof t), 6);
    CHECK_STR(t, "599 12");
    contest_rcvd_fill(sn, "SSB", "12", t, sizeof t);
    CHECK_STR(t, "59 12");
    contest_rcvd_fill(sn, "FT8", " 7 ", t, sizeof t);
    CHECK_STR(t, "599 7");
    contest_rcvd_fill(sn, "CW", "579 12", t, sizeof t);
    CHECK_STR(t, "579 12");
    contest_rcvd_fill(sn, "CW", "", t, sizeof t);
    CHECK_STR(t, "");
    contest_rcvd_fill(sn, "CW", "59", t, sizeof t);                /* one number: the serial (all send 599) */
    CHECK_STR(t, "599 59");
    contest_rcvd_fill(sn, "CW", "599 12 7", t, sizeof t);          /* too many: left for the check to say so */
    CHECK_STR(t, "599 12 7");
    contest_rcvd_fill(stp, "CW", "ma", t, sizeof t);
    CHECK_STR(t, "599 MA");
    contest_rcvd_fill(fd, "CW", "3a ct", t, sizeof t);              /* no RST in Field Day */
    CHECK_STR(t, "3A CT");
    contest_rcvd_fill(fd, "CW", "3A", t, sizeof t);
    CHECK_STR(t, "3A");
    CHECK_EQ(contest_rcvd_fill(sn, "CW", "12", t, 4), 0);           /* no room */
    CHECK_STR(t, "");

    /* our part */
    CHECK(contest_my_ok(fd, "1b ct", t, sizeof t));
    CHECK_STR(t, "1B CT");
    CHECK(contest_my_ok(fd, " 12a   eny ", t, sizeof t));
    CHECK_STR(t, "12A ENY");
    CHECK(!contest_my_ok(fd, "1B", t, sizeof t));
    CHECK_STR(t, "");
    CHECK(!contest_my_ok(fd, "1G CT", t, sizeof t));
    CHECK(!contest_my_ok(fd, "1B CT X", t, sizeof t));
    CHECK(!contest_my_ok(fd, "CT 1B", t, sizeof t));
    CHECK(!contest_my_ok(fd, "1B CT                                                            X", t, sizeof t));
    CHECK(contest_my_ok(stp, "ct", t, sizeof t));
    CHECK_STR(t, "CT");
    CHECK(!contest_my_ok(stp, "CT MA", t, sizeof t));
    CHECK(contest_my_ok(zn, "5", t, sizeof t));
    CHECK(!contest_my_ok(zn, "91", t, sizeof t));
    CHECK(contest_my_ok(gr, "fn31", t, sizeof t));
    CHECK_STR(t, "FN31");
    CHECK(!contest_my_ok(gr, "FN31PR", t, sizeof t));
    CHECK(!contest_my_ok(sn, "599", t, sizeof t));                  /* nothing to set: the serial */
    CHECK(!contest_my_ok(0, "1B CT", t, sizeof t));
    CHECK(!contest_my_ok(fd, "1B CT", t, 5));                        /* no room for it */

    CHECK(contest_fd_class("12A ENY", &n, &l));
    CHECK_EQ(n, 12);
    CHECK_EQ(l, 'A');
    CHECK(contest_fd_class("1B CT", &n, &l) && n == 1 && l == 'B');
    CHECK(!contest_fd_class("", &n, &l) && !contest_fd_class("CT", &n, &l) && !contest_fd_class(0, &n, &l));
}

/* ------------------------------------------------------------ modes, time */

static void modes_time(void)
{
    /* crates/logbook mode_group */
    CHECK_EQ(contest_group("CW"), CONTEST_CW);
    CHECK_EQ(contest_group("cw"), CONTEST_CW);
    static const char *const phone[] = { "SSB", "USB", "LSB", "FM", "AM", "DV", "DMR", "DSTAR", "C4FM", "M17", "ssb" };
    for (unsigned i = 0; i < sizeof phone / sizeof phone[0]; i++)
        CHECK_EQ(contest_group(phone[i]), CONTEST_PHONE);
    static const char *const data[] = { "FT8", "FT4", "RTTY", "PSK31", "CWR", "", "SSBX" };
    for (unsigned i = 0; i < sizeof data / sizeof data[0]; i++)
        CHECK_EQ(contest_group(data[i]), CONTEST_DATA);
    CHECK_EQ(contest_group(0), CONTEST_DATA);

    CHECK_STR(contest_radio_mode(RADIO_USB), "SSB");
    CHECK_STR(contest_radio_mode(RADIO_LSB), "SSB");
    CHECK_STR(contest_radio_mode(RADIO_CWR), "CW");
    CHECK_STR(contest_radio_mode(RADIO_RTTY), "RTTY");
    CHECK_STR(contest_radio_mode(RADIO_WFM), "FM");
    CHECK_STR(contest_radio_mode(RADIO_DV), "DSTAR");
    CHECK_STR(contest_radio_mode(RADIO_P25), "");               /* not logged */
    CHECK_STR(contest_radio_mode(-1), "");
    CHECK_STR(contest_mode_pick(0), "");
    CHECK_STR(contest_mode_pick(1), "FT8");
    CHECK_STR(contest_mode_pick(CONTEST_MODES - 1), "PSK31");
    CHECK_STR(contest_mode_pick(CONTEST_MODES), "");
    for (int i = 1; i < CONTEST_MODES; i++)
        CHECK_EQ(contest_group(contest_mode_pick(i)), CONTEST_DATA);

    /* calendar.timegm, and the crate's own (lib.rs's test) */
    CHECK_EQ(contest_seconds(20000101, 0), 0);
    CHECK_EQ(contest_seconds(20000301, 0), 60u * 86400);
    CHECK_EQ(contest_seconds(20000229, 120000), 5140800u);
    CHECK_EQ(contest_seconds(20240229, 235959), 762566399u);
    CHECK_EQ(contest_seconds(20260627, 180100), 835898460u);
    CHECK_EQ(contest_seconds(20991231, 235959), 3155759999u);
    CHECK_EQ(contest_seconds(21000228, 10203), 3160774923u);
    CHECK_EQ(contest_seconds(21000301, 0), 3160857600u);
    CHECK_EQ(contest_seconds(19991231, 0), 0);
    CHECK_EQ(contest_seconds(20261300, 0), 0);
    CHECK_EQ(contest_seconds(20261200, 0), 0);
}

/* ------------------------------------------------------------ the book */

static struct contest_book bk, bk2;

static struct contest_qso qso(const char *call, uint32_t time, uint32_t khz, const char *mode, const char *rcvd)
{
    struct contest_qso q;

    memset(&q, 0, sizeof q);
    strcpy(q.call, call);
    strcpy(q.mode, mode);
    strcpy(q.sent, "1B CT");
    strcpy(q.rcvd, rcvd);
    q.date = 20260627;
    q.time = time;
    q.hz = khz * 1000;
    return q;
}

static void book(void)
{
    struct contest_qso q;
    char t[32];

    contest_book_clear(&bk);
    CHECK_EQ(bk.n, 0);
    CHECK_EQ(bk.set.preset, CONTEST_FD);
    CHECK_EQ(bk.set.power, CONTEST_PWR_QRP_NATURAL);
    q = qso("K1ABC", 180100, 14025, "CW", "3A CT");
    CHECK_EQ(contest_qso_ok(&q), 0);
    CHECK_EQ(contest_book_add(&bk, &q), 0);
    /* the crate's refusals: a call, a date, a time, no mode */
    q = qso("XX", 180000, 14025, "CW", "3A CT");
    CHECK_EQ(contest_book_add(&bk, &q), -1);
    q = qso("K1ABC", 180000, 14025, "CW", "3A CT");
    q.date = 20260231;
    CHECK_EQ(contest_book_add(&bk, &q), -1);
    q.date = 20280229;                          /* a leap day */
    CHECK_EQ(contest_qso_ok(&q), 0);
    q.date = 21000229;                          /* 2100 is not a leap year */
    CHECK_EQ(contest_qso_ok(&q), -1);
    q = qso("K1ABC", 186000, 14025, "CW", "3A CT");
    CHECK_EQ(contest_book_add(&bk, &q), -1);
    q = qso("K1ABC", 240000, 14025, "CW", "3A CT");
    CHECK_EQ(contest_qso_ok(&q), -1);
    q = qso("K1ABC", 180060, 14025, "CW", "3A CT");
    CHECK_EQ(contest_qso_ok(&q), -1);
    q = qso("K1ABC", 180000, 14025, "", "3A CT");
    CHECK_EQ(contest_book_add(&bk, &q), -1);
    CHECK_EQ(bk.n, 1);
    q = qso("N0CALL", 180200, 7030, "CW", "1D ENY");
    CHECK_EQ(contest_book_add(&bk, &q), 0);
    CHECK_EQ(contest_book_find(&bk, &q), 1);
    q.time = 180201;
    CHECK_EQ(contest_book_find(&bk, &q), -1);
    CHECK_EQ(contest_book_remove(&bk, 0), 0);
    CHECK_STR(bk.q[0].call, "N0CALL");
    CHECK_EQ(contest_book_remove(&bk, 1), -1);
    CHECK_EQ(contest_book_remove(&bk, -1), -1);
    /* full at the library's 500 */
    contest_book_clear(&bk);
    for (int i = 0; i < CONTEST_N; i++) {
        q = qso("K1ABC", 180000 + i % 60 + i / 60 * 100, 14025, "CW", "3A CT");
        CHECK_EQ(contest_book_add(&bk, &q), 0);
    }
    q = qso("K1ABC", 235959, 14025, "CW", "3A CT");
    CHECK_EQ(contest_book_add(&bk, &q), -2);
    CHECK_EQ(bk.n, CONTEST_N);

    /* what we send, the serial numbers */
    contest_book_clear(&bk);
    CHECK_EQ(contest_sent(&bk, "CW", 1, t, sizeof t), 0);           /* our part not set */
    strcpy(bk.set.my_exch, "1B CT");
    CHECK_EQ(contest_sent(&bk, "CW", 1, t, sizeof t), 5);
    CHECK_STR(t, "1B CT");
    bk.set.preset = CONTEST_SERIAL;
    bk.set.my_exch[0] = 0;
    CHECK_EQ(contest_next_serial(&bk), 1);
    contest_sent(&bk, "CW", contest_next_serial(&bk), t, sizeof t);
    CHECK_STR(t, "599 001");
    q = qso("K1ABC", 140000, 14025, "CW", "599 5");
    strcpy(q.sent, t);
    contest_book_add(&bk, &q);
    CHECK_EQ(contest_next_serial(&bk), 2);
    contest_sent(&bk, "SSB", contest_next_serial(&bk), t, sizeof t);
    CHECK_STR(t, "59 002");
    strcpy(bk.q[0].sent, "599 1234");
    CHECK_EQ(contest_next_serial(&bk), 1235);
    contest_sent(&bk, "CW", 12345, t, sizeof t);
    CHECK_STR(t, "599 12345");
    strcpy(bk.q[0].sent, "599 99999");
    CHECK_EQ(contest_next_serial(&bk), 99999);  /* the most a serial field takes */
    contest_book_remove(&bk, 0);                /* DEL: the number used again */
    CHECK_EQ(contest_next_serial(&bk), 1);
    bk.set.preset = CONTEST_STATE;
    strcpy(bk.set.my_exch, "CT");
    contest_sent(&bk, "FM", 0, t, sizeof t);
    CHECK_STR(t, "59 CT");
    bk.set.preset = CONTEST_GRID;
    strcpy(bk.set.my_exch, "FN31");
    contest_sent(&bk, "CW", 0, t, sizeof t);
    CHECK_STR(t, "FN31");
    CHECK_EQ(contest_sent(&bk, "CW", 0, t, 4), 0);
    bk.set.preset = 99;
    CHECK_EQ(contest_sent(&bk, "CW", 0, t, sizeof t), 0);
}

/* contacts @spacing seconds apart from 12:00:00, the last at @last */
static void rates(void)
{
    uint32_t r10, r60, now;
    struct contest_qso q;

    contest_book_clear(&bk);
    now = contest_seconds(20260627, 130000);
    contest_rates(&bk, now, &r10, &r60);
    CHECK(r10 == 0 && r60 == 0);
    /* one a minute from 12:00 to 12:59: 60 in the hour, 10 in the last ten minutes */
    for (int m = 0; m < 60; m++) {
        q = qso("K1ABC", 120000 + (uint32_t)m * 100, 14025, "CW", "3A CT");
        contest_book_add(&bk, &q);
    }
    contest_rates(&bk, now, &r10, &r60);
    CHECK_EQ(r10, 9 * 6);                       /* 12:51 .. 12:59; 12:50:00 is 600 s before: out */
    CHECK_EQ(r60, 59);                          /* 12:01 .. 12:59; 12:00:00 is 3600 s before: out */
    contest_rates(&bk, now - 1, &r10, &r60);    /* 12:59:59 */
    CHECK_EQ(r10, 60);
    CHECK_EQ(r60, 60);
    contest_rates(&bk, contest_seconds(20260627, 125930), &r10, &r60);
    CHECK_EQ(r10, 60);                          /* 12:50 .. 12:59 */
    CHECK_EQ(r60, 60);
    contest_rates(&bk, contest_seconds(20260627, 140000), &r10, &r60);
    CHECK(r10 == 0 && r60 == 0);                /* an hour quiet */
    contest_rates(&bk, contest_seconds(20260627, 133000), &r10, &r60);
    CHECK_EQ(r10, 0);
    CHECK_EQ(r60, 29);                          /* 12:31 .. 12:59 */
    /* a burst: 20 in the last two minutes */
    for (int s = 0; s < 20; s++) {
        q = qso("N0CALL", 130000 + (uint32_t)(s / 10) * 100 + (uint32_t)(s % 10) * 5, 7030, "CW", "1D ENY");
        contest_book_add(&bk, &q);
    }
    contest_rates(&bk, contest_seconds(20260627, 130200), &r10, &r60);
    CHECK_EQ(r10, (20 + 7) * 6);                /* 12:53 .. 12:59 and the burst */
    CHECK_EQ(r60, 20 + 57);                     /* 12:03 .. 12:59 and the burst */
    /* a clock set back: contacts "after" now are not counted; bad dates never */
    contest_rates(&bk, contest_seconds(20260627, 120500), &r10, &r60);
    CHECK_EQ(r10, 6 * 6);                       /* 12:00 .. 12:05 */
    CHECK_EQ(r60, 6);
    bk.q[0].date = 20261399;
    contest_rates(&bk, contest_seconds(20260627, 120500), &r10, &r60);
    CHECK_EQ(r60, 5);
    contest_rates(&bk, 0, &r10, &r60);
    CHECK(r10 == 0 && r60 == 0);
}

/* ------------------------------------------------------------ the journal */

/* the XOR of @s up to '*': as the format says, worked out here apart */
static unsigned xor_of(const char *s)
{
    unsigned x = 0;

    for (; *s && *s != '*'; s++)
        x ^= (unsigned char)*s;
    return x;
}

static void journal_lines(void)
{
    struct contest_qso q = qso("K1ABC", 180100, 14025, "CW", "3A CT");
    struct contest_setup s;
    char line[CONTEST_LINE_MAX], want[CONTEST_LINE_MAX];
    int n;

    n = contest_line_qso(line, sizeof line, &q);
    format(want, sizeof want, "Q|20260627|180100|14025000|CW|K1ABC|1B CT|3A CT*%02X\r\n",
           xor_of("Q|20260627|180100|14025000|CW|K1ABC|1B CT|3A CT"));
    CHECK_STR(line, want);
    CHECK_EQ(n, (int)strlen(want));
    contest_book_clear(&bk);
    CHECK_EQ(contest_apply(&bk, line, n), CONTEST_L_QSO);
    CHECK_EQ(bk.n, 1);
    CHECK(!memcmp(&bk.q[0], &q, sizeof q));     /* read back the same */
    CHECK_EQ(contest_apply(&bk, line, n - 2), CONTEST_L_QSO);  /* without its CR LF */
    CHECK_EQ(contest_apply(&bk, line, n - 1), CONTEST_L_QSO);  /* LF only */
    CHECK_EQ(bk.n, 1);                          /* the same line again (a write the card said failed): once */
    q.time = 180101;                            /* a second later: another contact */
    n = contest_line_qso(line, sizeof line, &q);
    CHECK_EQ(contest_apply(&bk, line, n), CONTEST_L_QSO);
    q.time = 180100;
    n = contest_line_qso(line, sizeof line, &q);
    CHECK_EQ(contest_apply(&bk, line, n), CONTEST_L_QSO);     /* not the last: added */
    CHECK_EQ(bk.n, 3);
    n = contest_line_del(line, sizeof line, &q);
    format(want, sizeof want, "X|20260627|180100|K1ABC*%02X\r\n", xor_of("X|20260627|180100|K1ABC"));
    CHECK_STR(line, want);
    CHECK_EQ(contest_apply(&bk, line, n), CONTEST_L_DEL);
    CHECK_EQ(bk.n, 2);
    CHECK_EQ(contest_apply(&bk, line, n), CONTEST_L_DEL);
    CHECK_EQ(bk.n, 1);
    CHECK_EQ(bk.q[0].time, 180101);
    q.time = 180101;
    n = contest_line_del(line, sizeof line, &q);
    CHECK_EQ(contest_apply(&bk, line, n), CONTEST_L_DEL);
    CHECK_EQ(bk.n, 0);
    CHECK_EQ(contest_apply(&bk, line, n), -3);  /* nothing left to remove */

    memset(&s, 0, sizeof s);
    s.preset = CONTEST_STATE;
    s.power = CONTEST_PWR_LOW;
    strcpy(s.my_call, "N0CALL");
    strcpy(s.my_exch, "CT");
    n = contest_line_setup(line, sizeof line, &s);
    format(want, sizeof want, "S|ST|N0CALL|CT|2*%02X\r\n", xor_of("S|ST|N0CALL|CT|2"));
    CHECK_STR(line, want);
    CHECK_EQ(contest_apply(&bk, line, n), CONTEST_L_SETUP);
    CHECK(!memcmp(&bk.set, &s, sizeof s));
    s.my_call[0] = s.my_exch[0] = 0;            /* nothing set yet */
    s.preset = CONTEST_FD;
    n = contest_line_setup(line, sizeof line, &s);
    CHECK(find(line, "S|FD|||2*") == line);
    CHECK_EQ(contest_apply(&bk, line, n), CONTEST_L_SETUP);
    CHECK_EQ(bk.set.preset, CONTEST_FD);
    CHECK_STR(bk.set.my_exch, "");

    /* what may not go in a field is left out, so the line reads back */
    q = qso("K1ABC", 180100, 14025, "CW", "3A|CT*X");
    n = contest_line_qso(line, sizeof line, &q);
    CHECK(n > 0 && find(line, "|3ACTX*") != 0);
    CHECK_EQ(contest_apply(&bk, line, n), CONTEST_L_QSO);
    q = qso("XX", 180100, 14025, "CW", "3A CT");
    CHECK_EQ(contest_line_qso(line, sizeof line, &q), -1);       /* not a contact: not written */
    CHECK_EQ(contest_line_del(line, sizeof line, &q), -1);
    q = qso("K1ABC", 180100, 14025, "CW", "3A CT");
    CHECK_EQ(contest_line_qso(line, 20, &q), -1);                /* no room */
    s.preset = 9;
    CHECK_EQ(contest_line_setup(line, sizeof line, &s), -1);

    /* not lines */
    contest_book_clear(&bk);
    static const char *const bad[] = {
        "", "*00", "Q", "Q|*51", "garbage", "S|FD|N0CALL|1B CT|0*00",           /* a wrong checksum */
        "S|ZZ|N0CALL|1B CT|0", "S|FD|N0CALL|1B CT|9", "S|FD|N0CALL|1B CT", "S|FD|n0call|1B CT|0",
        "Q|20260627|180100|14025000|CW|K1ABC|1B CT", "Q|20260627|180100|14025000|CW|K1ABC|1B CT|3A CT|X",
        "Q|20260231|180100|14025000|CW|K1ABC|1B CT|3A CT", "Q|20260627|186100|14025000|CW|K1ABC|1B CT|3A CT",
        "Q|20260627|180100|14025000||K1ABC|1B CT|3A CT", "Q|20260627|180100|14025000|CW|XX|1B CT|3A CT",
        "Q|2026062a|180100|14025000|CW|K1ABC|1B CT|3A CT", "Q|20260627|180100|1402500000|CW|K1ABC|1B CT|3A CT",
        "Q|20260627|180100|14025000|CW|K1ABCDEFGHIJKL|1B CT|3A CT", "Q|20260627|180100|14025000|CW|K1ABC|1B  CT|3A CT",
        "Q|20260627|180100|14025000|CW|K1ABC|1B CT|3A CT 12345678901234", "X|20260627|180100", "Z|1|2",
        "Q 20260627 180100 14025000 CW K1ABC 1B CT 3A CT",
    };
    for (unsigned i = 0; i < sizeof bad / sizeof bad[0]; i++) {
        char sealed[CONTEST_LINE_MAX + 8];

        /* sealed with the right checksum unless it has a '*' of its own */
        if (find(bad[i], "*") || !bad[i][0])
            format(sealed, sizeof sealed, "%s", bad[i]);
        else
            format(sealed, sizeof sealed, "%s*%02X", bad[i], xor_of(bad[i]));
        CHECK_EQ(contest_apply(&bk, sealed, (int)strlen(sealed)), -1);
    }
    CHECK_EQ(bk.n, 0);
    CHECK_EQ(bk.set.preset, CONTEST_FD);
    /* the full log refuses more */
    contest_book_clear(&bk);
    bk.n = CONTEST_N;
    q = qso("K1ABC", 180100, 14025, "CW", "3A CT");
    n = contest_line_qso(line, sizeof line, &q);
    CHECK_EQ(contest_apply(&bk, line, n), -2);
}

/* a journal of @k lines: a setup, then contacts, a removal */
static int journal(char *out, int size, int k)
{
    struct contest_setup s;
    char line[CONTEST_LINE_MAX];
    int n = 0;

    memset(&s, 0, sizeof s);
    s.preset = CONTEST_FD;
    strcpy(s.my_call, "N0CALL");
    strcpy(s.my_exch, "1B CT");
    out[0] = 0;
    n += contest_line_setup(out, size, &s);
    for (int i = 1; i < k; i++) {
        struct contest_qso q = qso(i % 3 ? "K1ABC" : "N0CALL", 180000 + (uint32_t)(i / 60) * 100 + (uint32_t)(i % 60),
                                   i % 2 ? 14025 : 7030, i % 4 ? "CW" : "SSB", "3A CT");

        if (i == k - 2 && k > 4)
            n += contest_line_del(line, sizeof line, &bk.q[0]), append(out, line);   /* bk: the expected, below */
        else
            n += contest_line_qso(line, sizeof line, &q), append(out, line);
        if (!(i == k - 2 && k > 4))
            contest_book_add(&bk, &q);
        else
            contest_book_remove(&bk, contest_book_find(&bk, &bk.q[0]));
    }
    CHECK_EQ(n, (int)strlen(out));
    return n;
}

static char text[64 * 1024], cut[64 * 1024];

static void recovery(void)
{
    struct contest_load r;
    struct contest_book want;
    char line[CONTEST_LINE_MAX];
    int n, lines = 12, last, ends;

    contest_book_clear(&bk);
    n = journal(text, sizeof text, lines);
    want = bk;
    want.set.preset = CONTEST_FD;
    strcpy(want.set.my_call, "N0CALL");
    strcpy(want.set.my_exch, "1B CT");
    contest_load(&bk2, text, n, &r);
    CHECK_EQ(r.lines, lines);
    CHECK_EQ(r.bad, 0);
    CHECK_EQ(r.cut, 0);
    CHECK_EQ(bk2.n, want.n);
    CHECK(!memcmp(&bk2, &want, sizeof want));   /* the same book, removal applied */
    CHECK_EQ(bk2.n, lines - 3);                 /* the setup, the removal and what it removed */

    /* the last line cut at every byte: the rest read, it skipped */
    for (last = n - 1; last > 0 && text[last - 1] != '\n'; last--)
        ;
    ends = n;
    for (int k = last + 1; k < ends; k++) {
        memcpy(cut, text, (unsigned)k);
        contest_load(&bk2, cut, k, &r);
        CHECK_EQ(r.cut, 1);
        CHECK_EQ(r.bad, 0);
        CHECK_EQ(r.lines, lines - 1);
        /* contest_card.c then starts the next line on a line of its own */
        memcpy(cut + k, "\r\n", 2);
        {
            struct contest_qso q = qso("N0CALL", 190000, 21025, "CW", "2E EPA");
            int m = contest_line_qso(line, sizeof line, &q);

            memcpy(cut + k + 2, line, (unsigned)m);
            contest_load(&bk2, cut, k + 2 + m, &r);
            CHECK_EQ(r.cut, 0);
            if (k >= n - 2) {                   /* only its line end was missing: whole again */
                CHECK_EQ(r.bad, 0);
                CHECK_EQ(r.lines, lines + 1);
            } else {
                CHECK_EQ(r.bad, 1);             /* the cut one, now ended: skipped */
                CHECK_EQ(r.lines, lines);
            }
            CHECK_STR(bk2.q[bk2.n - 1].call, "N0CALL");
            CHECK_EQ(bk2.q[bk2.n - 1].hz, 21025000);
        }
    }
    /* the line end cut between CR and LF: that line skipped too (its end unknown) */
    contest_load(&bk2, text, n - 1, &r);
    CHECK_EQ(r.cut, 1);
    CHECK_EQ(r.lines, lines - 1);
    /* LF line ends, blank lines, a card's zero-filled tail after a power cut */
    {
        int k = 0;

        for (int i = 0; i < n; i++)
            if (text[i] != '\r')
                cut[k++] = text[i];
        cut[k++] = '\n';
        cut[k++] = '\n';
        memset(cut + k, 0, 512);
        contest_load(&bk2, cut, k + 512, &r);
        CHECK_EQ(r.lines, lines);
        CHECK_EQ(r.bad, 0);
        CHECK_EQ(r.cut, 0);
        CHECK(!memcmp(&bk2, &want, sizeof want));
    }
    /* a zero run in the middle (a lost sector): those lines skipped, the rest read */
    memcpy(cut, text, (unsigned)n);
    memset(cut + 100, 0, 40);
    contest_load(&bk2, cut, n, &r);
    CHECK(r.bad >= 1 && r.bad <= 3);
    CHECK(r.lines >= lines - 3 && r.lines + r.bad <= lines);
    CHECK_EQ(r.cut, 0);
    /* every byte changed in turn: a line or two lost, never more, never a crash */
    for (int i = 0; i < n; i++) {
        memcpy(cut, text, (unsigned)n);
        cut[i] = (char)(cut[i] ^ (1 + rnd() % 255));
        contest_load(&bk2, cut, n, &r);
        /* (a lost LF joins two lines; a lost contact fails its removal too) */
        CHECK(r.lines >= lines - 3 && r.lines <= lines);
        CHECK(bk2.n >= 0 && bk2.n <= CONTEST_N);
    }
    /* random files */
    for (int t = 0; t < 300; t++) {
        int m = (int)(rnd() % 4096);

        for (int i = 0; i < m; i++)
            cut[i] = (char)(rnd() % 4 ? "Q|S*X0123456789ABCDEF\r\n "[rnd() % 24] : (int)(rnd() % 256));
        contest_load(&bk2, cut, m, &r);
        CHECK(bk2.n >= 0 && bk2.n <= CONTEST_N && r.lines >= 0);
        for (int i = 0; i < bk2.n; i++)
            CHECK(strlen(bk2.q[i].call) < sizeof bk2.q[i].call && strlen(bk2.q[i].rcvd) < sizeof bk2.q[i].rcvd);
    }
    contest_load(&bk2, text, 0, &r);
    CHECK(bk2.n == 0 && r.lines == 0 && r.cut == 0);
    /* past the log's 500: the rest counted as skipped, not a crash; the
     * longest lines, so a full log's size is known */
    {
        int m = 0;

        for (int i = 0; i < CONTEST_N + 5; i++) {
            struct contest_qso q = qso("ABCDEFGHIJKL1", 180000 + (uint32_t)(i % 60) + (uint32_t)(i / 60) * 100,
                                       146520, "DSTAR", "99F WCFL");

            memset(q.sent, 'A', CONTEST_SENT_MAX);
            q.sent[CONTEST_SENT_MAX] = 0;
            m += contest_line_qso(cut + m, CONTEST_LINE_MAX, &q);
        }
        contest_load(&bk2, cut, m, &r);
        CHECK_EQ(bk2.n, CONTEST_N);
        CHECK_EQ(r.lines, CONTEST_N);
        CHECK_EQ(r.bad, 5);
        CHECK(m <= 64 * 1024);                  /* a full log fits CONTEST_FILE_MAX (contest_card.h) */
    }
}

/* ------------------------------------------------------------ ADIF, names */

static void adif(void)
{
    struct pota_qso back;
    char rec[CONTEST_ADIF_MAX + 1];
    int n, at = 0;

    contest_book_clear(&bk);
    strcpy(bk.set.my_exch, "1B CT");
    bk.q[0] = qso("K1ABC", 180100, 14025, "CW", "3A CT");
    bk.q[1] = qso("W2XYZ", 181500, 14074, "FT4", "1D ENY");
    bk.q[2] = qso("K4BAD", 183500, 14035, "CW", "3G GA");
    bk.n = 3;
    n = contest_adif_header(rec, sizeof rec);
    CHECK(n > 0 && find(rec, "<ADIF_VER:5>3.1.4") && find(rec, "<EOH>\r\n"));
    CHECK_EQ(contest_adif_header(rec, 10), -1);
    n = contest_adif_record(rec, sizeof rec, &bk, 0, "N0CALL");
    CHECK(n > 0 && n <= CONTEST_ADIF_MAX);
    CHECK(find(rec, "<CALL:5>K1ABC ") && find(rec, "<QSO_DATE:8>20260627 ") && find(rec, "<TIME_ON:6>180100 "));
    CHECK(find(rec, "<BAND:3>20M ") && find(rec, "<FREQ:9>14.025000 ") && find(rec, "<MODE:2>CW "));
    CHECK(find(rec, "<CONTEST_ID:14>ARRL-FIELD-DAY ") && find(rec, "<STX_STRING:5>1B CT ") &&
          find(rec, "<SRX_STRING:5>3A CT "));
    CHECK(find(rec, "<CLASS:2>3A ") && find(rec, "<ARRL_SECT:2>CT ") && find(rec, "<STATION_CALLSIGN:6>N0CALL "));
    CHECK(find(rec, "<EOR>\r\n") && !find(rec, "RST_"));
    /* read back as an ADIF reader reads it */
    CHECK(pota_adif_next(rec, n, &at, &back));
    CHECK_STR(back.call, "K1ABC");
    CHECK_EQ(back.date, 20260627);
    CHECK_EQ(back.time, 180100);
    CHECK_EQ(back.hz, 14025000);
    CHECK_STR(back.mode, "CW");
    n = contest_adif_record(rec, sizeof rec, &bk, 1, "");
    CHECK(find(rec, "<MODE:4>MFSK <SUBMODE:3>FT4 ") && !find(rec, "STATION_CALLSIGN"));
    at = 0;
    CHECK(pota_adif_next(rec, n, &at, &back));
    CHECK_STR(back.mode, "FT4");
    /* a bad exchange: the strings only, no fields made of it */
    contest_adif_record(rec, sizeof rec, &bk, 2, "N0CALL");
    CHECK(find(rec, "<SRX_STRING:5>3G GA ") && !find(rec, "<CLASS:") && !find(rec, "<ARRL_SECT:"));
    CHECK_EQ(contest_adif_record(rec, 50, &bk, 0, "N0CALL"), -1);
    CHECK_EQ(contest_adif_record(rec, sizeof rec, &bk, 3, "N0CALL"), -1);
    CHECK_EQ(contest_adif_record(rec, sizeof rec, &bk, -1, "N0CALL"), -1);
    /* a serial contest: the RSTs and the numbers */
    bk.set.preset = CONTEST_SERIAL;
    bk.q[0] = qso("K1ABC", 140000, 7030, "CW", "579 12");
    strcpy(bk.q[0].sent, "599 007");
    contest_adif_record(rec, sizeof rec, &bk, 0, "N0CALL");
    CHECK(find(rec, "<RST_RCVD:3>579 ") && find(rec, "<SRX:2>12 ") && find(rec, "<RST_SENT:3>599 ") &&
          find(rec, "<STX:1>7 ") && find(rec, "<CONTEST_ID:14>GENERIC-SERIAL "));
    bk.set.preset = CONTEST_ZONE;
    strcpy(bk.q[0].rcvd, "599 5");
    contest_adif_record(rec, sizeof rec, &bk, 0, "N0CALL");
    CHECK(find(rec, "<CQZ:1>5 ") && !find(rec, "<STX:"));
    bk.set.preset = CONTEST_GRID;
    strcpy(bk.q[0].rcvd, "FN42");
    bk.q[0].hz = 144200000;
    contest_adif_record(rec, sizeof rec, &bk, 0, "N0CALL");
    CHECK(find(rec, "<GRIDSQUARE:4>FN42 ") && find(rec, "<BAND:2>2M ") && find(rec, "<FREQ:10>144.200000 "));
    bk.set.preset = CONTEST_STATE;
    strcpy(bk.q[0].rcvd, "599 MA");
    strcpy(bk.q[0].mode, "DSTAR");
    contest_adif_record(rec, sizeof rec, &bk, 0, "N0CALL");
    CHECK(find(rec, "<STATE:2>MA ") && find(rec, "<MODE:12>DIGITALVOICE <SUBMODE:5>DSTAR "));
    /* the longest a record can be fits */
    bk.set.preset = CONTEST_FD;
    memset(&bk.q[0], 0, sizeof bk.q[0]);
    memset(bk.q[0].call, 'W', CONTEST_CALL_MAX);
    bk.q[0].call[1] = '1';
    strcpy(bk.q[0].mode, "DSTAR");
    memset(bk.q[0].sent, 'A', CONTEST_SENT_MAX);
    strcpy(bk.q[0].rcvd, "99F WCFL");
    bk.q[0].date = 20991231;
    bk.q[0].time = 235959;
    bk.q[0].hz = 4294967295u;
    CHECK(contest_adif_record(rec, CONTEST_ADIF_MAX, &bk, 0, "ABCDEFGHIJKL1") > 0);
}

static void names(void)
{
    char t[16];

    contest_book_clear(&bk);
    CHECK_EQ(contest_export_name(t, sizeof t, &bk, "LOG"), -1);  /* no contacts */
    bk.q[0] = qso("K1ABC", 180100, 14025, "CW", "3A CT");
    bk.n = 1;
    CHECK_EQ(contest_export_name(t, sizeof t, &bk, "LOG"), 0);
    CHECK_STR(t, "FD260627.LOG");
    CHECK_EQ(contest_export_name(t, sizeof t, &bk, "ADI"), 0);
    CHECK_STR(t, "FD260627.ADI");
    bk.set.preset = CONTEST_GRID;
    contest_export_name(t, sizeof t, &bk, "LOG");
    CHECK_STR(t, "GR260627.LOG");
    CHECK_EQ(contest_export_name(t, 12, &bk, "LOG"), -1);
    CHECK_EQ(contest_export_name(t, sizeof t, &bk, "LOGS"), -1);
    CHECK_EQ(contest_old_name(t, sizeof t, 1), 0);
    CHECK_STR(t, "CONT0001.TXT");
    CHECK_EQ(contest_old_name(t, sizeof t, 9999), 0);
    CHECK_STR(t, "CONT9999.TXT");
    CHECK_EQ(contest_old_name(t, sizeof t, 0), -1);
    CHECK_EQ(contest_old_name(t, sizeof t, 10000), -1);
}

/* ------------------------------------------------------------ with the library */

/* the export made in parts of @cap, each file put together: the same as
 * made in one go */
static char whole[2][48 * 1024], parts[2][48 * 1024];

static void export_parts(void)
{
    struct contest_export x;
    char out[CONTEST_CHUNK + 1];
    int caps[] = { CONTEST_ADIF_MAX, 777, 1000, CONTEST_CHUNK }, n, which, first;

    contest_book_clear(&bk);
    strcpy(bk.set.my_exch, "1B CT");
    for (int i = 0; i < 37; i++) {
        struct contest_qso q = qso(i % 5 ? "K1ABC" : "N0CALL", 180000 + (uint32_t)i * 100 % 6000 + (uint32_t)i / 60 * 10000,
                                   i % 2 ? 14025 : 146520, i % 3 ? "CW" : "FM", i == 7 ? "3G CT" : "3A CT");

        contest_book_add(&bk, &q);
    }
    contest_lib_load(&bk);
    /* in one go: the header, the lines, the end; ADIF's header and records */
    whole[0][0] = whole[1][0] = 0;
    {
        sbx_cabrillo_header h;
        char t[600];

        memset(&h, 0, sizeof h);
        h.contest = "ARRL-FD";
        h.callsign = "N0CALL";
        h.location = "CT";
        h.created_by = "ShackBox";
        h.claimed_score = (int32_t)contest_lib_score(&bk);
        CHECK(sbx_contest_cabrillo_header(&h, t, sizeof t) > 0);
        append(whole[0], t);
        for (int i = 0; i < bk.n; i++) {
            CHECK(sbx_contest_cabrillo_qso_in(W, (uint32_t)i, "N0CALL", 0, t, sizeof t) > 0);
            append(whole[0], t);
        }
        sbx_contest_cabrillo_end(t, sizeof t);
        append(whole[0], t);
        contest_adif_header(t, sizeof t);
        append(whole[1], t);
        for (int i = 0; i < bk.n; i++) {
            contest_adif_record(t, sizeof t, &bk, i, "N0CALL");
            append(whole[1], t);
        }
    }
    for (unsigned c = 0; c < sizeof caps / sizeof caps[0]; c++) {
        int firsts[2] = { 0, 0 }, steps = 0, last = 0;

        parts[0][0] = parts[1][0] = 0;
        contest_export_start(&x);
        while ((n = contest_export_next(&x, &bk, "N0CALL", out, caps[c], &which, &first)) > 0 && steps < 5000) {
            CHECK(n <= caps[c] && which >= last);
            last = which;
            firsts[which] += first;
            if (first)
                CHECK_EQ(parts[which][0], 0);
            out[n] = 0;
            CHECK_EQ((int)strlen(out), n);
            append(parts[which], out);
            steps++;
        }
        CHECK_EQ(n, 0);
        CHECK_STR(parts[0], whole[0]);
        CHECK_STR(parts[1], whole[1]);
        CHECK(firsts[0] == 1 && firsts[1] == 1);
    }
    /* too small for a line: refused, not an endless loop */
    contest_export_start(&x);
    CHECK_EQ(contest_export_next(&x, &bk, "N0CALL", out, 40, &which, &first), -1);
    contest_export_start(&x);
    CHECK(contest_export_next(&x, &bk, "N0CALL", out, CONTEST_CHUNK, &which, &first) > 0);
    while ((n = contest_export_next(&x, &bk, "N0CALL", out, 200, &which, &first)) > 0)
        ;
    CHECK_EQ(n, -1);                            /* an ADIF record over 200 */
}

#ifndef CONTEST_FAKE_LIB
/* crates/contest/tests/contest.rs hand_log(), through the journal */
static const struct {
    const char *call;
    uint32_t time, khz;
    const char *mode, *rcvd;
    int pts, dupe, bad;
} hand[] = {
    { "K1ABC", 180100, 14025, "CW", "3A CT", 2, 0, 0 },
    { "K1ABC", 180300, 14030, "CW", "3A CT", 0, 1, 0 },     /* same band, same mode */
    { "K1ABC", 180500, 7030, "CW", "3A CT", 2, 0, 0 },      /* another band */
    { "K1ABC", 181000, 14250, "SSB", "3A CT", 1, 0, 0 },    /* another mode */
    { "W2XYZ", 181500, 14074, "FT8", "1D ENY", 2, 0, 0 },
    { "W2XYZ", 182000, 14080, "RTTY", "1D ENY", 0, 1, 0 },  /* digital is one mode */
    { "N3QQ", 182500, 146520, "FM", "2E EPA", 1, 0, 0 },
    { "VE3AAA", 183000, 14260, "SSB", "5A ON", 1, 0, 0 },
    { "K4BAD", 183500, 14035, "CW", "3G GA", 0, 0, 1 },     /* no class G */
    { "K4BAD", 183600, 14035, "CW", "3F GA", 2, 0, 0 },     /* logged again, right */
    { "DL1XX", 184000, 14040, "CW", "1A DX", 2, 0, 0 },
};

static void with_library(void)
{
    struct contest_setup s;
    struct contest_load r;
    char line[CONTEST_LINE_MAX], t[256];
    int n = 0, k;

    /* the page's way: the setup and each contact a journal line, the
     * journal read back after a restart, the book given to the engine */
    memset(&s, 0, sizeof s);
    s.preset = CONTEST_FD;
    s.power = CONTEST_PWR_QRP_NATURAL;
    strcpy(s.my_call, "N0CALL");
    strcpy(s.my_exch, "1B CT");
    text[0] = 0;
    n += contest_line_setup(line, sizeof line, &s);
    append(text, line);
    for (unsigned i = 0; i < sizeof hand / sizeof hand[0]; i++) {
        struct contest_qso q = qso(hand[i].call, hand[i].time, hand[i].khz, hand[i].mode, hand[i].rcvd);

        n += contest_line_qso(line, sizeof line, &q);
        append(text, line);
    }
    contest_load(&bk, text, n, &r);
    CHECK_EQ(r.lines, 12);
    CHECK_EQ(bk.n, 11);
    contest_lib_load(&bk);
    CHECK_EQ(sbx_contest_count_in(W), 11);
    for (unsigned i = 0; i < sizeof hand / sizeof hand[0]; i++) {
        int o = sbx_contest_outcome_in(W, i);

        CHECK_EQ(o >> 8, hand[i].pts);
        CHECK_EQ(o & 1, hand[i].dupe);
        CHECK_EQ(o >> 1 & 1, hand[i].bad);
        CHECK_EQ(o & 4, 0);                     /* Field Day has no multipliers */
    }
    CHECK_EQ(sbx_contest_points_in(W), 13);
    CHECK_EQ(sbx_fd_power_mult_in(W), 5);           /* 5 W on batteries */
    CHECK_EQ(contest_lib_score(&bk), 13 * 5);   /* no bonus claimed (not on the page) */
    /* the crate's Cabrillo lines, character by character */
    CHECK(sbx_contest_cabrillo_qso_in(W, 0, "N0CALL", 0, t, sizeof t) > 0);
    CHECK_STR(t, "QSO: 14025 CW 2026-06-27 1801 N0CALL        1B CT K1ABC         3A CT\r\n");
    sbx_contest_cabrillo_qso_in(W, 2, "N0CALL", 0, t, sizeof t);
    CHECK_STR(t, "QSO:  7030 CW 2026-06-27 1805 N0CALL        1B CT K1ABC         3A CT\r\n");
    sbx_contest_cabrillo_qso_in(W, 3, "N0CALL", 0, t, sizeof t);
    CHECK_STR(t, "QSO: 14250 PH 2026-06-27 1810 N0CALL        1B CT K1ABC         3A CT\r\n");
    sbx_contest_cabrillo_qso_in(W, 4, "N0CALL", 0, t, sizeof t);
    CHECK_STR(t, "QSO: 14074 DG 2026-06-27 1815 N0CALL        1B CT W2XYZ         1D ENY\r\n");
    sbx_contest_cabrillo_qso_in(W, 5, "N0CALL", 0, t, sizeof t);
    CHECK_STR(t, "QSO: 14080 RY 2026-06-27 1820 N0CALL        1B CT W2XYZ         1D ENY\r\n");
    sbx_contest_cabrillo_qso_in(W, 6, "N0CALL", 0, t, sizeof t);
    CHECK_STR(t, "QSO:   144 FM 2026-06-27 1825 N0CALL        1B CT N3QQ          2E EPA\r\n");
    /* the export's header: the contest, our call, our section, the score */
    {
        struct contest_export x;
        char out[CONTEST_CHUNK + 1];
        int which, first;

        contest_export_start(&x);
        k = contest_export_next(&x, &bk, "N0CALL", out, CONTEST_CHUNK, &which, &first);
        CHECK(k > 0 && which == 0 && first);
        out[k] = 0;
        CHECK(find(out, "START-OF-LOG: 3.0\r\nCONTEST: ARRL-FD\r\n") == out);
        CHECK(find(out, "CALLSIGN: N0CALL\r\n") && find(out, "LOCATION: CT\r\n") && find(out, "CLAIMED-SCORE: 65\r\n"));
        CHECK(find(out, "CREATED-BY: ShackBox\r\n") && find(out, "END-OF-LOG:\r\n"));
    }
    /* the live check as a call is typed */
    CHECK_EQ(sbx_contest_check_in(W, "K1ABC", 7031000, "CW", 0) & 1, 1);
    CHECK_EQ(sbx_contest_check_in(W, "K1ABC", 21025000, "CW", 0) & 1, 0);
    CHECK_EQ(sbx_contest_check_in(W, "K1ABC", 7200000, "SSB", 0) & 1, 0);
    CHECK_EQ(sbx_contest_check_in(W, "W2XYZ", 14070000, "PSK31", 0) & 1, 1);     /* data is one mode */
    CHECK_EQ(sbx_contest_check_in(W, "K4BAD", 14035000, "CW", 0) & 1, 1);
    /* DEL of the first: a removal line; read back, the dupe now counts */
    contest_line_del(line, sizeof line, &bk.q[0]);
    append(text, line);
    contest_load(&bk, text, (int)strlen(text), &r);
    CHECK_EQ(bk.n, 10);
    contest_lib_load(&bk);
    CHECK_EQ(sbx_contest_points_in(W), 13);         /* 14030 CW is no longer a dupe */
    CHECK_EQ(sbx_contest_outcome_in(W, 0) >> 8, 2);
    /* power: 100 W, x2 */
    bk.set.power = CONTEST_PWR_LOW;
    contest_lib_power(&bk);
    CHECK_EQ(sbx_fd_power_mult_in(W), 2);
    CHECK_EQ(contest_lib_score(&bk), 26);

    /* RST + STATE, scored by hand: CW 2, phone 1, data 2, a state once */
    contest_book_clear(&bk);
    bk.set.preset = CONTEST_STATE;
    strcpy(bk.set.my_exch, "CT");
    contest_lib_load(&bk);
    {
        static const struct {
            const char *call, *mode, *rcvd;
            uint32_t khz;
            int pts, dupe, mult;
        } qp[] = {
            { "W1AA", "CW", "599 MA", 14030, 2, 0, 1 },
            { "W1AB", "CW", "599 MA", 14031, 2, 0, 0 },     /* MA again */
            { "W1AA", "SSB", "59 MA", 14250, 1, 0, 0 },     /* another kind of mode: not a dupe */
            { "W1AA", "CW", "599 MA", 14032, 0, 1, 0 },     /* the same band and mode */
            { "K2BB", "RTTY", "599 NY", 7040, 2, 0, 1 },
            { "K2BD", "SSB", "59 NYC", 7210, 0, 0, 0 },     /* no such state: nothing */
        };
        for (unsigned i = 0; i < sizeof qp / sizeof qp[0]; i++) {
            struct contest_qso q = qso(qp[i].call, 140000 + i * 100, qp[i].khz, qp[i].mode, qp[i].rcvd);

            contest_sent(&bk, q.mode, 0, q.sent, sizeof q.sent);
            CHECK_EQ(sbx_contest_check_in(W, q.call, q.hz, q.mode, q.rcvd) & 1, qp[i].dupe);
            contest_book_add(&bk, &q);
            k = contest_lib_add(&bk, bk.n - 1);
            CHECK_EQ(k >> 8, qp[i].pts);
            CHECK_EQ(k & 1, qp[i].dupe);
            CHECK_EQ(k >> 2 & 1, qp[i].mult);
        }
        CHECK_EQ(sbx_contest_points_in(W), 7);
        CHECK_EQ(sbx_contest_mults_in(W), 2);
        CHECK_EQ(contest_lib_score(&bk), 14);
        sbx_contest_cabrillo_qso_in(W, 0, "N0CALL", 0, t, sizeof t);
        CHECK_STR(t, "QSO: 14030 CW 2026-06-27 1400 N0CALL        599 CT W1AA          599 MA\r\n");
    }
}

/* Field Day bonus points: claimed on the page, kept as journal B lines,
 * read back after a restart, added to the score after the power
 * multiplier, and carried into the Cabrillo CLAIMED-SCORE */
static void with_bonus(void)
{
    struct contest_setup s;
    struct contest_load r;
    char line[CONTEST_LINE_MAX], jt[2048], t[256];
    uint32_t c;
    int n;

    /* the B line writer and its reader agree, and bad ones are refused */
    contest_book_clear(&bk);
    n = contest_line_bonus(line, sizeof line, 1, 1);               /* media (a plain yes/no) */
    CHECK(n > 0);
    CHECK_EQ(contest_apply(&bk, line, n), CONTEST_L_BONUS);
    CHECK(contest_bonus_get(&bk, 1, &c) && c == 1);
    n = contest_line_bonus(line, sizeof line, 0, 3);               /* emergency power x3 */
    CHECK_EQ(contest_apply(&bk, line, n), CONTEST_L_BONUS);
    CHECK(contest_bonus_get(&bk, 0, &c) && c == 3);
    CHECK(!contest_bonus_get(&bk, 2, &c));              /* never claimed */
    CHECK_EQ(contest_line_bonus(line, sizeof line, CONTEST_BONUS_N, 0), -1);   /* out of range */
    CHECK_EQ(contest_line_bonus(line, sizeof line, -1, 0), -1);
    /* a second claim of a kind replaces the first (a count corrected) */
    n = contest_line_bonus(line, sizeof line, 0, 5);
    CHECK_EQ(contest_apply(&bk, line, n), CONTEST_L_BONUS);
    CHECK(contest_bonus_get(&bk, 0, &c) && c == 5);
    /* count 0 unclaims it */
    n = contest_line_bonus(line, sizeof line, 0, 0);
    CHECK_EQ(contest_apply(&bk, line, n), CONTEST_L_BONUS);
    CHECK(!contest_bonus_get(&bk, 0, &c));
    /* a damaged B line is skipped, not misread */
    CHECK_EQ(contest_apply(&bk, "B|99|0*42", 9), -1);               /* kind out of range */
    CHECK_EQ(contest_apply(&bk, "B|0|70000*00", 11), -1);          /* count over 65535 */
    CHECK_EQ(contest_apply(&bk, "B|5*4A", 6), -1);                 /* a field missing */
    CHECK_EQ(contest_apply(&bk, "B|x|0*10", 8), -1);               /* not a number */

    /* the editor's token line: codes, counts, round-trip and bad tokens */
    CHECK(contest_bonus_kind("MEDIA") == 1 && contest_bonus_kind("media") == 1);
    CHECK(contest_bonus_kind("EMERG") == 0 && contest_bonus_kind("YOUTH") == 15);
    CHECK(contest_bonus_kind("NOPE") == -1 && contest_bonus_kind("") == -1);
    CHECK(contest_bonus_counted(0) && contest_bonus_counted(5) && contest_bonus_counted(12) && contest_bonus_counted(15));
    CHECK(!contest_bonus_counted(1) && !contest_bonus_counted(6));
    CHECK_STR(contest_bonus_code(1), "MEDIA");
    CHECK_STR(contest_bonus_code(CONTEST_BONUS_N), "");
    {
        int bad = -1, set;
        char tl[128];

        contest_book_clear(&bk);
        set = contest_bonus_parse(&bk, "media emerg 4 youth 3 sat nope", &bad);
        CHECK_EQ(set, 4);                               /* media, emerg, youth, sat */
        CHECK_EQ(bad, 1);                               /* "nope" */
        CHECK(contest_bonus_get(&bk, 1, &c) && c == 1); /* media */
        CHECK(contest_bonus_get(&bk, 0, &c) && c == 4); /* emergency transmitters */
        CHECK(contest_bonus_get(&bk, 15, &c) && c == 3);/* youth */
        CHECK(contest_bonus_get(&bk, 6, &c) && c == 1); /* satellite */
        /* a counted code with no number is not understood */
        set = contest_bonus_parse(&bk, "emerg media", &bad);
        CHECK(bad == 1 && contest_bonus_get(&bk, 1, &c));
        CHECK(!contest_bonus_get(&bk, 0, &c));          /* emerg had no number */
        /* the formatter and the parser round-trip */
        contest_book_clear(&bk);
        contest_bonus_set(&bk, 1, 1);
        contest_bonus_set(&bk, 0, 4);
        contest_bonus_set(&bk, 12, 25);
        CHECK(contest_bonus_text(&bk, tl, sizeof tl) > 0);
        CHECK_STR(tl, "EMERG 4 MEDIA GOTA 25");
        contest_book_clear(&bk);
        contest_bonus_parse(&bk, tl, &bad);
        CHECK(contest_bonus_get(&bk, 0, &c) && c == 4);
        CHECK(contest_bonus_get(&bk, 12, &c) && c == 25);
        CHECK(contest_bonus_get(&bk, 1, &c) && c == 1);
        /* an empty line clears all */
        CHECK_EQ(contest_bonus_parse(&bk, "", &bad), 0);
        CHECK(!contest_bonus_get(&bk, 0, &c));
    }

    /* the page's way: a FD log read back from its journal, with B lines */
    memset(&s, 0, sizeof s);
    s.preset = CONTEST_FD;
    s.power = CONTEST_PWR_QRP_NATURAL;                 /* 5 W natural: x5 */
    strcpy(s.my_call, "N0CALL");
    strcpy(s.my_exch, "1B CT");                        /* class B */
    jt[0] = 0;
    contest_line_setup(line, sizeof line, &s);
    append(jt, line);
    {
        struct contest_qso q = qso("K1ABC", 180100, 14025, "CW", "3A CT");  /* 2 pts */

        contest_line_qso(line, sizeof line, &q);
        append(jt, line);
        q = qso("W2XYZ", 180500, 7025, "CW", "1D ENY");                     /* another band: 2 pts */
        contest_line_qso(line, sizeof line, &q);
        append(jt, line);
    }
    contest_line_bonus(line, sizeof line, 1, 1);       /* media: 100 */
    append(jt, line);
    contest_line_bonus(line, sizeof line, 0, 3);       /* emergency power x3 (class B allowed): 300 */
    append(jt, line);
    contest_load(&bk, jt, (int)strlen(jt), &r);
    CHECK_EQ(r.lines, 5);
    CHECK_EQ(r.bad, 0);
    CHECK_EQ(bk.n, 2);
    CHECK(contest_bonus_get(&bk, 1, &c) && c == 1);
    CHECK(contest_bonus_get(&bk, 0, &c) && c == 3);
    contest_lib_load(&bk);
    CHECK_EQ(sbx_contest_points_in(W), 4);             /* two CW contacts */
    CHECK_EQ(sbx_fd_power_mult_in(W), 5);
    CHECK_EQ(sbx_fd_bonus_total_in(W), 400);           /* 100 + 300 */
    CHECK_EQ(contest_lib_score(&bk), 4 * 5 + 400);     /* points x power + bonus */
    /* the export carries the bonus in the claimed score */
    {
        struct contest_export x;
        char out[CONTEST_CHUNK + 1];
        int which, first, k;

        contest_export_start(&x);
        k = contest_export_next(&x, &bk, "N0CALL", out, CONTEST_CHUNK, &which, &first);
        CHECK(k > 0);
        out[k] = 0;
        CHECK(find(out, "CLAIMED-SCORE: 420\r\n") != 0);
    }
    /* claiming the same kind again (a corrected count) changes the score;
     * a count of 0 for a counted kind takes it back to nothing */
    contest_bonus_set(&bk, 0, 5);                      /* 500 now */
    contest_lib_load(&bk);
    CHECK_EQ(sbx_fd_bonus_total_in(W), 600);           /* 100 + 500 */
    contest_bonus_set(&bk, 0, 0);                      /* emergency power back to 0 */
    contest_lib_load(&bk);
    CHECK_EQ(sbx_fd_bonus_total_in(W), 100);           /* media only */
    CHECK_EQ(contest_lib_score(&bk), 4 * 5 + 100);
    /* a new log clears every claim */
    contest_book_clear(&bk);
    CHECK(!contest_bonus_get(&bk, 0, &c) && !contest_bonus_get(&bk, 1, &c));
    contest_lib_load(&bk);
    CHECK_EQ(sbx_fd_bonus_total_in(W), 0);
    (void)t;
}

/* contest_keyctx fills the CW keyer's macros from the log, so a memory
 * sent on the contest page expands {MYCALL} {CALL} {RST} {CLASS} {SECT}
 * {EXCH} {GRID} from the setup and the call being worked */
static void keyer_ctx(void)
{
    struct contest_keybuf buf;
    struct sbx_kmem_ctx c;
    char t[64];

    contest_book_clear(&bk);
    bk.set.preset = CONTEST_FD;
    strcpy(bk.set.my_exch, "1B CT");
    contest_keyctx(&bk, "N0CALL", "K1ABC", "CW", 7, &buf, &c);
    CHECK_STR(c.mycall, "N0CALL");
    CHECK_STR(c.call, "K1ABC");
    CHECK_STR(c.rst, "599");                         /* CW */
    CHECK_STR(c.class_, "1B");
    CHECK_STR(c.section, "CT");
    CHECK_STR(c.exch, "1B CT");
    CHECK(c.grid == 0);                              /* not a grid contest */
    CHECK_EQ(sbx_kmem_set(0, "{MYCALL} CQ FD"), 0);
    CHECK(sbx_kmem_expand(0, &c, SBX_KMEM_CUT_NONE, t, sizeof t) > 0);
    CHECK_STR(t, "N0CALL CQ FD");
    CHECK_EQ(sbx_kmem_set(1, "TU {CALL} {RST} {CLASS} {SECT}"), 0);
    CHECK(sbx_kmem_expand(1, &c, SBX_KMEM_CUT_NONE, t, sizeof t) > 0);
    CHECK_STR(t, "TU K1ABC 599 1B CT");
    /* a phone mode sends 59; no worked call makes {CALL} an empty field */
    contest_keyctx(&bk, "N0CALL", "", "SSB", 0, &buf, &c);
    CHECK_STR(c.rst, "59");
    CHECK(c.call == 0);
    CHECK_EQ(sbx_kmem_set(2, "{CALL}"), 0);
    CHECK(sbx_kmem_expand(2, &c, SBX_KMEM_CUT_NONE, t, sizeof t) < 0);   /* empty field: an error, never half a message */
    /* a grid contest fills {GRID} from our exchange */
    contest_book_clear(&bk);
    bk.set.preset = CONTEST_GRID;
    strcpy(bk.set.my_exch, "FN42");
    contest_keyctx(&bk, "N0CALL", "K1ABC", "CW", 0, &buf, &c);
    CHECK_STR(c.grid, "FN42");
    CHECK(c.class_ == 0 && c.section == 0);
    CHECK_EQ(sbx_kmem_set(3, "{GRID}"), 0);
    CHECK(sbx_kmem_expand(3, &c, SBX_KMEM_CUT_NONE, t, sizeof t) > 0);
    CHECK_STR(t, "FN42");
}
#endif

/* the engine's log in memory the page lends (contest_lib.h): a NULL or
 * short area refused and nothing attached; with none attached an add is
 * refused, the score reads 0 and a load does nothing; attached (at any
 * alignment) it is the work the page's calls use; detached, the area is
 * handed back marked unused (the library refuses it after) */
static void lent(void)
{
    uint32_t n = contest_lib_size();
    uint8_t *m = malloc(n + 1);
    struct contest_qso q = qso("K1ABC", 180100, 14025, "CW", "3A CT");

    CHECK(n > 0 && m != 0);
    CHECK(contest_lib_detach() == 0);
    CHECK_EQ(contest_lib_attach(0, n), -1);
    CHECK_EQ(contest_lib_attach(m, n - 1), -2);
    CHECK(contest_lib_work() == 0);
    contest_book_clear(&bk);
    strcpy(bk.set.my_exch, "1B CT");
    CHECK_EQ(contest_book_add(&bk, &q), 0);
    CHECK_EQ(contest_lib_add(&bk, 0), SBX_CONTEST_BAD_WORK);
    CHECK_EQ(contest_lib_score(&bk), 0);
    contest_lib_load(&bk);
    CHECK(contest_lib_work() == 0);
    CHECK_EQ(contest_lib_attach(m + 1, n), 0);
    CHECK(contest_lib_work() == m + 1);
    CHECK(contest_lib_add(&bk, 0) >= 0);
    CHECK_EQ(sbx_contest_count_in(W), 1);
    CHECK(contest_lib_detach() == m + 1);
    CHECK(contest_lib_work() == 0);
    CHECK_EQ(sbx_contest_count_in(m + 1), 0);
    CHECK_EQ(sbx_contest_add_in(m + 1, &(sbx_contest_qso){ .call = "K1ABC", .date = 20260627, .time = 180200,
                                                          .freq_hz = 14025000, .mode = "CW" }),
             SBX_CONTEST_BAD_WORK);
    free(m);
}

/* the rest as the page has it: an area attached for the whole test */
static void attach(void)
{
    static uint8_t *m;

    m = malloc(contest_lib_size());
    CHECK_EQ(contest_lib_attach(m, contest_lib_size()), 0);
}

int main(void)
{
    lent();
    attach();
    presets();
    kinds();
    exchanges();
    typing();
    modes_time();
    book();
    rates();
    journal_lines();
    recovery();
    adif();
    names();
    export_parts();
#ifdef CONTEST_FAKE_LIB
    printf("test_contest: no host build of shackbox-modes (SBX_MODES_HOST_LIB): the library's scoring and Cabrillo not checked\n");
#else
    with_library();
    with_bonus();
    keyer_ctx();
#endif
    return check_done("test_contest");
}
