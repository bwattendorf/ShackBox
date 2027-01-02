/* A list of DMR IDs as CSV: see ids_csv.h */
#include "ids_csv.h"
#include "lib.h"

enum { C_NONE, C_ID, C_CALL, C_NAME, C_CITY, C_STATE, C_COUNTRY };

void ids_csv_begin(struct ids_csv *c)
{
    memset(c, 0, sizeof *c);
    c->head = 1;
}

/* the column called @t: capitals and letters only ("Radio ID", "RADIO_ID") */
static int column(const char *t)
{
    static const struct { const char *name; uint8_t is; } names[] = {
        { "RADIOID", C_ID }, { "ID", C_ID }, { "DMRID", C_ID },
        { "CALLSIGN", C_CALL }, { "CALL", C_CALL },
        { "FIRSTNAME", C_NAME }, { "FNAME", C_NAME }, { "NAME", C_NAME },
        { "CITY", C_CITY }, { "STATE", C_STATE }, { "PROVINCE", C_STATE }, { "STATEPROVINCE", C_STATE },
        { "COUNTRY", C_COUNTRY },
    };
    char k[16];
    int n = 0;

    for (; *t; t++) {
        char ch = *t >= 'a' && *t <= 'z' ? (char)(*t - 32) : *t;

        if (ch < 'A' || ch > 'Z')
            continue;
        if (n == (int)sizeof k - 1)
            return C_NONE;
        k[n++] = ch;
    }
    k[n] = 0;
    for (unsigned i = 0; i < sizeof names / sizeof names[0]; i++)
        if (!strcmp(k, names[i].name))
            return names[i].is;
    return C_NONE;
}

/* the length of the UTF-8 letter at @s (its bytes end with a 0); 0: not one */
static int letter(const uint8_t *s)
{
    int n = s[0] < 0x80 ? 1 : s[0] >= 0xC2 && s[0] < 0xE0 ? 2 : (s[0] & 0xF0) == 0xE0 ? 3 : s[0] >= 0xF0 && s[0] < 0xF5 ? 4 : 0;

    for (int i = 1; i < n; i++)
        if ((s[i] & 0xC0) != 0x80)
            return 0;
    if ((s[0] == 0xE0 && s[1] < 0xA0) || (s[0] == 0xED && s[1] > 0x9F) || (s[0] == 0xF0 && s[1] < 0x90) ||
        (s[0] == 0xF4 && s[1] > 0x8F))
        return 0;                       /* written too long, a surrogate, past the last */
    return n;
}

/* @in into @out of @size: spaces at the ends off, runs of spaces and control
 * characters one space, a byte that is no UTF-8 a '?', cut between letters */
static void text(char *out, int size, const char *in)
{
    const uint8_t *s = (const uint8_t *)in;
    int n = 0, space = 0;

    while (*s) {
        int k = letter(s);

        if (k == 1 && (*s <= ' ' || *s == 0x7F)) {
            space = n > 0;
            s++;
            continue;
        }
        if (n + space + (k ? k : 1) > size - 1)
            break;
        if (space)
            out[n++] = ' ';
        space = 0;
        if (!k) {
            out[n++] = '?';
            s++;
        }
        while (k--)
            out[n++] = (char)*s++;
    }
    out[n] = 0;
}

/* a call sign: capitals, digits, '/' and '-'; anything else in it, no call */
static void call_sign(char *out, int size, const char *in)
{
    int n = 0;

    for (; *in; in++) {
        char ch = *in >= 'a' && *in <= 'z' ? (char)(*in - 32) : *in;

        if (ch == ' ')
            continue;
        if (!((ch >= 'A' && ch <= 'Z') || (ch >= '0' && ch <= '9') || ch == '/' || ch == '-') || n == size - 1) {
            n = 0;
            break;
        }
        out[n++] = ch;
    }
    out[n] = 0;
}

static uint32_t number(const char *t)
{
    uint32_t v = 0;
    int n = 0;

    while (*t == ' ')
        t++;
    for (; *t >= '0' && *t <= '9'; t++, n++)
        if ((v = v * 10 + (uint32_t)(*t - '0')) > IDS_ID_MAX)
            return 0;
    while (*t == ' ')
        t++;
    return *t || !n ? 0 : v;
}

static void field_end(struct ids_csv *c)
{
    int i = c->col++;

    c->field[c->n] = 0;
    c->n = 0;
    c->quote = 0;
    if (i >= IDS_CSV_COLS)
        return;
    if (c->head) {
        int is = column(c->field);

        if (is && !(c->seen & 1 << is)) {       /* the first of a name counts */
            c->seen |= 1 << is;
            c->map[i] = (uint8_t)is;
        }
        return;
    }
    switch (c->map[i]) {
    case C_ID:      c->rec.id = number(c->field); break;
    case C_CALL:    call_sign(c->rec.call, sizeof c->rec.call, c->field); break;
    case C_NAME:    text(c->rec.name, sizeof c->rec.name, c->field); break;
    case C_CITY:    text(c->rec.city, sizeof c->rec.city, c->field); break;
    case C_STATE:   text(c->rec.state, sizeof c->rec.state, c->field); break;
    case C_COUNTRY: text(c->rec.country, sizeof c->rec.country, c->field); break;
    default: break;
    }
}

static int line_end(struct ids_csv *c)
{
    int any = c->any, head = c->head;

    if (!any)
        return 0;                       /* an empty line, or the \n of \r\n */
    field_end(c);
    c->col = 0;
    c->any = 0;
    if (head) {
        c->head = 0;
        return (c->seen & 1 << C_ID) && (c->seen & 1 << C_CALL) ? 0 : -1;
    }
    c->lines++;
    if (c->rec.id && c->rec.call[0])
        return 1;
    c->skipped++;
    return 0;
}

int ids_csv_byte(struct ids_csv *c, uint8_t b)
{
    static const uint8_t mark[3] = { 0xEF, 0xBB, 0xBF };

    if (c->bom < 3) {                   /* a byte order mark at the start */
        if (b == mark[c->bom]) {
            c->bom++;
            return 0;
        }
        c->bom = 3;
    }
    if (b == '\n' || b == '\r')
        return line_end(c);
    if (!c->any) {
        memset(&c->rec, 0, sizeof c->rec);
        c->any = 1;
    }
    if (c->head && !c->sep && c->quote != 1 && (b == ',' || b == ';' || b == '\t'))
        c->sep = b;
    if (c->quote == 1) {
        if (b == '"') {
            c->quote = 2;
            return 0;
        }
    } else if (c->sep && b == c->sep) {
        field_end(c);
        return 0;
    } else if (b == '"' && c->quote == 2) {
        c->quote = 1;                   /* "" in quotes: a quote */
    } else if (b == '"' && !c->n) {
        c->quote = 1;
        return 0;
    }
    if (b && c->n < (int)sizeof c->field - 1)
        c->field[c->n++] = (char)b;
    return 0;
}

int ids_csv_end(struct ids_csv *c)
{
    int r = line_end(c);

    return c->head ? -1 : r;            /* an empty file has no columns either */
}
