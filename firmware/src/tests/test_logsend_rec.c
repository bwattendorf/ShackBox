/* LOG SEND's sending to QRZ, eQSL, Club Log, HamQTH and Wavelog
 * (apps/logsend/logsend_rec.c, logsend_login.c, logsend_send.c) with the
 * library's PC build on a real FAT card image, to servers that are not there
 * (logsend_card.h stands in for tcp_stream.h, so no test can reach a real
 * one). Every contact that a server got is counted there: that is what
 * "never twice" is measured by, over answers, silence, a line that breaks,
 * STOP, and a power cut at every write to the card. And that nothing goes
 * with a switch OFF, without a login, to a server not checked or to Club Log
 * without its key; that no login is in LOG.STA, on the card in the clear, or
 * in this program's memory after a job. Made-up calls, keys and servers. */
#include <stdio.h>
#include <stdlib.h>
#include "host.h"
#ifdef LOGSEND_NO_LIB
int main(void)
{
    printf("test_logsend_rec: skipped, no PC build of the library (SBX_MODES_HOST_LIB)\n");
    return 0;
}
#else
#include "FreeRTOS.h"
#include "../fs/fat.c"
#include "../fs/sd_paths.c"
#include "app_kit.h"
#include "cert_store.h"
#include "logsend_job.h"
#include "logsend_login.h"
#include "logsend_net.h"
#include "logsend_run.h"
#include "logsend_tq8.h"
#include "settings.h"
#include "shackbox_logj.h"
#include "tcp_stream.h"
#include "logsend_card.h"

#define PROG "0123madeupprogramkey"
static uint32_t span[(4 << 20) / 4];
int app_kit_spans(struct app_kit_span *s, int max)
{
    static int lent;

    if (lent++ || max < 1)
        return 0;
    s[0] = (struct app_kit_span){ (uint8_t *)span + 4, sizeof span - 4, "test" };
    return 1;
}
static const char *my_call = "Q1ABC";
void settings_read(size_t off, void *dst, size_t n)
{
    memset(dst, 0, n);
    if (off == offsetof(struct settings, ft8_call))
        strcpy(dst, my_call);
}
static int card_calls, stop_at;
int ls_on_card(void (*fn)(void *), void *arg)
{
    card_calls++;
    if (stop_at && !--stop_at)
        ls_run_stop();
    fn(arg);
    return 0;
}
static void vTaskDelay(TickType_t t_) { host_rtos_ticks += t_; }
#include "../apps/logsend/logsend_net.c"
#define LS_CLUBLOG_KEY "0123madeupprogramkey"           /* made up; a build without one: nothing_goes() */
#include "../apps/logsend/logsend_rec.c"

#define NOW 1798308000u                 /* 2026-12-26 18:00 UTC */
static const struct cert_date day0 = { 2026, 12, 26 };
#define PASS_1 "plain words for the logins"
#define KEY_Q "QKEY-0000-MADE-UP1"
#define KEY_E "e pass&w\"ord%1"
#define KEY_C "clubapppass77"
#define KEY_H "hqk_MadeUpKeyOfNobody"
#define KEY_W "wlMadeUpWriteKey"
#define MAIL "nobody@example.invalid"
static const char *const secrets[] = { KEY_Q, "e pass", KEY_C, KEY_H, KEY_W, PASS_1, MAIL, "log.example.invalid" };

static struct ls_cfg on;                /* the switches, as the page has them */

static int random_left = -1;
static int rnd(uint8_t *out, int n)
{
    static uint32_t x = 7;

    if (!random_left)
        return -1;
    for (int i = 0; i < n; i++)
        out[i] = (uint8_t)((x = x * 1664525u + 1013904223u) >> 16);
    return 0;
}

/* @what in all this program can still get at: the app's RAM and its own */
void *memchr(const void *, int, size_t);        /* (lib.h has none) */
static int kept_in(const uint8_t *b, size_t n, const char *what)
{
    size_t k = strlen(what);
    const uint8_t *p = b;

    while (n >= k && (p = memchr(p, what[0], (size_t)(b + n - p) - k + 1)) != 0) {
        if (!memcmp(p, what, k))
            return 1;
        if (++p > b + n - k)
            break;
    }
    return 0;
}
static void nothing_left(void)
{
    CHECK(!ls_run_secret() && !ls_rec_secret() && !ls_rec_reading());
    for (unsigned i = 0; i < sizeof secrets / sizeof secrets[0]; i++) {
        CHECK(!kept_in((uint8_t *)span, sizeof span, secrets[i]));
        CHECK(!kept_in((uint8_t *)&secret, sizeof secret, secrets[i]));
        CHECK(!kept_in((uint8_t *)ends, sizeof ends, secrets[i]));
        CHECK(!kept_in((uint8_t *)&view, sizeof view, secrets[i]));
        CHECK(!kept_in(file, sizeof file, secrets[i]));
        CHECK(!kept_in((uint8_t *)lsr_pass(), LS_PASS_MAX, secrets[i]));
        CHECK(!kept_in(image, (size_t)image_size, secrets[i]));
    }
}

