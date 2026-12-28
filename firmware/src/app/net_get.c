/* One HTTPS GET over a checked link: see net_get.h */
#include "https_get.h"
#include "lib.h"
#include "net_get.h"
#include "tcp_stream.h"

enum { AT_ASK, AT_OPENING, AT_SEND, AT_HEAD, AT_BODY };

void net_get_wipe(void *p, unsigned n)
{
    volatile uint8_t *v = p;

    while (n--)
        *v++ = 0;
}

static int ended(struct net_get *g, int r)
{
    if (g->open)
        tcp_stream_close();
    g->open = 0;
    if (r != NG_OK && r != NG_CUT) {    /* the request, or an answer nobody reads */
        net_get_wipe(g->buf, (unsigned)g->cap);
        g->n = 0;
    }
    return g->r = r;
}

int net_get_start(struct net_get *g, const char *host, const char *path, const char *user_agent, uint8_t *buf,
                  int cap, uint32_t utc, uint32_t ms)
{
    static const char v11[] = " HTTP/1.1\r\n";
    int n;

    memset(g, 0, sizeof *g);
    g->r = NG_BAD_ASK;
    if (!buf || cap < NET_GET_BUF_MIN)
        return g->r;
    g->host = host;
    g->buf = buf;
    g->cap = cap;
    g->utc = utc;
    g->t0 = g->quiet = ms;
    n = https_get_build((char *)buf, cap, host, 443, path, user_agent, 0);
    if (n <= 0)
        return ended(g, NG_BAD_ASK);
    /* HTTP/1.0: the request line's end is after GET, a blank and the path */
    for (int i = 0; i + (int)sizeof v11 - 1 <= n; i++)
        if (!memcmp(buf + i, v11, sizeof v11 - 1)) {
            buf[i + 8] = '0';
            break;
        }
    g->n = n;
    return g->r = NG_BUSY;
}

int net_get_send(struct net_get *g, const char *host, uint8_t *buf, int cap, int n, uint32_t utc, uint32_t ms)
{
    memset(g, 0, sizeof *g);
    g->r = NG_BAD_ASK;
    if (!buf || cap < NET_GET_BUF_MIN || n <= 0 || n > cap)
        return g->r;
    g->host = host;
    g->buf = buf;
    g->cap = cap;
    g->utc = utc;
    g->t0 = g->quiet = ms;
    g->n = n;
    return g->r = NG_BUSY;
}

/* why the link did not come, or went; @sent: a byte of the request did */
static int why(int s, int sent)
{
    switch (s) {
    case TCPS_NO_NET:       return sent ? NG_LOST : NG_NO_WIFI;
    case TCPS_NO_HOST:      return NG_NO_HOST;
    case TCPS_NOT_VERIFIED: return NG_NOT_CHECKED;
    case TCPS_TIMEOUT:      return NG_TIMEOUT;
    case TCPS_NO_MEM:       return NG_NO_MEM;
    case TCPS_NO_SOCKET:
    case TCPS_REFUSED:      return NG_REFUSED;
    default:                return sent ? NG_LOST : NG_REFUSED;
    }
}

/* the answer's headers are whole: what they say. NG_BUSY: the body next */
static int headers(struct net_get *g)
{
    static const char te[] = "\ntransfer-encoding:";
    const char *h = (const char *)g->buf;

    g->http = https_get_status(h, g->body);
    if (g->http < 0)
        return NG_BAD_ANSWER;
    if (g->http != 200)
        return NG_HTTP;
    for (int i = 0; i + (int)sizeof te - 1 <= g->body; i++) {
        int k = 0;

        while (te[k] && (h[i + k] >= 'A' && h[i + k] <= 'Z' ? h[i + k] + 32 : h[i + k]) == te[k])
            k++;
        if (!te[k])
            return NG_BAD_ANSWER;       /* chunks to an HTTP/1.0 request */
    }
    g->len = https_get_content_length(h, g->body, 0x7FFFFFFF);
    return NG_BUSY;
}

int net_get_step(struct net_get *g, uint32_t ms)
{
    int s, k;

    if (g->r != NG_BUSY)
        return g->r;
    if (g->at == AT_ASK) {
        if (tcp_stream_open(g->host, 443, TCP_STREAM_TLS, g->utc)) {
            if (tcp_stream_state(0) == TCPS_NO_MEM)
                return ended(g, NG_NO_MEM);
            return ms - g->t0 > NET_GET_REOPEN_MS ? ended(g, NG_LINK_BUSY) : NG_BUSY;
        }
        g->open = 1;
        g->at = AT_OPENING;
        return NG_BUSY;
    }
    s = tcp_stream_state(0);            /* before the read: what came before the close is still read */
    if (g->at == AT_OPENING) {
        if (s == TCPS_OPENING)
            return ms - g->t0 > NET_GET_OPEN_MS ? ended(g, NG_TIMEOUT) : NG_BUSY;
        if (s != TCPS_OPEN)
            return ended(g, why(s, 0));
        if (!tcp_stream_checked())      /* asked once more: not one byte over any other */
            return ended(g, NG_NOT_CHECKED);
        g->at = AT_SEND;
        g->quiet = ms;
    }
    if (ms - g->t0 > NET_GET_ALL_MS + NET_GET_OPEN_MS || ms - g->quiet > NET_GET_QUIET_MS)
        return ended(g, NG_TIMEOUT);
    if (g->at == AT_SEND) {
        if (s != TCPS_OPEN)
            return ended(g, why(s, g->sent));
        k = tcp_stream_write(g->buf + g->sent, g->n - g->sent);
        if (k > 0) {
            g->sent += k;
            g->quiet = ms;
        }
        if (g->sent < g->n)
            return NG_BUSY;
        net_get_wipe(g->buf, (unsigned)g->n);
        g->n = 0;
        g->at = AT_HEAD;
        return NG_BUSY;
    }
    while (g->n < g->cap && (k = tcp_stream_read(g->buf + g->n, g->cap - g->n)) > 0) {
        g->n += k;
        g->quiet = ms;
    }
    if (g->at == AT_HEAD) {
        g->body = https_get_body_offset((const char *)g->buf, g->n);
        if (g->body >= 0) {
            if ((k = headers(g)) != NG_BUSY)
                return ended(g, k);
            g->at = AT_BODY;
        } else if (g->n >= g->cap) {
            return ended(g, NG_BAD_ANSWER);
        }
    }
    if (g->at == AT_BODY) {
        if (g->len >= 0 && g->n - g->body >= g->len) {
            g->n = g->body + g->len;    /* all of it: no wait for the close */
            return ended(g, NG_OK);
        }
        if (g->n >= g->cap)
            return ended(g, NG_CUT);
    }
    if (s == TCPS_CLOSED)               /* the server closed, and all it sent is read */
        return ended(g, g->at == AT_BODY && g->len < 0 ? NG_OK : g->n ? NG_BAD_ANSWER : NG_LOST);
    if (s != TCPS_OPEN)
        return ended(g, why(s, 1));
    return NG_BUSY;
}

const uint8_t *net_get_body(const struct net_get *g, uint32_t *len)
{
    int ok = g->r == NG_OK || g->r == NG_CUT;

    *len = ok ? (uint32_t)(g->n - g->body) : 0;
    return ok ? g->buf + g->body : 0;
}

void net_get_stop(struct net_get *g)
{
    if (g->buf)
        (void)ended(g, NG_IDLE);
    memset(g, 0, sizeof *g);
}
