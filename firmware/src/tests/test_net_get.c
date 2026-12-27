/* app/net_get.c, the one HTTPS GET for what holds a secret, against a fake
 * Wi-Fi stream (tests/upd_fake_net.h; nothing real is contacted):
 *  - only TCP_STREAM_TLS is asked for, and not one byte goes over a link
 *    whose server was not checked, whatever the module says of it;
 *  - the request: HTTP/1.0, the host, the User-Agent, nothing else; wiped
 *    from the lent buffer once it is sent, and at every bad end;
 *  - a redirect is an end, never followed; chunks are refused;
 *  - the answer whole by its length or by the close, one too long cut;
 *  - every failure has its own code, and the link is always given back. */
#include "host.h"
#include "upd_fake_net.h"
#include "../app/http_req.c"
#include "../app/https_get.c"
#include "../app/net_get.c"

#define SECRET "s3cr3t-made-up"
#define PATH_  "/x?u=Q0TEST&p=" SECRET

static uint8_t body[9000], buf[4096];
static struct fs_answer answer;
static struct net_get g;
static uint32_t len;

static void route(const char *path, struct fs_answer *a)
{
    (void)path;
    *a = answer;
}

static int in_buf(const char *t)
{
    unsigned n = strlen(t);

    for (unsigned i = 0; i + n <= sizeof buf; i++)
        if (!memcmp(buf + i, t, n))
            return 1;
    return 0;
}

static void fresh(uint32_t n)
{
    fs_reset();
    fs.checked = 1;
    fs_route = route;
    memset(&answer, 0, sizeof answer);
    answer.status = 200;
    answer.body = body;
    answer.len = n;
    memset(buf, 0xAA, sizeof buf);
}

/* started and stepped to its end */
static int run(void)
{
    int r = net_get_start(&g, "callbook.example", PATH_, "ShackBox", buf, sizeof buf, 1797600000u, fs_ms);

    CHECK_EQ(r, NG_BUSY);
    CHECK(in_buf(SECRET));              /* the check below can see one */
    for (int k = 0; k < 100000 && (r = net_get_step(&g, fs_ms)) == NG_BUSY; k++) {
        if (fs.requests)                /* sent: not in the buffer while the answer is waited for */
            CHECK(!in_buf(SECRET));
        fs_nap();
    }
    CHECK(r != NG_BUSY);
    CHECK_EQ(net_get_step(&g, fs_ms), r);       /* and it stays so */
    CHECK_EQ(fs.opens, fs.closes);
    CHECK(!in_buf(SECRET));
    return r;
}

static void test_good(void)
{
    fresh(3000);
    CHECK_EQ(run(), NG_OK);
    CHECK_EQ(fs.secure, TCP_STREAM_TLS);
    CHECK_EQ(fs.port, 443);
    CHECK_STR(fs.host, "callbook.example");
    CHECK_STR(fs.req, "GET " PATH_ " HTTP/1.0\r\nHost: callbook.example\r\nUser-Agent: ShackBox\r\nConnection: close\r\n\r\n");
    CHECK(!memcmp(net_get_body(&g, &len), body, 3000));
    CHECK_EQ(len, 3000);
    fresh(3000);                        /* no length: to the close */
    answer.no_length = 1;
    CHECK_EQ(run(), NG_OK);
    CHECK(!memcmp(net_get_body(&g, &len), body, 3000));
    CHECK_EQ(len, 3000);
    fresh(0);
    CHECK_EQ(run(), NG_OK);
    CHECK(net_get_body(&g, &len) != 0);
    CHECK_EQ(len, 0);
    for (int piece = 1; piece < 40; piece += 7) {
        fresh(500);
        fs.piece = piece;
        CHECK_EQ(run(), NG_OK);
        CHECK(!memcmp(net_get_body(&g, &len), body, 500));
    }
    fresh(sizeof body);                 /* too long: its first part, and said so */
    CHECK_EQ(run(), NG_CUT);
    CHECK(!memcmp(net_get_body(&g, &len), body, len));
    CHECK(len > 3500 && len < sizeof buf);
}

/* the point of it: no byte without the check */
static void test_not_checked(void)
{
    fresh(100);
    fs.checked = 0;                     /* "open", and the module did not check */
    CHECK_EQ(run(), NG_NOT_CHECKED);
    CHECK_EQ(fs.req_n, 0);
    CHECK_EQ(fs.requests, 0);
    fresh(100);
    fs.open_fails = TCPS_NOT_VERIFIED;
    CHECK_EQ(run(), NG_NOT_CHECKED);
    CHECK_EQ(fs.req_n, 0);
}

