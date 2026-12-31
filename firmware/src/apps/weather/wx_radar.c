/* WEATHER's radar picture: see wx_radar.h */
#include <string.h>
#include "maiden.h"
#include "wx_radar.h"

#define E6 1000000
#define M_PER_DEG 111195                /* a degree of latitude, metres */

int wxr_covered(int32_t lat, int32_t lon)
{
    static const struct { int8_t s, n; int16_t w, e; } box[] = {
        { 21, 51, -128, -64 },          /* the mainland, and what lies near it */
        { 50, 73, -180, -128 },         /* Alaska */
        { 16, 25, -163, -152 },         /* Hawaii */
        { 15, 21, -70, -62 },           /* Puerto Rico and the Virgin Islands */
        { 10, 18, 141, 149 },           /* Guam */
    };

    for (unsigned i = 0; i < sizeof box / sizeof box[0]; i++)
        if (lat >= box[i].s * E6 && lat <= box[i].n * E6 && lon >= box[i].w * E6 && lon <= box[i].e * E6)
            return 1;
    return 0;
}

/* to the nearest tenth of a degree */
static int32_t tenth(int32_t v)
{
    return (v + (v < 0 ? -50000 : 50000)) / 100000 * 100000;
}

void wxr_view(struct wxr_view *v, int zoom, int32_t lat, int32_t lon)
{
    static const int32_t half_h[WXR_ZOOMS - 1] = { 600000, 1200000, 2400000, 5000000 };
    int64_t s, c, a, half_w;
    int32_t h;

    if (zoom >= WXR_ZOOM_ALL || zoom < 0) {
        *v = (struct wxr_view){ -126000000, 22700000, -66000000, 51300000 };
        return;
    }
    lat = tenth(lat > 80 * E6 ? 80 * E6 : lat < -80 * E6 ? -80 * E6 : lat);
    lon = tenth(lon);
    h = half_h[zoom];
    /* as wide as a square degree needs here: 1 / cos(latitude) */
    a = (int64_t)lat * 18740330 / E6;   /* radians x 2^30: a degree is 2^30 x pi / 180 */
    maiden_sin_cos(a, &s, &c);
    half_w = ((int64_t)h * WXR_W / WXR_H << 30) / (c > 0 ? c : 1);
    v->south = lat - h;
    v->north = lat + h;
    if (lon - half_w < -180 * (int64_t)E6)      /* slid, not cut: the picture keeps its shape */
        lon = (int32_t)(half_w - 180 * (int64_t)E6);
    if (lon + half_w > 180 * (int64_t)E6)
        lon = (int32_t)(180 * (int64_t)E6 - half_w);
    v->west = (int32_t)(lon - half_w);
    v->east = (int32_t)(lon + half_w);
}

struct out { char *p; int n, size; };

static void put(struct out *o, const char *t)
{
    for (; *t; t++, o->n++)
        if (o->n < o->size)
            o->p[o->n] = *t;
}

/* degrees with three decimals: "-71.345" */
static void put_deg(struct out *o, int32_t e6)
{
    char t[12];
    int k = sizeof t - 1;
    uint32_t v = (uint32_t)(e6 < 0 ? -(int64_t)e6 : e6) / 1000;

    if (e6 < 0 && v)
        put(o, "-");
    t[k] = 0;
    for (int i = 0; i < 3; i++, v /= 10)
        t[--k] = (char)('0' + v % 10);
    t[--k] = '.';
    do
        t[--k] = (char)('0' + v % 10);
    while (v /= 10);
    put(o, t + k);
}

int wxr_path(const struct wxr_view *v, char *out, int size)
{
    struct out o = { out, 0, size };

    put(&o, "/geoserver/ows?service=WMS&version=1.1.1&request=GetMap&srs=EPSG:4326&width=384&height=226"
            "&format=image/png8&bgcolor=0x10141C&layers=regions_bref_qcd,geopolitical&styles=&bbox=");
    put_deg(&o, v->west);
    put(&o, ",");
    put_deg(&o, v->south);
    put(&o, ",");
    put_deg(&o, v->east);
    put(&o, ",");
    put_deg(&o, v->north);
    if (o.n >= size)
        return -1;
    out[o.n] = 0;
    return o.n;
}

