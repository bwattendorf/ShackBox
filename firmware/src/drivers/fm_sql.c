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

int fm_sql_step(struct fm_sql *s, int sql, int quiet, uint32_t dt_ms)
{
    int t = fm_sql_threshold(sql);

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
    } else if (quiet >= t - FM_SQL_HYST) {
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

int fm_sql_busy(int quiet, int carrier, int sql, int squelch_open)
{
    if (quiet < 0)
        return squelch_open != 0;       /* not known: the open squelch is all there is */
    return carrier || (sql > 0 && squelch_open);
}
