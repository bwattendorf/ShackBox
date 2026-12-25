/* web_guard.h */
#include "web_guard.h"

static int end_of(char c)
{
    return !c || c == '\r' || c == '\n';
}

static char lower(char c)
{
    return c >= 'A' && c <= 'Z' ? (char)(c + 32) : c;
}

/* the length of @v up to its line's end, blanks at its end left out */
static int value_len(const char *v)
{
    int n = 0;

    while (!end_of(v[n]))
        n++;
    while (n && (v[n - 1] == ' ' || v[n - 1] == '\t'))
        n--;
    return n;
}

/* @n bytes of @h without a ":PORT" at the end: its length */
static int host_part(const char *h, int n)
{
    for (int i = n - 1; i >= 0 && h[i] != ']'; i--)
        if (h[i] == ':')
            return i;
    return n;
}

static int ipv4(const char *h, int n)
{
    int parts = 0, digits = 0, v = 0;

    for (int i = 0; i <= n; i++) {
        if (i == n || h[i] == '.') {
            if (!digits || v > 255)
                return 0;
            parts++;
            digits = v = 0;
        } else if (h[i] >= '0' && h[i] <= '9' && digits < 3) {
            v = v * 10 + (h[i] - '0');
            digits++;
        } else {
            return 0;
        }
    }
    return parts == 4;
}

/* names no one can register on the Internet: a home network's own */
static const char *const home_tld[] = {
    ".local", ".lan", ".home", ".home.arpa", ".internal", ".localdomain",
};

int web_guard_host_ok(const char *host)
{
    int n, dot = 0;

    if (!host)
        return 1;
    while (*host == ' ')
        host++;
    n = host_part(host, value_len(host));
    if (n <= 0)
        return 0;
    if (ipv4(host, n))
        return 1;
    for (int i = 0; i < n; i++) {
        char c = lower(host[i]);

        if (c == '.')
            dot = 1;
        else if (!(c >= 'a' && c <= 'z') && !(c >= '0' && c <= '9') && c != '-')
            return 0;                   /* an IPv6 literal, or not a name */
    }
    if (!dot)
        return 1;                       /* "ic705": the network's own name for it */
    if (host[n - 1] == '.')
        n--;                            /* "ic705.local." */
    for (unsigned t = 0; t < sizeof home_tld / sizeof home_tld[0]; t++) {
        int k = 0, i;

        while (home_tld[t][k])
            k++;
        if (n <= k || host[n - k - 1] == '.')
            continue;                   /* ".local" alone, "x..local" */
        for (i = 0; i < k && lower(host[n - k + i]) == home_tld[t][i]; i++)
            ;
        if (i == k)
            return 1;
    }
    return 0;
}

/* 1 if the @n bytes at @a are those at @b, case ignored */
static int same(const char *a, const char *b, int n)
{
    for (int i = 0; i < n; i++)
        if (lower(a[i]) != lower(b[i]))
            return 0;
    return 1;
}

int web_guard_same_origin(const char *host, const char *origin, const char *fetch_site)
{
    if (fetch_site) {
        int n;

        while (*fetch_site == ' ')
            fetch_site++;
        n = value_len(fetch_site);
        if (!(n == 11 && same(fetch_site, "same-origin", 11)) && !(n == 4 && same(fetch_site, "none", 4)))
            return 0;                   /* same-site, cross-site, or not known */
    }
    if (origin) {
        int n, hn, k;

        while (*origin == ' ')
            origin++;
        n = value_len(origin);
        if (n < 8 || !same(origin, "http://", 7) || !host)
            return 0;                   /* "null", https:// (the radio serves only http), ... */
        while (*host == ' ')
            host++;
        hn = value_len(host);
        k = n - 7;
        if (k && origin[7 + k - 1] == '/')
            k--;
        /* the radio is on port 80: Host and Origin both without a port,
         * or the same one */
        if (k != hn || !same(origin + 7, host, hn))
            return 0;
    }
    return 1;
}

