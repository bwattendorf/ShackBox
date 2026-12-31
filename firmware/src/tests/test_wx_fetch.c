/* apps/weather/wx_fetch.c, the WEATHER page's fetch, against a fake Wi-Fi stream
 * (tcp_stream.h) and a fake weather library (shackbox_weather.h's fetch
 * calls): nothing starts unless allowed; the library's request goes out
 * whole on a TLS connection to its host on 443; every byte of the answer
 * reaches the library and the end is told; a connection the module could
 * not verify sends nothing; redirects follow (3 at most); time-outs while
 * opening and while quiet; the page closing mid-answer; the one connection
 * busy; the answer buffer always back on the heap. Added 2026-12-23: the
 * page only said what it "would fetch". */
#include <stdio.h>
#include <stdlib.h>
#include "rtos.h"
#include "host.h"
#include "../apps/weather/wx_fetch.c"

/* ------------------------------------------------------------ the fake stream */
static struct {
    int open_ok, opens, closes, secure;
    int refuse_idle;                    /* refuse this many opens though idle (rings still held) */
    uint16_t port;
    char host[64];
    enum tcp_stream_state state;
    int late;                           /* bytes of the answer that come between a read and the state */
    int checked;
    uint8_t sent[1024];
    int sent_n, write_room;
    const uint8_t *answer;
    int answer_n, answer_at, piece;
} net;

int tcp_stream_open(const char *h, uint16_t p, int sec, uint32_t utc)
{
    (void)utc;
    net.opens++;
    if (!net.open_ok)
        return -1;
    if (net.refuse_idle > 0) {          /* the Wi-Fi task not done with the last link */
        net.refuse_idle--;
        net.state = TCPS_IDLE;
        return -1;
    }
    snprintf(net.host, sizeof net.host, "%s", h);
    net.port = p;
    net.secure = sec;
    net.state = TCPS_OPENING;
    net.answer_at = 0;
    return 0;
}

int tcp_stream_checked(void)
{
    return net.state == TCPS_OPEN && net.checked;
}

enum tcp_stream_state tcp_stream_state(int *err)
{
    if (err)
        *err = 0;
    return net.state;
}

int tcp_stream_write(const uint8_t *d, int n)
{
    if (net.state != TCPS_OPEN)
        return 0;
    if (n > net.write_room)
        n = net.write_room;
    if (net.sent_n + n > (int)sizeof net.sent)
        n = (int)sizeof net.sent - net.sent_n;
    memcpy(net.sent + net.sent_n, d, (size_t)n);
    net.sent_n += n;
    return n;
}

int tcp_stream_read(uint8_t *out, int cap)
{
    int n = net.answer_n - net.answer_at;

    if (n > net.piece)
        n = net.piece;
    if (n > cap)
        n = cap;
    if (n <= 0) {
        if (net.late) {                 /* right after this empty read: the last bytes, and the close */
            net.answer_n += net.late;
            net.late = 0;
            net.state = TCPS_CLOSED;
        }
        return 0;
    }
    memcpy(out, net.answer + net.answer_at, (size_t)n);
    net.answer_at += n;
    return n;
}


void tcp_stream_close(void)
{
    net.closes++;
    net.state = TCPS_IDLE;
}

/* ------------------------------------------------------------ the fake library */
#define REQ "GET /points/41.0,-71.0 HTTP/1.1\r\nHost: api.weather.gov\r\nUser-Agent: ShackBox\r\n\r\n"
static struct {
    int next_res, nexts, requests, feeds, finishes, last_how, redirects_left, feed_done_at;
    uint32_t fed;
    int finish_result;
} lib;

int sbx_wx_next_in(void *w, uint32_t now, int page_open, char *url, uint32_t len)
{
    (void)w, (void)now, (void)page_open;
    lib.nexts++;
    snprintf(url, len, "https://api.weather.gov/points/41.0,-71.0");
    return lib.next_res;
}

int sbx_wx_request_in(void *w, char *host, uint32_t host_len, uint8_t *req, uint32_t req_len)
{
    (void)w;
    lib.requests++;
    snprintf(host, host_len, "api.weather.gov");
    if (req_len < sizeof REQ)
        return -1;
    memcpy(req, REQ, sizeof REQ - 1);
    return (int)sizeof REQ - 1;
}

