/* A saved online record's lines: see lookup_view.h. The card's records only. */
#include "lib.h"
#include "lookup_view.h"

int lookup_view_call(const char *in, char out[LOOKUP_CALL_MAX + 1])
{
    int k = 0;

    out[0] = 0;
    if (!in)
        return -1;
    for (; *in && k < LOOKUP_CALL_MAX; in++) {
        char c = *in;

        if (c == ' ')
            continue;
        if (c >= 'a' && c <= 'z')
            c = (char)(c - 'a' + 'A');
        if ((unsigned char)c < 0x21 || (unsigned char)c > 0x7E || c == '<' || c == '>')
            break;                      /* a hashed call (<...>) or not text: no key */
        out[k++] = c;
    }
    out[k] = 0;
    if (*in && k == LOOKUP_CALL_MAX)
        k = 0;                          /* longer than any cached call: none */
    if (!k)
        out[0] = 0;
    return k ? 0 : -1;
}

void lookup_view_age(uint32_t age, char *out, int size)
{
    if (age < 3600)
        format(out, size, "%d min", (int)(age / 60));
    else if (age < 2 * 86400)
        format(out, size, "%d h", (int)(age / 3600));
    else
        format(out, size, "%d days", (int)(age / 86400));
}

/* @n appended to @out (@size bytes) with @fmt, as format() */
#define ADD(...) (n += n < size ? format(out + n, size - n, __VA_ARGS__) : 0)

/* ", @s" after what is there (just @s first), if @s has anything */
static int part(char *out, int size, int n, const char *s, int first)
{
    if (s[0])
        ADD(first ? "%s" : ", %s", s);
    return n;
}

static void name_line(const struct sbx_lookup_rec *r, char *out, int size)
{
    int n = 0, start;

    ADD("%s  ", sbx_lookup_name(r->source));
    start = n;
    n = part(out, size, n, r->name, n == start);
    n = part(out, size, n, r->qth, n == start);
    n = part(out, size, n, r->state, n == start);
    n = part(out, size, n, r->country, n == start);
    if (n == start)
        ADD("%s", r->call);
    if (r->dmr_id)
        ADD("  DMR %lu", (unsigned long)r->dmr_id);
}

static void place_line(const struct sbx_lookup_rec *r, uint32_t now, char *out, int size)
{
    char age[16];
    int n = 0;

    ADD("   ");
    if (r->grid[0])
        ADD("%s  ", r->grid);
    if (r->dxcc)
        ADD("DXCC %d  ", (int)r->dxcc);
    if (r->cq)
        ADD("CQ %d  ", (int)r->cq);
    if (r->itu)
        ADD("ITU %d  ", (int)r->itu);
    if (now && r->fetched && r->fetched <= now) {
        lookup_view_age(now - r->fetched, age, sizeof age);
        ADD(sbx_lookup_cache_fresh(r, now) ? "%s old" : "%s old (stale)", age);
    } else if (now && !sbx_lookup_cache_fresh(r, now)) {
        ADD("stale");
    }
}

void lookup_view_rec(const struct sbx_lookup_rec *r, uint32_t now, char name[LOOKUP_LINE_MAX],
                     char place[LOOKUP_LINE_MAX])
{
    name_line(r, name, LOOKUP_LINE_MAX);
    place_line(r, now, place, LOOKUP_LINE_MAX);
}

int lookup_view_lines(const uint8_t *file, uint32_t len, const char *call, uint32_t now,
                      char out[LOOKUP_LINES][LOOKUP_LINE_MAX], int *aprsfi)
{
    struct sbx_lookup_rec r;
    char key[LOOKUP_CALL_MAX + 1];
    int found = 0;

    for (int i = 0; i < LOOKUP_LINES; i++)
        out[i][0] = 0;
    if (aprsfi)
        *aprsfi = 0;
    if (!file || lookup_view_call(call, key))
        return 0;
    if (len > LOOKUP_FILE_MAX)
        len = LOOKUP_FILE_MAX;
    for (int s = SBX_LOOKUP_QRZ; s <= SBX_LOOKUP_APRSFI; s++) {
        if (sbx_lookup_cache_find(file, len, s, key, &r))
            continue;
        lookup_view_rec(&r, now, out[2 * found], out[2 * found + 1]);
        if (s == SBX_LOOKUP_APRSFI && aprsfi)
            *aprsfi = 1;
        found++;
    }
    return found;
}
