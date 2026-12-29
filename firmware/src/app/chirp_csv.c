/* CHIRP's generic CSV: see chirp_csv.h and docs/CHIRP.md */
#include "chirp_csv.h"
#include "dv_cs.h"
#include "tone_sql.h"
#include "lib.h"
#include "radio.h"
#include "lang.h"

/* the header's names, as CHIRP_C_* (CHIRP's spellings; case ignored) */
static const char *const col_names[CHIRP_C_N] = {
    "", "Location", "Name", "Frequency", "Duplex", "Offset", "Tone", "rToneFreq", "cToneFreq",
    "DtcsCode", "DtcsPolarity", "RxDtcsCode", "CrossMode", "Mode", "TStep", "Skip", "Power",
    "Comment", "URCALL", "RPT1CALL", "RPT2CALL", "DVCODE",
};

/* the screen's words for CHIRP_W_* and CHIRP_DROP_* (src/ui/lang/en.txt) */
static const uint16_t why_names[CHIRP_W_N] = {
    0, STR_CHIRP_WHY_LOCATION, STR_CHIRP_WHY_FREQUENCY, STR_CHIRP_WHY_OUT_OF_RANGE, STR_CHIRP_WHY_MODE,
    STR_CHIRP_WHY_DUPLEX, STR_CHIRP_WHY_TONE_MODE, STR_CHIRP_WHY_SKIP, STR_CHIRP_WHY_LOCATION_AGAIN,
};

static const uint16_t drop_names[CHIRP_DROPS] = {
    STR_CHIRP_DROP_OFFSET, STR_CHIRP_DROP_TX_OFF, STR_CHIRP_DROP_TONE, STR_CHIRP_DROP_SKIP,
    STR_CHIRP_DROP_DSTAR_CALLS, STR_CHIRP_DROP_NAME, STR_CHIRP_DROP_NARROW,
};

const char *chirp_why_name(int why)
{
    return why > 0 && why < CHIRP_W_N ? tr_id(why_names[why]) : "";
}

const char *chirp_drop_name(int i)
{
    return i >= 0 && i < CHIRP_DROPS ? tr_id(drop_names[i]) : "";
}

static int chirp_upper(int c)
{
    return c >= 'a' && c <= 'z' ? c - 'a' + 'A' : c;
}

static int chirp_same(const char *a, const char *b)
{
    for (; *a && *b; a++, b++)
        if (chirp_upper(*a) != chirp_upper(*b))
            return 0;
    return *a == *b;
}

/* ------------------------------------------------------------ values */

int chirp_parse_mhz(const char *s, uint32_t *hz)
{
    uint32_t mhz = 0, frac = 0;
    int digits = 0, whole = 0;

    for (; *s >= '0' && *s <= '9'; s++, whole++) {
        mhz = mhz * 10 + (uint32_t)(*s - '0');
        if (mhz > 4000)
            return 0;                   /* past what 32 bits of Hz hold */
    }
    if (*s == '.') {
        for (s++; *s >= '0' && *s <= '9'; s++) {
            if (digits < 6)
                frac = frac * 10 + (uint32_t)(*s - '0');
            else if (*s != '0')
                return 0;               /* finer than a hertz */
            digits++;
        }
    }
    if (*s || (!whole && !digits))
        return 0;
    for (int d = digits; d < 6; d++)
        frac *= 10;
    *hz = mhz * 1000000u + frac;
    return *hz != 0;
}

/* CHIRP's documented Mode names (FM NFM WFM DV DN, and AM USB LSB CW,
 * docs/CHIRP.md), then the radio's own (memory.c), which is how our
 * export writes the modes CHIRP has no name for */
int chirp_parse_mode(const char *s, int *narrow)
{
    int m;

    *narrow = 0;
    if (chirp_same(s, "NFM")) {
        *narrow = 1;
        return RADIO_FM;
    }
    if (chirp_same(s, "DN"))
        return RADIO_YSF;
    m = memory_parse_mode(s);
    if (m == RADIO_CWR)
        return -1;                      /* the radio cannot work CW-R yet (radio_mode_ok) */
    return m;
}

const char *chirp_mode_name(int mode)
{
    return mode == RADIO_YSF ? "DN" : memory_mode_name(mode);
}

