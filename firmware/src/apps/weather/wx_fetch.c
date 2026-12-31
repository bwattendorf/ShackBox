/* The WEATHER page's fetch: see wx_fetch.h */
#define LOG_TAG "wx"
#include <string.h>
#include "FreeRTOS.h"
#include "heap_room.h"
#include "https_get.h"
#include "log.h"
#include "net_get.h"
#include "shackbox_weather.h"
#include "tcp_stream.h"
#include "wx.h"
#include "wx_fetch.h"

void wx_fetch_init(struct wx_fetch *f)
{
    memset(f, 0, sizeof *f);
    f->last_done = SBX_WX_DONE_BAD_RES;
    f->last_net = TCPS_IDLE;
}

int wx_fetch_busy(const struct wx_fetch *f)
{
    return f->st != WXF_IDLE;
}

int wx_fetch_save_due(const struct wx_fetch *f, uint32_t ms)
{
    return f->unsaved && (!f->saved_any || ms - f->saved_ms >= WX_FETCH_SAVE_MS);
}

void wx_fetch_saved(struct wx_fetch *f, uint32_t ms)
{
    f->unsaved = 0;
    f->saved_any = 1;
    f->saved_ms = ms;
}

static void let_go(struct wx_fetch *f)
{
    if (f->ans)
        vPortFree(f->ans);
    f->ans = 0;
    f->ans_len = 0;
    f->st = WXF_IDLE;
    f->res = 0;
}

/* a request that got an answer but not one the library took, in the log
 * (#103 2026-12-23, "the station list: the answer was not readable"): its
 * HTTP status, the bytes that came, the bytes the library kept and its
 * reason. No URL, so no position. */
static void say_why(const struct wx_fetch *f, void *w)
{
    struct sbx_wx_reply r;

    if (sbx_wx_last_reply_in(w, &r) || !r.res)
        return;
    r.why[sizeof r.why - 1] = 0;
    LOGW("%s not taken: HTTP %d, %lu bytes in, %lu kept, %s", wx_res_name(r.res), (int)r.status,
         (unsigned long)f->got, (unsigned long)r.kept, r.why);
}

/* the connection over (SBX_WX_END_*): the library told; 1 when the request
 * is finished, 0 when a redirect starts it again */
static int end(struct wx_fetch *f, void *w, int how)
{
    int d;

    if (f->st == WXF_OPENING || f->st == WXF_SEND || f->st == WXF_RECV)
        tcp_stream_close();
    d = sbx_wx_finish_in(w, f->utc, how, f->ans, f->ans_len);
    if (d == SBX_WX_DONE_REDIRECT && f->redirects < WX_FETCH_REDIRECTS) {
        f->redirects++;
        f->st = WXF_START;
        return 0;
    }
    f->last_res = f->res;
    f->last_done = d == SBX_WX_DONE_REDIRECT ? SBX_WX_DONE_REFUSED : d;
    if (f->last_done != SBX_WX_DONE_OK && how != SBX_WX_END_NO_CONNECTION)
        say_why(f, w);
    if (f->last_done == SBX_WX_DONE_OK) {
        f->fetched++;
        f->unsaved = 1;                 /* WEATHER.BIN due (wx_fetch_save_due) */
        f->wait_ms = 0;
    } else if (f->last_done == SBX_WX_DONE_OUTSIDE) {
        f->wait_ms = 0;                 /* an answer, not a failure: the world source is next (#148) */
    } else {                            /* failed: the next request waits, longer each time */
        f->wait_ms = !f->wait_ms ? WX_FETCH_RETRY_MS
                   : f->wait_ms >= WX_FETCH_RETRY_MAX_MS / 2 ? WX_FETCH_RETRY_MAX_MS : f->wait_ms * 2;
    }
    f->ended_ms = f->now_ms;
    let_go(f);
    return 1;
}

