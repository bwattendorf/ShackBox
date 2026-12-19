/* The M17 reflector protocol, client side: see m17net.h. */
#include "lib.h"
#include "crc.h"
#include "m17net.h"

/* base 40: 0 space, 1..26 A..Z, 27..36 0..9, 37 '-', 38 '/', 39 '.' ([V]) */
static int digit40(char c)
{
    if (c >= 'a' && c <= 'z')
        c = (char)(c - 'a' + 'A');
    if (c == ' ')
        return 0;
    if (c >= 'A' && c <= 'Z')
        return c - 'A' + 1;
    if (c >= '0' && c <= '9')
        return c - '0' + 27;
    if (c == '-')
        return 37;
    if (c == '/')
        return 38;
    if (c == '.')
        return 39;
    return -1;
}

int m17n_call6(const char *call, uint8_t out[6])
{
    uint64_t v = 0, w = 1;
    int n = (int)strlen(call);

    memset(out, 0, 6);
    if (n < 1 || n > 9)
        return -1;
    for (int i = 0; i < n; i++, w *= 40) {
        int d = digit40(call[i]);

        if (d < 0)
            return -1;
        v += (uint64_t)d * w;
    }
    for (int i = 0; i < 6; i++)
        out[i] = (uint8_t)(v >> (40 - 8 * i));
    return 0;
}

int m17n_conn(uint8_t out[M17N_CONN_LEN], const uint8_t call6[6], char module)
{
    memcpy(out, "CONN", 4);
    memcpy(out + 4, call6, 6);
    out[10] = (uint8_t)module;
    return M17N_CONN_LEN;
}

static int tag_call(uint8_t *out, const char *tag, const uint8_t call6[6])
{
    memcpy(out, tag, 4);
    memcpy(out + 4, call6, 6);
    return M17N_CALL_LEN;
}

int m17n_pong(uint8_t out[M17N_CALL_LEN], const uint8_t call6[6])
{
    return tag_call(out, "PONG", call6);
}

int m17n_disc(uint8_t out[M17N_CALL_LEN], const uint8_t call6[6])
{
    return tag_call(out, "DISC", call6);
}

int m17n_stream(uint8_t out[M17N_STREAM_LEN], uint16_t id, const uint8_t lich[M17N_LICH_LEN], uint16_t fn, int last,
                const uint8_t payload[M17N_PAYLOAD])
{
    uint16_t c;

    fn &= 0x7FFF;
    if (last)
        fn |= M17N_LAST;
    memcpy(out, "M17 ", 4);
    out[4] = (uint8_t)(id >> 8);
    out[5] = (uint8_t)id;
    memcpy(out + 6, lich, M17N_LICH_LEN);
    out[34] = (uint8_t)(fn >> 8);
    out[35] = (uint8_t)fn;
    memcpy(out + 36, payload, M17N_PAYLOAD);
    c = crc16(&CRC16_M17, out, 52);
    out[52] = (uint8_t)(c >> 8);
    out[53] = (uint8_t)c;
    return M17N_STREAM_LEN;
}

enum m17n_kind m17n_parse(const uint8_t *p, int n, struct m17n_stream *s)
{
    if (n < 4)
        return M17N_JUNK;
    if (n == M17N_STREAM_LEN && !memcmp(p, "M17 ", 4)) {
        uint16_t fn;

        if (crc16(&CRC16_M17, p, 52) != ((uint16_t)p[52] << 8 | p[53]))
            return M17N_JUNK;
        fn = (uint16_t)(p[34] << 8 | p[35]);
        s->id = (uint16_t)(p[4] << 8 | p[5]);
        s->lich = p + 6;
        s->fn = fn & 0x7FFF;
        s->last = fn & M17N_LAST ? 1 : 0;
        s->payload = p + 36;
        return M17N_STREAM;
    }
    if (n == 4 && !memcmp(p, "ACKN", 4))
        return M17N_ACKN;
    if (n == 4 && !memcmp(p, "NACK", 4))
        return M17N_NACK;
    if (n == M17N_CALL_LEN && !memcmp(p, "PING", 4))
        return M17N_PING;
    if (n == M17N_CALL_LEN && !memcmp(p, "PONG", 4))
        return M17N_PONG;
    if (n == M17N_CALL_LEN && !memcmp(p, "DISC", 4))
        return M17N_DISC;
    if (n == 4 && !memcmp(p, "DISC", 4))        /* a bare one: taken the same */
        return M17N_DISC;
    return M17N_JUNK;
}

