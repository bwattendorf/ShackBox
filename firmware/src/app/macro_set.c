/* The pages' text macros: see macro_set.h */
#include <string.h>
#include "macro_set.h"

uint32_t macro_set_bytes(void)
{
    return sbx_macro_work_size();
}

int macro_set_open(struct macro_set *m, void *mem, uint32_t len)
{
    m->work = m->mem = 0;
    if (!mem || sbx_macro_work_init(mem, len) != 0)
        return -1;
    m->work = m->mem = mem;
    return 0;
}

void *macro_set_close(struct macro_set *m)
{
    void *mem = m->mem;

    if (m->work)
        sbx_macro_work_done(m->work);
    m->work = m->mem = 0;
    return mem;
}

int macro_set_label(struct macro_set *m, int mode, int slot, char *out)
{
    char text[SBX_MACRO_TEXT_MAX + 1];
    int r;

    out[0] = 0;
    if (!m->work)
        return SBX_MACRO_E_WORK;
    r = sbx_macro_get_in(m->work, mode, slot, out, SBX_MACRO_LABEL_MAX + 1, text, sizeof text);
    if (r < 0)
        out[0] = 0;
    return r < 0 ? r : 0;
}

int macro_set_text(struct macro_set *m, int mode, int slot, const struct sbx_macro_ctx *c, char *out, int cap)
{
    int at;

    if (cap < 1)
        return SBX_MACRO_E_LONG;
    out[0] = 0;
    if (!m->work)
        return SBX_MACRO_E_WORK;
    return sbx_macro_expand_in(m->work, mode, slot, c, out, cap, &at);
}

void macro_set_one_line(char *s)
{
    int n = 0;

    for (int i = 0; s[i]; i++) {
        char ch = s[i] == '\n' || s[i] == '\r' ? ' ' : s[i];

        if (ch == ' ' && (n == 0 || s[n - 1] == ' '))
            continue;                   /* no space first, none twice */
        s[n++] = ch;
    }
    while (n > 0 && s[n - 1] == ' ')
        n--;
    s[n] = 0;
}

/* @days from 1970-01-01 as a civil date (H. Hinnant's days-to-civil, for
 * days >= 0) */
static void civil(uint32_t days, int *y, int *mo, int *d)
{
    uint32_t z = days + 719468u, era = z / 146097u, doe = z - era * 146097u;
    uint32_t yoe = (doe - doe / 1460u + doe / 36524u - doe / 146096u) / 365u;
    uint32_t doy = doe - (365u * yoe + yoe / 4u - yoe / 100u), mp = (5u * doy + 2u) / 153u;

    *d = (int)(doy - (153u * mp + 2u) / 5u + 1u);
    *mo = (int)(mp < 10u ? mp + 3u : mp - 9u);
    *y = (int)(yoe + era * 400u) + (*mo <= 2);
}

static const char *or_none(const char *s)
{
    return s && s[0] ? s : 0;
}

void macro_set_ctx(struct sbx_macro_ctx *c, const char *mycall, const char *grid, const char *call, const char *rst,
                   uint32_t serial, uint32_t unix_s)
{
    memset(c, 0, sizeof *c);
    c->mycall = or_none(mycall);
    c->grid = or_none(grid);
    c->call = or_none(call);
    c->rst = or_none(rst);
    c->serial = serial;
    if (unix_s) {
        int y, mo, d;

        civil(unix_s / 86400u, &y, &mo, &d);
        c->year = (uint16_t)y;
        c->month = (uint8_t)mo;
        c->day = (uint8_t)d;
        c->hour = (uint8_t)(unix_s % 86400u / 3600u);
        c->minute = (uint8_t)(unix_s % 3600u / 60u);
    }
}
