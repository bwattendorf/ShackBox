/* The repeater directory's shared logic: see rptdir.h */
#include "lib.h"
#include "radio.h"
#include "rptdir.h"

static const uint16_t ranges[RPTDIR_N_RANGES] = RPTDIR_RANGES;
static const struct {
    uint32_t mask;
    const char *name;
} bands[RPTDIR_N_BANDS] = {
    { 0, "All" },
    { SBX_RPT_BAND_2M, "2 m" },
    { SBX_RPT_BAND_70CM, "70 cm" },
    { SBX_RPT_BAND_6M, "6 m" },
    { SBX_RPT_BAND_10M, "10 m" },
};

uint32_t rptdir_range_km(int i)
{
    return ranges[i >= 0 && i < RPTDIR_N_RANGES ? i : 0];
}

uint32_t rptdir_band_mask(int i)
{
    return bands[i >= 0 && i < RPTDIR_N_BANDS ? i : 0].mask;
}

const char *rptdir_band_name(int i)
{
    return bands[i >= 0 && i < RPTDIR_N_BANDS ? i : 0].name;
}

static int32_t dist_e7(int32_t a, int32_t b)
{
    int64_t d = (int64_t)a - b;

    return (int32_t)(d < 0 ? (-d > INT32_MAX ? INT32_MAX : -d) : (d > INT32_MAX ? INT32_MAX : d));
}

int rptdir_moved(int32_t lat1, int32_t lon1, int32_t lat2, int32_t lon2)
{
    return dist_e7(lat1, lat2) >= RPTDIR_MOVED_E7 || dist_e7(lon1, lon2) >= RPTDIR_MOVED_E7;
}

/* ------------------------------------------------------------ tuning */

int rptdir_radio_mode(int sbx_mode)
{
    switch (sbx_mode) {
    case SBX_RPT_DV:   return RADIO_DV;
    case SBX_RPT_DMR:  return RADIO_DMR;
    case SBX_RPT_YSF:  return RADIO_YSF;
    case SBX_RPT_P25:  return RADIO_P25;
    case SBX_RPT_NXDN: return RADIO_NXDN48;     /* 6.25 kHz, as amateur NXDN repeaters mostly are */
    case SBX_RPT_M17:  return RADIO_M17;
    default:           return RADIO_FM;         /* FM, NFM, and what the file did not name */
    }
}

const char *rptdir_mode_name(int sbx_mode)
{
    static const char *const names[] = { "FM", "NFM", "DV", "DMR", "YSF", "P25", "NXDN", "M17", "?" };

    return sbx_mode >= 0 && sbx_mode <= SBX_RPT_OTHER ? names[sbx_mode] : "?";
}

uint32_t rptdir_hz(uint32_t khz)
{
    return khz * 1000u + (khz % 25 == 12 ? 500u : 0);
}

int rptdir_tune(const struct sbx_rpt *r, int (*can_tune)(uint32_t hz), uint32_t *hz, int *mode)
{
    uint32_t h;

    if (!r->out_khz || r->out_khz > UINT32_MAX / 1000)
        return -1;
    h = rptdir_hz(r->out_khz);
    if (can_tune && !can_tune(h))
        return -1;
    *hz = h;
    *mode = rptdir_radio_mode(r->mode);
    return 0;
}

/* ------------------------------------------------------------ the texts */

void rptdir_freq_text(char *t, int size, uint32_t khz)
{
    format(t, size, "%u.%03u", (unsigned)(khz / 1000), (unsigned)(khz % 1000));
}

void rptdir_offset_text(char *t, int size, int32_t offset_khz)
{
    uint32_t a = (uint32_t)(offset_khz < 0 ? -(int64_t)offset_khz : offset_khz);

    if (!offset_khz)
        format(t, size, "%s", "");
    else
        format(t, size, "%c%u.%03u", offset_khz < 0 ? '-' : '+', (unsigned)(a / 1000), (unsigned)(a % 1000));
}

void rptdir_tone_text(char *t, int size, int32_t tone_dhz, int32_t dcs)
{
    if (tone_dhz > 0)
        format(t, size, "%u.%u", (unsigned)(tone_dhz / 10), (unsigned)(tone_dhz % 10));
    else if (dcs > 0)
        format(t, size, "D%03u", (unsigned)dcs);
    else
        format(t, size, "%s", "");
}

