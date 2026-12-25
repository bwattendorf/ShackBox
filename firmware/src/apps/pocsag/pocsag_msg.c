/* POCSAG's pure parts: see pocsag_msg.h */
#include "lib.h"
#include "pocsag_msg.h"

const uint16_t pocsag_bauds[POCSAG_BAUDS] = { 0, 512, 1200, 2400 };

void pocsag_list_clear(struct pocsag_list *l)
{
    l->n = 0;
    l->used = 0;
}

/* the oldest page gone, the arena closed up behind it */
static void drop_oldest(struct pocsag_list *l)
{
    uint16_t len;

    if (l->n <= 0)
        return;
    len = l->e[0].len;
    memmove(l->arena, l->arena + len, (unsigned)(l->used - len));
    l->used -= len;
    memmove(&l->e[0], &l->e[1], (unsigned)(l->n - 1) * sizeof l->e[0]);
    l->n--;
    for (int i = 0; i < l->n; i++)
        l->e[i].off -= len;
}

int pocsag_list_add(struct pocsag_list *l, const struct pocsag_entry *in, const char *text, int len)
{
    struct pocsag_entry *e;
    int cut = 0;

    if (len < 0)
        len = 0;
    if (len > POCSAG_TEXT) {
        len = POCSAG_TEXT;
        cut = 1;
    }
    while (l->n >= POCSAG_LIST || l->used + len > POCSAG_ARENA)
        drop_oldest(l);
    e = &l->e[l->n];
    *e = *in;
    e->cut = (uint8_t)(cut || in->cut);
    e->len = (uint16_t)len;
    e->off = l->used;
    e->id = ++l->next_id;
    memcpy(l->arena + l->used, text, (unsigned)len);
    l->used += (uint16_t)len;
    return l->n++;
}

const char *pocsag_list_text(const struct pocsag_list *l, int i)
{
    return l->arena + l->e[i].off;
}

int pocsag_ric_ok(uint32_t want, uint32_t ric)
{
    return !want || want == ric;
}

int32_t pocsag_ric_parse(const char *s)
{
    uint32_t v = 0;
    int n = 0;

    for (; *s; s++, n++) {
        if (*s < '0' || *s > '9' || n >= 7)
            return -1;
        v = v * 10 + (uint32_t)(*s - '0');
    }
    if (!n)
        return 0;
    return v >= 1 && v <= POCSAG_RIC_MAX ? (int32_t)v : -1;
}

static int printable(char c)
{
    return (unsigned char)c >= 0x20 && (unsigned char)c < 0x7F;
}

void pocsag_flat(char *out, int cap, const char *text, int len)
{
    int at = 0, space = 0;

    if (cap <= 0)
        return;
    for (int i = 0; i < len && at < cap - 1; i++) {
        if (!printable(text[i]) || text[i] == ' ') {
            space = at > 0;
            continue;
        }
        if (space && at < cap - 2)
            out[at++] = ' ';
        space = 0;
        out[at++] = text[i];
    }
    out[at] = 0;
}

const char *pocsag_kind_name(int kind)
{
    return kind == POCSAG_TONE ? "TONE" : kind == POCSAG_NUMERIC ? "NUM" : "ALPHA";
}

void pocsag_row(char *out, int cap, const struct pocsag_entry *e, const char *text)
{
    char flat[64];
    int n;

    pocsag_flat(flat, sizeof flat, text, e->len);
    if (e->date)
        n = format(out, cap, "%02d:%02d:%02d ", e->hh, e->mm, e->ss);
    else
        n = format(out, cap, "--:--:-- ");
    if (n < 0 || n >= cap)
        return;
    format(out + n, cap - n, "%7lu %d %4u %s%s", (unsigned long)e->ric, e->function, (unsigned)e->baud,
           e->bad ? "ERR! " : "", e->kind == POCSAG_TONE ? "TONE" : flat);
}

void pocsag_reader_text(char *s)
{
    char *o = s;

    for (const char *c = s; *c; c++) {
        unsigned char x = (unsigned char)*c;

        if (x == '\r' && c[1] == '\n')
            continue;
        *o++ = x == '\r' || x == '\n' ? '\n' : x >= 0x20 && x < 0x7F ? (char)x : '.';
    }
    *o = 0;
}

/* @s into out at *at: CR dropped, LF as CR LF, other control characters
 * as '.', as far as @cap - @keep leaves room */
static void put_text(char *out, int cap, int keep, int *at, const char *s, int n)
{
    for (int i = 0; i < n; i++) {
        char c = s[i];
        int need = c == '\n' ? 2 : 1;

        if (c == '\r')
            continue;
        if (*at + need > cap - keep)
            return;
        if (c == '\n')
            out[(*at)++] = '\r';
        out[(*at)++] = c == '\n' || printable(c) ? c : '.';
    }
}

#define HEAD 140                        /* the head line and the tail at most */

int pocsag_file_text(char *out, int cap, const struct pocsag_entry *e, const char *text)
{
    char t[HEAD];
    int at = 0, n;

    if (cap < HEAD + 16)
        return 0;
    if (e->date)
        n = format(t, sizeof t, "%04d-%02d-%02d %02d:%02d:%02d UTC", 1980 + (e->date >> 9), e->date >> 5 & 15,
                   e->date & 31, e->hh, e->mm, e->ss);
    else
        n = format(t, sizeof t, "(no GPS time)");
    put_text(out, cap, 0, &at, t, n);
    n = format(t, sizeof t, " %lu.%06lu MHz RIC %lu function %d %s %u bit/s", (unsigned long)(e->hz / 1000000),
               (unsigned long)(e->hz % 1000000), (unsigned long)e->ric, e->function, pocsag_kind_name(e->kind),
               (unsigned)e->baud);
    put_text(out, cap, 0, &at, t, n);
    if (e->bad)
        n = format(t, sizeof t, ", %u codewords NOT put right\n", (unsigned)e->bad);
    else if (e->fixed)
        n = format(t, sizeof t, ", %u bits put right\n", (unsigned)e->fixed);
    else
        n = format(t, sizeof t, "\n");
    put_text(out, cap, 0, &at, t, n);
    put_text(out, cap, 24, &at, text, e->len);
    if (e->cut)
        put_text(out, cap, 0, &at, " [cut]", 6);
    put_text(out, cap, 0, &at, "\n\n", 2);
    return at;
}

int pocsag_rotate_due(uint32_t size, uint32_t add)
{
    return size > 0 && size + add > POCSAG_FILE_MAX;
}