uint32_t sbx_wx_fetch_buf_size(void)
{
    return 16384;
}

int sbx_wx_feed_in(void *w, const uint8_t *d, uint32_t len, uint8_t *buf, uint32_t buf_len)
{
    (void)w, (void)d;
    CHECK(buf != 0 && buf_len == 16384);
    lib.feeds++;
    lib.fed += len;
    return lib.feed_done_at && lib.fed >= (uint32_t)lib.feed_done_at ? SBX_WX_FEED_DONE : SBX_WX_FEED_MORE;
}

static struct sbx_wx_reply reply;     /* what sbx_wx_last_reply_in tells */

int sbx_wx_last_reply_in(void *w, struct sbx_wx_reply *out)
{
    (void)w;
    *out = reply;
    return 0;
}

const char *sbx_wx_unit_label_in(void *w, int q)
{
    (void)w, (void)q;
    return "";
}

int sbx_wx_finish_in(void *w, uint32_t now, int how, uint8_t *buf, uint32_t buf_len)
{
    (void)w, (void)now, (void)buf, (void)buf_len;
    lib.finishes++;
    lib.last_how = how;
    if (how == SBX_WX_END_NO_CONNECTION)
        return SBX_WX_DONE_NO_ANSWER;   /* as the library: nothing came, so no answer */
    if (lib.redirects_left > 0) {
        lib.redirects_left--;
        return SBX_WX_DONE_REDIRECT;
    }
    return lib.finish_result;
}

/* ------------------------------------------------------------ the checks */
static int W;                           /* the library's work: any non-null pointer */
static struct wx_fetch f;
static uint32_t ms;
static uint8_t answer[3000];

static void fresh(void)
{
    memset(&net, 0, sizeof net);
    memset(&lib, 0, sizeof lib);
    net.open_ok = 1;
    net.write_room = 1000;
    net.piece = 700;
    net.answer = answer;
    net.answer_n = (int)sizeof answer;
    lib.next_res = SBX_WX_RES_POINTS;
    lib.finish_result = SBX_WX_DONE_OK;
    for (unsigned i = 0; i < sizeof answer; i++)
        answer[i] = (uint8_t)('a' + i % 26);
    wx_fetch_init(&f);
    ms = 1000;
}

/* steps every 50 ms until the fetch is idle (or @limit steps); the number
 * of steps that said "finished" */
static int run(int limit, int may)
{
    int done = 0;

    for (int i = 0; i < limit; i++, ms += 50) {
        done += wx_fetch_step(&f, &W, 1766500000u, ms, may);
        if (net.state == TCPS_OPENING)
            net.state = TCPS_OPEN;      /* the module connects at once */
        if (net.state == TCPS_OPEN && net.answer_at >= net.answer_n && net.sent_n)
            net.state = TCPS_CLOSED;    /* the server sent all and closed */
        if (!wx_fetch_busy(&f) && i > 0)
            break;
    }
    return done;
}

