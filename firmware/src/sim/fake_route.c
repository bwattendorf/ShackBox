/* A stand-in for shackbox-modes' route planner (shackbox_route.h), for the
 * simulator (sim.mk takes every .c file in sim/) and for the host test
 * tests/test_route_sim.c. It parses a GPX track or a waypoint list and the
 * repeater CSV (docs/REPEATERS.md), and keeps the repeaters near the route
 * in travel order, each with its distance from the route and how far along
 * the route it is.
 *
 * It is NOT the library: the real answers come from the radio's build
 * (crates/route). Here the distance from the route is the great-circle
 * distance to the NEAREST ROUTE POINT (not the library's cross-track
 * distance to each leg), which is enough for the simulator's pictures.
 * Integers and pointers only; one task. Nothing tunes or transmits. */
#include <math.h>
#include <stdint.h>
#include <stdlib.h>
#include "lib.h"
#include "shackbox_route.h"

#define MAX_PTS 2000
#define MAX_HITS SBX_ROUTE_MAX

struct pt { int32_t lat, lon; };
struct hit { struct sbx_route_rpt r; int used; };

enum { C_FREQ, C_OFFSET, C_INPUT, C_TONE, C_DCS, C_MODE, C_CALL, C_NAME, C_LAT, C_LON, C_N };

static const char *const col_names[C_N][3] = {
    { "frequency", "output", "freq" }, { "offset", 0, 0 }, { "input", 0, 0 },
    { "tone", "ctcss", "pl" },        { "dcs", 0, 0 },    { "mode", 0, 0 },
    { "call", "callsign", 0 },        { "name", "location", 0 },
    { "lat", "latitude", 0 },         { "lon", "long", "longitude" },
};

static struct {
    struct pt pts[MAX_PTS];
    int npts;
    uint64_t leg_m[MAX_PTS];            /* cumulative length to point i */
    uint64_t len_m;
    uint32_t max_m;
    int searching;
    int have_header, col[C_N];
    int lines, errors, matched;
    struct hit hits[MAX_HITS];
} s;

static int in_use;                      /* a work area was init'd */

static int valid(int32_t lat, int32_t lon)
{
    return (lat <= 900000000 && lat >= -900000000) && (lon <= 1800000000 && lon >= -1800000000);
}

/* great-circle distance, metres */
static uint32_t dist_m(int32_t la1, int32_t lo1, int32_t la2, int32_t lo2)
{
    double p1 = la1 * 1e-7 * M_PI / 180, p2 = la2 * 1e-7 * M_PI / 180;
    double dl = (lo2 - (double)lo1) * 1e-7 * M_PI / 180;
    double a = sin((p2 - p1) / 2) * sin((p2 - p1) / 2) + cos(p1) * cos(p2) * sin(dl / 2) * sin(dl / 2);
    double m = 2 * 6371000.0 * atan2(sqrt(a), sqrt(1 - a));

    return m >= 4294967295.0 ? 4294967295u : (uint32_t)lround(m);
}

uint32_t sbx_route_work_size(void)
{
    return 64;                          /* the state is a static here */
}

int sbx_route_work_init(void *mem, uint32_t len)
{
    if (!mem)
        return -1;
    if (len < 64)
        return -2;
    memset(&s, 0, sizeof s);
    in_use = 1;
    return 0;
}

void sbx_route_work_done(void *work)
{
    (void)work;
    in_use = 0;
}

void sbx_route_clear_in(void *work)
{
    (void)work;
    if (!in_use)
        return;
    s.npts = 0;
    s.searching = 0;
    s.have_header = 0;
    s.lines = s.errors = s.matched = 0;
    memset(s.hits, 0, sizeof s.hits);
}

static int add_point(int32_t lat, int32_t lon)
{
    if (!valid(lat, lon))
        return -3;
    if (s.npts >= MAX_PTS)
        return -2;
    s.pts[s.npts].lat = lat;
    s.pts[s.npts].lon = lon;
    s.npts++;
    s.searching = 0;
    return 0;
}

int sbx_route_point_in(void *work, int32_t lat_e7, int32_t lon_e7)
{
    (void)work;
    if (!in_use)
        return SBX_ROUTE_BAD_WORK;
    return add_point(lat_e7, lon_e7);
}

/* ------------------------------------------------------------ GPX */

static int is_name(char c)
{
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == ':' || c == '_' || c == '-';
}

