/* LOG SEND's sending (apps/logsend/logsend_run.c, logsend_rows.c,
 * logsend_net.c) with the library's PC build on a real FAT card image, to a
 * server that is not there (logsend_card.h): what is held and why; the
 * signed file; LOG.STA before and after; no answer, a no, a broken line, a
 * server not checked, STOP, a wrong passphrase; a power cut at every write;
 * and that nothing goes twice. Made-up certificates and calls. */
#include <stdio.h>
#include <stdlib.h>
#include "host.h"
#ifdef LOGSEND_NO_LIB
int main(void)
{
    printf("test_logsend_run: skipped, no PC build of the library (SBX_MODES_HOST_LIB)\n");
    return 0;
}
#else
#include "FreeRTOS.h"
#include "../fs/fat.c"
#include "../fs/sd_paths.c"
#include "app_kit.h"
#include "cert_store.h"
#include "log_locs.h"
#include "logsend_job.h"
#include "logsend_net.h"
#include "logsend_rows.h"
#include "logsend_run.h"
#include "logsend_tq8.h"
#include "settings.h"
#include "shackbox_logj.h"
#include "tcp_stream.h"
#include "logsend_card.h"

static uint32_t span[(4 << 20) / 4];
int app_kit_spans(struct app_kit_span *s, int max)
{
    static int lent;

    if (lent++ || max < 1)
        return 0;
    s[0] = (struct app_kit_span){ (uint8_t *)span + 4, sizeof span - 4, "test" };
    return 1;
}
void settings_read(size_t off, void *dst, size_t n)
{
    memset(dst, 0, n);
    if (off == offsetof(struct settings, ft8_call))
        strcpy(dst, "K1ABC");
}
static int stop_at;                     /* the operator's STOP, at that call to the card */
int ls_on_card(void (*fn)(void *), void *arg)
{
    if (stop_at && !--stop_at)
        ls_run_stop();
    fn(arg);
    return 0;
}
static void vTaskDelay(TickType_t t) { host_rtos_ticks += t; }
#include "../apps/logsend/logsend_net.c"
#include "../apps/logsend/logsend_run.c"

#define NOW 1798308000u                 /* 2026-12-26 18:00 UTC */
static const struct cert_date today = { 2026, 12, 26 };
static uint32_t clock_now = NOW;

static int has(const char *s) { return strstr((char *)text, s) != 0; }
static int times(const char *s)
{
    int n = 0;

    for (const char *p = (char *)text; (p = strstr(p, s)) != 0; p += strlen(s))
        n++;
    return n;
}

static void look_(void)
{
    ls_run_with(clock_now, today, 1, 0);
    ls_run_look();
}
static int sign_(const char *phrase)
{
    ls_run_with(clock_now, today, 1, 0);
    ls_run_pass(phrase);
    CHECK(ls_run_secret());
    ls_run_sign();
    CHECK(!ls_run_secret());
    return ls_end()->why;
}
static int off;                         /* a switch is OFF */
static int send_(int unchecked)
{
    ls_run_with(clock_now, today, !off, unchecked);
    ls_run_send();
    CHECK(!srv.open);
    return ls_end()->why;
}
/* the app begun anew: what was in RAM only is gone */
static void app_again(void)
{
    rows = outs = 0;
    memset(&state, 0, sizeof state);
    look_();
}

static void server(const char *answer)
{
    memset(&srv, 0, sizeof srv);
    srv.goes = TCPS_OPEN;
    srv.checked = 1;
    srv.answer = answer;
}

static void places(void)
{
    struct log_loc l[2];

    memset(l, 0, sizeof l);
    strcpy(l[0].name, "Home");
    strcpy(l[0].grid, "FN42ab");
    strcpy(l[0].state, "MA");
    strcpy(l[0].county, "Middlesex");
    l[0].cqz = 5;
    l[0].ituz = 8;
    strcpy(l[1].name, "Cape");
    strcpy(l[1].grid, "FN41");
    strcpy(l[1].state, "MA");
    CHECK_EQ(log_locs_save(l, 2), 0);
}

