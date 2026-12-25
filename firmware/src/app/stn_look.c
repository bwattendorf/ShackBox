/* One station's facts, gathered by one rule: see stn_look.h */
#include "lib.h"
#include "maiden.h"
#include "prefix.h"
#include "stn_look.h"

#define PI_Q30 3373259426LL             /* pi x 2^30 */

/* -------------------------------------------------------------- calls */

static int up(int c)
{
    return c >= 'a' && c <= 'z' ? c - 32 : c;
}

static int is_digit(int c)
{
    return c >= '0' && c <= '9';
}

static int is_letter(int c)
{
    return c >= 'A' && c <= 'Z';
}

/* text into @out (@size, its NUL in), cut between characters, never in
 * the middle of a UTF-8 one */
static void put(char *out, int size, const char *s)
{
    int n = 0;

    while (n < size - 1 && s[n]) {
        out[n] = s[n];
        n++;
    }
    if (s[n])
        while (n > 0 && ((unsigned char)s[n] & 0xC0) == 0x80)
            n--;
    while (n > 0 && out[n - 1] == ' ')
        n--;
    out[n] = 0;
}

int stn_norm(const char *in, char *out)
{
    int n = 0, letter = 0, digit = 0;

    out[0] = 0;
    if (!in)
        return -1;
    while (*in == ' ' || *in == '<')
        in++;
    for (; *in && *in != ' ' && *in != '>' && *in != '-' && *in != '*'; in++) {
        int c = up((unsigned char)*in);

        if (n >= STN_CALL - 1 || (!is_letter(c) && !is_digit(c) && c != '/')) {
            out[0] = 0;
            return -1;
        }
        letter |= is_letter(c);
        digit |= is_digit(c);
        out[n++] = (char)c;
    }
    while (n > 0 && out[n - 1] == '/')
        n--;
    out[n] = 0;
    if (n < 3 || !letter || !digit || out[0] == '/') {
        out[0] = 0;
        return -1;
    }
    return 0;
}

void stn_base(const char *call, char *out)
{
    int best = 0, best_n = 0;

    for (int i = 0; call[i];) {
        int n = 0, letter = 0, digit = 0;

        for (; call[i + n] && call[i + n] != '/'; n++) {
            letter |= is_letter(call[i + n]);
            digit |= is_digit(call[i + n]);
        }
        if (letter && digit && n > best_n) {
            best = i;
            best_n = n;
        }
        i += n + (call[i + n] == '/');
    }
    if (best_n < 3) {                   /* no part is a call by itself: the whole */
        best = 0;
        best_n = (int)strlen(call);
    }
    if (best_n > STN_CALL - 1)
        best_n = STN_CALL - 1;
    memcpy(out, call + best, (unsigned)best_n);
    out[best_n] = 0;
}

int stn_same(const char *a, const char *b)
{
    char ca[STN_CALL], cb[STN_CALL], ba[STN_CALL], bb[STN_CALL];

    if (stn_norm(a, ca) || stn_norm(b, cb))
        return 0;
    stn_base(ca, ba);
    stn_base(cb, bb);
    return !strcmp(ba, bb);
}

/* the word [@p, @p + @n) of a decoded message as a call: a letter and a
 * digit, its home call ending in a letter; a locator, a report and "RR73"
 * are not */
static int word_call(const char *p, int n, char *out)
{
    char w[STN_CALL], base[STN_CALL];
    int k;

    if (n < 1 || n >= STN_CALL + 2)
        return 0;
    if (n > 0 && *p == '<')
        p++, n--;
    while (n > 0 && (p[n - 1] == '>' || p[n - 1] == ':' || p[n - 1] == ',' || p[n - 1] == '.'))
        n--;
    if (n < 3 || n >= STN_CALL)
        return 0;
    memcpy(w, p, (unsigned)n);
    w[n] = 0;
    if (stn_norm(w, out))
        return 0;
    stn_base(out, base);
    k = (int)strlen(base);
    if (is_letter(base[k - 1]))
        return 1;
    out[0] = 0;
    return 0;
}