static void test_answers(void)
{
    static const int st[] = { 301, 302, 307, 308, 400, 403, 404, 500, 503 };

    for (unsigned k = 0; k < sizeof st / sizeof st[0]; k++) {
        fresh(50);
        answer.status = st[k];
        answer.location = "https://callbook.example/elsewhere";
        CHECK_EQ(run(), NG_HTTP);
        CHECK_EQ(g.http, st[k]);
        CHECK_EQ(fs.requests, 1);       /* never followed */
        CHECK_EQ(fs.opens, 1);
        CHECK(net_get_body(&g, &len) == 0 && len == 0);
    }
    fresh(50);
    answer.chunked = 1;
    CHECK_EQ(run(), NG_BAD_ANSWER);
    fresh(50);
    answer.length_delta = 10;           /* closed before all of it came */
    CHECK_EQ(run(), NG_BAD_ANSWER);
    fresh(50);
    answer.long_headers = 1;
    {
        int r = net_get_start(&g, "callbook.example", PATH_, "ShackBox", buf, 1024, 1797600000u, fs_ms);

        while (r == NG_BUSY)
            fs_nap(), r = net_get_step(&g, fs_ms);
        CHECK_EQ(r, NG_BAD_ANSWER);
    }
}

static void test_failures(void)
{
    static const struct { int s, want; } open[] = {
        { TCPS_NO_NET, NG_NO_WIFI }, { TCPS_NO_HOST, NG_NO_HOST }, { TCPS_REFUSED, NG_REFUSED },
        { TCPS_NO_SOCKET, NG_REFUSED }, { TCPS_TIMEOUT, NG_TIMEOUT }, { TCPS_BROKEN, NG_REFUSED },
    };

    for (unsigned k = 0; k < sizeof open / sizeof open[0]; k++) {
        fresh(50);
        fs.open_fails = open[k].s;
        CHECK_EQ(run(), open[k].want);
        CHECK_EQ(fs.req_n, 0);
    }
    fresh(50);
    fs.never_opens = 1;
    CHECK_EQ(run(), NG_TIMEOUT);
    fresh(50);
    fs.refuse_open = 1;                 /* another page's link: tried a while, then said */
    CHECK_EQ(run(), NG_LINK_BUSY);
    CHECK_EQ(fs.closes, 0);             /* and never closed: it is not ours */
    fresh(50);
    fs.refuse_open = 1;
    fs.refuse_state = TCPS_NO_MEM;
    CHECK_EQ(run(), NG_NO_MEM);
    fresh(2000);
    fs.stall_at = 700;
    CHECK_EQ(run(), NG_TIMEOUT);
    fresh(2000);
    fs.lose_at = 700;
    fs.lose_state = TCPS_BROKEN;
    CHECK_EQ(run(), NG_LOST);
    fresh(2000);
    fs.lose_at = 700;
    fs.lose_state = TCPS_NO_NET;
    CHECK_EQ(run(), NG_LOST);
    fresh(2000);
    fs.close_at = 0;                    /* closed with no answer at all */
    CHECK_EQ(run(), NG_LOST);
    fresh(2000);
    fs.close_at = 20;                   /* ... in the headers */
    CHECK_EQ(run(), NG_BAD_ANSWER);
}

static void test_args_and_stop(void)
{
    fresh(50);
    CHECK_EQ(net_get_start(&g, "h", "/a\r\nX: y", "ShackBox", buf, sizeof buf, 1, 0), NG_BAD_ASK);
    CHECK_EQ(net_get_start(&g, "h", "/", "ShackBox", buf, NET_GET_BUF_MIN - 1, 1, 0), NG_BAD_ASK);
    CHECK_EQ(net_get_start(&g, "h", "/", "ShackBox", 0, sizeof buf, 1, 0), NG_BAD_ASK);
    net_get_stop(&g);
    CHECK_EQ(fs.opens, 0);
    /* a path that itself says HTTP/1.1 is not taken for the line's end: a blank is no path */
    CHECK_EQ(net_get_start(&g, "h", PATH_, "ShackBox", buf, sizeof buf, 1, fs_ms), NG_BUSY);
    CHECK_EQ(net_get_step(&g, fs_ms), NG_BUSY);
    CHECK_EQ(fs.opens, 1);
    net_get_stop(&g);
    CHECK_EQ(fs.closes, 1);
    CHECK(!in_buf(SECRET));
    CHECK_EQ(g.r, NG_IDLE);
    net_get_stop(&g);                   /* twice is nothing */
    CHECK_EQ(fs.closes, 1);
}

int main(void)
{
    for (unsigned i = 0; i < sizeof body; i++)
        body[i] = (uint8_t)(i * 31 + 7);
    test_good();
    test_not_checked();
    test_answers();
    test_failures();
    test_args_and_stop();
    return check_done("test_net_get");
}
