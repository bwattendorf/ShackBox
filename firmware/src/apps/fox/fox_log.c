/* Fox hunting's readings and sums: see fox_log.h. Integers only (the
 * LVGL task): maiden.c's CORDIC for the sines and the lengths. */
#include "fox_log.h"
#include "lib.h"
#include "maiden.h"

#define PI_Q30 3373259426LL             /* pi x 2^30 */

void fox_log_init(struct fox_log *l)
{
    memset(l, 0, sizeof *l);
}

void fox_log_run(struct fox_log *l, int on, uint32_t now_ms)
{
    if (on && !l->running) {
        l->next_ms = now_ms;            /* the first reading at once */
        if (!l->n && !l->n_marks)
            l->start_ms = now_ms;
    }
    l->running = !!on;
}

int fox_log_due(struct fox_log *l, uint32_t now_ms)
{
    if (!l->running || (int32_t)(now_ms - l->next_ms) < 0)
        return 0;
    l->next_ms += FOX_PERIOD_MS;
    if ((int32_t)(now_ms - l->next_ms) >= 0)    /* fell behind: on from now, not made up */
        l->next_ms = now_ms + FOX_PERIOD_MS;
    return 1;
}

const struct fox_pt *fox_log_add(struct fox_log *l, const struct fox_pt *p, uint32_t now_ms)
{
    struct fox_pt *q = &l->pt[l->n % FOX_PTS];

    if (!l->n && !l->n_marks)
        l->start_ms = now_ms;
    *q = *p;
    q->t_ms = now_ms - l->start_ms;
    if (!q->fix) {
        q->lat = q->lon = 0;
        l->no_fix++;
    } else if (l->n_top < FOX_TOP || q->db > l->top[FOX_TOP - 1].db) {
        /* into the strongest, strongest first; of equal ones the earlier stays */
        int j = l->n_top < FOX_TOP ? l->n_top++ : FOX_TOP - 1;

        while (j > 0 && l->top[j - 1].db < q->db) {
            l->top[j] = l->top[j - 1];
            j--;
        }
        l->top[j] = *q;
    }
    l->n++;
    return q;
}

uint32_t fox_log_kept(const struct fox_log *l)
{
    return l->n < FOX_PTS ? l->n : FOX_PTS;
}

const struct fox_pt *fox_log_get(const struct fox_log *l, uint32_t i)
{
    uint32_t kept = fox_log_kept(l);

    if (i >= kept)
        return 0;
    return &l->pt[(l->n - kept + i) % FOX_PTS];
}

const struct fox_mark *fox_log_mark(struct fox_log *l, int32_t lat, int32_t lon, int deg, uint16_t date,
                                    uint32_t sod, uint32_t now_ms)
{
    struct fox_mark *m = &l->mark[l->n_marks % FOX_MARKS];

    if (!l->n && !l->n_marks)
        l->start_ms = now_ms;
    deg %= 360;
    m->deg = (int16_t)(deg < 0 ? deg + 360 : deg);
    m->lat = lat;
    m->lon = lon;
    m->date = date;
    m->sod = sod;
    m->t_ms = now_ms - l->start_ms;
    l->n_marks++;
    return m;
}

uint32_t fox_log_marks(const struct fox_log *l)
{
    return l->n_marks < FOX_MARKS ? l->n_marks : FOX_MARKS;
}

const struct fox_mark *fox_log_get_mark(const struct fox_log *l, uint32_t i)
{
    uint32_t kept = fox_log_marks(l);

    if (i >= kept)
        return 0;
    return &l->mark[(l->n_marks - kept + i) % FOX_MARKS];
}

int fox_log_range(const struct fox_log *l, int *lo, int *hi)
{
    uint32_t kept = fox_log_kept(l);

    if (!kept)
        return 0;
    *lo = *hi = fox_log_get(l, 0)->db;
    for (uint32_t i = 1; i < kept; i++) {
        int d = fox_log_get(l, i)->db;

        if (d < *lo)
            *lo = d;
        if (d > *hi)
            *hi = d;
    }
    return 1;
}

/* ---- the local map ---- */

