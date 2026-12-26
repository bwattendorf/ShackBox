/* NET VOICE core: see net_voice.h. Pure; no screen, radio, socket or card. */
#include "net_voice.h"
#include "hs_pass.h"

#include "hs_core.h"
#include "lib.h"
#include "settings.h"
#include "dextra.h"

struct net_def {
    const char *name;
    int hs;                     /* HSN_* or -1 */
    uint8_t needs_dmr_id;
};

/* indexed by nv_net */
static const struct net_def NETS[NV_N] = {
    [NV_DSTAR]    = { "D-STAR", HSN_DEXTRA, 0 },
    [NV_DMR]      = { "DMR", HSN_DMR, 1 },
    [NV_YSF]      = { "YSF", HSN_YSF, 0 },
    [NV_M17]      = { "M17", HSN_M17, 0 },
    [NV_P25]      = { "P25", HSN_P25, 0 },
    [NV_NXDN]     = { "NXDN", HSN_NXDN, 0 },
    [NV_ALLSTAR]  = { "AllStar", -1, 0 },
    [NV_ECHOLINK] = { "EchoLink", -1, 0 },
};

static int in_range(int net)
{
    return net >= 0 && net < NV_N;
}

int nv_net_count(void)
{
    return NV_N;
}

const char *nv_net_name(int net)
{
    return in_range(net) ? NETS[net].name : "?";
}

int nv_net_hs(int net)
{
    return in_range(net) ? NETS[net].hs : -1;
}

int nv_net_has_sound(int net)
{
    return nv_net_hs(net) >= 0 && net != NV_NXDN;      /* (hs_core.h hs_net_voice) */
}

int nv_net_needs_dmr_id(int net)
{
    return in_range(net) ? NETS[net].needs_dmr_id : 0;
}

/* a..z/A..Z and 0..9 the same, case ignored; up to @n bytes of @a against
 * the whole of the NUL-ended @b */
static int tok_eq(const char *a, int n, const char *b)
{
    int i;

    for (i = 0; i < n && a[i] && b[i]; i++) {
        char x = a[i], y = b[i];
        if (x >= 'a' && x <= 'z')
            x = (char)(x - 'a' + 'A');
        if (y >= 'a' && y <= 'z')
            y = (char)(y - 'a' + 'A');
        if (x != y)
            return 0;
    }
    return i == n && !b[i];     /* both ended together */
}

int nv_net_from_name(const char *s, int len)
{
    int net;

    if (!s)
        return -1;
    if (len < 0)
        len = (int)strlen(s);
    for (net = 0; net < NV_N; net++)
        if (tok_eq(s, len, NETS[net].name))
            return net;
    return -1;
}

int nv_net_is_built(const struct nv_caps *c, int net)
{
    uint32_t built = c ? c->built : NV_BUILT_HOTSPOT;

    return in_range(net) && (built & NV_BIT(net)) != 0;
}

enum nv_ready nv_ready_of(const struct nv_caps *c, const struct nv_inputs *in, int net)
{
    if (!nv_net_is_built(c, net))
        return NV_NOT_BUILT;
    if (!in || !in->wifi_joined)
        return NV_NEED_WIFI;
    if (!in->have_call)
        return NV_NEED_CALL;
    if (nv_net_needs_dmr_id(net) && !in->have_dmr_id)
        return NV_NEED_DMR_ID;
    return NV_READY;
}

const char *nv_ready_text(enum nv_ready r)
{
    switch (r) {
    case NV_READY:       return "ready";
    case NV_NEED_WIFI:   return "needs Wi-Fi";
    case NV_NEED_CALL:   return "needs your callsign";
    case NV_NEED_DMR_ID: return "needs your DMR ID";
    case NV_NOT_BUILT:   return "not built yet";
    }
    return "?";
}

/* case-insensitive whole-string compare */
static int str_ieq(const char *a, const char *b)
{
    for (; *a && *b; a++, b++) {
        char x = *a, y = *b;
        if (x >= 'a' && x <= 'z')
            x = (char)(x - 'a' + 'A');
        if (y >= 'a' && y <= 'z')
            y = (char)(y - 'a' + 'A');
        if (x != y)
            return 0;
    }
    return *a == *b;
}

int nv_dest_same(const struct nv_dest *a, const struct nv_dest *b)
{
    if (!a || !b)
        return 0;
    return a->net == b->net && str_ieq(a->host, b->host) && str_ieq(a->room, b->room);
}

/* copy @src[0..len) into @dst (@size), trimmed of leading/trailing spaces,
 * NUL-ended; never writes past @dst */
static void field(char *dst, int size, const char *src, int len)
{
    int b = 0, e = len, o = 0;

    if (size <= 0)
        return;
    while (b < e && (src[b] == ' ' || src[b] == '\t'))
        b++;
    while (e > b && (src[e - 1] == ' ' || src[e - 1] == '\t' || src[e - 1] == '\r'))
        e--;
    for (; b < e && o < size - 1; b++)
        dst[o++] = src[b];
    dst[o] = 0;
}

