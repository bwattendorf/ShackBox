/* A stand-in for shackbox-modes' CHIRP CSV reader (shackbox_chirp.h), for
 * the simulator, which links no Rust library, and for tests/test_chirp_file.c
 * when no PC build of the library is there. Not the library: one row a
 * line (no line end inside quotes), the columns Location, Frequency, Name,
 * Mode, Duplex, Offset, Tone, rToneFreq, Skip, Power, Comment and URCALL
 * by name; no DCS, no cross modes, no stock plan. The receive-only rule
 * is the library's in outline (Duplex off, WFM, receive or transmit
 * frequency outside a rough table of the US amateur bands). The library's
 * own rules are tested in shackbox-modes (crates/chirp) and through its
 * PC build by tests/test_chirp_file.c. Only the calls the firmware makes
 * are here. The state lives in the caller's work area, as the library's. */
#include <string.h>
#include "radio.h"
#include "shackbox_chirp.h"

#define TAG  0x31524843u                /* "CHR1" */
#define LINE 400
#define COLS 24

enum { C_LOC, C_FREQ, C_NAME, C_MODE, C_DUPLEX, C_OFFSET, C_TONE, C_RTONE, C_SKIP, C_POWER, C_COMMENT,
       C_URCALL, C_N };

struct work {
    uint32_t tag;
    sbx_chirp_opts o;
    int header;                         /* SBX_CHIRP_H_* */
    uint32_t line;                      /* lines so far */
    uint8_t col[COLS];                  /* the header: each column's C_*, or C_N */
    int n_cols;
    uint8_t used[13];                   /* the Locations taken, a bit each */
    int len;
    char buf[LINE];
};

static const char *const names[C_N] = { "location", "frequency", "name", "mode", "duplex", "offset", "tone",
                                        "rtonefreq", "skip", "power", "comment", "urcall" };

static struct work *w_of(void *work)
{
    struct work *w = work;

    return w && w->tag == TAG ? w : 0;
}

uint32_t sbx_chirp_work_size(void)
{
    return sizeof(struct work);
}

int sbx_chirp_init_in(void *mem, uint32_t len, const sbx_chirp_opts *o)
{
    struct work *w = mem;

    if (!mem)
        return -1;
    if (len < sizeof *w)
        return -2;
    if (o && (o->region < 0 || o->region > 1))
        return SBX_CHIRP_BAD_OPTS;
    memset(w, 0, sizeof *w);
    w->tag = TAG;
    if (o)
        w->o = *o;
    else
        w->o.stock_plan = -1;
    w->header = SBX_CHIRP_H_PENDING;
    return 0;
}

void sbx_chirp_work_done(void *work)
{
    struct work *w = w_of(work);

    if (w)
        w->tag = 0;
}

static int same(const char *a, int n, const char *b)
{
    int i;

    while (n && (*a == ' ' || *a == '\t'))
        a++, n--;
    while (n && (a[n - 1] == ' ' || a[n - 1] == '\t' || a[n - 1] == '\r'))
        n--;
    for (i = 0; i < n && b[i]; i++) {
        char c = a[i] >= 'A' && a[i] <= 'Z' ? (char)(a[i] + 32) : a[i];

        if (c != b[i])
            return 0;
    }
    return i == n && !b[i];
}

/* field @k of the line into @out (quotes taken off, cut to @size - 1) */
static void field(const char *s, int k, char *out, int size)
{
    int i = 0, q = 0, n = 0;

    while (k && s[i]) {                 /* to the k-th field */
        if (s[i] == '"')
            q = !q;
        else if (s[i] == ',' && !q)
            k--;
        i++;
    }
    q = 0;
    for (; s[i] && s[i] != '\r' && (q || s[i] != ','); i++) {
        if (s[i] == '"') {
            if (q && s[i + 1] == '"')
                i++;
            else {
                q = !q;
                continue;
            }
        }
        if (n < size - 1)
            out[n++] = s[i];
    }
    while (n && (out[n - 1] == ' ' || out[n - 1] == '\t'))
        n--;
    out[n] = 0;
}

