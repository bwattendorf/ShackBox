/* LOG SEND's one way out: see logsend_net.h */
#include "FreeRTOS.h"
#include "task.h"
#include "lib.h"
#include "logsend_net.h"
#include "tcp_stream.h"

static uint32_t now(void)
{
    return (uint32_t)(xTaskGetTickCount() * portTICK_PERIOD_MS);
}

static void rest(void)
{
    vTaskDelay(pdMS_TO_TICKS(10));
}

/* the link up: LSN_ANSWER, or why not */
static int up(const struct ls_post *p)
{
    uint32_t t0 = now();
    int s;

    /* the Wi-Fi task may hold the last link's buffers for a turn yet */
    while (tcp_stream_open(LS_HOST, 443, p->unchecked ? TCP_STREAM_TLS_UNCHECKED : TCP_STREAM_TLS, p->utc)) {
        if (*p->stop)
            return LSN_STOPPED;
        if (tcp_stream_state(0) == TCPS_NO_MEM || now() - t0 > 3000)
            return LSN_NO_NET;
        rest();
    }
    while ((s = tcp_stream_state(0)) == TCPS_OPENING) {
        if (*p->stop)
            return LSN_STOPPED;
        if (now() - t0 > TCP_STREAM_CONNECT_MS + 5000)
            return LSN_NO_NET;
        rest();
    }
    if (s == TCPS_NOT_VERIFIED)
        return LSN_NOT_CHECKED;
    if (s != TCPS_OPEN)
        return LSN_NO_NET;
    /* the owner's word is asked here once more, not left to the module */
    return tcp_stream_checked() || p->unchecked ? LSN_ANSWER : LSN_NOT_CHECKED;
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
    char head[320];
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
    if (p->begin(p->ctx, tcp_stream_checked())) {
        r = LSN_NOT_BEGUN;
        goto out;
    }
    r = LSN_LOST;                       /* from here on nobody knows until the answer */
    /* HTTP/1.0: the answer comes in one piece, not in chunks */
    k = format(head, sizeof head, "POST " LS_PATH " HTTP/1.0\r\nHost: " LS_HOST "\r\nUser-Agent: ShackBox\r\n"
               "Content-Type: %s\r\nContent-Length: %lu\r\nConnection: close", p->type,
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
