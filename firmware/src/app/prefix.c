/* A callsign's approximate place from its prefix: see prefix.h */
#include "prefix.h"

#define CALL_MAX 15
#define PARTS    3

static int is_letter(char c)
{
    return c >= 'A' && c <= 'Z';
}

static int is_digit(char c)
{
    return c >= '0' && c <= '9';
}

static int length(const char *s)
{
    int n = 0;

    while (s[n])
        n++;
    return n;
}

static int same(const char *a, const char *b)
{
    while (*a && *a == *b) {
        a++;
        b++;
    }
    return *a == *b;
}

/* the first @n characters of @s against @t's (strncmp's sign) */
static int cmp_n(const char *s, const char *t, int n)
{
    for (int i = 0; i < n; i++)
        if (s[i] != t[i])
            return (unsigned char)s[i] < (unsigned char)t[i] ? -1 : 1;
    return 0;
}

/* a part after the call that says how, not where */
static int is_how(const char *p)
{
    static const char *const how[] = { "P", "M", "MM", "AM", "QRP", "A", "R", "B", "LH", "J", "T" };

    for (unsigned i = 0; i < sizeof how / sizeof how[0]; i++)
        if (same(p, how[i]))
            return 1;
    return 0;
}

static int has_letter(const char *p)
{
    for (; *p; p++)
        if (is_letter(*p))
            return 1;
    return 0;
}

/* the place of the longest series @s starts with; -1 none */
static int lookup(const char *s)
{
    int best = -1, best_n = 0, n = length(s);

    for (int i = 0; i < prefix_n_ranges; i++) {
        const struct prefix_range *r = &prefix_ranges[i];
        int k = length(r->lo);

        if (k > n || k <= best_n)
            continue;
        if (cmp_n(s, r->lo, k) >= 0 && cmp_n(s, r->hi, k) <= 0) {
            best = r->place;
            best_n = k;
        }
    }
    return best;
}

int prefix_place_of(const char *call)
{
    char buf[CALL_MAX + 1], *part[PARTS];
    int n = 0, parts = 1, base = 0, where = -1, digit = -1, place;

    /* in capitals, split at the '/' */
    part[0] = buf;
    for (; call[n]; n++) {
        char c = call[n];

        if (n >= CALL_MAX)
            return -1;
        if (c >= 'a' && c <= 'z')
            c = (char)(c - 'a' + 'A');
        if (c == '/') {
            if (parts == PARTS)
                return -1;
            buf[n] = 0;
            part[parts++] = &buf[n + 1];
            continue;
        }
        if (!is_letter(c) && !is_digit(c))
            return -1;
        buf[n] = c;
    }
    buf[n] = 0;
    /* the home call: the longest part, with a letter and a digit */
    for (int i = 1; i < parts; i++)
        if (length(part[i]) > length(part[base]))
            base = i;
    {
        int l = 0, d = 0;

        for (const char *c = part[base]; *c; c++) {
            l |= is_letter(*c);
            d |= is_digit(*c);
        }
        if (!l || !d || length(part[base]) < 3)
            return -1;
    }
    /* another part: a prefix ("VE3", "EA8", "G"), an area ("6"), or how */
    for (int i = 0; i < parts; i++) {
        if (i == base || !part[i][0] || is_how(part[i]))
            continue;
        if (length(part[i]) == 1 && is_digit(part[i][0]))
            digit = part[i][0] - '0';
        else if (has_letter(part[i]) && length(part[i]) <= 4)
            where = i;
        else
            return -1;
    }
    if (where < 0)
        where = base;
    if (digit < 0)
        for (const char *c = part[where]; *c; c++)
            if (is_digit(*c) && c != part[where]) {   /* "3D2...": the first digit is the series' */
                digit = *c - '0';
                break;
            }
    place = lookup(part[where]);
    if (place >= 0 && prefix_places[place].regions && digit >= 0)
        place += 1 + digit;
    return place;
}

int prefix_pos(const char *call, int32_t *lat_e6, int32_t *lon_e6)
{
    int place = prefix_place_of(call);
    const struct prefix_place *p;

    if (place < 0)
        return -1;
    p = &prefix_places[place];
    *lat_e6 = (int32_t)p->lat_cd * 10000;
    *lon_e6 = (int32_t)p->lon_cd * 10000;
    return 0;
}