/* the request the library made, on a new connection */
static int start(struct wx_fetch *f, void *w, uint32_t ms)
{
    uint32_t size = sbx_wx_fetch_buf_size();

    f->req_n = sbx_wx_request_in(w, f->host, sizeof f->host, f->req, sizeof f->req);
    f->sent = 0;
    f->got = 0;
    if (f->req_n <= 0) {                /* none in progress after all */
        f->last_res = f->res;
        f->last_done = SBX_WX_DONE_BAD_RES;
        let_go(f);
        return 1;
    }
    if (!f->ans) {
        if (!size || !heap_room(size) || !(f->ans = pvPortMalloc(size))) {
            f->last_net = TCPS_NO_MEM;
            f->st = WXF_IDLE;           /* not open: end() closes nothing */
            return end(f, w, SBX_WX_END_NO_CONNECTION);
        }
        f->ans_len = size;
    }
    if (tcp_stream_open(f->host, 443, TCP_STREAM_TLS_UNCHECKED, f->utc)) {
        f->last_net = tcp_stream_state(0);
        /* refused though idle: the Wi-Fi task still holds the last link's
           rings (just closed for a redirect, #107): again at the next step,
           a short while, the request kept */
        if (f->last_net == TCPS_IDLE && f->redirects) {
            if (!f->reopening)
                f->reopening = 1, f->reopen_ms = ms;
            if (ms - f->reopen_ms < WX_FETCH_REOPEN_MS) {
                f->st = WXF_START;
                return 0;
            }
        }
        f->reopening = 0;
        if (f->last_net == TCPS_IDLE || f->last_net == TCPS_OPEN || f->last_net == TCPS_OPENING)
            f->last_net = TCPS_NO_SOCKET;   /* another user has the one connection */
        f->st = WXF_IDLE;
        return end(f, w, SBX_WX_END_NO_CONNECTION);
    }
    f->reopening = 0;
    f->st = WXF_OPENING;
    f->t0 = ms;
    return 0;
}

int wx_fetch_step(struct wx_fetch *f, void *w, uint32_t utc, uint32_t ms, int may)
{
    /* Big enough for the Open-Meteo forecast URL (the world source: about
     * 500 bytes); the NWS and SWPC URLs are far shorter. */
    char url[560];
    int s, k;

    if (!w)
        return 0;
    f->utc = utc;
    f->now_ms = ms;
    switch (f->st) {
    case WXF_IDLE:
        if (!may || !utc || (f->asked && ms - f->asked_ms < WX_FETCH_ASK_MS))
            return 0;
        if (f->wait_ms && ms - f->ended_ms < f->wait_ms)
            return 0;                   /* after a failure: not yet */
        f->asked = 1;
        f->asked_ms = ms;
        if (!(f->res = sbx_wx_next_in(w, utc, 1, url, sizeof url)))
            return 0;
        f->redirects = 0;
        f->last_net = TCPS_IDLE;
        return start(f, w, ms);
    case WXF_START:                     /* a redirect (or a refused open): the request again */
        return start(f, w, ms);
    case WXF_OPENING:
        s = tcp_stream_state(0);
        if (s == TCPS_OPENING) {
            if (ms - f->t0 > WX_FETCH_OPEN_MS) {
                f->last_net = TCPS_TIMEOUT;
                return end(f, w, SBX_WX_END_TIMEOUT);
            }
            return 0;
        }
        if (s != TCPS_OPEN) {           /* no name, refused, not verified ...: nothing sent */
            f->last_net = s;
            return end(f, w, SBX_WX_END_NO_CONNECTION);
        }
        f->last_net = TCPS_OPEN;
        f->unchecked = !tcp_stream_checked();
        f->st = WXF_SEND;
        f->t0 = ms;
        /* fall through */
    case WXF_SEND:
        if (tcp_stream_state(0) != TCPS_OPEN) {
            f->last_net = tcp_stream_state(0);
            return end(f, w, SBX_WX_END_RESET);
        }
        f->sent += tcp_stream_write(f->req + f->sent, f->req_n - f->sent);
        if (f->sent < f->req_n) {
            if (ms - f->t0 > WX_FETCH_QUIET_MS) {
                f->last_net = TCPS_TIMEOUT;
                return end(f, w, SBX_WX_END_TIMEOUT);
            }
            return 0;
        }
        f->st = WXF_RECV;
        f->t0 = ms;
        return 0;
    case WXF_RECV:
        s = tcp_stream_state(0);        /* before the read: what came before the close is still read */
        while ((k = tcp_stream_read(f->piece, sizeof f->piece)) > 0) {
            f->t0 = ms;
            f->got += (uint32_t)k;
            if (sbx_wx_feed_in(w, f->piece, (uint32_t)k, f->ans, f->ans_len) != SBX_WX_FEED_MORE)
                return end(f, w, SBX_WX_END_CLOSED);    /* all of it (or refused): closed by us */
        }
        if (s == TCPS_CLOSED)           /* the server closed and all it sent is read */
            return end(f, w, SBX_WX_END_CLOSED);
        if (s != TCPS_OPEN) {
            f->last_net = s;
            return end(f, w, SBX_WX_END_RESET);
        }
        if (ms - f->t0 > WX_FETCH_QUIET_MS) {
            f->last_net = TCPS_TIMEOUT;
            return end(f, w, SBX_WX_END_TIMEOUT);
        }
        return 0;
    }
    return 0;
}