static void test_not_allowed(void)
{
    fresh();
    for (int i = 0; i < 20; i++, ms += 50)
        CHECK_EQ(wx_fetch_step(&f, &W, 1766500000u, ms, 0), 0);
    CHECK_EQ(lib.nexts, 0);
    CHECK_EQ(net.opens, 0);
    CHECK_EQ(wx_fetch_step(&f, &W, 0, ms, 1), 0);       /* no time: nothing */
    CHECK_EQ(lib.nexts, 0);
    CHECK_EQ(wx_fetch_step(&f, 0, 1766500000u, ms, 1), 0);   /* no work */
    lib.next_res = 0;                   /* allowed, nothing due */
    CHECK_EQ(wx_fetch_step(&f, &W, 1766500000u, ms, 1), 0);
    CHECK_EQ(lib.nexts, 1);
    CHECK_EQ(net.opens, 0);
    CHECK(!wx_fetch_busy(&f));
    /* stepped often (the page's rate): the planner asked about once a second */
    for (int i = 0; i < 100; i++, ms += 20)
        wx_fetch_step(&f, &W, 1766500000u, ms, 1);
    CHECK(lib.nexts >= 2 && lib.nexts <= 3);
    /* every try failing at once (no network, or a server the module
       could not verify, seen on the radio 2026-12-23 every ~2 s): after a
       failure the next try waits, longer each time, up to a cap */
    fresh();
    net.open_ok = 0;
    {
        int opens[4] = { 0 };
        uint32_t t0 = ms;                       /* the first try is at once */

        for (int i = 0; i < 250; i++, ms += 20)     /* 5 s */
            wx_fetch_step(&f, &W, 1766500000u, ms, 1);
        CHECK_EQ(net.opens, 1);

        for (; ms - t0 < 10u * 60 * 1000; ms += 100) {      /* 10 min */
            int before = net.opens;

            wx_fetch_step(&f, &W, 1766500000u, ms, 1);
            if (net.opens != before && net.opens - 1 < 4)
                opens[net.opens - 1] = (int)(ms - t0);
        }
        CHECK(opens[1] >= WX_FETCH_RETRY_MS - 1000);          /* the 2nd try: after the first wait */
        CHECK(opens[2] - opens[1] >= 2 * WX_FETCH_RETRY_MS - 1000);    /* then twice as long */
        CHECK(net.opens <= 6);                                /* 10 minutes: a handful, not hundreds */
    }
    for (uint32_t t0 = ms; ms - t0 < 3u * 3600 * 1000; ms += 1000)  /* hours on: never past the cap */
        wx_fetch_step(&f, &W, 1766500000u, ms, 1);
    CHECK(f.wait_ms <= WX_FETCH_RETRY_MAX_MS);
    /* one good answer: the wait is gone */
    net.open_ok = 1;
    ms += WX_FETCH_RETRY_MAX_MS + 1000;
    CHECK_EQ(run(400, 1), 1);
    CHECK_EQ(f.last_done, SBX_WX_DONE_OK);
    CHECK_EQ(f.wait_ms, 0);
}

static void test_whole_answer(void)
{
    size_t heap0 = host_heap_used;

    fresh();
    CHECK_EQ(run(200, 1), 1);
    CHECK_EQ(net.opens, 1);
    CHECK_STR(net.host, "api.weather.gov");
    CHECK_EQ(net.port, 443);
    CHECK_EQ(net.secure, TCP_STREAM_TLS_UNCHECKED);  /* #108: until the roots are on the module */
    CHECK_EQ(net.sent_n, (int)sizeof REQ - 1);          /* the request whole, once */
    CHECK(!memcmp(net.sent, REQ, sizeof REQ - 1));
    CHECK_EQ(lib.fed, sizeof answer);                    /* every byte to the library */
    CHECK_EQ(lib.finishes, 1);
    CHECK_EQ(lib.last_how, SBX_WX_END_CLOSED);
    CHECK_EQ(f.last_done, SBX_WX_DONE_OK);
    CHECK_EQ(f.last_res, SBX_WX_RES_POINTS);
    CHECK_EQ(f.fetched, 1);
    CHECK(net.closes >= 1);
    CHECK(!wx_fetch_busy(&f));
    CHECK(f.ans == 0);
    CHECK_EQ(host_heap_used, heap0);                   /* the 16 kB back */
    /* a slow send ring: the request goes out over several steps */
    fresh();
    net.write_room = 7;
    CHECK_EQ(run(400, 1), 1);
    CHECK_EQ(net.sent_n, (int)sizeof REQ - 1);
    CHECK(!memcmp(net.sent, REQ, sizeof REQ - 1));
    /* the last bytes and the close come between a step's last read and its
     * look at the state (the Wi-Fi task runs in between): not lost */
    for (int late = 1; late < (int)sizeof answer; late += 7) {
        fresh();
        net.late = late;
        net.answer_n -= late;
        CHECK_EQ(run(200, 1), 1);
        CHECK_EQ(lib.fed, sizeof answer);
        CHECK_EQ(lib.last_how, SBX_WX_END_CLOSED);
        CHECK_EQ(net.late, 0);
    }
    /* the library has all before the server closes: closed by us */
    fresh();
    lib.feed_done_at = 1000;
    CHECK_EQ(run(200, 1), 1);
    CHECK_EQ(lib.last_how, SBX_WX_END_CLOSED);
    CHECK(lib.fed < sizeof answer);
    CHECK(net.closes >= 1);
}