static void header(struct work *w)
{
    int at = 0, n = 0, has_freq = 0;

    for (int i = 0;; i++) {
        if (w->buf[i] == ',' || !w->buf[i]) {
            int c = C_N;

            for (int k = 0; k < C_N; k++)
                if (same(w->buf + at, i - at, names[k]))
                    c = k;
            if (n < COLS)
                w->col[n++] = (uint8_t)c;
            has_freq |= c == C_FREQ;
            at = i + 1;
            if (!w->buf[i])
                break;
        }
    }
    w->n_cols = n;
    w->header = n && w->col[0] == C_LOC && has_freq ? SBX_CHIRP_H_OK : SBX_CHIRP_H_NOTCHIRP;
}

static void value(const struct work *w, int c, char *out, int size)
{
    out[0] = 0;
    for (int k = 0; k < w->n_cols; k++)
        if (w->col[k] == c) {
            field(w->buf, k, out, size);
            return;
        }
}

static int mhz(const char *s, uint32_t *hz)
{
    uint32_t whole = 0, frac = 0;
    int d = 0, any = 0;

    for (; *s >= '0' && *s <= '9'; s++, any = 1) {
        if (whole > 9999)
            return 0;
        whole = whole * 10 + (uint32_t)(*s - '0');
    }
    if (*s == '.') {
        for (s++; *s >= '0' && *s <= '9'; s++, any = 1) {
            if (d < 6) {
                frac = frac * 10 + (uint32_t)(*s - '0');
                d++;
            } else if (*s != '0') {
                return 0;
            }
        }
    }
    if (*s || !any || whole > 4294)
        return 0;
    while (d++ < 6)
        frac *= 10;
    *hz = whole * 1000000u + frac;
    return 1;
}

/* a rough US table: the stand-in's, not tx_guard's */
static int ham(uint32_t hz)
{
    static const uint32_t b[][2] = {
        { 1800000, 2000000 }, { 3500000, 4000000 }, { 5330500, 5406500 }, { 7000000, 7300000 },
        { 10100000, 10150000 }, { 14000000, 14350000 }, { 18068000, 18168000 }, { 21000000, 21450000 },
        { 24890000, 24990000 }, { 28000000, 29700000 }, { 50000000, 54000000 }, { 144000000, 148000000 },
        { 420000000, 450000000 },
    };

    for (unsigned i = 0; i < sizeof b / sizeof b[0]; i++)
        if (hz >= b[i][0] && hz <= b[i][1])
            return 1;
    return 0;
}

static int stock_tune(uint32_t hz)
{
    return (hz >= 30000 && hz < 200000000) || (hz >= 400000000 && hz <= 470000000);
}

static int mode_of(const char *s, uint8_t *narrow)
{
    static const struct { const char *n; int m; } t[] = {
        { "fm", RADIO_FM }, { "nfm", RADIO_FM }, { "am", RADIO_AM }, { "usb", RADIO_USB },
        { "lsb", RADIO_LSB }, { "cw", RADIO_CW }, { "rtty", RADIO_RTTY }, { "wfm", RADIO_WFM },
        { "dv", RADIO_DV }, { "dn", RADIO_YSF },
    };

    *narrow = 0;
    if (!s[0])
        return RADIO_FM;
    for (unsigned i = 0; i < sizeof t / sizeof t[0]; i++)
        if (same(s, (int)strlen(s), t[i].n)) {
            *narrow = i == 1;
            return t[i].m;
        }
    return -1;
}

