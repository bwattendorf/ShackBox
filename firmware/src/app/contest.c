/* Contest logging's logic: see contest.h */
#include "contest.h"
#include "lib.h"
#include "pota.h"                       /* pota_band: the ADIF band names */
#include "radio.h"
#include "str_id.h"

static const struct contest_preset presets[CONTEST_PRESETS] = {
    /* ARRL Field Day, as crates/contest/src/fieldday.rs has it: class and
     * section, each station once per band and kind of mode, CW 2, phone 1,
     * data 2, no multiplier but the power's (sbx_fd_set_in) */
    [CONTEST_FD] = { "FD", STR_CONTEST_FIELD_DAY, STR_CONTEST_HINT_FD,
                     { "ARRL-FD", { SBX_K_CLASS, SBX_K_SECTION }, 2, SBX_SCOPE_BAND_MODE, 2, 1, 2, -1, 0 },
                     SBX_K_CLASS, 0, 0 },
    /* general ones: the name in the Cabrillo header is to be changed to the
     * contest's own on a PC (docs/CONTEST.md) */
    [CONTEST_SERIAL] = { "SN", STR_CONTEST_RST_SERIAL, STR_CONTEST_HINT_SERIAL,
                         { "GENERIC-SERIAL", { SBX_K_RST, SBX_K_SERIAL }, 2, SBX_SCOPE_BAND_MODE, 1, 1, 1, -1, 0 },
                         CONTEST_MY_NONE, 1, 1 },
    [CONTEST_STATE] = { "ST", STR_CONTEST_RST_STATE, STR_CONTEST_HINT_STATE,
                        { "GENERIC-STATE", { SBX_K_RST, SBX_K_STATE }, 2, SBX_SCOPE_BAND_MODE, 2, 1, 2, 1, SBX_SCOPE_ONCE },
                        SBX_K_STATE, 1, 0 },
    [CONTEST_ZONE] = { "ZN", STR_CONTEST_RST_ZONE, STR_CONTEST_HINT_ZONE,
                       { "GENERIC-ZONE", { SBX_K_RST, SBX_K_ZONE }, 2, SBX_SCOPE_BAND, 1, 1, 1, 1, SBX_SCOPE_BAND },
                       SBX_K_ZONE, 1, 0 },
    [CONTEST_GRID] = { "GR", STR_CONTEST_GRID, STR_CONTEST_HINT_GRID,
                       { "GENERIC-GRID", { SBX_K_GRID }, 1, SBX_SCOPE_BAND, 1, 1, 1, 0, SBX_SCOPE_BAND },
                       SBX_K_GRID, 0, 0 },
};

const struct contest_preset *contest_preset(int i)
{
    return i >= 0 && i < CONTEST_PRESETS ? &presets[i] : 0;
}

int contest_preset_of(const char *code)
{
    for (int i = 0; i < CONTEST_PRESETS; i++)
        if (code && !strcmp(code, presets[i].code))
            return i;
    return -1;
}

uint32_t contest_power_mw(int pwr)
{
    static const uint32_t mw[CONTEST_PWRS] = { 5000, 5000, 100000, 1500000 };

    return pwr >= 0 && pwr < CONTEST_PWRS ? mw[pwr] : mw[CONTEST_PWR_HIGH];
}

int contest_power_natural(int pwr)
{
    return pwr == CONTEST_PWR_QRP_NATURAL;
}

/* fieldday.rs power_multiplier */
int contest_power_mult(int pwr)
{
    uint32_t mw = contest_power_mw(pwr);

    if (mw <= 5000 && contest_power_natural(pwr))
        return 5;
    return mw <= 100000 ? 2 : 1;
}

/* ------------------------------------------------------------ typing */

static int up(int c)
{
    return c >= 'a' && c <= 'z' ? c - 32 : c;
}

static int is_digit(int c)
{
    return c >= '0' && c <= '9';
}

static int is_upper(int c)
{
    return c >= 'A' && c <= 'Z';
}

int contest_norm(const char *in, char *out, int size)
{
    int n = 0, space = 0;

    if (size < 1)
        return 0;
    for (; in && *in; in++) {
        int c = up((unsigned char)*in);

        if (c == ' ' || c == '\t') {
            space = n > 0;
            continue;
        }
        if (c < 33 || c > 126 || c == '|' || c == '*')
            continue;
        if (space && n + 1 < size - 1) {
            out[n++] = ' ';
        }
        space = 0;
        if (n < size - 1)
            out[n++] = (char)c;
    }
    out[n] = 0;
    return n;
}