static void job(void (*fn)(void))
{
    ls_run_with(NOW, day0, 0);          /* LoTW's switch OFF: not looked at here */
    ls_rec_with(&on);
    fn();
    CHECK(!srv.open);
}

static void look_at(int svc)
{
    ls_rec_pick(svc);
    job(ls_rec_run_look);
}

static int press(uint32_t services, const char *phrase)
{
    ls_run_pass(phrase);
    ls_rec_mask(services);
    job(ls_rec_run_send);
    nothing_left();
    for (int i = LSVC_QRZ; i < LSVC_N; i++)
        if (services >> i & 1)
            return ls_rec_end(i)->why;
    return -1;
}
#define ONLY(svc) (1u << (svc))

static const struct ls_creds logins[LSVC_N] = {
    [LSVC_QRZ] = { .secret = KEY_Q },
    [LSVC_EQSL] = { .user = "Q1ABC", .secret = KEY_E },
    [LSVC_CLUBLOG] = { .user = MAIL, .secret = KEY_C },
    [LSVC_HAMQTH] = { .secret = KEY_H },
    [LSVC_WAVELOG] = { .server = "log.example.invalid:8443", .secret = KEY_W, .profile = "3" },
};
static int login(int svc, const char *phrase)
{
    *ls_rec_draft() = logins[svc];
    CHECK(ls_rec_secret() && ls_run_secret());
    ls_run_pass(phrase);
    ls_rec_pick(svc);
    job(ls_rec_run_save);
    return ls_rec_end(svc)->why;
}

static void server(const char *answer)
{
    memset(&srv, 0, sizeof srv);
    srv.goes = TCPS_OPEN;
    srv.checked = 1;
    srv.answer = answer;
}

/* each service's own yes, no, "have it", and no to the login */
#define H200 "HTTP/1.1 200 OK\r\nSet-Cookie: x=y\r\n\r\n"
static const char *const yes[LSVC_N] = { 0, H200 "RESULT=OK&LOGID=1&COUNT=1", H200 "Result: 1 out of 1 records added",
    H200 "QSO OK", "HTTP/1.1 201 Created\r\n\r\n{\"call\":\"Q\"}", "HTTP/1.1 201 Created\r\n\r\n{\"status\":\"created\"}" };
static const char *const dup[LSVC_N] = { 0, H200 "RESULT=FAIL&REASON=duplicate", H200 "Warning: Bad record: Duplicate\r\nResult: 0 out of 1 records added",
    H200 "QSO Duplicate", "HTTP/1.1 409 Conflict\r\n\r\n{}", "HTTP/1.1 400 Bad\r\n\r\n{\"reason\":\"duplicate\"}" };
static const char *const nay[LSVC_N] = { 0, H200 "RESULT=FAIL&REASON=bad band", H200 "Warning: Bad Mode\r\nResult: 0 out of 1 records added",
    "HTTP/1.1 400 QSO Rejected\r\n\r\nbad call", "HTTP/1.1 422 X\r\n\r\nbad band", "HTTP/1.1 400 Bad\r\n\r\nbad band" };
/* ... with the login said back, as some do */
static const char *const bad_login[LSVC_N] = { 0, H200 "RESULT=AUTH&REASON=no such key " KEY_Q,
    H200 "Error: No match on eQSL_User/eQSL_Pswd", "HTTP/1.1 403 Forbidden\r\n\r\nLogin " MAIL " " KEY_C " wrong",
    "HTTP/1.1 401 Unauthorized\r\n\r\n" KEY_H " revoked", "HTTP/1.1 401 Unauthorized\r\n\r\n{\"key\":\"" KEY_W "\"}" };
static const char *const host_[LSVC_N] = { 0, "logbook.qrz.com", "www.eqsl.cc", "clublog.org", "www.hamqth.com", "log.example.invalid" };

