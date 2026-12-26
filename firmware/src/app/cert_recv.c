/* The certificate upload window and its one RAM buffer. See cert_recv.h. */

#include "cert_recv.h"

/* wrap-safe: 1 if tick @a is at or after tick @b */
static int reached(uint32_t a, uint32_t b)
{
    return (int32_t)(a - b) >= 0;
}

static void zero(struct cert_recv *r)
{
    uint32_t i;

    for (i = 0; i < CERT_RECV_MAX; i++)
        r->buf[i] = 0;
    r->len = 0;
    r->have = 0;
}

void cert_recv_init(struct cert_recv *r)
{
    r->deadline = 0;
    r->open = 0;
    zero(r);
}

void cert_recv_open(struct cert_recv *r, uint32_t now)
{
    zero(r);                           /* drop any earlier file */
    r->deadline = now + CERT_WIN_MS;
    if (r->deadline == 0)              /* 0 means "no window": never leave it 0 */
        r->deadline = 1;
    r->open = 1;
}

void cert_recv_close(struct cert_recv *r)
{
    r->open = 0;
    r->deadline = 0;
    zero(r);
}

void cert_recv_wipe(struct cert_recv *r)
{
    cert_recv_close(r);
}

int cert_recv_waiting(const struct cert_recv *r, uint32_t now)
{
    return r->open && !r->have && r->deadline != 0 && !reached(now, r->deadline);
}

int cert_recv_offer(struct cert_recv *r, const uint8_t *body, uint32_t len, uint32_t now)
{
    uint32_t i;

    if (!cert_recv_waiting(r, now))    /* no window, timed out, or one already held */
        return CERT_RECV_CLOSED;
    if (len == 0 || body == 0)
        return CERT_RECV_EMPTY;
    if (len > CERT_RECV_MAX)
        return CERT_RECV_TOOBIG;
    for (i = 0; i < len; i++)
        r->buf[i] = body[i];
    r->len = len;
    r->have = 1;
    r->open = 0;                       /* one file only: no more taken this window */
    return CERT_RECV_OK;
}

int cert_recv_held(const struct cert_recv *r, const uint8_t **p, uint32_t *len)
{
    if (!r->have)
        return 0;
    if (p)
        *p = r->buf;
    if (len)
        *len = r->len;
    return 1;
}

int cert_recv_tick(struct cert_recv *r, uint32_t now)
{
    if (r->open && !r->have && r->deadline != 0 && reached(now, r->deadline)) {
        cert_recv_close(r);
        return 1;
    }
    return 0;
}

uint32_t cert_recv_secs_left(const struct cert_recv *r, uint32_t now)
{
    uint32_t ms;

    if (!r->open || r->deadline == 0 || reached(now, r->deadline))
        return 0;
    ms = r->deadline - now;
    return (ms + 999u) / 1000u;
}