int contest_split(const char *typed, char *call, int call_size, char *exch, int exch_size)
{
    char t[CONTEST_TYPED_MAX * 2 + 2];
    int n = contest_norm(typed, t, sizeof t), i = 0, k;

    if (call_size < 1 || exch_size < 1)
        return 0;
    call[0] = exch[0] = 0;
    while (i < n && t[i] != ' ')
        i++;
    for (k = 0; k < i && k < call_size - 1; k++)
        call[k] = t[k];
    call[k] = 0;
    contest_norm(t + i, exch, exch_size);
    return call[0] != 0;
}

int contest_call_ok(const char *call)
{
    int n = 0, letter = 0, digit = 0;

    for (; call && call[n]; n++) {
        int c = (unsigned char)call[n];

        if (is_digit(c))
            digit = 1;
        else if (is_upper(c) || (c >= 'a' && c <= 'z'))
            letter = 1;
        else if (c != '/')
            return 0;
    }
    return n >= 3 && n <= CONTEST_CALL_MAX && letter && digit;
}

int contest_kind_ok(int kind, const char *t, int n)
{
    int digits = n > 0, letters = n > 0;
    uint32_t num = 0;

    for (int i = 0; i < n; i++) {
        digits &= is_digit(t[i]);
        letters &= is_upper(t[i]);
        if (is_digit(t[i]) && num < 100000000u)
            num = num * 10 + (uint32_t)(t[i] - '0');
    }
    switch (kind) {
    case SBX_K_RST:
        if (!digits || n < 2 || n > 3 || t[0] < '1' || t[0] > '5')
            return 0;
        for (int i = 1; i < n; i++)
            if (t[i] == '0')
                return 0;
        return 1;
    case SBX_K_SERIAL:
        return digits && n <= 5 && num >= 1;
    case SBX_K_CLASS:
        if (n < 2 || n > 3 || t[n - 1] < 'A' || t[n - 1] > 'F' || t[0] == '0')
            return 0;
        for (int i = 0; i < n - 1; i++)
            if (!is_digit(t[i]))
                return 0;
        return 1;
    case SBX_K_SECTION:
        return letters && n >= 2 && n <= 4;
    case SBX_K_STATE:
        return letters && n == 2;
    case SBX_K_ZONE:
        return digits && n <= 2 && num >= 1 && num <= 90;
    case SBX_K_GRID:
        return n == 4 && t[0] >= 'A' && t[0] <= 'R' && t[1] >= 'A' && t[1] <= 'R' && is_digit(t[2]) &&
               is_digit(t[3]);
    case SBX_K_NAME:
        return letters;
    case SBX_K_POWER:
        return digits || letters;
    case SBX_K_ANY:
        return n > 0;
    default:
        return 0;
    }
}

/* the next word of @s from *@i: its start into *@at, its length (0 at the end) */
static int word(const char *s, int *i, int *at)
{
    int n = 0;

    while (s[*i] == ' ')
        (*i)++;
    *at = *i;
    while (s[*i] && s[*i] != ' ')
        (*i)++, n++;
    return n;
}

int contest_exch_check(const struct contest_preset *p, const char *rcvd, int *at)
{
    int i = 0, k = 0, start, n;

    if (at)
        *at = 0;
    if (!p || !rcvd)
        return CONTEST_EX_EMPTY;
    while ((n = word(rcvd, &i, &start)) > 0) {
        if (k >= p->rules.fields)
            return CONTEST_EX_LONG;
        if (!contest_kind_ok(p->rules.kinds[k], rcvd + start, n)) {
            if (at)
                *at = k;
            return CONTEST_EX_BAD;
        }
        k++;
    }
    if (!k)
        return CONTEST_EX_EMPTY;
    return k < p->rules.fields ? CONTEST_EX_SHORT : CONTEST_EX_OK;
}

static int words(const char *s)
{
    int i = 0, at, k = 0;

    while (word(s, &i, &at) > 0)
        k++;
    return k;
}

int contest_rcvd_fill(const struct contest_preset *p, const char *mode, const char *rcvd, char *out, int size)
{
    char t[CONTEST_RCVD_MAX + 1];
    int i = 0, at, n;

    if (size < 1)
        return 0;
    contest_norm(rcvd, t, sizeof t);
    n = word(t, &i, &at);
    /* one field short: the RST left out (all send 599; "12" could be either) */
    if (p && p->rst && n && words(t) == p->rules.fields - 1) {
        n = format(out, size, "%s %s", contest_group(mode) == CONTEST_PHONE ? "59" : "599", t);
        if (n >= size) {
            out[0] = 0;
            return 0;
        }
        return n;
    }
    return contest_norm(t, out, size);
}

