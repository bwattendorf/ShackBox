/* STATIONS.CSV into the station list: see hc_stations.h */
#include "hc_stations.h"
#include <string.h>
#include "maiden.h"

int hc_deg(const char *s, int n, int lon, int32_t *out)
{
    int64_t whole = 0, frac = 0, scale = 1000000;
    int i = 0, neg = 0, seen = 0, dot = 0;
    int32_t limit = lon ? 180000000 : 90000000;

    while (i < n && (s[i] == ' ' || s[i] == '\t'))
        i++;
    if (i < n && (s[i] == '+' || s[i] == '-'))
        neg = s[i++] == '-';
    for (; i < n; i++) {
        char c = s[i];

        if (c == '.') {
            if (dot)
                return -1;
            dot = 1;
        } else if (c >= '0' && c <= '9') {
            seen = 1;
            if (!dot) {
                whole = whole * 10 + (c - '0');
                if (whole > 1000)
                    return -1;          /* far past any coordinate */
            } else if (scale > 1) {
                scale /= 10;
                frac += (int64_t)(c - '0') * scale;
            }
        } else if (c == ' ' || c == '\t' || c == '\r') {
            break;
        } else {
            return -1;
        }
    }
    while (i < n && (s[i] == ' ' || s[i] == '\t' || s[i] == '\r'))
        i++;
    if (!seen || i != n)
        return -1;
    {
        int64_t v = whole * 1000000 + frac;

        if (neg)
            v = -v;
        if (v < -limit || v > limit)
            return -1;
        *out = (int32_t)v;
    }
    return 0;
}

/* one line (NUL-ended, no newline) into @l */
static void line_in(struct wst_list *l, char *line, uint32_t now_s)
{
    char call[WST_CALL];
    char *p = line, *c1, *c2;
    int32_t lat, lon;
    int i = 0;

    while (*p == ' ' || *p == '\t')
        p++;
    if (!*p || *p == '#')
        return;
    for (; p[0] && p[0] != ',' && i < WST_CALL - 1; p++)
        call[i++] = p[0];
    call[i] = 0;
    if (*p != ',' || !call[0])
        return;
    c1 = p + 1;
    c2 = strchr(c1, ',');
    if (c2) {                           /* CALL,LAT,LON */
        if (hc_deg(c1, (int)(c2 - c1), 0, &lat) || hc_deg(c2 + 1, (int)strlen(c2 + 1), 1, &lon))
            return;
    } else if (maiden_pos(c1, &lat, &lon)) {        /* CALL,GRID */
        return;
    }
    wst_put(l, call, lat, lon, WST_APRS, 0, 0, now_s);
}

int hc_stations_load(struct wst_list *l, const char *csv, uint32_t now_s)
{
    char line[64];
    const char *s = csv;
    int i, count = 0;

    wst_clear(l);
    if (!s)
        return 0;
    while (*s) {
        for (i = 0; *s && *s != '\n' && *s != '\r' && i < (int)sizeof line - 1; s++)
            line[i++] = *s;
        line[i] = 0;
        while (*s && *s != '\n' && *s != '\r')  /* drop an over-long line's tail */
            s++;
        while (*s == '\n' || *s == '\r')
            s++;
        line_in(l, line, now_s);
    }
    for (i = 0; i < l->n; i++)
        count += wst_fade(&l->s[i], now_s) ? 1 : 0;
    return count;
}