/* a card with a certificate, the places and @n good contacts */
static void fresh(const char *type, int kb, int n)
{
    CHECK(card_make(type, kb));
    clock_now = NOW;
    places();
    cert_load("k1abc_sha256.p12", "K1ABC", "Home", 1);
    adi_n = 0;
    for (int i = 1; i <= n; i++) {
        char call[12];
        struct sbx_logj_entry e;

        snprintf(call, sizeof call, "Q%dAA%c", i % 10, 'A' + i % 26);
        e = contact((uint32_t)i, 1, call);
        e.time = (uint32_t)(i / 60 * 10000 + i % 60 * 100);
        logged(&e);
    }
    book_put("LOG.ADI", adi, adi_n);
    server(YES);
    app_again();
}

/* the file as gzip has it: @out NUL-ended */
static char plain[200000];
static void unpack(const uint8_t *d, int n)
{
    FILE *f = fopen("lsend.gz", "wb");
    size_t k;

    fwrite(d, 1, (size_t)n, f);
    fclose(f);
    CHECK_EQ(system("gzip -dc < lsend.gz > lsend.txt"), 0);
    f = fopen("lsend.txt", "rb");
    k = fread(plain, 1, sizeof plain - 1, f);
    plain[k] = 0;
    fclose(f);
    remove("lsend.gz");
    remove("lsend.txt");
}

/* what the server got is one POST of the card's own file */
static void check_post(const char *name)
{
    static uint8_t file[70000] __attribute__((aligned(4)));
    char want[200];
    uint32_t dir, cl, size;
    char *body = strstr((char *)srv.got, "\r\n\r\n");

    srv.got[srv.sent] = 0;
    CHECK_STR(srv.host, "lotw.arrl.org");
    CHECK_EQ(srv.port, 443);
    CHECK(srv.utc != 0);
    CHECK(!strncmp((char *)srv.got, "POST /lotw/upload HTTP/1.0\r\nHost: lotw.arrl.org\r\n", 49));
    snprintf(want, sizeof want, "\r\nContent-Length: %d\r\n", srv.sent - (int)(body + 4 - (char *)srv.got));
    CHECK(strstr((char *)srv.got, want) != 0);
    body = strstr(body + 4, "\r\n\r\n");
    snprintf(want, sizeof want, "name=\"upfile\"; filename=\"%s\"", name);
    CHECK(strstr((char *)srv.got, want) != 0);
    CHECK_EQ(tq8_dir(0, &dir), 0);
    CHECK_EQ(fat_find_in(dir, name, 0, &cl, &size), 0);
    CHECK_EQ(fat_load(cl, size, file, sizeof file), 0);
    CHECK(!memcmp(body + 4, file, size));
    unpack(file, (int)size);
}

/* ---- what is held, and why ---- */

static int why_of(const char *call)
{
    for (int i = 0; i < ls_view()->listed; i++)
        if (!strcmp(ls_view()->list[i].call, call))
            return ls_view()->list[i].why;
    return -1;
}

