/* A fake Wi-Fi module's stream (wifi/tcp_stream.h) and a fake shackbox.app
 * behind it, for the online update's transport (app/upd_net.c): included
 * once by tests/test_upd_net.c and tests/test_update.c. The test gives
 * fs_route, which answers a request's path; the faults below are set per
 * case and cleared by fs_reset(). The clock is fake: fs_nap() moves it on
 * 10 ms (upd_net's nap), so time-outs take no real time. */
#ifndef UPD_FAKE_NET_H
#define UPD_FAKE_NET_H

#include <stdio.h>
#include <stdlib.h>
#include "lib.h"
#include "tcp_stream.h"

struct fs_answer {
    int status;                         /* 200, 302, 404 ... */
    const char *location;               /* a redirect's Location, or 0 */
    const uint8_t *body;
    uint32_t len;
    int no_length;                      /* no Content-Length header: the body runs to the close */
    int32_t length_delta;               /* Content-Length says len + this */
    int chunked;                        /* a Transfer-Encoding: chunked header (refused) */
    int long_headers;                   /* headers longer than the client takes */
};

/* the test's: the answer to GET @path */
static void (*fs_route)(const char *path, struct fs_answer *a);

static struct {
    /* faults */
    int refuse_open;                    /* tcp_stream_open refuses (another user, no heap) */
    int refuse_state;                   /* ... and the state it leaves (TCPS_IDLE: busy, TCPS_NO_MEM) */
    int open_fails;                     /* after OPENING: this state instead of OPEN (TCPS_NO_NET ...) */
    int fail_opens;                     /* open_fails for this many opens only; 0: for every one */
    int never_opens;                    /* OPENING for ever */
    int lose_at, lose_state;            /* at this answer byte: the link lost (TCPS_BROKEN, TCPS_NO_NET) */
    int stall_at;                       /* at this answer byte: nothing more, the link left open */
    int late;                           /* the last bytes and the close come between a read and the state (seen on the radio) */
    int no_range;                       /* the server ignores Range: 200 and the whole file */
    int wrong_range;                    /* 206 with as many bytes, but 1: from 16 bytes before the one asked;
                                           2: of a file of another size */
    int close_at;                       /* at this answer byte: the server closes */
    int checked;                        /* the module checked the server (never, until #108) */
    int held;                           /* opens refused (idle) after a close: the rings not back yet */
    int hold_after_close;               /* ... how many after each close */
    /* what happened */
    int opens, closes, secure, requests, ranges;
    int no_pack;                        /* packed files asked for and not there */
    uint16_t port;
    char host[64];
    char req[1024];
    int req_n;
    char path[256];                     /* the last request's path */
    char paths[16][128];                /* every request's, in order */
    /* the link */
    enum tcp_stream_state state;
    int code;                           /* the module's, with every state */
    uint32_t address;                   /* the address the link went to */
    int open_polls;
    uint8_t *ans;
    uint32_t ans_n, ans_at;
    int piece;                          /* bytes a read gives at most */
} fs;

static uint32_t fs_ms;

static char *fs_strstr(const char *h, const char *n)
{
    unsigned k = strlen(n);

    for (; *h; h++)
        if (!strncmp(h, n, k))
            return (char *)h;
    return 0;
}

static uint32_t fs_now(void)
{
    return fs_ms;
}

static void fs_nap(void)
{
    fs_ms += 10;
}

static void fs_reset(void)
{
    free(fs.ans);
    memset(&fs, 0, sizeof fs);
    fs.lose_at = fs.stall_at = fs.close_at = -1;
    fs.piece = 333;                     /* odd pieces, as a network gives them */
    fs.hold_after_close = 2;            /* as the real Wi-Fi task: the rings back a turn later */
}

int tcp_stream_open(const char *h, uint16_t p, int sec, uint32_t utc)
{
    (void)utc;
    if (fs.refuse_open) {
        fs.state = (enum tcp_stream_state)fs.refuse_state;
        return -1;
    }
    if (fs.state == TCPS_OPENING || fs.state == TCPS_OPEN || fs.state == TCPS_CLOSED)
        return -1;                      /* one at a time: the client must close first */
    if (fs.held > 0) {                  /* the Wi-Fi task has not let go of the last rings */
        fs.held--;
        return -1;
    }
    fs.opens++;
    snprintf(fs.host, sizeof fs.host, "%s", h);
    fs.port = p;
    fs.secure = sec;
    fs.state = TCPS_OPENING;
    fs.open_polls = 3;
    fs.req_n = 0;
    free(fs.ans);
    fs.ans = 0;
    fs.ans_n = fs.ans_at = 0;
    return 0;
}

int tcp_stream_checked(void)
{
    return fs.state == TCPS_OPEN && fs.checked;
}

enum tcp_stream_state tcp_stream_state(int *err)
{
    if (err)
        *err = fs.code;
    if (fs.late == 2 && fs.state == TCPS_OPEN)
        fs.state = TCPS_CLOSED, fs.late = 3;    /* the bytes are there, the link is over */
    if (fs.state == TCPS_OPENING && !fs.never_opens && --fs.open_polls <= 0)
        fs.state = fs.open_fails && (!fs.fail_opens || fs.opens <= fs.fail_opens)
                   ? (enum tcp_stream_state)fs.open_fails : TCPS_OPEN;
    return fs.state;
}

