/* Which decodes the FT8 page's list shows, and their order: see ft8_list.h */
#include "lib.h"
#include "ft8_list.h"

static const int8_t snrs[FT8_SNR_STEPS] = { 0, -20, -15, -10, -5, 0 };
static const uint16_t kms[FT8_KM_STEPS] = { 0, 500, 1000, 3000, 5000, 10000 };

static int in(int v, int n)
{
    return v >= 0 && v < n ? v : 0;
}

void ft8_opt_read(const uint8_t b[2], struct ft8_opt *o)
{
    unsigned v = b[0] | (unsigned)b[1] << 8;

    o->sort = in(v & 7, FT8_SORTS);
    o->who = in(v >> 3 & 3, FT8_WHOS);
    o->worked = v >> 5 & 1;
    o->needed = v >> 6 & 1;
    o->snr = in(v >> 7 & 7, FT8_SNR_STEPS);
    o->km = in(v >> 10 & 7, FT8_KM_STEPS);
    o->where = in(v >> 13 & 3, FT8_WHERES);
    o->plain = v >> 15 & 1;
}

void ft8_opt_write(const struct ft8_opt *o, uint8_t b[2])
{
    unsigned v = (unsigned)(in(o->sort, FT8_SORTS) | in(o->who, FT8_WHOS) << 3 | !!o->worked << 5 | !!o->needed << 6 |
                            in(o->snr, FT8_SNR_STEPS) << 7 | in(o->km, FT8_KM_STEPS) << 10 |
                            in(o->where, FT8_WHERES) << 13 | (unsigned)!!o->plain << 15);

    b[0] = (uint8_t)v;
    b[1] = (uint8_t)(v >> 8);
}

int ft8_list_snr(int step)
{
    return snrs[in(step, FT8_SNR_STEPS)];
}

int ft8_list_km(int step)
{
    return kms[in(step, FT8_KM_STEPS)];
}

int ft8_opt_filters(const struct ft8_opt *o)
{
    return o->who || o->where || o->snr || o->km || o->worked || o->needed;
}

static int shown(const struct ft8_opt *o, const struct ft8_item *x)
{
    if (x->me)
        return 1;
    if (o->who && !x->cq && !(o->who == FT8_WHO_FREE && x->bye))
        return 0;
    if (o->snr && x->snr < ft8_list_snr(o->snr))
        return 0;
    if (o->km && x->km < ft8_list_km(o->km))
        return 0;
    if (o->where && !(o->where == FT8_OTHER_CONT ? x->cont : x->dxcc))
        return 0;
    return !(o->worked && x->worked) && !(o->needed && !x->needed);
}

/* 1: @a goes before @b */
static int before(int sort, const struct ft8_item *a, const struct ft8_item *b)
{
    int d = 0;

    if (sort != FT8_BY_TIME && a->me != b->me)
        return a->me;
    if (sort == FT8_BY_SNR)
        d = b->snr - a->snr;
    else if (sort == FT8_BY_KM)
        d = b->km - a->km;
    else if (sort == FT8_BY_HZ)
        d = a->hz - b->hz;
    else if (sort == FT8_BY_CALL)       /* no call: last */
        d = !a->call[0] != !b->call[0] ? !a->call[0] - !b->call[0] : strcmp(a->call, b->call);
    return d ? d < 0 : a->num > b->num;
}

static void order(int sort, struct ft8_item *it, int n)
{
    for (int i = 1; i < n; i++) {
        struct ft8_item x = it[i];
        int k = i;

        for (; k > 0 && before(sort, &x, &it[k - 1]); k--)
            it[k] = it[k - 1];
        it[k] = x;
    }
}

int ft8_list(const struct ft8_opt *o, struct ft8_item *it, int n, int *of)
{
    int m = 0;

    order(FT8_BY_TIME, it, n);
    if (o->sort != FT8_BY_TIME) {       /* each station's newest, before any is hidden */
        for (int i = 0; i < n; i++) {
            int k = 0;

            while (k < m && !(it[i].call[0] && !strcmp(it[k].call, it[i].call)))
                k++;
            if (k == m)
                it[m++] = it[i];
        }
        n = m;
        m = 0;
    }
    *of = n;
    for (int i = 0; i < n; i++)
        if (shown(o, &it[i]))
            it[m++] = it[i];
    if (o->sort != FT8_BY_TIME)
        order(o->sort, it, m);
    return m;
}
