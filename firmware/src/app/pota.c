/* POTA / SOTA's logic: see pota.h */
#include <stdint.h>
#include "lib.h"
#include "pota.h"

static int up(int c)
{
    return c >= 'a' && c <= 'z' ? c - 32 : c;
}

static int is_digit(int c)
{
    return c >= '0' && c <= '9';
}

static int is_alnum(int c)
{
    return is_digit(c) || (c >= 'A' && c <= 'Z');
}

/* a run of letters and digits from @s[*i], @lo..@hi long, a letter in it */
static int alnum_run(const char *s, int *i, int lo, int hi)
{
    int k = 0, letter = 0;

    while (is_alnum(s[*i + k])) {
        letter |= !is_digit(s[*i + k]);
        k++;
    }
    *i += k;
    return k >= lo && k <= hi && letter;
}

static int digit_run(const char *s, int *i, int lo, int hi)
{
    int k = 0;

    while (is_digit(s[*i + k]))
        k++;
    *i += k;
    return k >= lo && k <= hi;
}

/* WWFF's: a prefix of 1..3, a letter in it, then FF, a dash, 4 digits */
static int wwff_form(const char *t)
{
    int i = 0, n = (int)strlen(t), letter = 0;

    if (n < 8 || n > 10 || t[n - 5] != '-' || t[n - 6] != 'F' || t[n - 7] != 'F')
        return 0;
    for (; i < n - 7; i++) {
        if (!is_alnum(t[i]))
            return 0;
        letter |= !is_digit(t[i]);
    }
    i = n - 4;
    return letter && digit_run(t, &i, 4, 4) && i == n;
}

int pota_ref_valid(int prog, const char *in, char *out)
{
    char t[POTA_REF_MAX + 1];
    int n = 0, i = 0, ok;

    out[0] = 0;
    if (!in)
        return 0;
    while (*in == ' ')
        in++;
    for (; *in && *in != ' '; in++) {
        if (n == POTA_REF_MAX)
            return 0;
        t[n++] = (char)up((unsigned char)*in);
    }
    while (*in == ' ')
        in++;
    if (*in)
        return 0;
    t[n] = 0;
    if (prog == POTA_PROG_POTA) {
        ok = alnum_run(t, &i, 1, 4) && t[i++] == '-' && digit_run(t, &i, 4, 5) && i == n && !wwff_form(t);
    } else if (prog == POTA_PROG_WWFF) {
        ok = wwff_form(t);
    } else if (prog == POTA_PROG_SOTA) {
        ok = alnum_run(t, &i, 1, 4) && t[i++] == '/' && alnum_run(t, &i, 2, 2) && t[i++] == '-' &&
             digit_run(t, &i, 3, 3) && i == n;
    } else {
        ok = 0;
    }
    if (ok)
        memcpy(out, t, n + 1);
    return ok;
}

int pota_ref_prog(const char *ref)
{
    char t[POTA_REF_MAX + 1];

    if (pota_ref_valid(POTA_PROG_POTA, ref, t))
        return POTA_PROG_POTA;
    if (pota_ref_valid(POTA_PROG_SOTA, ref, t))
        return POTA_PROG_SOTA;
    if (pota_ref_valid(POTA_PROG_WWFF, ref, t))
        return POTA_PROG_WWFF;
    return POTA_PROG_NONE;
}

const char *pota_prog_name(int prog)
{
    static const char *const names[POTA_PROGS] = { "", "POTA", "SOTA", "WWFF" };

    return prog > 0 && prog < POTA_PROGS ? names[prog] : "";
}

/* the prefix's letters and digits in base 37 (0 none), then the number:
 * (37^3 - 1) * 10000 + 9999 is under 2^32 */
