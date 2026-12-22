/* A stand-in for shackbox-modes' POTA activator (include/shackbox_pota.h,
 * crates/pota) where the library is not linked: the simulator (it links
 * no Rust library) and the host tests when the library's PC build is not
 * there (src/Makefile: test_pota_card with POTA_FAKE_LIB). The same
 * rules, in short (docs/cloud/pota-activator.md has the real ones):
 *   - a "site" is the set of our parks (sbx_pota_set_parks, up to 6), at
 *     most 8 sites;
 *   - a contact is made at the current site; each of its parks gets one
 *     row per park of theirs (or one row without); a row whose key (call,
 *     UTC day, band, SUBMODE else MODE, our park, their park) is already
 *     there is a duplicate, and a contact is a dupe when all its rows are;
 *   - the count of a park and day takes each (call, band, mode) once;
 *   - a station cannot work itself (sbx_pota_log; sbx_pota_is_dupe does
 *     not check it, as the library's).
 * The park file is read a line at a time from the start (the library
 * searches the sorted file instead); a header line names the columns.
 * Made-up data only; nothing here transmits or touches the network. */
#include <stdint.h>
#include <string.h>
#include "shackbox_pota.h"

#define MAGIC   0x46504f54u
#define ROWS    96
#define SITES   8
#define REF_N   (SBX_POTA_REF_MAX + 1)

struct entry {
    char call[14], band[8], mode[12];
    uint32_t date;
    uint8_t site, n_their;
    char their[SBX_POTA_THEIR_PARKS][REF_N];
};

struct fake {
    uint32_t magic;
    char station[14];
    char site[SITES][SBX_POTA_MY_PARKS][REF_N];
    uint8_t site_n[SITES];
    int n_sites, cur;
    struct entry e[ROWS];
    int n;
};

static struct fake *of(void *work)
{
    struct fake *f = work;

    return f && f->magic == MAGIC ? f : 0;
}

static int up(int c)
{
    return c >= 'a' && c <= 'z' ? c - 32 : c;
}

static int digit(int c)
{
    return c >= '0' && c <= '9';
}

static int alnum(int c)
{
    c = up(c);
    return digit(c) || (c >= 'A' && c <= 'Z');
}

uint32_t sbx_pota_work_size(void)
{
    return sizeof(struct fake);
}

int sbx_pota_work_init(void *mem, uint32_t len)
{
    if (!mem)
        return -1;
    if (len < sizeof(struct fake))
        return -2;
    memset(mem, 0, sizeof(struct fake));
    ((struct fake *)mem)->magic = MAGIC;
    ((struct fake *)mem)->cur = -1;
    return 0;
}

void sbx_pota_work_done(void *work)
{
    if (of(work))
        ((struct fake *)work)->magic = 0;
}

/* @in (@n bytes, blanks around let by) a park reference: "PFX-NNNN" in
 * capitals into @out; its length, or -1 */
static int ref_of(const char *in, int n, char *out)
{
    int i = 0, j = 0, letters = 0, pfx = 0, digits = 0;

    while (n && (*in == ' '))
        in++, n--;
    while (n && in[n - 1] == ' ')
        n--;
    for (; i < n && alnum(in[i]); i++, pfx++)
        letters += !digit(in[i]);
    if (!pfx || pfx > 4 || !letters || i >= n || in[i] != '-')
        return -1;
    for (i++; i < n && digit(in[i]); i++)
        digits++;
    if (i != n || digits < 4 || digits > 5 || n >= REF_N)
        return -1;
    for (j = 0; j < n; j++)
        out[j] = (char)up(in[j]);
    out[n] = 0;
    return n;
}

int sbx_pota_ref_check(const char *in, char *out, uint32_t cap)
{
    char r[REF_N];
    int n = in ? ref_of(in, (int)strlen(in), r) : -1;

    if (n < 0 || !out || (uint32_t)n >= cap)
        return -1;
    memcpy(out, r, (size_t)n + 1);
    return n;
}