int web_guard_open(const char *secret)
{
    return secret && secret[0];
}

int web_guard_secret_eq(const char *typed, const char *secret)
{
    unsigned ta = 0, sa = 0, diff;

    while (typed[ta])
        ta++;
    while (secret[sa])
        sa++;
    diff = ta ^ sa;
    for (unsigned i = 0; i < ta; i++)
        diff |= (unsigned char)typed[i] ^ (unsigned char)(sa ? secret[i % sa] : 0);
    return diff == 0;
}

int web_guard_cookie(const char *cookie, const char *name, char *out, int size)
{
    int nl = 0;

    while (name[nl])
        nl++;
    if (size > 0)
        out[0] = 0;
    if (!cookie || size <= 0)
        return 0;
    while (!end_of(*cookie)) {
        const char *p = cookie;
        int i = 0;

        while (*p == ' ' || *p == '\t')
            p++;
        while (i < nl && p[i] == name[i])
            i++;
        if (i == nl && p[nl] == '=') {
            const char *v = p + nl + 1;
            int k = 0;

            while (!end_of(v[k]) && v[k] != ';')
                k++;
            if (k >= size)
                return 0;               /* would not fit: no partial token */
            for (i = 0; i < k; i++)
                out[i] = v[i];
            out[k] = 0;
            return 1;
        }
        while (!end_of(*cookie) && *cookie != ';')      /* to the next pair */
            cookie++;
        if (*cookie == ';')
            cookie++;
    }
    return 0;
}

int web_guard_http_line(const char *p, int n)
{
    static const char *const methods[] = {
        "GET ", "POST ", "PUT ", "HEAD ", "OPTIONS ", "DELETE ", "PATCH ", "CONNECT ", "TRACE ",
    };

    for (unsigned m = 0; m < sizeof methods / sizeof methods[0]; m++) {
        int k = 0;

        while (methods[m][k] && k < n && p[k] == methods[m][k])
            k++;
        if (methods[m][k])
            continue;
        for (int i = k; i + 6 <= n && p[i] != '\r' && p[i] != '\n'; i++)
            if (p[i] == ' ' && p[i + 1] == 'H' && p[i + 2] == 'T' && p[i + 3] == 'T' &&
                p[i + 4] == 'P' && p[i + 5] == '/')
                return 1;
    }
    return 0;                           /* ("GET LOG.TXT", typed: the console's get) */
}

/* --- the login throttle (finding 2) and the page token (finding 3) --- */

unsigned web_throttle_wait(unsigned fails)
{
    unsigned w = WEB_THROTTLE_BASE_MS;

    if (!fails)
        return 0;
    for (unsigned i = 1; i < fails; i++) {
        if (w >= WEB_THROTTLE_MAX_MS)
            return WEB_THROTTLE_MAX_MS;
        w <<= 1;                        /* w < MAX here, so no overflow */
    }
    return w > WEB_THROTTLE_MAX_MS ? WEB_THROTTLE_MAX_MS : w;
}

int web_throttle_allow(const struct web_throttle *t, unsigned now)
{
    if (!t->fails)
        return 1;
    return now - t->last_ms >= web_throttle_wait(t->fails);
}

void web_throttle_fail(struct web_throttle *t, unsigned now)
{
    if (t->fails < WEB_THROTTLE_FAILS_MAX)
        t->fails++;
    t->last_ms = now;
}

void web_throttle_ok(struct web_throttle *t)
{
    t->fails = 0;
    t->last_ms = 0;
}

unsigned web_token_from(const unsigned char r[4])
{
    unsigned t = (unsigned)r[0] | (unsigned)r[1] << 8 |
                 (unsigned)r[2] << 16 | (unsigned)r[3] << 24;

    return t ? t : 1u;                  /* all 32 bits; never 0 */
}