int contest_my_ok(const struct contest_preset *p, const char *in, char *out, int size)
{
    char t[64];
    int i = 0, at, n;

    if (size > 0)
        out[0] = 0;
    if (!p || p->my_kind == CONTEST_MY_NONE || size < 1)
        return 0;
    if (contest_norm(in, t, sizeof t) > CONTEST_SENT_MAX)
        return 0;                       /* longer than a setup line keeps */
    if (p == &presets[CONTEST_FD]) {
        n = word(t, &i, &at);
        if (!contest_kind_ok(SBX_K_CLASS, t + at, n))
            return 0;
        n = word(t, &i, &at);
        if (!contest_kind_ok(SBX_K_SECTION, t + at, n) || word(t, &i, &at))
            return 0;
    } else {
        n = word(t, &i, &at);
        if (!contest_kind_ok(p->my_kind, t + at, n) || word(t, &i, &at))
            return 0;
    }
    if ((int)strlen(t) >= size)
        return 0;
    strcpy(out, t);
    return 1;
}

int contest_fd_class(const char *my_exch, int *transmitters, int *letter)
{
    int i = 0, at, n;

    if (!my_exch)
        return 0;
    n = word(my_exch, &i, &at);
    if (!contest_kind_ok(SBX_K_CLASS, my_exch + at, n))
        return 0;
    *transmitters = 0;
    for (int k = 0; k < n - 1; k++)
        *transmitters = *transmitters * 10 + my_exch[at + k] - '0';
    *letter = my_exch[at + n - 1];
    return 1;
}

/* ------------------------------------------------------------ modes, time */

static int same_mode(const char *a, const char *b)
{
    for (; *a && *b; a++, b++)
        if (up((unsigned char)*a) != up((unsigned char)*b))
            return 0;
    return *a == *b;
}

int contest_group(const char *mode)
{
    static const char *const phone[] = { "SSB", "USB", "LSB", "FM", "AM", "DV", "DMR", "DSTAR", "C4FM", "M17" };

    if (!mode)
        return CONTEST_DATA;
    if (same_mode(mode, "CW"))
        return CONTEST_CW;
    for (unsigned i = 0; i < sizeof phone / sizeof phone[0]; i++)
        if (same_mode(mode, phone[i]))
            return CONTEST_PHONE;
    return CONTEST_DATA;
}

const char *contest_radio_mode(int radio_mode)
{
    switch (radio_mode) {
    case RADIO_LSB: case RADIO_USB: return "SSB";
    case RADIO_CW: case RADIO_CWR:  return "CW";
    case RADIO_RTTY: case RADIO_RTTYR: return "RTTY";
    case RADIO_AM:                  return "AM";
    case RADIO_FM: case RADIO_WFM:  return "FM";
    case RADIO_DV:                  return "DSTAR";
    case RADIO_DMR:                 return "DMR";
    case RADIO_YSF:                 return "C4FM";
    case RADIO_M17:                 return "M17";
    default:                        return "";
    }
}

const char *contest_mode_pick(int i)
{
    static const char *const m[CONTEST_MODES] = { "", "FT8", "FT4", "RTTY", "PSK31" };

    return i > 0 && i < CONTEST_MODES ? m[i] : "";
}

/* crates/contest/src/lib.rs seconds(): days from 2000-03-01, the year
 * counted from March so that the leap day is last */
uint32_t contest_seconds(uint32_t date, uint32_t time)
{
    uint32_t y = date / 10000, m = date / 100 % 100, d = date % 100, yy, mm, days, base;

    if (y < 2000 || m < 1 || m > 12 || d == 0)
        return 0;
    yy = m <= 2 ? y - 1 : y;
    mm = m <= 2 ? m + 9 : m - 3;
#define ERA(v) (365 * (v) + (v) / 4 - (v) / 100 + (v) / 400)
    days = ERA(yy) + (153 * mm + 2) / 5 + d - 1;
    base = ERA(1999u) + (153 * 10 + 2) / 5;
#undef ERA
    if (days < base)
        return 0;
    return (days - base) * 86400u + (time / 10000) * 3600 + (time / 100 % 100) * 60 + time % 100;
}

/* ------------------------------------------------------------ the book */

void contest_book_clear(struct contest_book *b)
{
    memset(b, 0, sizeof *b);
    b->set.preset = CONTEST_FD;
    b->set.power = CONTEST_PWR_QRP_NATURAL;
}

void contest_bonus_set(struct contest_book *b, int kind, uint32_t count)
{
    if (kind < 0 || kind >= CONTEST_BONUS_N)
        return;
    b->bonus[kind] = count > 0xFFFF ? 0xFFFF : (uint16_t)count;
}

int contest_bonus_get(const struct contest_book *b, int kind, uint32_t *count)
{
    if (kind < 0 || kind >= CONTEST_BONUS_N)
        return 0;
    if (count)
        *count = b->bonus[kind];
    return b->bonus[kind] > 0;
}