int stn_in_text(const char *text, char *out)
{
    char c[STN_CALL];
    int found = 0, prev = 0;

    out[0] = 0;
    for (const char *p = text; *p;) {
        int n = 0, call;

        while (*p == ' ')
            p++;
        while (p[n] && p[n] != ' ')
            n++;
        if (!n)
            break;
        call = word_call(p, n, c);
        if (call && p[n - 1] == ':') {  /* "W1ABC: ...": who says it */
            memcpy(out, c, sizeof c);
            return 0;
        }
        if (call && (!found || (found == 1 && prev))) {     /* "K1ABC W1ABC ...": the second sends */
            memcpy(out, c, sizeof c);
            found++;
        }
        prev = call;
        p += n;
    }
    return found ? 0 : -1;
}

#define AT_NEAR 4                       /* characters a finger may be off by */

int stn_at_text(const char *text, int at, char *out)
{
    char c[STN_CALL];
    int len = (int)strlen(text), lo, best = AT_NEAR + 1;

    out[0] = 0;
    if (at < 0 || at > len)
        return -1;
    for (lo = at; lo > 0 && at - lo < STN_CALL + AT_NEAR && text[lo - 1] != '\n'; lo--)
        ;
    while (lo > 0 && text[lo - 1] != '\n' && text[lo - 1] != ' ')
        lo--;                           /* a whole word, not the end of one */
    for (int i = lo; i < len && text[i] != '\n' && i <= at + AT_NEAR; ) {
        int n = 0, d;

        while (text[i + n] && text[i + n] != ' ' && text[i + n] != '\n')
            n++;
        d = at < i ? i - at : at >= i + n ? at - (i + n - 1) : 0;
        if (n && d < best && word_call(text + i, n, c)) {
            best = d;
            memcpy(out, c, sizeof c);
        }
        i += n + (text[i + n] == ' ');
    }
    return best <= AT_NEAR ? 0 : -1;
}

/* ---------------------------------------------------------- the order */

/* a source's rank for a name (a place's city and state, the IDs): lower
 * is better, 0 it has none */
static int name_rank(int src)
{
    switch (src) {
    case STN_S_CONTACT: return 1;
    case STN_S_PEOPLE:  return 2;
    case STN_S_IDS:     return 3;
    case STN_S_ONLINE:  return 4;
    case STN_S_PREFIX:  return 5;       /* the country only */
    default:            return 0;
    }
}

static int pos_rank(int src)
{
    switch (src) {
    case STN_S_SENT:     return 1;
    case STN_S_STATIONS: return 2;
    case STN_S_ONLINE:   return 3;
    case STN_S_PREFIX:   return 4;
    default:             return 0;
    }
}

/* 1: @f says it better than @was; between two online answers the newer */
static int better(struct stn_from f, struct stn_from was, int (*rank)(int))
{
    int a = rank(f.src), b = rank(was.src);

    if (!a)
        return 0;
    return !b || a < b || (a == b && f.src == STN_S_ONLINE && f.at > was.at);
}

void stn_name(struct stn_info *i, struct stn_from f, const char *name)
{
    if (!name || !name[0] || f.src == STN_S_PREFIX || !better(f, i->name_from, name_rank))
        return;
    put(i->name, sizeof i->name, name);
    i->name_from = f;
}

void stn_place(struct stn_info *i, struct stn_from f, const char *city, const char *state, const char *country)
{
    if (((city && city[0]) || (state && state[0])) && f.src != STN_S_PREFIX && better(f, i->place_from, name_rank)) {
        put(i->city, sizeof i->city, city ? city : "");
        put(i->state, sizeof i->state, state ? state : "");
        i->place_from = f;
    }
    if (country && country[0] && better(f, i->country_from, name_rank)) {
        put(i->country, sizeof i->country, country);
        i->country_from = f;
    }
}