/* outside the US the first answer is a 404 ("no forecast here"): not a
 * failure, so the world source is asked at the planner's own pace, not
 * after the wait that follows a failed request (#148) */
static void test_outside_no_wait(void)
{
    uint32_t t0;

    fresh();
    lib.finish_result = SBX_WX_DONE_OUTSIDE;
    CHECK_EQ(run(200, 1), 1);
    CHECK_EQ(f.last_done, SBX_WX_DONE_OUTSIDE);
    CHECK_EQ(f.fetched, 0);
    CHECK(!wx_fetch_save_due(&f, ms));  /* no forecast came: nothing to save */
    lib.next_res = SBX_WX_RES_WORLD;
    lib.finish_result = SBX_WX_DONE_OK;
    for (t0 = ms; net.opens < 2 && ms - t0 < WX_FETCH_RETRY_MS; ms += 50)
        wx_fetch_step(&f, &W, 1766500000u, ms, 1);
    CHECK_EQ(net.opens, 2);
    CHECK(ms - t0 <= 2 * WX_FETCH_ASK_MS);
}

/* Bruce 2026-12-23 (issue #108): until the root certificates are on the
 * Wi-Fi module, the weather asks for TLS that may stay unchecked, and
 * the fetch remembers whether the server was checked */
static void test_unchecked_kept(void)
{
    fresh();
    CHECK_EQ(wx_fetch_step(&f, &W, 1766500000u, ms, 1), 0);
    CHECK_EQ(net.secure, TCP_STREAM_TLS_UNCHECKED);
    CHECK_EQ(net.port, 443);
    net.state = TCPS_OPEN;
    net.checked = 0;
    ms += 50;
    wx_fetch_step(&f, &W, 1766500000u, ms, 1);
    CHECK(net.sent_n > 0);              /* the request went */
    CHECK_EQ(f.unchecked, 1);
    /* checked by the module (once it has the roots): not marked */
    fresh();
    wx_fetch_step(&f, &W, 1766500000u, ms, 1);
    net.state = TCPS_OPEN;
    net.checked = 1;
    wx_fetch_step(&f, &W, 1766500000u, ms + 50, 1);
    CHECK_EQ(f.unchecked, 0);
}

static void test_not_verified(void)
{
    fresh();
    CHECK_EQ(wx_fetch_step(&f, &W, 1766500000u, ms, 1), 0);
    CHECK_EQ(net.opens, 1);
    net.state = TCPS_NOT_VERIFIED;      /* the module could not check the server */
    ms += 50;
    CHECK_EQ(wx_fetch_step(&f, &W, 1766500000u, ms, 1), 1);
    CHECK_EQ(net.sent_n, 0);            /* nothing went out */
    CHECK_EQ(lib.last_how, SBX_WX_END_NO_CONNECTION);
    CHECK_EQ(f.last_net, TCPS_NOT_VERIFIED);
    CHECK(!wx_fetch_busy(&f));
    CHECK(f.ans == 0);
    /* no name found */
    fresh();
    wx_fetch_step(&f, &W, 1766500000u, ms, 1);
    net.state = TCPS_NO_HOST;
    CHECK_EQ(wx_fetch_step(&f, &W, 1766500000u, ms + 50, 1), 1);
    CHECK_EQ(f.last_net, TCPS_NO_HOST);
}

static void test_redirects(void)
{
    fresh();
    lib.redirects_left = 2;
    CHECK_EQ(run(400, 1), 1);
    CHECK_EQ(net.opens, 3);             /* each on a new connection */
    CHECK_EQ(lib.requests, 3);
    CHECK_EQ(f.last_done, SBX_WX_DONE_OK);
    /* never-ending redirects: 3 followed, then refused */
    fresh();
    lib.redirects_left = 100;
    CHECK_EQ(run(800, 1), 1);
    CHECK_EQ(net.opens, 1 + WX_FETCH_REDIRECTS);
    CHECK_EQ(f.last_done, SBX_WX_DONE_REFUSED);
    CHECK(f.ans == 0);
}

