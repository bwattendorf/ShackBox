/* A question to a DNS server and its answer: see dns_msg.h */
#include "dns_msg.h"
#include "lib.h"

uint32_t dns_be16(const uint8_t *p)
{
    return (uint32_t)p[0] << 8 | p[1];
}

int dns_ask(const char *name, int type, uint16_t id, uint8_t *out, int size)
{
    int n = 12, k = (int)strlen(name);

    if (!k || k >= DNS_NAME_MAX || size < 12 + k + 2 + 4)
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
        if (!len || len > 63)
            return -1;
        out[n++] = (uint8_t)len;
        memcpy(out + n, p, (uint32_t)len);
        n += len;
        p += len + (p[len] == '.');
    }
    out[n++] = 0;
    out[n++] = (uint8_t)(type >> 8);
    out[n++] = (uint8_t)type;
    out[n++] = 0;
    out[n++] = DNS_IN;
    return n;
}

/* Every pointer must go back, so it ends */
int dns_name(const uint8_t *p, int n, int at, char *d, int size)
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

int dns_head(const uint8_t *p, int n, const char *name, int type, uint16_t id, int *at, int *rcode)
{
    char got[DNS_NAME_MAX];
    int a;

    *rcode = -1;
    /* an answer (bit 15) to our question, whole (not bit 9: cut short) */
    if (n < 12 || dns_be16(p) != id || !(p[2] & 0x80) || p[2] & 0x02 || dns_be16(p + 4) != 1)
        return DNS_BAD;
    a = dns_name(p, n, 12, got, sizeof got);
    if (a < 0 || a + 4 > n || strcmp(got, name) || dns_be16(p + a) != (uint32_t)type || dns_be16(p + a + 2) != DNS_IN)
        return DNS_BAD;
    *at = a + 4;
    *rcode = p[3] & 15;
    return !*rcode ? DNS_OK : *rcode == 3 ? DNS_NONE : DNS_BAD;
}
