/* A stand-in for shackbox-modes' DX cluster library (shackbox_dxc.h,
 * crates/dxcluster) in the simulator, which links no Rust library. It is
 * not the library: a smaller store, a handful of callsign prefixes, and a
 * plain line parser, enough for the DX CLUSTER page to draw spots fed to
 * it (the console's "dxc feed", or the canned lines in
 * sim/scripts/app_dxc.txt). The library's real parsing, prefix table and
 * dedup are tested in shackbox-modes (crates/dxcluster). Nothing here
 * connects or transmits. */
#include <stdint.h>
#include "lib.h"
#include "shackbox_dxc.h"

#define N 32

struct ent {
    struct sbx_dxc_spot s;
    int used;
};

static struct {
    uint32_t tag;
    struct ent e[N];
    struct sbx_dxc_solar solar;
    int solar_valid;
    int last_kind;
    uint32_t bands, modes, conts;
    /* worked list: (dxcc, band, mode) */
    struct { uint16_t dxcc; uint8_t band; uint8_t mode; } worked[64];
    int worked_n;
    uint8_t line[256];
    int line_n;
} st;

#define TAG 0x31435844u                 /* "DXC1" */

/* (prefix, continent, DXCC) — the common blocks the sim's lines use */
static const struct { const char *p; const char *cont; uint16_t dxcc; } PFX[] = {
    { "K", "NA", 291 }, { "W", "NA", 291 }, { "N", "NA", 291 }, { "A", "NA", 291 },
    { "VE", "NA", 1 }, { "VA", "NA", 1 }, { "KH6", "OC", 110 }, { "KL7", "NA", 6 },
    { "G", "EU", 223 }, { "M", "EU", 223 }, { "2E", "EU", 223 },
    { "DL", "EU", 230 }, { "DK", "EU", 230 }, { "DJ", "EU", 230 },
    { "F", "EU", 227 }, { "I", "EU", 248 }, { "EA8", "AF", 29 }, { "EA", "EU", 281 },
    { "SM", "EU", 284 }, { "OH", "EU", 224 }, { "JA", "AS", 339 }, { "JH", "AS", 339 },
    { "JR", "AS", 339 }, { "VK", "OC", 150 }, { "ZL", "OC", 170 }, { "PY", "SA", 108 },
    { "LU", "SA", 112 }, { "ZS", "AF", 462 }, { "UA", "EU", 54 }, { "RA", "EU", 54 },
    { "BY", "AS", 318 }, { "BV", "AS", 386 }, { "VU", "AS", 324 }, { "CE", "SA", 112 },
};

static int band_of(uint32_t hz)
{
    static const struct { uint32_t lo, hi; } b[] = {
        { 1800000, 2000000 }, { 3500000, 4000000 }, { 5060000, 5450000 },
        { 7000000, 7300000 }, { 10100000, 10150000 }, { 14000000, 14350000 },
        { 18068000, 18168000 }, { 21000000, 21450000 }, { 24890000, 24990000 },
        { 28000000, 29700000 }, { 50000000, 54000000 }, { 70000000, 71000000 },
        { 144000000, 148000000 }, { 222000000, 225000000 }, { 420000000, 450000000 },
    };

    for (int i = 0; i < (int)(sizeof b / sizeof b[0]); i++)
        if (hz >= b[i].lo && hz <= b[i].hi)
            return i;
    return -1;
}

static void resolve(const char *call, uint16_t *dxcc, char cont[3])
{
    int best = -1, bl = 0;

    cont[0] = cont[1] = cont[2] = 0;
    *dxcc = 0;
    for (int i = 0; i < (int)(sizeof PFX / sizeof PFX[0]); i++) {
        int n = (int)strlen(PFX[i].p);

        if (!strncmp(call, PFX[i].p, (unsigned)n) && n > bl) {
            bl = n;
            best = i;
        }
    }
    if (best >= 0) {
        *dxcc = PFX[best].dxcc;
        cont[0] = PFX[best].cont[0];
        cont[1] = PFX[best].cont[1];
    }
}

static int mode_of(const char *c)
{
    static const struct { const char *w; int m; } M[] = {
        { "CW", SBX_DXC_MODE_CW }, { "SSB", SBX_DXC_MODE_PHONE }, { "USB", SBX_DXC_MODE_PHONE },
        { "LSB", SBX_DXC_MODE_PHONE }, { "FT8", SBX_DXC_MODE_FT8 }, { "FT4", SBX_DXC_MODE_FT4 },
        { "RTTY", SBX_DXC_MODE_RTTY }, { "PSK", SBX_DXC_MODE_PSK }, { "JT65", SBX_DXC_MODE_DIGI },
        { "JS8", SBX_DXC_MODE_DIGI }, { "MFSK", SBX_DXC_MODE_DIGI },
    };

    for (int i = 0; c[i]; i++)
        for (int j = 0; j < (int)(sizeof M / sizeof M[0]); j++) {
            int n = (int)strlen(M[j].w);
            int ok = 1;

            for (int k = 0; k < n; k++) {
                char a = c[i + k], b = M[j].w[k];

                if (a >= 'a' && a <= 'z')
                    a = (char)(a - 32);
                if (a != b) {
                    ok = 0;
                    break;
                }
            }
            if (ok)
                return M[j].m;
        }
    return SBX_DXC_MODE_UNKNOWN;
}

