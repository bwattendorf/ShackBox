/* Where a heard station is: see hs_pos.h */
#include "lib.h"
#include "hs_pos.h"
#include "maiden.h"
#include "prefix.h"
#include "call_rx.h"

/* ---------------------------------------------------------- DMR GPS Info
 * ETSI TS 102 361-2 7.2.16, the GPS Info LC: PF, R, FLCO (8), FID, then 4
 * reserved bits, the position error (3), the longitude (25 bits, two's
 * complement, 360/2^25 degrees a step) and the latitude (24 bits, two's
 * complement, 180/2^24 degrees a step). */
static int32_t sext(uint32_t v, int bits)
{
    uint32_t m = 1u << (bits - 1);

    return (int32_t)((v ^ m) - m);
}

int hs_pos_dmr_gps(const uint8_t lc[9], int32_t *lat_e6, int32_t *lon_e6)
{
    uint64_t v = 0;
    int32_t lon, lat;

    if ((lc[0] & 0x3F) != HS_FLCO_GPS || lc[1] != 0)
        return -1;
    for (int i = 2; i < 9; i++)
        v = v << 8 | lc[i];             /* 56 bits: R4 PE3 LON25 LAT24 */
    lat = sext((uint32_t)(v & 0xFFFFFF), 24);
    lon = sext((uint32_t)(v >> 24 & 0x1FFFFFF), 25);
    *lat_e6 = (int32_t)((int64_t)lat * 180000000 / (1 << 24));
    *lon_e6 = (int32_t)((int64_t)lon * 360000000 / (1 << 25));
    if (*lat_e6 > 90000000 || *lat_e6 < -90000000 || *lon_e6 >= 180000000 || *lon_e6 < -180000000)
        return -1;
    if (!*lat_e6 && !*lon_e6)
        return -1;                      /* 0, 0: a radio with no fix */
    return 0;
}

void hs_pos_dmr_gps_make(uint8_t lc[9], int32_t lat_e6, int32_t lon_e6)
{
    int64_t la = ((int64_t)lat_e6 * (1 << 24) + (lat_e6 < 0 ? -90000000 : 90000000)) / 180000000;
    int64_t lo = ((int64_t)lon_e6 * (1 << 25) + (lon_e6 < 0 ? -180000000 : 180000000)) / 360000000;
    uint64_t v = (uint64_t)0x7 << 49 | ((uint64_t)lo & 0x1FFFFFF) << 24 | ((uint64_t)la & 0xFFFFFF);

    lc[0] = HS_FLCO_GPS;
    lc[1] = 0;
    for (int i = 8; i >= 2; i--, v >>= 8)
        lc[i] = (uint8_t)v;
}

/* -------------------------------------------------------- numbers, text */
int hs_pos_deg(const char *s, int n, int lon, int32_t *out)
{
    int i = 0, neg = 0, digits = 0;
    int64_t v = 0, scale = 1000000;

    while (i < n && s[i] == ' ')
        i++;
    if (i < n && (s[i] == '-' || s[i] == '+'))
        neg = s[i++] == '-';
    for (; i < n && s[i] >= '0' && s[i] <= '9'; i++, digits++) {
        v = v * 10 + (s[i] - '0');
        if (v > 1000)
            return -1;
    }
    v *= 1000000;
    if (i < n && s[i] == '.')
        for (i++; i < n && s[i] >= '0' && s[i] <= '9'; i++, digits++)
            if (scale > 1) {
                scale /= 10;
                v += (s[i] - '0') * scale;
            }
    while (i < n && (s[i] == ' ' || s[i] == '\r'))
        i++;
    if (!digits || i != n)
        return -1;
    if (neg)
        v = -v;
    if (v > (lon ? 180000000 : 90000000) || v < (lon ? -180000000 : -90000000))
        return -1;
    *out = (int32_t)v;
    return 0;
}

static int hp_upper(int c)
{
    return c >= 'a' && c <= 'z' ? c - 32 : c;
}

/* field @k (0..) of the line [p, e) split at commas: its start and length */
static int field(const char *p, const char *e, int k, const char **f)
{
    const char *s = p;

    for (; k > 0; k--) {
        while (s < e && *s != ',')
            s++;
        if (s >= e)
            return -1;
        s++;
    }
    *f = s;
    while (s < e && *s != ',')
        s++;
    return (int)(s - *f);
}

static int same_call(const char *f, int n, const char *call)
{
    int k = 0;

    while (n > 0 && (f[n - 1] == ' ' || f[n - 1] == '\r'))
        n--;
    while (n > 0 && *f == ' ')
        f++, n--;
    for (; k < n && call[k]; k++)
        if (hp_upper(f[k]) != hp_upper(call[k]))
            return 0;
    return k == n && !call[k] && n > 0;
}

