/* AllStar Link's registration, node look-up and link messages: see as_link.h */
#include "as_link.h"
#include "lib.h"

/* ------------------------------------------------------------ registration */

/* @s as the inside of a JSON string at @d: its length, or -1 */
static int json_str(char *d, int size, const char *s)
{
    static const char hex[] = "0123456789abcdef";
    int n = 0;

    for (; *s; s++) {
        uint8_t c = (uint8_t)*s;

        if (n + 7 > size)
            return -1;
        if (c == '"' || c == '\\') {
            d[n++] = '\\';
            d[n++] = (char)c;
        } else if (c < 0x20) {
            d[n++] = '\\';
            d[n++] = 'u';
            d[n++] = '0';
            d[n++] = '0';
            d[n++] = hex[c >> 4];
            d[n++] = hex[c & 15];
        } else {
            d[n++] = (char)c;
        }
    }
    d[n] = 0;
    return n;
}

static int host_ok(const char *h)
{
    if (!*h)
        return 0;
    for (; *h; h++)
        if (!((*h >= 'a' && *h <= 'z') || (*h >= 'A' && *h <= 'Z') || (*h >= '0' && *h <= '9') || *h == '.' ||
              *h == '-'))
            return 0;
    return 1;
}

int as_reg_build(const struct as_cfg *c, char *out, int size)
{
    char pw[6 * AS_PW + 8], body[6 * AS_PW + 120];
    const char *host = c->host[0] ? c->host : AS_REG_HOST;
    int n = -1, b;

    if (c->node && c->pw[0] && host_ok(host) && json_str(pw, sizeof pw, c->pw) > 0) {
        b = format(body, sizeof body,
                   "{\"port\":%u,\"data\":{\"nodes\":{\"%u\":{\"node\":\"%u\",\"passwd\":\"%s\",\"remote\":0}}}}",
                   (unsigned)c->port, (unsigned)c->node, (unsigned)c->node, pw);
        if (b > 0 && b < (int)sizeof body)
            n = format(out, size,
                       "POST /v1/register HTTP/1.0\r\n"
                       "Host: %s\r\n"
                       "User-Agent: ShackBox\r\n"
                       "Content-Type: application/json\r\n"
                       "Content-Length: %d\r\n"
                       "Connection: close\r\n"
                       "\r\n"
                       "%s", host, b, body);
        if (n >= size) {
            memset(out, 0, (uint32_t)size);
            n = -1;
        }
    }
    memset(pw, 0, sizeof pw);
    memset(body, 0, sizeof body);
    /* the compiler may not leave the two memsets out */
    __asm__ volatile("" : : "r"(pw), "r"(body) : "memory");
    return n;
}

/* where @w is in @s[0..n), or -1 */
static int find(const char *s, int n, const char *w)
{
    int k = (int)strlen(w);

    for (int i = 0; i + k <= n; i++)
        if (!memcmp(s + i, w, (uint32_t)k))
            return i;
    return -1;
}

enum as_reg as_reg_read(const char *body, int n, uint32_t node, uint32_t *refresh_s)
{
    char w[24];
    int i = find(body, n, "\"refresh\""), k;
    uint32_t v = 0;

    if (i >= 0) {
        for (i += 9; i < n && (body[i] == ' ' || body[i] == ':'); i++)
            ;
        for (; i < n && body[i] >= '0' && body[i] <= '9' && v < 100000u; i++)
            v = v * 10 + (uint32_t)(body[i] - '0');
    }
    *refresh_s = !v ? AS_REFRESH_DEF : v < AS_REFRESH_MIN ? AS_REFRESH_MIN : v > AS_REFRESH_MAX ? AS_REFRESH_MAX : v;

