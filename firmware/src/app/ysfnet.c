/* The YSF reflector protocol, client side: see ysfnet.h. */
#include "lib.h"
#include "ysfnet.h"

int ysfn_call10(const char *call, char out[YSFN_CALL + 1])
{
    int n = (int)strlen(call);

    memset(out, 0, YSFN_CALL + 1);
    if (n < 1 || n > YSFN_CALL)
        return -1;
    for (int i = 0; i < YSFN_CALL; i++) {
        char c = i < n ? call[i] : ' ';

        if (c >= 'a' && c <= 'z')
            c = (char)(c - 'a' + 'A');
        if ((uint8_t)c < 0x20 || (uint8_t)c > 0x7E) {
            memset(out, 0, YSFN_CALL + 1);
            return -1;
        }
        out[i] = c;
    }
    return 0;
}

static int tag_call(uint8_t *out, const char *tag, const char call10[YSFN_CALL])
{
    memcpy(out, tag, 4);
    memcpy(out + 4, call10, YSFN_CALL);
    return YSFN_POLL_LEN;
}

int ysfn_poll(uint8_t out[YSFN_POLL_LEN], const char call10[YSFN_CALL])
{
    return tag_call(out, "YSFP", call10);
}

int ysfn_unlink(uint8_t out[YSFN_POLL_LEN], const char call10[YSFN_CALL])
{
    return tag_call(out, "YSFU", call10);
}

void ysfn_pack(const uint8_t dib[YSFN_DIBITS], uint8_t out[YSFN_FRAME])
{
    for (int i = 0; i < YSFN_FRAME; i++)
        out[i] = (uint8_t)((dib[4 * i] & 3) << 6 | (dib[4 * i + 1] & 3) << 4 | (dib[4 * i + 2] & 3) << 2 |
                           (dib[4 * i + 3] & 3));
}

void ysfn_unpack(const uint8_t in[YSFN_FRAME], uint8_t dib[YSFN_DIBITS])
{
    for (int i = 0; i < YSFN_FRAME; i++) {
        dib[4 * i] = in[i] >> 6 & 3;
        dib[4 * i + 1] = in[i] >> 4 & 3;
        dib[4 * i + 2] = in[i] >> 2 & 3;
        dib[4 * i + 3] = in[i] & 3;
    }
}

/* 10 characters from @s, space padded, cut */
static void field10(uint8_t *p, const char *s)
{
    int i = 0;

    for (; s && s[i] && i < YSFN_CALL; i++)
        p[i] = (uint8_t)s[i] >= 0x20 && (uint8_t)s[i] <= 0x7E ? (uint8_t)s[i] : ' ';
    for (; i < YSFN_CALL; i++)
        p[i] = ' ';
}

/* 10 bytes as text, trailing spaces (and NULs) cut */
static void text10(const uint8_t *p, char out[YSFN_CALL + 1])
{
    int n = YSFN_CALL;

    for (int i = 0; i < YSFN_CALL; i++)
        out[i] = (uint8_t)p[i] >= 0x20 && (uint8_t)p[i] <= 0x7E ? (char)p[i] : ' ';
    while (n > 0 && out[n - 1] == ' ')
        n--;
    out[n] = 0;
}

int ysfn_data(uint8_t out[YSFN_DATA_LEN], const char *gw, const char *src, const char *dst, uint8_t counter, int end,
              const uint8_t frame[YSFN_FRAME])
{
    memcpy(out, "YSFD", 4);
    field10(out + 4, gw);
    field10(out + 14, src);
    field10(out + 24, dst);
    out[34] = (uint8_t)((counter & 0x7F) << 1 | (end ? 1 : 0));
    memcpy(out + 35, frame, YSFN_FRAME);
    return YSFN_DATA_LEN;
}

enum ysfn_kind ysfn_parse(const uint8_t *p, int n, char room[YSFN_CALL + 1], struct ysfn_data *d)
{
    if (n < 4)
        return YSFN_JUNK;
    if (!memcmp(p, "YSFP", 4)) {
        if (n != YSFN_POLL_LEN)
            return YSFN_JUNK;
        text10(p + 4, room);
        return YSFN_POLL;
    }
    if (!memcmp(p, "YSFD", 4)) {
        if (n < 5 || n > 200)
            return YSFN_JUNK;
        if (n == YSFN_DATA_LEN) {
            text10(p + 4, d->gw);
            text10(p + 14, d->src);
            text10(p + 24, d->dst);
            d->counter = p[34] >> 1;
            d->end = p[34] & 1;
            d->frame = p + 35;
            return YSFN_DATA;
        }
        if (n >= 35 && (p[34] & 1))
            return YSFN_END;
        return YSFN_JUNK;               /* another size: not one we can read */
    }
    return YSFN_JUNK;
}