void rptdir_dist_text(char *t, int size, uint32_t m)
{
    if (m == SBX_RPT_NO_DIST)           /* the list gives no position */
        format(t, size, "-");
    else if (m < 1000)
        format(t, size, "%u m", (unsigned)m);
    else if (m < 100000)
        format(t, size, "%u.%u km", (unsigned)(m / 1000), (unsigned)(m % 1000 / 100));
    else
        format(t, size, "%u km", (unsigned)((m + 500) / 1000));
}

const char *rptdir_compass(int32_t deg)
{
    static const char *const pts[8] = { "N", "NE", "E", "SE", "S", "SW", "W", "NW" };
    int32_t d = ((deg % 360) + 360) % 360;

    return pts[((d * 2 + 45) / 90) % 8];
}

/* @s into @t at *@at, then spaces to @width (at least one) */
static void column(char *t, int size, int *at, const char *s, int width)
{
    int start = *at;

    while (*s && *at < size - 1)
        t[(*at)++] = *s++;
    do {
        if (*at < size - 1)
            t[(*at)++] = ' ';
    } while (*at - start < width && *at < size - 1);
    t[*at] = 0;
}

void rptdir_row(char *t, int size, const struct sbx_rpt *r)
{
    char f[16];
    int at = 0;

    if (size < 1)
        return;
    t[0] = 0;
    rptdir_freq_text(f, sizeof f, r->out_khz);
    column(t, size, &at, f, 8);
    rptdir_offset_text(f, sizeof f, r->offset_khz);
    column(t, size, &at, f, 7);
    rptdir_tone_text(f, sizeof f, r->tone_dhz, r->dcs);
    column(t, size, &at, f, 6);
    column(t, size, &at, rptdir_mode_name(r->mode), 5);
    rptdir_dist_text(f, sizeof f, r->dist_m);
    column(t, size, &at, f, 8);
    column(t, size, &at, r->dist_m == SBX_RPT_NO_DIST ? "" : rptdir_compass(r->bearing), 3);
    if (r->call[0])
        column(t, size, &at, r->call, 0);
    column(t, size, &at, r->name, 0);
    while (at > 0 && t[at - 1] == ' ')  /* no spaces left at the end */
        t[--at] = 0;
}

int rptdir_mem_of(const struct sbx_rpt *r, struct mem_ch *c)
{
    int n = 0;

    memset(c, 0, sizeof *c);
    if (!r->out_khz || r->out_khz > UINT32_MAX / 1000)
        return -1;
    c->hz = rptdir_hz(r->out_khz);
    c->mode = (int8_t)rptdir_radio_mode(r->mode);
    /* "CALL NAME", cut to MEM_NAME; no commas (MEMORY.CSV's fields) */
    for (const char *s = r->call; *s && n < MEM_NAME; s++)
        c->name[n++] = *s == ',' ? ' ' : *s;
    if (r->call[0] && r->name[0] && n < MEM_NAME)
        c->name[n++] = ' ';
    for (const char *s = r->name; *s && n < MEM_NAME; s++)
        c->name[n++] = *s == ',' ? ' ' : *s;
    while (n > 0 && c->name[n - 1] == ' ')
        n--;
    c->name[n] = 0;
    return 0;
}

/* ------------------------------------------------------------ lines */

void rptdir_lines_init(struct rptdir_lines *l)
{
    l->n = 0;
    l->lines = 0;
}

static void give(struct rptdir_lines *l, void (*line)(const char *s, int n))
{
    int n = l->n;

    if (n > 0 && l->buf[n - 1] == '\r')
        n--;
    l->lines++;
    line(l->buf, n);
    l->n = 0;
}

void rptdir_lines_feed(struct rptdir_lines *l, const char *t, int n, void (*line)(const char *s, int n))
{
    for (int i = 0; i < n; i++) {
        if (t[i] == '\n') {
            give(l, line);
        } else if (l->n < RPTDIR_LINE) {
            l->buf[l->n++] = t[i];
        }                               /* past RPTDIR_LINE: the rest of the line dropped */
    }
}

void rptdir_lines_end(struct rptdir_lines *l, void (*line)(const char *s, int n))
{
    if (l->n)
        give(l, line);
}
