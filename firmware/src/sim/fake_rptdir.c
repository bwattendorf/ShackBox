/* A stand-in for shackbox-modes' repeater directory (shackbox_rptdir.h),
 * for the simulator (sim.mk takes every .c file in sim/) and for the host
 * test tests/test_rptdir_sim.c (tests/test_rptdir_lib.c runs the same
 * checks on the library's own PC build when it is there).
 *
 * It reads the documented file (shackbox-modes docs/REPEATERS.md): '#'
 * lines and blank ones skipped; the first other line is the header, its
 * columns by name in any order and case; fields may be in double quotes;
 * the frequency and the position are needed, a line without them is
 * counted as not read. It keeps the 16 nearest within the distance and
 * the bands (and modes) asked, nearest first. It does not judge AHEAD (the
 * course's cone): the library does. It is not the library: the real
 * answers come from the radio's build. Nothing tunes or transmits. */
#include <math.h>
#include <stdint.h>
#include <stdlib.h>
#include "lib.h"
#include "shackbox_rptdir.h"

enum { C_FREQ, C_OFFSET, C_INPUT, C_TONE, C_DCS, C_MODE, C_CALL, C_NAME, C_LAT, C_LON, C_N };

static const char *const col_names[C_N][3] = {
    { "frequency", "output", "freq" }, { "offset", 0, 0 }, { "input", 0, 0 },
    { "tone", "ctcss", "pl" },        { "dcs", 0, 0 },    { "mode", 0, 0 },
    { "call", "callsign", 0 },        { "name", "location", 0 },
    { "lat", "latitude", 0 },         { "lon", "long", "longitude" },
};

static struct {
    int32_t lat, lon;
    uint32_t max_km, bands, modes;
    int have_header, col[C_N];          /* the field's place, -1 not in the file */
    int lines, errors, n;
    struct sbx_rpt r[16];
} rd;

int sbx_rptdir_begin(int32_t lat_e7, int32_t lon_e7, uint32_t max_km, uint32_t band_mask, uint32_t mode_mask,
                     int course_deg, int cone_deg)
{
    (void)course_deg, (void)cone_deg;
    if (lat_e7 > 900000000 || lat_e7 < -900000000 || lon_e7 > 1800000000 || lon_e7 < -1800000000)
        return -1;
    memset(&rd, 0, sizeof rd);
    rd.lat = lat_e7;
    rd.lon = lon_e7;
    rd.max_km = max_km;
    rd.bands = band_mask;
    rd.modes = mode_mask;
    return 0;
}