void stn_grid(int32_t lat_e6, int32_t lon_e6, char out[9])
{
    uint32_t lon, lat;

    if (lat_e6 < -90000000 || lat_e6 > 90000000 || lon_e6 < -180000000 || lon_e6 > 180000000) {
        out[0] = 0;
        return;
    }
    lon = (uint32_t)(lon_e6 + 180000000);
    lat = (uint32_t)(lat_e6 + 90000000);
    if (lon >= 360000000)               /* the date line and the pole: the last square */
        lon = 359999999;
    if (lat >= 180000000)
        lat = 179999999;
    out[0] = (char)('A' + lon / 20000000);
    out[1] = (char)('A' + lat / 10000000);
    out[2] = (char)('0' + lon % 20000000 / 2000000);
    out[3] = (char)('0' + lat % 10000000 / 1000000);
    out[4] = (char)('a' + lon % 2000000 * 12 / 1000000);
    out[5] = (char)('a' + lat % 1000000 * 24 / 1000000);
    out[6] = 0;
}

void stn_pos(struct stn_info *i, struct stn_from f, int32_t lat_e6, int32_t lon_e6, int of_home)
{
    if (lat_e6 < -90000000 || lat_e6 > 90000000 || lon_e6 < -180000000 || lon_e6 > 180000000)
        return;
    if (of_home && i->away)
        return;                         /* its home, and the call says it is not there */
    if (!better(f, i->pos_from, pos_rank))
        return;
    i->has_pos = 1;
    i->lat_e6 = lat_e6;
    i->lon_e6 = lon_e6;
    i->pos_from = f;
    i->approx = f.src == STN_S_PREFIX;
    i->home = of_home && i->portable;
    stn_grid(lat_e6, lon_e6, i->grid);
    if (i->approx)
        i->grid[0] = 0;                 /* a country's middle has no locator worth saying */
}

void stn_ids(struct stn_info *i, struct stn_from f, const uint32_t dmr[2], int n_dmr, uint32_t nxdn, uint32_t p25)
{
    if (!better(f, i->id_from, name_rank) || (!(dmr && dmr[0]) && !nxdn && !p25))
        return;
    i->dmr[0] = dmr ? dmr[0] : 0;
    i->dmr[1] = dmr && n_dmr > 1 ? dmr[1] : 0;
    i->n_dmr = (uint8_t)(i->dmr[0] ? n_dmr < 1 ? 1 : n_dmr > 255 ? 255 : n_dmr : 0);
    i->nxdn = nxdn;
    i->p25 = p25;
    i->id_from = f;
}

/* the prefix's own word on @i's call */
static void from_prefix(struct stn_info *i)
{
    struct stn_from f = { 0, STN_S_PREFIX, 0 };
    int32_t lat, lon;

    if (!i->call[0])
        return;
    stn_place(i, f, 0, 0, prefix_country(i->call));
    if (!prefix_pos(i->call, &lat, &lon))
        stn_pos(i, f, lat, lon, 0);
}

void stn_set_call(struct stn_info *i, const char *call)
{
    char c[STN_CALL];
    int32_t a[2], b[2];

    if (i->call[0] || stn_norm(call, c))
        return;
    memcpy(i->call, c, sizeof c);
    stn_base(c, i->base);
    i->portable = strcmp(i->call, i->base) != 0;
    /* another prefix or call area than its own: not at home */
    if (i->portable && !prefix_pos(i->call, &a[0], &a[1]))
        i->away = prefix_pos(i->base, &b[0], &b[1]) || a[0] != b[0] || a[1] != b[1];
    from_prefix(i);
}