uint32_t tcp_stream_address(void)
{
    return fs.address;
}

/* the answer to the request just completed */
static void fs_answer_now(void)
{
    struct fs_answer a = { 404, 0, 0, 0, 0, 0, 0, 0 };
    char *p = fs_strstr(fs.req, "GET "), *e;
    char head[3000];
    int hn;

    fs.path[0] = 0;
    if (p && (e = fs_strstr(p + 4, " HTTP/1.0\r\n")) && e - p - 4 < (int)sizeof fs.path) {
        memcpy(fs.path, p + 4, (size_t)(e - p - 4));
        fs.path[e - p - 4] = 0;
    }
    if (fs_route)
        fs_route(fs.path, &a);
    if (a.status == 404 && strlen(fs.path) > 4 && !strcmp(fs.path + strlen(fs.path) - 4, ".DFZ")) {
        fs.no_pack++;                   /* a server without packed files: the plain one is asked for next */
    } else {
        if (fs.requests < 16)
            snprintf(fs.paths[fs.requests], sizeof fs.paths[0], "%s", fs.path);
        fs.requests++;
    }
    if ((p = fs_strstr(fs.req, "\r\nRange: bytes=")) && a.status == 200 && !fs.no_range) {
        uint32_t from = (uint32_t)strtoul(p + 15, 0, 10);

        uint32_t back = fs.wrong_range == 1 ? 16 : 0;

        hn = snprintf(head, sizeof head, "HTTP/1.1 206 X\r\ncontent-range: bytes %u-%u/%u\r\n", (unsigned)(from - back),
                      (unsigned)(a.len - 1 - back), (unsigned)a.len + (fs.wrong_range == 2));
        a.body += from - back;
        a.len -= from;
        fs.ranges++;
    } else
        hn = snprintf(head, sizeof head, "HTTP/1.1 %d X\r\nServer: fake\r\n", a.status);
    if (a.location)
        hn += snprintf(head + hn, sizeof head - hn, "Location: %s\r\n", a.location);
    if (!a.no_length)
        hn += snprintf(head + hn, sizeof head - hn, "content-length: %ld\r\n", (long)a.len + (long)a.length_delta);
    if (a.chunked)
        hn += snprintf(head + hn, sizeof head - hn, "Transfer-Encoding: chunked\r\n");
    if (a.long_headers)
        for (int i = 0; i < 40; i++)
            hn += snprintf(head + hn, sizeof head - hn, "X-Filler-%02d: %s\r\n", i,
                           "aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa");
    hn += snprintf(head + hn, sizeof head - hn, "\r\n");
    fs.ans = malloc((size_t)hn + a.len + 1);
    memcpy(fs.ans, head, (size_t)hn);
    if (a.len)
        memcpy(fs.ans + hn, a.body, a.len);
    fs.ans_n = (uint32_t)hn + a.len;
    fs.ans_at = 0;
}

int tcp_stream_write(const uint8_t *d, int n)
{
    if (fs.state != TCPS_OPEN || fs.ans)
        return 0;
    if (n > (int)sizeof fs.req - 1 - fs.req_n)
        n = (int)sizeof fs.req - 1 - fs.req_n;
    if (n > 50)
        n = 50;                         /* the send ring takes it in parts */
    memcpy(fs.req + fs.req_n, d, (size_t)n);
    fs.req_n += n;
    fs.req[fs.req_n] = 0;
    if (fs_strstr(fs.req, "\r\n\r\n"))
        fs_answer_now();
    return n;
}

int tcp_stream_read(uint8_t *out, int cap)
{
    uint32_t n;

    if ((fs.state != TCPS_OPEN && fs.state != TCPS_CLOSED) || !fs.ans)
        return 0;
    if (fs.lose_at >= 0 && fs.ans_at >= (uint32_t)fs.lose_at) {
        fs.state = (enum tcp_stream_state)fs.lose_state;
        return 0;
    }
    if (fs.stall_at >= 0 && fs.ans_at >= (uint32_t)fs.stall_at)
        return 0;
    if (fs.close_at >= 0 && fs.ans_at >= (uint32_t)fs.close_at) {
        fs.state = TCPS_CLOSED;
        return 0;
    }
    n = fs.ans_n - fs.ans_at;
    if (fs.late == 1 && fs.ans_at && n <= (uint32_t)fs.piece) {
        fs.late = 2;                    /* nothing yet */
        return 0;
    }
    if (n > (uint32_t)fs.piece)
        n = (uint32_t)fs.piece;
    if (n > (uint32_t)cap)
        n = (uint32_t)cap;
    {   /* stop at the next fault's byte */
        int at[3] = { fs.lose_at, fs.stall_at, fs.close_at };

        for (int i = 0; i < 3; i++)
            if (at[i] > (int)fs.ans_at && fs.ans_at + n > (uint32_t)at[i])
                n = (uint32_t)at[i] - fs.ans_at;
    }
    memcpy(out, fs.ans + fs.ans_at, n);
    fs.ans_at += n;
    if (fs.ans_at == fs.ans_n)
        fs.state = TCPS_CLOSED;         /* HTTP/1.0: the server closes after the answer */
    return (int)n;
}

void tcp_stream_close(void)
{
    fs.closes++;
    fs.state = TCPS_IDLE;
    fs.held = fs.hold_after_close;
    free(fs.ans);
    fs.ans = 0;
}

#endif