/* a card with a log of @n contacts of yesterday and all five logins */
static void fresh_(int n, int with_logins)
{
    static uint8_t *with;               /* one with the logins made: each takes 100,000 rounds */
    static long with_size;

    if (with_logins && with) {
        memcpy(image, with, (size_t)with_size);
        image_size = with_size;
        card_on();
    } else {
        CHECK(card_make("-F 16", 16384));
    }
    adi_n = 0;
    for (int i = 0; i < n; i++) {
        char call[12];
        struct sbx_logj_entry e;

        snprintf(call, sizeof call, "Q%dA%c%c", i % 10, 'A' + i / 26 % 26, 'A' + i % 26);
        e = contact((uint32_t)i + 1, 1, call);
        e.time = 100000 + (uint32_t)i % 60;
        e.name = "Zaphod";
        e.comment = "a private note";
        logged(&e);
    }
    book_put("LOG.ADI", adi, adi_n);
    server(0);
    ls_cfg_default(&on);
    on.master = 1;
    for (int i = LSVC_QRZ; i < LSVC_N; i++) {
        on.on[i] = 1;
        on.from[i] = 20261201;
        if (with_logins && !with)
            CHECK_EQ(login(i, PASS_1), LRE_SAVED);
    }
    if (with_logins && !with) {
        with_size = image_size;
        with = malloc((size_t)with_size);
        memcpy(with, image, (size_t)with_size);
    }
    nothing_left();
}

static int sta(const char *s)
{
    int n = 0;

    if (book_text("LOG.STA") < 0)
        return 0;
    for (const char *p = (char *)text; (p = strstr(p, s)) != 0; p += strlen(s))
        n++;
    return n;
}

/* ---- the logins' file ---- */

static void store(void)
{
    struct ls_logins_head h;
    uint32_t dir, n, cl, size;

    fresh_(1, 0);
    look_at(LSVC_QRZ);
    CHECK_EQ(ls_rec_logins_state(), 1);
    CHECK_EQ(login(LSVC_QRZ, PASS_1), LRE_SAVED);
    nothing_left();
    CHECK_EQ(ls_rec_logins_state(), 0);
    CHECK_STR(ls_rec_logins()->call[LSVC_QRZ], "Q1ABC");
    CHECK_STR(ls_rec_logins()->call[LSVC_EQSL], "");
    /* another under another passphrase: not taken, nothing lost, and what was typed is there still */
    CHECK_EQ(login(LSVC_EQSL, "not the same words"), LRE_PASS);
    CHECK(ls_rec_secret() && !strcmp(ls_rec_draft()->secret, KEY_E));
    CHECK(!lsr_pass()[0]);
    ls_run_wipe();
    nothing_left();
    CHECK_EQ(login(LSVC_EQSL, PASS_1), LRE_SAVED);
    CHECK_STR(ls_rec_logins()->call[LSVC_EQSL], "Q1ABC");
    CHECK_STR(ls_rec_logins()->call[LSVC_QRZ], "Q1ABC");
    /* only one of the two files is there */
    CHECK_EQ(cert_store_card_dir(0, &dir), 0);
    CHECK_EQ((fat_find_in(dir, "LOGINS0.SEA", 0, &cl, &size) == 0) + (fat_find_in(dir, "LOGINS1.SEA", 0, &cl, &size) == 0), 1);
    /* no random numbers: nothing is sealed, the file as it was */
    random_left = 0;
    CHECK_EQ(login(LSVC_HAMQTH, PASS_1), LRE_RANDOM);
    random_left = -1;
    CHECK(ls_rec_secret());
    ls_run_wipe();
    /* a login that can not be one */
    ls_rec_draft()->secret[0] = 'x';
    ls_run_pass(PASS_1);
    ls_rec_pick(LSVC_HAMQTH);
    job(ls_rec_run_save);
    CHECK_EQ(ls_rec_end(LSVC_HAMQTH)->why, LRE_NO_LOGIN);
    ls_run_wipe();
    look_at(LSVC_HAMQTH);
    CHECK_STR(ls_rec_logins()->call[LSVC_HAMQTH], "");

    /* each byte of it changed: damaged, or the passphrase does not open it; never another's login */
    CHECK_EQ(ls_logins_load(file, &n, &h), 0);
    CHECK_EQ(ls_logins_read(file, n, &h), LS_LOGINS_HEAD);
    for (uint32_t i = 0; i < n; i++) {
        file[i] ^= 0x40;
        CHECK_EQ(ls_logins_read(file, n, &h), 0);
        file[i] ^= 0x40;
    }
    for (uint32_t k = 0; k < n; k++)
        CHECK_EQ(ls_logins_read(file, k, &h), 0);
    /* the part in the clear changed by somebody who can write its sum: seen when it is opened */
    file[12 + LSVC_HAMQTH * 16] = 'Q';
    ls_logins_sum(file, n);
    CHECK_EQ(ls_logins_save(file, n), 0);
    server(yes[LSVC_QRZ]);
    CHECK_EQ(press(ONLY(LSVC_QRZ), PASS_1), LRE_PASS);
    CHECK_EQ(srv.opened, 0);

    /* FORGET ALL */
    job(ls_rec_run_forget);
    CHECK_EQ(ls_rec_logins_state(), 1);
    CHECK(fat_find_in(dir, "LOGINS0.SEA", 0, &cl, &size) != 0 && fat_find_in(dir, "LOGINS1.SEA", 0, &cl, &size) != 0);
    CHECK(!kept_in(image, (size_t)image_size, "SBLG"));
    CHECK(card_fsck());
}