/* the bonus codes, in kind order (shackbox_contest.h sbx_fd_bonus); the
 * counted ones (a number follows) are marked in bonus_counted */
static const char *const bonus_code[CONTEST_BONUS_N] = {
    "EMERG", "MEDIA", "PUBLIC", "INFO", "MSGSM", "MSGS", "SAT", "ALTPWR",
    "BULLETIN", "EDU", "ELECTED", "AGENCY", "GOTA", "COACH", "WEB", "YOUTH",
    "SOCIAL", "SAFETY", "SITE",
};

const char *contest_bonus_code(int kind)
{
    return kind >= 0 && kind < CONTEST_BONUS_N ? bonus_code[kind] : "";
}

int contest_bonus_kind(const char *code)
{
    char t[16];

    contest_norm(code, t, sizeof t);
    for (int k = 0; k < CONTEST_BONUS_N; k++)
        if (!strcmp(t, bonus_code[k]))
            return k;
    return -1;
}

int contest_bonus_counted(int kind)
{
    /* emergency transmitters, messages handled, GOTA contacts, youth */
    return kind == 0 || kind == 5 || kind == 12 || kind == 15;
}

int contest_bonus_text(const struct contest_book *b, char *out, int size)
{
    char t[24];
    int n = 0;

    if (size < 1)
        return 0;
    out[0] = 0;
    for (int k = 0; k < CONTEST_BONUS_N; k++) {
        if (!b->bonus[k])
            continue;
        if (contest_bonus_counted(k))
            format(t, sizeof t, "%s%s %u", n ? " " : "", bonus_code[k], (unsigned)b->bonus[k]);
        else
            format(t, sizeof t, "%s%s", n ? " " : "", bonus_code[k]);
        if (n + (int)strlen(t) >= size - 1)
            break;
        for (const char *p = t; *p; p++)
            out[n++] = *p;
    }
    out[n] = 0;
    return n;
}

int contest_bonus_parse(struct contest_book *b, const char *text, int *bad)
{
    char t[CONTEST_TYPED_MAX * 2 + 2];
    int n = contest_norm(text, t, sizeof t), i = 0, set = 0;

    if (bad)
        *bad = 0;
    for (int k = 0; k < CONTEST_BONUS_N; k++)
        b->bonus[k] = 0;
    while (i < n) {
        char word[16];
        int w = 0, kind;
        uint32_t count = 1;

        while (i < n && t[i] == ' ')
            i++;
        while (i < n && t[i] != ' ') {
            if (w < (int)sizeof word - 1)
                word[w++] = t[i];
            i++;
        }
        word[w] = 0;
        if (!w)
            break;
        kind = contest_bonus_kind(word);
        if (kind < 0) {
            if (bad)
                (*bad)++;
            continue;
        }
        if (contest_bonus_counted(kind)) {      /* a number must follow */
            int d = 0;

            while (i < n && t[i] == ' ')
                i++;
            count = 0;
            for (; i < n && is_digit(t[i]); i++, d++)
                if (d < 7)
                    count = count * 10 + (uint32_t)(t[i] - '0');
            if (!d) {                           /* no number: not understood */
                if (bad)
                    (*bad)++;
                continue;
            }
        }
        contest_bonus_set(b, kind, count);
        set++;
    }
    return set;
}

static int date_ok(uint32_t d)
{
    static const uint8_t days[12] = { 31, 29, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31 };
    uint32_t y = d / 10000, m = d / 100 % 100, day = d % 100;

    if (y < 1900 || y > 2099 || m < 1 || m > 12 || day < 1 || day > days[m - 1])
        return 0;
    return !(m == 2 && day == 29 && (y % 4 || (y % 100 == 0 && y % 400)));
}

int contest_qso_ok(const struct contest_qso *q)
{
    if (!contest_call_ok(q->call) || !date_ok(q->date))
        return -1;
    if (q->time >= 240000 || q->time / 100 % 100 >= 60 || q->time % 100 >= 60)
        return -1;
    return q->mode[0] ? 0 : -1;
}

int contest_book_add(struct contest_book *b, const struct contest_qso *q)
{
    if (contest_qso_ok(q))
        return -1;
    if (b->n >= CONTEST_N)
        return -2;
    b->q[b->n++] = *q;
    return 0;
}

int contest_book_remove(struct contest_book *b, int i)
{
    if (i < 0 || i >= b->n)
        return -1;
    memmove(&b->q[i], &b->q[i + 1], (unsigned)(b->n - 1 - i) * sizeof b->q[0]);
    b->n--;
    return 0;
}

