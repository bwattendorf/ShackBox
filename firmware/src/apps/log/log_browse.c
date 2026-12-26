/* See log_browse.h. Pure: no card, no screen, nothing keys. */
#include "log_browse.h"

#include <string.h>

#include "shackbox_logj.h"

/* sbx_logj_read gives one record as a parsed entry; keep what the row shows */
struct parse_to {
    struct log_row *out;
    int have;
};

static void copy_str(char *dst, uint32_t cap, const char *src)
{
    uint32_t i = 0;
    if (!src) {
        dst[0] = 0;
        return;
    }
    for (; src[i] && i + 1 < cap; i++)
        dst[i] = src[i];
    dst[i] = 0;
}

int log_row_from_entry(const struct sbx_logj_entry *e, struct log_row *r)
{
    memset(r, 0, sizeof *r);
    if (!e->call || !e->call[0])
        return 0;                       /* no call: a deletion record or junk */
    r->date = e->date;
    r->time = e->time;
    r->freq_hz = e->freq_hz;
    r->id = e->id;
    r->rev = e->rev;
    r->conf = e->conf;
    copy_str(r->call, sizeof r->call, e->call);
    /* the submode is the mode people know it by (FT4, not MFSK); fall back */
    copy_str(r->mode, sizeof r->mode, (e->submode && e->submode[0]) ? e->submode : e->mode);
    return 1;
}

static void parse_cb(const struct sbx_logj_entry *e, void *user)
{
    struct parse_to *p = user;

    p->have = log_row_from_entry(e, p->out);
}

int log_row_parse(const uint8_t *rec, uint32_t n, struct log_row *out)
{
    struct parse_to p = { out, 0 };
    uint8_t line[512];

    sbx_logj_read(rec, n, line, sizeof line, 0, parse_cb, &p, 0);
    return p.have;
}

void log_win_reset(struct log_win *w, struct log_row *rows, uint32_t want,
                   uint32_t lo, uint32_t hi)
{
    w->rows = rows;
    w->want = want;
    w->lo = lo;
    w->hi = hi;
    w->fi = 0;
    w->got = 0;
    w->total = 0;
}

void log_win_put(struct log_win *w, const struct log_row *row)
{
    if (w->fi >= w->lo && w->fi < w->hi && w->got < w->want)
        w->rows[w->fi - w->lo] = *row;
    w->fi++;
    w->total++;
    if (w->fi > w->lo && w->fi <= w->hi)
        w->got = w->fi - w->lo;
}

void log_win_emit(const uint8_t *rec, uint32_t n, void *user)
{
    struct log_win *w = user;
    struct log_row row;

    if (!log_row_parse(rec, n, &row))
        return;                         /* not a contact (deletion/junk): skip */
    log_win_put(w, &row);
}