void wx_fetch_stop(struct wx_fetch *f, void *w)
{
    if (f->st == WXF_IDLE)
        return;
    if (w) {
        f->redirects = WX_FETCH_REDIRECTS;  /* no redirect followed now */
        end(f, w, SBX_WX_END_RESET);    /* closed, the library's request ended, the buffer back */
        return;
    }
    if (f->st == WXF_OPENING || f->st == WXF_SEND || f->st == WXF_RECV)
        tcp_stream_close();
    let_go(f);
}

/* ------------------------------------------------------- RADAR's picture */

enum { G_ASK, G_OPENING, G_SEND, G_HEAD, G_BODY };

static int got(struct wx_get *g, int r)
{
    if (g->open)
        tcp_stream_close();
    g->open = 0;
    return g->r = r;
}

int wx_get_start(struct wx_get *g, const char *host, const char *path, uint8_t *buf, int cap, uint32_t utc, uint32_t ms)
{
    memset(g, 0, sizeof *g);
    g->host = host;
    g->buf = buf;
    g->cap = cap;
    g->utc = utc;
    g->t0 = g->quiet = ms;
    g->n = https_get_build((char *)buf, cap, host, 443, path, "ShackBox", 0);
    return g->r = g->n > 0 ? NG_BUSY : NG_BAD_ASK;
}

/* the headers are all in: NG_BUSY, the body next, or why not */
static int head(struct wx_get *g)
{
    const char *h = (const char *)g->buf;

    if (https_get_status(h, g->body) != 200)
        return https_get_status(h, g->body) < 0 ? NG_BAD_ANSWER : NG_HTTP;
    g->len = https_get_content_length(h, g->body, 0x7FFFFFFF);
    return g->len < 0 ? NG_BAD_ANSWER : g->len > g->cap - g->body ? NG_CUT : NG_BUSY;
}

int wx_get_step(struct wx_get *g, uint32_t ms)
{
    int s, k;

    if (g->r != NG_BUSY)
        return g->r;
    if (g->at == G_ASK) {
        if (tcp_stream_open(g->host, 443, TCP_STREAM_TLS_UNCHECKED, g->utc)) {
            if (tcp_stream_state(0) == TCPS_NO_MEM)
                return got(g, NG_NO_MEM);       /* else the last link's rings still held: again */
            return ms - g->t0 > WX_FETCH_REOPEN_MS ? got(g, NG_LINK_BUSY) : NG_BUSY;
        }
        g->open = 1;
        g->at = G_OPENING;
        return NG_BUSY;
    }
    s = tcp_stream_state(0);            /* before the read: what came before the close is still read */
    if (g->at == G_OPENING) {
        if (s == TCPS_OPENING)
            return ms - g->t0 > WX_FETCH_OPEN_MS ? got(g, NG_TIMEOUT) : NG_BUSY;
        if (s != TCPS_OPEN)
            return got(g, s == TCPS_NO_NET ? NG_NO_WIFI : s == TCPS_NO_HOST ? NG_NO_HOST
                          : s == TCPS_NOT_VERIFIED ? NG_NOT_CHECKED : NG_REFUSED);
        g->unchecked = !tcp_stream_checked();
        g->at = G_SEND;
        g->quiet = ms;
    }
    if (ms - g->t0 > WX_FETCH_OPEN_MS + WX_GET_ALL_MS || ms - g->quiet > WX_FETCH_QUIET_MS)
        return got(g, NG_TIMEOUT);
    if (g->at == G_SEND) {
        if (s != TCPS_OPEN)
            return got(g, NG_LOST);
        if ((k = tcp_stream_write(g->buf + g->sent, g->n - g->sent)) > 0) {
            g->sent += k;
            g->quiet = ms;
        }
        if (g->sent >= g->n) {
            g->n = 0;
            g->at = G_HEAD;
        }
        return NG_BUSY;
    }
    while (g->n < g->cap && (k = tcp_stream_read(g->buf + g->n, g->cap - g->n)) > 0) {
        g->n += k;
        g->quiet = ms;
    }
    if (g->at == G_HEAD) {
        g->body = https_get_body_offset((const char *)g->buf, g->n);
        if (g->body >= 0) {
            if ((k = head(g)) != NG_BUSY)
                return got(g, k);
            g->at = G_BODY;
        } else if (g->n >= g->cap)
            return got(g, NG_BAD_ANSWER);
    }
    if (g->at == G_BODY && g->n - g->body >= g->len)
        return got(g, NG_OK);
    return s == TCPS_OPEN ? NG_BUSY : got(g, NG_LOST);
}

const uint8_t *wx_get_body(const struct wx_get *g, uint32_t *len)
{
    *len = g->r == NG_OK ? (uint32_t)g->len : 0;
    return g->r == NG_OK ? g->buf + g->body : 0;
}

void wx_get_stop(struct wx_get *g)
{
    got(g, NG_IDLE);
}
