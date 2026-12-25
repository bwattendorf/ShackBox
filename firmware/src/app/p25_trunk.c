/* P25 Phase 1 trunk following for the scanner and the P25 TRUNK card app:
 * see p25_trunk.h. Receive only: nothing here keys, transmits or touches a
 * transmit setting; it only says where to tune (through the caller's tune
 * callback, in the caller's receive mode), and every tune goes through the
 * caller's can_tune gate. The engine names no radio mode, register or
 * driver of its own, so it ports with the card app (docs/APP_PLATFORM.md
 * "The portability rule"). */
#include "p25_trunk.h"
#include "lib.h"
#include "shackbox_p25t.h"

/* ------------------------------------------------------------ parsing */

static char upper(char c)
{
    return c >= 'a' && c <= 'z' ? (char)(c - 32) : c;
}

/* @a equals @b, ignoring case; @a may be shorter only if both end */
static int eq(const char *a, const char *b)
{
    for (; *a && *b; a++, b++)
        if (upper(*a) != upper(*b))
            return 0;
    return *a == *b;
}

int p25t_parse_hz(const char *s, uint32_t *hz)
{
    uint64_t v = 0;
    int dot = 0, decimals = 0, digits = 0;

    if (!*s)
        return 0;
    for (; *s; s++) {
        if (*s == '.' && !dot) {
            dot = 1;
            continue;
        }
        if (*s < '0' || *s > '9')
            return 0;
        if (dot && ++decimals > 6) {
            if (*s != '0')
                return 0;               /* below a hertz */
            continue;
        }
        v = v * 10 + (uint64_t)(*s - '0');
        digits++;
        if (v > 0xFFFFFFFFull * 1000000ull)
            return 0;
    }
    if (!digits)
        return 0;
    if (dot)                            /* MHz with decimals -> Hz */
        for (; decimals < 6; decimals++)
            v *= 10;
    /* a bare number (no dot) is already in Hz */
    if (v > 0xFFFFFFFFull)
        return 0;
    *hz = (uint32_t)v;
    return 1;
}

int p25t_parse_nac(const char *s, uint16_t *nac)
{
    uint32_t v = 0;
    int digits = 0;

    if (s[0] == '0' && (s[1] == 'x' || s[1] == 'X'))
        s += 2;
    if (!*s)
        return 0;
    for (; *s; s++) {
        char c = upper(*s);
        int d;

        if (c >= '0' && c <= '9')
            d = c - '0';
        else if (c >= 'A' && c <= 'F')
            d = c - 'A' + 10;
        else
            return 0;
        v = v * 16 + (uint32_t)d;
        if (++digits > 3 || v > 0xFFF)
            return 0;
    }
    if (!digits)
        return 0;
    *nac = (uint16_t)v;
    return 1;
}

/* a decimal 1..65535 into *@out: 1, or 0 */
static int parse_u16(const char *s, uint16_t *out)
{
    uint32_t v = 0;
    int digits = 0;

    for (; *s; s++) {
        if (*s < '0' || *s > '9')
            return 0;
        v = v * 10 + (uint32_t)(*s - '0');
        if (++digits > 5 || v > 0xFFFF)
            return 0;
    }
    if (!digits || v == 0)
        return 0;
    *out = (uint16_t)v;
    return 1;
}

/* a decimal 0..255 into *@out: 1, or 0 */
static int parse_u8(const char *s, uint8_t *out)
{
    uint32_t v = 0;
    int digits = 0;

    for (; *s; s++) {
        if (*s < '0' || *s > '9')
            return 0;
        v = v * 10 + (uint32_t)(*s - '0');
        if (++digits > 3 || v > 255)
            return 0;
    }
    if (!digits)
        return 0;
    *out = (uint8_t)v;
    return 1;
}

/* a decimal into *@out: 1, or 0 */
static int parse_u32(const char *s, uint32_t *out)
{
    uint32_t v = 0;
    int digits = 0;

    for (; *s; s++) {
        if (*s < '0' || *s > '9')
            return 0;
        v = v * 10 + (uint32_t)(*s - '0');
        if (++digits > 9)
            return 0;
    }
    if (!digits)
        return 0;
    *out = v;
    return 1;
}