static void test_timeouts(void)
{
    fresh();
    wx_fetch_step(&f, &W, 1766500000u, ms, 1);   /* opening, and it stays so */
    for (int i = 0; i * 50 <= WX_FETCH_OPEN_MS + 100 && wx_fetch_busy(&f); i++, ms += 50)
        wx_fetch_step(&f, &W, 1766500000u, ms, 1);
    CHECK(!wx_fetch_busy(&f));
    CHECK_EQ(lib.last_how, SBX_WX_END_TIMEOUT);
    CHECK_EQ(f.last_net, TCPS_TIMEOUT);
    CHECK(net.closes >= 1);
    /* open, the request sent, then nothing comes */
    fresh();
    net.answer_n = 0;
    wx_fetch_step(&f, &W, 1766500000u, ms, 1);
    net.state = TCPS_OPEN;
    for (int i = 0; i * 50 <= WX_FETCH_QUIET_MS + 200 && wx_fetch_busy(&f); i++, ms += 50)
        wx_fetch_step(&f, &W, 1766500000u, ms, 1);
    CHECK(!wx_fetch_busy(&f));
    CHECK_EQ(lib.last_how, SBX_WX_END_TIMEOUT);
    /* the connection breaks mid-answer */
    fresh();
    net.piece = 100;
    wx_fetch_step(&f, &W, 1766500000u, ms, 1);
    net.state = TCPS_OPEN;
    for (int i = 0; i < 4; i++, ms += 50)
        wx_fetch_step(&f, &W, 1766500000u, ms, 1);
    net.state = TCPS_BROKEN;
    net.answer_n = net.answer_at;       /* no more bytes */
    CHECK_EQ(wx_fetch_step(&f, &W, 1766500000u, ms, 1), 1);
    CHECK_EQ(lib.last_how, SBX_WX_END_RESET);
    CHECK_EQ(f.last_net, TCPS_BROKEN);
}

static void test_page_closes(void)
{
    size_t heap0 = host_heap_used;

    fresh();
    net.piece = 100;
    wx_fetch_step(&f, &W, 1766500000u, ms, 1);
    net.state = TCPS_OPEN;
    for (int i = 0; i < 4; i++, ms += 50)
        wx_fetch_step(&f, &W, 1766500000u, ms, 1);
    CHECK(wx_fetch_busy(&f));
    lib.redirects_left = 5;             /* even a library that asks again: not now */
    wx_fetch_stop(&f, &W);
    CHECK(!wx_fetch_busy(&f));
    CHECK_EQ(lib.last_how, SBX_WX_END_RESET);
    CHECK_EQ(net.state, TCPS_IDLE);     /* closed */
    CHECK_EQ(net.opens, 1);
    CHECK(f.ans == 0);
    CHECK_EQ(host_heap_used, heap0);
    wx_fetch_stop(&f, &W);              /* again: nothing */
    /* the one connection held by another page's work (Winlink's list) */
    fresh();
    net.open_ok = 0;
    net.state = TCPS_OPEN;
    CHECK_EQ(wx_fetch_step(&f, &W, 1766500000u, ms, 1), 1);
    CHECK_EQ(lib.last_how, SBX_WX_END_NO_CONNECTION);
    CHECK_EQ(f.last_net, TCPS_NO_SOCKET);
    CHECK_EQ(net.closes, 0);            /* the other user's connection left alone */
    CHECK(f.ans == 0);
}

/* #103 (2026-12-23): WEATHER.BIN was never written. A good answer makes
 * the cache record due; a failure does not; at most once a minute, the
 * answers in between kept for the next save */
static void test_save_due(void)
{
    fresh();
    CHECK(!wx_fetch_save_due(&f, ms));
    lib.finish_result = SBX_WX_DONE_PARSE;      /* a failure: nothing to save */
    CHECK_EQ(run(400, 1), 1);
    CHECK(!wx_fetch_save_due(&f, ms));
    fresh();
    CHECK_EQ(run(400, 1), 1);                   /* a good answer: due at once */
    CHECK(wx_fetch_save_due(&f, ms));
    wx_fetch_saved(&f, ms);
    CHECK(!wx_fetch_save_due(&f, ms));
    {
        uint32_t t0 = ms;

        ms += 2000;                             /* another, within the minute: */
        f.asked = 0;
        CHECK_EQ(run(400, 1), 1);
        CHECK_EQ(f.last_done, SBX_WX_DONE_OK);
        CHECK(!wx_fetch_save_due(&f, ms));      /* not yet */
        CHECK(!wx_fetch_save_due(&f, t0 + WX_FETCH_SAVE_MS - 1));
        CHECK(wx_fetch_save_due(&f, t0 + WX_FETCH_SAVE_MS));    /* then, once */
        wx_fetch_saved(&f, t0 + WX_FETCH_SAVE_MS);
        CHECK(!wx_fetch_save_due(&f, t0 + 10 * WX_FETCH_SAVE_MS));  /* nothing new: never */
    }
}