int pota_wwff_pack(const char *ref, uint8_t b[4])
{
    char t[POTA_REF_MAX + 1];
    uint32_t v = 0;
    int n, i;

    memset(b, 0, 4);
    if (!pota_ref_valid(POTA_PROG_WWFF, ref, t))
        return 0;
    n = (int)strlen(t);
    for (i = 0; i < n - 7; i++)
        v = v * 37 + (uint32_t)(is_digit(t[i]) ? t[i] - '0' + 1 : t[i] - 'A' + 11);
    for (i = n - 4; i < n; i++)
        v = v * 10 + (uint32_t)(t[i] - '0');
    for (i = 0; i < 4; i++)
        b[i] = (uint8_t)(v >> 8 * i);
    return 1;
}

int pota_wwff_unpack(const uint8_t b[4], char *out)
{
    uint32_t v = b[0] | (uint32_t)b[1] << 8 | (uint32_t)b[2] << 16 | (uint32_t)b[3] << 24;
    char t[POTA_REF_MAX + 1], p[4];
    uint32_t k = v / 10000;
    int n = 0;

    out[0] = 0;
    for (; k && n < 3; k /= 37) {
        if (!(k % 37))
            return 0;
        p[n++] = (char)(k % 37 <= 10 ? '0' + k % 37 - 1 : 'A' + k % 37 - 11);
    }
    if (!n || k)
        return 0;
    for (int i = 0; i < n; i++)
        t[i] = p[n - 1 - i];
    format(t + n, (int)sizeof t - n, "FF-%04u", (unsigned)(v % 10000));
    return pota_ref_valid(POTA_PROG_WWFF, t, out);
}

/* The ADIF band table's edges for the bands the logbook crate knows
 * (crates/logbook/src/band.rs), inclusive */
static const struct { const char *name; uint32_t lo, hi; } bands[] = {
    { "2190M", 135700, 137800 }, { "630M", 472000, 479000 }, { "160M", 1800000, 2000000 },
    { "80M", 3500000, 4000000 }, { "60M", 5060000, 5450000 }, { "40M", 7000000, 7300000 },
    { "30M", 10100000, 10150000 }, { "20M", 14000000, 14350000 }, { "17M", 18068000, 18168000 },
    { "15M", 21000000, 21450000 }, { "12M", 24890000, 24990000 }, { "10M", 28000000, 29700000 },
    { "6M", 50000000, 54000000 }, { "2M", 144000000, 148000000 }, { "1.25M", 222000000, 225000000 },
    { "70CM", 420000000, 450000000 },
};

const char *pota_band(uint32_t hz)
{
    for (unsigned i = 0; i < sizeof bands / sizeof bands[0]; i++)
        if (hz >= bands[i].lo && hz <= bands[i].hi)
            return bands[i].name;
    return "";
}

static int same_text(const char *a, const char *b)
{
    while (*a && up((unsigned char)*a) == up((unsigned char)*b))
        a++, b++;
    return up((unsigned char)*a) == up((unsigned char)*b);
}

int pota_same(int prog, const struct pota_qso *a, const struct pota_qso *b)
{
    if (!same_text(a->call, b->call) || a->date != b->date || a->my_prog != b->my_prog ||
        !same_text(a->my_ref, b->my_ref))
        return 0;
    if (prog == POTA_PROG_SOTA)
        return 1;                       /* a station once a day, any band or mode */
    return same_text(pota_band(a->hz), pota_band(b->hz)) && same_text(a->mode, b->mode);
}

int pota_qso_ok(const struct pota_qso *q)
{
    int len = (int)strlen(q->call), digit = 0, letter = 0;
    uint32_t y = q->date / 10000, m = q->date / 100 % 100, d = q->date % 100;

    if (len < 3 || len > POTA_CALL_MAX)
        return -1;
    for (int i = 0; i < len; i++) {
        int c = up((unsigned char)q->call[i]);

        if (!is_alnum(c) && c != '/')
            return -1;
        digit |= is_digit(c);
        letter |= c >= 'A' && c <= 'Z';
    }
    if (!digit || !letter)
        return -1;
    if (y < 1900 || y > 2999 || m < 1 || m > 12 || d < 1 || d > 31)
        return -1;
    if (q->time >= 240000 || q->time / 100 % 100 >= 60 || q->time % 100 >= 60)
        return -1;
    return q->mode[0] ? 0 : -1;
}