static int needed_of(uint16_t dxcc, int band, int mode)
{
    int ent = 0;

    if (!dxcc)
        return SBX_DXC_NEEDED_UNKNOWN;
    for (int i = 0; i < st.worked_n; i++) {
        if (st.worked[i].dxcc != dxcc)
            continue;
        ent = 1;
        if ((st.worked[i].band == 0xFF || st.worked[i].band == band) &&
            (st.worked[i].mode == 0 || st.worked[i].mode == mode))
            return SBX_DXC_NEEDED_WORKED;
    }
    return ent ? SBX_DXC_NEEDED_NEWSLOT : SBX_DXC_NEEDED_NEWENTITY;
}

static void cpy(uint8_t *d, int cap, const char *s)
{
    int i = 0;

    for (; s[i] && i < cap - 1; i++)
        d[i] = (uint8_t)s[i];
    d[i] = 0;
}

/* parse one "DX de" line; 1 if a spot was stored */
static int parse(const char *b, int64_t now)
{
    char sp[17], dx[17], comment[41];
    int i = 0, j, k;
    uint32_t khz = 0, frac = 0, hz;

    /* "DX de " (case-insensitive) */
    if (!((b[0] == 'D' || b[0] == 'd') && (b[1] == 'X' || b[1] == 'x') && b[2] == ' ' &&
          (b[3] == 'd' || b[3] == 'D') && (b[4] == 'e' || b[4] == 'E') && b[5] == ' '))
        return 0;
    i = 6;
    for (j = 0; b[i] && b[i] != ':' && j < 16; i++, j++)
        sp[j] = b[i];
    sp[j] = 0;
    if (b[i] != ':')
        return 0;
    i++;
    while (b[i] == ' ')
        i++;
    for (j = 0; b[i] >= '0' && b[i] <= '9'; i++)
        khz = khz * 10 + (b[i] - '0'), j++;
    if (!j)
        return 0;
    if (b[i] == '.') {
        uint32_t sc = 100;

        for (i++; b[i] >= '0' && b[i] <= '9' && sc; i++) {
            frac += (uint32_t)(b[i] - '0') * sc;
            sc /= 10;
        }
    }
    hz = khz * 1000 + frac;
    while (b[i] == ' ')
        i++;
    for (j = 0; b[i] && b[i] != ' ' && j < 16; i++, j++)
        dx[j] = b[i];
    dx[j] = 0;
    if (!dx[0])
        return 0;
    while (b[i] == ' ')
        i++;
    /* the comment up to a trailing HHMMZ */
    for (j = 0; b[i] && j < 40; i++, j++)
        comment[j] = b[i];
    comment[j] = 0;
    /* drop a trailing HHMMZ from the comment into the time */
    k = (int)strlen(comment);
    if (k >= 5 && (comment[k - 1] == 'Z' || comment[k - 1] == 'z')) {
        int d = 1, p;

        for (p = k - 5; p < k - 1; p++)
            if (comment[p] < '0' || comment[p] > '9')
                d = 0;
        if (d) {
            comment[k - 5] = 0;
            while (strlen(comment) && comment[strlen(comment) - 1] == ' ')
                comment[strlen(comment) - 1] = 0;
        }
    }
    {
        char cont[3];
        uint16_t dxcc;
        int band = band_of(hz), mode = mode_of(comment), free = -1;

        resolve(dx, &dxcc, cont);
        /* dedup: same spotter+dx+freq -> refresh */
        for (int e = 0; e < N; e++) {
            if (st.e[e].used && st.e[e].s.freq_hz == hz &&
                !strcmp((char *)st.e[e].s.dx, dx) && !strcmp((char *)st.e[e].s.spotter, sp)) {
                st.e[e].s.last = now;
                st.e[e].s.count++;
                return 0;
            }
            if (free < 0 && !st.e[e].used)
                free = e;
        }
        if (free < 0) {                 /* full: replace the oldest */
            int64_t old = st.e[0].s.last;

            free = 0;
            for (int e = 1; e < N; e++)
                if (st.e[e].s.last < old)
                    old = st.e[e].s.last, free = e;
        }
        struct sbx_dxc_spot *o = &st.e[free].s;

        memset(o, 0, sizeof *o);
        cpy(o->dx, 17, dx);
        cpy(o->spotter, 17, sp);
        o->freq_hz = hz;
        cpy(o->comment, 41, comment);
        o->mode = mode;
        o->band = band;
        o->utc_min = -1;
        o->first = o->last = now;
        o->count = 1;
        o->dxcc = dxcc;
        o->continent[0] = (uint8_t)cont[0];
        o->continent[1] = (uint8_t)cont[1];
        o->continent[2] = 0;
        o->needed = needed_of(dxcc, band, mode);
        st.e[free].used = 1;
        st.last_kind = SBX_DXC_KIND_SPOT;
        return 1;
    }
}