/* the line's fields, cut at commas outside quotes, into @f (NUL-ended) */
static int fields(const char *s, int n, char f[][32], int max)
{
    int k = 0, len = 0, quoted = 0;

    for (int i = 0; i <= n && k < max; i++) {
        char c = i < n ? s[i] : ',';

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

/* "146.940" (MHz) as kHz, or "-0.600" as signed kHz; 0 and *@ok 0 when not a number */
static int32_t khz_of(const char *t, int *ok)
{
    char *end;
    double v = strtod(t, &end);

    *ok = end != t && !*end;
    return *ok ? (int32_t)lround(v * 1000.0) : 0;
}

static uint32_t band_of(uint32_t khz)
{
    if (khz >= 28000 && khz <= 29700)   return SBX_RPT_BAND_10M;
    if (khz >= 50000 && khz <= 54000)   return SBX_RPT_BAND_6M;
    if (khz >= 144000 && khz <= 148000) return SBX_RPT_BAND_2M;
    if (khz >= 219000 && khz <= 225000) return SBX_RPT_BAND_125CM;
    if (khz >= 420000 && khz <= 450000) return SBX_RPT_BAND_70CM;
    return 0;
}

static int mode_of(const char *t)
{
    static const struct { const char *name; int mode; } m[] = {
        { "", SBX_RPT_FM }, { "FM", SBX_RPT_FM }, { "NFM", SBX_RPT_NFM }, { "DSTAR", SBX_RPT_DV },
        { "D-STAR", SBX_RPT_DV }, { "DV", SBX_RPT_DV }, { "DMR", SBX_RPT_DMR }, { "YSF", SBX_RPT_YSF }, { "C4FM", SBX_RPT_YSF },
        { "P25", SBX_RPT_P25 }, { "NXDN", SBX_RPT_NXDN }, { "M17", SBX_RPT_M17 },
    };

    for (unsigned i = 0; i < sizeof m / sizeof m[0]; i++)
        if (same_word(t, m[i].name))
            return m[i].mode;
    return SBX_RPT_OTHER;
}

/* great-circle distance (m) and the bearing (degrees true) from the radio */
static void dist_bearing(int32_t lat_e7, int32_t lon_e7, uint32_t *m, int32_t *deg)
{
    double p1 = rd.lat * 1e-7 * M_PI / 180, p2 = lat_e7 * 1e-7 * M_PI / 180;
    double dl = (lon_e7 - (double)rd.lon) * 1e-7 * M_PI / 180;
    double a = sin((p2 - p1) / 2) * sin((p2 - p1) / 2) + cos(p1) * cos(p2) * sin(dl / 2) * sin(dl / 2);
    double b = atan2(sin(dl) * cos(p2), cos(p1) * sin(p2) - sin(p1) * cos(p2) * cos(dl)) * 180 / M_PI;

    *m = (uint32_t)lround(2 * 6371000.0 * atan2(sqrt(a), sqrt(1 - a)));
    *deg = ((int32_t)lround(b) + 360) % 360;
}

static void header(char f[][32], int k)
{
    rd.have_header = 1;
    for (int c = 0; c < C_N; c++) {
        rd.col[c] = -1;
        for (int i = 0; i < k && rd.col[c] < 0; i++)
            for (int j = 0; j < 3 && col_names[c][j]; j++)
                if (same_word(f[i], col_names[c][j]))
                    rd.col[c] = i;
    }
}

static const char *field(char f[][32], int k, int c)
{
    return rd.col[c] >= 0 && rd.col[c] < k ? f[rd.col[c]] : "";
}

void sbx_rptdir_line(const char *s, int n)
{
    char f[16][32];
    struct sbx_rpt r;
    int k, ok, ok2, at;
    double v;
    char *end;

    rd.lines++;
    while (n && (s[n - 1] == '\r' || s[n - 1] == ' '))
        n--;
    if (!n || s[0] == '#')
        return;
    k = fields(s, n, f, 16);
    if (!rd.have_header) {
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
    if (!field(f, k, C_LAT)[0] && !field(f, k, C_LON)[0])
        ok2 = 2;                        /* no position: after all the others */
    if (!ok || !ok2 || !r.out_khz) {
        rd.errors++;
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
    dist_bearing(r.lat_e7, r.lon_e7, &r.dist_m, &r.bearing);
    if (ok2 == 2)
        r.dist_m = SBX_RPT_NO_DIST, r.bearing = 0;
    if ((ok2 != 2 && rd.max_km && r.dist_m > rd.max_km * 1000) || (rd.bands && !(band_of(r.out_khz) & rd.bands)) ||
        (rd.modes && !(rd.modes & (1u << r.mode))))
        return;
    /* kept in order, nearest first; the farthest falls off a full list */
    for (at = rd.n; at > 0 && rd.r[at - 1].dist_m > r.dist_m; at--)
        ;
    if (at >= 16)
        return;
    for (int i = (rd.n < 16 ? rd.n : 15); i > at; i--)
        rd.r[i] = rd.r[i - 1];
    rd.r[at] = r;
    if (rd.n < 16)
        rd.n++;
}

int sbx_rptdir_count(void)
{
    return rd.n;
}

int sbx_rptdir_get(int i, struct sbx_rpt *out)
{
    if (i < 0 || i >= rd.n)
        return -1;
    *out = rd.r[i];
    return 0;
}

void sbx_rptdir_stats(int *lines, int *errors)
{
    *lines = rd.lines;
    *errors = rd.errors;
}
