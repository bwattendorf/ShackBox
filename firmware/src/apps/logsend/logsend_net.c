/* LOG SEND's one way out: see logsend_net.h */
#include "FreeRTOS.h"
#include "task.h"
#include "lib.h"
#include "logsend_net.h"
#include "kit_wifi.h"
#include "tcp_stream.h"

static struct ls_link how;

const struct ls_link *ls_net_link(void) { return &how; }

static uint32_t now(void)
{
    return (uint32_t)(xTaskGetTickCount() * portTICK_PERIOD_MS);
}

static void rest(void)
{
    vTaskDelay(pdMS_TO_TICKS(10));
}

void ls_net_rest(void) { rest(); }

static int no(int why, int err, int r)
{
    how.why = (uint8_t)why;
    how.err = err;
    return r;
}

/* ... and what the module said of it */
static int no_link(int s, int err)
{
    int cert = tcp_stream_cert(err);

    if (s == TCPS_NOT_VERIFIED || cert)
        return no(cert ? LSL_ROOT + cert - TCPS_CERT_NO_ROOT : LSL_TLS, err, LSN_NOT_CHECKED);
    return no(s == TCPS_NO_NET ? LSL_NET : s == TCPS_NO_HOST ? LSL_HOST : s == TCPS_TIMEOUT ? LSL_LATE :
              s == TCPS_NO_MEM ? LSL_MEM : LSL_REFUSED, err, LSN_NO_NET);
}

/* the link up: LSN_ANSWER, or why not */
static int up(const struct ls_post *p)
{
    struct kit_roots roots;
    uint32_t t0 = now();
    int s, err = 0;

    _Static_assert(LSL_TLS - LSL_ROOT == TCPS_CERT_OTHER - TCPS_CERT_NO_ROOT, "in the same order");
    memset(&how, 0, sizeof how);
    kit_roots_get(&roots);
    how.roots = !roots.on ? LSR_OFF : roots.there ? LSR_THERE : LSR_NOT;
    how.roots_err = roots.err;
    /* the Wi-Fi task may hold the last link's buffers for a turn yet */
    while (p->host ? tcp_stream_open(p->host, p->port, TCP_STREAM_TLS, p->utc) :
           tcp_stream_open(LS_HOST, 443, TCP_STREAM_TLS, p->utc)) {
        if (*p->stop)
            return LSN_STOPPED;
        if (tcp_stream_state(0) == TCPS_NO_MEM || now() - t0 > 3000)
            return no(LSL_MEM, 0, LSN_NO_NET);
        rest();
    }
    while ((s = tcp_stream_state(&err)) == TCPS_OPENING) {
        if (*p->stop)
            return LSN_STOPPED;
        if (now() - t0 > TCP_STREAM_CONNECT_MS + 5000)
            return no(LSL_LATE, 0, LSN_NO_NET);
        rest();
    }
    how.ours = tcp_stream_ca() != 0;
    if (s != TCPS_OPEN)
        return no_link(s, err);
    /* asked here once more, not left to what was opened */
    return tcp_stream_checked() ? LSN_ANSWER : no(LSL_ROOT, err, LSN_NOT_CHECKED);
}

int ls_net_check(uint32_t utc, const volatile int *stop)
{
    struct ls_post p = { .utc = utc, .stop = stop };
    int r = up(&p);

    tcp_stream_close();
    return r;
}

/* @n bytes on their way: 0, or -1 the link is gone or nothing moves */
static int put(const struct ls_post *p, const uint8_t *data, uint32_t n, uint32_t t0)
{
    uint32_t at = 0, quiet = now();

    while (at < n) {
        uint32_t k = n - at > 1024 ? 1024 : n - at;
        int w = tcp_stream_state(0) == TCPS_OPEN && !*p->stop ? tcp_stream_write(data + at, (int)k) : -1;

        if (w < 0)
            return -1;
        if (w) {
            at += (uint32_t)w;
            quiet = now();
            if (data == p->body)
                *p->sent = at;
            continue;
        }
        if (now() - quiet > LS_NET_QUIET_MS || now() - t0 > LS_NET_ALL_MS)
            return -1;
        rest();
    }
    return 0;
}

/* the answer is whole: its Content-Length is there, or one of LoTW's own
 * two comments with the page's end */
static int whole(const uint8_t *b, uint32_t n)
{
    static const char len[] = "\r\ncontent-length:";
    uint32_t want = 0, head = 0, i, k;
    int found = 0;

    for (i = 0; i + 4 <= n && !head; i++)
        if (!memcmp(b + i, "\r\n\r\n", 4))
            head = i + 4;
    for (i = 0; i + sizeof len - 1 < head; i++) {
        for (k = 0; k < sizeof len - 1; k++)
            if ((b[i + k] >= 'A' && b[i + k] <= 'Z' ? b[i + k] + 32 : b[i + k]) != len[k])
                break;
        if (k < sizeof len - 1)
            continue;
        for (i += k; i < head && b[i] == ' '; i++)
            ;
        for (; i < head && b[i] >= '0' && b[i] <= '9' && want < 0x1000000u; i++, found = 1)
            want = want * 10 + b[i] - '0';
        break;
    }
    return found && n - head >= want;
}

int ls_net_post(const struct ls_post *p, uint8_t *reply, uint32_t cap, uint32_t *n)
{
    static const uint8_t crlf[] = "\r\n\r\n";
    char head[400];
    uint32_t t0 = now(), quiet;
    int k, r;

    *n = 0;
    *p->sent = 0;
    if ((r = up(p)) != LSN_ANSWER)
        goto out;
    if (*p->stop) {
        r = LSN_STOPPED;
        goto out;
    }
    if (p->begin(p->ctx)) {
        r = LSN_NOT_BEGUN;
        goto out;
    }
    r = LSN_LOST;                       /* from here on nobody knows until the answer */
    /* HTTP/1.0: the answer comes in one piece, not in chunks */
    k = format(head, sizeof head, "POST %s HTTP/1.0\r\nHost: %s\r\nUser-Agent: %s\r\n",
               p->host ? p->path : LS_PATH, p->host ? p->host : LS_HOST, p->host ? LS_AGENT : "ShackBox");
    if (k <= 0 || k >= (int)sizeof head - 1 || put(p, (const uint8_t *)head, (uint32_t)k, t0) ||
        (p->head && put(p, (const uint8_t *)p->head, strlen(p->head), t0)))
        goto out;
    k = format(head, sizeof head, "Content-Type: %s\r\nContent-Length: %lu\r\nConnection: close", p->type,
               (unsigned long)p->len);
    if (k <= 0 || k >= (int)sizeof head - 1 || put(p, (const uint8_t *)head, (uint32_t)k, t0) ||
        put(p, crlf, 4, t0) || put(p, p->body, p->len, t0))
        goto out;
    for (quiet = now();;) {
        int s = tcp_stream_state(0);    /* before the read: what came before the close is still read */

        k = *n < cap ? tcp_stream_read(reply + *n, (int)(cap - *n)) : 0;
        if (k > 0) {
            *n += (uint32_t)k;
            quiet = now();
            if (!whole(reply, *n) && *n < cap)
                continue;
        } else if (s == TCPS_OPEN && *n < cap && !*p->stop && now() - quiet <= LS_NET_QUIET_MS &&
                   now() - t0 <= LS_NET_ALL_MS) {
            rest();
            continue;
        }
        if (*n)
            r = LSN_ANSWER;             /* what there is of it: the caller reads it */
        break;
    }
out:
    tcp_stream_close();
    return r;
}