    /* our node's message begins a string: "N words", not the end of a longer number */
    k = format(w, sizeof w, "\"%u ", (unsigned)node);
    for (int from = 0; (i = find(body + from, n - from, w)) >= 0; from += i + k) {
        const char *m = body + from + i + k;
        int left = n - (from + i + k), e = 0;

        while (e < left && m[e] != '"')
            e++;
        if (e >= 23 && !memcmp(m, "successfully registered", 23))
            return AS_REG_OK;
        if (e >= 21 && !memcmp(m, "failed authentication", 21))
            return AS_REG_BAD_LOGIN;
        if (e >= 11 && !memcmp(m, "not allowed", 11))
            return AS_REG_NOT_ALLOWED;
    }
    return AS_REG_UNCLEAR;
}

const char *as_reg_text(enum as_reg r)
{
    switch (r) {
    case AS_REG_OK:          return "registered";
    case AS_REG_BAD_LOGIN:   return "node number or password refused";
    case AS_REG_NOT_ALLOWED: return "this node number cannot register";
    case AS_REG_UNCLEAR:     return "no clear answer: trying again";
    }
    return "?";
}

uint32_t as_reg_wait(enum as_reg r, uint32_t refresh_s, int fails)
{
    uint32_t s = 30;

    if (r == AS_REG_OK)
        return refresh_s;
    if (r != AS_REG_UNCLEAR)
        return 0;
    while (--fails > 0 && s < 600)
        s *= 2;
    return s > 600 ? 600 : s;
}

/* ----------------------------------------------------------------- the DNS */

#define DNS_A   1
#define DNS_SRV 33
#define DNS_IN  1

static uint32_t be16(const uint8_t *p)
{
    return (uint32_t)p[0] << 8 | p[1];
}

static int srv_name(uint32_t node, char *d, int size)
{
    return format(d, size, "_iax._udp.%u.nodes.allstarlink.org", (unsigned)node);
}

int as_srv_query(uint32_t node, uint16_t id, uint8_t *out, int size)
{
    char name[AS_DNS_NAME];
    int k = srv_name(node, name, sizeof name), n = 12;

    if (!node || node > AS_NODE_MAX || size < 12 + k + 2 + 4)
        return -1;
    memset(out, 0, 12);
    out[0] = (uint8_t)(id >> 8);
    out[1] = (uint8_t)id;
    out[2] = 1;                         /* recursion wanted */
    out[5] = 1;                         /* one question */
    for (const char *p = name; *p;) {
        int len = 0;

        while (p[len] && p[len] != '.')
            len++;
        out[n++] = (uint8_t)len;
        memcpy(out + n, p, (uint32_t)len);
        n += len;
        p += len + (p[len] == '.');
    }
    out[n++] = 0;
    out[n++] = 0;
    out[n++] = DNS_SRV;
    out[n++] = 0;
    out[n++] = DNS_IN;
    return n;
}

/* the name at @at into @d (may be 0): where the next field is, or -1. Every
 * pointer must go back, so it ends. */
static int name_at(const uint8_t *p, int n, int at, char *d, int size)
{
    int end = -1, lowest = at, k = 0;

    for (;;) {
        int c;

        if (at >= n)
            return -1;
        c = p[at];
        if (!c) {
            if (d)
                d[k] = 0;
            return end >= 0 ? end : at + 1;
        }
        if ((c & 0xC0) == 0xC0) {
            int to;

            if (at + 1 >= n)
                return -1;
            to = (c & 0x3F) << 8 | p[at + 1];
            if (end < 0)
                end = at + 2;
            if (to >= lowest)
                return -1;
            at = lowest = to;
            continue;
        }
        if (c & 0xC0 || at + 1 + c > n)
            return -1;
        if (d) {
            if (k + c + 2 > size)
                return -1;
            if (k)
                d[k++] = '.';
            for (int i = 0; i < c; i++) {
                char x = (char)p[at + 1 + i];

                if (x <= ' ' || x > '~' || x == '.')
                    return -1;
                d[k++] = x >= 'A' && x <= 'Z' ? (char)(x + 32) : x;
            }
        }
        at += 1 + c;
    }
}

