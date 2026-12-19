/* The catalog reply's forgiving reader: see wl_cat.h */
#include "lib.h"
#include "wl_cat.h"

static char up(char c)
{
    return c >= 'a' && c <= 'z' ? (char)(c - 32) : c;
}

static int is_digit(char c)
{
    return c >= '0' && c <= '9';
}

static int is_alpha(char c)
{
    c = up(c);
    return c >= 'A' && c <= 'Z';
}

/* "FN42" or "FN42aa" */
static int is_grid(const char *t, int n)
{
    if (n != 4 && n != 6)
        return 0;
    if (up(t[0]) < 'A' || up(t[0]) > 'R' || up(t[1]) < 'A' || up(t[1]) > 'R' || !is_digit(t[2]) || !is_digit(t[3]))
        return 0;
    return n == 4 || (up(t[4]) >= 'A' && up(t[4]) <= 'X' && up(t[5]) >= 'A' && up(t[5]) <= 'X');
}

/* "K1ABC", "VE3XYZ-10", "KH6/K1ABC": letters and digits, a digit with a
 * letter after it, ending in a letter; an SSID 1..15 */
static int is_call(const char *t, int n)
{
    int base = n, digit_at = -1, letters_after = 0, ssid = 0;

    if (n < 3 || n > 12 || is_grid(t, n))
        return 0;
    for (int i = 0; i < n; i++)
        if (t[i] == '-') {
            base = i;
            break;
        }
    if (base < n) {
        int k = n - base - 1;

        if (k < 1 || k > 2)
            return 0;
        for (int i = base + 1; i < n; i++) {
            if (!is_digit(t[i]))
                return 0;
            ssid = ssid * 10 + t[i] - '0';
        }
        if (ssid < 1 || ssid > 15)
            return 0;
    }
    if (base < 3 || base > 9 || !is_alpha(t[base - 1]))
        return 0;
    for (int i = 0; i < base; i++) {
        if (!is_alpha(t[i]) && !is_digit(t[i]) && t[i] != '/')
            return 0;
        if (is_digit(t[i]))
            digit_at = i, letters_after = 0;
        else if (is_alpha(t[i]) && digit_at >= 0)
            letters_after++;
    }
    return digit_at > 0 && letters_after >= 1 && letters_after <= 4 ? 1 : digit_at == 0 && letters_after >= 1;
}

/* a number: sign, digits, '.', digits, then a unit ("MHz", "kHz", "Hz")
 * or a hemisphere (N S E W). Integer part and up to 6 decimals kept. */
struct num {
    int sign;                           /* -1, 0 none, 1 '+' */
    uint32_t ip, frac, frac_div;
    int decimals;
    int unit;                           /* 0 none, 1 Hz, 1000 kHz, 1000000 MHz */
    char hemi;                          /* 0, 'N', 'S', 'E', 'W' */
};

static int unit_of(const char *t, int n)
{
    if (n == 3 && up(t[0]) == 'M' && up(t[1]) == 'H' && up(t[2]) == 'Z')
        return 1000000;
    if (n == 3 && up(t[0]) == 'K' && up(t[1]) == 'H' && up(t[2]) == 'Z')
        return 1000;
    if (n == 2 && up(t[0]) == 'H' && up(t[1]) == 'Z')
        return 1;
    return 0;
}

static int parse_num(const char *t, int n, struct num *v)
{
    int i = 0, digits = 0;

    memset(v, 0, sizeof *v);
    v->frac_div = 1;
    if (i < n && (t[i] == '-' || t[i] == '+'))
        v->sign = t[i++] == '-' ? -1 : 1;
    for (; i < n && is_digit(t[i]); i++, digits++) {
        if (v->ip > 400000000u)
            return -1;
        v->ip = v->ip * 10 + (uint32_t)(t[i] - '0');
    }
    if (i < n && t[i] == '.') {
        for (i++; i < n && is_digit(t[i]); i++, digits++, v->decimals++)
            if (v->decimals < 6) {
                v->frac = v->frac * 10 + (uint32_t)(t[i] - '0');
                v->frac_div *= 10;
            }
    }
    if (!digits)
        return -1;
    if (i == n)
        return 0;
    if (n - i == 1 && (up(t[i]) == 'N' || up(t[i]) == 'S' || up(t[i]) == 'E' || up(t[i]) == 'W')) {
        v->hemi = up(t[i]);
        return 0;
    }
    return (v->unit = unit_of(t + i, n - i)) ? 0 : -1;
}