/* "1".."100" as 0..99: 1, or 0 */
static int parse_location(const char *s, int *ch)
{
    int n = 0;

    if (!*s)
        return 0;
    for (; *s; s++) {
        if (*s < '0' || *s > '9' || n > MEM_N)
            return 0;
        n = n * 10 + (*s - '0');
    }
    if (n < 1 || n > MEM_N)
        return 0;
    *ch = n - 1;
    return 1;
}

/* the name as the channel keeps it: printable ASCII, no comma (MEMORY.CSV
 * has no quoting), trimmed, MEM_NAME at most. 1 if anything was changed. */
static int take_name(char *out, const char *in, int was_cut)
{
    int n = 0, changed = was_cut;

    while (*in == ' ')
        in++;
    for (; *in; in++) {
        int c = (uint8_t)*in;

        if (c == ',') {
            c = ' ';
            changed = 1;
        } else if (c < ' ' || c > '~') {
            changed = 1;                /* a control or not ASCII (UTF-8's bytes): left out */
            continue;
        }
        if (n == MEM_NAME) {
            changed = 1;
            break;
        }
        out[n++] = (char)c;
    }
    while (n > 0 && out[n - 1] == ' ')
        n--;
    out[n] = 0;
    return changed;
}

static void set_what(struct chirp_row *r, const char *v)
{
    int n = 0;

    for (; v[n] && n < CHIRP_WHAT; n++)
        r->what[n] = v[n] >= ' ' && v[n] <= '~' ? v[n] : '?';
    r->what[n] = 0;
}

static int blank_code(const char *s)
{
    for (; *s; s++)
        if (*s != '0')
            return 0;
    return 1;
}

/* the row in @rd's fields into @r */
static void make_row(struct chirp_rd *rd, struct chirp_row *r)
{
    const char *v;
    int narrow, mode;
    uint32_t hz;

    memset(r, 0, sizeof *r);
    r->line = rd->row_line;
    r->ch = -1;
    v = rd->val[CHIRP_C_LOCATION];
    if (rd->cut[CHIRP_C_LOCATION] || !parse_location(v, &r->ch)) {
        r->ch = -1;
        r->why = CHIRP_W_LOCATION;
        set_what(r, v);
        return;
    }
    v = rd->val[CHIRP_C_FREQUENCY];
    if (rd->cut[CHIRP_C_FREQUENCY] || !chirp_parse_mhz(v, &hz)) {
        r->why = CHIRP_W_FREQ;
        set_what(r, v);
        return;
    }
    if (!rd->can_tune || !rd->can_tune(hz)) {
        r->why = CHIRP_W_RANGE;
        set_what(r, v);
        return;
    }
    v = rd->val[CHIRP_C_MODE];
    mode = *v ? chirp_parse_mode(v, &narrow) : (narrow = 0, RADIO_FM);   /* no Mode: FM */
    if (mode < 0 || rd->cut[CHIRP_C_MODE]) {
        r->why = CHIRP_W_MODE;
        set_what(r, v);
        return;
    }
    if (narrow)
        r->drops |= CHIRP_DROP_NARROW;
    v = rd->val[CHIRP_C_DUPLEX];
    if (chirp_same(v, "+") || chirp_same(v, "-") || chirp_same(v, "split"))
        r->drops |= CHIRP_DROP_OFFSET;
    else if (chirp_same(v, "off"))
        r->drops |= CHIRP_DROP_TXOFF;
    else if (*v) {
        r->why = CHIRP_W_DUPLEX;
        set_what(r, v);
        return;
    }
    v = rd->val[CHIRP_C_TONE];
    if (chirp_same(v, "Tone") || chirp_same(v, "TSQL") || chirp_same(v, "DTCS") || chirp_same(v, "Cross"))
        r->drops |= CHIRP_DROP_TONE;
    else if (*v) {
        r->why = CHIRP_W_TONE;
        set_what(r, v);
        return;
    }
    v = rd->val[CHIRP_C_SKIP];
    if (chirp_same(v, "S") || chirp_same(v, "P"))
        r->drops |= CHIRP_DROP_SKIP;
    else if (*v) {
        r->why = CHIRP_W_SKIP;
        set_what(r, v);
        return;
    }
    if (*rd->val[CHIRP_C_URCALL] || *rd->val[CHIRP_C_RPT1] || *rd->val[CHIRP_C_RPT2] ||
        !blank_code(rd->val[CHIRP_C_DVCODE]))
        r->drops |= CHIRP_DROP_DSTAR;
    if (take_name(r->c.name, rd->val[CHIRP_C_NAME], rd->cut[CHIRP_C_NAME]))
        r->drops |= CHIRP_DROP_NAME;
    r->c.hz = hz;
    r->c.mode = (int8_t)mode;
}

