/* The sums of "scan time": see scan_time.h */
#include "scan_time.h"

void scan_time_tune(struct scan_time *t)
{
    if (!t->tunes)
        t->wrong_ms = -1;
    t->tunes++;
    t->n = t->opened = 0;
}

static void most(int *m, int v)
{
    if (v > *m)
        *m = v;
}

void scan_time_hz(struct scan_time *t, int ms)
{
    t->taken++;
    most(&t->hz_ms, ms);
}

void scan_time_read(struct scan_time *t, int ms, const struct radio_look *r, int right, int open)
{
    if (r->there_ms < 0)
        return;                         /* not there yet: the channel before's */
    t->n++;
    t->unlocked += !r->locked;
    t->jump |= r->jump;
    if (t->n == 1)
        most(&t->first_ms, ms);
    if (t->n == 2)
        most(&t->second_ms, ms);
    most(&t->sent_ms, t->n == 1 ? ms - r->there_ms : 0);
    if (!right)
        most(&t->wrong_ms, r->there_ms);
    if (open && right && !t->opened) {
        t->opened = 1;
        most(&t->open_n, t->n);
    }
}

void scan_time_end(struct scan_time *t)
{
    t->lost += t->n < 2;
}

int scan_time_set(const struct scan_time *t)
{
    int ms = (t->wrong_ms < 0 ? 0 : t->wrong_ms) + 10;

    return ms + ms / 2;
}