int wxr_xy(const struct wxr_view *v, int32_t lat, int32_t lon, int *x, int *y)
{
    if (lat <= v->south || lat > v->north || lon < v->west || lon >= v->east)
        return -1;
    *x = (int)(((int64_t)lon - v->west) * WXR_W / ((int64_t)v->east - v->west));
    *y = (int)(((int64_t)v->north - lat) * WXR_H / ((int64_t)v->north - v->south));
    return 0;
}

/* ------------------------------------------------------------- the PNG */

static uint32_t be32(const uint8_t *p)
{
    return (uint32_t)p[0] << 24 | (uint32_t)p[1] << 16 | (uint32_t)p[2] << 8 | p[3];
}

/* the next chunk at @w->at: its kind, 0 none whole; its bytes from @*d, @*n */
static uint32_t chunk(struct wxr_work *w, const uint8_t **d, uint32_t *n)
{
    uint32_t kind;

    if (w->n - w->at < 12)
        return 0;
    *n = be32(w->p + w->at);
    kind = be32(w->p + w->at + 4);
    if (*n > w->n - w->at - 12)
        return 0;
    *d = w->p + w->at + 8;
    w->at += 12 + *n;
    return kind;
}

#define IHDR 0x49484452u
#define PLTE 0x504C5445u
#define IDAT 0x49444154u
#define IEND 0x49454E44u

/* the pixels' packed bytes: every IDAT, one after the other */
static int next_byte(void *ctx)
{
    struct wxr_work *w = ctx;

    while (!w->left) {
        const uint8_t *d;
        uint32_t n;

        if (chunk(w, &d, &n) != IDAT)
            return -1;
        w->at -= 4 + n;                 /* back to its first byte */
        w->left = n;
    }
    if (--w->left == 0) {
        int c = w->p[w->at];

        w->at += 5;                     /* and past its check */
        return c;
    }
    return w->p[w->at++];
}

/* a colour of the server's as ours: its borders are black, thinned to the
 * background at their edges: turned round, light on dark */
static uint16_t colour(int r, int g, int b)
{
    if (r <= 0x10 && g <= 0x14 && b <= 0x1C) {
        int k = 0x14 - g;               /* 0 the background .. 20 the middle of a line */

        return WXR_RGB(0x10 + k * (0x90 - 0x10) / 0x14, 0x14 + k * (0x98 - 0x14) / 0x14,
                       0x1C + k * (0xA8 - 0x1C) / 0x14);
    }
    return WXR_RGB(r, g, b);
}

static int paeth(int a, int b, int c)
{
    int p = a + b - c, pa = p < a ? a - p : p - a, pb = p < b ? b - p : p - b, pc = p < c ? c - p : p - c;

    return pa <= pb && pa <= pc ? a : pb <= pc ? b : c;
}