int hs_pos_card_find(const char *text, const char *call, int32_t *lat_e6, int32_t *lon_e6)
{
    const char *p = text;

    if (!text || !call || !call[0])
        return -1;
    while (*p) {
        const char *e = p, *f;
        int n;

        while (*e && *e != '\n')
            e++;
        if (*p != '#' && (n = field(p, e, 0, &f)) > 0 && same_call(f, n, call)) {
            const char *a, *b;
            int na = field(p, e, 1, &a), nb = field(p, e, 2, &b);
            char grid[8];

            if (nb > 0 && na > 0 && !hs_pos_deg(a, na, 0, lat_e6) && !hs_pos_deg(b, nb, 1, lon_e6))
                return 0;
            if (nb < 0 && na > 0) {
                while (na > 0 && (a[na - 1] == ' ' || a[na - 1] == '\r'))
                    na--;
                while (na > 0 && *a == ' ')
                    a++, na--;
                if (na == 4 || na == 6) {
                    memcpy(grid, a, (unsigned)na);
                    grid[na] = 0;
                    if (!maiden_pos(grid, lat_e6, lon_e6))
                        return 0;
                }
            }
        }
        p = *e ? e + 1 : e;
    }
    return -1;
}

/* ---------------------------------------------------------- the cache */
void hs_cache_clear(struct hs_cache *c)
{
    memset(c, 0, sizeof *c);
}

static void copy_call(char *to, const char *from, int n)
{
    int k = 0;

    for (; k < n && k < HS_CALL_LEN - 1 && from[k]; k++)
        to[k] = (char)hp_upper(from[k]);
    to[k] = 0;
}

const struct hs_cache_ent *hs_cache_get(const struct hs_cache *c, const char *call)
{
    for (int i = 0; i < c->n; i++)
        if (same_call(c->e[i].call, (int)strlen(c->e[i].call), call))
            return &c->e[i];
    return 0;
}

void hs_cache_put(struct hs_cache *c, const char *call, int32_t lat_e6, int32_t lon_e6, int svc, uint32_t now)
{
    struct hs_cache_ent *e = (struct hs_cache_ent *)hs_cache_get(c, call);

    if (!call[0] || strlen(call) >= HS_CALL_LEN)
        return;
    if (!e && c->n < HSC_N)
        e = &c->e[c->n++];
    if (!e) {                           /* full: the oldest goes */
        e = &c->e[0];
        for (int i = 1; i < c->n; i++)
            if (c->e[i].saved < e->saved)
                e = &c->e[i];
    }
    copy_call(e->call, call, HS_CALL_LEN);
    e->lat_e6 = lat_e6;
    e->lon_e6 = lon_e6;
    e->svc = (uint8_t)svc;
    e->saved = now;
    c->dirty = 1;
}

static int num(const char *f, int n, uint32_t *out)
{
    uint32_t v = 0;
    int k = 0;

    while (n > 0 && (f[n - 1] == '\r' || f[n - 1] == ' '))
        n--;
    for (; k < n; k++) {
        if (f[k] < '0' || f[k] > '9' || v > 429496728u)
            return -1;
        v = v * 10 + (uint32_t)(f[k] - '0');
    }
    *out = v;
    return n ? 0 : -1;
}

int hs_cache_read(struct hs_cache *c, const char *text)
{
    const char *p = text;

    hs_cache_clear(c);
    while (*p) {
        const char *e = p, *f[5];
        int n[5], k;
        int32_t lat, lon;
        uint32_t svc, saved;

        while (*e && *e != '\n')
            e++;
        for (k = 0; k < 5; k++)
            if ((n[k] = field(p, e, k, &f[k])) <= 0)
                break;
        if (k == 5 && *p != '#' && n[0] < HS_CALL_LEN && !hs_pos_deg(f[1], n[1], 0, &lat) &&
            !hs_pos_deg(f[2], n[2], 1, &lon) && !num(f[3], n[3], &svc) && !num(f[4], n[4], &saved) &&
            svc < 256) {
            char call[HS_CALL_LEN];

            copy_call(call, f[0], n[0]);
            hs_cache_put(c, call, lat, lon, (int)svc, saved);
        }
        p = *e ? e + 1 : e;
    }
    c->dirty = 0;
    return c->n;
}

static int put_deg(char *o, int32_t v)
{
    uint32_t a = v < 0 ? (uint32_t)-(int64_t)v : (uint32_t)v;
    char t[16];
    int n = 0, k = 0;

    if (v < 0)
        o[k++] = '-';
    for (int i = 0; i < 6; i++, a /= 10)
        t[n++] = (char)('0' + a % 10);
    t[n++] = '.';
    do {
        t[n++] = (char)('0' + a % 10);
        a /= 10;
    } while (a);
    while (n)
        o[k++] = t[--n];
    return k;
}