int sbx_pota_set_station(void *work, const char *call)
{
    struct fake *f = of(work);
    int k = 0;

    if (!f)
        return SBX_POTA_BAD_WORK;
    for (; call && call[k] && k < 13; k++)
        f->station[k] = (char)up(call[k]);
    f->station[k] = 0;
    return 0;
}

/* @list split at commas into refs: their number, or an E_ code */
static int split(const char *list, char out[][REF_N], int max)
{
    int n = 0;

    while (list && *list) {
        const char *c = strchr(list, ',');
        int len = c ? (int)(c - list) : (int)strlen(list);

        if (n == max)
            return SBX_POTA_E_TOO_MANY;
        if (ref_of(list, len, out[n]) < 0)
            return SBX_POTA_E_BAD_REF;
        n++;
        list = c ? c + 1 : list + len;
    }
    return n;
}

int sbx_pota_set_parks(void *work, const char *list)
{
    struct fake *f = of(work);
    char p[SBX_POTA_MY_PARKS][REF_N];
    int n, s;

    if (!f)
        return SBX_POTA_BAD_WORK;
    memset(p, 0, sizeof p);
    if ((n = split(list, p, SBX_POTA_MY_PARKS)) < 0)
        return n;
    if (!n)
        return SBX_POTA_E_NO_PARK;
    for (s = 0; s < f->n_sites; s++)
        if (f->site_n[s] == n && !memcmp(f->site[s], p, sizeof p[0] * (size_t)n))
            break;
    if (s == f->n_sites) {
        if (s == SITES)
            return SBX_POTA_E_SITES_FULL;
        memcpy(f->site[s], p, sizeof p[0] * (size_t)n);
        f->site_n[s] = (uint8_t)n;
        f->n_sites++;
    }
    f->cur = s;
    return s;
}

/* a rough band from Hz (ADIF's names), "" none */
static const char *band(uint32_t hz)
{
    static const struct { uint32_t lo, hi; const char *name; } b[] = {
        { 1800000, 2000000, "160M" }, { 3500000, 4000000, "80M" }, { 5330000, 5410000, "60M" },
        { 7000000, 7300000, "40M" }, { 10100000, 10150000, "30M" }, { 14000000, 14350000, "20M" },
        { 18068000, 18168000, "17M" }, { 21000000, 21450000, "15M" }, { 24890000, 24990000, "12M" },
        { 28000000, 29700000, "10M" }, { 50000000, 54000000, "6M" }, { 144000000, 148000000, "2M" },
        { 420000000, 450000000, "70CM" },
    };

    for (unsigned i = 0; i < sizeof b / sizeof b[0]; i++)
        if (hz >= b[i].lo && hz <= b[i].hi)
            return b[i].name;
    return "";
}

static void copy_up(char *d, int size, const char *s)
{
    int k = 0;

    for (; s && s[k] && k < size - 1; k++)
        d[k] = (char)up(s[k]);
    d[k] = 0;
}

/* @q as an entry (no site yet): 0, or an E_ code */
static int entry_of(const struct fake *f, const struct sbx_pota_qso *q, struct entry *e)
{
    int n;

    memset(e, 0, sizeof *e);
    (void)f;
    if (!q->call || !q->call[0] || strlen(q->call) > 13)
        return SBX_POTA_E_BAD_CALL;
    for (const char *c = q->call; *c; c++)
        if (!alnum(*c) && *c != '/')
            return SBX_POTA_E_BAD_CALL;
    if (q->date < 19000101 || q->date > 29991231 || q->date % 100 < 1 || q->date % 100 > 31)
        return SBX_POTA_E_BAD_DATE;
    if (q->time >= 240000 || q->time % 100 > 59 || q->time / 100 % 100 > 59)
        return SBX_POTA_E_BAD_TIME;
    if (!q->mode || !q->mode[0])
        return SBX_POTA_E_NO_MODE;
    copy_up(e->call, sizeof e->call, q->call);
    copy_up(e->band, sizeof e->band, q->freq_hz ? band(q->freq_hz) : q->band);
    if (!e->band[0])
        return SBX_POTA_E_NO_BAND;
    copy_up(e->mode, sizeof e->mode, q->submode && q->submode[0] ? q->submode : q->mode);
    e->date = q->date;
    if ((n = split(q->their_parks, e->their, SBX_POTA_THEIR_PARKS)) < 0)
        return n;
    e->n_their = (uint8_t)n;
    return 0;
}