void stn_begin(struct stn_info *i, const struct stn_q *q)
{
    struct stn_from sent = { q->sent_at, STN_S_SENT, 0 };
    int32_t lat, lon;

    memset(i, 0, sizeof *i);
    stn_set_call(i, q->call);
    if (q->has_pos) {
        stn_pos(i, sent, q->lat_e6, q->lon_e6, 0);
    } else if (q->grid[0] && !maiden_pos(q->grid, &lat, &lon)) {
        stn_pos(i, sent, lat, lon, 0);
        put(i->grid, sizeof i->grid, q->grid);      /* as it was sent: 4 characters stay 4 */
    }
    if (q->id) {                        /* the ID it called with is its own word */
        if (q->id_kind == STN_ID_DMR)
            i->dmr[0] = q->id, i->n_dmr = 1;
        else if (q->id_kind == STN_ID_NXDN)
            i->nxdn = q->id;
        else if (q->id_kind == STN_ID_P25)
            i->p25 = q->id;
        i->id_from = sent;
    }
}

/* micro-degrees to radians x 2^30 */
static int64_t rad(int64_t udeg)
{
    return udeg * PI_Q30 / 180000000;
}

int stn_path(const struct stn_info *i, int32_t lat_e6, int32_t lon_e6, uint32_t *km, int *deg)
{
    int64_t s1, c1, s2, c2, sd, cd, x, y, a;
    int32_t dl;

    if (!i->has_pos)
        return -1;
    *km = maiden_geo_km(lat_e6, lon_e6, i->lat_e6, i->lon_e6);
    dl = i->lon_e6 / 2 - lon_e6 / 2;    /* halves: no overflow; -180..180 degrees whole */
    if (dl > 90000000)
        dl -= 180000000;
    if (dl < -90000000)
        dl += 180000000;
    maiden_sin_cos(rad(lat_e6), &s1, &c1);
    maiden_sin_cos(rad(i->lat_e6), &s2, &c2);
    maiden_sin_cos(rad((int64_t)dl * 2), &sd, &cd);
    y = sd * c2 >> 30;
    x = (c1 * s2 >> 30) - ((s1 * c2 >> 30) * cd >> 30);
    if (!x && !y) {
        *deg = 0;                       /* the same place */
        return 0;
    }
    a = x >= 0 ? maiden_to_axis(x, y, 0) : maiden_to_axis(-x, -y, 0) + PI_Q30;
    if (a < 0)
        a += 2 * PI_Q30;
    *deg = (int)((a * 180 * 2 + PI_Q30) / (PI_Q30 * 2) % 360);     /* to the nearest */
    return 0;
}

/* --------------------------------------------------------------- logs */

enum { A_TEXT, A_TAG, A_DATA };         /* struct stn_log.state for ADIF */
enum { F_OTHER, F_CALL, F_DATE, F_TIME, F_BAND, F_MODE, F_SUB, F_FREQ };

static int same_word(const char *a, const char *b)
{
    while (*a && up((unsigned char)*a) == up((unsigned char)*b))
        a++, b++;
    return up((unsigned char)*a) == up((unsigned char)*b);
}

static uint32_t number(const char *s, int n)
{
    uint32_t v = 0;

    for (int k = 0; k < n && is_digit(s[k]) && v < 400000000u; k++)
        v = v * 10 + (uint32_t)(s[k] - '0');
    return v;
}

/* the ADIF name of @khz's band, "" outside the amateur ones */
static const char *band_of(uint32_t khz)
{
    static const struct { char name[6]; uint32_t lo, hi; } b[] = {
        { "2190m", 135, 138 }, { "630m", 472, 479 }, { "160m", 1800, 2000 }, { "80m", 3500, 4000 },
        { "60m", 5060, 5450 }, { "40m", 7000, 7300 }, { "30m", 10100, 10150 }, { "20m", 14000, 14350 },
        { "17m", 18068, 18168 }, { "15m", 21000, 21450 }, { "12m", 24890, 24990 }, { "10m", 28000, 29700 },
        { "6m", 50000, 54000 }, { "2m", 144000, 148000 }, { "1.25m", 222000, 225000 }, { "70cm", 420000, 450000 },
    };

    for (unsigned k = 0; k < sizeof b / sizeof b[0]; k++)
        if (khz >= b[k].lo && khz <= b[k].hi)
            return b[k].name;
    return "";
}

