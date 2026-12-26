/* LOG SEND's sending (apps/logsend/logsend_run.c, logsend_rows.c,
 * logsend_net.c) with the library's PC build on a real FAT card image, to a
 * server that is not there (logsend_card.h): what is held and why; the
 * signed file; LOG.STA before and after; no answer, a no, a broken line, a
 * server not checked, STOP, a wrong passphrase; the signed file that waits,
 * is sent later or marked as uploaded by hand; a power cut at every write;
 * and that nothing goes or is signed twice. Made-up certificates and calls. */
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
        strcpy(dst, "Q1ABC");
}
static int stop_at;                     /* the operator's STOP, at that call to the card */
static void (*each_card)(void);
int ls_on_card(void (*fn)(void *), void *arg)
{
    if (stop_at && !--stop_at)
        ls_run_stop();
    if (each_card)
        each_card();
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
    ls_run_with(clock_now, today, 1);
    ls_run_look();
}
static int sign_(const char *phrase)
{
    ls_run_with(clock_now, today, 1);
    ls_run_pass(phrase);
    CHECK(ls_run_secret());
    ls_run_sign();
    CHECK(!ls_run_secret());
    return ls_end()->why;
}
static int off;                         /* a switch is OFF */
static int send_(void)
{
    ls_run_with(clock_now, today, !off);
    ls_run_send();
    CHECK(!srv.open);
    return ls_end()->why;
}
static int file_(void (*work)(void), const char *name)
{
    ls_run_with(clock_now, today, !off);
    ls_run_pick(name);
    work();
    CHECK(!srv.open);
    return ls_end()->why;
}
/* the app begun anew: what was in RAM only is gone */
static void app_again(void)
{
    rows = 0;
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
    cert_load("q1abc_form.p12", "Q1ABC", "Home", 1);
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
    cert_load("q1abc_form.p12", "Q1ABC", "Home", 1);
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
    CHECK_STR(ls_view()->call, "Q1ABC");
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
    CHECK_EQ(send_(), LSE_DONE);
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
    ls_run_with(clock_now, (struct cert_date){ 2060, 1, 1 }, 1);
    ONE(20, "Q1LATE", (void)0);
    book_put("LOG.ADI", adi, adi_n);
    ls_run_look();
    CHECK_EQ(why_of("Q1LATE"), LSH_CERT_ENDED);
    {
        struct cert_io io;

        cert_store_card_io(&io);
        cert_load("q1abc_form.p12", "Q1ABC", "Home", 0);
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
    CHECK_EQ(book_text("LOG.STA"), -1);
    CHECK_EQ(sign_(PHRASE), LSE_SIGNED);
    CHECK_EQ(ls_view()->signed_files, 1);
    CHECK_EQ(ls_end()->signed_, 5);
    CHECK_STR(ls_end()->file, "T261226A.TQ8");
    CHECK(book_text("LOG.STA") > 0);
    CHECK_EQ(times("|LOTW|SIGNED|"), 5);
    CHECK_EQ(times("B|T261226A.TQ8|SIGNED|20261226|180000|0|*"), 1);
    CHECK(!has("SENT") && !has("S|"));  /* the rest of the radio has them as not sent */
    CHECK_EQ(srv.opened, 0);
    off = 1;                            /* a switch OFF: not even a connection */
    CHECK_EQ(send_(), LSE_OFF);
    CHECK_EQ(file_(ls_run_one, "T261226A.TQ8"), LSE_OFF);
    CHECK_EQ(srv.opened, 0);
    book_text("LOG.STA");
    CHECK(!has("SENT"));
    off = 0;
    CHECK_EQ(send_(), LSE_DONE);
    CHECK_EQ(srv.opened, 1);
    CHECK_EQ(srv.secure, TCP_STREAM_TLS);
    CHECK_EQ(ls_end()->taken, 5);
    CHECK_STR(ls_end()->words, "File queued for processing");
    check_post("T261226A.TQ8");
    CHECK(book_text("LOG.STA") > 0);
    CHECK_EQ(times("|LOTW|SENT|20261226*"), 5);
    CHECK_EQ(times("|LOTW|DONE|20261226*"), 5);
    CHECK_EQ(times("B|T261226A.TQ8|SENT|"), 1);
    CHECK(has("B|T261226A.TQ8|ACCEPTED|20261226|180000|1|File queued for processing*"));
    look_();
    CHECK_EQ(ls_view()->taken, 5);
    CHECK_EQ(ls_view()->waiting, 0);
    CHECK_EQ(ls_view()->due + ls_view()->later, 0);
    app_again();
    CHECK_EQ(send_(), LSE_DONE);       /* nothing to send: nothing opened */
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
    CHECK_EQ(send_(), LSE_DONE);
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

#include <signal.h>
#include <sys/time.h>
static void on_alarm(int s) { (void)s; ls_run_stop(); }

/* STOP while the passphrase is worked at ends that too: a sealed file may
 * ask for a million rounds, about two minutes on the radio */
static void stopped_opening(void)
{
    struct itimerval t = { { 0, 0 }, { 0, 20000 } };
    struct timeval a, b;

    seal_rounds = 1000000;
    fresh("-F 16", 16384, 3);
    seal_rounds = 50000;
    signal(SIGALRM, on_alarm);
    gettimeofday(&a, 0);
    setitimer(ITIMER_REAL, &t, 0);
    CHECK_EQ(sign_(PHRASE), LSE_STOPPED);
    gettimeofday(&b, 0);
    CHECK((b.tv_sec - a.tv_sec) * 1000 + (b.tv_usec - a.tv_usec) / 1000 < 150);
    signal(SIGALRM, SIG_DFL);
    CHECK_EQ(ls_view()->signed_files, 0);
    CHECK_EQ(book_text("LOG.STA"), -1);
    CHECK_EQ(sign_(PHRASE), LSE_SIGNED);        /* and such a file opens, if it is waited for */
}

static void to_sign(int n)
{
    fresh("-F 16", 16384, n);
    CHECK_EQ(sign_(PHRASE), LSE_SIGNED);
}

static void wrong(void)
{
    /* a server not checked: nothing sent, the file and its contacts stay as
     * signed, with its name for the page; later, when it can be checked, the
     * same file goes */
    to_sign(3);
    srv.checked = 0;
    for (int i = 0; i < 3; i++) {
        CHECK_EQ(i == 2 ? file_(ls_run_one, "T261226A.TQ8") : send_(), LSE_NOT_CHECKED);
        CHECK_EQ(srv.secure, TCP_STREAM_TLS);
        CHECK_EQ(srv.sent, 0);
        CHECK_STR(ls_end()->file, "T261226A.TQ8");
        book_text("LOG.STA");
        CHECK(!has("SENT"));
        CHECK_EQ(ls_view()->signed_files, 1);
        app_again();
        CHECK_EQ(ls_view()->signed_, 3);
        CHECK_EQ(ls_view()->waiting + ls_view()->doubt + ls_view()->taken, 0);
    }
    server(YES);
    CHECK_EQ(send_(), LSE_DONE);        /* the same file, no passphrase again */
    check_post("T261226A.TQ8");
    app_again();
    CHECK_EQ(ls_view()->taken, 3);

    /* no network, no such name */
    to_sign(3);
    srv.goes = TCPS_NO_NET;
    CHECK_EQ(send_(), LSE_NO_NET);
    srv.goes = TCPS_OPENING;            /* it hangs */
    CHECK_EQ(send_(), LSE_NO_NET);
    CHECK_STR(ls_end()->file, "T261226A.TQ8");
    book_text("LOG.STA");
    CHECK(!has("SENT"));
    CHECK_EQ(ls_view()->signed_files, 1);

    /* a no: its words, and nothing more without the operator */
    server(NO);
    CHECK_EQ(send_(), LSE_REFUSED);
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
        CHECK_EQ(send_(), LSE_DOUBT);
        if (i == 1)
            CHECK_STR(ls_end()->words, "HTTP/1.1 503 Busy");
        app_again();
        CHECK_EQ(ls_view()->doubt, 3);
        CHECK_EQ(ls_view()->waiting, 0);
        CHECK_EQ(ls_view()->due, 0);
        CHECK_EQ(ls_view()->later, 1);
        CHECK_EQ(send_(), LSE_DONE);
        CHECK_EQ(srv.opened, 1);
        clock_now += 3601;
        app_again();
        CHECK_EQ(ls_view()->due, 1);
        CHECK_EQ(send_(), LSE_DOUBT);
        check_post("T261226A.TQ8");     /* the same bytes */
        clock_now += 100000;
        app_again();
        CHECK_EQ(ls_view()->due, 0);
        CHECK_EQ(send_(), LSE_DONE);
        CHECK_EQ(srv.opened, 2);
        ls_run_again();
        CHECK_EQ(ls_end()->why, LSE_NONE);
        app_again();
        CHECK_EQ(ls_view()->due, 1);
        server(YES);
        CHECK_EQ(send_(), LSE_DONE);
        CHECK_EQ(ls_end()->taken, 3);
        app_again();
        CHECK_EQ(ls_view()->taken, 3);
        CHECK_EQ(ls_view()->doubt, 0);
    }

    /* the line breaks in the middle; STOP in the middle: in doubt too */
    to_sign(3);
    srv.take = 1500;
    CHECK_EQ(send_(), LSE_DOUBT);
    to_sign(3);
    srv.stop_after = 1500;
    CHECK_EQ(send_(), LSE_DOUBT);
    CHECK(srv.sent < 2300);
    /* STOP before: nothing */
    to_sign(3);
    ls_run_with(clock_now, today, 1);
    ls_run_stop();
    ls_run_send();
    CHECK_EQ(ls_end()->why, LSE_STOPPED);
    CHECK_EQ(srv.opened, 0);
    app_again();
    CHECK_EQ(ls_view()->signed_, 3);

    /* the file in doubt deleted on a computer: said, and TRY AGAIN signs anew */
    to_sign(3);
    server(0);
    CHECK_EQ(send_(), LSE_DOUBT);
    {
        uint32_t dir;

        CHECK_EQ(tq8_dir(0, &dir), 0);
        CHECK_EQ(fat_done(fat_delete(dir, "T261226A.TQ8")), 0);
    }
    clock_now += 3601;
    app_again();
    CHECK_EQ(send_(), LSE_GONE);
    CHECK_EQ(srv.opened, 1);
    look_();
    ls_run_again();
    look_();
    CHECK_EQ(ls_view()->waiting, 3);
    CHECK_EQ(ls_view()->doubt, 0);
    server(YES);
    CHECK_EQ(sign_(PHRASE), LSE_SIGNED);
    CHECK_STR(ls_end()->file, "T261226B.TQ8");  /* never a name used before */

    /* the card out before the answer is written: in doubt, not new */
    to_sign(3);
    gone_out = 1;
    CHECK_EQ(send_(), LSE_CARD);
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
    CHECK_EQ(send_(), LSE_DONE);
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
    CHECK_EQ(send_(), LSE_DOUBT);
    CHECK_EQ(ls_end()->taken, 100);
    CHECK_EQ(srv.opened, 2);
    look_();
    CHECK_EQ(ls_view()->taken, 100);
    CHECK_EQ(ls_view()->doubt, 100);
    CHECK_EQ(ls_view()->signed_, 35);
    CHECK_EQ(ls_view()->waiting, 0);
    CHECK_EQ(ls_view()->signed_files, 1);
    CHECK_EQ(send_(), LSE_DONE);
    CHECK_EQ(srv.opened, 3);
    CHECK_EQ(ls_end()->taken, 35);
    clock_now += 3601;
    app_again();
    CHECK_EQ(ls_view()->waiting, 0);
    CHECK_EQ(send_(), LSE_DONE);
    CHECK_EQ(srv.opened, 4);
    CHECK_EQ(ls_end()->taken, 100);
    app_again();
    CHECK_EQ(ls_view()->taken, 235);

    /* STOP while it signs: at once when the key is not open yet, else at the
     * next contact; no file kept to go, no key left */
    for (int at_ = 1; at_ <= 2; at_++) {
        fresh("-F 16", 16384, 235);
        ls_run_with(clock_now, today, 1);
        ls_run_pass(PHRASE);
        stop_at = at_;
        ls_run_sign();
        CHECK_EQ(ls_end()->why, LSE_STOPPED);
        CHECK(!ls_run_secret());
        /* the file that was on the card already is a signed one; no more */
        CHECK_EQ(ls_view()->signed_files, at_ - 1);
        CHECK_EQ(srv.opened, 0);
        CHECK_EQ(book_text("LOG.STA") > 0, at_ == 2);
        CHECK(!has("SENT"));
        app_again();
        CHECK_EQ(ls_view()->signed_, at_ == 2 ? 100 : 0);
        CHECK_EQ(ls_view()->waiting, at_ == 2 ? 135 : 235);
        CHECK_EQ(send_(), LSE_DONE);
        CHECK_EQ(srv.opened, at_ - 1);
    }
    /* and while the log is looked through */
    ls_run_with(clock_now, today, 1);
    stop_at = 3;
    ls_run_look();
    CHECK_EQ(ls_view()->state, LSV_STOPPED);
    CHECK_EQ(ls_view()->waiting, 0);
}

/* ---- a card that says yes to the wipe and keeps what it had: read back,
 * said, and the file not given back as if it were gone ---- */
static void kept_all_the_same(void)
{
    struct cert_io io;
    uint8_t sealed[2048];
    uint32_t n;

    fresh("-F 16", 16384, 1);
    cert_store_card_io(&io);
    deaf = 1;
    CHECK(cert_store_remove(&io, 0) != 0);
    deaf = 0;
    CHECK_EQ(cert_store_card_key(0, sealed, sizeof sealed, &n), 0);     /* listed still: it can be tried again */
    CHECK_EQ(cert_store_remove(&io, 0), 0);
    CHECK(cert_store_card_key(0, sealed, sizeof sealed, &n) != 0);
    CHECK(card_fsck());
}

/* ---- the file on the card is what was signed, or it does not go ---- */

static uint32_t tq8_at(const char *name, uint32_t *size)        /* its first sector's bytes in @image */
{
    uint32_t dir, cl;

    CHECK_EQ(tq8_dir(0, &dir), 0);
    CHECK_EQ(fat_find_in(dir, name, 0, &cl, size), 0);
    return cluster_lba(cl) * 512;
}
static int spoiled;
static void spoil(void)                 /* written and there: before the next call to the card a bit changes */
{
    uint32_t dir, cl, size;

    if (!spoiled && !tq8_dir(0, &dir) && !fat_find_in(dir, "T261226A.TQ8", 0, &cl, &size)) {
        image[cluster_lba(cl) * 512 + 100] ^= 1;
        spoiled = 1;
    }
}
static void changed(void)
{
    uint32_t at, size, dir;

    /* the card has something else than what was signed: not signed, they wait */
    fresh("-F 16", 16384, 3);
    each_card = spoil;
    CHECK_EQ(sign_(PHRASE), LSE_CARD);
    each_card = 0;
    CHECK(spoiled);
    CHECK_EQ(ls_view()->signed_files, 0);
    CHECK_EQ(book_text("LOG.STA"), -1);
    app_again();
    CHECK_EQ(ls_view()->waiting, 3);
    CHECK_EQ(sign_(PHRASE), LSE_SIGNED);

    /* two files; a bit of the first is another later: that one does not go,
     * whoever asks, the other does */
    fresh("-F 16", 16384, 2);
    CHECK_EQ(sign_(PHRASE), LSE_SIGNED);
    {
        struct sbx_logj_entry e = contact(9, 1, "Q9NEW");

        logged(&e);
        book_put("LOG.ADI", adi, adi_n);
    }
    look_();
    CHECK_EQ(sign_(PHRASE), LSE_SIGNED);
    book_text("LOG.STA");
    CHECK_EQ(times("F|T261226A.TQ8|") + times("F|T261226B.TQ8|"), 2);
    at = tq8_at("T261226A.TQ8", &size);
    CHECK(size > 64 && image[at] == 0x1f && image[at + 1] == 0x8b);
    image[at + size - 1] ^= 1;
    card_on();
    app_again();
    CHECK_EQ(file_(ls_run_one, "T261226A.TQ8"), LSE_CHANGED);
    CHECK_STR(ls_end()->file, "T261226A.TQ8");
    CHECK_EQ(srv.opened, 0);
    CHECK_EQ(send_(), LSE_CHANGED);
    CHECK_STR(ls_end()->file, "T261226A.TQ8");
    CHECK_EQ(srv.opened, 1);
    check_post("T261226B.TQ8");
    CHECK_EQ(ls_view()->signed_files, 1);
    image[at + size - 1] ^= 1;
    card_on();
    CHECK_EQ(send_(), LSE_DONE);
    check_post("T261226A.TQ8");

    /* one of another day under its name, longer; and taken off, signed anew */
    fresh("-F 16", 16384, 2);
    CHECK_EQ(sign_(PHRASE), LSE_SIGNED);
    CHECK_EQ(tq8_dir(0, &dir), 0);
    CHECK_EQ(fat_done(fat_write(dir, "T261226A.TQ8", text, 700, 0x5D97, 0)), 0);
    CHECK_EQ(send_(), LSE_CHANGED);
    CHECK_EQ(srv.opened, 0);
    CHECK_EQ(fat_done(fat_delete(dir, "T261226A.TQ8")), 0);
    CHECK_EQ(send_(), LSE_GONE);
    CHECK_EQ(file_(ls_run_anew, "T261226A.TQ8"), LSE_ANEW);
    look_();
    CHECK_EQ(ls_view()->waiting, 2);
    CHECK_EQ(sign_(PHRASE), LSE_SIGNED);
    CHECK_EQ(send_(), LSE_DONE);
    check_post("T261226B.TQ8");

    /* its sum is not in LOG.STA (another program's work): not sent */
    fresh("-F 16", 16384, 2);
    CHECK_EQ(sign_(PHRASE), LSE_SIGNED);
    {
        int n = book_text("LOG.STA");
        char *f = strstr((char *)text, "F|T2"), *e = f ? strchr(f, '\n') + 1 : 0;

        CHECK(f != 0);
        if (f) {
            memmove(f, e, (size_t)((char *)text + n - e) + 1);
            n -= (int)(e - f);
        }
        CHECK_EQ(sdp_write_dir(SDP_BOOK, 0x5D97, 0, &dir), 0);
        CHECK_EQ(fat_done(fat_write(dir, "LOG.STA", text, (uint32_t)n, 0x5D97, 0)), 0);
    }
    app_again();
    CHECK_EQ(ls_view()->signed_files, 1);
    CHECK_EQ(send_(), LSE_CHANGED);
    CHECK_EQ(srv.opened, 0);
}

/* only a page with "200" is an answer */
static void status_line(void)
{
    static const char page[] = "<HTML><!-- .UPL. accepted -->\r\n<!-- .UPLMESSAGE. File queued -->\r\n</HTML>\r\n";
    static const char *const first[] = { "HTTP/1.1 500 Error", "HTTP/1.1 403 Forbidden", "HTTP/1.0 302 Found",
                                         "HTTP/1.1 2000 OK", "HTTP/1.1 20", "HTTP/2 200 OK", "FTP/1.1 200 OK", "" };
    static char b[400];

    for (unsigned i = 0; i < sizeof first / sizeof first[0]; i++)
        for (int yes = 0; yes < 2; yes++) {
            to_sign(2);
            snprintf(b, sizeof b, "%s\r\nContent-Type: text/html\r\n\r\n%s", first[i],
                     yes ? page : "<HTML><!-- .UPL. rejected -->\r\n<!-- .UPLMESSAGE. no -->\r\n</HTML>\r\n");
            srv.answer = b;
            CHECK_EQ(send_(), LSE_DOUBT);
            app_again();
            CHECK_EQ(ls_view()->doubt, 2);
            CHECK_EQ(ls_view()->taken + ls_view()->refused + ls_view()->waiting, 0);
        }
    to_sign(2);
    snprintf(b, sizeof b, "HTTP/1.0 200 OK\r\n\r\n%s", page);
    srv.answer = b;
    CHECK_EQ(send_(), LSE_DONE);
}

/* the link says it is open, the module has not checked it: asked twice */
static void slack(void)
{
    to_sign(2);
    srv.checked = 0;
    srv.slack = 1;
    CHECK_EQ(send_(), LSE_NOT_CHECKED);
    CHECK_EQ(srv.sent, 0);
    book_text("LOG.STA");
    CHECK(!has("SENT"));
    ls_run_with(NOW, today, 1);
    ls_run_link();
    CHECK_EQ(ls_end()->why, LSE_NO_LINK);
}

/* the passphrase goes as soon as it has opened the key: at every call to
 * the card after that it is nowhere */
static int left_in(const uint8_t *b, size_t n, const void *w, size_t k);
static int looked, seen_;
static void no_pass(void)
{
    if (phase == LSP_SIGN) {
        looked++;
        seen_ += secret.pass[0] != 0 || left_in((uint8_t *)span, sizeof span, PHRASE, 12);
    }
}
static void pass_gone(void)
{
    fresh("-F 16", 16384, 3);
    looked = seen_ = 0;
    each_card = no_pass;
    CHECK_EQ(sign_(PHRASE), LSE_SIGNED);
    each_card = 0;
    CHECK(looked >= 2);
    CHECK_EQ(seen_, 0);
}

/* ---- a certificate whose issuer does not name the ARRL: signed to look at, never sent ---- */

static int on_the_card(const char *name);
static void test_one(void)
{
    struct sbx_logj_entry e;

    CHECK(card_make("-F 16", 16384));
    places();
    cert_load("q1abc_sha256.p12", "Q1ABC", "Home", 1);
    adi_n = 0;
    ONE(1, "Q1ONE", (void)0);
    ONE(2, "Q2TWO", e.time = 200);
    ONE(3, "Q3THR", e.time = 300);
    book_put("LOG.ADI", adi, adi_n);
    server(YES);
    app_again();
    CHECK_EQ(ls_view()->waiting, 3);
    CHECK(ls_view()->test);
    for (int i = 0; i < 2; i++) {
        CHECK_EQ(sign_(PHRASE), LSE_TEST);
        CHECK_EQ(ls_end()->signed_, 3);
        CHECK_STR(ls_end()->file, i ? "X261226B.TQ8" : "X261226A.TQ8");
        CHECK(on_the_card(ls_end()->file) && !on_the_card("T261226A.TQ8"));
        CHECK_EQ(book_text("LOG.STA"), -1);     /* in no journal: nothing that may go */
        CHECK_EQ(ls_view()->files, 0);
        CHECK_EQ(send_(), LSE_DONE);
        CHECK_EQ(file_(ls_run_one, "X261226A.TQ8"), LSE_CARD);
        app_again();
        CHECK_EQ(ls_view()->waiting, 3);
        CHECK_EQ(ls_view()->signed_ + ls_view()->files, 0);
        CHECK_EQ(send_(), LSE_DONE);
        CHECK_EQ(srv.opened, 0);
    }
    /* the real one beside it: that signs, and goes */
    cert_load("q1abc_form.p12", "Q1ABC", "Home", 1);
    look_();
    CHECK(!ls_view()->test && ls_view()->waiting == 3 && !ls_view()->others);
    CHECK_EQ(sign_(PHRASE), LSE_SIGNED);
    CHECK_EQ(send_(), LSE_DONE);
    check_post("T261226A.TQ8");
    CHECK_EQ(srv.opened, 1);

    /* a test one for another call, its contact the first in the log: the
     * real one's go first all the same */
    CHECK(card_make("-F 16", 16384));
    places();
    cert_load("q0xyz_sha256.p12", "Q0XYZ", "Home", 1);
    cert_load("q1abc_form.p12", "Q1ABC", "Home", 1);
    adi_n = 0;
    ONE(1, "Q1ONE", e.station_callsign = "Q0XYZ"; e.date = 20050607);
    ONE(2, "Q2TWO", (void)0);
    ONE(3, "Q3THR", e.station_callsign = "Q0XYZ"; e.date = 20050608);
    book_put("LOG.ADI", adi, adi_n);
    server(YES);
    app_again();
    CHECK(!ls_view()->test);
    CHECK_STR(ls_view()->call, "Q1ABC");
    CHECK_EQ(ls_view()->waiting, 3);
    CHECK_EQ(ls_view()->others, 2);
    CHECK_EQ(sign_(PHRASE), LSE_SIGNED);
    CHECK_EQ(ls_end()->signed_, 1);
    app_again();
    CHECK(ls_view()->test);
    CHECK_EQ(ls_view()->waiting, 2);
    CHECK_EQ(send_(), LSE_DONE);
    check_post("T261226A.TQ8");
    CHECK(strstr(plain, "Q2TWO") && !strstr(plain, "Q1ONE"));
    CHECK(card_fsck());
}

/* Cn.CRT is only a text on the card. One that says of a test certificate what
 * Cn.DER does not (its line changed, the texts of two exchanged) makes no
 * file, and a file that was signed under a test certificate does not go,
 * whatever the card says of it now */
static uint32_t crt_text(int slot, char *out, uint32_t cap)
{
    struct cert_io io;
    uint32_t n = 0;

    cert_store_card_io(&io);
    CHECK_EQ(io.read_crt(io.ctx, slot, (uint8_t *)out, cap - 1, &n), CERT_IO_OK);
    out[n] = 0;
    return n;
}
static void crt_put(int slot, const char *t, uint32_t n)
{
    struct cert_io io;

    cert_store_card_io(&io);
    CHECK_EQ(io.put(io.ctx, slot, CERT_WHICH_CRT, (const uint8_t *)t, n), 0);
}
static void crt_says(int slot, const char *line, const char *by)
{
    static char t[1024];
    char *p;
    uint32_t n = crt_text(slot, t, sizeof t);

    CHECK((p = strstr(t, line)) != 0);
    if (!p)
        return;
    memmove(p + strlen(by), p + strlen(line), strlen(p + strlen(line)) + 1);
    memcpy(p, by, strlen(by));
    crt_put(slot, t, n + (uint32_t)strlen(by) - (uint32_t)strlen(line));
}
static void three(void)
{
    struct sbx_logj_entry e;

    places();
    adi_n = 0;
    ONE(1, "Q1ONE", (void)0);
    ONE(2, "Q2TWO", e.time = 200);
    ONE(3, "Q3THR", e.time = 300);
    book_put("LOG.ADI", adi, adi_n);
    server(YES);
}
static void nothing_goes(void)
{
    app_again();
    CHECK_EQ(ls_view()->waiting, 0);
    CHECK_EQ(why_of("Q1ONE"), LSH_NO_CERT);
    sign_(PHRASE);
    CHECK(!on_the_card("T261226A.TQ8") && !on_the_card("X261226A.TQ8"));
    CHECK_EQ(send_(), LSE_DONE);
    CHECK_EQ(srv.opened, 0);
}
static int test_slot, on_way;
static void now_real(void)              /* while it is signed: before the certificate is read once more */
{
    if (!on_way++)
        crt_says(test_slot, "ARRL 0", "ARRL 1");
}
static void test_never_goes(void)
{
    static char a[1024], b[1024];
    uint32_t an, bn;
    int real, test;

    /* its line changed: "the ARRL's" */
    CHECK(card_make("-F 16", 16384));
    test = cert_load("q1abc_sha256.p12", "Q1ABC", "Home", 1);
    three();
    crt_says(test, "ARRL 0", "ARRL 1");
    nothing_goes();
    crt_says(test, "ARRL 1", "ARRL 0");
    app_again();
    CHECK(ls_view()->test && ls_view()->waiting == 3);
    /* the same with the call, the entity */
    crt_says(test, "CALL Q1ABC", "CALL Q1ABD");
    nothing_goes();
    crt_says(test, "CALL Q1ABD", "CALL Q1ABC");
    crt_says(test, "DXCC 291", "DXCC 110");
    nothing_goes();
    crt_says(test, "DXCC 110", "DXCC 291");
    /* changed after the look, before the key is opened: what was looked at counts,
     * and it is a test one */
    app_again();
    test_slot = test;
    on_way = 0;
    each_card = now_real;
    CHECK_EQ(sign_(PHRASE), LSE_TEST);
    each_card = 0;
    CHECK(!on_the_card("T261226A.TQ8"));
    crt_says(test, "ARRL 1", "ARRL 0");

    /* the texts of a real one and a test one exchanged */
    CHECK(card_make("-F 16", 16384));
    test = cert_load("q1abc_sha256.p12", "Q1ABC", "Home", 1);
    real = cert_load("q1abc_form.p12", "Q1ABC", "Home", 1);
    CHECK(real != test);
    three();
    an = crt_text(real, a, sizeof a);
    bn = crt_text(test, b, sizeof b);
    crt_put(real, b, bn);
    crt_put(test, a, an);
    nothing_goes();
    crt_put(real, a, an);
    crt_put(test, b, bn);
    app_again();
    CHECK(!ls_view()->test && ls_view()->waiting == 3);
    /* and only the certificate itself put into the real one's place between
     * the look and the signing */
    {
        struct cert_io io;
        static uint8_t d[CERT_DER_MAX];
        uint32_t dn;

        cert_store_card_io(&io);
        CHECK_EQ(cert_store_read_der(&io, test, d, sizeof d, &dn), CERT_IO_OK);
        CHECK_EQ(io.put(io.ctx, real, CERT_WHICH_CER, d, dn), 0);
        CHECK_EQ(sign_(PHRASE), LSE_KEY);
        CHECK(!on_the_card("T261226A.TQ8"));
        CHECK_EQ(send_(), LSE_DONE);
        CHECK_EQ(srv.opened, 0);
    }

    /* a file signed under a test one is in LOG.STA as one to send (an earlier
     * ShackBox's, or a line written there): it does not go, by no key; the
     * next one does */
    CHECK(card_make("-F 16", 16384));
    cert_load("q1abc_sha256.p12", "Q1ABC", "Home", 1);
    three();
    app_again();
    CHECK_EQ(sign_(PHRASE), LSE_TEST);
    CHECK_STR(ls_end()->file, "X261226A.TQ8");
    {
        static uint8_t f[TQ8_MAX + 512] __attribute__((aligned(4)));
        struct out o = { .name = "T261226A.TQ8", .n = 1, .of = { { m.row[0].id, m.row[0].sum, m.row[0].rev } } };
        uint32_t dir, cl, size;

        CHECK_EQ(tq8_dir(0, &dir), 0);
        CHECK_EQ(fat_find_in(dir, "X261226A.TQ8", 0, &cl, &size), 0);
        CHECK_EQ(fat_load(cl, size, f, sizeof f), 0);
        CHECK_EQ(fat_done(fat_write(dir, "T261226A.TQ8", f, size, 0x5D97, 0)), 0);
        sha256(f, size, o.hash);
        CHECK_EQ(signed_down(&o), 0);
    }
    cert_load("q1abc_form.p12", "Q1ABC", "Home", 1);
    app_again();
    CHECK_EQ(ls_view()->signed_files, 1);
    CHECK_EQ(file_(ls_run_one, "T261226A.TQ8"), LSE_TEST_FILE);
    CHECK_STR(ls_end()->file, "T261226A.TQ8");
    CHECK_EQ(srv.opened, 0);
    look_();
    CHECK_EQ(sign_(PHRASE), LSE_SIGNED);
    CHECK_EQ(send_(), LSE_TEST_FILE);
    CHECK_STR(ls_end()->file, "T261226A.TQ8");
    CHECK_EQ(srv.opened, 1);
    check_post("T261226B.TQ8");
    CHECK_EQ(ls_view()->signed_files, 1);
    CHECK(card_fsck());
}

/* ---- a power cut at every write, from the signing to the answer ---- */

/* every contact as LOG.STA has it, against what the server saw */
static void cuts(const char *type, int kb)
{
    int total, seen[4] = { 0, 0, 0, 0 };

    fresh(type, kb, 2);
    memcpy(kept, image, (size_t)image_size);
    writes = 0;
    CHECK_EQ(sign_(PHRASE), LSE_SIGNED);
    CHECK_EQ(send_(), LSE_DONE);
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
            send_();
        sent = srv.sent != 0;
        card_on();                      /* the radio on again */
        clock_now += 3601;
        app_again();
        CHECK_EQ(ls_view()->state, LSV_READY);
        CHECK_EQ(ls_view()->waiting + ls_view()->signed_ + ls_view()->doubt + ls_view()->taken, 2);
        if (sent) {
            /* something went out: it is known, never taken for new */
            CHECK_EQ(ls_view()->waiting + ls_view()->signed_, 0);
            seen[ls_view()->taken == 2 ? 2 : 1]++;
            if (ls_view()->doubt) {
                static uint8_t first[8000];
                int n = srv.sent;

                CHECK(n < (int)sizeof first);
                memcpy(first, srv.got, (size_t)n);
                CHECK_EQ(ls_view()->doubt, 2);
                CHECK_EQ(send_(), LSE_DONE);   /* the same file, not a second one */
                CHECK_EQ(srv.opened, 2);
                CHECK_EQ(srv.sent, n);
            }
        } else {
            CHECK_EQ(ls_view()->taken, 0);
            seen[0]++;
            if (ls_view()->waiting) {
                CHECK_EQ(sign_(PHRASE), LSE_SIGNED);
                CHECK_EQ(send_(), LSE_DONE);
            } else {                    /* signed, or SENT written and no byte gone: that file goes, unasked for a passphrase */
                seen[3] += ls_view()->signed_ == 2;
                CHECK_EQ(send_(), LSE_DONE);
            }
        }
        app_again();
        CHECK_EQ(ls_view()->taken, 2);
        CHECK_EQ(send_(), LSE_DONE);
        CHECK(srv.opened <= 2);
        clock_now = NOW;
    }
    CHECK(seen[0] && seen[1] && seen[3]);
}