/* ------------------------------------------------------------ the link */

void ysfl_init(struct ysfl *l)
{
    memset(l, 0, sizeof *l);
    l->why = "";
}

void ysfl_want(struct ysfl *l, int want, const char *call)
{
    char c[YSFN_CALL + 1];

    if (!want || !call || ysfn_call10(call, c)) {
        l->want = 0;
        return;
    }
    if (l->want && !memcmp(c, l->want_call, YSFN_CALL))
        return;
    l->want = 1;
    memcpy(l->want_call, c, sizeof c);
    if (l->state == YSFL_LINKED || l->state == YSFL_LINKING)
        l->relink = 1;
}

static void fail(struct ysfl *l, uint32_t now, const char *why)
{
    uint32_t wait = l->backoff ? l->backoff * 2 : YSFL_BACKOFF_MS;

    if (wait > YSFL_BACKOFF_MAX)
        wait = YSFL_BACKOFF_MAX;
    l->backoff = wait;
    l->state = YSFL_WAITING;
    l->room[0] = 0;
    l->why = why;
    l->retry_at = now + wait;
    l->tries = 0;
}

static int poll_(struct ysfl *l, uint32_t now, uint8_t *out)
{
    memcpy(l->call10, l->want_call, sizeof l->call10);
    if (l->state != YSFL_LINKED) {
        l->state = YSFL_LINKING;
        l->tries++;
    } else {
        l->polls++;
    }
    l->sent_at = now;
    return ysfn_poll(out, l->call10);
}

int ysfl_step(struct ysfl *l, uint32_t now, int net, uint8_t *out)
{
    int up = l->state == YSFL_LINKED || l->state == YSFL_LINKING;

    if (!l->want || l->relink) {
        l->relink = 0;
        l->room[0] = 0;
        if (!up) {
            if (!l->want)
                l->state = YSFL_OFF;
            return 0;
        }
        l->state = l->want ? YSFL_NO_NET : YSFL_OFF;
        return ysfn_unlink(out, l->call10);
    }
    if (!net) {
        if (l->state != YSFL_WAITING)
            l->state = YSFL_NO_NET;
        l->room[0] = 0;
        return 0;
    }
    switch (l->state) {
    case YSFL_OFF:
    case YSFL_NO_NET:
        l->tries = 0;
        return poll_(l, now, out);
    case YSFL_WAITING:
        if ((int32_t)(now - l->retry_at) < 0)
            return 0;
        l->tries = 0;
        l->state = YSFL_NO_NET;
        return poll_(l, now, out);
    case YSFL_LINKING:
        if (now - l->sent_at < YSFL_ANSWER_MS)
            return 0;
        if (l->tries >= YSFL_TRIES) {
            fail(l, now, "no answer from the reflector");
            return 0;
        }
        return poll_(l, now, out);
    case YSFL_LINKED:
        if (now - l->heard_at >= YSFL_SILENT_MS) {
            l->losses++;
            fail(l, now, "link lost (no answer to polls)");
            return 0;
        }
        if (now - l->sent_at >= YSFL_POLL_MS)
            return poll_(l, now, out);
        return 0;
    }
    return 0;
}

void ysfl_heard(struct ysfl *l, uint32_t now, enum ysfn_kind k, const char *room)
{
    if (k == YSFN_JUNK || (l->state != YSFL_LINKING && l->state != YSFL_LINKED))
        return;
    l->heard_at = now;
    if (k == YSFN_POLL) {
        if (room)
            format(l->room, sizeof l->room, "%s", room);
        if (l->state == YSFL_LINKING) {
            l->state = YSFL_LINKED;
            l->links++;
            l->backoff = 0;
            l->tries = 0;
            l->why = "";
        }
    }
}

int ysfl_unlink_now(struct ysfl *l, uint8_t out[YSFN_POLL_LEN])
{
    int up = l->state == YSFL_LINKED || l->state == YSFL_LINKING;

    l->state = YSFL_OFF;
    l->want = 0;
    l->relink = 0;
    l->room[0] = 0;
    return up ? ysfn_unlink(out, l->call10) : 0;
}