/* a power cut at every write of saving a second login: the first is there
 * after it, with the second or without */
static void store_cut(void)
{
    int all, with = 0, without = 0;

    fresh_(1, 0);
    CHECK_EQ(login(LSVC_QRZ, PASS_1), LRE_SAVED);
    memcpy(kept, image, (size_t)image_size);
    writes = 0;
    CHECK_EQ(login(LSVC_WAVELOG, PASS_1), LRE_SAVED);
    all = writes;
    CHECK(all > 4);
    for (int k = 0; k < all; k++) {
        memcpy(image, kept, (size_t)image_size);
        card_on();
        writes = 0;
        cut_at = k;
        login(LSVC_WAVELOG, PASS_1);
        ls_run_wipe();
        card_on();
        look_at(LSVC_QRZ);
        CHECK_EQ(ls_rec_logins_state(), 0);
        CHECK_STR(ls_rec_logins()->call[LSVC_QRZ], "Q1ABC");
        ls_rec_logins()->call[LSVC_WAVELOG][0] ? with++ : without++;
        server(0);
        srv.checked = 0;
        CHECK_EQ(press(ONLY(LSVC_QRZ), PASS_1), LRE_LINK);     /* it opens */
        CHECK_EQ(login(LSVC_WAVELOG, PASS_1), LRE_SAVED);      /* and the next one is saved */
        nothing_left();
    }
    CHECK(with && without);
}

/* ---- nothing goes ---- */

static void nothing_goes(void)
{
    fresh_(3, 1);
    for (int svc = LSVC_QRZ; svc < LSVC_N; svc++) {
        server(yes[svc]);
        on.master = 0;
        CHECK_EQ(press(ONLY(svc), PASS_1), LRE_OFF);
        on.master = 1;
        on.on[svc] = 0;
        CHECK_EQ(press(ONLY(svc), PASS_1), LRE_OFF);
        on.on[svc] = 1;
        on.from[svc] = 0;               /* from which day on is not said */
        CHECK_EQ(press(ONLY(svc), PASS_1), LRE_OFF);
        on.from[svc] = 20261201;
        CHECK_EQ(press(ONLY(svc), "not the passphrase"), LRE_PASS);
        CHECK_EQ(srv.opened, 0);

        /* the server not checked: no byte, and the contacts as they were */
        srv.checked = 0;
        CHECK_EQ(press(ONLY(svc), PASS_1), LRE_LINK);
        CHECK_EQ(srv.opened, 1);
        CHECK_EQ(srv.secure, TCP_STREAM_TLS);
        CHECK_STR(srv.host, host_[svc]);
        srv.slack = 1;                  /* ... and the link says it is open all the same */
        CHECK_EQ(press(ONLY(svc), PASS_1), LRE_LINK);
        CHECK_EQ(srv.sent, 0);
        srv.goes = TCPS_NO_NET;
        CHECK_EQ(press(ONLY(svc), PASS_1), LRE_LINK);
        CHECK_EQ(srv.sent, 0);
        CHECK_EQ(sta("|SENT|"), 0);
    }
    /* Club Log gives each program a key: without one, nothing */
    {
        const char *was = clublog_key;

        clublog_key = "";
        CHECK(!ls_rec_has_key(LSVC_CLUBLOG) && ls_rec_has_key(LSVC_QRZ));
        server(yes[LSVC_CLUBLOG]);
        CHECK_EQ(press(ONLY(LSVC_CLUBLOG), PASS_1), LRE_NO_KEY);
        CHECK_EQ(srv.opened, 0);
        clublog_key = was;
    }
    /* no login: nothing, not even opened */
    fresh_(3, 0);
    for (int svc = LSVC_QRZ; svc < LSVC_N; svc++)
        CHECK_EQ(press(ONLY(svc), PASS_1), LRE_NO_LOGIN);
    CHECK_EQ(srv.opened, 0);
    CHECK_EQ(book_text("LOG.STA"), -1);
}

/* ---- it goes, once ---- */