/* ------------------------------------------------------------ reading */

void chirp_rd_init(struct chirp_rd *rd, int (*can_tune)(uint32_t hz),
                   void (*row)(void *ctx, const struct chirp_row *r), void *ctx)
{
    memset(rd, 0, sizeof *rd);
    rd->can_tune = can_tune;
    rd->row = row;
    rd->ctx = ctx;
    rd->result = CHIRP_R_EMPTY;
    rd->line = rd->row_line = 1;
}

/* the field's slot, or 0 if it is not kept */
static char *slot(struct chirp_rd *rd, int *id)
{
    *id = CHIRP_C_NONE;
    if (!rd->started)
        return rd->head;
    if (rd->col >= rd->n_cols || rd->col >= CHIRP_COLS || !(*id = rd->cols[rd->col]))
        return 0;
    return rd->val[*id];
}

static void add(struct chirp_rd *rd, char c)
{
    int id;
    char *s;

    if (!rd->quoted && !rd->len && (c == ' ' || c == '\t'))
        return;                         /* blanks before a field */
    if (c != ' ' && c != '\t')
        rd->any = 1;
    s = slot(rd, &id);
    if (s && rd->len < CHIRP_FIELD)
        s[rd->len] = c;
    else if (s && id)
        rd->cut[id] = 1;
    rd->len++;
}

static void end_field(struct chirp_rd *rd)
{
    int id, n = rd->len < CHIRP_FIELD ? rd->len : CHIRP_FIELD;
    char *s = slot(rd, &id);

    if (s) {
        while (n > 0 && (s[n - 1] == ' ' || s[n - 1] == '\t'))
            n--;
        s[n] = 0;
    }
    if (!rd->started && rd->col < CHIRP_COLS) {
        int c = CHIRP_C_NONE;

        for (int k = 1; k < CHIRP_C_N; k++)
            if (rd->len <= CHIRP_FIELD && chirp_same(rd->head, col_names[k]))
                c = k;
        if (c && rd->have[c])
            c = CHIRP_C_NONE;           /* a column twice: the first counts */
        rd->cols[rd->col] = (uint8_t)c;
        rd->have[c] = 1;
    }
    rd->col++;
    rd->len = rd->quoted = rd->quote_seen = 0;
}

static void end_row(struct chirp_rd *rd)
{
    end_field(rd);
    if (rd->any) {
        if (!rd->started) {
            rd->n_cols = rd->col < CHIRP_COLS ? rd->col : CHIRP_COLS;
            if (rd->cols[0] == CHIRP_C_LOCATION && rd->have[CHIRP_C_FREQUENCY]) {
                rd->started = 1;
                rd->result = CHIRP_R_OK;
            } else {
                rd->started = -1;       /* not CHIRP's: the rest is not read */
                rd->result = CHIRP_R_NOTCHIRP;
            }
        } else if (rd->started > 0 && rd->row) {
            struct chirp_row r;

            make_row(rd, &r);
            rd->row(rd->ctx, &r);
        }
    }
    for (int k = 0; k < CHIRP_C_N; k++)
        rd->val[k][0] = 0;
    memset(rd->cut, 0, sizeof rd->cut);
    rd->col = rd->any = 0;
}

void chirp_rd_feed(struct chirp_rd *rd, const char *p, int n)
{
    static const uint8_t bom[3] = { 0xEF, 0xBB, 0xBF };

    for (int i = 0; i < n; i++) {
        char c = p[i];

        if (rd->started < 0)
            return;
        if (rd->bom < 3) {
            if (rd->line == 1 && !rd->col && !rd->len && (uint8_t)c == bom[rd->bom]) {
                rd->bom++;
                continue;
            }
            rd->bom = 3;                /* none (a part of one is not taken back) */
        }
        if (c == '\n' && rd->cr) {      /* CRLF: the CR ended the line */
            rd->cr = 0;
            continue;
        }
        rd->cr = c == '\r';
        if (rd->quoted) {
            if (rd->quote_seen) {
                rd->quote_seen = 0;
                if (c == '"') {
                    add(rd, '"');       /* "" in quotes: a quote */
                    continue;
                }
                rd->quoted = 0;         /* the closing quote: on as unquoted */
            } else if (c == '"') {
                rd->quote_seen = 1;
                continue;
            } else {
                if (c == '\r' || c == '\n') {
                    rd->line++;         /* a line end in quotes: a space */
                    c = ' ';
                }
                add(rd, c);
                continue;
            }
        }
        if (c == ',') {
            end_field(rd);
        } else if (c == '\r' || c == '\n') {
            end_row(rd);
            rd->line++;
            rd->row_line = rd->line;
        } else if (c == '"' && !rd->len) {
            rd->quoted = 1;
        } else {
            add(rd, c);
        }
    }
}