/* micro-degrees to radians x 2^30 (within -pi..pi) */
static int64_t udeg_q30(int64_t udeg)
{
    return udeg * PI_Q30 / 180000000;
}

void fox_view_init(struct fox_view *v, int32_t lat0, int32_t lon0)
{
    int64_t s, c;

    maiden_sin_cos(udeg_q30(lat0), &s, &c);
    v->lat0 = lat0;
    v->lon0 = lon0;
    v->k_lon = (int32_t)((int64_t)FOX_M_PER_DEG * 1000 * c >> 30);
    if (v->k_lon < 1)
        v->k_lon = 1;                   /* at a pole: not 0 */
}

void fox_view_xy(const struct fox_view *v, int32_t lat, int32_t lon, int32_t *east, int32_t *north)
{
    int64_t dlon = (int64_t)lon - v->lon0;

    if (dlon > 180000000)               /* across the date line: the short way */
        dlon -= 360000000;
    if (dlon < -180000000)
        dlon += 360000000;
    *east = (int32_t)(dlon * v->k_lon / 1000000000);
    *north = (int32_t)(((int64_t)lat - v->lat0) * FOX_M_PER_DEG / 1000000);
}

void fox_view_pos(const struct fox_view *v, int32_t east, int32_t north, int32_t *lat, int32_t *lon)
{
    int64_t x = v->lon0 + (int64_t)east * 1000000000 / v->k_lon;

    if (x > 180000000)
        x -= 360000000;
    if (x < -180000000)
        x += 360000000;
    *lat = v->lat0 + (int32_t)((int64_t)north * 1000000 / FOX_M_PER_DEG);
    *lon = (int32_t)x;
}

uint32_t fox_dist(int32_t east, int32_t north)
{
    int64_t len = 0;

    if (!east && !north)
        return 0;
    /* scaled up: the CORDIC's shifts need the bits. Scaled by a multiply,
     * not a left shift: east (and, by north's sign, the chosen term) can be
     * negative, and a left shift of a negative value is undefined in C */
    maiden_to_axis((north < 0 ? -(int64_t)north : north) * ((int64_t)1 << 20),
                   (north < 0 ? -(int64_t)east : east) * ((int64_t)1 << 20), &len);
    return (uint32_t)((len + (1 << 19)) >> 20);
}

int fox_bearing(int32_t east, int32_t north)
{
    int64_t a;
    int deg;

    if (!east && !north)
        return 0;
    /* the angle from north toward east: (north, east) onto the axis.
     * Scaled by a multiply, not a left shift: either term can be negative
     * here, and a left shift of a negative value is undefined in C */
    a = north < 0 ? maiden_to_axis(-(int64_t)north * ((int64_t)1 << 20), -(int64_t)east * ((int64_t)1 << 20), 0)
                  : maiden_to_axis((int64_t)north * ((int64_t)1 << 20), (int64_t)east * ((int64_t)1 << 20), 0);
    deg = (int)((a * 180 + (a < 0 ? -PI_Q30 / 2 : PI_Q30 / 2)) / PI_Q30);
    if (north < 0)
        deg += 180;
    deg %= 360;
    return deg < 0 ? deg + 360 : deg;
}

void fox_dir(int deg, int32_t *e, int32_t *n)
{
    int64_t s, c;

    deg %= 360;
    if (deg < 0)
        deg += 360;
    if (deg > 180)
        deg -= 360;
    maiden_sin_cos((int64_t)deg * PI_Q30 / 180, &s, &c);
    *e = (int32_t)(s >> 15);
    *n = (int32_t)(c >> 15);
}

/* ---- the best guess ---- */

/* 10^(d/10) x 16, d 0..30 dB */
static const uint16_t power_q4[31] = {
    16, 20, 25, 32, 40, 50, 64, 80, 101, 127, 160, 201, 254, 319, 402, 506, 638, 803, 1011, 1273, 1600,
    2014, 2536, 3193, 4019, 5060, 6370, 8020, 10096, 12710, 16000,
};