/* #103 (2026-12-23): the radio showed only "the station list: the answer
 * was not readable". A refused answer is logged with its status, the
 * bytes that came, the bytes kept and the library's reason; never the
 * URL (the position); nothing for a good answer */
static void test_log_why(void)
{
    fresh();
    lib.next_res = SBX_WX_RES_STATIONS;
    lib.finish_result = SBX_WX_DONE_PARSE;
    memset(&reply, 0, sizeof reply);
    reply.res = SBX_WX_RES_STATIONS;
    reply.status = 200;
    reply.kept = 0;
    reply.done = SBX_WX_DONE_PARSE;
    snprintf(reply.why, sizeof reply.why, "Http(BadChunk)");
    host_text_clear();
    CHECK_EQ(run(400, 1), 1);
    CHECK(host_text_has("the station list not taken: HTTP 200, 3000 bytes in, 0 kept, Http(BadChunk)"));
    CHECK(!host_text_has("41.0"));      /* the URL's position: never */
    CHECK(!host_text_has("/points"));
    /* a good answer: nothing logged */
    fresh();
    host_text_clear();
    CHECK_EQ(run(400, 1), 1);
    CHECK(!host_text_has("not taken"));
    /* no connection at all: the network's own line, not this */
    fresh();
    net.open_ok = 0;
    host_text_clear();
    run(400, 1);
    CHECK(!host_text_has("not taken"));
}

/* #107 (2026-12-23 review): after a redirect the new open can be refused
 * while the Wi-Fi task still holds the closed link's rings (state idle):
 * tried again at the next steps, not "no socket" and a 30 s wait; given up
 * after WX_FETCH_REOPEN_MS */
static void test_reopen_after_redirect(void)
{
    fresh();
    lib.redirects_left = 1;
    CHECK_EQ(wx_fetch_step(&f, &W, 1766500000u, ms, 1), 0);    /* the first open */
    net.refuse_idle = 3;                /* the redirect's opens: refused 3 times */
    CHECK_EQ(run(400, 1), 1);
    CHECK_EQ(f.last_done, SBX_WX_DONE_OK);
    CHECK_EQ(net.opens, 1 + 3 + 1);
    CHECK_EQ(lib.requests, 2 + 3);      /* the redirect's request asked for again each try */
    CHECK_EQ(f.wait_ms, 0);
    /* never let go: given up after a while, as "no socket" */
    fresh();
    lib.redirects_left = 1;
    wx_fetch_step(&f, &W, 1766500000u, ms, 1);
    net.refuse_idle = 1000000;
    {
        uint32_t t0 = ms;

        CHECK_EQ(run(2000, 1), 1);
        CHECK(ms - t0 >= WX_FETCH_REOPEN_MS);
        CHECK(ms - t0 < WX_FETCH_REOPEN_MS + 2000);
    }
    CHECK_EQ(f.last_net, TCPS_NO_SOCKET);
    CHECK_EQ(lib.last_how, SBX_WX_END_NO_CONNECTION);
    CHECK(f.ans == 0);
}

/* RADAR's one GET (wx_get_*): the request whole, the body as sent whatever
 * the pieces, unchecked kept and said, and every other end with the link
 * let go: another status, chunks, too long, cut, quiet, the link busy */
static struct wx_get g;
static uint8_t room[4096];