int as_srv_read(const uint8_t *p, int n, uint32_t node, uint16_t id, struct as_srv *s)
{
    char want[AS_DNS_NAME], name[AS_DNS_NAME];
    int at, rr, answers, rcode;
    uint32_t best = 0x10000;

    memset(s, 0, sizeof *s);
    /* an answer (bit 15) to our question, whole (not bit 9: cut short) */
    if (n < 12 || be16(p) != id || !(p[2] & 0x80) || p[2] & 0x02 || be16(p + 4) != 1)
        return AS_DNS_BAD;
    srv_name(node, want, sizeof want);
    at = name_at(p, n, 12, name, sizeof name);
    if (at < 0 || at + 4 > n || strcmp(name, want) || be16(p + at) != DNS_SRV)
        return AS_DNS_BAD;
    at += 4;
    rcode = p[3] & 15;
    if (rcode == 3)
        return AS_DNS_NONE;             /* no such name */
    if (rcode)
        return AS_DNS_BAD;
    answers = (int)be16(p + 6);
    rr = answers + (int)be16(p + 8) + (int)be16(p + 10);
    for (int i = 0; i < rr; i++) {
        uint32_t type, len;
        int d;

        at = name_at(p, n, at, 0, 0);
        if (at < 0 || at + 10 > n)
            return AS_DNS_BAD;
        type = be16(p + at);
        len = be16(p + at + 8);
        d = at + 10;
        if (d + (int)len > n)
            return AS_DNS_BAD;
        if (i < answers && type == DNS_SRV && len >= 7 && be16(p + d) < best) {
            char t[AS_DNS_NAME];

            if (name_at(p, n, d + 6, t, sizeof t) != d + (int)len)
                return AS_DNS_BAD;
            if (t[0] && be16(p + d + 4)) {      /* "." means: not offered here */
                best = be16(p + d);
                s->port = (uint16_t)be16(p + d + 4);
                memcpy(s->name, t, sizeof t);
            }
        }
        at = d + (int)len;
    }
    if (!s->name[0])
        return AS_DNS_NONE;
    /* the name's address, when the server sent it along */
    at = name_at(p, n, 12, 0, 0) + 4;
    for (int i = 0; i < rr; i++) {
        int d, len;

        at = name_at(p, n, at, name, sizeof name);
        if (at < 0)
            break;                      /* a name too long for us: ask for the address */
        d = at + 10;
        len = (int)be16(p + at + 8);
        if (be16(p + at) == DNS_A && be16(p + at + 2) == DNS_IN && len == 4 && !strcmp(name, s->name)) {
            s->ip = be16(p + d) << 16 | be16(p + d + 2);
            break;
        }
        at = d + len;
    }
    return AS_DNS_OK;
}

/* ------------------------------------------------------- the link messages */

static int is(const char *t, int n, const char *w)
{
    return n == (int)strlen(w) && !memcmp(t, w, (uint32_t)n);
}

enum as_text as_text_in(const char *t, int n, char *reply)
{
    int k = 0;

    reply[0] = 0;
    while (k < n && t[k])
        k++;
    n = k;                              /* up to its NUL */
    while (n > 0 && (t[n - 1] == ' ' || t[n - 1] == '\r' || t[n - 1] == '\n'))
        n--;
    if (is(t, n, "!NEWKEY!") || is(t, n, "!NEWKEY1!")) {
        memcpy(reply, t, (uint32_t)n);
        reply[n] = 0;
        return AS_TXT_KEYS;
    }
    if (n >= 8 && !memcmp(t, "!IAXKEY!", 8)) {
        format(reply, AS_TEXT_REPLY, "!IAXKEY! 1 1 0 0");
        return AS_TXT_KEYS;
    }
    if (is(t, n, AS_TEXT_DISCONNECT))
        return AS_TXT_DISCONNECT;
    if (n < 1 || (n > 1 && t[1] != ' ' && !(t[0] == 'K' && t[1] == '?')))
        return AS_TXT_OTHER;
    return t[0] == 'L' ? AS_TXT_LINKS : t[0] == 'K' ? AS_TXT_KEYED : t[0] == 'T' ? AS_TXT_TELEMETRY :
           t[0] == 'M' ? AS_TXT_MESSAGE : AS_TXT_OTHER;
}