void fox_guess(const struct fox_log *l, struct fox_guess *g)
{
    const struct fox_pt *top = l->top;
    int n = l->n_top, weakest;
    struct fox_view v;
    int64_t se = 0, sn = 0, sw = 0, ss = 0;

    memset(g, 0, sizeof *g);
    if (n) {
        g->best_db = top[0].db;
        g->best_lat = top[0].lat;
        g->best_lon = top[0].lon;
    }
    g->used = n;
    if (n < FOX_TOP_MIN)
        return;
    weakest = top[n - 1].db;
    fox_view_init(&v, top[0].lat, top[0].lon);
    for (int i = 0; i < n; i++) {
        int32_t e, no;
        int d = top[i].db - weakest;
        int64_t w = power_q4[d > 30 ? 30 : d];

        fox_view_xy(&v, top[i].lat, top[i].lon, &e, &no);
        se += w * e;
        sn += w * no;
        sw += w;
    }
    se /= sw;
    sn /= sw;
    for (int i = 0; i < n; i++) {
        int32_t e, no;
        int d = top[i].db - weakest;
        int64_t w = power_q4[d > 30 ? 30 : d], r;

        fox_view_xy(&v, top[i].lat, top[i].lon, &e, &no);
        r = fox_dist((int32_t)(e - se), (int32_t)(no - sn));
        ss += w * r * r;
    }
    {
        int64_t var = ss / sw;          /* m^2; its root by halving */
        uint32_t lo = 0, hi = 1000000;

        while (lo < hi) {
            uint32_t mid = (lo + hi + 1) / 2;

            if ((int64_t)mid * mid <= var)
                lo = mid;
            else
                hi = mid - 1;
        }
        g->spread_m = lo;
    }
    fox_view_pos(&v, (int32_t)se, (int32_t)sn, &g->lat, &g->lon);
    g->ok = 1;
}

/* ---- bearings crossing ---- */

int fox_rays_cross(int32_t e1, int32_t n1, int d1, int32_t e2, int32_t n2, int d2, int32_t *e, int32_t *n)
{
    int32_t a1, b1, a2, b2;
    int64_t cross, qe = (int64_t)e2 - e1, qn = (int64_t)n2 - n1, t1, t2;

    fox_dir(d1, &a1, &b1);
    fox_dir(d2, &a2, &b2);
    cross = (int64_t)a1 * b2 - (int64_t)b1 * a2;          /* sin of the angle between, x 2^30 */
    if (cross < 37470000 && cross > -37470000)          /* within 2 degrees of parallel */
        return 0;
    t1 = (qe * b2 - qn * a2) * 32768 / cross;           /* metres along each */
    t2 = (qe * b1 - qn * a1) * 32768 / cross;
    if (t1 <= 0 || t2 <= 0 || t1 > FOX_CROSS_MAX || t2 > FOX_CROSS_MAX)
        return 0;
    *e = (int32_t)(e1 + t1 * a1 / 32768);
    *n = (int32_t)(n1 + t1 * b1 / 32768);
    return 1;
}

void fox_cross(const struct fox_log *l, struct fox_cross *c)
{
    uint32_t k = fox_log_marks(l);
    struct fox_view v;
    int64_t se = 0, sn = 0;

    memset(c, 0, sizeof *c);
    if (k < 2)
        return;
    fox_view_init(&v, fox_log_get_mark(l, 0)->lat, fox_log_get_mark(l, 0)->lon);
    for (uint32_t i = 0; i < k; i++)
        for (uint32_t j = i + 1; j < k; j++) {
            const struct fox_mark *a = fox_log_get_mark(l, i), *b = fox_log_get_mark(l, j);
            int32_t ea, na, eb, nb, e, n;

            fox_view_xy(&v, a->lat, a->lon, &ea, &na);
            fox_view_xy(&v, b->lat, b->lon, &eb, &nb);
            if (fox_rays_cross(ea, na, a->deg, eb, nb, b->deg, &e, &n)) {
                se += e;
                sn += n;
                c->pairs++;
            }
        }
    if (c->pairs)
        fox_view_pos(&v, (int32_t)(se / c->pairs), (int32_t)(sn / c->pairs), &c->lat, &c->lon);
}