static const uint32_t bands[][2] = {
    { 1800000, 2000000 }, { 3500000, 4000000 }, { 5330000, 5410000 }, { 7000000, 7300000 },
    { 10100000, 10150000 }, { 14000000, 14350000 }, { 18068000, 18168000 }, { 21000000, 21450000 },
    { 24890000, 24990000 }, { 28000000, 29700000 }, { 50000000, 54000000 }, { 144000000, 148000000 },
    { 420000000, 450000000 },
};

static int in_band(uint32_t hz)
{
    for (unsigned i = 0; i < sizeof bands / sizeof bands[0]; i++)
        if (hz >= bands[i][0] && hz <= bands[i][1])
            return 1;
    return 0;
}

/* the number as a frequency in an amateur band: Hz, or 0 */
static uint32_t as_hz(const struct num *v)
{
    uint64_t mult, hz;

    if (v->sign || v->hemi)
        return 0;
    mult = v->unit ? (uint64_t)v->unit : v->ip < 1000 ? 1000000u : v->ip < 1000000 ? 1000u : 1u;
    hz = (uint64_t)v->ip * mult + (uint64_t)v->frac * mult / v->frac_div;
    return hz <= 450000000u && in_band((uint32_t)hz) ? (uint32_t)hz : 0;
}

/* the number as degrees x 1e6, signed by its hemisphere; @lon: up to 180 */
static int as_deg(const struct num *v, int lon, int32_t *out)
{
    int64_t d;

    if (v->unit || v->ip > (lon ? 180u : 90u))
        return -1;
    if (v->hemi && (v->hemi == 'N' || v->hemi == 'S') == lon)
        return -1;
    d = (int64_t)v->ip * 1000000 + (int64_t)v->frac * 1000000 / v->frac_div;
    if (v->sign < 0 || v->hemi == 'S' || v->hemi == 'W')
        d = -d;
    *out = (int32_t)d;
    return 0;
}

static int coord_like(const struct num *v)
{
    return v->sign || v->hemi;
}

#define TOKENS 32

int wl_cat_line(const char *s, int n, struct wl_cat_line *out)
{
    char work[WL_CAT_LINE + 1];
    int start[TOKENS], len[TOKENS], nt = 0, nmodes = 0;
    char modes[WL_CAT_FREQS][24];
    struct num v[TOKENS];
    int numok[TOKENS];

    memset(out, 0, sizeof *out);
    if (n > WL_CAT_LINE)
        n = WL_CAT_LINE;
    /* the brackets' text out first, each a mode */
    for (int i = 0; i < n; i++) {
        work[i] = s[i];
        if (s[i] == '[') {
            int j = i + 1, k = 0;

            while (j < n && s[j] != ']')
                j++;
            if (j == n)
                continue;               /* not closed: the rest as words */
            for (int q = i + 1; q < j && k < 23; q++)
                if (s[q] >= 32 && s[q] < 127 && s[q] != '"' && s[q] != '\\' && (k || s[q] != ' '))
                    modes[nmodes < WL_CAT_FREQS ? nmodes : WL_CAT_FREQS - 1][k++] = s[q];
            while (k && modes[nmodes < WL_CAT_FREQS ? nmodes : WL_CAT_FREQS - 1][k - 1] == ' ')
                k--;
            modes[nmodes < WL_CAT_FREQS ? nmodes : WL_CAT_FREQS - 1][k] = 0;
            if (k && nmodes < WL_CAT_FREQS)
                nmodes++;
            for (int q = i; q <= j; q++)
                work[q] = ' ';
            i = j;
        }
    }
    work[n] = 0;
    /* the words */
    for (int i = 0; i < n && nt < TOKENS;) {
        while (i < n && (work[i] == ' ' || work[i] == '\t' || work[i] == ',' || work[i] == ';' || work[i] == '|' ||
                         work[i] == '(' || work[i] == ')'))
            i++;
        if (i >= n)
            break;
        start[nt] = i;
        while (i < n && work[i] != ' ' && work[i] != '\t' && work[i] != ',' && work[i] != ';' && work[i] != '|' &&
               work[i] != '(' && work[i] != ')')
            i++;
        len[nt] = i - start[nt];
        while (len[nt] > 1 && (work[start[nt] + len[nt] - 1] == ':' || work[start[nt] + len[nt] - 1] == '.'))
            len[nt]--;
        nt++;
    }
    for (int t = 0; t < nt; t++)
        numok[t] = !parse_num(work + start[t], len[t], &v[t]);
    /* a unit as a word of its own: given to the number before it */
    for (int t = 1; t < nt; t++) {
        int u = unit_of(work + start[t], len[t]);

        if (u && numok[t - 1] && !v[t - 1].unit && !v[t - 1].hemi) {
            v[t - 1].unit = u;
            numok[t] = 0;
        }
    }
    for (int t = 0; t < nt; t++) {
        const char *w = work + start[t];

        if (!numok[t]) {
            if (!out->call[0] && is_call(w, len[t])) {
                for (int i = 0; i < len[t]; i++)
                    out->call[i] = up(w[i]);
                out->call[len[t]] = 0;
            } else if (!out->grid[0] && is_grid(w, len[t])) {
                memcpy(out->grid, w, (unsigned)len[t]);
                out->grid[len[t]] = 0;
            }
            continue;
        }
        /* latitude then longitude: a coordinate-looking pair, or a number
         * that is no frequency followed by a coordinate-looking one */
        if (t + 1 < nt && numok[t + 1] && !out->have_pos &&
            (coord_like(&v[t + 1]) || coord_like(&v[t]) || (!as_hz(&v[t]) && !as_hz(&v[t + 1])))) {
            int32_t la, lo;

            if (!v[t].unit && !v[t + 1].unit && !as_deg(&v[t], 0, &la) && !as_deg(&v[t + 1], 1, &lo) &&
                (la || lo)) {
                out->have_pos = 1;
                out->lat_e6 = la;
                out->lon_e6 = lo;
                t++;
                continue;
            }
        }
        {
            uint32_t hz = as_hz(&v[t]);

            if (hz && out->n < WL_CAT_FREQS)
                out->hz[out->n++] = hz;
        }
    }
    if (!out->call[0] || !out->n)
        return 0;
    for (int i = 0; i < out->n; i++) {
        const char *m = nmodes == out->n ? modes[i] : nmodes ? modes[0] : "";

        format(out->mode[i], sizeof out->mode[i], "%s", m);
    }
    return 1;
}