static void held(void)
{
    struct sbx_logj_entry e;

    CHECK(card_make("-F 16", 16384));
    cert_load("k1abc_sha256.p12", "K1ABC", "Home", 1);
    server(YES);
    app_again();
    CHECK_EQ(ls_view()->state, LSV_NO_LOG);
    adi_n = 0;
#define ONE(i, c, set) do { e = contact(i, 1, c); set; logged(&e); } while (0)
    ONE(1, "Q1GOOD", (void)0);
    ONE(2, "Q2TIME", e.tsrc = 'M');
    ONE(3, "Q3HELD", e.tsrc = 'H');
    ONE(4, "Q4RPT", e.prop_mode = "RPT");
    ONE(5, "Q5NET", e.prop_mode = "INTERNET");
    ONE(6, "Q6ECH", e.prop_mode = "ECH");
    ONE(7, "Q7IRL", e.prop_mode = "IRL");
    ONE(8, "Q8SAT", e.prop_mode = "SAT");               /* no name: never as a plain one */
    ONE(9, "Q9CALL", e.station_callsign = "Q9OTH");
    ONE(10, "Q1OLD", e.date = 20080101);                /* before its QSO range */
    ONE(11, "Q1GRID", e.my_gridsquare = "");
    ONE(12, "Q1AWAY", e.my_gridsquare = "EN52xy");
    ONE(13, "Q1STAT", e.my_state = "NH");
    ONE(14, "Q1MODE", e.mode = "THOR");
    ONE(15, "Q1NTP", e.tsrc = 'N');
    ONE(16, "Q1DV", e.mode = "DIGITALVOICE"; e.submode = "DSTAR"; e.freq_hz = 145670000);
    ONE(17, "Q1SAT", e.prop_mode = "SAT"; e.sat_name = "SO-50"; e.freq_hz = 145850000; e.freq_rx_hz = 436795000);
    ONE(18, "Q1CAPE", e.my_gridsquare = "FN41xx");      /* the other place of that grid */
    ONE(19, "Q1SIX", e.date = 20200101);                /* older than the certificate, in its range */
    ONE(0, "Q1NUM", (void)0);                           /* no number: it can not be kept count of */
    book_put("LOG.ADI", adi, adi_n);
    look_();                                            /* no LOCS.TXT: none may go */
    CHECK_EQ(ls_view()->state, LSV_READY);
    CHECK_EQ(ls_view()->waiting, 0);
    CHECK_EQ(why_of("Q1GOOD"), LSH_NO_PLACE);
    CHECK_EQ(ls_view()->held, 20);
    places();
    look_();
    CHECK_EQ(ls_view()->waiting, 6);
    CHECK_EQ(ls_view()->held, 14);
    CHECK_STR(ls_view()->call, "K1ABC");
    CHECK_EQ(why_of("Q1GOOD"), -1);
    CHECK_EQ(why_of("Q2TIME"), LSH_TIME_UNCHECKED);
    CHECK_EQ(why_of("Q3HELD"), LSH_TIME_UNCHECKED);
    CHECK_EQ(why_of("Q4RPT"), LSH_RPT);
    CHECK_EQ(why_of("Q5NET"), LSH_INTERNET);
    CHECK_EQ(why_of("Q6ECH"), LSH_ECHO);
    CHECK_EQ(why_of("Q7IRL"), LSH_IRLP);
    CHECK_EQ(why_of("Q8SAT"), LSH_BAD_ADIF);
    CHECK_EQ(why_of("Q9CALL"), LSH_NO_CERT);
    CHECK_EQ(why_of("Q1OLD"), LSH_NO_CERT);
    CHECK_EQ(why_of("Q1GRID"), LSH_NO_PLACE);
    CHECK_EQ(why_of("Q1AWAY"), LSH_NO_PLACE);
    CHECK_EQ(why_of("Q1STAT"), LSH_NO_PLACE);
    CHECK_EQ(why_of("Q1MODE"), LSH_NO_MODE);
    CHECK_EQ(why_of("Q1NUM"), LSH_BAD_ADIF);
    CHECK_EQ(book_text("LOG.STA"), -1);                 /* looking writes nothing */

    /* the file: each with its own place, the satellite's two bands */
    CHECK_EQ(sign_(PHRASE), LSE_SIGNED);
    CHECK_EQ(send_(0), LSE_DONE);
    check_post("T261226A.TQ8");
    CHECK(strstr(plain, "<Rec_Type:8>tSTATION") != 0);
    CHECK(strstr(plain, "<GRIDSQUARE:6>FN42ab") != 0);
    CHECK(strstr(plain, "<US_STATE:2>MA") != 0);
    CHECK(strstr(plain, "<US_COUNTY:9>Middlesex") != 0);
    CHECK(strstr(plain, "<CQZ:1>5") != 0);
    CHECK(strstr(plain, "<ITUZ:1>8") != 0);
    CHECK(strstr(plain, "<GRIDSQUARE:4>FN41") != 0);
    CHECK(strstr(plain, "<CALL:4>Q1DV") != 0);
    CHECK(strstr(plain, "DIGITALVOICE") != 0);
    CHECK(strstr(plain, "SO-50") != 0);
    CHECK(strstr(plain, "70CM") != 0);
    CHECK(!strstr(plain, "Q4RPT") && !strstr(plain, "Q2TIME") && !strstr(plain, "Q8SAT"));

    /* a certificate past its end, one with no Cn.DER: held, and said */
    ls_run_with(clock_now, (struct cert_date){ 2060, 1, 1 }, 1, 0);
    ONE(20, "Q1LATE", (void)0);
    book_put("LOG.ADI", adi, adi_n);
    ls_run_look();
    CHECK_EQ(why_of("Q1LATE"), LSH_CERT_ENDED);
    {
        struct cert_io io;

        cert_store_card_io(&io);
        cert_load("k1abc_sha256.p12", "K1ABC", "Home", 0);
        look_();
        CHECK_EQ(why_of("Q1LATE"), LSH_NO_DER);
    }
    CHECK(card_fsck());
}

