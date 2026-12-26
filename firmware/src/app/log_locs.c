/* The logbook's station locations, the pure half: see log_locs.h */
#include "lib.h"
#include "log_locs.h"

#define USA 291
#define ALASKA 6
#define HAWAII 110
#define CANADA 1

/* the usual zones; a state over a zone's edge (Montana, Minnesota) has the
 * one most of it is in, and the operator is asked to look at it */
static const struct st { char ab[3]; uint8_t cq, itu; } usa[] = {
    { "AL", 4, 8 }, { "AZ", 3, 6 }, { "AR", 4, 7 }, { "CA", 3, 6 }, { "CO", 4, 7 }, { "CT", 5, 8 },
    { "DC", 5, 8 }, { "DE", 5, 8 }, { "FL", 5, 8 }, { "GA", 5, 8 }, { "IA", 4, 7 }, { "ID", 3, 6 },
    { "IL", 4, 8 }, { "IN", 4, 8 }, { "KS", 4, 7 }, { "KY", 4, 8 }, { "LA", 4, 7 }, { "MA", 5, 8 },
    { "MD", 5, 8 }, { "ME", 5, 8 }, { "MI", 4, 8 }, { "MN", 4, 7 }, { "MO", 4, 7 }, { "MS", 4, 8 },
    { "MT", 4, 7 }, { "NC", 5, 8 }, { "ND", 4, 7 }, { "NE", 4, 7 }, { "NH", 5, 8 }, { "NJ", 5, 8 },
    { "NM", 4, 7 }, { "NV", 3, 6 }, { "NY", 5, 8 }, { "OH", 4, 8 }, { "OK", 4, 7 }, { "OR", 3, 6 },
    { "PA", 5, 8 }, { "RI", 5, 8 }, { "SC", 5, 8 }, { "SD", 4, 7 }, { "TN", 4, 8 }, { "TX", 4, 7 },
    { "UT", 3, 6 }, { "VA", 5, 8 }, { "VT", 5, 8 }, { "WA", 3, 6 }, { "WI", 4, 8 }, { "WV", 5, 8 },
    { "WY", 4, 7 },
}, alaska[] = { { "AK", 1, 1 } }, hawaii[] = { { "HI", 31, 61 } }, canada[] = {
    { "AB", 4, 2 }, { "BC", 3, 2 }, { "MB", 4, 3 }, { "NB", 5, 9 }, { "NL", 5, 9 }, { "NS", 5, 9 },
    { "NT", 1, 0 }, { "NU", 2, 0 }, { "ON", 4, 4 }, { "PE", 5, 9 }, { "QC", 5, 4 }, { "SK", 4, 3 },
    { "YT", 1, 2 },
};

static const struct st *states(int32_t dxcc, int *n)
{
    switch (dxcc) {
    case USA:    *n = (int)(sizeof usa / sizeof usa[0]); return usa;
    case ALASKA: *n = 1; return alaska;
    case HAWAII: *n = 1; return hawaii;
    case CANADA: *n = (int)(sizeof canada / sizeof canada[0]); return canada;
    default:     *n = 0; return 0;
    }
}

static char up(char c)
{
    return c >= 'a' && c <= 'z' ? (char)(c - 32) : c;
}

static char low(char c)
{
    return c >= 'A' && c <= 'Z' ? (char)(c + 32) : c;
}

static int same(const char *a, const char *b)
{
    for (; *a && up(*a) == up(*b); a++, b++)
        ;
    return !*a && !*b;
}

/* @t without the spaces around it into @b (@size): 0 when it is too long or
 * has what is not a plain character */
static int trim(char *b, int size, const char *t)
{
    int n = 0;

    while (*t == ' ')
        t++;
    for (; t[n]; n++)
        if (n >= size - 1 || t[n] < ' ' || t[n] > '~')
            return 0;
    while (n && t[n - 1] == ' ')
        n--;
    memset(b, 0, (unsigned)size);
    memcpy(b, t, (unsigned)n);
    return 1;
}

