/* STATIONS.CSV into the station list: see hc_stations.h */
#include "hc_stations.h"
#include <string.h>
#include "hs_pos.h"
#include "maiden.h"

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

int hc_stations_load(struct wst_list *l, const char *csv, uint32_t now_s, struct hc_load *st)
{
    char line[HC_LINE_MAX + 1];
    const char *s = csv;
    struct hc_load t = { 0, 0, 0 };

    wst_clear(l);
    while (s && *s) {
        int i = 0, cut = 0;

        for (; *s && *s != '\n' && *s != '\r'; s++) {
            if (i < HC_LINE_MAX)
                line[i++] = *s;
            else
                cut = 1;
        }
        line[i] = 0;
        while (*s == '\n' || *s == '\r')
            s++;
        {
            char call[WST_CALL];
            int32_t lat, lon;
            int r = line_parse(line, call, &lat, &lon);

            if (cut && r > 0)
                r = -1;                 /* too long to be read whole: not half read */
            if (r < 0)
                t.skipped++;
            else if (r > 0 && !wst_find(l, call) && l->n >= WST_N)
                t.over++;               /* full: the file's first WST_N are kept */
            else if (r > 0 && wst_put(l, call, lat, lon, WST_APRS, 0, 0, now_s))
                t.skipped++;
        }
    }
    t.placed = l->n;
    if (st)
        *st = t;
    return t.placed;
}