/* ------------------------------------------------------------ the JSON */

static void put(struct wl_cat *c, const char *s)
{
    c->emit(c->ctx, s, (int)strlen(s));
}

/* degrees x 1e6 as "-71.060000" */
static void deg_text(char *t, int size, int32_t v)
{
    uint32_t a = v < 0 ? (uint32_t)-(int64_t)v : (uint32_t)v;

    format(t, size, "%s%lu.%06lu", v < 0 ? "-" : "", (unsigned long)(a / 1000000u), (unsigned long)(a % 1000000u));
}

static void gateway(struct wl_cat *c, const struct wl_cat_line *g)
{
    char t[160], la[16], lo[16];

    if (c->gateways)
        put(c, ",");
    format(t, sizeof t, "{\"Callsign\":\"%s\",\"BaseCallsign\":\"%s\",", g->call, g->call);
    put(c, t);
    if (g->have_pos) {
        deg_text(la, sizeof la, g->lat_e6);
        deg_text(lo, sizeof lo, g->lon_e6);
        format(t, sizeof t, "\"Latitude\":%s,\"Longitude\":%s,", la, lo);
        put(c, t);
    }
    put(c, "\"GatewayChannels\":[");
    for (int i = 0; i < g->n; i++) {
        format(t, sizeof t, "%s{\"Frequency\":%lu,\"SupportedModes\":\"%s\",\"Gridsquare\":\"%s\",\"ServiceCode\":\"PUBLIC\"}",
               i ? "," : "", (unsigned long)g->hz[i], g->mode[i][0] ? g->mode[i] : c->default_mode, g->grid);
        put(c, t);
    }
    put(c, "]}");
    c->gateways++;
    c->channels += g->n;
}

void wl_cat_begin(struct wl_cat *c, const char *default_mode,
                  void (*emit)(void *ctx, const char *json, int n), void *ctx)
{
    memset(c, 0, sizeof *c);
    c->emit = emit;
    c->ctx = ctx;
    c->default_mode = default_mode && default_mode[0] ? default_mode : "Pactor";
    put(c, "{\"Gateways\":[");
    c->started = 1;
}

static void end_line(struct wl_cat *c)
{
    struct wl_cat_line g;

    if (!c->line_n)
        return;
    if (wl_cat_line(c->line, c->line_n, &g))
        gateway(c, &g);
    else
        c->skipped++;
    c->line_n = 0;
}

void wl_cat_feed(struct wl_cat *c, const char *text, int n)
{
    for (int i = 0; i < n; i++) {
        char ch = text[i];

        if (ch == '\n' || ch == '\r') {
            end_line(c);
        } else if (c->line_n < WL_CAT_LINE) {
            c->line[c->line_n++] = ch;
        }
    }
}

int wl_cat_end(struct wl_cat *c)
{
    end_line(c);
    if (c->started)
        put(c, "],\"ResponseStatus\":{}}");
    c->started = 0;
    return c->gateways;
}