/* the line in buf as a row: 1 (rep, chan), 0 not a row (blank, the header) */
static int row(struct work *w, sbx_chirp_report *rep, sbx_chirp_chan *c)
{
    char v[48];
    uint32_t loc = 0;
    int i, m;

    for (i = 0; w->buf[i] == ' ' || w->buf[i] == '\t' || w->buf[i] == '\r'; i++)
        ;
    if (!w->buf[i])
        return 0;
    if (w->header == SBX_CHIRP_H_PENDING) {
        header(w);
        return 0;
    }
    if (w->header != SBX_CHIRP_H_OK)
        return 0;
    memset(rep, 0, sizeof *rep);
    memset(c, 0, sizeof *c);
    rep->line = w->line;
    rep->outcome = SBX_CHIRP_SKIPPED;
    value(w, C_LOC, v, sizeof v);
    for (i = 0; v[i] >= '0' && v[i] <= '9' && loc < 1000; i++)
        loc = loc * 10 + (uint32_t)(v[i] - '0');
    if (!i || v[i] || loc < 1 || loc > 100) {
        rep->why = SBX_CHIRP_WHY_LOCATION;
        return 1;
    }
    rep->ch = c->ch = (uint8_t)loc;
    if (w->used[(loc - 1) / 8] & (1u << ((loc - 1) % 8))) {
        rep->why = SBX_CHIRP_WHY_LOCATION_REPEAT;
        return 1;
    }
    value(w, C_FREQ, v, sizeof v);
    if (!mhz(v, &c->rx_hz)) {
        rep->why = SBX_CHIRP_WHY_FREQUENCY;
        return 1;
    }
    if (!(w->o.can_tune ? w->o.can_tune(c->rx_hz) : stock_tune(c->rx_hz))) {
        rep->why = SBX_CHIRP_WHY_NOT_COVERED;
        return 1;
    }
    value(w, C_MODE, v, sizeof v);
    if ((m = mode_of(v, &c->narrow)) < 0) {
        rep->why = SBX_CHIRP_WHY_MODE;
        return 1;
    }
    c->mode = (uint8_t)m;
    value(w, C_DUPLEX, v, sizeof v);
    c->tx_hz = c->rx_hz;
    if (v[0]) {
        char off[24];
        uint32_t o = 0;

        value(w, C_OFFSET, off, sizeof off);
        if (!strcmp(v, "off")) {
            c->duplex = SBX_CHIRP_DUPLEX_OFF;
            c->tx_hz = 0;
        } else if (!strcmp(v, "+") || !strcmp(v, "-") || !strcmp(v, "split")) {
            if (!mhz(off, &o) || (v[0] == 's' && !o) || (v[0] == '-' && o > c->rx_hz)) {
                rep->why = SBX_CHIRP_WHY_OFFSET;
                return 1;
            }
            c->duplex = v[0] == '+' ? SBX_CHIRP_DUPLEX_PLUS : v[0] == '-' ? SBX_CHIRP_DUPLEX_MINUS
                                                                          : SBX_CHIRP_DUPLEX_SPLIT;
            c->offset_hz = o;
            c->tx_hz = v[0] == '+' ? c->rx_hz + o : v[0] == '-' ? c->rx_hz - o : o;
        } else {
            rep->why = SBX_CHIRP_WHY_DUPLEX;
            return 1;
        }
    }
    value(w, C_TONE, v, sizeof v);
    if (!strcmp(v, "Tone") || !strcmp(v, "TSQL")) {
        char t[16];
        uint32_t hz;

        value(w, C_RTONE, t, sizeof t);
        if (!mhz(t, &hz) || hz < 67000000u || hz > 254100000u) {
            rep->why = SBX_CHIRP_WHY_TONE;
            return 1;
        }
        c->tx_sq = SBX_CHIRP_SQ_TONE;
        c->tx_tone_dhz = (uint16_t)(hz / 100000u);
        if (v[1] == 'S') {
            c->rx_sq = SBX_CHIRP_SQ_TONE;
            c->rx_tone_dhz = c->tx_tone_dhz;
        }
    } else if (v[0] && strcmp(v, "DTCS") && strcmp(v, "Cross")) {     /* (DCS and cross not kept here) */
        rep->why = SBX_CHIRP_WHY_TONE_MODE;
        return 1;
    }
    value(w, C_SKIP, v, sizeof v);
    if (v[0] && strcmp(v, "S") && strcmp(v, "P")) {
        rep->why = SBX_CHIRP_WHY_SKIP;
        return 1;
    }
    c->skip = !v[0] ? SBX_CHIRP_SKIP_NONE : v[0] == 'S' ? SBX_CHIRP_SKIP_SKIP : SBX_CHIRP_SKIP_PRIORITY;
    value(w, C_NAME, v, sizeof v);
    for (i = 0; v[i] && i < 16; i++)
        c->name[i] = v[i] >= 0x20 && v[i] < 0x7F && v[i] != ',' ? v[i] : ' ';
    if (v[i])
        c->drops |= SBX_CHIRP_DROP_NAME;
    value(w, C_COMMENT, v, sizeof v);
    for (i = 0; v[i] && i < 32; i++)
        c->comment[i] = v[i] >= 0x20 && v[i] < 0x7F && v[i] != ',' ? v[i] : ' ';
    value(w, C_URCALL, v, sizeof v);
    if (v[0] && c->mode == RADIO_DV) {          /* (the library checks it, and takes RPT1 and RPT2 too) */
        memset(c->route[0], ' ', 8);
        for (i = 0; v[i] && i < 8; i++)
            c->route[0][i] = v[i];
    } else if (v[0]) {
        c->drops |= SBX_CHIRP_DROP_DSTAR;
    }
    value(w, C_POWER, v, sizeof v);
    if (v[0])
        c->drops |= SBX_CHIRP_DROP_POWER;
    w->used[(loc - 1) / 8] |= (uint8_t)(1u << ((loc - 1) % 8));
    if (c->duplex == SBX_CHIRP_DUPLEX_OFF)
        c->rx_only = SBX_CHIRP_WHY_DUPLEX_OFF;
    else if (c->mode == RADIO_WFM)
        c->rx_only = SBX_CHIRP_WHY_MODE_RX_ONLY;
    else if (!ham(c->rx_hz))
        c->rx_only = SBX_CHIRP_WHY_RX_OUTSIDE_BAND;
    else if (!ham(c->tx_hz))
        c->rx_only = SBX_CHIRP_WHY_TX_OUTSIDE_BAND;
    rep->outcome = c->rx_only ? SBX_CHIRP_RX_ONLY : SBX_CHIRP_IMPORTED;
    rep->why = c->rx_only;
    return 1;
}

