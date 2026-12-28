/* How the band scope looks: see scope_look.h */
#include "scope_look.h"
#include "lang.h"
#include "lib.h"
#include "theme_set.h"

static const uint8_t values[SLK_N] = { 0, 3, SLK_COLOURS, 3, 4, 3, 4 };
#define STRENGTH_MIN (-4)
#define STRENGTH_MAX 8

static int strength(const struct scope_look *l)
{
    return (int8_t)l->v[SLK_STRENGTH];
}

void scope_look_valid(struct scope_look *l)
{
    if (strength(l) < STRENGTH_MIN || strength(l) > STRENGTH_MAX)
        l->v[SLK_STRENGTH] = 0;
    for (int i = 1; i < SLK_N; i++)
        if (l->v[i] >= values[i])
            l->v[i] = 0;
}

/* the order the panel goes through, where the saved numbers' (0 the
 * default) is not from less to more */
static const uint8_t size_order[] = { 1, 0, 2 }, peak_order[] = { 1, 0, 2, 3 };

int scope_look_step(struct scope_look *l, int i, int d)
{
    const uint8_t *order = i == SLK_SIZE ? size_order : i == SLK_PEAK ? peak_order : 0;
    int was, at, lo = 0, hi;

    if (i < 0 || i >= SLK_N)
        return 0;
    scope_look_valid(l);
    if (i == SLK_STRENGTH) {
        was = at = strength(l);
        lo = STRENGTH_MIN, hi = STRENGTH_MAX;
    } else {
        was = at = l->v[i];
        hi = values[i] - 1;
        for (int k = 0; order && k <= hi; k++)
            if (order[k] == was)
                at = k;
    }
    at += d;
    at = at < lo ? lo : at > hi ? hi : at;
    if (order)
        at = order[at];
    l->v[i] = (uint8_t)at;
    return at != was;
}

const char *scope_look_name(int i)
{
    static const uint16_t t[SLK_N] = { STR_SLOOK_STRENGTH, STR_SLOOK_SPEED, STR_SLOOK_COLOR, STR_SLOOK_SIZE,
                                       STR_SLOOK_AVERAGE, STR_SLOOK_TRACE, STR_SLOOK_PEAK };

    return i >= 0 && i < SLK_N ? tr_id(t[i]) : "";
}

const char *scope_look_text(const struct scope_look *l, int i, char *buf)
{
    static const uint16_t t[SLK_N][SLK_COLOURS] = {
        [SLK_SPEED] = { STR_SLOOK_FAST, STR_SLOOK_MID, STR_SLOOK_SLOW },
        [SLK_COLOUR] = { STR_SLOOK_THEME, STR_SLOOK_BLUE, STR_SLOOK_RAINBOW, STR_SLOOK_AMBER, STR_SLOOK_GREEN,
                         STR_SLOOK_GREY },
        [SLK_SIZE] = { STR_SLOOK_MID, STR_SLOOK_SMALL, STR_SLOOK_LARGE },
        [SLK_TRACE] = { STR_SLOOK_FILL_LINE, STR_SLOOK_FILL, STR_SLOOK_LINE },
    };
    struct scope_look v = *l;

    scope_look_valid(&v);
    if (i == SLK_STRENGTH)
        format(buf, 12, "%s%d", strength(&v) > 0 ? "+" : "", strength(&v));
    else if (i == SLK_AVERAGE && v.v[i])
        format(buf, 12, "%d", v.v[i] + 1);
    else if (i == SLK_AVERAGE || (i == SLK_PEAK && v.v[i] == 1))
        format(buf, 12, "%s", tr(STR_DISP_OFF));
    else if (i == SLK_PEAK)
        format(buf, 12, "%s", v.v[i] == 0 ? "3 s" : v.v[i] == 2 ? "10 s" : tr(STR_DISP_ON));
    else if (i >= 0 && i < SLK_N)
        format(buf, 12, "%s", tr_id(t[i][v.v[i]]));
    else
        buf[0] = 0;
    return buf;
}

int scope_look_level(int level, int st)
{
    int v = SLK_FLOOR + (level - SLK_FLOOR) * (5 + st) / 5;

    return level <= SLK_FLOOR || !st ? level : v > 255 ? 255 : v;
}

int scope_look_every(const struct scope_look *l)
{
    return l->v[SLK_SPEED] == 1 ? 2 : l->v[SLK_SPEED] == 2 ? 4 : 1;
}

int scope_look_share(const struct scope_look *l)
{
    return l->v[SLK_SIZE] == 1 ? 34 : l->v[SLK_SIZE] == 2 ? 75 : 57;
}

int scope_look_hold(const struct scope_look *l)
{
    static const int8_t lines[4] = { 30, 0, 100, -1 };  /* about 10 lines a second */

    return lines[l->v[SLK_PEAK] & 3];
}

uint8_t scope_look_average(const struct scope_look *l, uint16_t *avg, uint8_t level)
{
    int n = l->v[SLK_AVERAGE] + 1, a = *avg;

    if (n <= 1 || n > 4) {
        *avg = (uint16_t)(level << 8);
        return level;
    }
    a += ((level << 8) - a) / n;
    *avg = (uint16_t)a;
    return (uint8_t)((a + 128) >> 8 > 255 ? 255 : (a + 128) >> 8);
}

int scope_look_palette(const struct scope_look *l)
{
    static const int8_t wf[SLK_COLOURS] = { -1, UI_WF_BLUE, UI_WF_RAINBOW, UI_WF_AMBER, UI_WF_GREEN, UI_WF_GREY };

    return l->v[SLK_COLOUR] < SLK_COLOURS ? wf[l->v[SLK_COLOUR]] : -1;
}