static int decode(struct wxr_work *w, uint16_t *fb)
{
    static const uint8_t sig[8] = { 0x89, 'P', 'N', 'G', 13, 10, 26, 10 };
    const uint8_t *d = 0;
    uint32_t n = 0, kind;
    int depth, stride, colours = 0;

    if (w->n < 8 || memcmp(w->p, sig, 8))
        return WXR_NOT_PNG;
    w->at = 8;
    if (chunk(w, &d, &n) != IHDR || n != 13)
        return WXR_NOT_PNG;
    depth = d[8];
    if (be32(d) != WXR_W || be32(d + 4) != WXR_H || d[9] != 3 || d[10] || d[11] || d[12] ||
        (depth != 1 && depth != 2 && depth != 4 && depth != 8))
        return WXR_KIND;
    for (;;) {
        uint32_t was = w->at;

        if (!(kind = chunk(w, &d, &n)) || kind == IEND)
            return WXR_DATA;
        if (kind == IDAT) {
            w->at = was;
            break;
        }
        if (kind == PLTE) {
            if (!n || n > 768 || n % 3)
                return WXR_DATA;
            colours = (int)(n / 3);
            for (int i = 0; i < colours; i++)
                w->pal[i] = colour(d[3 * i], d[3 * i + 1], d[3 * i + 2]);
        }
    }
    if (!colours)
        return WXR_DATA;
    inflate_init(&w->z, next_byte, w);
    stride = (WXR_W * depth + 7) / 8;
    for (int y = 0; y < WXR_H; y++) {
        uint8_t *cur = w->row[y & 1], *up = w->row[!(y & 1)];
        int got = 0;

        while (got < 1 + stride) {
            int k = inflate_read(&w->z, cur + got, (uint32_t)(1 + stride - got));

            if (k <= 0)
                return WXR_DATA;
            got += k;
        }
        if (cur[0] > 4)
            return WXR_DATA;
        for (int i = 1; i <= stride; i++) {     /* a pixel is a byte or less: the one before is the left one */
            int a = i > 1 ? cur[i - 1] : 0, b = y ? up[i] : 0, c = i > 1 && y ? up[i - 1] : 0;

            cur[i] = (uint8_t)(cur[i] + (cur[0] == 1 ? a : cur[0] == 2 ? b : cur[0] == 3 ? (a + b) / 2
                                         : cur[0] == 4 ? paeth(a, b, c) : 0));
        }
        for (int x = 0; x < WXR_W; x++) {
            int bit = x * depth, v = cur[1 + bit / 8] >> (8 - depth - bit % 8) & ((1 << depth) - 1);

            if (v >= colours)
                return WXR_DATA;
            fb[y * WXR_W + x] = w->pal[v];
        }
    }
    return WXR_OK;
}

int wxr_decode(struct wxr_work *w, const uint8_t *png, uint32_t n, uint16_t *fb)
{
    int r;

    memset(w, 0, sizeof *w);
    w->p = png;
    w->n = n;
    r = decode(w, fb);
    if (r)
        for (int i = 0; i < WXR_W * WXR_H; i++)
            fb[i] = WXR_BG;
    return r;
}

/* ----------------------------------------------------------- the marks */

static void dot(uint16_t *fb, int x, int y, uint16_t c)
{
    if (x >= 0 && x < WXR_W && y >= 0 && y < WXR_H)
        fb[y * WXR_W + x] = c;
}

static void ring(uint16_t *fb, int cx, int cy, int r, uint16_t c)
{
    int x = r, y = 0, e = 1 - r;

    while (x >= y) {
        dot(fb, cx + x, cy + y, c), dot(fb, cx - x, cy + y, c), dot(fb, cx + x, cy - y, c);
        dot(fb, cx - x, cy - y, c), dot(fb, cx + y, cy + x, c), dot(fb, cx - y, cy + x, c);
        dot(fb, cx + y, cy - x, c), dot(fb, cx - y, cy - x, c);
        y++;
        if (e < 0)
            e += 2 * y + 1;
        else
            x--, e += 2 * (y - x) + 1;
    }
}

int wxr_marks(const struct wxr_view *v, int32_t lat, int32_t lon, int miles, uint16_t *fb)
{
    static const int16_t steps[] = { 200, 100, 50, 25, 10 };
    int64_t high = (int64_t)(v->north - v->south) * M_PER_DEG / E6;     /* the picture's height, metres */
    int x, y, step = 0, r = 0;

    if (wxr_xy(v, lat, lon, &x, &y))
        return 0;
    for (unsigned i = 0; i < sizeof steps / sizeof steps[0] && !step; i++) {
        r = (int)((int64_t)steps[i] * (miles ? 1609344 : 1000000) / 1000 * WXR_H / high);
        if (r >= 25 && r <= 56)         /* two of them fit */
            step = steps[i];
    }
    if (step) {
        ring(fb, x, y, r, WXR_RGB(0x60, 0x70, 0x90));
        ring(fb, x, y, 2 * r, WXR_RGB(0x60, 0x70, 0x90));
    }
    for (int i = -5; i <= 5; i++) {
        dot(fb, x + i, y - 1, 0), dot(fb, x + i, y + 1, 0), dot(fb, x - 1, y + i, 0), dot(fb, x + 1, y + i, 0);
    }
    for (int i = -5; i <= 5; i++)
        dot(fb, x + i, y, 0xFFFF), dot(fb, x, y + i, 0xFFFF);
    return step;
}