/* the request in srv.got, as each service asks for it */
static void check_request(int svc, const char *call)
{
    const char *q = (const char *)srv.got, *body = strstr(q, "\r\n\r\n");
    char line[80];
    int len = 0;

    srv.got[srv.sent] = 0;
    snprintf(line, sizeof line, "\r\nHost: %s\r\n", host_[svc]);
    CHECK(strstr(q, line) != 0);
    CHECK(strstr(q, "\r\nUser-Agent: ShackBox/1.0.0\r\n") != 0);
    CHECK(strstr(q, call) != 0);
    CHECK(!strstr(q, "Zaphod") && !strstr(q, "private"));
    CHECK(!strstr(q, "REPLACE") && !strstr(q, "uploads"));
    CHECK(body && strstr(q, "Content-Length: "));
    for (const char *p = strstr(q, "Content-Length: ") + 16; *p >= '0' && *p <= '9'; p++)
        len = len * 10 + *p - '0';
    CHECK_EQ((int)(srv.got + srv.sent - (const uint8_t *)body) - 4, len);
    CHECK_EQ(srv.port, svc == LSVC_WAVELOG ? 8443 : 443);
    CHECK_EQ(strstr(q, KEY_H) != 0, svc == LSVC_HAMQTH);
    CHECK_EQ(strstr(q, "KEY=" KEY_Q "&ACTION=INSERT&ADIF=%3CCALL") != 0, svc == LSVC_QRZ);
    CHECK_EQ(strstr(q, KEY_E) != 0, svc == LSVC_EQSL);
    CHECK_EQ(strstr(q, "&callsign=Q1ABC&api=" PROG "&") != 0, svc == LSVC_CLUBLOG);
    CHECK_EQ(strstr(q, KEY_W) != 0, svc == LSVC_WAVELOG);
    CHECK(!strstr(q, PASS_1));
}

static void once(void)
{
    fresh_(3, 1);
    for (int svc = LSVC_QRZ; svc < LSVC_N; svc++) {
        char line[40];

        server(yes[svc]);
        CHECK_EQ(press(ONLY(svc), PASS_1), LRE_DONE);
        CHECK_EQ(srv.opened, 3);
        CHECK_EQ(ls_rec_end(svc)->taken, 3);
        CHECK_EQ(ls_rec_end(svc)->left, 0);
        check_request(svc, "Q2AAC");
        snprintf(line, sizeof line, "|1|%s|DONE|20261226*", svc == LSVC_EQSL ? "EQSL" : svc == LSVC_CLUBLOG ? "CLUBLOG" :
                 svc == LSVC_HAMQTH ? "HAMQTH" : svc == LSVC_WAVELOG ? "WAVELOG" : "QRZ");
        CHECK_EQ(sta(line), 3);
        CHECK_EQ(press(ONLY(svc), PASS_1), LRE_NOTHING);
        CHECK_EQ(srv.opened, 3);
        look_at(svc);
        CHECK_EQ(ls_rec_view()->taken, 3);
        CHECK_EQ(ls_rec_view()->waiting + ls_rec_view()->doubt + ls_rec_view()->held, 0);
    }
    /* the library reads those lines as its own; none is LoTW's */
    CHECK_EQ(sta("LOTW"), 0);
    {
        int state_, service_, lines = 0;
        uint32_t id;

        book_text("LOG.STA");
        for (const char *p = (char *)text; *p; p = strchr(p, '\n') + 1)
            if (*p == 'S') {
                CHECK_EQ(sbx_logj_status_parse((const uint8_t *)p, (uint32_t)(strchr(p, '\n') + 1 - p), &id, 0, &service_, &state_, 0), 0);
                CHECK(service_ >= 1 && service_ <= 5 && (state_ == 1 || state_ == 2));
                lines++;
            }
        CHECK_EQ(lines, 30);
    }
    /* all of them at one press: one passphrase, one after another */
    fresh_(2, 1);
    server(yes[LSVC_QRZ]);              /* the first one's yes: to the others an answer of nothing they know */
    press(ONLY(LSVC_QRZ) | ONLY(LSVC_HAMQTH) | ONLY(LSVC_WAVELOG), PASS_1);
    CHECK_EQ(ls_rec_end(LSVC_QRZ)->why, LRE_DONE);
    CHECK_EQ(ls_rec_end(LSVC_HAMQTH)->why, LRE_DOUBT);
    CHECK_EQ(ls_rec_end(LSVC_WAVELOG)->why, LRE_DOUBT);
    CHECK_EQ(ls_rec_end(LSVC_EQSL)->why, LRE_NONE);
    CHECK_EQ(srv.opened, 4);
    /* "I have it": as good as a yes */
    fresh_(2, 1);
    for (int svc = LSVC_QRZ; svc < LSVC_N; svc++) {
        server(dup[svc]);
        CHECK_EQ(press(ONLY(svc), PASS_1), LRE_DONE);
        CHECK_EQ(ls_rec_end(svc)->taken, 2);
        CHECK_EQ(press(ONLY(svc), PASS_1), LRE_NOTHING);
    }
}

/* ---- no answer ---- */