static int point_tag(const char *name, int n)
{
    int c = -1;

    for (int i = 0; i < n; i++)
        if (name[i] == ':')
            c = i;
    name += c + 1;
    n -= c + 1;
    return (n == 5 && !memcmp(name, "trkpt", 5)) || (n == 5 && !memcmp(name, "rtept", 5)) ||
           (n == 3 && !memcmp(name, "wpt", 3));
}

/* the value of @key in @attrs (key="v" or key='v'); -1 if none */
static int attr(const char *a, int n, const char *key, char *out, int cap)
{
    int klen = (int)strlen(key), i = 0;

    while (i < n) {
        int start, nl;
        char q;

        while (i < n && !is_name(a[i]))
            i++;
        start = i;
        while (i < n && is_name(a[i]))
            i++;
        nl = i - start;
        {
            int j = i;
            while (j < n && a[j] == ' ')
                j++;
            if (j >= n || a[j] != '=') {
                if (i == start)
                    i++;
                continue;
            }
            j++;
            while (j < n && a[j] == ' ')
                j++;
            if (j >= n || (a[j] != '"' && a[j] != '\'')) {
                i = j > i ? j : i + 1;
                continue;
            }
            q = a[j++];
            {
                int vs = j;
                while (j < n && a[j] != q)
                    j++;
                if (j >= n)
                    return -1;
                if (nl == klen && !memcmp(a + start, key, klen)) {
                    int len = j - vs;
                    if (len >= cap)
                        len = cap - 1;
                    memcpy(out, a + vs, len);
                    out[len] = 0;
                    return 0;
                }
                i = j + 1;
            }
        }
    }
    return -1;
}

static int gpx_parse(const char *b, int n)
{
    int i = 0, added = 0;

    while (i < n) {
        int ns, gt;
        char lat[24], lon[24];
        char *end;
        double la, lo;

        while (i < n && b[i] != '<')
            i++;
        if (i >= n)
            break;
        i++;
        ns = i;
        while (i < n && is_name(b[i]))
            i++;
        if (!point_tag(b + ns, i - ns))
            continue;
        gt = i;
        while (gt < n && b[gt] != '>')
            gt++;
        if (attr(b + i, gt - i, "lat", lat, sizeof lat) || attr(b + i, gt - i, "lon", lon, sizeof lon)) {
            i = gt + 1;
            continue;
        }
        i = gt + 1;
        la = strtod(lat, &end);
        if (end == lat || *end)
            continue;
        lo = strtod(lon, &end);
        if (end == lon || *end)
            continue;
        if (!add_point((int32_t)lround(la * 1e7), (int32_t)lround(lo * 1e7)))
            added++;
    }
    return added;
}

int sbx_route_gpx_in(void *work, const char *bytes, int n)
{
    (void)work;
    if (!in_use)
        return SBX_ROUTE_BAD_WORK;
    if (!bytes || n < 0)
        return 0;
    s.searching = 0;
    return gpx_parse(bytes, n);
}

int sbx_route_waypoints_in(void *work, const char *bytes, int n)
{
    int added = 0, i = 0;

    (void)work;
    if (!in_use)
        return SBX_ROUTE_BAD_WORK;
    if (!bytes || n < 0)
        return 0;
    s.searching = 0;
    while (i < n) {
        char line[64];
        int len = 0, comma;
        char *end;
        double la, lo;

        while (i < n && bytes[i] != '\n') {
            if (len < (int)sizeof line - 1)
                line[len++] = bytes[i];
            i++;
        }
        i++;                            /* past the newline */
        while (len && (line[len - 1] == '\r' || line[len - 1] == ' '))
            len--;
        line[len] = 0;
        if (!len || line[0] == '#')
            continue;
        comma = -1;
        for (int k = 0; k < len; k++)
            if (line[k] == ',') {
                comma = k;
                break;
            }
        if (comma < 0)
            continue;
        line[comma] = 0;
        la = strtod(line, &end);
        if (end == line || *end)
            continue;
        lo = strtod(line + comma + 1, &end);
        if (end == line + comma + 1 || *end)
            continue;
        if (!add_point((int32_t)lround(la * 1e7), (int32_t)lround(lo * 1e7)))
            added++;
    }
    return added;
}