void nv_favs_clear(struct nv_favs *f)
{
    if (f) {
        f->n = 0;
        f->bad = 0;
    }
}

/* one line [p, end) into @d: 1 parsed, 0 a comment/blank (skip, not bad),
 * -1 malformed (skip, count bad) */
static int parse_line(const char *p, const char *end, struct nv_dest *d)
{
    const char *s[4];           /* field starts */
    int l[4];                   /* field lengths */
    const char *q;
    int f = 0, net;

    while (p < end && (*p == ' ' || *p == '\t'))
        p++;
    if (p == end || *p == '#')
        return 0;               /* blank or comment */

    /* split on ';' into up to 4 fields */
    s[0] = p;
    for (q = p; q < end && f < 4; q++) {
        if (*q == ';') {
            l[f] = (int)(q - s[f]);
            f++;
            if (f < 4)
                s[f] = q + 1;
        }
    }
    if (f < 4) {                /* last field runs to the end */
        l[f] = (int)(end - s[f]);
        f++;
    }
    if (f < 4)
        return -1;              /* fewer than NET;LABEL;HOST;ROOM */

    {                           /* the net token, trimmed of spaces either side */
        const char *a = s[0];
        int n = l[0];
        while (n > 0 && (*a == ' ' || *a == '\t'))
            a++, n--;
        while (n > 0 && (a[n - 1] == ' ' || a[n - 1] == '\t' || a[n - 1] == '\r'))
            n--;
        net = nv_net_from_name(a, n);
    }
    if (net < 0)
        return -1;
    memset(d, 0, sizeof *d);
    d->net = (uint8_t)net;
    field(d->label, sizeof d->label, s[1], l[1]);
    field(d->host, sizeof d->host, s[2], l[2]);
    field(d->room, sizeof d->room, s[3], l[3]);
    return 1;
}

int nv_favs_parse(struct nv_favs *f, const char *text, int len)
{
    const char *p, *end;

    if (!f)
        return 0;
    nv_favs_clear(f);
    if (!text || len <= 0)
        return 0;
    p = text;
    end = text + len;
    while (p < end) {
        const char *nl = p;
        struct nv_dest d;
        int r;

        while (nl < end && *nl != '\n')
            nl++;
        r = parse_line(p, nl, &d);
        if (r < 0)
            f->bad++;
        else if (r > 0) {
            if (f->n < NV_FAV_MAX)
                f->v[f->n++] = d;
            else
                f->bad++;       /* over the limit: counted, not lost silently */
        }
        p = (nl < end) ? nl + 1 : end;
    }
    return f->n;
}

int nv_favs_write(const struct nv_favs *f, char *out, int size)
{
    int o = 0, i;

    if (!f || !out || size <= 0)
        return -1;
    out[0] = 0;
    for (i = 0; i < f->n; i++) {
        const struct nv_dest *d = &f->v[i];
        int w = format(out + o, size - o, "%s;%s;%s;%s\n",
                       nv_net_name(d->net), d->label, d->host, d->room);
        if (w < 0 || o + w >= size)
            return -1;          /* would not fit */
        o += w;
    }
    return o;
}

int nv_fav_find(const struct nv_favs *f, const struct nv_dest *d)
{
    int i;

    if (!f || !d)
        return -1;
    for (i = 0; i < f->n; i++)
        if (nv_dest_same(&f->v[i], d))
            return i;
    return -1;
}

int nv_fav_add(struct nv_favs *f, const struct nv_dest *d)
{
    if (!f || !d || d->net >= NV_N)
        return -1;
    if (nv_fav_find(f, d) >= 0)
        return 1;
    if (f->n >= NV_FAV_MAX)
        return -1;
    f->v[f->n++] = *d;
    return 0;
}

int nv_fav_remove(struct nv_favs *f, int i)
{
    if (!f || i < 0 || i >= f->n)
        return -1;
    for (; i + 1 < f->n; i++)
        f->v[i] = f->v[i + 1];
    f->n--;
    return 0;
}

void nv_recent_clear(struct nv_recent *r)
{
    if (r)
        r->n = 0;
}

void nv_recent_add(struct nv_recent *r, const struct nv_dest *d)
{
    int i, at = -1;

    if (!r || !d || d->net >= NV_N)
        return;
    for (i = 0; i < r->n; i++)
        if (nv_dest_same(&r->v[i], d)) {
            at = i;
            break;
        }
    if (at < 0) {               /* new: make room at the front */
        if (r->n < NV_RECENT)
            r->n++;
        at = r->n - 1;
    }
    for (i = at; i > 0; i--)
        r->v[i] = r->v[i - 1];
    r->v[0] = *d;
}

/* ---- a room and the hotspot's settings ---- */

static int upper(int c)
{
    return c >= 'a' && c <= 'z' ? c - 'a' + 'A' : c;
}

/* digits only, 1..@max; -1 anything else */
static int number(const char *t, uint32_t max, uint32_t *v)
{
    uint32_t n = 0;

    if (!*t)
        return -1;
    for (; *t; t++) {
        if (*t < '0' || *t > '9')
            return -1;
        n = n * 10 + (uint32_t)(*t - '0');
        if (n > max)
            return -1;
    }
    *v = n;
    return n ? 0 : -1;
}