int contest_book_find(const struct contest_book *b, const struct contest_qso *q)
{
    for (int i = b->n - 1; i >= 0; i--)
        if (b->q[i].date == q->date && b->q[i].time == q->time && !strcmp(b->q[i].call, q->call))
            return i;
    return -1;
}

/* the serial number at the end of our part @sent, 0 none */
static int serial_of(const char *sent)
{
    int i = 0, at, n, v = 0, last = 0;

    while ((n = word(sent, &i, &at)) > 0)
        last = at;
    for (; is_digit(sent[last]); last++)
        v = v * 10 + sent[last] - '0';
    return v;
}

int contest_next_serial(const struct contest_book *b)
{
    int s = b->n ? serial_of(b->q[b->n - 1].sent) : 0;

    return s < 99999 ? s + 1 : 99999;
}

int contest_sent(const struct contest_book *b, const char *mode, int serial, char *out, int size)
{
    const struct contest_preset *p = contest_preset(b->set.preset);
    const char *rst = contest_group(mode) == CONTEST_PHONE ? "59" : "599";
    int n;

    if (size < 1)
        return 0;
    out[0] = 0;
    if (!p)
        return 0;
    if (p->serial)
        n = format(out, size, "%s %03d", rst, serial);
    else if (!b->set.my_exch[0])
        return 0;
    else if (p->rst)
        n = format(out, size, "%s %s", rst, b->set.my_exch);
    else
        n = format(out, size, "%s", b->set.my_exch);
    if (n >= size) {
        out[0] = 0;
        return 0;
    }
    return n;
}

void contest_keyctx(const struct contest_book *b, const char *mycall, const char *call, const char *mode,
                    int serial, struct contest_keybuf *buf, struct sbx_kmem_ctx *c)
{
    const struct contest_preset *p = contest_preset(b->set.preset);
    int i = 0, at, n;

    memset(buf, 0, sizeof *buf);
    memset(c, 0, sizeof *c);
    format(buf->rst, sizeof buf->rst, "%s", contest_group(mode) == CONTEST_PHONE ? "59" : "599");
    format(buf->exch, sizeof buf->exch, "%s", b->set.my_exch);
    c->mycall = mycall && mycall[0] ? mycall : 0;
    c->call = call && call[0] ? call : 0;
    c->rst = buf->rst;
    c->serial = serial > 0 ? (uint32_t)serial : 0;
    c->exch = buf->exch[0] ? buf->exch : 0;
    if (b->set.preset == CONTEST_FD) {              /* class and section from "1B CT" */
        n = word(b->set.my_exch, &i, &at);
        if (n > 0 && n < (int)sizeof buf->cls) {
            memcpy(buf->cls, b->set.my_exch + at, (unsigned)n);
            buf->cls[n] = 0;
            c->class_ = buf->cls;
        }
        n = word(b->set.my_exch, &i, &at);
        if (n > 0 && n < (int)sizeof buf->sect) {
            memcpy(buf->sect, b->set.my_exch + at, (unsigned)n);
            buf->sect[n] = 0;
            c->section = buf->sect;
        }
    } else if (p && p->my_kind == SBX_K_GRID && b->set.my_exch[0]) {
        format(buf->grid, sizeof buf->grid, "%s", b->set.my_exch);
        c->grid = buf->grid;
    }
}

void contest_rates(const struct contest_book *b, uint32_t now, uint32_t *per10, uint32_t *per60)
{
    uint32_t n10 = 0, n60 = 0;

    for (int i = 0; i < b->n; i++) {
        uint32_t s = contest_seconds(b->q[i].date, b->q[i].time);

        if (!s || s > now)
            continue;
        if (now - s < 600)
            n10++;
        if (now - s < 3600)
            n60++;
    }
    *per10 = n10 * 6;
    *per60 = n60;
}

/* ------------------------------------------------------------ the journal */

struct out {
    char *p;
    int size, len, full;
};

static void put(struct out *o, const char *s, int n)
{
    if (o->full || o->len + n >= o->size) {
        o->full = 1;
        return;
    }
    memcpy(o->p + o->len, s, (unsigned)n);
    o->len += n;
    o->p[o->len] = 0;
}

static void puts_(struct out *o, const char *s)
{
    put(o, s, (int)strlen(s));
}

/* "*HH\r\n" after the line so far */
static int seal(struct out *o)
{
    char t[8];
    uint8_t x = 0;

    for (int i = 0; i < o->len; i++)
        x ^= (uint8_t)o->p[i];
    format(t, sizeof t, "*%02X\r\n", x);
    puts_(o, t);
    return o->full ? -1 : o->len;
}