int sbx_chirp_feed_in(void *work, const uint8_t *p, uint32_t n, uint32_t *used, sbx_chirp_report *rep,
                      sbx_chirp_chan *chan)
{
    struct work *w = w_of(work);

    *used = 0;
    if (!w)
        return SBX_CHIRP_BAD_WORK;
    while (*used < n) {
        uint8_t b = p[(*used)++];

        if (b == '\n') {
            w->buf[w->len] = 0;
            w->len = 0;
            w->line++;
            if (row(w, rep, chan))
                return 1;
            continue;
        }
        if (!w->line && !w->len && b == 0xEF)
            continue;                   /* a UTF-8 BOM (its three bytes) */
        if (!w->line && !w->len && (b == 0xBB || b == 0xBF))
            continue;
        if (w->len < LINE - 1)
            w->buf[w->len++] = (char)b;
    }
    return 0;
}

int sbx_chirp_end_in(void *work, sbx_chirp_report *rep, sbx_chirp_chan *chan)
{
    struct work *w = w_of(work);

    if (!w)
        return SBX_CHIRP_BAD_WORK;
    if (!w->len)
        return 0;
    w->buf[w->len] = 0;
    w->len = 0;
    w->line++;
    return row(w, rep, chan);
}

int sbx_chirp_header_in(void *work)
{
    struct work *w = w_of(work);

    return !w ? SBX_CHIRP_BAD_WORK : w->header == SBX_CHIRP_H_PENDING ? SBX_CHIRP_H_EMPTY : w->header;
}

static int put(char *out, uint32_t size, int n, const char *s)
{
    while (*s && n >= 0 && (uint32_t)n + 1 < size)
        out[n++] = *s++;
    return *s ? -1 : n;
}

static int put_mhz(char *out, uint32_t size, int n, uint32_t hz)
{
    char t[16];
    int k = 0;
    uint32_t whole = hz / 1000000u, frac = hz % 1000000u, d = 1000000000u;

    while (d > 1 && whole < d)
        d /= 10;
    for (; d; d /= 10)
        t[k++] = (char)('0' + whole / d % 10);
    t[k++] = '.';
    for (d = 100000; d; d /= 10)
        t[k++] = (char)('0' + frac / d % 10);
    t[k] = 0;
    return put(out, size, n, t);
}

