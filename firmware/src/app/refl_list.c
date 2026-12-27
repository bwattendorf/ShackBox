/* The reflector host list: see refl_list.h */
#include "lib.h"
#include "hs_core.h"
#include "sd_paths.h"
#include "refl_list.h"

#define FIELDS 4

static int up(int c)
{
    return c >= 'a' && c <= 'z' ? c - 'a' + 'A' : c;
}

static int alnum(int c)
{
    return (c >= '0' && c <= '9') || (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z');
}

static int space(int c)
{
    return c == ' ' || c == '\t' || c == '\r';
}

/* @a (@n bytes) is @word, any case */
static int same(const char *a, int n, const char *word)
{
    int i = 0;

    for (; i < n && word[i]; i++)
        if (up(a[i]) != up(word[i]))
            return 0;
    return i == n && !word[i];
}

/* a field's text: HSN_*, or -1 not a network's word (an empty field: HSN_OFF) */
static int net_of(const char *t, int n)
{
    if (!n)
        return HSN_OFF;
    if (same(t, n, "DEXTRA"))
        return HSN_DEXTRA;
    if (same(t, n, "DMR"))
        return HSN_DMR;
    if (same(t, n, "YSF"))
        return HSN_YSF;
    if (same(t, n, "M17"))
        return HSN_M17;
    if (same(t, n, "P25"))
        return HSN_P25;
    if (same(t, n, "NXDN"))
        return HSN_NXDN;
    return -1;
}

/* as dextra_host_ok (dextra.c), on @n bytes */
static int host_ok(const char *h, int n)
{
    int prev = '.';

    if (n < 1 || n > DEXTRA_HOST_MAX)
        return 0;
    for (int i = 0; i < n; i++) {
        int c = h[i];

        if (!alnum(c) && c != '.' && c != '-')
            return 0;
        if (c == '.' && (prev == '.' || prev == '-'))
            return 0;
        if (c == '-' && prev == '.')
            return 0;
        prev = c;
    }
    return prev != '.' && prev != '-';
}

static int name_ok(const char *t, int n)
{
    if (n < 1 || n > REFL_NAME_MAX)
        return 0;
    for (int i = 0; i < n; i++)
        if (!alnum(t[i]) && t[i] != '-' && t[i] != '_')
            return 0;
    return 1;
}

/* 1..65535 into *@port: 1; an empty field: 1 and 0; else 0 */
static int port_of(const char *t, int n, uint16_t *port)
{
    uint32_t v = 0;

    *port = 0;
    if (!n)
        return 1;
    if (n > 5)
        return 0;
    for (int i = 0; i < n; i++) {
        if (t[i] < '0' || t[i] > '9')
            return 0;
        v = v * 10 + (uint32_t)(t[i] - '0');
    }
    if (v < 1 || v > 65535)
        return 0;
    *port = (uint16_t)v;
    return 1;
}

static void copy(char *d, int size, const char *s, int n)
{
    int i = 0;

    if (size <= 0)
        return;
    for (; i < n && i < size - 1; i++)
        d[i] = s[i];
    d[i] = 0;
}

int refl_line(const char *line, int n, struct refl_entry *e)
{
    const char *f[FIELDS];
    int len[FIELDS], k = 0, i = 0;

    memset(e, 0, sizeof *e);
    while (i < n && space(line[i]))
        i++;
    if (i == n || line[i] == '#')
        return 0;
    /* the fields, split at ',' with the spaces around each dropped */
    for (;;) {
        int a, b;

        if (k == FIELDS)
            return -1;                  /* a fifth field */
        while (i < n && space(line[i]))
            i++;
        a = i;
        while (i < n && line[i] != ',')
            i++;
        b = i;
        while (b > a && space(line[b - 1]))
            b--;
        f[k] = line + a;
        len[k++] = b - a;
        if (i == n)
            break;
        i++;                            /* the ',' */
    }
    if (same(f[0], len[0], "NAME"))
        return 0;                       /* a header row */
    if (k < 2 || !name_ok(f[0], len[0]) || !host_ok(f[1], len[1]))
        return -1;
    copy(e->name, sizeof e->name, f[0], len[0]);
    copy(e->host, sizeof e->host, f[1], len[1]);
    e->net = HSN_OFF;
    if (k == 3 && len[2] && net_of(f[2], len[2]) > HSN_OFF) {
        e->net = net_of(f[2], len[2]);  /* NAME,HOST,NETWORK */
        return 1;
    }
    if (k >= 3 && !port_of(f[2], len[2], &e->port))
        return -1;
    if (k == 4 && (e->net = net_of(f[3], len[3])) < 0) {
        e->net = HSN_OFF;
        return -1;
    }
    return 1;
}

/* the next line of @t at *@at: its start, *@n its length (no '\n');
 * 0 at the end */
static const char *next_line(const char *t, int *at, int *n)
{
    const char *s;
    int i;

    if (!t || !t[*at])
        return 0;
    s = t + *at;
    for (i = 0; s[i] && s[i] != '\n'; i++)
        ;
    *n = i;
    *at += i + (s[i] == '\n');
    return s;
}

void refl_count(const char *text, int *entries, int *bad)
{
    struct refl_entry e;
    const char *l;
    int at = 0, n;

    *entries = *bad = 0;
    while ((l = next_line(text, &at, &n)) != 0) {
        int r = refl_line(l, n, &e);

        if (r > 0)
            ++*entries;
        else if (r < 0)
            ++*bad;
    }
}

static int same_name(const char *a, const char *b)
{
    for (; *a && *b; a++, b++)
        if (up(*a) != up(*b))
            return 0;
    return !*a && !*b;
}

int refl_find(const char *text, const char *name, int net, struct refl_entry *e)
{
    const char *l;
    int at = 0, n;

    memset(e, 0, sizeof *e);
    if (!name || !name[0])
        return -1;
    while ((l = next_line(text, &at, &n)) != 0)
        if (refl_line(l, n, e) > 0 && same_name(e->name, name) && (e->net == HSN_OFF || e->net == net))
            return 0;
    memset(e, 0, sizeof *e);
    return -1;
}

int refl_pick(const char *text, int net, const char *typed, const char *name, char *host, int size,
              uint16_t *port)
{
    struct refl_entry e;
    const char *key = name;

    *port = 0;
    if (size > 0)
        host[0] = 0;
    if (typed && typed[0]) {
        if (strchr(typed, '.')) {         /* a host or IPv4: as typed */
            format(host, size, "%s", typed);
            return REFL_TYPED;
        }
        key = typed;                    /* a bare name: DMR / YSF / M17's SERVER, DExtra's HOST (#93) */
    } else if (net != HSN_DEXTRA) {
        return REFL_NONE;               /* no name field there */
    }
    if (!refl_find(text, key, net, &e)) {
        format(host, size, "%s", e.host);
        *port = e.port;
        return REFL_LIST;
    }
    if (key != name) {
        format(host, size, "%s", typed);
        return REFL_TYPED;
    }
    return REFL_NONE;
}

const char *refl_net_word(int net)
{
    switch (net) {
    case HSN_DEXTRA: return "DEXTRA";
    case HSN_DMR:    return "DMR";
    case HSN_YSF:    return "YSF";
    case HSN_M17:    return "M17";
    case HSN_P25:    return "P25";
    case HSN_NXDN:   return "NXDN";
    default:         return "";
    }
}

void refl_from_text(int from, int list, int entries, int bad, char *out, int size)
{
    static const char *const word[] = { "no host", "typed", "from the list", "the old xreflector.net name" };
    char l[96];                         /* "REFLECT.CSV " + two 10-digit counts + words: 79 */

    if (list == REFL_READ_BIG)          /* #107: not "no REFLECT.CSV" when it is there */
        format(l, sizeof l, REFL_FILE " past %d bytes: not read", REFL_LIST_MAX);
    else if (!list)
        format(l, sizeof l, "no " REFL_FILE);
    else
        format(l, sizeof l, REFL_FILE " %d reflector%s, %d bad line%s skipped", entries,
               entries == 1 ? "" : "s", bad, bad == 1 ? "" : "s");
    format(out, size, "%s (%s)", from >= REFL_NONE && from <= REFL_OLD ? word[from] : "?", l);
}
