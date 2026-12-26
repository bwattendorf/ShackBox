/* The hotspot's second and third networks: see hs_nets.h */
#include "lib.h"
#include "hs_core.h"
#include "hs_nets.h"

static int up(int c)
{
    return c >= 'a' && c <= 'z' ? c - 'a' + 'A' : c;
}

/* @s begins with @word (any case): its length, else 0 */
static int starts(const char *s, const char *word)
{
    int k = 0;

    for (; word[k]; k++)
        if (up(s[k]) != word[k])
            return 0;
    return k;
}

static int is(const char *s, const char *word)
{
    int k = starts(s, word);

    return k && !s[k];
}

/* digits, 1..@max: 0 and the value */
static int number(const char *t, uint32_t max, uint32_t *v)
{
    *v = 0;
    if (!*t)
        return -1;
    for (; *t; t++) {
        uint32_t d = (uint32_t)(*t - '0');

        if (d > 9 || *v > (max - d) / 10)
            return -1;
        *v = *v * 10 + d;
    }
    return *v ? 0 : -1;
}

static int net_word(const char *t)
{
    static const struct { const char *w; uint8_t net; } n[] = {
        { "DMR", HSN_DMR }, { "YSF", HSN_YSF }, { "M17", HSN_M17 }, { "DEXTRA", HSN_DEXTRA },
        { "D-STAR", HSN_DEXTRA }, { "DSTAR", HSN_DEXTRA }, { "P25", HSN_P25 }, { "NXDN", HSN_NXDN },
    };

    for (unsigned i = 0; i < sizeof n / sizeof n[0]; i++)
        if (is(t, n[i].w))
            return n[i].net;
    return HSN_OFF;
}