/* a field's text: only what contest_norm keeps (no '|', '*', line ends) */
static void text_field(struct out *o, const char *s, int max)
{
    char t[CONTEST_RCVD_MAX + CONTEST_SENT_MAX + 2];

    contest_norm(s, t, max + 1 < (int)sizeof t ? max + 1 : (int)sizeof t);
    put(o, "|", 1);
    puts_(o, t);
}

int contest_line_setup(char *out, int size, const struct contest_setup *s)
{
    struct out o = { out, size, 0, 0 };
    const struct contest_preset *p = contest_preset(s->preset);
    char t[8];

    if (size < 1 || !p)
        return -1;
    out[0] = 0;
    put(&o, "S|", 2);
    puts_(&o, p->code);
    text_field(&o, s->my_call, CONTEST_CALL_MAX);
    text_field(&o, s->my_exch, CONTEST_SENT_MAX);
    format(t, sizeof t, "|%d", s->power >= 0 && s->power < CONTEST_PWRS ? s->power : 0);
    puts_(&o, t);
    return seal(&o);
}

int contest_line_qso(char *out, int size, const struct contest_qso *q)
{
    struct out o = { out, size, 0, 0 };
    char t[40];

    if (size < 1 || contest_qso_ok(q))
        return -1;
    out[0] = 0;
    format(t, sizeof t, "Q|%08u|%06u|%u", (unsigned)q->date, (unsigned)q->time, (unsigned)q->hz);
    puts_(&o, t);
    text_field(&o, q->mode, CONTEST_MODE_MAX);
    text_field(&o, q->call, CONTEST_CALL_MAX);
    text_field(&o, q->sent, CONTEST_SENT_MAX);
    text_field(&o, q->rcvd, CONTEST_RCVD_MAX);
    return seal(&o);
}

int contest_line_del(char *out, int size, const struct contest_qso *q)
{
    struct out o = { out, size, 0, 0 };
    char t[40];

    if (size < 1 || contest_qso_ok(q))
        return -1;
    out[0] = 0;
    format(t, sizeof t, "X|%08u|%06u", (unsigned)q->date, (unsigned)q->time);
    puts_(&o, t);
    text_field(&o, q->call, CONTEST_CALL_MAX);
    return seal(&o);
}

int contest_line_bonus(char *out, int size, int kind, uint32_t count)
{
    struct out o = { out, size, 0, 0 };
    char t[40];

    if (size < 1 || kind < 0 || kind >= CONTEST_BONUS_N)
        return -1;
    out[0] = 0;
    format(t, sizeof t, "B|%d|%u", kind, (unsigned)count);
    puts_(&o, t);
    return seal(&o);
}

static int hex(int c)
{
    if (is_digit(c))
        return c - '0';
    if (c >= 'A' && c <= 'F')
        return c - 'A' + 10;
    return -1;
}

/* field @k of @line (@n bytes, the checksum off) into @out (@size): 0, -1
 * if there is no such field or it does not fit */
static int field_at(const char *line, int n, int k, char *out, int size)
{
    int i = 0, len = 0;

    for (; k > 0 && i < n; i++)
        if (line[i] == '|')
            k--;
    if (k)
        return -1;
    for (; i < n && line[i] != '|'; i++) {
        if (len >= size - 1)
            return -1;
        out[len++] = line[i];
    }
    out[len] = 0;
    return 0;
}

static int fields_in(const char *line, int n)
{
    int k = 1;

    for (int i = 0; i < n; i++)
        k += line[i] == '|';
    return k;
}

/* a whole number of up to 9 digits: 0 and *@v, -1 not one */
static int number(const char *s, uint32_t *v)
{
    int n = 0;

    *v = 0;
    for (; is_digit(s[n]); n++) {
        if (n >= 9)
            return -1;
        *v = *v * 10 + (uint32_t)(s[n] - '0');
    }
    return n && !s[n] ? 0 : -1;
}

/* a field as written: what contest_norm leaves of it */
static int clean(const char *s)
{
    char t[CONTEST_LINE_MAX];

    contest_norm(s, t, sizeof t);
    return !strcmp(s, t);
}

