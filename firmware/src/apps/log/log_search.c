/* See log_search.h. Pure matching; the FFI gives band and mode class only. */
#include "log_search.h"

#include <string.h>

static char up(char c)
{
    return (c >= 'a' && c <= 'z') ? (char)(c - 32) : c;
}

/* 1 if @hay contains @needle, ignoring case, or @needle is empty */
static int has_sub(const char *hay, const char *needle)
{
    size_t nl = strlen(needle);
    if (!nl)
        return 1;
    if (!hay)
        return 0;
    for (size_t i = 0; hay[i]; i++) {
        size_t j = 0;
        while (j < nl && hay[i + j] && up(hay[i + j]) == up(needle[j]))
            j++;
        if (j == nl)
            return 1;
        if (!hay[i + j])
            break;
    }
    return 0;
}

void log_filter_all(struct log_filter *f)
{
    memset(f, 0, sizeof *f);
    f->band = -1;
    f->mode_class = -1;
}

int log_filter_active(const struct log_filter *f)
{
    return f->call[0] || f->from || f->to || f->band >= 0 || f->mode_class >= 0 ||
           f->park[0] || f->summit[0] || f->unconfirmed || f->unsent;
}

int log_match(const struct sbx_logj_entry *e, const struct log_filter *f, int sent)
{
    if (!has_sub(e->call, f->call))
        return 0;
    if (f->from && e->date < f->from)
        return 0;
    if (f->to && e->date > f->to)
        return 0;
    if (f->band >= 0 && sbx_logj_band_id(e->freq_hz) != f->band)
        return 0;
    if (f->mode_class >= 0 && sbx_logj_mode_class(e->mode, e->submode) != f->mode_class)
        return 0;
    if (f->park[0] && !has_sub(e->their_park, f->park))
        return 0;
    if (f->summit[0] && !has_sub(e->their_sota, f->summit))
        return 0;
    if (f->unconfirmed && e->conf)
        return 0;
    if (f->unsent && sent)
        return 0;
    return 1;
}