int pota_is_dupe(const struct pota_log *log, int prog, const struct pota_qso *q)
{
    for (int i = 0; i < log->n; i++)
        if (pota_same(prog, &log->q[i], q))
            return 1;
    return 0;
}

int pota_count(const struct pota_log *log, int prog, const char *ref, uint32_t date)
{
    int n = 0;

    for (int i = 0; i < log->n; i++) {
        const struct pota_qso *q = &log->q[i];
        int first = 1;

        if (q->date != date || q->my_prog != prog || !ref[0] || !same_text(q->my_ref, ref) ||
            pota_qso_ok(q))
            continue;
        for (int j = 0; j < i && first; j++)
            if (pota_same(prog, &log->q[j], q) && !pota_qso_ok(&log->q[j]))
                first = 0;
        n += first;
    }
    return n;
}

int pota_log_add(struct pota_log *log, const struct pota_qso *q)
{
    if (pota_qso_ok(q))
        return -2;
    if (log->n >= POTA_LOG_N)
        return -1;
    log->q[log->n++] = *q;
    return 0;
}

/* ------------------------------------------------------------- ADIF */

struct out {
    char *p;
    int size, len, full;
};

static void put(struct out *o, const char *s, int n)
{
    if (o->len + n >= o->size) {
        o->full = 1;
        return;
    }
    memcpy(o->p + o->len, s, n);
    o->len += n;
    o->p[o->len] = 0;
}

static void field(struct out *o, const char *name, const char *value)
{
    char h[32];
    int n = (int)strlen(value);

    if (!n)
        return;
    format(h, sizeof h, "<%s:%d>", name, n);
    put(o, h, (int)strlen(h));
    put(o, value, n);
    put(o, " ", 1);
}

int pota_adif_header(char *out, int size)
{
    struct out o = { out, size, 0, 0 };

    if (size < 1)
        return -1;
    out[0] = 0;
    put(&o, "ShackBox POTA/SOTA log\n", 23);
    field(&o, "ADIF_VER", "3.1.4");
    field(&o, "PROGRAMID", "ShackBox");
    put(&o, "<EOH>\n", 6);
    return o.full ? -1 : o.len;
}

void pota_adif_mode(const char *mode, const char **m, const char **sub)
{
    *sub = "";
    *m = mode;
    if (same_text(mode, "FT4")) {
        *m = "MFSK";
        *sub = "FT4";
    } else if (same_text(mode, "DSTAR") || same_text(mode, "DMR") || same_text(mode, "C4FM") ||
               same_text(mode, "M17")) {
        *m = "DIGITALVOICE";            /* ADIF 3.1.x: these are its submodes */
        *sub = mode;
    }
}