/* ---- the signed file on the card: sent later, uploaded by hand, gone ---- */

static void drop(const char *name)
{
    uint32_t dir;

    CHECK_EQ(tq8_dir(0, &dir), 0);
    CHECK_EQ(fat_done(fat_delete(dir, name)), 0);
}

static int on_the_card(const char *name)
{
    uint32_t dir, cl, size;

    return !tq8_dir(0, &dir) && !fat_find_in(dir, name, 0, &cl, &size);
}

static void by_hand(void)
{
    struct sbx_logj_entry e;

    /* signed, the power off, on again: they do not wait, and are not signed
     * again; a new contact gets a file of its own */
    to_sign(3);
    CHECK_EQ(sign_(PHRASE), LSE_KEY);           /* again, the log not looked at since: no second file */
    CHECK(!on_the_card("T261226B.TQ8"));
    app_again();
    CHECK_EQ(ls_view()->signed_, 3);
    CHECK_EQ(ls_view()->waiting, 0);
    CHECK_EQ(ls_view()->files, 1);
    CHECK_STR(ls_view()->file[0].name, "T261226A.TQ8");
    CHECK_EQ(ls_view()->file[0].n, 3);
    CHECK(!ls_view()->file[0].sent && !ls_view()->file[0].gone);
    CHECK_EQ(sign_(PHRASE), LSE_KEY);           /* nothing waits: no file */
    CHECK(!on_the_card("T261226B.TQ8"));
    ls_run_again();                             /* TRY AGAIN of the refused does not touch it */
    app_again();
    CHECK_EQ(ls_view()->signed_, 3);
    ONE(4, "Q4NEW", (void)0);
    e = contact(1, 2, "Q1XXX");                 /* and one of them edited meanwhile: not yet */
    logged(&e);
    book_put("LOG.ADI", adi, adi_n);
    look_();
    CHECK_EQ(ls_view()->signed_, 3);
    CHECK_EQ(ls_view()->waiting, 1);
    CHECK_EQ(sign_(PHRASE), LSE_SIGNED);
    CHECK_STR(ls_end()->file, "T261226B.TQ8");
    CHECK_EQ(ls_end()->signed_, 1);

    /* the first uploaded by hand: SENT for the rest of the radio, never sent
     * or signed again, and counted once; the second goes by itself */
    srv.opened = 0;
    CHECK_EQ(file_(ls_run_mark, "T261226A.TQ8"), LSE_MARKED);
    CHECK_EQ(srv.opened, 0);
    CHECK_EQ(file_(ls_run_mark, "T261226A.TQ8"), LSE_CARD);     /* it is settled */
    CHECK_EQ(file_(ls_run_one, "T261226A.TQ8"), LSE_CARD);
    CHECK_EQ(file_(ls_run_mark, "T261226Z.TQ8"), LSE_CARD);     /* and that is none */
    CHECK_EQ(srv.opened, 0);
    app_again();
    CHECK_EQ(ls_view()->byhand, 2);
    CHECK_EQ(ls_view()->waiting, 1);            /* the edit: LoTW does not have it like that */
    CHECK_EQ(ls_view()->signed_, 1);
    CHECK_EQ(ls_view()->files, 1);
    CHECK_EQ(ls_view()->doubt + ls_view()->taken + ls_view()->due + ls_view()->later, 0);
    clock_now += 400000;
    CHECK_EQ(send_(), LSE_DONE);
    CHECK_EQ(srv.opened, 1);
    check_post("T261226B.TQ8");
    CHECK(strstr(plain, "Q4NEW") && !strstr(plain, "Q2AAC"));
    book_text("LOG.STA");
    CHECK_EQ(times("|LOTW|BYHAND|"), 3);
    CHECK_EQ(times("B|T261226A.TQ8|BYHAND|20261226|180000|0|*"), 1);
    app_again();
    CHECK_EQ(ls_view()->byhand, 2);
    CHECK_EQ(ls_view()->taken, 1);
    CHECK_EQ(ls_view()->waiting, 1);
    CHECK(card_fsck());

    /* one in doubt may be marked too; or go now, as the operator says */
    for (int i = 0; i < 2; i++) {
        to_sign(3);
        server(0);
        CHECK_EQ(send_(), LSE_DOUBT);
        CHECK_STR(ls_end()->file, "");          /* it went: nothing to upload by hand is said */
        app_again();
        CHECK_EQ(ls_view()->files, 1);
        CHECK(ls_view()->file[0].sent);
        CHECK_EQ(ls_view()->file[0].n, 3);
        server(YES);
        CHECK_EQ(file_(i ? ls_run_one : ls_run_mark, "T261226A.TQ8"), i ? LSE_DONE : LSE_MARKED);
        app_again();
        CHECK_EQ(srv.opened, i);
        CHECK_EQ(i ? ls_view()->taken : ls_view()->byhand, 3);
        CHECK_EQ(ls_view()->files + ls_view()->waiting + ls_view()->doubt, 0);
    }

    /* moved to a PC: said, the others go all the same, and only the operator
     * says which it was: uploaded, or to be signed again */
    for (int i = 0; i < 2; i++) {
        fresh("-F 16", 16384, 105);
        CHECK_EQ(sign_(PHRASE), LSE_SIGNED);
        CHECK_EQ(ls_end()->files, 2);
        CHECK_EQ(file_(ls_run_anew, "T261226A.TQ8"), LSE_CARD);         /* it is there: never */
        drop("T261226A.TQ8");
        app_again();
        CHECK(ls_view()->file[0].gone && !ls_view()->file[1].gone);
        CHECK_EQ(send_(), LSE_GONE);
        CHECK_STR(ls_end()->file, "T261226A.TQ8");
        CHECK_EQ(ls_end()->taken, 5);
        ls_run_again();
        app_again();
        CHECK_EQ(ls_view()->signed_, 100);
        CHECK_EQ(ls_view()->waiting, 0);
        CHECK_EQ(file_(i ? ls_run_anew : ls_run_mark, "T261226A.TQ8"), i ? LSE_ANEW : LSE_MARKED);
        app_again();
        CHECK_EQ(ls_view()->waiting, i ? 100 : 0);
        CHECK_EQ(ls_view()->byhand, i ? 0 : 100);
        CHECK_EQ(ls_view()->files, 0);
        if (i) {
            CHECK_EQ(sign_(PHRASE), LSE_SIGNED);
            CHECK_STR(ls_end()->file, "T261226C.TQ8");
        }
    }

    /* no clock: it is marked all the same */
    to_sign(1);
    clock_now = 0;
    CHECK_EQ(file_(ls_run_mark, "T261226A.TQ8"), LSE_MARKED);
    app_again();
    CHECK_EQ(ls_view()->byhand, 1);
    clock_now = NOW;

    /* as many files as are kept in mind, and no more: none forgotten */
    fresh("-F 16", 16384, 1);
    for (int i = 0; i < LS_FILES; i++) {
        if (i) {
            ONE((uint32_t)i + 1, "Q2MORE", (void)0);
            book_put("LOG.ADI", adi, adi_n);
        }
        look_();
        CHECK_EQ(sign_(PHRASE), LSE_SIGNED);
    }
    ONE(LS_FILES + 1, "Q3LAST", (void)0);
    book_put("LOG.ADI", adi, adi_n);
    app_again();
    CHECK_EQ(ls_view()->files, LS_FILES);
    CHECK_EQ(ls_view()->signed_, LS_FILES);
    CHECK_EQ(sign_(PHRASE), LSE_FULL);
    CHECK_EQ(file_(ls_run_mark, ls_view()->file[7].name), LSE_MARKED);
    CHECK_EQ(sign_(PHRASE), LSE_SIGNED);
    app_again();
    CHECK_EQ(ls_view()->files, LS_FILES);
    CHECK_EQ(ls_view()->signed_, LS_FILES);
    CHECK_EQ(ls_view()->byhand, 1);
    server(YES);
    CHECK_EQ(send_(), LSE_DONE);
    CHECK_EQ(ls_end()->taken, LS_FILES);
}