/* one letter and nothing else; 0 otherwise */
static char letter(const char *t)
{
    int c = upper(t[0]);

    return c >= 'A' && c <= 'Z' && !t[1] ? (char)c : 0;
}

void nv_dest_of(const struct settings *s, struct nv_dest *d)
{
    int net = NV_DSTAR;                 /* hsx_net 0: DExtra */
    char h[41];

    memset(d, 0, sizeof *d);
    for (int i = 0; i < NV_N; i++)
        if (NETS[i].hs >= 0 && NETS[i].hs == s->hsx_net)
            net = i;
    d->net = (uint8_t)net;
    memcpy(h, net == NV_DSTAR ? s->hs_host : s->hsx_host, 40);
    h[40] = 0;
    if (net != NV_DSTAR && h[0] && s->hsx_port)
        format(d->host, sizeof d->host, "%s:%u", h, (unsigned)s->hsx_port);
    else
        format(d->host, sizeof d->host, "%s", h);
    if (net == NV_DSTAR) {
        char r[sizeof s->hs_ref + 1];

        memcpy(r, s->hs_ref, sizeof s->hs_ref);
        r[sizeof s->hs_ref] = 0;
        if (r[0])
            format(d->room, sizeof d->room, "%s %c", r, s->hs_mod >= 'A' && s->hs_mod <= 'Z' ? s->hs_mod : 'A');
    } else if ((net == NV_DMR || net == NV_NXDN) && settings_hsx_tg_id(s)) {
        format(d->room, sizeof d->room, "%lu%s", (unsigned long)settings_hsx_tg_id(s),
               net == NV_DMR && settings_hsx_tg_private(s) ? "P" : "");
    } else if (net == NV_M17) {
        format(d->room, sizeof d->room, "%c", s->hsx_mod >= 'A' && s->hsx_mod <= 'Z' ? s->hsx_mod : 'A');
    }
}

int nv_dest_set(struct settings *s, const struct nv_dest *d)
{
    int net = d->net, hs = nv_net_hs(net), n = 0;
    char host[NV_HOST], ref[DEXTRA_REF_LEN + 1], mod = 'A';
    uint32_t port = 0, tg = 0;

    if (hs < 0)
        return NV_BAD_NET;
    for (; n < NV_HOST - 1 && d->host[n] && d->host[n] != ':'; n++)
        host[n] = d->host[n];
    host[n] = 0;
    if (d->host[n] == ':' && (net == NV_DSTAR || number(d->host + n + 1, 65535, &port)))
        return NV_BAD_HOST;
    if (n >= (int)sizeof s->hsx_host || (host[0] ? !dextra_host_ok(host) : net != NV_DSTAR))
        return NV_BAD_HOST;
    if (net == NV_DSTAR) {
        char r[NV_ROOM];
        int k = 0;

        for (; k < NV_ROOM - 1 && d->room[k] && d->room[k] != ' '; k++)
            r[k] = d->room[k];
        r[k] = 0;
        if (dextra_ref(r, ref) || (d->room[k] == ' ' && !(mod = letter(d->room + k + 1))))
            return NV_BAD_ROOM;
    } else if (net == NV_DMR || net == NV_NXDN) {
        char r[NV_ROOM];
        int k = (int)strlen(d->room), priv = net == NV_DMR && k > 1 && upper(d->room[k - 1]) == 'P';

        format(r, sizeof r, "%s", d->room);
        if (priv)                       /* "9990P": a private call, as hs_set.c's TG */
            r[k - 1] = 0;
        if (number(r, net == NV_DMR ? 16776415u : 65535u, &tg))
            return NV_BAD_ROOM;
        if (priv)
            tg |= HSX_TG_PRIVATE;
    } else if (net == NV_M17 && d->room[0] && !(mod = letter(d->room))) {
        return NV_BAD_ROOM;
    }
    /* all good: only now is anything changed */
    if (net == NV_DSTAR)
        hs_pass_net_moving(s);
    else
        hs_pass_moving(s, host, (int)port, hs);    /* a DMR password stays with its server */
    s->hsx_net = (uint8_t)hs;
    if (net == NV_DSTAR) {
        memset(s->hs_host, 0, sizeof s->hs_host);
        memcpy(s->hs_host, host, (unsigned)n);
        memset(s->hs_ref, 0, sizeof s->hs_ref);
        memcpy(s->hs_ref, ref, DEXTRA_REF_LEN);
        s->hs_mod = (uint8_t)mod;
        return 0;
    }
    memset(s->hsx_host, 0, sizeof s->hsx_host);
    memcpy(s->hsx_host, host, (unsigned)n);
    s->hsx_port = (uint16_t)port;
    if (net == NV_DMR || net == NV_NXDN)
        s->hsx_tg = tg;
    if (net == NV_M17)
        s->hsx_mod = (uint8_t)mod;
    return 0;
}