/* ------------------------------------------------------------ the link */

void m17l_init(struct m17l *l)
{
    memset(l, 0, sizeof *l);
    l->why = "";
}

void m17l_want(struct m17l *l, int want, const char *call, char mod)
{
    uint8_t c6[6];

    if (!want || !call || m17n_call6(call, c6) || mod < 'A' || mod > 'Z') {
        l->want = 0;
        return;
    }
    if (l->want && !memcmp(c6, l->want_call6, 6) && mod == l->want_mod)
        return;
    l->want = 1;
    memcpy(l->want_call6, c6, 6);
    l->want_mod = mod;
    if (l->state == M17L_LINKED || l->state == M17L_LINKING)
        l->relink = 1;
}

static void fail(struct m17l *l, uint32_t now, const char *why)
{
    uint32_t wait = l->backoff ? l->backoff * 2 : M17L_BACKOFF_MS;

    if (wait > M17L_BACKOFF_MAX)
        wait = M17L_BACKOFF_MAX;
    l->backoff = wait;
    l->state = M17L_WAITING;
    l->why = why;
    l->retry_at = now + wait;
    l->tries = 0;
}

static int conn(struct m17l *l, uint32_t now, uint8_t *out)
{
    memcpy(l->call6, l->want_call6, 6);
    l->mod = l->want_mod;
    l->state = M17L_LINKING;
    l->sent_at = now;
    l->tries++;
    return m17n_conn(out, l->call6, l->mod);
}

int m17l_step(struct m17l *l, uint32_t now, int net, uint8_t *out)
{
    int up = l->state == M17L_LINKED || l->state == M17L_LINKING;

    if (!l->want || l->relink) {
        l->relink = 0;
        l->pong_due = 0;
        if (!up) {
            if (!l->want)
                l->state = M17L_OFF;
            return 0;
        }
        l->state = l->want ? M17L_NO_NET : M17L_OFF;
        return m17n_disc(out, l->call6);
    }
    if (!net) {
        if (l->state != M17L_WAITING)
            l->state = M17L_NO_NET;
        return 0;
    }
    if (l->pong_due) {
        l->pong_due = 0;
        if (l->state == M17L_LINKED) {
            l->pongs++;
            l->sent_at = now;
            return m17n_pong(out, l->call6);
        }
    }
    switch (l->state) {
    case M17L_OFF:
    case M17L_NO_NET:
        l->tries = 0;
        return conn(l, now, out);
    case M17L_WAITING:
        if ((int32_t)(now - l->retry_at) < 0)
            return 0;
        l->tries = 0;
        return conn(l, now, out);
    case M17L_LINKING:
        if (now - l->sent_at < M17L_ANSWER_MS)
            return 0;
        if (l->tries >= M17L_TRIES) {
            fail(l, now, "no answer from the reflector");
            return 0;
        }
        return conn(l, now, out);
    case M17L_LINKED:
        if (now - l->heard_at >= M17L_SILENT_MS) {
            l->losses++;
            fail(l, now, "link lost (no PING)");
        }
        return 0;
    }
    return 0;
}

void m17l_heard(struct m17l *l, uint32_t now, enum m17n_kind k)
{
    if (k == M17N_JUNK || l->state == M17L_OFF || l->state == M17L_NO_NET)
        return;
    if (l->state == M17L_WAITING && k != M17N_ACKN)
        return;
    l->heard_at = now;
    switch (k) {
    case M17N_ACKN:
        if (l->state == M17L_LINKING) {
            l->state = M17L_LINKED;
            l->links++;
            l->backoff = 0;
            l->tries = 0;
            l->why = "";
        }
        break;
    case M17N_NACK:
        l->nacks++;
        fail(l, now, "refused by the reflector (module?)");
        break;
    case M17N_PING:
        l->pong_due = 1;
        break;
    case M17N_DISC:
        if (l->state == M17L_LINKED || l->state == M17L_LINKING)
            fail(l, now, "the reflector disconnected us");
        break;
    default:
        break;
    }
}

int m17l_disc_now(struct m17l *l, uint8_t out[M17N_CALL_LEN])
{
    int up = l->state == M17L_LINKED || l->state == M17L_LINKING;

    l->state = M17L_OFF;
    l->want = 0;
    l->relink = 0;
    l->pong_due = 0;
    return up ? m17n_disc(out, l->call6) : 0;
}