/* ---- one press, from the log to DONE ---- */

static void good(const char *type, int kb)
{
    fresh(type, kb, 5);
    CHECK_EQ(ls_view()->state, LSV_READY);
    CHECK_EQ(ls_view()->waiting, 5);
    CHECK_EQ(sign_("not the passphrase"), LSE_PASS);
    CHECK_EQ(ls_view()->signed_files, 0);
    CHECK_EQ(sign_(PHRASE), LSE_SIGNED);
    CHECK_EQ(ls_view()->signed_files, 1);
    CHECK_EQ(book_text("LOG.STA"), -1);
    CHECK_EQ(srv.opened, 0);
    off = 1;                            /* a switch OFF: not even a connection */
    CHECK_EQ(send_(0), LSE_OFF);
    CHECK_EQ(send_(1), LSE_OFF);
    CHECK_EQ(srv.opened, 0);
    CHECK_EQ(book_text("LOG.STA"), -1);
    off = 0;
    CHECK_EQ(send_(0), LSE_DONE);
    CHECK_EQ(srv.opened, 1);
    CHECK_EQ(srv.secure, TCP_STREAM_TLS);
    CHECK_EQ(ls_end()->taken, 5);
    CHECK_STR(ls_end()->words, "File queued for processing");
    check_post("T261226A.TQ8");
    CHECK(book_text("LOG.STA") > 0);
    CHECK_EQ(times("|LOTW|SENT|20261226*"), 5);
    CHECK_EQ(times("|LOTW|DONE|20261226*"), 5);
    CHECK_EQ(times("B|T261226A.TQ8|SENT|"), 1);
    CHECK(has("B|T261226A.TQ8|ACCEPTED|20261226|180000|1|0|File queued for processing*"));
    look_();
    CHECK_EQ(ls_view()->taken, 5);
    CHECK_EQ(ls_view()->waiting, 0);
    CHECK_EQ(ls_view()->due + ls_view()->later, 0);
    app_again();
    CHECK_EQ(send_(0), LSE_DONE);       /* nothing to send: nothing opened */
    CHECK_EQ(srv.opened, 1);

    /* an edit LoTW would not see: not again; one it would: once more */
    {
        struct sbx_logj_entry e = contact(1, 2, "Q1AAB");

        e.time = 100;
        e.comment = "a nice chat";
        logged(&e);
        e = contact(2, 2, "Q2AAX");
        e.time = 200;
        logged(&e);
        e = contact(3, 2, "Q3AAD");
        e.deleted = 1;
        logged(&e);
        book_put("LOG.ADI", adi, adi_n);
    }
    look_();
    CHECK_EQ(ls_view()->waiting, 1);
    CHECK_EQ(ls_view()->taken, 3);
    CHECK_EQ(sign_(PHRASE), LSE_SIGNED);
    CHECK_EQ(send_(0), LSE_DONE);
    check_post("T261226B.TQ8");
    CHECK(strstr(plain, "Q2AAX") != 0);
    CHECK(card_fsck());

    /* the rest of the radio reads LOG.STA the same */
    {
        uint32_t id, rev, day;
        int svc, st, n = 0, all = 0;

        book_text("LOG.STA");
        for (char *p = (char *)text, *q; (q = strchr(p, '\n')) != 0; p = q + 1) {
            all += *p == 'S';
            n += !sbx_logj_status_parse((uint8_t *)p, (uint32_t)(q - p), &id, &rev, &svc, &st, &day) && !svc && day == 20261226;
        }
        CHECK_EQ(n, all);
        CHECK_EQ(n, 12);
    }
}

/* ---- the ways it goes wrong ---- */

static void to_sign(int n)
{
    fresh("-F 16", 16384, n);
    CHECK_EQ(sign_(PHRASE), LSE_SIGNED);
}