static int put_sq(char *out, uint32_t size, int n, int sq, uint16_t tone)
{
    char t[8];

    if (sq != SBX_CHIRP_SQ_TONE)
        return n;
    t[0] = 'T';
    t[1] = tone >= 1000 ? (char)('0' + tone / 1000) : 0;
    {
        int k = tone >= 1000 ? 2 : 1;

        t[k++] = (char)('0' + tone / 100 % 10);
        t[k++] = (char)('0' + tone / 10 % 10);
        t[k++] = '.';
        t[k++] = (char)('0' + tone % 10);
        t[k] = 0;
    }
    return put(out, size, n, t);
}

int sbx_chirp_ext_line(const sbx_chirp_chan *c, char *out, uint32_t size)
{
    static const char *const dup[] = { "", "+", "-", "split", "off" };
    static const char *const rxo[] = { "", "RXONLY:off", "RXONLY:mode", "RXONLY:rx-band", "RXONLY:tx-band" };
    char t[4] = { 0 };
    int n = 0;

    if (c->ch >= 100)
        t[0] = '1', t[1] = '0', t[2] = '0';
    else if (c->ch >= 10)
        t[0] = (char)('0' + c->ch / 10), t[1] = (char)('0' + c->ch % 10);
    else
        t[0] = (char)('0' + c->ch);
    n = put(out, size, n, t);
    n = put(out, size, n, ",");
    n = put_mhz(out, size, n, c->rx_hz);
    n = put(out, size, n, ",");
    n = put(out, size, n, c->duplex <= 4 ? dup[c->duplex] : "");
    n = put(out, size, n, ",");
    if (c->duplex >= SBX_CHIRP_DUPLEX_PLUS && c->duplex <= SBX_CHIRP_DUPLEX_SPLIT)
        n = put_mhz(out, size, n, c->offset_hz);
    n = put(out, size, n, ",");
    n = put_sq(out, size, n, c->tx_sq, c->tx_tone_dhz);
    n = put(out, size, n, ",");
    n = put_sq(out, size, n, c->rx_sq, c->rx_tone_dhz);
    n = put(out, size, n, ",");
    n = put(out, size, n, c->skip == SBX_CHIRP_SKIP_SKIP ? "S" : c->skip == SBX_CHIRP_SKIP_PRIORITY ? "P" : "");
    n = put(out, size, n, ",");
    n = put(out, size, n, c->narrow ? "N" : "");
    n = put(out, size, n, ",");
    n = put(out, size, n, c->rx_only <= 4 ? rxo[c->rx_only] : "");
    n = put(out, size, n, ",");
    n = put(out, size, n, c->comment);
    for (int i = 0; i < 3 && c->route[0][0]; i++) {
        n = put(out, size, n, ",");
        n = put(out, size, n, c->route[i]);
    }
    n = put(out, size, n, "\r\n");
    if (n < 0)
        return -1;
    out[n] = 0;
    return n;
}

const char *sbx_chirp_why_text(int why)
{
    switch (why) {
    case SBX_CHIRP_WHY_DUPLEX_OFF:          return "duplex off";
    case SBX_CHIRP_WHY_MODE_RX_ONLY:        return "mode receive-only";
    case SBX_CHIRP_WHY_RX_OUTSIDE_BAND:     return "RX outside amateur bands";
    case SBX_CHIRP_WHY_TX_OUTSIDE_BAND:     return "TX outside amateur bands";
    case SBX_CHIRP_WHY_LOCATION:            return "location";
    case SBX_CHIRP_WHY_LOCATION_REPEAT:     return "location again";
    case SBX_CHIRP_WHY_FREQUENCY:           return "frequency";
    case SBX_CHIRP_WHY_NOT_COVERED:         return "not receivable";
    case SBX_CHIRP_WHY_MODE:                return "mode";
    case SBX_CHIRP_WHY_DUPLEX:              return "duplex";
    case SBX_CHIRP_WHY_OFFSET:              return "offset";
    case SBX_CHIRP_WHY_TONE:                return "tone";
    case SBX_CHIRP_WHY_SKIP:                return "skip";
    default:                                return "?";
    }
}