static int later(const struct stn_qso *a, const struct stn_qso *b)
{
    return a->date > b->date || (a->date == b->date && a->time > b->time);
}

/* the contact in @l->q counted, if it is the station's and not one already
 * counted from another file */
static void contact(struct stn_log *l)
{
    struct stn_qso *q = &l->q;
    uint32_t mark;

    if (!q->call[0] || !stn_same(q->call, l->base))
        return;
    mark = (q->date % 1000000) * 2400 + q->time / 100 + 1;      /* the minute: files round the seconds */
    for (int k = 0; k < l->n_seen; k++)
        if (l->seen[k] == mark) {
            if (q->removed && l->p->n) {
                l->p->n--;
                l->seen[k] = 0;
                if (l->p->last.date == q->date && l->p->last.time / 100 == q->time / 100)
                    memset(&l->p->last, 0, sizeof l->p->last);
            }
            return;
        }
    if (q->removed)
        return;
    if (l->n_seen < STN_SEEN)
        l->seen[l->n_seen++] = mark;
    if (l->p->n < 0xFFFF)
        l->p->n++;
    if (!l->p->last.date || later(q, &l->p->last))
        l->p->last = *q;
}

/* an ADIF field's name and length, "CALL:5" or "CALL:5:S", in l->buf */
static void tag(struct stn_log *l)
{
    static const struct { char name[10]; uint8_t f; } names[] = {
        { "CALL", F_CALL }, { "QSO_DATE", F_DATE }, { "TIME_ON", F_TIME }, { "BAND", F_BAND },
        { "MODE", F_MODE }, { "SUBMODE", F_SUB }, { "FREQ", F_FREQ },
    };
    char *colon = 0;

    l->buf[l->n] = 0;
    for (int k = 0; k < l->n && !colon; k++)
        if (l->buf[k] == ':')
            colon = &l->buf[k];
    l->state = A_TEXT;
    l->field = F_OTHER;
    l->left = 0;
    if (!colon) {
        if (same_word(l->buf, "EOR") || same_word(l->buf, "EOH")) {
            if (same_word(l->buf, "EOR")) {
                if (l->sub[0])
                    put(l->q.mode, sizeof l->q.mode, l->sub);
                if (!l->q.band[0])
                    put(l->q.band, sizeof l->q.band, band_of(l->khz));
                contact(l);
            }
            memset(&l->q, 0, sizeof l->q);
            l->q.log = l->log;
            l->sub[0] = 0;
            l->khz = 0;
        }
        l->n = 0;
        return;
    }
    *colon = 0;
    l->left = number(colon + 1, 9);
    for (unsigned k = 0; k < sizeof names / sizeof names[0]; k++)
        if (same_word(l->buf, names[k].name))
            l->field = names[k].f;
    l->n = 0;
    if (l->left)
        l->state = A_DATA;
}

/* a field's text whole in l->buf (cut to its room) */
static void data(struct stn_log *l)
{
    const char *t = l->buf;

    l->buf[l->n] = 0;
    switch (l->field) {
    case F_CALL: put(l->q.call, sizeof l->q.call, t); break;
    case F_DATE: l->q.date = number(t, 8); break;
    case F_TIME: l->q.time = number(t, 6) * (l->n == 4 ? 100 : 1); break;
    case F_BAND: put(l->q.band, sizeof l->q.band, t); break;
    case F_MODE: put(l->q.mode, sizeof l->q.mode, t); break;
    case F_SUB:  put(l->sub, sizeof l->sub, t); break;
    case F_FREQ: {                      /* MHz "14.074": kHz */
        int k = 0, d = 3;
        uint32_t v = number(t, 6);

        while (is_digit(t[k]))
            k++;
        if (t[k] == '.')
            for (k++; d && is_digit(t[k]); k++, d--)
                v = v * 10 + (uint32_t)(t[k] - '0');
        while (d--)
            v *= 10;
        l->khz = v;
        break;
    }
    default: break;
    }
    l->n = 0;
    l->state = A_TEXT;
}