static void wrong(void)
{
    /* a server not checked: nothing sent, nothing written; the owner's
     * allowance lets it go, and LOG.STA says so */
    to_sign(3);
    srv.checked = 0;
    CHECK_EQ(send_(0), LSE_NOT_CHECKED);
    CHECK_EQ(srv.sent, 0);
    CHECK_EQ(book_text("LOG.STA"), -1);
    CHECK_EQ(ls_view()->signed_files, 1);
    CHECK_EQ(send_(1), LSE_DONE);       /* the same file, no passphrase again */
    CHECK_EQ(srv.secure, TCP_STREAM_TLS_UNCHECKED);
    book_text("LOG.STA");
    CHECK(has("B|T261226A.TQ8|SENT|20261226|180000|1|1|*"));

    /* no network, no such name */
    to_sign(3);
    srv.goes = TCPS_NO_NET;
    CHECK_EQ(send_(0), LSE_NO_NET);
    srv.goes = TCPS_OPENING;            /* it hangs */
    CHECK_EQ(send_(0), LSE_NO_NET);
    CHECK_EQ(book_text("LOG.STA"), -1);
    CHECK_EQ(ls_view()->signed_files, 1);

    /* a no: its words, and nothing more without the operator */
    server(NO);
    CHECK_EQ(send_(0), LSE_REFUSED);
    CHECK_STR(ls_end()->words, "Certificate not known here");
    CHECK_EQ(ls_view()->signed_files, 0);
    app_again();
    CHECK_EQ(ls_view()->refused, 3);
    CHECK_EQ(ls_view()->waiting, 0);
    CHECK_EQ(why_of("Q1AAB"), LS_WHY_REFUSED);
    CHECK_EQ(ls_view()->due, 0);
    ls_run_again();
    CHECK_EQ(ls_end()->why, LSE_NONE);
    look_();
    CHECK_EQ(ls_view()->refused, 0);
    CHECK_EQ(ls_view()->waiting, 3);

    /* no answer at all: in doubt; not in a new file, not again within the
     * hour, then the same file once, then only when the operator says */
    static const char *const none[] = { 0, "HTTP/1.1 503 Busy\r\n\r\n<html>later</html>", "HT" };
    for (int i = 0; i < 3; i++) {
        to_sign(3);
        server(none[i]);
        CHECK_EQ(send_(0), LSE_DOUBT);
        if (i == 1)
            CHECK_STR(ls_end()->words, "HTTP/1.1 503 Busy");
        app_again();
        CHECK_EQ(ls_view()->doubt, 3);
        CHECK_EQ(ls_view()->waiting, 0);
        CHECK_EQ(ls_view()->due, 0);
        CHECK_EQ(ls_view()->later, 1);
        CHECK_EQ(send_(0), LSE_DONE);
        CHECK_EQ(srv.opened, 1);
        clock_now += 3601;
        app_again();
        CHECK_EQ(ls_view()->due, 1);
        CHECK_EQ(send_(0), LSE_DOUBT);
        check_post("T261226A.TQ8");     /* the same bytes */
        clock_now += 100000;
        app_again();
        CHECK_EQ(ls_view()->due, 0);
        CHECK_EQ(send_(0), LSE_DONE);
        CHECK_EQ(srv.opened, 2);
        ls_run_again();
        CHECK_EQ(ls_end()->why, LSE_NONE);
        app_again();
        CHECK_EQ(ls_view()->due, 1);
        server(YES);
        CHECK_EQ(send_(0), LSE_DONE);
        CHECK_EQ(ls_end()->taken, 3);
        app_again();
        CHECK_EQ(ls_view()->taken, 3);
        CHECK_EQ(ls_view()->doubt, 0);
    }

    /* the line breaks in the middle; STOP in the middle: in doubt too */
    to_sign(3);
    srv.take = 1500;
    CHECK_EQ(send_(0), LSE_DOUBT);
    to_sign(3);
    srv.stop_after = 1500;
    CHECK_EQ(send_(0), LSE_DOUBT);
    CHECK(srv.sent < 2300);
    /* STOP before: nothing */
    to_sign(3);
    ls_run_with(clock_now, today, 1, 0);
    ls_run_stop();
    ls_run_send();
    CHECK_EQ(ls_end()->why, LSE_STOPPED);
    CHECK_EQ(srv.opened, 0);

    /* the file in doubt deleted on a computer: said, and TRY AGAIN signs anew */
    to_sign(3);
    server(0);
    CHECK_EQ(send_(0), LSE_DOUBT);
    {
        uint32_t dir;

        CHECK_EQ(tq8_dir(0, &dir), 0);
        CHECK_EQ(fat_done(fat_delete(dir, "T261226A.TQ8")), 0);
    }
    clock_now += 3601;
    app_again();
    CHECK_EQ(send_(0), LSE_GONE);
    CHECK_EQ(srv.opened, 1);
    look_();
    ls_run_again();
    look_();
    CHECK_EQ(ls_view()->waiting, 3);
    CHECK_EQ(ls_view()->doubt, 0);
    server(YES);
    CHECK_EQ(sign_(PHRASE), LSE_SIGNED);
    CHECK_STR(m.out[0].name, "T261226B.TQ8");   /* never a name used before */

    /* the card out before the answer is written: in doubt, not new */
    to_sign(3);
    gone_out = 1;
    CHECK_EQ(send_(0), LSE_CARD);
    CHECK_EQ(srv.opened, 0);
    look_();
    CHECK_EQ(ls_view()->state, LSV_CARD);
    CHECK_EQ(ls_view()->waiting, 0);
    card_on();
}