int fox_colour(int db, int lo, int hi)
{
    int c;

    if (hi <= lo)
        return FOX_COLOURS - 1;
    c = (db - lo) * FOX_COLOURS / (hi - lo + 1);
    return c < 0 ? 0 : c >= FOX_COLOURS ? FOX_COLOURS - 1 : c;
}

int fox_scope_level(const uint8_t *line, int bins, uint32_t lo_hz, uint32_t span_hz, uint32_t hz)
{
    int b, best = -1;

    if (!line || bins <= 0 || !span_hz || hz < lo_hz || hz - lo_hz >= span_hz)
        return FOX_NO_LEVEL;
    b = (int)((uint64_t)(hz - lo_hz) * (uint32_t)bins / span_hz);
    for (int i = b - 2; i <= b + 2; i++)
        if (i >= 0 && i < bins && line[i] > best)
            best = line[i];
    return best * 60 / 255;
}

/* ---- the card's lines ---- */

static int put_utc(char *o, int room, uint16_t date, uint32_t sod)
{
    if (!date)
        return 0;
    return format(o, room, "%04u-%02u-%02uT%02u:%02u:%02uZ", 1980u + (date >> 9), (unsigned)(date >> 5 & 15),
                  (unsigned)(date & 31), (unsigned)(sod / 3600 % 24), (unsigned)(sod / 60 % 60),
                  (unsigned)(sod % 60));
}

static int put_deg(char *o, int room, int32_t v)
{
    uint32_t a = v < 0 ? (uint32_t)-(int64_t)v : (uint32_t)v;

    return format(o, room, "%s%u.%06u", v < 0 ? "-" : "", (unsigned)(a / 1000000), (unsigned)(a % 1000000));
}

/* the line's start: kind, utc, t_s, lat, lon */
static int head(char *o, char kind, uint16_t date, uint32_t sod, uint32_t t_ms, int fix, int32_t lat, int32_t lon)
{
    int n = format(o, FOX_LINE, "%c,", kind);

    n += put_utc(o + n, FOX_LINE - n, date, sod);
    n += format(o + n, FOX_LINE - n, ",%u.%u,", (unsigned)(t_ms / 1000), (unsigned)(t_ms / 100 % 10));
    if (fix) {
        n += put_deg(o + n, FOX_LINE - n, lat);
        n += format(o + n, FOX_LINE - n, ",");
        n += put_deg(o + n, FOX_LINE - n, lon);
    } else {
        n += format(o + n, FOX_LINE - n, ",");
    }
    return n;
}

int fox_csv_pt(char *out, const struct fox_pt *p)
{
    int n = head(out, 'S', p->date, p->sod, p->t_ms, p->fix, p->lat, p->lon);

    n += format(out + n, FOX_LINE - n, ",%d,", p->db);
    if (p->scope != FOX_NO_LEVEL)
        n += format(out + n, FOX_LINE - n, "%d", p->scope);
    n += format(out + n, FOX_LINE - n, ",%u,%u,\r\n", (unsigned)p->att, (unsigned)p->rf);
    return n;
}

int fox_csv_mark(char *out, const struct fox_mark *m)
{
    int n = head(out, 'B', m->date, m->sod, m->t_ms, 1, m->lat, m->lon);

    n += format(out + n, FOX_LINE - n, ",,,,,%d\r\n", m->deg);
    return n;
}

/* a whole number from @s (to @end); 0, or -1 if not one */
static int number(const char *s, const char *end, int32_t *v)
{
    int neg = 0;
    int64_t x = 0;

    if (s < end && (*s == '-' || *s == '+'))
        neg = *s++ == '-';
    if (s >= end)
        return -1;
    for (; s < end; s++) {
        if (*s < '0' || *s > '9' || x > 100000000)
            return -1;
        x = x * 10 + *s - '0';
    }
    *v = (int32_t)(neg ? -x : x);
    return 0;
}