int sbx_route_begin_in(void *work, uint32_t max_m)
{
    (void)work;
    if (!in_use)
        return SBX_ROUTE_BAD_WORK;
    if (s.npts == 0)
        return -1;
    s.len_m = 0;
    s.leg_m[0] = 0;
    for (int i = 1; i < s.npts; i++) {
        s.len_m += dist_m(s.pts[i - 1].lat, s.pts[i - 1].lon, s.pts[i].lat, s.pts[i].lon);
        s.leg_m[i] = s.len_m;
    }
    s.max_m = max_m;
    s.searching = 1;
    s.have_header = 0;
    s.lines = s.errors = s.matched = 0;
    memset(s.hits, 0, sizeof s.hits);
    return s.npts;
}

/* ------------------------------------------------------------ the repeater CSV */

static int fields(const char *str, int n, char f[][32], int max)
{
    int k = 0, len = 0, quoted = 0;

    for (int i = 0; i <= n && k < max; i++) {
        char c = i < n ? str[i] : ',';

        if (c == '"') {
            quoted = !quoted;
        } else if (c == ',' && !quoted) {
            while (len && f[k][len - 1] == ' ')
                len--;
            f[k++][len] = 0;
            len = 0;
        } else if ((len || c != ' ') && len < 31) {
            f[k][len++] = c;
        }
    }
    return k;
}

static int same_word(const char *a, const char *b)
{
    for (; *a && *b; a++, b++)
        if ((*a | 0x20) != (*b | 0x20))
            return 0;
    return !*a && !*b;
}

static int32_t khz_of(const char *t, int *ok)
{
    char *end;
    double v = strtod(t, &end);

    *ok = end != t && !*end;
    return *ok ? (int32_t)lround(v * 1000.0) : 0;
}

static int mode_of(const char *t)
{
    static const struct { const char *name; int mode; } m[] = {
        { "", SBX_ROUTE_FM }, { "FM", SBX_ROUTE_FM }, { "NFM", SBX_ROUTE_NFM }, { "DSTAR", SBX_ROUTE_DV },
        { "D-STAR", SBX_ROUTE_DV }, { "DV", SBX_ROUTE_DV }, { "DMR", SBX_ROUTE_DMR }, { "YSF", SBX_ROUTE_YSF },
        { "C4FM", SBX_ROUTE_YSF }, { "P25", SBX_ROUTE_P25 }, { "NXDN", SBX_ROUTE_NXDN }, { "M17", SBX_ROUTE_M17 },
    };

    for (unsigned i = 0; i < sizeof m / sizeof m[0]; i++)
        if (same_word(t, m[i].name))
            return m[i].mode;
    return SBX_ROUTE_OTHER;
}

static void header(char f[][32], int k)
{
    s.have_header = 1;
    for (int c = 0; c < C_N; c++) {
        s.col[c] = -1;
        for (int i = 0; i < k && s.col[c] < 0; i++)
            for (int j = 0; j < 3 && col_names[c][j]; j++)
                if (same_word(f[i], col_names[c][j]))
                    s.col[c] = i;
    }
}

static const char *field(char f[][32], int k, int c)
{
    return s.col[c] >= 0 && s.col[c] < k ? f[s.col[c]] : "";
}

/* the nearest route point to (@lat,@lon): its distance and how far along */
static void approach(int32_t lat, int32_t lon, uint32_t *dist, uint64_t *along)
{
    uint32_t best = 4294967295u;
    uint64_t at = 0;

    for (int i = 0; i < s.npts; i++) {
        uint32_t d = dist_m(lat, lon, s.pts[i].lat, s.pts[i].lon);

        if (d < best) {
            best = d;
            at = s.leg_m[i];
        }
    }
    *dist = best;
    *along = at;
}

static int same_rpt(const struct sbx_route_rpt *a, const struct sbx_route_rpt *b)
{
    return a->out_khz == b->out_khz && a->mode == b->mode && !strcmp(a->call, b->call);
}

static void resort(void)
{
    for (int i = 1; i < MAX_HITS && s.hits[i].used; i++)
        for (int j = i; j > 0 && s.hits[j - 1].used && s.hits[j].r.along_m < s.hits[j - 1].r.along_m; j--) {
            struct hit tmp = s.hits[j - 1];

            s.hits[j - 1] = s.hits[j];
            s.hits[j] = tmp;
        }
}