/* 1 if a spot was stored */
static int parse_any(const char *b, int64_t now)
{
    if (parse(b, now))
        return 1;
    /* WWV/WCY: SFI=, A=, K=, R= anywhere */
    if ((b[0] == 'W' || b[0] == 'w') && (b[1] == 'W' || b[1] == 'w' || b[1] == 'C' || b[1] == 'c')) {
        for (int i = 0; b[i]; i++) {
            int v = 0, d = 0, kv = -1;

            if ((b[i] == 'S' || b[i] == 's') && b[i + 1] == 'F' && b[i + 2] == 'I' && b[i + 3] == '=')
                kv = 0, i += 4;
            else if ((b[i] == 'A' || b[i] == 'a') && b[i + 1] == '=')
                kv = 1, i += 2;
            else if ((b[i] == 'K' || b[i] == 'k') && b[i + 1] == '=')
                kv = 2, i += 2;
            else if ((b[i] == 'R' || b[i] == 'r') && b[i + 1] == '=')
                kv = 3, i += 2;
            if (kv < 0)
                continue;
            for (; b[i] >= '0' && b[i] <= '9'; i++)
                v = v * 10 + (b[i] - '0'), d = 1;
            i--;
            if (!d)
                continue;
            if (kv == 0)
                st.solar.sfi = v;
            else if (kv == 1)
                st.solar.a = v;
            else if (kv == 2)
                st.solar.k = v;
            else
                st.solar.r = v;
            st.solar_valid = 1;
            st.last_kind = (b[1] == 'C' || b[1] == 'c') ? SBX_DXC_KIND_WCY : SBX_DXC_KIND_WWV;
        }
    }
    return 0;
}

/* ---- the interface */

uint32_t sbx_dxc_work_size(void)
{
    return 8;
}

int sbx_dxc_work_init(void *mem, uint32_t len)
{
    if (!mem || len < 8)
        return -1;
    memset(&st, 0, sizeof st);
    st.tag = TAG;
    *(uint32_t *)mem = TAG;
    st.solar.sfi = st.solar.a = st.solar.k = st.solar.r = -1;
    st.solar.utc_hour = -1;
    return 0;
}

void sbx_dxc_work_done(void *w)
{
    (void)w;
    st.tag = 0;
}

void sbx_dxc_config(void *w, int64_t dw, int64_t ma, uint32_t tol)
{
    (void)w, (void)dw, (void)ma, (void)tol;
}

void sbx_dxc_clear(void *w)
{
    (void)w;
    memset(st.e, 0, sizeof st.e);
}

void sbx_dxc_set_filter(void *w, uint32_t b, uint32_t m, uint32_t c)
{
    (void)w;
    st.bands = b;
    st.modes = m;
    st.conts = c;
}

int sbx_dxc_feed(void *w, const uint8_t *buf, int len, int64_t now)
{
    int added = 0;

    (void)w;
    if (!buf || len < 0)
        return -1;
    for (int i = 0; i < len; i++) {
        if (buf[i] == '\n') {
            st.line[st.line_n < 256 ? st.line_n : 255] = 0;
            if (st.line_n)
                added += parse_any((char *)st.line, now);
            st.line_n = 0;
        } else if (st.line_n < 255) {
            st.line[st.line_n++] = buf[i];
        }
    }
    return added;
}

int sbx_dxc_feed_line(void *w, const uint8_t *buf, int len, int64_t now)
{
    char t[257];
    int n = len < 256 ? len : 256;

    (void)w;
    if (!buf || len < 0)
        return -1;
    memcpy(t, buf, (unsigned)n);
    t[n] = 0;
    st.last_kind = SBX_DXC_KIND_IGNORE;
    parse_any(t, now);
    return st.last_kind;
}

int sbx_dxc_last_kind(void *w)
{
    (void)w;
    return st.last_kind;
}

int sbx_dxc_last_solar(void *w, struct sbx_dxc_solar *out)
{
    (void)w;
    if (!out)
        return -1;
    *out = st.solar;
    return st.solar_valid;
}

int sbx_dxc_last_announce(void *w, struct sbx_dxc_announce *out)
{
    (void)w;
    if (out)
        memset(out, 0, sizeof *out);
    return 0;
}

