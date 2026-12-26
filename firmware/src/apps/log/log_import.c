/* See log_import.h. Pure: no card, no screen, nothing keys. */
#include "log_import.h"

#define WITHIN_30_MIN 1800          /* seconds, as crates/logbook same_import */

void imp_reset(struct imp_slot *t, uint32_t n)
{
    for (uint32_t i = 0; i < n; i++)
        t[i].used = 0;
}

static int64_t s_abs(int64_t v)
{
    return v < 0 ? -v : v;
}

int imp_seen(struct imp_slot *t, uint32_t n, uint32_t call_hash, int band, int cls,
             int64_t stamp, int has_time)
{
    uint32_t h, i;

    if (!n)
        return IMP_FULL;            /* no table at all: nothing can be checked */
    if (!has_time)
        return IMP_NEW;             /* no time: never a duplicate, never stored */
    h = (call_hash * 2654435761u) % n;
    for (i = 0; i < n; i++) {
        struct imp_slot *s = &t[(h + i) % n];

        if (!s->used) {             /* an empty slot: not present, so store here */
            s->call_hash = call_hash;
            s->stamp = stamp;
            s->band = (int16_t)band;
            s->cls = (int16_t)cls;
            s->used = 1;
            return IMP_NEW;
        }
        if (s->call_hash == call_hash && s->band == (int16_t)band &&
            s->cls == (int16_t)cls && s_abs(stamp - s->stamp) <= WITHIN_30_MIN)
            return IMP_DUP;         /* the same contact within 30 minutes */
    }
    return IMP_FULL;                /* the table is full: kept, but not checked */
}