/* a cut at every write of signing to the card, and of the mark: the contacts
 * wait or are signed; signed or marked; all of a file alike, never both */
static void cuts_by_hand(const char *type, int kb)
{
    static uint8_t signed_card[64 << 20];
    int total, seen[4] = { 0, 0, 0, 0 };

    fresh(type, kb, 3);
    CHECK((size_t)image_size <= sizeof signed_card);
    for (int phase_ = 0; phase_ < 2; phase_++) {
        memcpy(phase_ ? signed_card : kept, image, (size_t)image_size);
        writes = 0;
        CHECK_EQ(phase_ ? file_(ls_run_mark, "T261226A.TQ8") : sign_(PHRASE), phase_ ? LSE_MARKED : LSE_SIGNED);
        total = writes;
        CHECK(total >= 2);              /* the lines, and then the file's size */
        for (int c = 0; c < total; c++) {
            const struct ls_view *v = ls_view();

            memcpy(image, phase_ ? signed_card : kept, (size_t)image_size);
            card_on();
            app_again();
            writes = 0;
            cut_at = c;
            if (phase_)
                file_(ls_run_mark, "T261226A.TQ8");
            else
                sign_(PHRASE);
            card_on();
            app_again();
            CHECK_EQ(v->state, LSV_READY);
            CHECK_EQ(v->waiting + v->signed_ + v->byhand, 3);
            CHECK((v->waiting == 3) + (v->signed_ == 3) + (v->byhand == 3) == 1);
            CHECK_EQ(v->files, v->signed_ == 3);
            CHECK(!phase_ || !v->waiting);
            seen[v->waiting ? 0 : v->signed_ ? 1 + phase_ : 3]++;
            if (v->waiting) {
                CHECK_EQ(sign_(PHRASE), LSE_SIGNED);
                app_again();
                CHECK_EQ(v->signed_, 3);
            }
        }
        memcpy(image, kept, (size_t)image_size);
        card_on();
        app_again();
        CHECK_EQ(sign_(PHRASE), LSE_SIGNED);
    }
    CHECK(seen[0] && seen[2]);
    CHECK_EQ(srv.opened, 0);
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
    CHECK(sbx_tq8_open_seal(sealed, (int)n, (const uint8_t *)PHRASE, sizeof PHRASE - 1, key_seen, sizeof key_seen, 0, 0) > 400);
    CHECK_EQ(sign_(PHRASE), LSE_SIGNED);
    srv.on_byte = at_first_byte;
    CHECK_EQ(send_(), LSE_DONE);
    CHECK(wire_n > 20000);
    CHECK(!left_in(wire, wire_n, PHRASE, 12));
    CHECK(!left_in(wire, wire_n, key_seen + 220, 24));
    CHECK(!left_in(image, (size_t)image_size, PHRASE, 12));
    CHECK(!left_in(image, (size_t)image_size, key_seen + 220, 24));
    memset(key_seen, 0, sizeof key_seen);
}