int chirp_rd_end(struct chirp_rd *rd)
{
    if (rd->started >= 0 && (rd->any || rd->col || rd->len))
        end_row(rd);                    /* a last line without its end */
    return rd->result;
}

/* ------------------------------------------------------------ writing */

int chirp_format_header(char *out, int size)
{
    int n = 0;

    for (int k = 1; k < CHIRP_C_N; k++)
        n += format(out + n, size > n ? size - n : 0, "%s%s", k > 1 ? "," : "", col_names[k]);
    n += format(out + n, size > n ? size - n : 0, "\r\n");
    return n < size ? n : -1;
}

/* Every column written, in CHIRP's order. The ones a channel does not
 * have get values CHIRP documents and that mean nothing with Tone and
 * Duplex blank: Offset 0, the tones 88.5 Hz, DTCS 023 NN, CrossMode
 * Tone->Tone, TStep 5.00 kHz; Skip, Power and Comment empty. Split: Offset
 * is the transmit frequency, as CHIRP has it. */
int chirp_format_row(char *out, int size, int ch, const struct mem_ch *c)
{
    char name[2 * MEM_NAME + 3];
    int n = 0, quote = 0, len = (int)strlen(c->name);
    static const char *const dups[] = { "", "-", "+", "split" };
    char ur[9] = "", r1[9] = "", r2[9] = "";
    uint32_t off = c->dup ? c->offset : 0;
    int t = 885, dcs = 023;

    for (int i = 0; i < len && i < MEM_NAME; i++)
        if (c->name[i] == '"' || c->name[i] == ',' || ((i == 0 || i == len - 1) && c->name[i] == ' '))
            quote = 1;
    if (quote)
        name[n++] = '"';
    for (int i = 0; i < len && i < MEM_NAME; i++) {
        if (c->name[i] == '"')
            name[n++] = '"';
        name[n++] = c->name[i];
    }
    if (quote)
        name[n++] = '"';
    name[n] = 0;
    if (c->mode == RADIO_DV) {
        dv_cs_trim(c->ur, 8, ur);
        dv_cs_trim(c->r1, 8, r1);
        dv_cs_trim(c->r2, 8, r2);
    }
    if (c->ctcss < TONE_CTCSS_N && (c->tmode == TONE_TONE || c->tmode == TONE_TSQL))
        t = tone_ctcss_dhz[c->ctcss];
    if (c->tmode == TONE_DTCS)
        dcs = c->dcs;
    n = format(out, size, "%d,%s,%lu.%06lu,%s,%lu.%06lu,%s,%d.%d,%d.%d,%d%d%d,%s,%d%d%d,Tone->Tone,%s,5.00,,,,%s,%s,%s,\r\n",
               ch + 1, name, (unsigned long)(c->hz / 1000000u), (unsigned long)(c->hz % 1000000u),
               dups[c->dup <= MEM_DUP_SPLIT ? c->dup : 0], (unsigned long)(off / 1000000u), (unsigned long)(off % 1000000u),
               c->tmode == TONE_TONE ? "Tone" : c->tmode == TONE_TSQL ? "TSQL" : c->tmode == TONE_DTCS ? "DTCS" : "",
               t / 10, t % 10, t / 10, t % 10, dcs >> 6 & 7, dcs >> 3 & 7, dcs & 7, c->tmode == TONE_DTCS && c->dcs_inv ? "RR" : "NN",
               dcs >> 6 & 7, dcs >> 3 & 7, dcs & 7,
               c->mode == RADIO_FM && c->narrow ? "NFM" : chirp_mode_name(c->mode), ur, r1, r2);
    return n < size ? n : -1;
}
