/* ACARS's pure parts: see acars_msg.h */
#include "lib.h"
#include "acars_msg.h"

/* the page's channels: 131.550 worldwide, 131.725 Europe, 130.025,
 * 129.125, 130.450 and 131.125 (North America and others) */
const uint32_t acars_chan_hz[ACARS_CHANS] = { 131550000, 131725000, 130025000, 129125000, 130450000, 131125000 };

void acars_list_clear(struct acars_list *l)
{
    l->n = 0;
    l->used = 0;
}

/* the oldest message gone, the arena closed up behind it */
static void drop_oldest(struct acars_list *l)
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

int acars_list_add(struct acars_list *l, const struct acars_entry *in, const char *text, int len)
{
    struct acars_entry *e;
    int cut = 0;

    if (len < 0)
        len = 0;
    if (len > ACARS_TEXT) {
        len = ACARS_TEXT;
        cut = 1;
    }
    while (l->n >= ACARS_LIST || l->used + len > ACARS_ARENA)
        drop_oldest(l);
    e = &l->e[l->n];
    *e = *in;
    e->reg[sizeof e->reg - 1] = 0;
    e->flight[sizeof e->flight - 1] = 0;
    e->label[sizeof e->label - 1] = 0;
    e->cut = (uint8_t)(cut || in->cut);
    e->len = (uint16_t)len;
    e->off = l->used;
    e->id = ++l->next_id;
    if (e->has_pos && e->pos_at + 13 > len)
        e->has_pos = 0;                 /* its raw text not kept: not shown without it */
    memcpy(l->arena + l->used, text, (unsigned)len);
    l->used += (uint16_t)len;
    return l->n++;
}

int acars_list_find(const struct acars_list *l, uint32_t id)
{
    for (int i = 0; i < l->n; i++)
        if (l->e[i].id == id)
            return i;
    return -1;
}

const char *acars_list_text(const struct acars_list *l, int i)
{
    return l->arena + l->e[i].off;
}

static int printable(char c)
{
    return (unsigned char)c >= 0x20 && (unsigned char)c < 0x7F;
}

void acars_flat(char *out, int cap, const char *text, int len)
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

void acars_row(char *out, int cap, const struct acars_entry *e, const char *text)
{
    char flat[64];
    int n;

    acars_flat(flat, sizeof flat, text, e->len);
    if (e->date)
        n = format(out, cap, "%02d:%02d ", e->time >> 11, e->time >> 5 & 63);
    else
        n = format(out, cap, "--:-- ");
    if (n < 0 || n >= cap)
        return;
    /* lib.c's %7s pads on the right: the columns line up */
    format(out + n, cap - n, "%7s %6s %2s %s%s", e->reg[0] ? e->reg : "-", e->flight[0] ? e->flight : "-",
           e->label, e->bcs_ok ? "" : "BCS! ", flat);
}

void acars_pos_text(char *out, int cap, const struct acars_entry *e)
{
    int32_t a, o;

    if (!e->has_pos) {
        if (cap > 0)
            out[0] = 0;
        return;
    }
    a = e->lat_mdeg < 0 ? -e->lat_mdeg : e->lat_mdeg;
    o = e->lon_mdeg < 0 ? -e->lon_mdeg : e->lon_mdeg;
    format(out, cap, "%ld.%03ld%c %ld.%03ld%c", (long)(a / 1000), (long)(a % 1000), e->lat_mdeg < 0 ? 'S' : 'N',
           (long)(o / 1000), (long)(o % 1000), e->lon_mdeg < 0 ? 'W' : 'E');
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

/* CR LF as LF: the CR, made a space, was one character more on its line,
 * so a line of ACARS_ROW characters took a row and its line end another,
 * empty (a page starting there began with a blank line) */
void acars_reader_text(char *s)
{
    char *o = s;

    for (const char *c = s; *c; c++) {
        unsigned char x = (unsigned char)*c;

        if (x == '\r' && c[1] == '\n')
            continue;
        *o++ = x == '\r' ? ' ' : x == '\n' || (x >= 0x20 && x < 0x7F) ? (char)x : '.';
    }
    *o = 0;
}

/* a line end ends a row; a row ACARS_ROW long ends before the next
 * character (a line end just after it then ends the same row: no empty
 * row) */
const char *acars_reader_row(const char *s, int row)
{
    const char *b = s;
    int rows = 0;

    for (const char *c = s; *c && rows < row; c++)
        if (*c == '\n') {
            rows++;
            b = c + 1;
        } else if (c - b >= ACARS_ROW) {
            rows++;
            b = c;
        }
    return rows < row || (row && !*b) ? 0 : b;
}

#define HEAD 200                        /* the head and the tail lines at most */

int acars_file_text(char *out, int cap, const struct acars_entry *e, const char *text)
{
    char t[HEAD], p[32], raw[14];
    int at = 0, n;

    if (cap < 2 * HEAD + 16)
        return 0;
    if (e->date)
        n = format(t, sizeof t, "%04d-%02d-%02d %02d:%02d:%02d UTC", 1980 + (e->date >> 9), e->date >> 5 & 15,
                   e->date & 31, e->time >> 11, e->time >> 5 & 63, (e->time & 31) * 2);
    else
        n = format(t, sizeof t, "(no GPS time)");
    put_text(out, cap, 0, &at, t, n);
    n = format(t, sizeof t, " %lu.%03lu MHz %s %s %s block %c mode %c BCS %s%s%s\n",
               (unsigned long)(e->hz / 1000000), (unsigned long)(e->hz % 1000000 / 1000),
               e->reg[0] ? e->reg : "-", e->flight[0] ? e->flight : "-", e->label[0] ? e->label : "-",
               e->block_id ? e->block_id : '-', e->mode ? e->mode : '-', e->bcs_ok ? "ok" : "FAILED",
               e->complete ? "" : ", incomplete", e->parity_errors ? ", parity errors" : "");
    put_text(out, cap, 0, &at, t, n);
    put_text(out, cap, HEAD, &at, text, e->len);
    if (e->cut)
        put_text(out, cap, 0, &at, " [cut]", 6);
    put_text(out, cap, 0, &at, "\n", 1);
    if (e->has_pos) {
        acars_pos_text(p, sizeof p, e);
        memcpy(raw, text + e->pos_at, 13);  /* acars_list_add: pos_at + 13 <= len */
        raw[13] = 0;
        n = format(t, sizeof t, "Position (UNCONFIRMED scaling): %s, sent as %s\n", p, raw);
        put_text(out, cap, 0, &at, t, n);
    }
    put_text(out, cap, 0, &at, "\n", 1);
    return at;
}

int acars_rotate_due(uint32_t size, uint32_t add)
{
    return size > 0 && size + add > ACARS_FILE_MAX;
}