const char *p25t_why_name(int why)
{
    static const char *names[P25T_W_N] = {
        "ok", "keyword", "frequency", "out of range", "cellular band",
        "talkgroup", "list full", "NAC", "setting", "too long",
    };

    return why >= 0 && why < P25T_W_N ? names[why] : "?";
}

/* 1 for a frequency in the US cellular bands (824-849, 869-894 MHz) */
static int cell_blocked(uint32_t hz)
{
    return (hz >= 824000000u && hz <= 849000000u) ||
           (hz >= 869000000u && hz <= 894000000u);
}

void p25t_conf_clear(struct p25t_conf *c)
{
    memset(c, 0, sizeof *c);
}

/* ------------------------------------------------------------ the reader */

void p25t_rd_init(struct p25t_rd *rd, struct p25t_conf *c, int (*can_tune)(uint32_t hz))
{
    memset(rd, 0, sizeof *rd);
    rd->c = c;
    rd->can_tune = can_tune;
    rd->line = 1;
    p25t_conf_clear(c);
}

/* split @line on commas into @fields (each trimmed of leading and
 * trailing spaces), up to @max; how many. A trailing comma gives a final
 * empty field. */
static int split(char *line, char **fields, int max)
{
    int n = 0;
    char *p = line;

    while (n < max) {
        char *start, *end, *comma;

        while (*p == ' ' || *p == '\t')
            p++;
        start = p;
        while (*p && *p != ',')
            p++;
        comma = *p == ',' ? p : 0;
        end = p;
        while (end > start && (end[-1] == ' ' || end[-1] == '\t'))
            end--;
        *end = 0;                       /* terminate the field */
        fields[n++] = start;
        if (!comma)
            break;
        p = comma + 1;                  /* step past the comma we found */
    }
    return n;
}

static void note_bad(struct p25t_conf *c, int line, int why)
{
    c->bad++;
    if (c->n_first < P25T_FIRST) {
        c->first[c->n_first].line = line;
        c->first[c->n_first].why = why;
        c->n_first++;
    }
}

static int add_cc(struct p25t_rd *rd, uint32_t hz)
{
    struct p25t_conf *c = rd->c;

    if (cell_blocked(hz))
        return P25T_W_CELL;
    if (rd->can_tune && !rd->can_tune(hz))
        return P25T_W_RANGE;
    if (c->n_cc >= P25T_MAX_CC)
        return P25T_W_FULL;
    c->cc[c->n_cc++] = hz;
    return P25T_W_OK;
}

static int add_tg(struct p25t_conf *c, uint16_t tg, uint8_t prio, uint8_t deny)
{
    int i;

    for (i = 0; i < c->n_tg; i++)
        if (c->tg[i].tg == tg) {        /* replace an earlier line */
            c->tg[i].priority = prio;
            c->tg[i].deny = deny;
            return P25T_W_OK;
        }
    if (c->n_tg >= P25T_MAX_TG)
        return P25T_W_FULL;
    c->tg[c->n_tg].tg = tg;
    c->tg[c->n_tg].priority = prio;
    c->tg[c->n_tg].deny = deny;
    c->n_tg++;
    return P25T_W_OK;
}

static int set_timer(struct p25t_conf *c, const char *name, uint32_t v)
{
    if (eq(name, "HANG_MS")) {
        if (v < P25T_HANG_MIN || v > P25T_HANG_MAX)
            return P25T_W_SET;
        c->hang_ms = v;
    } else if (eq(name, "VOICE_MS")) {
        if (v < P25T_VOICE_MIN || v > P25T_VOICE_MAX)
            return P25T_W_SET;
        c->voice_ms = v;
    } else if (eq(name, "CC_LOST_MS")) {
        if (v < P25T_CCLOST_MIN || v > P25T_CCLOST_MAX)
            return P25T_W_SET;
        c->cc_lost_ms = v;
    } else if (eq(name, "DWELL_MS")) {
        if (v < P25T_DWELL_MIN || v > P25T_DWELL_MAX)
            return P25T_W_SET;
        c->dwell_ms = v;
    } else {
        return P25T_W_SET;
    }
    return P25T_W_OK;
}