static void insert(const struct sbx_route_rpt *r)
{
    int pos = -1;

    for (int i = 0; i < MAX_HITS; i++)
        if (s.hits[i].used && same_rpt(&s.hits[i].r, r)) {
            if (r->dist_m < s.hits[i].r.dist_m) {
                s.hits[i].r = *r;
                resort();
            }
            return;
        }
    for (int i = 0; i < MAX_HITS; i++)
        if (!s.hits[i].used || r->along_m < s.hits[i].r.along_m) {
            pos = i;
            break;
        }
    if (pos < 0)
        return;
    for (int i = MAX_HITS - 1; i > pos; i--)
        s.hits[i] = s.hits[i - 1];
    s.hits[pos].r = *r;
    s.hits[pos].used = 1;
}

void sbx_route_line_in(void *work, const char *line, int n)
{
    char f[16][32];
    struct sbx_route_rpt r;
    int k, ok, ok2;
    char *end;
    double v;
    uint32_t d;
    uint64_t along;

    (void)work;
    if (!in_use || !s.searching || !line || n < 0)
        return;
    while (n && (line[n - 1] == '\r' || line[n - 1] == ' '))
        n--;
    s.lines++;
    if (!n || line[0] == '#') {
        s.lines--;                      /* a comment or blank is not a data line */
        return;
    }
    k = fields(line, n, f, 16);
    if (!s.have_header) {
        s.lines--;
        header(f, k);
        return;
    }
    memset(&r, 0, sizeof r);
    r.out_khz = (uint32_t)khz_of(field(f, k, C_FREQ), &ok);
    v = strtod(field(f, k, C_LAT), &end);
    ok2 = end != field(f, k, C_LAT) && !*end && v >= -90 && v <= 90;
    r.lat_e7 = (int32_t)lround(v * 1e7);
    v = strtod(field(f, k, C_LON), &end);
    ok2 = ok2 && end != field(f, k, C_LON) && !*end && v >= -180 && v <= 180;
    r.lon_e7 = (int32_t)lround(v * 1e7);
    if (!ok || !ok2 || !r.out_khz) {
        s.errors++;
        return;
    }
    if (field(f, k, C_OFFSET)[0])
        r.offset_khz = khz_of(field(f, k, C_OFFSET), &ok);
    else if (field(f, k, C_INPUT)[0])
        r.offset_khz = khz_of(field(f, k, C_INPUT), &ok) - (int32_t)r.out_khz;
    if (field(f, k, C_TONE)[0] && !same_word(field(f, k, C_TONE), "none"))
        r.tone_dhz = (int32_t)lround(strtod(field(f, k, C_TONE), 0) * 10);
    r.dcs = atoi(field(f, k, C_DCS));
    r.mode = mode_of(field(f, k, C_MODE));
    format(r.call, sizeof r.call, "%s", field(f, k, C_CALL));
    format(r.name, sizeof r.name, "%s", field(f, k, C_NAME));
    approach(r.lat_e7, r.lon_e7, &d, &along);
    if (s.max_m && d > s.max_m)
        return;
    r.dist_m = d;
    r.along_m = along;
    s.matched++;
    insert(&r);
}

int sbx_route_count_in(void *work)
{
    int n = 0;

    (void)work;
    if (!in_use)
        return SBX_ROUTE_BAD_WORK;
    while (n < MAX_HITS && s.hits[n].used)
        n++;
    return n;
}

uint64_t sbx_route_len_m_in(void *work)
{
    (void)work;
    return in_use ? s.len_m : 0;
}

void sbx_route_stats_in(void *work, int *lines, int *errors, int *matched)
{
    (void)work;
    if (!in_use)
        return;
    if (lines)
        *lines = s.lines;
    if (errors)
        *errors = s.errors;
    if (matched)
        *matched = s.matched;
}

int sbx_route_get_in(void *work, int i, struct sbx_route_rpt *out)
{
    (void)work;
    if (!out)
        return -1;
    if (!in_use)
        return SBX_ROUTE_BAD_WORK;
    if (i < 0 || i >= MAX_HITS || !s.hits[i].used)
        return -1;
    *out = s.hits[i].r;
    return 0;
}

int sbx_route_preset_line_in(void *work, int i, char *out, int cap)
{
    (void)work;
    if (!out || cap <= 0)
        return 0;
    if (!in_use)
        return SBX_ROUTE_BAD_WORK;
    if (i < 0 || i >= MAX_HITS || !s.hits[i].used)
        return -1;
    return 0;                           /* the preset line is the library's; the stand-in offers none */
}
