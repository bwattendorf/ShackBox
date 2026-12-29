/* The nearest parks from a list: see park_near.h */
#include "lib.h"
#include "park_near.h"
#include "rpt.h"

void park_near_start(struct park_near *p, int prog, int32_t lat_e6, int32_t lon_e6)
{
    memset(p, 0, sizeof *p);
    p->prog = prog;
    p->lat = lat_e6;
    p->lon = lon_e6;
    p->col_ref = p->col_name = p->col_lat = p->col_lon = p->col_live = -1;
}

/* the next field of the NUL-ended line at *@at into @out, cut to fit, its
 * quotes and the spaces around it left out: 1, or 0 no more */
static int column(const char *s, int *at, char *out, int size)
{
    int i = *at, n = 0, quoted;

    if (i < 0)
        return 0;
    while (s[i] == ' ')
        i++;
    if ((quoted = s[i] == '"'))
        i++;
    for (; s[i] && (quoted || s[i] != ','); i++) {
        if (quoted && s[i] == '"') {
            if (s[i + 1] != '"')
                break;
            i++;                        /* "" is one " */
        }
        if (n < size - 1)
            out[n++] = s[i];
    }
    while (s[i] && s[i] != ',')
        i++;
    while (n > 0 && out[n - 1] == ' ')
        n--;
    out[n] = 0;
    *at = s[i] ? i + 1 : -1;
    return 1;
}

static int word_is(const char *a, const char *b)
{
    for (; *a && *b; a++, b++)
        if ((*a >= 'A' && *a <= 'Z' ? *a + 32 : *a) != *b)
            return 0;
    return !*a && !*b;
}

/* "42.12345", "-71.5" as degrees x 10^6: 1, or 0 not a number up to @max */
static int degrees(const char *s, int32_t max, int32_t *out)
{
    int neg = *s == '-', any = 0;
    int64_t v = 0, unit = 1000000;

    if (*s == '-' || *s == '+')
        s++;
    for (; *s >= '0' && *s <= '9'; s++, any = 1)
        if ((v = v * 10 + *s - '0') > 180)
            return 0;
    v *= 1000000;
    if (*s == '.')
        for (s++; *s >= '0' && *s <= '9'; s++, any = 1)
            v += (*s - '0') * (unit /= 10);
    if (!any || *s || v > (int64_t)max * 1000000)
        return 0;
    *out = (int32_t)(neg ? -v : v);
    return 1;
}

static void head_line(struct park_near *p)
{
    char f[24];
    int at = 0, ref = -1, name = -1, lat = -1, lon = -1, live = -1;

    if ((uint8_t)p->line[0] == 0xEF && (uint8_t)p->line[1] == 0xBB && (uint8_t)p->line[2] == 0xBF)
        at = 3;                         /* a text file's mark, before the first field's quotes */
    for (int c = 0; column(p->line, &at, f, sizeof f); c++) {
        const char *t = f;

        if (ref < 0 && (word_is(t, "reference") || word_is(t, "ref") || word_is(t, "summitcode")))
            ref = c;
        else if (name < 0 && (word_is(t, "name") || word_is(t, "summitname")))
            name = c;
        else if (lat < 0 && (word_is(t, "latitude") || word_is(t, "lat")))
            lat = c;
        else if (lon < 0 && (word_is(t, "longitude") || word_is(t, "lon") || word_is(t, "long")))
            lon = c;
        else if (live < 0 && (word_is(t, "active") || word_is(t, "status")))
            live = c;
    }
    if (ref < 0 || lat < 0 || lon < 0)
        return;
    p->heading = 1;
    p->col_ref = ref;
    p->col_name = name;
    p->col_lat = lat;
    p->col_lon = lon;
    p->col_live = live;
}

static void place(struct park_near *p)
{
    struct park_near_row r;
    char f[PARK_NEAR_NAME + 1];
    int32_t lat = 0, lon = 0;
    int at = 0, ok = 0, i;

    memset(&r, 0, sizeof r);
    for (int c = 0; column(p->line, &at, f, sizeof f); c++) {
        if (c == p->col_ref)
            ok |= pota_ref_valid(p->prog, f, r.ref);
        else if (c == p->col_name)
            memcpy(r.name, f, sizeof f);
        else if (c == p->col_lat)
            ok |= degrees(f, 90, &lat) << 1;
        else if (c == p->col_lon)
            ok |= degrees(f, 180, &lon) << 2;
        else if (c == p->col_live && (word_is(f, "0") || word_is(f, "deleted") || word_is(f, "inactive") || word_is(f, "national")))
            return;
    }
    if (ok != 7 || (!lat && !lon))      /* 0, 0: no position given */
        return;
    p->rows++;
    r.m = rpt_metres(p->lat, p->lon, lat, lon, &r.point);
    for (i = p->n; i > 0 && p->best[i - 1].m > r.m; i--)
        if (i < PARK_NEAR_N)
            p->best[i] = p->best[i - 1];
    if (i < PARK_NEAR_N) {
        p->best[i] = r;
        if (p->n < PARK_NEAR_N)
            p->n++;
    }
}

static void line_end(struct park_near *p)
{
    p->line[p->len] = 0;
    if (p->len && p->heading)
        place(p);
    else if (p->len)
        head_line(p);
    p->len = 0;
}

void park_near_feed(struct park_near *p, const char *text, int n)
{
    for (int i = 0; i < n; i++) {
        if (text[i] == '\n' || text[i] == '\r')
            line_end(p);
        else if (text[i] && p->len < PARK_NEAR_LINE - 1)
            p->line[p->len++] = text[i];
    }
}

void park_near_end(struct park_near *p)
{
    line_end(p);
}