static void doubt(void)
{
    static const char *const none[] = { 0, "HT", "HTTP/1.1 502 Bad Gateway\r\n\r\nRESULT=OK QSO OK \"created\"" };

    for (int svc = LSVC_QRZ; svc < LSVC_N; svc++)
        for (int how = 0; how < 5; how++) {
            fresh_(3, 1);
            server(how < 3 ? none[how] : how == 3 ? yes[svc] : 0);
            if (how == 3)
                srv.take = 200;         /* the line breaks in the middle */
            if (how == 4)
                srv.stop_after = 200;   /* STOP in the middle */
            CHECK_EQ(press(ONLY(svc), PASS_1), LRE_DOUBT);
            CHECK_EQ(srv.opened, 1);    /* no more are put in doubt */
            look_at(svc);
            CHECK_EQ(ls_rec_view()->doubt, 1);
            CHECK_EQ(ls_rec_view()->waiting, 2);
            CHECK_EQ(ls_rec_view()->list[0].why, LS_WHY_DOUBT);
            /* it never goes again by itself, the others do */
            server(yes[svc]);
            CHECK_EQ(press(ONLY(svc), PASS_1), LRE_DONE);
            CHECK_EQ(srv.opened, 2);
            CHECK_EQ(press(ONLY(svc), PASS_1), LRE_NOTHING);
            CHECK_EQ(srv.opened, 2);
            /* the operator's TRY AGAIN, for this service alone */
            ls_rec_pick(svc);
            job(ls_rec_run_again);
            CHECK_EQ(ls_rec_end(svc)->why, LRE_AGAIN);
            CHECK_EQ(srv.opened, 2);
            server(dup[svc]);           /* it was there */
            CHECK_EQ(press(ONLY(svc), PASS_1), LRE_DONE);
            CHECK_EQ(srv.opened, 1);
            CHECK_EQ(press(ONLY(svc), PASS_1), LRE_NOTHING);
        }
    /* STOP between two: the one before is taken, the next was not begun */
    fresh_(3, 1);
    server(yes[LSVC_QRZ]);
    ls_run_pass(PASS_1);
    ls_rec_mask(ONLY(LSVC_QRZ));
    ls_run_with(NOW, day0, 0);
    ls_rec_with(&on);
    srv.stop_after = 0;
    stop_at = 0;
    {
        int before = card_calls;

        ls_rec_run_send();
        stop_at = card_calls - before;  /* the last call to the card of a whole press */
    }
    CHECK_EQ(srv.opened, 3);
    fresh_(3, 1);
    server(yes[LSVC_QRZ]);
    for (int k = stop_at, i = 1; i <= k; i++) {     /* at each of them */
        fresh_(3, 1);
        server(yes[LSVC_QRZ]);
        ls_run_with(NOW, day0, 0);
        ls_rec_with(&on);
        ls_run_pass(PASS_1);
        ls_rec_mask(ONLY(LSVC_QRZ));
        stop_at = i;
        ls_rec_run_send();
        stop_at = 0;
        nothing_left();
        look_at(LSVC_QRZ);
        CHECK_EQ(ls_rec_view()->doubt + ls_rec_view()->taken + ls_rec_view()->waiting, 3);
        CHECK(ls_rec_view()->doubt <= 1);
        CHECK_EQ(ls_rec_view()->taken + ls_rec_view()->doubt, sta("|QRZ|SENT|"));
    }
}

/* ---- a no ---- */