int contest_apply(struct contest_book *b, const char *line, int n)
{
    char f[CONTEST_LINE_MAX];
    uint8_t x = 0;
    int body, h1, h2;

    while (n > 0 && (line[n - 1] == '\r' || line[n - 1] == '\n'))
        n--;
    if (n < 4 || n >= CONTEST_LINE_MAX || line[n - 3] != '*')
        return -1;
    body = n - 3;
    for (int i = 0; i < body; i++) {
        if ((uint8_t)line[i] < 32 || (uint8_t)line[i] > 126)
            return -1;
        x ^= (uint8_t)line[i];
    }
    h1 = hex(line[n - 2]);
    h2 = hex(line[n - 1]);
    if (h1 < 0 || h2 < 0 || (h1 << 4 | h2) != x)
        return -1;
    if (body < 2 || line[1] != '|')
        return -1;
    switch (line[0]) {
    case 'S': {
        struct contest_setup s;
        uint32_t pw;
        int p;

        memset(&s, 0, sizeof s);
        if (fields_in(line, body) != 5 || field_at(line, body, 1, f, 3) || (p = contest_preset_of(f)) < 0)
            return -1;
        if (field_at(line, body, 2, s.my_call, sizeof s.my_call) || field_at(line, body, 3, s.my_exch, sizeof s.my_exch) ||
            field_at(line, body, 4, f, sizeof f) || number(f, &pw) || pw >= CONTEST_PWRS)
            return -1;
        if (!clean(s.my_call) || !clean(s.my_exch))
            return -1;
        s.preset = p;
        s.power = (int)pw;
        b->set = s;
        return CONTEST_L_SETUP;
    }
    case 'Q': {
        struct contest_qso q;

        memset(&q, 0, sizeof q);
        if (fields_in(line, body) != 8)
            return -1;
        if (field_at(line, body, 1, f, sizeof f) || number(f, &q.date) ||
            field_at(line, body, 2, f, sizeof f) || number(f, &q.time) ||
            field_at(line, body, 3, f, sizeof f) || number(f, &q.hz) ||
            field_at(line, body, 4, q.mode, sizeof q.mode) || field_at(line, body, 5, q.call, sizeof q.call) ||
            field_at(line, body, 6, q.sent, sizeof q.sent) || field_at(line, body, 7, q.rcvd, sizeof q.rcvd))
            return -1;
        if (!clean(q.mode) || !clean(q.call) || !clean(q.sent) || !clean(q.rcvd) || contest_qso_ok(&q))
            return -1;
        /* the same contact as the last, to the second: a line written
         * again after a card said the write failed though it was done */
        if (b->n && !memcmp(&b->q[b->n - 1], &q, sizeof q))
            return CONTEST_L_QSO;
        return contest_book_add(b, &q) ? -2 : CONTEST_L_QSO;
    }
    case 'X': {
        struct contest_qso q;

        memset(&q, 0, sizeof q);
        if (fields_in(line, body) != 4)
            return -1;
        if (field_at(line, body, 1, f, sizeof f) || number(f, &q.date) ||
            field_at(line, body, 2, f, sizeof f) || number(f, &q.time) ||
            field_at(line, body, 3, q.call, sizeof q.call))
            return -1;
        return contest_book_remove(b, contest_book_find(b, &q)) ? -3 : CONTEST_L_DEL;
    }
    case 'B': {
        uint32_t kind, count;

        if (fields_in(line, body) != 3)
            return -1;
        if (field_at(line, body, 1, f, sizeof f) || number(f, &kind) || kind >= CONTEST_BONUS_N ||
            field_at(line, body, 2, f, sizeof f) || number(f, &count) || count > 0xFFFF)
            return -1;
        contest_bonus_set(b, (int)kind, count);
        return CONTEST_L_BONUS;
    }
    default:
        return -1;
    }
}

void contest_load(struct contest_book *b, const char *s, int n, struct contest_load *r)
{
    int i = 0;

    contest_book_clear(b);
    memset(r, 0, sizeof *r);
    while (i < n) {
        int start = i, end;

        while (i < n && s[i] != '\n')
            i++;
        end = i;
        if (i >= n) {                   /* no line end: cut short */
            int blank = 1;

            for (int k = start; k < end; k++)
                blank &= s[k] == '\r' || s[k] == ' ' || s[k] == 0;
            r->cut = !blank;
            break;
        }
        i++;                            /* the '\n' */
        if (end > start && s[end - 1] == '\r')
            end--;
        if (end == start)
            continue;                   /* a blank line: the line end put after a cut one */
        if (contest_apply(b, s + start, end - start) > 0)
            r->lines++;
        else
            r->bad++;
    }
}

/* ------------------------------------------------------------ ADIF */

static void adif_field(struct out *o, const char *name, const char *value)
{
    char h[32];
    int n = (int)strlen(value);

    if (!n)
        return;
    format(h, sizeof h, "<%s:%d>", name, n);
    puts_(o, h);
    put(o, value, n);
    put(o, " ", 1);
}

int contest_adif_header(char *out, int size)
{
    struct out o = { out, size, 0, 0 };

    if (size < 1)
        return -1;
    out[0] = 0;
    puts_(&o, "ShackBox contest log\r\n");
    adif_field(&o, "ADIF_VER", "3.1.4");
    adif_field(&o, "PROGRAMID", "ShackBox");
    puts_(&o, "<EOH>\r\n");
    return o.full ? -1 : o.len;
}