/* ---- many: more than a file, stopped in the middle ---- */

static void many(void)
{
    fresh("-F 32 -s 1", 40960, 235);
    CHECK_EQ(ls_view()->waiting, 235);
    CHECK_EQ(sign_(PHRASE), LSE_SIGNED);
    CHECK_EQ(ls_view()->signed_files, 3);
    CHECK_EQ(send_(0), LSE_DONE);
    CHECK_EQ(ls_end()->taken, 235);
    CHECK_EQ(srv.opened, 3);
    app_again();
    CHECK_EQ(ls_view()->taken, 235);
    CHECK(card_fsck());

    /* the second file has no answer: the third stays, and goes at the next
     * press, with no passphrase; the second only an hour later */
    fresh("-F 16", 16384, 235);
    CHECK_EQ(sign_(PHRASE), LSE_SIGNED);
    srv.dead_at = 2;
    CHECK_EQ(send_(0), LSE_DOUBT);
    CHECK_EQ(ls_end()->taken, 100);
    CHECK_EQ(srv.opened, 2);
    look_();
    CHECK_EQ(ls_view()->taken, 100);
    CHECK_EQ(ls_view()->doubt, 100);
    CHECK_EQ(ls_view()->waiting, 35);
    CHECK_EQ(ls_view()->signed_files, 1);
    CHECK_EQ(send_(0), LSE_DONE);
    CHECK_EQ(srv.opened, 3);
    CHECK_EQ(ls_end()->taken, 35);
    clock_now += 3601;
    app_again();
    CHECK_EQ(ls_view()->waiting, 0);
    CHECK_EQ(send_(0), LSE_DONE);
    CHECK_EQ(srv.opened, 4);
    CHECK_EQ(ls_end()->taken, 100);
    app_again();
    CHECK_EQ(ls_view()->taken, 235);

    /* STOP while it signs: at once when the key is not open yet, else at the
     * next contact; no file kept to go, no key left */
    for (int at_ = 1; at_ <= 2; at_++) {
        fresh("-F 16", 16384, 235);
        ls_run_with(clock_now, today, 1, 0);
        ls_run_pass(PHRASE);
        stop_at = at_;
        ls_run_sign();
        CHECK_EQ(ls_end()->why, LSE_STOPPED);
        CHECK(!ls_run_secret());
        CHECK_EQ(ls_view()->signed_files, 0);
        CHECK_EQ(send_(0), LSE_DONE);
        CHECK_EQ(srv.opened, 0);
        CHECK_EQ(book_text("LOG.STA"), -1);
    }
    /* and while the log is looked through */
    ls_run_with(clock_now, today, 1, 0);
    stop_at = 3;
    ls_run_look();
    CHECK_EQ(ls_view()->state, LSV_STOPPED);
    CHECK_EQ(ls_view()->waiting, 0);
}

/* ---- a power cut at every write, from the signing to the answer ---- */