int log_loc_set_name(struct log_loc *l, const char *t)
{
    char b[LOG_LOC_NAME];

    if (!trim(b, sizeof b, t) || !b[0])
        return 0;
    memcpy(l->name, b, sizeof b);
    return 1;
}

int log_loc_set_grid(struct log_loc *l, const char *t)
{
    char b[8];
    int n;

    if (!trim(b, sizeof b, t))
        return 0;
    n = (int)strlen(b);
    if (n && n != 4 && n != 6)
        return 0;
    for (int i = 0; i < n; i++) {
        b[i] = i < 2 ? up(b[i]) : low(b[i]);
        if (i < 2 ? b[i] < 'A' || b[i] > 'R' : i < 4 ? b[i] < '0' || b[i] > '9' : b[i] < 'a' || b[i] > 'x')
            return 0;
    }
    strcpy(l->grid, b);
    return 1;
}

int log_loc_state_kind(int32_t dxcc)
{
    int n;

    states(dxcc, &n);
    return !n ? LOG_LOC_NO_STATES : dxcc == CANADA ? LOG_LOC_PROVINCE : LOG_LOC_STATE;
}

int log_loc_state_zones(int32_t dxcc, const char *state, uint8_t *cq, uint8_t *itu)
{
    int n;
    const struct st *s = states(dxcc, &n);

    for (int i = 0; i < n; i++)
        if (same(s[i].ab, state)) {
            *cq = s[i].cq;
            *itu = s[i].itu;
            return 1;
        }
    return 0;
}

int log_loc_set_state(struct log_loc *l, const char *t, int32_t dxcc)
{
    char b[4];
    uint8_t cq, itu;

    if (!trim(b, sizeof b, t))
        return 0;
    if (b[0] && !log_loc_state_zones(dxcc, b, &cq, &itu))
        return 0;
    for (int i = 0; b[i]; i++)
        b[i] = up(b[i]);
    memcpy(l->state, b, sizeof b);
    return 1;
}

int log_loc_set_county(struct log_loc *l, const char *t)
{
    char b[32];
    int small = 0;

    if (!trim(b, sizeof b, t))
        return 0;
    for (int i = 0; b[i]; i++) {
        if (b[i] == ',')
            return 0;                   /* the state is not part of it */
        small |= b[i] >= 'a' && b[i] <= 'z';
    }
    /* the radio's keys have capitals only: a capital a word, as LoTW has
     * most; one a PC wrote with small letters stays as it is */
    if (!small)
        for (int i = 1; b[i]; i++)
            if (b[i - 1] != ' ' && b[i - 1] != '-' && b[i - 1] != '.')
                b[i] = low(b[i]);
    strcpy(l->county, b);
    return 1;
}

int log_loc_set_iota(struct log_loc *l, const char *t)
{
    static const char conts[7][3] = { "AF", "AN", "AS", "EU", "NA", "OC", "SA" };
    char b[8];
    int k = 2, ok = 0;

    if (!trim(b, sizeof b, t))
        return 0;
    if (!b[0]) {
        l->iota[0] = 0;
        return 1;
    }
    b[0] = up(b[0]);
    b[1] = up(b[1]);
    for (unsigned i = 0; i < sizeof conts / sizeof conts[0]; i++)
        ok |= b[0] == conts[i][0] && b[1] == conts[i][1];
    if (!ok)
        return 0;
    if (b[2] == '-' || b[2] == ' ')
        k = 3;
    for (int i = 0; i < 3; i++)
        if (b[k + i] < '0' || b[k + i] > '9')
            return 0;
    if (b[k + 3])
        return 0;
    l->iota[0] = b[0];
    l->iota[1] = b[1];
    l->iota[2] = '-';
    memcpy(l->iota + 3, b + k, 3);
    l->iota[6] = 0;
    return 1;
}

static int zone(uint8_t *z, const char *t, int most)
{
    char b[8];
    int v = 0;

    if (!trim(b, sizeof b, t))
        return 0;
    for (int i = 0; b[i]; i++) {
        if (b[i] < '0' || b[i] > '9' || i > 2)
            return 0;
        v = v * 10 + b[i] - '0';
    }
    if (v > most || (b[0] && !v))
        return 0;
    *z = (uint8_t)v;
    return 1;
}