/* CHECK LINK: the server asked for as SEND asks, never a byte written, no
 * file, no log line of a contact, the switches as they are (OFF) */
static void link_(void)
{
    ls_run_with(clock_now, today, 0);   /* the switches OFF */
    ls_run_link();
}
static void check_link(void)
{
    static const struct { int goes, err, why; } no_[] = {
        { TCPS_NOT_VERIFIED, -453, LSL_ROOT }, { TCPS_NOT_VERIFIED, -454, LSL_FILE },
        { TCPS_NOT_VERIFIED, -468, LSL_LIST }, { TCPS_NOT_VERIFIED, -461, LSL_DATE },
        { TCPS_NOT_VERIFIED, -467, LSL_REVOKED }, { TCPS_NOT_VERIFIED, -9999, LSL_TLS },
        /* the module closed these itself: still the certificate's fault */
        { TCPS_REFUSED, -688, LSL_SIGNER }, { TCPS_REFUSED, -722, LSL_NAME }, { TCPS_REFUSED, -462, LSL_TLS },
        { TCPS_REFUSED, -111, LSL_REFUSED }, { TCPS_NO_NET, 0, LSL_NET }, { TCPS_NO_HOST, -161, LSL_HOST },
        { TCPS_TIMEOUT, 0, LSL_LATE },
    };
    static const char catalog[] = "our root certificate is not in the module's own list of known roots (its catalog) (module error -468)";
    int opened, stop0;

    fresh("-F 16", 16384, 2);
    CHECK_EQ(sign_(PHRASE), LSE_SIGNED);
    memset(&mod, 0, sizeof mod);
    opened = srv.opened;
    srv.on_byte = 0;
    link_();
    CHECK_EQ(ls_end()->why, LSE_LINK);
    CHECK_EQ(ls_end()->link.roots, LSR_OFF);
    CHECK_EQ(ls_end()->link.ours, 0);
    CHECK_STR(srv.host, "lotw.arrl.org");
    CHECK_EQ(srv.port, 443);
    CHECK_EQ(srv.secure, TCP_STREAM_TLS);
    CHECK_EQ(srv.sent, 0);
    CHECK(!srv.open);
    CHECK_EQ(srv.opened, opened + 1);
    CHECK(strstr(ls_run_link_line(), "YES") && strstr(ls_run_link_line(), "by the module alone"));
    mod.ca = "shackbox_go_daddy_root_g2.der";
    mod.roots.on = mod.roots.there = 1;
    link_();
    CHECK_EQ(ls_end()->why, LSE_LINK);
    CHECK_EQ(ls_end()->link.ours, 1);
    CHECK_EQ(ls_end()->link.roots, LSR_THERE);
    CHECK(strstr(ls_run_link_line(), "by our root certificate") != 0);
    CHECK_EQ(srv.sent, 0);
    for (unsigned i = 0; i < sizeof no_ / sizeof no_[0]; i++) {
        srv.goes = no_[i].goes;
        srv.checked = 0;
        mod.err = no_[i].err;
        link_();
        CHECK_EQ(ls_end()->why, LSE_NO_LINK);
        CHECK_EQ(ls_end()->link.why, no_[i].why);
        CHECK_EQ(ls_end()->link.err, no_[i].err);
        CHECK_EQ(srv.sent, 0);
        CHECK(!srv.open);
        CHECK(!strncmp(ls_run_link_line(), "NO, ", 4) && !strstr(ls_run_link_line(), "YES"));
        if (no_[i].err == -468)
            CHECK(strstr(ls_run_link_line(), catalog) != 0);
        /* SEND: the same words, and a certificate's fault is never "no net" */
        stop0 = srv.opened;
        CHECK_EQ(send_(), no_[i].why >= LSL_ROOT ? LSE_NOT_CHECKED : LSE_NO_NET);
        CHECK(srv.opened > stop0);
        CHECK_EQ(ls_end()->link.why, no_[i].why);
        CHECK_EQ(srv.sent, 0);
    }
    /* the row ON and the module did not take them */
    srv.goes = TCPS_NOT_VERIFIED;
    mod.err = -453;
    mod.ca = 0;
    mod.roots.there = 0;
    mod.roots.err = -10322;
    link_();
    CHECK_EQ(ls_end()->link.roots, LSR_NOT);
    CHECK_EQ(ls_end()->link.roots_err, -10322);
    /* open and said to be unchecked: NO as well */
    srv.goes = TCPS_OPEN;
    link_();
    CHECK_EQ(ls_end()->why, LSE_NO_LINK);
    CHECK_EQ(srv.sent, 0);
    memset(&mod, 0, sizeof mod);
    srv.checked = 1;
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
    stopped_opening();
    wrong();
    changed();
    status_line();
    slack();
    pass_gone();
    kept_all_the_same();
    test_one();
    test_never_goes();
    many();
    cuts("-F 16", 16384);
    cuts("-F 32 -s 1", 40960);
    by_hand();
    cuts_by_hand("-F 16", 16384);
    cuts_by_hand("-F 32 -s 1", 40960);
    secrets();
    check_link();
    return check_done("test_logsend_run");
}
#endif