static int same_qso(const struct entry *a, const struct entry *b)
{
    return !strcmp(a->call, b->call) && a->date == b->date && !strcmp(a->band, b->band) && !strcmp(a->mode, b->mode);
}

static int site_has(const struct fake *f, int s, const char *park)
{
    for (int i = 0; i < f->site_n[s]; i++)
        if (!strcmp(f->site[s][i], park))
            return 1;
    return 0;
}

static int has_row(const struct entry *e, const char *theirs)
{
    if (!theirs)
        return e->n_their == 0;
    for (int i = 0; i < e->n_their; i++)
        if (!strcmp(e->their[i], theirs))
            return 1;
    return 0;
}

static int row_dupe(const struct fake *f, const char *park, const struct entry *c, const char *theirs)
{
    for (int i = 0; i < f->n; i++)
        if (same_qso(&f->e[i], c) && has_row(&f->e[i], theirs) && site_has(f, f->e[i].site, park))
            return 1;
    return 0;
}

static int all_dupe(const struct fake *f, const struct entry *c)
{
    for (int p = 0; p < f->site_n[f->cur]; p++) {
        const char *park = f->site[f->cur][p];

        if (!c->n_their && !row_dupe(f, park, c, 0))
            return 0;
        for (int t = 0; t < c->n_their; t++)
            if (!row_dupe(f, park, c, c->their[t]))
                return 0;
    }
    return 1;
}

int sbx_pota_log(void *work, const struct sbx_pota_qso *q)
{
    struct fake *f = of(work);
    struct entry e;
    int r, dupe;

    if (!f)
        return SBX_POTA_BAD_WORK;
    if (!q)
        return SBX_POTA_E_BAD_CALL;
    if (f->cur < 0)
        return SBX_POTA_E_NO_PARK;
    if ((r = entry_of(f, q, &e)))
        return r;
    if (f->station[0] && !strcmp(e.call, f->station))  /* (the library's base call: not here) */
        return SBX_POTA_E_SELF;
    if (f->n == ROWS)
        return SBX_POTA_E_FULL;
    dupe = all_dupe(f, &e);
    e.site = (uint8_t)f->cur;
    f->e[f->n++] = e;
    return dupe;
}

int sbx_pota_is_dupe(void *work, const struct sbx_pota_qso *q)
{
    struct fake *f = of(work);
    struct entry e;
    int r;

    if (!f)
        return SBX_POTA_BAD_WORK;
    if (!q)
        return SBX_POTA_E_BAD_CALL;
    if ((r = entry_of(f, q, &e)))
        return r;
    return f->cur >= 0 && all_dupe(f, &e);
}

int sbx_pota_count(void *work, uint32_t date, const char *park)
{
    struct fake *f = of(work);
    char p[REF_N];
    int n = 0;

    if (!f)
        return SBX_POTA_BAD_WORK;
    if (!park || ref_of(park, (int)strlen(park), p) < 0)
        return SBX_POTA_E_BAD_REF;
    for (int i = 0; i < f->n; i++) {
        int again = 0;

        if (f->e[i].date != date || !site_has(f, f->e[i].site, p))
            continue;
        for (int j = 0; j < i && !again; j++)
            again = f->e[j].date == date && site_has(f, f->e[j].site, p) && same_qso(&f->e[j], &f->e[i]);
        n += !again;
    }
    return n;
}

int sbx_pota_len(void *work)
{
    struct fake *f = of(work);

    return f ? f->n : SBX_POTA_BAD_WORK;
}

int sbx_pota_clear(void *work)
{
    struct fake *f = of(work);

    if (!f)
        return SBX_POTA_BAD_WORK;
    f->n = 0;
    f->n_sites = 0;
    f->cur = -1;
    return 0;
}

/* ---------------------------------------------------------- park file */