int pota_adif_record(char *out, int size, const struct pota_qso *q, const char *my_call)
{
    struct out o = { out, size, 0, 0 };
    char t[24];
    const char *m, *sub;

    if (size < 1)
        return -1;
    out[0] = 0;
    field(&o, "CALL", q->call);
    format(t, sizeof t, "%08u", (unsigned)q->date);
    field(&o, "QSO_DATE", t);
    format(t, sizeof t, "%06u", (unsigned)q->time);
    field(&o, "TIME_ON", t);
    field(&o, "BAND", pota_band(q->hz));
    if (q->hz) {
        format(t, sizeof t, "%u.%06u", (unsigned)(q->hz / 1000000), (unsigned)(q->hz % 1000000));
        field(&o, "FREQ", t);
    }
    pota_adif_mode(q->mode, &m, &sub);
    field(&o, "MODE", m);
    field(&o, "SUBMODE", sub);
    field(&o, "RST_SENT", q->rst_sent);
    field(&o, "RST_RCVD", q->rst_rcvd);
    field(&o, "STATION_CALLSIGN", my_call ? my_call : "");
    if (q->my_prog == POTA_PROG_POTA && q->my_ref[0]) {
        field(&o, "MY_SIG", "POTA");
        field(&o, "MY_SIG_INFO", q->my_ref);
        field(&o, "MY_POTA_REF", q->my_ref);
    } else if (q->my_prog == POTA_PROG_SOTA && q->my_ref[0]) {
        field(&o, "MY_SOTA_REF", q->my_ref);
    } else if (q->my_prog == POTA_PROG_WWFF && q->my_ref[0]) {
        field(&o, "MY_SIG", "WWFF");
        field(&o, "MY_SIG_INFO", q->my_ref);
        field(&o, "MY_WWFF_REF", q->my_ref);
    }
    if (q->their_prog == POTA_PROG_POTA && q->their_ref[0]) {
        field(&o, "SIG", "POTA");
        field(&o, "SIG_INFO", q->their_ref);
        field(&o, "POTA_REF", q->their_ref);
    } else if (q->their_prog == POTA_PROG_SOTA && q->their_ref[0]) {
        field(&o, "SOTA_REF", q->their_ref);
    } else if (q->their_prog == POTA_PROG_WWFF && q->their_ref[0]) {
        field(&o, "SIG", "WWFF");
        field(&o, "SIG_INFO", q->their_ref);
        field(&o, "WWFF_REF", q->their_ref);
    }
    put(&o, "<EOR>\n", 6);
    return o.full ? -1 : o.len;
}

static void copy_up(char *d, int size, const char *s, int n)
{
    int k = 0;

    for (int i = 0; i < n && k < size - 1; i++)
        if (s[i] >= 0x20 && s[i] <= 0x7E)
            d[k++] = (char)up((unsigned char)s[i]);
    d[k] = 0;
}

static uint32_t number(const char *s, int n)
{
    uint32_t v = 0;

    for (int i = 0; i < n && is_digit(s[i]) && v < 100000000; i++)
        v = v * 10 + (uint32_t)(s[i] - '0');
    return v;
}

uint32_t pota_hz(const char *s, int n, uint32_t mul)
{
    uint64_t whole = 0, frac = 0, div = 1;
    int i = 0;

    while (i < n && s[i] == ' ')
        i++;
    if (i >= n || !is_digit(s[i]))
        return 0;
    for (; i < n && is_digit(s[i]); i++) {
        whole = whole * 10 + (uint64_t)(s[i] - '0');
        if (whole > 10000000000ull)
            return 0;
    }
    if (i < n && s[i] == '.')
        for (i++; i < n && is_digit(s[i]); i++)
            if (div < 1000000000ull) {
                frac = frac * 10 + (uint64_t)(s[i] - '0');
                div *= 10;
            }
    while (i < n && s[i] == ' ')
        i++;
    if (i != n)
        return 0;
    whole = whole * mul + frac * mul / div;
    return whole > 0xFFFFFFFFull ? 0 : (uint32_t)whole;
}

/* the field name @a (@n bytes) is @b, case ignored */
static int name_is(const char *a, int n, const char *b)
{
    int i = 0;

    for (; i < n && b[i]; i++)
        if (up((unsigned char)a[i]) != b[i])
            return 0;
    return i == n && !b[i];
}

/* the ADIF fields read as text: where each goes in struct pota_qso, and
 * the program a reference field says (prog_at 0: none) */