static int parse_tg_line(struct p25t_conf *c, char **f, int n)
{
    uint16_t tg;
    uint8_t prio = 0, deny = 0;

    if (n < 2 || !parse_u16(f[1], &tg))
        return P25T_W_TG;
    if (n >= 3 && f[2][0]) {
        const char *a = f[2];

        if (eq(a, "DENY") || eq(a, "LOCKOUT") || eq(a, "NO") || eq(a, "N")) {
            deny = 1;
        } else if (eq(a, "ALLOW") || eq(a, "YES") || eq(a, "Y")) {
            if (n >= 4 && f[3][0] && !parse_u8(f[3], &prio))
                return P25T_W_TG;
        } else if (eq(a, "PRI") || eq(a, "PRIORITY")) {
            if (n < 4 || !parse_u8(f[3], &prio))
                return P25T_W_TG;
        } else if (!parse_u8(a, &prio)) {
            return P25T_W_TG;
        }
    }
    return add_tg(c, tg, prio, deny);
}

static void parse_line(struct p25t_rd *rd, char *line)
{
    struct p25t_conf *c = rd->c;
    char *f[5];
    int n, why;

    /* skip leading spaces to see the first non-space */
    while (*line == ' ' || *line == '\t')
        line++;
    if (!*line || *line == '#')
        return;                         /* blank or comment: not a row */

    n = split(line, f, 5);
    c->rows++;

    if (eq(f[0], "CC")) {
        uint32_t hz;

        if (n < 2 || !p25t_parse_hz(f[1], &hz))
            why = P25T_W_FREQ;
        else
            why = add_cc(rd, hz);
    } else if (eq(f[0], "TG")) {
        why = parse_tg_line(c, f, n);
    } else if (eq(f[0], "NAC")) {
        uint16_t nac;

        if (n < 2 || !p25t_parse_nac(f[1], &nac))
            why = P25T_W_NAC;
        else {
            c->nac = nac;
            why = P25T_W_OK;
        }
    } else if (eq(f[0], "UNLISTED")) {
        if (n >= 2 && (eq(f[1], "ON") || eq(f[1], "1") || eq(f[1], "YES"))) {
            c->unlisted = 1;
            why = P25T_W_OK;
        } else if (n >= 2 && (eq(f[1], "OFF") || eq(f[1], "0") || eq(f[1], "NO"))) {
            c->unlisted = 0;
            why = P25T_W_OK;
        } else {
            why = P25T_W_SET;
        }
    } else if (eq(f[0], "SET")) {
        uint32_t v;

        if (n < 3 || !parse_u32(f[2], &v))
            why = P25T_W_SET;
        else
            why = set_timer(c, f[1], v);
    } else if (eq(f[0], "NAME")) {
        /* NAME,<tg>,<text>: a talk group name. The P25 TRUNK card app reads
         * these from the same file (apps/p25trunk) to show a name beside a
         * talk group; the follower engine does not need them, so it skips
         * the line without counting it bad. */
        why = P25T_W_OK;
    } else {
        why = P25T_W_KEY;
    }

    if (why != P25T_W_OK)
        note_bad(c, rd->line, why);
}

void p25t_rd_feed(struct p25t_rd *rd, const char *p, int n)
{
    int i;

    for (i = 0; i < n; i++) {
        char ch = p[i];

        /* a UTF-8 BOM only at the very start */
        if (rd->bom < 3 && rd->len == 0 && rd->line == 1) {
            static const unsigned char bom[3] = { 0xEF, 0xBB, 0xBF };

            if ((unsigned char)ch == bom[rd->bom]) {
                rd->bom++;
                continue;
            }
            rd->bom = 3;
        }
        if (ch == '\r')
            continue;
        if (ch == '\n') {
            if (rd->over) {
                rd->c->rows++;
                note_bad(rd->c, rd->line, P25T_W_LONG);
            } else {
                rd->buf[rd->len] = 0;
                parse_line(rd, rd->buf);
            }
            rd->len = 0;
            rd->over = 0;
            rd->line++;
            continue;
        }
        if (rd->len < P25T_LINE)
            rd->buf[rd->len++] = ch;
        else
            rd->over = 1;
    }
}