static int put_u(char *o, uint32_t v)
{
    char t[12];
    int n = 0, k = 0;

    do {
        t[n++] = (char)('0' + v % 10);
        v /= 10;
    } while (v);
    while (n)
        o[k++] = t[--n];
    return k;
}

int hs_cache_write(const struct hs_cache *c, char *out, int size)
{
    static const char head[] = "# call,lat,lon,service,saved (ShackBox's cache of online lookups)\n";
    int k = (int)sizeof head - 1;

    if (size < k + 1)
        return -1;
    memcpy(out, head, (unsigned)k);
    for (int i = 0; i < c->n; i++) {
        char l[64];
        int n = 0;

        n += (int)strlen(strcpy(l, c->e[i].call));
        l[n++] = ',';
        n += put_deg(l + n, c->e[i].lat_e6);
        l[n++] = ',';
        n += put_deg(l + n, c->e[i].lon_e6);
        l[n++] = ',';
        n += put_u(l + n, c->e[i].svc);
        l[n++] = ',';
        n += put_u(l + n, c->e[i].saved);
        l[n++] = '\n';
        if (k + n + 1 > size)
            return -1;
        memcpy(out + k, l, (unsigned)n);
        k += n;
    }
    out[k] = 0;
    return k;
}

/* ------------------------------------------------------------ the feed */
int hs_pos_fill(struct hs_heard_list *l, const char *stations, const struct hs_cache *cache)
{
    int placed = 0;

    for (int i = 0; i < l->n; i++) {
        struct hs_heard *h = &l->h[i];
        const struct hs_cache_ent *e;
        int32_t lat, lon;

        if (!h->call[0] || h->pos_src >= HSP_CARD)
            continue;
        if (stations && !hs_pos_card_find(stations, h->call, &lat, &lon))
            placed += hs_heard_place(l, i, HSP_CARD, lat, lon);
        else if (cache && (e = hs_cache_get(cache, h->call)) != 0)
            placed += hs_heard_place(l, i, HSP_CARD, e->lat_e6, e->lon_e6);
        else if (h->pos_src == HSP_NONE && !prefix_pos(h->call, &lat, &lon))
            placed += hs_heard_place(l, i, HSP_PREFIX, lat, lon);
    }
    return placed;
}

static int put_s(char *o, int k, int size, const char *s)
{
    while (*s && k < size - 1)
        o[k++] = *s++;
    return k;
}

void hs_pos_note(const struct hs_heard *h, char *out, int size)
{
    static const char *const names[HSM_N] = { "D-STAR", "DMR", "YSF", "P25", "NXDN", "M17" };
    char t[12];
    int k = 0;

    if (size < 1)
        return;
    if (h->dst && (h->mode == HSM_DMR || h->mode == HSM_P25 || h->mode == HSM_NXDN)) {
        k = put_s(out, k, size, h->group ? "TG " : "ID ");
        t[put_u(t, h->dst)] = 0;
        k = put_s(out, k, size, t);
    } else if (h->room[0]) {
        k = put_s(out, k, size, h->room);
    } else {
        k = put_s(out, k, size, h->mode < HSM_N ? names[h->mode] : "DV");
    }
    k = put_s(out, k, size, h->side == HS_SIDE_NET ? " NET" : " RF");
    out[k] = 0;
}

/* ------------------------------------------------------------ the map */
static int dv_mode_of(int m)
{
    switch (m) {
    case HSM_DSTAR: return CALL_DSTAR;
    case HSM_DMR:   return CALL_DMR;
    case HSM_YSF:   return CALL_YSF;
    case HSM_P25:   return CALL_P25;
    case HSM_NXDN:  return CALL_NXDN48;
    default:        return CALL_M17;
    }
}

int hs_pos_to_map(const struct hs_heard_list *l, struct wst_list *m)
{
    int put = 0;

    for (int i = l->n - 1; i >= 0; i--) {      /* oldest first: the newest ends on top */
        const struct hs_heard *h = &l->h[i];
        char note[WST_NOTE];

        if (!h->call[0] || h->pos_src == HSP_NONE)
            continue;
        if (wst_put(m, h->call, h->lat_e6, h->lon_e6, WST_DV, h->pos_src == HSP_PREFIX, dv_mode_of(h->mode),
                    h->last_s))
            continue;
        hs_pos_note(h, note, sizeof note);
        wst_note(m, h->call, note);
        put++;
    }
    return put;
}
