/* FM's noise squelch: see fm_sql.h */
#include "fm_sql.h"

int fm_sql_threshold(int sql)
{
    if (sql <= 0)
        return 0;
    if (sql >= 126)
        return FM_SQL_T_HI;
    return FM_SQL_T_LO + ((FM_SQL_T_HI - FM_SQL_T_LO) * (sql - 1) + 62) / 125;
}

void fm_sql_reset(struct fm_sql *s)
{
    s->open = 1;
    s->above = 0;
    s->below_ms = 0;
    s->live = 0;
}

/* one poll at the threshold @t (0 none); it closes 3 dB under that, or
 * under @least where that is higher */
static int step(struct fm_sql *s, int t, int least, int quiet, uint32_t dt_ms)
{
    int shut = t - FM_SQL_HYST > least ? t - FM_SQL_HYST : least;

    if (t == 0 || quiet < 0) {
        fm_sql_reset(s);                /* SQL 0, or no reading: open */
        return 1;
    }
    if (!s->live) {                     /* the first: no hang, no wait */
        s->live = 1;
        s->open = quiet >= t;
        s->above = 0;
        s->below_ms = 0;
        return s->open;
    }
    if (!s->open) {
        if (quiet < t) {
            s->above = 0;
        } else if (++s->above >= FM_SQL_OPEN_N) {
            s->open = 1;
            s->below_ms = 0;
        }
    } else if (quiet >= shut) {
        s->below_ms = 0;
    } else {
        uint32_t b = s->below_ms + dt_ms;

        s->below_ms = (uint16_t)(b > 60000u ? 60000u : b);
        if (s->below_ms >= FM_SQL_HANG_MS) {
            s->open = 0;
            s->above = 0;
        }
    }
    return s->open;
}

int fm_sql_step(struct fm_sql *s, int sql, int quiet, uint32_t dt_ms)
{
    return step(s, fm_sql_threshold(sql), FM_SQL_SHUT_LEAST, quiet, dt_ms);
}

int fm_sql_busy(int quiet, int carrier, int sql, int squelch_open)
{
    if (quiet < 0)
        return squelch_open != 0;       /* not known: the open squelch is all there is */
    return carrier || (sql > 0 && squelch_open);
}

int am_sql_quiet(int c)
{
    /* the least c for 1, 2, .. AM_SQL_MOST (fm_sql.h's formula) */
    static const uint8_t from[AM_SQL_MOST] = {
        24, 46, 68, 90, 110, 129, 146, 162, 176, 188,
        198, 207, 214, 220, 226, 230, 233, 236, 239, 241,
        243, 244, 246, 247, 248, 249, 249, 250, 251, 251,
    };
    int u = 0;

    if (c < 0)
        return -1;
    while (u < AM_SQL_MOST && c >= from[u])
        u++;
    return u;
}

int am_sql_step(struct fm_sql *s, int sql, int quiet, uint32_t dt_ms)
{
    return step(s, fm_sql_threshold(sql), AM_SQL_EMPTY + 1, quiet, dt_ms);
}

int am_sql_busy(int s_over, int quiet, int carrier)
{
    return s_over || (quiet >= 0 && carrier);
}