/* a host, an address or a list's name into @out (40 bytes) */
static int server(const char *t, char *out)
{
    int n = 0;

    for (; t[n]; n++) {
        int c = up(t[n]);

        if (n >= 39 || !((c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '.' || c == '-' || c == '_'))
            return -1;
        out[n] = t[n];
    }
    out[n] = 0;
    return n ? 0 : -1;
}

/* "91", or "9990P" a private call */
static int talk_group(char *t, uint32_t *tg)
{
    int n = (int)strlen(t), priv = n > 1 && up(t[n - 1]) == 'P';

    if (priv)
        t[n - 1] = 0;
    if (number(t, 16776415, tg))
        return -1;
    if (priv)
        *tg |= HSX_TG_PRIVATE;
    return 0;
}

/* one word after the server (or of NET1's) */
static int word(struct hs_xnet *x, int first, char *t)
{
    uint32_t v;
    int k;

    if (is(t, "DEFAULT")) {
        x->is_default = 1;
        return HSX_OK_LINE;
    }
    if ((k = starts(t, "PREFIX=")) != 0)
        return number(t + k, 9999999, &x->prefix) ? HSX_BAD_PREFIX : HSX_OK_LINE;
    if (first)
        return HSX_BAD_WORD;            /* NET1 is SETUP's: nothing else here */
    if ((k = starts(t, "TG=")) != 0)
        return talk_group(t + k, &x->tg) ? HSX_BAD_TG : HSX_OK_LINE;
    if ((k = starts(t, "MOD=")) != 0) {
        if (up(t[k]) < 'A' || up(t[k]) > 'Z' || t[k + 1])
            return HSX_BAD_MOD;
        x->mod = (char)up(t[k]);
        return HSX_OK_LINE;
    }
    if ((k = starts(t, "SLOT=")) != 0) {
        if ((t[k] != '1' && t[k] != '2') || t[k + 1])
            return HSX_BAD_WORD;
        x->slot = (uint8_t)(t[k] - '0');
        return HSX_OK_LINE;
    }
    if ((k = starts(t, "HOST=")) != 0)
        return server(t + k, x->host) ? HSX_BAD_SERVER : HSX_OK_LINE;
    if (t[0] >= '0' && t[0] <= '9') {
        if (number(t, 65535, &v))
            return HSX_BAD_PORT;
        x->port = (uint16_t)v;
        return HSX_OK_LINE;
    }
    return HSX_BAD_WORD;
}

/* the line's next field (to a comma or the end), its spaces off, into @f:
 * where the next begins; a field too long is cut (so it never reads) */
static int field(const char *s, int at, int n, char *f, int size)
{
    int k = 0;

    while (at < n && (s[at] == ' ' || s[at] == '\t'))
        at++;
    for (; at < n && s[at] != ','; at++)
        if (k < size - 1)
            f[k++] = s[at];
    while (k && (f[k - 1] == ' ' || f[k - 1] == '\t'))
        k--;
    f[k] = 0;
    return at + 1;
}

static int options(struct hs_xnet *x, const char *s, int n)
{
    if (n >= (int)sizeof x->opts)
        return HSX_BAD_OPTIONS;
    for (int i = 0; i < n; i++)
        if ((unsigned char)s[i] < 0x20 || (unsigned char)s[i] > 0x7E)
            return HSX_BAD_OPTIONS;
    memcpy(x->opts, s, (unsigned)n);
    x->opts[n] = 0;
    return HSX_OK_LINE;
}

/* a line: which network's (0..2) and it read into @x, or -1 not a NET line */
static int line(const char *s, int n, struct hs_xnet *x)
{
    char f[48];
    int at = 0, which, i = 0, k;

    while (at < n && (s[at] == ' ' || s[at] == '\t'))
        at++;
    if (n - at < 5 || up(s[at]) != 'N' || up(s[at + 1]) != 'E' || up(s[at + 2]) != 'T' || s[at + 3] < '1' ||
        s[at + 3] > '3')
        return -1;
    which = s[at + 3] - '1';
    for (at += 4; at < n && (s[at] == ' ' || s[at] == '\t');)
        at++;
    if (at >= n || s[at] != '=')
        return -1;
    at++;
    while (n > at && (s[n - 1] == ' ' || s[n - 1] == '\t' || s[n - 1] == ','))
        n--;
    memset(x, 0, sizeof *x);
    x->have = 1;
    x->slot = 2;
    x->mod = 'A';
    for (i = which ? 0 : 2; at < n && !x->bad; i++) {
        int from = at;

        at = field(s, at, n, f, sizeof f);
        if (i == 0) {
            x->net = (uint8_t)net_word(f);
            if (!x->net)
                x->bad = HSX_BAD_NET;
        } else if (i == 1) {
            if (server(f, x->server))
                x->bad = HSX_BAD_SERVER;
        } else if ((k = starts(f, "OPTIONS=")) != 0 && which) {
            while (from < n && s[from] != '=')
                from++;
            x->bad = (uint8_t)options(x, s + from + 1, n - from - 1);
            at = n;                     /* to the line's end */
        } else {
            x->bad = (uint8_t)word(x, !which, f);
        }
    }
    if (which && !x->bad && i < 2)
        x->bad = i ? HSX_BAD_SERVER : HSX_BAD_NET;
    return which;
}

int hs_nets_read(const char *text, int n, struct hs_xnet out[HS_LINK_N])
{
    int got = 0;

    memset(out, 0, HS_LINK_N * sizeof *out);
    for (int at = 0; at < n;) {
        int e = at, len, w;
        struct hs_xnet x;

        while (e < n && text[e] != '\n')
            e++;
        len = e - at;
        if (len && text[at + len - 1] == '\r')
            len--;
        if ((w = line(text + at, len, &x)) >= 0) {
            out[w] = x;
            got++;
        }
        at = e + 1;
    }
    return got;
}

const char *hs_xnet_why(int bad)
{
    static const char *const t[HSX_BAD_N] = {
        [HSX_OK_LINE] = "",
        [HSX_BAD_NET] = "HOTSPOT.TXT: unknown network",
        [HSX_BAD_SERVER] = "HOTSPOT.TXT: bad server name",
        [HSX_BAD_PORT] = "HOTSPOT.TXT: bad port",
        [HSX_BAD_TG] = "HOTSPOT.TXT: bad TG",
        [HSX_BAD_PREFIX] = "HOTSPOT.TXT: bad PREFIX",
        [HSX_BAD_MOD] = "HOTSPOT.TXT: bad MOD",
        [HSX_BAD_WORD] = "HOTSPOT.TXT: a word not known",
        [HSX_BAD_OPTIONS] = "HOTSPOT.TXT: bad OPTIONS",
        [HSX_TWO_DEFAULTS] = "two DEFAULT networks",
        [HSX_TWO_DSTAR] = "only one D-STAR link at a time",
        [HSX_TWO_P25] = "only one P25 link at a time",
        [HSX_TWO_NXDN] = "only one NXDN link at a time",
        [HSX_SAME_TG] = "another network has this TG",
        [HSX_SAME_SERVER] = "the same server twice",
        [HSX_NO_LINE] = "no NET line in HOTSPOT.TXT",
    };

    return bad >= 0 && bad < HSX_BAD_N ? t[bad] : "?";
}

int hs_nets_count(const struct settings *s)
{
    return s->hsx_links == HSX_LINKS_3 ? 3 : s->hsx_links == HSX_LINKS_2 ? 2 : 1;
}

void hs_nets_settings(struct settings *s, const struct hs_xnet *x)
{
    s->hsx_net = x->net == HSN_DEXTRA ? 0 : x->net;
    memset(s->hsx_host, 0, sizeof s->hsx_host);
    memset(s->hsx_pass, 0, sizeof s->hsx_pass);         /* SETUP's is network 1's server's */
    memset(s->hsx_opts, 0, sizeof s->hsx_opts);
    memset(s->hs_ref, 0, sizeof s->hs_ref);
    memset(s->hs_host, 0, sizeof s->hs_host);
    if (x->net == HSN_DEXTRA) {
        for (unsigned i = 0; i < sizeof s->hs_ref - 1 && x->server[i]; i++)
            s->hs_ref[i] = (char)up(x->server[i]);
        memcpy(s->hs_host, x->host, strlen(x->host));
        s->hs_mod = (uint8_t)x->mod;
    } else {
        memcpy(s->hsx_host, x->server, strlen(x->server));
    }
    s->hsx_port = x->port;
    s->hsx_tg = x->tg;
    s->hsx_slot = x->slot;
    s->hsx_mod = (uint8_t)x->mod;
    memcpy(s->hsx_opts, x->opts, strlen(x->opts));
}

static int same_text_any_case(const char *a, const char *b)
{
    while (*a && up(*a) == up(*b))
        a++, b++;
    return up(*a) == up(*b);
}

/* network 1's, as hs_net.c hs_net_of */
static int net1_of(const struct settings *s)
{
    return s->hsx_net == HSN_DMR || s->hsx_net == HSN_YSF || s->hsx_net == HSN_M17 || s->hsx_net == HSN_P25 ||
                   s->hsx_net == HSN_NXDN
               ? s->hsx_net
               : HSN_DEXTRA;
}

/* two servers of network @net are one: no port is the network's own; for a
 * bare name REFLECT.CSV's, which is not known here: whatever the other says */
static int same_server(int net, const char *a, uint16_t pa, const char *b, uint16_t pb)
{
    uint16_t own = !strchr(a, '.') ? 0 : net == HSN_DMR ? HS_DMR_PORT : net == HSN_YSF ? HS_YSF_PORT : HS_M17_PORT;

    if (!same_text_any_case(a, b))
        return 0;
    pa = pa ? pa : own;
    pb = pb ? pb : own;
    return pa == pb || !pa || !pb;
}

/* network @i against the ones before it that run */
static int clash(const struct settings *s, const struct hs_xnet *x, const struct hs_links *ls, int i)
{
    uint16_t port1 = s->hsx_port;

    for (int j = 0; j < i; j++) {
        const char *srv = j ? x[j].server : s->hsx_host;
        uint16_t port = j ? x[j].port : port1;

        if (ls->l[j].net == HSN_OFF)
            continue;
        if (x[i].is_default && ls->l[j].is_default)
            return HSX_TWO_DEFAULTS;
        if (ls->l[j].net != x[i].net)
            continue;
        if (x[i].net == HSN_DEXTRA)
            return HSX_TWO_DSTAR;       /* DExtra answers go to port 30001: one socket has it */
        if (x[i].net == HSN_P25)
            return HSX_TWO_P25;         /* one session each in the library */
        if (x[i].net == HSN_NXDN)
            return HSX_TWO_NXDN;
        if (same_server(x[i].net, srv, port, x[i].server, x[i].port))
            return HSX_SAME_SERVER;
        if (x[i].net == HSN_DMR && x[i].tg && (x[i].tg & ~HSX_TG_PRIVATE) == ls->l[j].tg)
            return HSX_SAME_TG;
    }
    return HSX_OK_LINE;
}

int hs_nets_links(const struct settings *s, const struct hs_xnet *x, int count, struct hs_links *ls,
                  uint8_t bad[HS_LINK_N])
{
    int run = 1;

    memset(ls, 0, sizeof *ls);
    memset(bad, 0, HS_LINK_N);
    ls->l[0].net = (uint8_t)net1_of(s);
    ls->l[0].tg = ls->l[0].net == HSN_DMR ? settings_hsx_tg_id(s) : 0;
    if (count > 1 && x && x[0].have && !x[0].bad) {
        ls->l[0].tg_prefix = x[0].prefix;
        ls->l[0].is_default = x[0].is_default;
    }
    for (int i = 1; i < count && i < HS_LINK_N; i++) {
        bad[i] = !x || !x[i].have ? HSX_NO_LINE : x[i].bad ? x[i].bad : (uint8_t)clash(s, x, ls, i);
        if (bad[i])
            continue;
        ls->l[i].net = x[i].net;
        ls->l[i].is_default = x[i].is_default;
        ls->l[i].tg = x[i].net == HSN_DMR ? x[i].tg & ~HSX_TG_PRIVATE : 0;
        ls->l[i].tg_prefix = x[i].net == HSN_DMR ? x[i].prefix : 0;
        run++;
    }
    if (hs_links_default(ls) < 0)
        ls->l[0].is_default = 1;        /* none named: network 1 */
    return run;
}