void p25t_rd_end(struct p25t_rd *rd)
{
    if (rd->len == 0 && !rd->over)
        return;
    if (rd->over) {
        rd->c->rows++;
        note_bad(rd->c, rd->line, P25T_W_LONG);
    } else {
        rd->buf[rd->len] = 0;
        parse_line(rd, rd->buf);
    }
    rd->len = 0;
    rd->over = 0;
}

/* ------------------------------------------------------------ the driver */

void p25_trunk_rx_range_clear(void)
{
    sbx_p25t_rx_range_clear();
}

int p25_trunk_rx_range(uint32_t lo_hz, uint32_t hi_hz)
{
    return sbx_p25t_rx_range_add(lo_hz, hi_hz);
}

void p25_trunk_setup(struct p25_trunk *t, const struct p25t_conf *c,
                     int (*can_tune)(uint32_t hz), void (*tune)(uint32_t hz, int mode), int tune_mode)
{
    int i;

    memset(t, 0, sizeof *t);
    t->can_tune = can_tune;
    t->tune = tune;
    t->tune_mode = tune_mode;

    sbx_p25t_init();                    /* empties the follower (receive ranges too) */
    for (i = 0; i < c->n_cc; i++)
        sbx_p25t_cc_add(c->cc[i]);
    for (i = 0; i < c->n_tg; i++)
        sbx_p25t_tg_add(c->tg[i].tg, c->tg[i].priority, c->tg[i].deny);
    sbx_p25t_follow_unlisted(c->unlisted);
    sbx_p25t_set_nac(c->nac);
    sbx_p25t_set_times(c->hang_ms, c->voice_ms, c->cc_lost_ms, c->dwell_ms);
    /* the radio's receive ranges are installed after this with
     * p25_trunk_rx_range (sbx_p25t_init cleared them) */
}

void p25_trunk_start(struct p25_trunk *t, uint32_t now_ms)
{
    t->running = 1;
    sbx_p25t_start(now_ms);
}

void p25_trunk_stop(struct p25_trunk *t)
{
    t->running = 0;
    sbx_p25t_stop();
}

int p25_trunk_feed(struct p25_trunk *t, const int16_t *disc, int n, uint32_t now_ms)
{
    if (!t->running)
        return 0;
    return sbx_p25t_rx(disc, n, now_ms);
}

void p25_trunk_voice_algid(struct p25_trunk *t, int algid, int kid, uint32_t now_ms)
{
    (void)t;
    sbx_p25t_voice_algid(algid, kid, now_ms);
}

int p25_trunk_poll(struct p25_trunk *t, uint32_t now_ms)
{
    struct sbx_p25t_tune tr;

    if (!t->running)
        return 0;
    if (!sbx_p25t_poll(now_ms, &tr))
        return 0;

    /* The follower already refuses blocked bands and (when given the
     * radio's receive ranges) out-of-range grants. radio_can_tune is the
     * final, authoritative gate: a frequency the receiver cannot reach is
     * skipped and counted, never tuned. The follower keeps its model; a
     * refused voice tune returns it to the control channel on its voice
     * timeout, a refused control channel is left as it hunts the list. */
    if (t->can_tune && !t->can_tune(tr.freq_hz)) {
        t->refused++;
        return 0;
    }
    if (t->tune)
        t->tune(tr.freq_hz, t->tune_mode);
    t->tuned++;
    if (tr.kind == SBX_P25T_TUNE_VOICE)
        t->voice_tunes++;
    else
        t->control_tunes++;
    t->last_tune_hz = tr.freq_hz;
    t->last_tune_kind = tr.kind;
    return 1;
}
