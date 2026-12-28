/* One HTTPS GET over a CHECKED link, a step at a time (net_get.c), for the
 * remote task: the call look-up (lookup_net.c), whose requests hold the
 * operator's password or session key, and the Heard Map (heard_run.c).
 *
 * The link is wifi/tcp_stream.h's TCP_STREAM_TLS and no other: the Wi-Fi
 * module checks the server's certificate and name, and it is asked once more
 * here (tcp_stream_checked) before the first byte. A caller can not ask for
 * less. A redirect is an answer like any other that is not 200: never
 * followed, so a request is never given to another server.
 *
 * Never waits: net_get_step() does what can be done now and comes back, so
 * the card's task goes on. No callback, and nothing big on the stack: the
 * request is built in the caller's buffer, which the answer then takes. The
 * request is wiped from it when the last byte is given to the link, and at
 * every end. Nothing of a request or an answer is logged, its path neither.
 *
 * HTTP/1.0, so that no answer comes in chunks; one that does is refused. */
#ifndef NET_GET_H
#define NET_GET_H

#include <stdint.h>

#define NET_GET_BUF_MIN   1024          /* the caller's buffer, at least: a request or an answer's headers fit */
#define NET_GET_OPEN_MS   35000         /* the name, the connection and TLS, at most */
#define NET_GET_QUIET_MS  20000         /* no byte that long: given up */
#define NET_GET_ALL_MS    60000         /* the whole of it */
#define NET_GET_REOPEN_MS 3000          /* the link still held (the last one's buffers): tried again this long */

enum {
    NG_IDLE,                            /* nothing asked, or stopped */
    NG_BUSY,                            /* under way: step again */
    NG_OK,                              /* 200: net_get_body() */
    NG_CUT,                             /* 200, and longer than the buffer: the body's first part */
    /* nothing was sent: */
    NG_NO_WIFI,
    NG_LINK_BUSY,                       /* another page has the one link */
    NG_NO_MEM,
    NG_NO_HOST,                         /* no such name */
    NG_REFUSED,                         /* no connection */
    NG_NOT_CHECKED,                     /* the server could not be checked */
    NG_BAD_ASK,                         /* the request does not fit, or has a control character */
    /* sent, or a part of it: */
    NG_TIMEOUT,                         /* (or no connection in time) */
    NG_LOST,
    NG_HTTP,                            /* an answer other than 200: net_get.http */
    NG_BAD_ANSWER,                      /* not HTTP, chunked, cut short, its headers too long */
    NG_N
};

struct net_get {
    int r;                              /* NG_* */
    uint8_t at;                         /* net_get.c's step */
    uint8_t open;                       /* the link is ours */
    const char *host;                   /* the caller's: kept until the end */
    uint8_t *buf;
    int cap, n, sent;                   /* bytes in buf; of the request, those given to the link */
    int body, len;                      /* the answer's body in buf, and its Content-Length (-1 none) */
    int http;
    uint32_t utc, t0, quiet;
};

/* The request GET https://@host@path into @buf (@cap bytes, lent until the
 * end) and the link asked for: net_get_step from now on. @path is wiped by
 * its owner. @utc: Unix seconds, for the certificate's dates (0: refused,
 * NG_NOT_CHECKED). @ms the task's clock. NG_BUSY, or NG_BAD_ASK. */
int net_get_start(struct net_get *g, const char *host, const char *path, const char *user_agent, uint8_t *buf,
                  int cap, uint32_t utc, uint32_t ms);
/* the same for a request already whole in @buf (@n bytes, HTTP/1.0: AllStar's
 * registration, a POST) */
int net_get_send(struct net_get *g, const char *host, uint8_t *buf, int cap, int n, uint32_t utc, uint32_t ms);
/* moved on: NG_BUSY, or how it ended (the link closed then) */
int net_get_step(struct net_get *g, uint32_t ms);
/* the body of an NG_OK or NG_CUT answer, in the lent buffer */
const uint8_t *net_get_body(const struct net_get *g, uint32_t *len);
/* given up: the link closed if it is ours, the buffer wiped */
void net_get_stop(struct net_get *g);
/* bytes that held a secret, to 0; the compiler can not leave it out */
void net_get_wipe(void *p, unsigned n);

#endif