static void refused(void)
{
    for (int svc = LSVC_QRZ; svc < LSVC_N; svc++) {
        int most = svc == LSVC_CLUBLOG ? 1 : 3;

        fresh_(5, 1);
        server(nay[svc]);
        CHECK_EQ(press(ONLY(svc), PASS_1), LRE_REFUSED);
        CHECK_EQ(srv.opened, most);
        CHECK_EQ(ls_rec_end(svc)->refused, most);
        CHECK(strstr(ls_rec_end(svc)->words, "ad ") != 0);
        look_at(svc);
        CHECK_EQ(ls_rec_view()->refused, most);
        CHECK_EQ(ls_rec_view()->waiting, 5 - most);
        server(yes[svc]);
        CHECK_EQ(press(ONLY(svc), PASS_1), LRE_DONE);
        CHECK_EQ(srv.opened, 5 - most);
        /* edited in something that goes there: it may go again; in the notes: not */
        {
            struct sbx_logj_entry e = contact(1, 2, "Q0AAA");

            e.time = 100000;
            e.name = "Zaphod";
            e.comment = "another note";
            logged(&e);
            book_put("LOG.ADI", adi, adi_n);
            CHECK_EQ(press(ONLY(svc), PASS_1), LRE_NOTHING);
            e.rev = 3;
            e.freq_hz = 7074000;
            logged(&e);
            book_put("LOG.ADI", adi, adi_n);
            CHECK_EQ(press(ONLY(svc), PASS_1), LRE_DONE);
            CHECK_EQ(srv.opened, 6 - most);
            /* taken now: edited once more, it is not sent a second time, and said */
            e.rev = 4;
            e.freq_hz = 21074000;
            logged(&e);
            book_put("LOG.ADI", adi, adi_n);
            CHECK_EQ(press(ONLY(svc), PASS_1), LRE_NOTHING);
            CHECK_EQ(srv.opened, 6 - most);
            look_at(svc);
            CHECK_EQ(ls_rec_view()->edited, 1);
        }

        /* the login refused: one request, then none until the operator does something */
        fresh_(5, 1);
        server(bad_login[svc]);
        CHECK_EQ(press(ONLY(svc), PASS_1), LRE_LOGIN);
        CHECK_EQ(srv.opened, 1);
        for (unsigned i = 0; i < sizeof secrets / sizeof secrets[0]; i++) {     /* said back or not */
            CHECK(!strstr(ls_rec_end(svc)->words, secrets[i]));
            CHECK_EQ(sta(secrets[i]), 0);
        }
        server(yes[svc]);
        CHECK_EQ(press(ONLY(svc), PASS_1), LRE_STOPPED_THERE);
        CHECK_EQ(srv.opened, 0);
        look_at(svc);
        CHECK(ls_rec_view()->stopped);
        CHECK_EQ(ls_rec_view()->waiting, 5);    /* that contact was not looked at */
        if (svc & 1) {
            CHECK_EQ(login(svc, PASS_1), LRE_SAVED);
        } else {
            ls_rec_pick(svc);
            job(ls_rec_run_again);
        }
        CHECK_EQ(press(ONLY(svc), PASS_1), LRE_DONE);
        CHECK_EQ(srv.opened, 5);

        /* too many just now: they wait, and are in no doubt */
        fresh_(2, 1);
        server("HTTP/1.1 429 Too Many Requests\r\n\r\n");
        CHECK_EQ(press(ONLY(svc), PASS_1), LRE_LATER);
        CHECK_EQ(srv.opened, 1);
        look_at(svc);
        CHECK_EQ(ls_rec_view()->waiting, 2);
        CHECK_EQ(ls_rec_view()->doubt, 0);
    }
}

/* ---- which contacts ---- */

static int why_is(const char *call)
{
    for (int i = 0; i < ls_rec_view()->listed; i++)
        if (!strcmp(ls_rec_view()->list[i].call, call))
            return ls_rec_view()->list[i].why;
    return -1;
}
#define ADD(id, call, ...) do { struct sbx_logj_entry e = contact(id, 1, call); __VA_ARGS__; logged(&e); } while (0)

static void which(void)
{
    fresh_(0, 1);
    adi_n = 0;
    ADD(1, "Q1ONE", (void)0);
    ADD(2, "Q2RPT", e.prop_mode = "RPT");
    ADD(3, "Q3NET", e.prop_mode = "INTERNET");
    ADD(4, "Q4ECH", e.prop_mode = "ECH");
    ADD(5, "Q5IRL", e.prop_mode = "IRL");
    ADD(6, "Q6HND", e.tsrc = 'M');
    ADD(7, "Q7HLD", e.tsrc = 'H');
    ADD(8, "Q8OLD", e.date = 20261130);
    ADD(9, "Q9CLB", e.station_callsign = "Q1ABC/P");
    ADD(10, "Q0OWN", e.station_callsign = "");
    ADD(0, "Q0NUM", (void)0);
    book_put("LOG.ADI", adi, adi_n);
    for (int svc = LSVC_QRZ; svc < LSVC_N; svc++) {
        int relay = svc == LSVC_QRZ || svc == LSVC_CLUBLOG || svc == LSVC_WAVELOG;

        look_at(svc);
        CHECK_EQ(ls_rec_view()->waiting, 2);
        CHECK_EQ(ls_rec_view()->older, 1);
        CHECK_EQ(why_is("Q2RPT"), LSH_RPT);
        CHECK_EQ(why_is("Q3NET"), LSH_INTERNET);
        CHECK_EQ(why_is("Q4ECH"), LSH_ECHO);
        CHECK_EQ(why_is("Q5IRL"), LSH_IRLP);
        CHECK_EQ(why_is("Q6HND"), LSH_TIME_UNCHECKED);
        CHECK_EQ(why_is("Q7HLD"), LSH_TIME_UNCHECKED);
        CHECK_EQ(why_is("Q9CLB"), LSH_OTHER_CALL);
        CHECK_EQ(why_is("Q0NUM"), LSH_BAD_ADIF);
        on.allow_log_only[svc] = 1;     /* the owner's leave, where there is one to give */
        look_at(svc);
        CHECK_EQ(ls_rec_view()->waiting, relay ? 6 : 2);
        CHECK_EQ(ls_rec_may_log_only(svc), relay);
        CHECK_EQ(why_is("Q6HND"), LSH_TIME_UNCHECKED);
        on.allow_log_only[svc] = 0;
        on.from[svc] = 1;               /* the whole log */
        look_at(svc);
        CHECK_EQ(ls_rec_view()->older, 0);
        CHECK_EQ(ls_rec_view()->waiting, 3);
        on.from[svc] = 20261201;
        server(yes[svc]);
        CHECK_EQ(press(ONLY(svc), PASS_1), LRE_DONE);
        CHECK_EQ(srv.opened, 2);
    }
    CHECK(!ls_rec_may_old(LSVC_CLUBLOG) && !ls_rec_may_old(LSVC_HAMQTH));

    /* one press takes so many and no more, the oldest first; the next the rest */
    fresh_(LS_REC_PRESS + 7, 1);
    server(yes[LSVC_QRZ]);
    {
        TickType_t t0 = host_rtos_ticks;

        CHECK_EQ(press(ONLY(LSVC_QRZ), PASS_1), LRE_DONE);
        CHECK((host_rtos_ticks - t0) * portTICK_PERIOD_MS >= (LS_REC_PRESS - 1) * 1000u);      /* a second apart */
    }
    CHECK_EQ(srv.opened, LS_REC_PRESS);
    CHECK_EQ(ls_rec_end(LSVC_QRZ)->left, 7);
    CHECK_EQ(press(ONLY(LSVC_QRZ), PASS_1), LRE_DONE);
    CHECK_EQ(srv.opened, LS_REC_PRESS + 7);
    CHECK_EQ(ls_rec_end(LSVC_QRZ)->left, 0);
    CHECK_EQ(sta("|QRZ|DONE|"), LS_REC_PRESS + 7);
    CHECK(card_fsck());
}