#define AT(f) (uint16_t)__builtin_offsetof(struct pota_qso, f)
static const struct text_field {
    const char *name;
    uint16_t at, size, prog_at;
    uint8_t prog, sub;
} text_fields[] = {
    { "CALL", AT(call), POTA_CALL_MAX + 1, 0, 0, 0 },
    { "MODE", AT(mode), POTA_MODE_MAX + 1, 0, 0, 0 },
    { "SUBMODE", 0, POTA_MODE_MAX + 1, 0, 0, 1 },
    { "RST_SENT", AT(rst_sent), 4, 0, 0, 0 },
    { "RST_RCVD", AT(rst_rcvd), 4, 0, 0, 0 },
    { "MY_SIG_INFO", AT(my_ref), POTA_REF_MAX + 1, AT(my_prog), POTA_PROG_POTA, 0 },
    { "MY_POTA_REF", AT(my_ref), POTA_REF_MAX + 1, AT(my_prog), POTA_PROG_POTA, 0 },
    { "MY_SOTA_REF", AT(my_ref), POTA_REF_MAX + 1, AT(my_prog), POTA_PROG_SOTA, 0 },
    { "MY_WWFF_REF", AT(my_ref), POTA_REF_MAX + 1, AT(my_prog), POTA_PROG_WWFF, 0 },
    { "SIG_INFO", AT(their_ref), POTA_REF_MAX + 1, AT(their_prog), POTA_PROG_POTA, 0 },
    { "POTA_REF", AT(their_ref), POTA_REF_MAX + 1, AT(their_prog), POTA_PROG_POTA, 0 },
    { "SOTA_REF", AT(their_ref), POTA_REF_MAX + 1, AT(their_prog), POTA_PROG_SOTA, 0 },
    { "WWFF_REF", AT(their_ref), POTA_REF_MAX + 1, AT(their_prog), POTA_PROG_WWFF, 0 },
};
#undef AT

int pota_adif_next(const char *s, int n, int *at, struct pota_qso *q)
{
    int i = *at, any = 0;
    char sub[POTA_MODE_MAX + 1] = "";

    memset(q, 0, sizeof *q);
    while (i < n) {
        int name, name_n = 0, len = 0, v;

        if (s[i] != '<') {
            i++;
            continue;
        }
        name = ++i;
        while (i < n && s[i] != ':' && s[i] != '>')
            i++, name_n++;
        if (i >= n)
            break;
        if (s[i] == '>') {              /* <EOR> or <EOH>: no value */
            i++;
            if (name_is(s + name, name_n, "EOH")) {
                memset(q, 0, sizeof *q);
                any = 0;
                sub[0] = 0;
            } else if (name_is(s + name, name_n, "EOR") && any) {
                if (sub[0])
                    memcpy(q->mode, sub, sizeof sub);
                /* SIG_INFO alone (another program's file): the form says whose */
                if (q->my_prog == POTA_PROG_POTA && pota_ref_prog(q->my_ref) == POTA_PROG_WWFF)
                    q->my_prog = POTA_PROG_WWFF;
                if (q->their_prog == POTA_PROG_POTA && pota_ref_prog(q->their_ref) == POTA_PROG_WWFF)
                    q->their_prog = POTA_PROG_WWFF;
                *at = i;
                return 1;
            }
            continue;
        }
        i++;                            /* the length, then maybe :type */
        while (i < n && is_digit(s[i]) && len < 100000)
            len = len * 10 + (s[i++] - '0');
        while (i < n && s[i] != '>')
            i++;
        if (i >= n)
            break;
        v = ++i;
        if (len > n - v)
            break;                      /* runs past the end */
        i += len;
        any = 1;
        if (name_is(s + name, name_n, "QSO_DATE"))
            q->date = len == 8 ? number(s + v, len) : 0;
        else if (name_is(s + name, name_n, "TIME_ON"))
            q->time = len == 6 ? number(s + v, len) : len == 4 ? number(s + v, len) * 100 : 999999;
        else if (name_is(s + name, name_n, "FREQ"))
            q->hz = pota_hz(s + v, len, 1000000);
        else
            for (unsigned k = 0; k < sizeof text_fields / sizeof text_fields[0]; k++) {
                const struct text_field *f = &text_fields[k];

                if (!name_is(s + name, name_n, f->name))
                    continue;
                copy_up(f->sub ? sub : (char *)q + f->at, f->size, s + v, len);
                if (f->prog_at)
                    *((uint8_t *)q + f->prog_at) = f->prog;
                break;
            }
    }
    *at = n;
    return 0;
}