/* field @k of a contest line, up to '|' or '*': into @out */
static int part(const char *line, int k, char *out, int size)
{
    int n = 0;

    for (; k > 0; k--) {
        while (*line && *line != '|' && *line != '*')
            line++;
        if (*line != '|')
            return -1;
        line++;
    }
    for (; *line && *line != '|' && *line != '*'; line++)
        if (n < size - 1)
            out[n++] = *line;
    out[n] = 0;
    return n;
}

/* a line of CONTEST.TXT (contest.h): a contact "Q|date|time|hz|mode|call|...",
 * one taken out "X|date|time|call", both ending in "*" and a checksum */
static void contest_line(struct stn_log *l)
{
    char t[16];
    int star = 0;

    l->buf[l->n] = 0;
    for (int k = 0; k < l->n; k++)
        star |= l->buf[k] == '*';
    if (star && !l->over && (l->buf[0] == 'Q' || l->buf[0] == 'X') && l->buf[1] == '|') {
        memset(&l->q, 0, sizeof l->q);
        l->q.log = STN_L_CONTEST;
        l->q.removed = l->buf[0] == 'X';
        if (part(l->buf, 1, t, sizeof t) == 8)
            l->q.date = number(t, 8);
        if (part(l->buf, 2, t, sizeof t) == 6)
            l->q.time = number(t, 6);
        if (l->q.removed) {
            part(l->buf, 3, l->q.call, sizeof l->q.call);
        } else {
            if (part(l->buf, 3, t, sizeof t) > 0)
                put(l->q.band, sizeof l->q.band, band_of(number(t, 9) / 1000));
            part(l->buf, 4, l->q.mode, sizeof l->q.mode);
            part(l->buf, 5, l->q.call, sizeof l->q.call);
        }
        if (l->q.date)
            contact(l);
    }
    l->n = 0;
    l->over = 0;
}

void stn_log_start(struct stn_log *l, const char *base, struct stn_past *p)
{
    memset(l, 0, sizeof *l);
    memset(p, 0, sizeof *p);
    put(l->base, sizeof l->base, base);
    l->p = p;
}

void stn_log_file(struct stn_log *l, int log)
{
    l->log = (uint8_t)log;
    l->state = A_TEXT;
    l->n = l->over = 0;
    l->left = 0;
    l->khz = 0;
    l->sub[0] = 0;
    memset(&l->q, 0, sizeof l->q);
    l->q.log = (uint8_t)log;
}

void stn_log_feed(struct stn_log *l, const char *text, int n)
{
    for (int k = 0; k < n; k++) {
        char c = text[k];

        if (l->log == STN_L_CONTEST) {
            if (c == '\n' || c == '\r')
                contest_line(l);
            else if (l->n < (int)sizeof l->buf - 1)
                l->buf[l->n++] = c;
            else
                l->over = 1;            /* too long to be one of ours */
            continue;
        }
        switch (l->state) {
        case A_TEXT:
            if (c == '<') {
                l->state = A_TAG;
                l->n = 0;
            }
            break;
        case A_TAG:
            if (c == '>')
                tag(l);
            else if (l->n < 40)
                l->buf[l->n++] = c;
            else
                l->state = A_TEXT;      /* not a field */
            break;
        default:                        /* a field's text: @left more */
            if (l->n < 40)
                l->buf[l->n++] = c;
            if (!--l->left)
                data(l);
            break;
        }
    }
}

void stn_log_end(struct stn_log *l)
{
    if (l->log == STN_L_CONTEST && l->n)
        contest_line(l);
}