/* "41.714000" as micro-degrees (or "12.3" as ms, @scale 1000) */
static int decimal(const char *s, const char *end, int32_t scale, int32_t *v)
{
    const char *dot = s;
    int32_t whole, frac = 0, f = scale;
    int neg = s < end && *s == '-';

    while (dot < end && *dot != '.')
        dot++;
    if (number(s, dot, &whole))
        return -1;
    if (dot < end)
        for (const char *p = dot + 1; p < end; p++) {
            if (*p < '0' || *p > '9')
                return -1;
            if (f > 1) {
                f /= 10;
                frac += (*p - '0') * f;
            }
        }
    if (whole < -2000000000 / scale || whole > 2000000000 / scale)
        return -1;                      /* would not fit */
    *v = whole * scale + (neg ? -frac : frac);
    return 0;
}

static int two(const char *s)
{
    return s[0] >= '0' && s[0] <= '9' && s[1] >= '0' && s[1] <= '9' ? (s[0] - '0') * 10 + s[1] - '0' : -1;
}

/* "2026-12-16T14:46:55Z" (or "") */
static int utc(const char *s, const char *end, uint16_t *date, uint32_t *sod)
{
    int y, mo, d, h, mi, se;

    *date = 0;
    *sod = 0;
    if (s == end)
        return 0;
    if (end - s != 20 || s[4] != '-' || s[7] != '-' || s[10] != 'T' || s[13] != ':' || s[16] != ':' ||
        s[19] != 'Z')
        return -1;
    y = two(s) * 100 + two(s + 2);
    mo = two(s + 5), d = two(s + 8), h = two(s + 11), mi = two(s + 14), se = two(s + 17);
    if (two(s) < 0 || two(s + 2) < 0 || y < 1980 || y > 2107 || mo < 1 || mo > 12 || d < 1 || d > 31 ||
        h < 0 || h > 23 || mi < 0 || mi > 59 || se < 0 || se > 59)
        return -1;
    *date = (uint16_t)((y - 1980) << 9 | mo << 5 | d);
    *sod = (uint32_t)(h * 3600 + mi * 60 + se);
    return 0;
}

int fox_csv_parse(const char *line, struct fox_pt *p, struct fox_mark *m)
{
    const char *f[11], *e[11];
    const char *s = line;
    int k = 0;
    int32_t v, lat = 0, lon = 0, t_ms;
    uint16_t date;
    uint32_t sod;
    int fix;

    while (k < 11) {
        f[k] = s;
        while (*s && *s != ',' && *s != '\r' && *s != '\n')
            s++;
        e[k++] = s;
        if (*s != ',')
            break;
        s++;
    }
    if (k != 10 || f[0] + 1 != e[0] || (*f[0] != 'S' && *f[0] != 'B'))
        return 0;
    if (utc(f[1], e[1], &date, &sod) || decimal(f[2], e[2], 1000, &t_ms) || t_ms < 0)
        return 0;
    fix = f[3] != e[3];
    if (fix != (f[4] != e[4]))
        return 0;
    if (fix && (decimal(f[3], e[3], 1000000, &lat) || decimal(f[4], e[4], 1000000, &lon) ||
                lat < -90000000 || lat > 90000000 || lon < -180000000 || lon > 180000000))
        return 0;
    if (*f[0] == 'B') {
        if (!fix || number(f[9], e[9], &v) || v < 0 || v > 359)
            return 0;
        memset(m, 0, sizeof *m);
        m->date = date;
        m->sod = sod;
        m->t_ms = (uint32_t)t_ms;
        m->lat = lat;
        m->lon = lon;
        m->deg = (int16_t)v;
        return 'B';
    }
    memset(p, 0, sizeof *p);
    p->date = date;
    p->sod = sod;
    p->t_ms = (uint32_t)t_ms;
    p->fix = (uint8_t)fix;
    p->lat = lat;
    p->lon = lon;
    if (number(f[5], e[5], &v) || v < -54 || v > 60)
        return 0;
    p->db = (int8_t)v;
    p->scope = FOX_NO_LEVEL;
    if (f[6] != e[6]) {
        if (number(f[6], e[6], &v) || v < 0 || v > 60)
            return 0;
        p->scope = (int8_t)v;
    }
    if (number(f[7], e[7], &v) || (v != 0 && v != 1))
        return 0;
    p->att = (uint8_t)v;
    if (number(f[8], e[8], &v) || v < 0 || v > 255)
        return 0;
    p->rf = (uint8_t)v;
    return 'S';
}
