/* AllStar Link's registration, node look-up and link messages: see as_link.h */
#include "as_link.h"
#include "dns_msg.h"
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

static int srv_name(uint32_t node, char *d, int size)
{
    return format(d, size, "_iax._udp.%u.nodes.allstarlink.org", (unsigned)node);
}

int as_srv_query(uint32_t node, uint16_t id, uint8_t *out, int size)
{
    char name[AS_DNS_NAME];

    if (!node || node > AS_NODE_MAX)
        return -1;
    srv_name(node, name, sizeof name);
    return dns_ask(name, DNS_SRV, id, out, size);
}

int as_srv_read(const uint8_t *p, int n, uint32_t node, uint16_t id, struct as_srv *s)
{
    char want[AS_DNS_NAME], name[AS_DNS_NAME];
    int at, rr, answers, rcode, r;
    uint32_t best = 0x10000;

    memset(s, 0, sizeof *s);
    srv_name(node, want, sizeof want);
    if ((r = dns_head(p, n, want, DNS_SRV, id, &at, &rcode)) != DNS_OK)
        return r == DNS_NONE ? AS_DNS_NONE : AS_DNS_BAD;
    answers = (int)dns_be16(p + 6);
    rr = answers + (int)dns_be16(p + 8) + (int)dns_be16(p + 10);
    for (int i = 0; i < rr; i++) {
        uint32_t type, len;
        int d;

        at = dns_name(p, n, at, 0, 0);
        if (at < 0 || at + 10 > n)
            return AS_DNS_BAD;
        type = dns_be16(p + at);
        len = dns_be16(p + at + 8);
        d = at + 10;
        if (d + (int)len > n)
            return AS_DNS_BAD;
        if (i < answers && type == DNS_SRV && len >= 7 && dns_be16(p + d) < best) {
            char t[AS_DNS_NAME];

            if (dns_name(p, n, d + 6, t, sizeof t) != d + (int)len)
                return AS_DNS_BAD;
            if (t[0] && dns_be16(p + d + 4)) {      /* "." means: not offered here */
                best = dns_be16(p + d);
                s->port = (uint16_t)dns_be16(p + d + 4);
                memcpy(s->name, t, sizeof t);
            }
        }
        at = d + (int)len;
    }
    if (!s->name[0])
        return AS_DNS_NONE;
    /* the name's address, when the server sent it along */
    at = dns_name(p, n, 12, 0, 0) + 4;
    for (int i = 0; i < rr; i++) {
        int d, len;

        at = dns_name(p, n, at, name, sizeof name);
        if (at < 0)
            break;                      /* a name too long for us: ask for the address */
        d = at + 10;
        len = (int)dns_be16(p + at + 8);
        if (dns_be16(p + at) == DNS_A && dns_be16(p + at + 2) == DNS_IN && len == 4 && !strcmp(name, s->name)) {
            s->ip = dns_be16(p + d) << 16 | dns_be16(p + d + 2);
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