static int get(const char *head, int body, int closes)
{
    static uint8_t all[6000];
    int n = snprintf((char *)all, sizeof all, "%s", head), e = NG_BUSY;

    for (int i = 0; i < body; i++)
        all[n + i] = (uint8_t)(i * 7);
    net.answer = all;
    net.answer_n = n + body;
    CHECK_EQ(wx_get_start(&g, "opengeo.ncep.noaa.gov", "/x?y=1", room, sizeof room, 1766500000u, ms), NG_BUSY);
    for (int i = 0; i < 3000 && e == NG_BUSY; i++, ms += 50) {
        e = wx_get_step(&g, ms);
        if (net.state == TCPS_OPENING)
            net.state = TCPS_OPEN;
        if (closes && net.sent_n && net.answer_at >= net.answer_n && net.state == TCPS_OPEN)
            net.state = TCPS_CLOSED;
    }
    CHECK_EQ(net.opens, net.closes);    /* never left open */
    return e;
}

static void test_get(void)
{
    static const int pieces[] = { 1, 7, 512, 3000 };
    const uint8_t *b;
    uint32_t len;

    for (unsigned p = 0; p < 4; p++)
        for (int checked = 0; checked < 2; checked++) {
            fresh();
            net.piece = pieces[p];
            net.write_room = 11;
            net.checked = checked;
            CHECK_EQ(get("HTTP/1.1 200 OK\r\nContent-Length: 1500\r\n\r\n", 1500, 0), NG_OK);
            CHECK(!strncmp((char *)net.sent, "GET /x?y=1 HTTP/1.1\r\nHost: opengeo.ncep.noaa.gov\r\n", 50));
            CHECK(net.sent_n > 4 && !memcmp(net.sent + net.sent_n - 4, "\r\n\r\n", 4));
            CHECK_EQ(net.secure, TCP_STREAM_TLS_UNCHECKED);
            CHECK_EQ(g.unchecked, !checked);
            b = wx_get_body(&g, &len);
            CHECK(b && len == 1500);
            for (int i = 0; b && i < 1500; i++)
                CHECK_EQ(b[i], (uint8_t)(i * 7));
        }
    fresh();
    CHECK_EQ(get("HTTP/1.1 302 Found\r\nLocation: https://a.b/\r\nContent-Length: 0\r\n\r\n", 0, 0), NG_HTTP);
    CHECK(!wx_get_body(&g, &len) && !len);
    fresh();
    CHECK_EQ(get("HTTP/1.1 200 OK\r\nTransfer-Encoding: chunked\r\n\r\n", 30, 1), NG_BAD_ANSWER);
    fresh();
    CHECK_EQ(get("HTTP/1.1 200 OK\r\nContent-Length: 5000\r\n\r\n", 5000, 0), NG_CUT);
    fresh();
    CHECK_EQ(get("HTTP/1.1 200 OK\r\nContent-Length: 1500\r\n\r\n", 900, 1), NG_LOST);
    fresh();
    CHECK_EQ(get("HTTP/1.1 200 OK\r\nContent-Length: 1500\r\n\r\n", 900, 0), NG_TIMEOUT);
    fresh();
    net.refuse_idle = 3;                /* the forecast's rings still held */
    CHECK_EQ(wx_get_start(&g, "a.b", "/", room, sizeof room, 1, ms), NG_BUSY);
    for (int i = 0; i < 3; i++)
        CHECK_EQ(wx_get_step(&g, ms += 50), NG_BUSY);
    CHECK_EQ(g.open, 0);
    CHECK_EQ(wx_get_step(&g, ms += 50), NG_BUSY);
    CHECK_EQ(g.open, 1);
    wx_get_stop(&g);
    CHECK_EQ(net.closes, 1);
    fresh();
    net.open_ok = 0;
    CHECK_EQ(wx_get_start(&g, "a.b", "/", room, sizeof room, 1, ms), NG_BUSY);
    CHECK_EQ(wx_get_step(&g, ms + 100), NG_BUSY);
    CHECK_EQ(wx_get_step(&g, ms + WX_FETCH_REOPEN_MS + 1), NG_LINK_BUSY);
    CHECK_EQ(net.closes, 0);            /* another's link: not ours to close */
}

int main(void)
{
    test_get();
    test_save_due();
    test_reopen_after_redirect();
    test_log_why();
    test_not_allowed();
    test_whole_answer();
    test_outside_no_wait();
    test_not_verified();
    test_unchecked_kept();
    test_redirects();
    test_timeouts();
    test_page_closes();
    return check_done("test_wx_fetch");
}
