/* STATIONS.CSV into the station list: see hc_stations.h */
#include "hc_stations.h"
#include <string.h>
#include "hs_pos.h"
#include "maiden.h"
#include "world_map.h"

/* one line (NUL-ended, no newline): 1 a station placed in @lat/@lon with
 * its call in @call, 0 nothing on it (blank, a comment), -1 malformed.
 * An over-long line cut to HC_LINE_MAX is still a comment if it starts as
 * one; any other cut line is refused by the caller. */
static int line_parse(char *line, char call[WST_CALL], int32_t *lat, int32_t *lon)
{
    char *p = line, *c1, *c2;
    int i = 0;

    while (*p == ' ' || *p == '\t')
        p++;
    if (!*p || *p == '#')
        return 0;
    for (; p[0] && p[0] != ',' && i < WST_CALL - 1; p++)
        call[i++] = p[0];
    call[i] = 0;
    if (*p != ',' || !call[0])
        return -1;
    c1 = p + 1;
    c2 = strchr(c1, ',');
    if (c2) {                           /* CALL,LAT,LON */
        if (hs_pos_deg(c1, (int)(c2 - c1), 0, lat) || hs_pos_deg(c2 + 1, (int)strlen(c2 + 1), 1, lon))
            return -1;
    } else if (maiden_pos(c1, lat, lon)) {          /* CALL,GRID */
        return -1;
    }
    return 1;
}

/* the next line of @*s into @call/@lat/@lon, @*s moved past it: as
 * line_parse, and -1 for a line too long to be read whole (not half read);
 * -2 at the end */
static int next_line(const char **s, char call[WST_CALL], int32_t *lat, int32_t *lon)
{
    char line[HC_LINE_MAX + 1];
    const char *p = *s;
    int i = 0, cut = 0, r;

    if (!p || !*p)
        return -2;
    for (; *p && *p != '\n' && *p != '\r'; p++) {
        if (i < HC_LINE_MAX)
            line[i++] = *p;
        else
            cut = 1;
    }
    line[i] = 0;
    while (*p == '\n' || *p == '\r')
        p++;
    *s = p;
    r = line_parse(line, call, lat, lon);
    return cut && r > 0 ? -1 : r;
}

int hc_stations_load(struct wst_list *l, const char *csv, uint32_t now_s, struct hc_load *st)
{
    uint8_t seen[WST_N];
    char call[WST_CALL];
    struct hc_load t = { 0, 0, 0 };
    const char *s;
    int32_t lat, lon;
    int r, n = 0;

    /* the stations still in the file keep their place in the list and
     * the time they were first placed (so they fade); the others go */
    memset(seen, 0, sizeof seen);
    for (s = csv; (r = next_line(&s, call, &lat, &lon)) != -2;) {
        const struct wst *w = r > 0 ? wst_find(l, call) : 0;

        if (w)
            seen[w - l->s] = 1;
    }
    for (int i = 0; i < l->n; i++)
        if (seen[i])
            l->s[n++] = l->s[i];
    if (n != l->n) {
        l->n = n;
        l->seq++;
    }
    /* then the file in order: a new call stamped @now_s */
    for (s = csv; (r = next_line(&s, call, &lat, &lon)) != -2;) {
        struct wst *w = r > 0 ? (struct wst *)wst_find(l, call) : 0;

        if (r < 0) {
            t.skipped++;
        } else if (r == 0) {
            continue;
        } else if (w) {
            uint32_t first = w->heard_s;

            if ((w->lat_e6 != lat || w->lon_e6 != lon) && !wst_put(l, call, lat, lon, WST_APRS, 0, 0, now_s))
                w->heard_s = first;     /* moved in the file: not heard again */
        } else if (l->n >= WST_N) {
            t.over++;                   /* full: the file's first WST_N are kept */
        } else if (wst_put(l, call, lat, lon, WST_APRS, 0, 0, now_s)) {
            t.skipped++;
        }
    }
    t.placed = l->n;
    if (st)
        *st = t;
    return t.placed;
}

int hc_stations_hit(const struct wst_list *l, int x, int y, int w, int h, int r, uint32_t now_s)
{
    int best = -1, best_d = r * r;

    for (int i = 0; i < l->n; i++) {
        int sx, sy, d;

        if (!wst_fade(&l->s[i], now_s))
            continue;
        wmap_xy(l->s[i].lat_e6, l->s[i].lon_e6, w, h, &sx, &sy);
        d = (sx - x) * (sx - x) + (sy - y) * (sy - y);
        if (d <= best_d) {
            best = i;
            best_d = d;
        }
    }
    return best;
}