/* the ADIF MODE and SUBMODE for our mode name */
static void adif_mode(const char *mode, const char **m, const char **sub)
{
    *sub = "";
    *m = mode;
    if (same_mode(mode, "FT4")) {
        *m = "MFSK";
        *sub = "FT4";
    } else if (same_mode(mode, "PSK31")) {
        *m = "PSK";
        *sub = "PSK31";
    } else if (same_mode(mode, "DSTAR") || same_mode(mode, "DMR") || same_mode(mode, "C4FM") ||
               same_mode(mode, "M17")) {
        *m = "DIGITALVOICE";            /* ADIF 3.1.x: these are its submodes */
        *sub = mode;
    }
}

/* the ADIF field for an exchange field of kind @kind, "" none */
static const char *adif_kind(int kind)
{
    switch (kind) {
    case SBX_K_RST:     return "RST_RCVD";
    case SBX_K_SERIAL:  return "SRX";
    case SBX_K_CLASS:   return "CLASS";
    case SBX_K_SECTION: return "ARRL_SECT";
    case SBX_K_STATE:   return "STATE";
    case SBX_K_ZONE:    return "CQZ";
    case SBX_K_GRID:    return "GRIDSQUARE";
    case SBX_K_NAME:    return "NAME";
    case SBX_K_POWER:   return "RX_PWR";
    default:            return "";
    }
}

int contest_adif_record(char *out, int size, const struct contest_book *b, int i, const char *my_call)
{
    struct out o = { out, size, 0, 0 };
    const struct contest_preset *p = contest_preset(b->set.preset);
    const struct contest_qso *q;
    char t[CONTEST_RCVD_MAX + 1];
    const char *m, *sub;
    int k = 0, w, at, n;

    if (size < 1 || i < 0 || i >= b->n || !p)
        return -1;
    q = &b->q[i];
    out[0] = 0;
    adif_field(&o, "CALL", q->call);
    format(t, sizeof t, "%08u", (unsigned)q->date);
    adif_field(&o, "QSO_DATE", t);
    format(t, sizeof t, "%06u", (unsigned)q->time);
    adif_field(&o, "TIME_ON", t);
    adif_field(&o, "BAND", pota_band(q->hz));
    if (q->hz) {
        format(t, sizeof t, "%u.%06u", (unsigned)(q->hz / 1000000), (unsigned)(q->hz % 1000000));
        adif_field(&o, "FREQ", t);
    }
    adif_mode(q->mode, &m, &sub);
    adif_field(&o, "MODE", m);
    adif_field(&o, "SUBMODE", sub);
    /* ADIF's contest identifier for Field Day; the others as named */
    adif_field(&o, "CONTEST_ID", b->set.preset == CONTEST_FD ? "ARRL-FIELD-DAY" : p->rules.name);
    adif_field(&o, "STX_STRING", q->sent);
    adif_field(&o, "SRX_STRING", q->rcvd);
    /* the received fields one by one, where they have the right form */
    if (contest_exch_check(p, q->rcvd, 0) == CONTEST_EX_OK)
        for (w = 0; (n = word(q->rcvd, &w, &at)) > 0 && k < p->rules.fields; k++) {
            memcpy(t, q->rcvd + at, (unsigned)n);
            t[n] = 0;
            adif_field(&o, adif_kind(p->rules.kinds[k]), t);
        }
    /* ours: the RST and the serial number */
    w = 0;
    if (p->rst && (n = word(q->sent, &w, &at)) > 0 && n < (int)sizeof t) {
        memcpy(t, q->sent + at, (unsigned)n);
        t[n] = 0;
        adif_field(&o, "RST_SENT", t);
    }
    if (p->serial && serial_of(q->sent)) {
        format(t, sizeof t, "%d", serial_of(q->sent));
        adif_field(&o, "STX", t);
    }
    adif_field(&o, "STATION_CALLSIGN", my_call ? my_call : "");
    puts_(&o, "<EOR>\r\n");
    return o.full ? -1 : o.len;
}

/* ------------------------------------------------------------ names */

int contest_export_name(char *out, int size, const struct contest_book *b, const char *ext)
{
    const struct contest_preset *p = contest_preset(b->set.preset);
    uint32_t d;

    if (!b->n || !p || size < 13 || !ext || strlen(ext) != 3)
        return -1;
    d = b->q[0].date % 1000000;         /* yymmdd */
    format(out, size, "%s%06u.%s", p->code, (unsigned)d, ext);
    return 0;
}

int contest_old_name(char *out, int size, int k)
{
    if (k < 1 || k > 9999 || size < 13)
        return -1;
    format(out, size, "CONT%04d.TXT", k);
    return 0;
}