int sbx_dxc_count(void *w)
{
    int n = 0;

    (void)w;
    for (int e = 0; e < N; e++)
        if (st.e[e].used)
            n++;
    return n;
}

static int pass(const struct sbx_dxc_spot *s)
{
    if (st.bands && (s->band < 0 || !(st.bands & (1u << s->band))))
        return 0;
    if (st.modes && !(st.modes & (1u << s->mode)))
        return 0;
    if (st.conts) {
        int c = -1;

        if (s->continent[0] == 'N')
            c = s->continent[1] == 'A' ? SBX_DXC_CONT_NA : -1;
        else if (s->continent[0] == 'S' && s->continent[1] == 'A')
            c = SBX_DXC_CONT_SA;
        else if (s->continent[0] == 'E')
            c = SBX_DXC_CONT_EU;
        else if (s->continent[0] == 'A' && s->continent[1] == 'F')
            c = SBX_DXC_CONT_AF;
        else if (s->continent[0] == 'A' && s->continent[1] == 'S')
            c = SBX_DXC_CONT_AS;
        else if (s->continent[0] == 'O')
            c = SBX_DXC_CONT_OC;
        else if (s->continent[0] == 'A' && s->continent[1] == 'N')
            c = SBX_DXC_CONT_AN;
        if (c < 0 || !(st.conts & (1u << c)))
            return 0;
    }
    return 1;
}

/* the i-th spot (optionally filtered), newest first */
static int get(int i, struct sbx_dxc_spot *out, int filtered)
{
    int order[N], k = 0;

    for (int e = 0; e < N; e++)
        if (st.e[e].used && (!filtered || pass(&st.e[e].s)))
            order[k++] = e;
    /* newest first by last */
    for (int a = 1; a < k; a++)
        for (int b = a; b > 0 && st.e[order[b]].s.last > st.e[order[b - 1]].s.last; b--) {
            int t = order[b];

            order[b] = order[b - 1];
            order[b - 1] = t;
        }
    if (!out || i < 0)
        return -1;
    if (i >= k)                         /* as the library (shackbox_dxc.h): 1 a spot, 0 past the end */
        return 0;
    *out = st.e[order[i]].s;
    return 1;
}

int sbx_dxc_get(void *w, int i, struct sbx_dxc_spot *out)
{
    (void)w;
    return get(i, out, 0);
}

int sbx_dxc_count_filtered(void *w)
{
    int n = 0;

    (void)w;
    for (int e = 0; e < N; e++)
        if (st.e[e].used && pass(&st.e[e].s))
            n++;
    return n;
}

int sbx_dxc_get_filtered(void *w, int i, struct sbx_dxc_spot *out)
{
    (void)w;
    return get(i, out, 1);
}

void sbx_dxc_prune(void *w, int64_t now)
{
    (void)w, (void)now;
}

void sbx_dxc_worked_clear(void *w)
{
    (void)w;
    st.worked_n = 0;
    for (int e = 0; e < N; e++)
        if (st.e[e].used)
            st.e[e].s.needed = needed_of(st.e[e].s.dxcc, st.e[e].s.band, st.e[e].s.mode);
}

int sbx_dxc_worked_add(void *w, uint16_t dxcc, uint8_t band, int32_t mode)
{
    (void)w;
    if (!dxcc || st.worked_n >= (int)(sizeof st.worked / sizeof st.worked[0]))
        return 0;                       /* 1 added, 0 not, as the library */
    st.worked[st.worked_n].dxcc = dxcc;
    st.worked[st.worked_n].band = band;
    st.worked[st.worked_n].mode = (uint8_t)mode;
    st.worked_n++;
    for (int e = 0; e < N; e++)
        if (st.e[e].used)
            st.e[e].s.needed = needed_of(st.e[e].s.dxcc, st.e[e].s.band, st.e[e].s.mode);
    return 1;
}

int sbx_dxc_resolve(const uint8_t *call, int len, uint16_t *out_dxcc, uint8_t *out_cont)
{
    char c[24], cont[3];
    uint16_t d;
    int n = len < 23 ? len : 23;

    if (!call || len <= 0)
        return -1;
    memcpy(c, call, (unsigned)n);
    c[n] = 0;
    resolve(c, &d, cont);
    if (out_dxcc)
        *out_dxcc = d;
    if (out_cont) {
        out_cont[0] = (uint8_t)cont[0];
        out_cont[1] = (uint8_t)cont[1];
        out_cont[2] = 0;
    }
    return d ? 1 : 0;
}

uint32_t sbx_dxc_band_bit(uint8_t idx)
{
    return idx < 32 ? 1u << idx : 0;
}

int sbx_dxc_band_of(uint32_t hz)
{
    return band_of(hz);
}