int log_loc_set_cqz(struct log_loc *l, const char *t)
{
    return zone(&l->cqz, t, 40);
}

int log_loc_set_ituz(struct log_loc *l, const char *t)
{
    return zone(&l->ituz, t, 90);
}

int log_locs_find(const struct log_loc *l, int n, const char *name)
{
    for (int i = 0; i < n; i++)
        if (same(l[i].name, name))
            return i;
    return -1;
}

int log_locs_put(struct log_loc *l, int *n, const struct log_loc *one)
{
    int i = log_locs_find(l, *n, one->name);

    if (i < 0) {
        if (*n >= LOG_LOCS_MAX)
            return -1;
        i = (*n)++;
    }
    l[i] = *one;
    return 0;
}

int log_locs_parse(const uint8_t *data, uint32_t len, struct log_loc out[LOG_LOCS_MAX])
{
    uint32_t at = 0;
    int n = 0, in = 0;                  /* in: a LOC of ours is open */

    memset(out, 0, LOG_LOCS_MAX * sizeof out[0]);
    while (at < len) {
        char line[64];
        const char *v;
        struct log_loc *l = &out[n ? n - 1 : 0];
        int k = 0, whole = 1;

        for (; at < len && data[at] != '\n'; at++) {
            if (data[at] == '\r')
                continue;
            if (k < (int)sizeof line - 1)
                line[k++] = (char)data[at];
            else
                whole = 0;
        }
        at++;
        line[k] = 0;
        for (v = line; *v && *v != ' '; v++)
            ;
        if (!whole || !*v)
            continue;
        k = (int)(v - line);
        line[k] = 0;
        v++;
        if (same(line, "LOC")) {
            struct log_loc one;

            memset(&one, 0, sizeof one);
            in = n < LOG_LOCS_MAX && log_loc_set_name(&one, v) && log_locs_find(out, n, one.name) < 0;
            if (in)
                out[n++] = one;
        } else if (!in) {
            continue;
        } else if (same(line, "GRID")) {
            log_loc_set_grid(l, v);
        } else if (same(line, "STATE")) {
            /* its entity is the certificate's, not known here: two letters */
            if (strlen(v) == 2 && up(v[0]) >= 'A' && up(v[0]) <= 'Z' && up(v[1]) >= 'A' && up(v[1]) <= 'Z') {
                l->state[0] = up(v[0]);
                l->state[1] = up(v[1]);
                l->state[2] = 0;
            }
        } else if (same(line, "CNTY")) {
            log_loc_set_county(l, v);
        } else if (same(line, "CQZ")) {
            log_loc_set_cqz(l, v);
        } else if (same(line, "ITUZ")) {
            log_loc_set_ituz(l, v);
        } else if (same(line, "IOTA")) {
            log_loc_set_iota(l, v);
        }
    }
    return n;
}

int log_locs_write(const struct log_loc *l, int n, uint8_t *out, uint32_t cap)
{
    char *t = (char *)out;
    int size = (int)cap, at;

    at = format(t, size, "# ShackBox: the places you transmit from (LOG SEND). Yours alone:\n"
                "# the radio never puts them into its log or a bug report.\n");
    for (int i = 0; i < n && at < size - 1; i++) {
        at += format(t + at, size - at, "LOC %s\n", l[i].name);
        if (l[i].grid[0])
            at += format(t + at, size - at, "GRID %s\n", l[i].grid);
        if (l[i].state[0])
            at += format(t + at, size - at, "STATE %s\n", l[i].state);
        if (l[i].county[0])
            at += format(t + at, size - at, "CNTY %s\n", l[i].county);
        if (l[i].cqz)
            at += format(t + at, size - at, "CQZ %u\n", l[i].cqz);
        if (l[i].ituz)
            at += format(t + at, size - at, "ITUZ %u\n", l[i].ituz);
        if (l[i].iota[0])
            at += format(t + at, size - at, "IOTA %s\n", l[i].iota);
    }
    return at < size - 1 ? at : -1;
}