/* ---- the power gone at every write ---- */

/* how often each contact reached the server: its call in a request */
static int got_[4];
static void count_up(void)              /* at a request's first byte: that contact is the server's now */
{
    CHECK(sta("|QRZ|SENT|") > 0);       /* it is down on the card before */
}
static void tally_wire(size_t from)
{
    static const char *const calls[] = { "Q0AAA", "Q1AAB", "Q2AAC" };

    wire[wire_n] = 0;
    for (int i = 0; i < 3; i++)
        for (const char *p = (const char *)wire + from; (p = strstr(p, calls[i])) != 0; p++)
            got_[i]++;
}

static void cut(void)
{
    int all;

    fresh_(3, 1);
    memcpy(kept, image, (size_t)image_size);
    server(yes[LSVC_QRZ]);
    srv.on_byte = count_up;
    writes = 0;
    CHECK_EQ(press(ONLY(LSVC_QRZ), PASS_1), LRE_DONE);
    all = writes;
    CHECK(all >= 12);
    for (int k = 0; k < all; k++) {
        size_t w0 = wire_n;

        memset(got_, 0, sizeof got_);
        memcpy(image, kept, (size_t)image_size);
        card_on();
        server(yes[LSVC_QRZ]);
        writes = 0;
        cut_at = k;
        press(ONLY(LSVC_QRZ), PASS_1);
        /* the radio is switched on again, and SEND touched, twice */
        card_on();
        server(yes[LSVC_QRZ]);
        press(ONLY(LSVC_QRZ), PASS_1);
        press(ONLY(LSVC_QRZ), PASS_1);
        tally_wire(w0);
        look_at(LSVC_QRZ);
        CHECK_EQ(ls_rec_view()->taken + ls_rec_view()->doubt, 3);
        CHECK_EQ(ls_rec_view()->waiting, 0);
        for (int i = 0; i < 3; i++)
            CHECK(got_[i] <= 1);        /* never twice */
        CHECK(got_[0] + got_[1] + got_[2] >= 3 - ls_rec_view()->doubt);
    }
}

/* the two senders do not take each other's lines for their own, and nothing
 * is signed or sent to LoTW by a look that is not there any more */
static void with_lotw(void)
{
    fresh_(2, 1);
    server(yes[LSVC_QRZ]);
    CHECK_EQ(press(ONLY(LSVC_QRZ), PASS_1), LRE_DONE);
    ls_run_with(NOW, day0, 1);
    ls_run_look();
    CHECK_EQ(ls_view()->taken, 0);      /* QRZ's yes is not LoTW's */
    CHECK_EQ(ls_view()->state, LSV_READY);
    look_at(LSVC_EQSL);
    CHECK_EQ(ls_rec_view()->waiting, 2);
    CHECK_EQ(ls_view()->state, LSV_NONE);
    CHECK_EQ(ls_view()->waiting + ls_view()->files, 0);
    ls_run_with(NOW, day0, 1);
    server(YES);
    ls_run_send();
    CHECK_EQ(srv.opened, 0);
}

int main(void)
{
    logsend_set_random(rnd);
    (void)cert_load;                    /* LoTW's: not wanted here */
    store();
    store_cut();
    nothing_goes();
    once();
    doubt();
    refused();
    which();
    cut();
    with_lotw();
    return check_done("test_logsend_rec");
}
#endif