/* field @k of CSV line @s (@n bytes) into @out (@size), quotes taken off */
static void csv_field(const uint8_t *s, int n, int k, char *out, int size)
{
    int i = 0, o = 0;

    for (int f = 0; f < k && i < n; i++) {
        if (s[i] == '"')
            for (i++; i < n && !(s[i] == '"' && (i + 1 >= n || s[i + 1] != '"')); i += 1 + (s[i] == '"'))
                ;
        else if (s[i] == ',')
            f++;
    }
    if (i < n && s[i] == '"') {
        for (i++; i < n; i++) {
            if (s[i] == '"' && (i + 1 >= n || s[i + 1] != '"'))
                break;
            if (s[i] == '"')
                i++;
            if (o < size - 1)
                out[o++] = (char)s[i];
        }
    } else {
        for (; i < n && s[i] != ','; i++)
            if (o < size - 1)
                out[o++] = (char)s[i];
    }
    out[o] = 0;
}

/* a Maidenhead square or subsquare ("FN42", "FN42ab"), or empty */
static int grid_ok(const char *g)
{
    int n = (int)strlen(g);

    if (!n)
        return 1;
    if (n != 4 && n != 6)
        return 0;
    for (int i = 0; i < n; i++) {
        int c = up(g[i]);

        if (i < 2 ? c < 'A' || c > 'R' : i < 4 ? !digit(c) : c < 'A' || c > 'X')
            return 0;
    }
    return 1;
}

static int same_name(const char *a, const char *b)
{
    for (; *a && *b; a++, b++)
        if (up(*a) != up(*b))
            return 0;
    return !*a && !*b;
}

int sbx_pota_park_find(sbx_pota_read_fn read, void *ctx, uint32_t file_len, uint8_t *buf, uint32_t cap,
                       const char *reference, struct sbx_pota_park *out)
{
    /* columns: reference, name, location, grid (latitude, longitude not read here) */
    int col[4] = { 0, 1, 2, 3 }, first = 1;
    char want[REF_N], t[64];
    uint32_t off = 0;

    if (!read || !buf || cap < 32)
        return SBX_POTA_E_PARK_BUF;
    if (!reference || ref_of(reference, (int)strlen(reference), want) < 0)
        return SBX_POTA_E_BAD_REF;
    while (off < file_len) {
        int got = read(ctx, off, buf, cap), n = 0;

        if (got < 0)
            return SBX_POTA_E_PARK_READ;
        while (n < got && buf[n] != '\n')
            n++;
        if (n == got && off + (uint32_t)got < file_len)
            return SBX_POTA_E_PARK_LONG;
        off += (uint32_t)n + 1;
        if (n && buf[n - 1] == '\r')
            n--;
        if (!n || buf[0] == '#')
            continue;
        csv_field(buf, n, 0, t, sizeof t);
        if (first && same_name(t, "reference")) {
            static const char *const names[4] = { "reference", "name", "location", "grid" };

            for (int c = 0; c < 4; c++)
                col[c] = -1;
            for (int k = 0; k < 16; k++) {
                csv_field(buf, n, k, t, sizeof t);
                for (int c = 0; c < 4; c++)
                    if (same_name(t, names[c]))
                        col[c] = k;
            }
            first = 0;
            continue;
        }
        first = 0;
        if (col[0] < 0)
            return SBX_POTA_E_PARK_BAD;
        csv_field(buf, n, col[0], t, sizeof t);
        if (ref_of(t, (int)strlen(t), t) < 0)
            return SBX_POTA_E_PARK_BAD;
        if (strcmp(t, want))
            continue;
        memset(out, 0, sizeof *out);
        memcpy(out->reference, t, strlen(t) + 1);
        if (col[1] >= 0)
            csv_field(buf, n, col[1], out->name, sizeof out->name);
        if (col[2] >= 0)
            csv_field(buf, n, col[2], out->location, sizeof out->location);
        if (col[3] >= 0)
            csv_field(buf, n, col[3], out->grid, sizeof out->grid);
        return grid_ok(out->grid) ? 1 : SBX_POTA_E_PARK_BAD;
    }
    return 0;
}