/* every contact as LOG.STA has it, against what the server saw */
static void cuts(const char *type, int kb)
{
    int total, seen[3] = { 0, 0, 0 };

    fresh(type, kb, 2);
    memcpy(kept, image, (size_t)image_size);
    writes = 0;
    CHECK_EQ(sign_(PHRASE), LSE_SIGNED);
    CHECK_EQ(send_(0), LSE_DONE);
    total = writes;
    CHECK(total > 10);
    for (int c = 0; c < total; c++) {
        int sent;

        memcpy(image, kept, (size_t)image_size);
        card_on();
        server(YES);
        app_again();
        writes = 0;
        cut_at = c;
        if (sign_(PHRASE) == LSE_SIGNED)
            send_(0);
        sent = srv.sent != 0;
        card_on();                      /* the radio on again */
        clock_now += 3601;
        app_again();
        CHECK_EQ(ls_view()->state, LSV_READY);
        CHECK_EQ(ls_view()->waiting + ls_view()->doubt + ls_view()->taken, 2);
        if (sent) {
            /* something went out: it is known, never taken for new */
            CHECK_EQ(ls_view()->waiting, 0);
            seen[ls_view()->taken == 2 ? 2 : 1]++;
            if (ls_view()->doubt) {
                static uint8_t first[8000];
                int n = srv.sent;

                CHECK(n < (int)sizeof first);
                memcpy(first, srv.got, (size_t)n);
                CHECK_EQ(ls_view()->doubt, 2);
                CHECK_EQ(send_(0), LSE_DONE);   /* the same file, not a second one */
                CHECK_EQ(srv.opened, 2);
                CHECK_EQ(srv.sent, n);
            }
        } else {
            CHECK_EQ(ls_view()->taken, 0);
            seen[0]++;
            if (ls_view()->waiting) {
                CHECK_EQ(sign_(PHRASE), LSE_SIGNED);
                CHECK_EQ(send_(0), LSE_DONE);
            } else {                    /* SENT written, and no byte gone: that file goes */
                CHECK_EQ(send_(0), LSE_DONE);
            }
        }
        app_again();
        CHECK_EQ(ls_view()->taken, 2);
        CHECK_EQ(send_(0), LSE_DONE);
        CHECK(srv.opened <= 2);
        clock_now = NOW;
    }
    CHECK(seen[0] && seen[1]);
}

/* ---- the secrets ---- */

static int left_in(const uint8_t *b, size_t n, const void *w, size_t k)
{
    for (size_t i = 0; i + k <= n; i++)
        if (b[i] == *(const uint8_t *)w && !memcmp(b + i, w, k))
            return 1;
    return 0;
}

static uint8_t key_seen[LS_KEY_MAX];
static void at_first_byte(void)
{
    /* anything on its way: no passphrase and no key anywhere any more */
    CHECK(!ls_run_secret());
    for (size_t i = 0; i < sizeof secret; i++)
        CHECK(((uint8_t *)&secret)[i] == 0);
    CHECK(!left_in((uint8_t *)span, sizeof span, PHRASE, 12));
    CHECK(!left_in((uint8_t *)span, sizeof span, key_seen + 220, 24));
}

static void secrets(void)
{
    uint8_t sealed[2048];
    uint32_t n;

    fresh("-F 16", 16384, 2);
    CHECK_EQ(cert_store_card_key(ls_view()->slot, sealed, sizeof sealed, &n), 0);
    CHECK(sbx_tq8_open_seal(sealed, (int)n, (const uint8_t *)PHRASE, sizeof PHRASE - 1, key_seen, sizeof key_seen) > 400);
    CHECK_EQ(sign_(PHRASE), LSE_SIGNED);
    srv.on_byte = at_first_byte;
    CHECK_EQ(send_(0), LSE_DONE);
    CHECK(wire_n > 20000);
    CHECK(!left_in(wire, wire_n, PHRASE, 12));
    CHECK(!left_in(wire, wire_n, key_seen + 220, 24));
    CHECK(!left_in(image, (size_t)image_size, PHRASE, 12));
    CHECK(!left_in(image, (size_t)image_size, key_seen + 220, 24));
    memset(key_seen, 0, sizeof key_seen);
}

int main(void)
{
    if (!card_make("-F 16", 16384)) {
        CHECK(!"mkfs.vfat made an image");
        return check_done("test_logsend_run");
    }
    held();
    good("-F 16", 16384);
    good("-F 32 -s 1", 40960);
    wrong();
    many();
    cuts("-F 16", 16384);
    cuts("-F 32 -s 1", 40960);
    secrets();
    return check_done("test_logsend_run");
}
#endif