/* ------------------------------------------------------------- the card */

int pota_file_name(char *out, int size, uint32_t date, int k)
{
    uint32_t y = date / 10000;

    if (y < 2000 || y > 2099 || k < -1 || k > 25 || size < 13)
        return -1;
    if (k < 0)
        format(out, size, "H%06u.ADI", (unsigned)(date % 1000000));
    else
        format(out, size, "A%06u%c.ADI", (unsigned)(date % 1000000), 'A' + k);
    return 0;
}

int pota_queue_line(char *out, int size, const struct pota_selfspot *s)
{
    char ref[POTA_REF_MAX + 1], c[sizeof s->comment];
    int n;

    if (!pota_ref_valid(s->prog, s->ref, ref) || !s->hz || !s->mode[0] || size < 1)
        return -1;
    for (n = 0; s->mode[n]; n++)
        if (!is_alnum(up((unsigned char)s->mode[n])))
            return -1;
    copy_up(c, sizeof c, s->comment, (int)strlen(s->comment));
    n = format(out, size, "%s %s %u.%u %s %08u %06u %s\n", pota_prog_name(s->prog), ref,
               (unsigned)(s->hz / 1000), (unsigned)(s->hz % 1000 / 100), s->mode,
               (unsigned)s->date, (unsigned)s->time, c);
    return n > 0 && n < size ? n : -1;
}

/* the next word of @line from *@i, its length (0: none) */
static int word(const char *line, int n, int *i, int *start)
{
    while (*i < n && line[*i] == ' ')
        (*i)++;
    *start = *i;
    while (*i < n && line[*i] != ' ')
        (*i)++;
    return *i - *start;
}

int pota_queue_parse(const char *line, int n, struct pota_selfspot *s)
{
    int i = 0, w, k;
    char t[POTA_REF_MAX + 1];
    uint32_t khz = 0, tenth = 0;

    memset(s, 0, sizeof *s);
    if ((k = word(line, n, &i, &w)) == 4 && name_is(line + w, 4, "POTA"))
        s->prog = POTA_PROG_POTA;
    else if (k == 4 && name_is(line + w, 4, "SOTA"))
        s->prog = POTA_PROG_SOTA;
    else if (k == 4 && name_is(line + w, 4, "WWFF"))
        s->prog = POTA_PROG_WWFF;
    else
        return -1;
    if (!(k = word(line, n, &i, &w)) || k > POTA_REF_MAX)
        return -1;
    copy_up(t, sizeof t, line + w, k);
    if (!pota_ref_valid(s->prog, t, s->ref))
        return -1;
    if (!(k = word(line, n, &i, &w)) || k > 10)
        return -1;
    {
        int j = 0;

        for (; j < k && is_digit(line[w + j]); j++)
            khz = khz * 10 + (uint32_t)(line[w + j] - '0');
        if (j < k && line[w + j] == '.' && j + 2 == k && is_digit(line[w + j + 1]))
            tenth = (uint32_t)(line[w + j + 1] - '0');
        else if (j != k)
            return -1;
    }
    if (!khz || khz > 4000000)
        return -1;
    s->hz = khz * 1000 + tenth * 100;
    if (!(k = word(line, n, &i, &w)) || k > POTA_MODE_MAX)
        return -1;
    copy_up(s->mode, sizeof s->mode, line + w, k);
    if ((k = word(line, n, &i, &w)) != 8)
        return -1;
    s->date = number(line + w, 8);
    if ((k = word(line, n, &i, &w)) != 6)
        return -1;
    s->time = number(line + w, 6);
    while (i < n && line[i] == ' ')
        i++;
    copy_up(s->comment, sizeof s->comment, line + i, n - i);
    return 0;
}
