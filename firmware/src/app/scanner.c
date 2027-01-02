/* SCANNER: see scanner.h. Receive only: nothing here keys or transmits. */
#include "scanner.h"
#include "lib.h"
#include "memory.h"
#include "radio.h"
#include "settings.h"

/* ------------------------------------------------------------ the list */

static char upper(char c)
{
    return c >= 'a' && c <= 'z' ? (char)(c - 32) : c;
}

static int same_name(const char *a, const char *b)
{
    for (; *a && *b; a++, b++)
        if (upper(*a) != upper(*b))
            return 0;
    return *a == *b;
}

void scanner_list_clear(struct scanner_list *l)
{
    memset(l, 0, sizeof *l);
    scanner_cfg_default(&l->cfg);
}

int scanner_parse_mode(const char *s)
{
    static const struct { const char *name; int8_t mode; } modes[] = {
        { "FM", RADIO_FM }, { "NFM", RADIO_FM }, { "AM", RADIO_AM }, { "P25", RADIO_P25 },
        { "DMR", RADIO_DMR }, { "NXDN", RADIO_NXDN96 }, { "NXDN-N", RADIO_NXDN48 },
        { "NXDN48", RADIO_NXDN48 }, { "NXDN96", RADIO_NXDN96 }, { "DV", RADIO_DV },
        { "D-STAR", RADIO_DV }, { "DSTAR", RADIO_DV }, { "YSF", RADIO_YSF },
    };

    for (unsigned i = 0; i < sizeof modes / sizeof modes[0]; i++)
        if (same_name(s, modes[i].name))
            return modes[i].mode;
    return -1;
}

int scanner_parse_hz(const char *s, uint32_t *hz)
{
    uint64_t v = 0;
    int dot = 0, decimals = 0, digits = 0;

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
        if (v > 0xFFFFFFFFull * 10)
            return 0;
        digits++;
    }
    if (!digits)
        return 0;
    if (dot) {
        while (decimals++ < 6)
            v *= 10;
    }
    if (v > 0xFFFFFFFFull || !v)
        return 0;
    *hz = (uint32_t)v;
    return 1;
}

int scanner_mode_ok(int mode)
{
    return mode == RADIO_FM || mode == RADIO_AM || mode == RADIO_P25 || mode == RADIO_DMR ||
           mode == RADIO_NXDN48 || mode == RADIO_NXDN96 || mode == RADIO_DV || mode == RADIO_YSF;
}

const char *scanner_why_name(int why)
{
    static const char *const names[SCNR_W_N] = {
        "ok", "frequency", "range", "mode", "too many groups", "priority/lockout", "list full", "too long",
        "cellular", "SET", "code",
    };

    return why >= 0 && why < SCNR_W_N ? names[why] : "?";
}

int scanner_hz_blocked(uint32_t hz)
{
    return (hz >= 824000000u && hz <= 849000000u) || (hz >= 869000000u && hz <= 894000000u);
}

/* @s as a number in @base (10 or 16, "0x" taken in 16) up to @max: 1 and
 * *@v, or 0 */
static int number(const char *s, int base, uint32_t max, uint32_t *v)
{
    uint32_t n = 0;
    int digits = 0;

    if (base == 16 && s[0] == '0' && upper(s[1]) == 'X')
        s += 2;
    for (; *s; s++) {
        char c = upper(*s);
        uint32_t d;

        if (c >= '0' && c <= '9')
            d = (uint32_t)(c - '0');
        else if (base == 16 && c >= 'A' && c <= 'F')
            d = (uint32_t)(c - 'A' + 10);
        else
            return 0;
        n = n * (uint32_t)base + d;
        if (n > max || ++digits > 8)
            return 0;
    }
    if (!digits)
        return 0;
    *v = n;
    return 1;
}

int scanner_parse_code(int mode, const char *s, uint16_t *code)
{
    uint32_t v, ts = 0;
    char cc[8];
    int k = 0;

    *code = 0;
    if (!*s)
        return 1;
    if (mode == RADIO_P25) {
        if (!number(s, 16, 0xFFF, &v))
            return 0;
    } else if (mode == RADIO_DMR) {
        while (*s && *s != '/' && k < (int)sizeof cc - 1)
            cc[k++] = *s++;
        cc[k] = 0;
        if (!number(cc, 10, 15, &v))
            return 0;
        if (*s == '/' && (!number(s + 1, 10, 2, &ts) || !ts))
            return 0;
        if (*s && *s != '/')
            return 0;                   /* too long */
        v |= ts << 4;
    } else if (mode == RADIO_NXDN48 || mode == RADIO_NXDN96) {
        if (!number(s, 10, 63, &v) || !v)
            return 0;
    } else {
        return 0;
    }
    *code = (uint16_t)(SCNR_CODE_ON | v);
    return 1;
}

uint16_t scanner_code_heard(int mode, int x1, int x2)
{
    if (mode == RADIO_P25)
        return (uint16_t)(SCNR_CODE_ON | ((unsigned)(x1 & 0xF) << 8) | (unsigned)(x2 & 0xFF));
    if (mode == RADIO_DMR && x2 >= 0 && x2 <= 15 && (x1 == 1 || x1 == 2))
        return (uint16_t)(SCNR_CODE_ON | (unsigned)x1 << 4 | (unsigned)x2);
    if ((mode == RADIO_NXDN48 || mode == RADIO_NXDN96) && x1 >= 1 && x1 <= 63)
        return (uint16_t)(SCNR_CODE_ON | (unsigned)x1);
    return 0;
}

int scanner_code_match(int mode, uint16_t want, uint16_t heard)
{
    if (!(want & SCNR_CODE_ON) || !(heard & SCNR_CODE_ON))
        return 1;
    if (mode == RADIO_DMR)              /* the colour code, and the timeslot if one is set */
        return (want & 15) == (heard & 15) && (!(want & 0x30) || (want & 0x30) == (heard & 0x30));
    return (want & 0xFFF) == (heard & 0xFFF);
}

int scanner_code_text(char *out, int mode, uint16_t code)
{
    unsigned v = code & 0xFFFu;

    out[0] = 0;
    if (!(code & SCNR_CODE_ON))
        return 0;
    if (mode == RADIO_P25)
        return format(out, SCNR_CODE_TEXT, "NAC %03X", v);
    if (mode == RADIO_DMR)
        return v >> 4 & 3 ? format(out, SCNR_CODE_TEXT, "CC %u TS %u", v & 15u, v >> 4 & 3u)
                          : format(out, SCNR_CODE_TEXT, "CC %u", v & 15u);
    if (mode == RADIO_NXDN48 || mode == RADIO_NXDN96)
        return format(out, SCNR_CODE_TEXT, "RAN %u", v & 63u);
    return 0;
}

int scanner_kind(int mode, uint32_t syncs, uint32_t voice, uint32_t ms)
{
    if (mode != RADIO_P25 && mode != RADIO_DMR && mode != RADIO_NXDN48 && mode != RADIO_NXDN96)
        return SCNR_K_NONE;
    if (voice)
        return SCNR_K_VOICE;
    if (syncs)
        return SCNR_K_DATA;
    return ms >= SCNR_NOSYNC_MS ? SCNR_K_NOSYNC : SCNR_K_NONE;
}

const char *scanner_kind_name(int kind)
{
    static const char *const names[SCNR_K_N] = { "", "voice", "data", "nosync" };

    return kind >= 0 && kind < SCNR_K_N ? names[kind] : "";
}

/* 1, 0, or -1 if not a flag */
static int flag(const char *s)
{
    if (!*s || same_name(s, "0") || same_name(s, "N") || same_name(s, "NO"))
        return 0;
    if (same_name(s, "1") || same_name(s, "Y") || same_name(s, "YES"))
        return 1;
    return -1;
}

/* @s's fields in place (comma between, "..." with "" a quote), blanks
 * round each trimmed: how many (at most @max) */
static int split(char *s, char **f, int max)
{
    int n = 0;

    for (;;) {
        char *w;

        while (*s == ' ' || *s == '\t')
            s++;
        w = s;
        if (n < max)
            f[n] = w;
        if (*s == '"') {
            s++;
            while (*s) {
                if (*s == '"' && s[1] == '"') {
                    *w++ = '"';
                    s += 2;
                } else if (*s == '"') {
                    s++;
                    break;
                } else {
                    *w++ = *s++;
                }
            }
            while (*s && *s != ',')
                s++;
        } else {
            char *start = w;

            while (*s && *s != ',')
                *w++ = *s++;
            while (w > start && (w[-1] == ' ' || w[-1] == '\t'))
                w--;
        }
        n++;
        if (!*s) {
            *w = 0;
            return n < max ? n : max;
        }
        *w = 0;                         /* w never passes s: the comma's place at most */
        s++;
    }
}

/* the group named @g (capitals, cut; "" OTHER): its index, added if new;
 * -1 if there are SCNR_GROUPS already */
int scanner_group_add(struct scanner_list *l, const char *g)
{
    char name[SCNR_GNAME + 1];
    int n = 0;

    for (; *g && n < SCNR_GNAME; g++)
        if (*g >= ' ' && *g <= '~')
            name[n++] = upper(*g);
    name[n] = 0;
    if (!n)
        strcpy(name, "OTHER");
    for (int i = l->g0; i < l->n_groups; i++)
        if (!strcmp(l->group[i], name))
            return i;
    if (l->n_groups - l->g0 >= SCNR_GROUPS || l->n_groups >= SCNR_ALL_GROUPS)
        return -1;
    strcpy(l->group[l->n_groups], name);
    return l->n_groups++;
}

static void bad(struct scanner_list *l, int line, int why)
{
    l->bad++;
    if (l->n_first < SCNR_FIRST) {
        l->first[l->n_first].line = line;
        l->first[l->n_first].why = why;
        l->n_first++;
    }
}

/* one line with a channel on it: SCNR_W_OK, it is in @l; else why not */
static int row(struct scanner_rd *rd, char *s)
{
    struct scanner_list *l = rd->l;
    struct scanner_ch c;
    char *f[7] = { "", "", "", "", "", "", "" };
    int n, mode, pri, lock, g, k = 0, auto_ = 0;
    uint16_t code;

    if (l->n - l->c0 >= SCNR_MAX_CH || l->n >= SCNR_LISTS_CH)
        return SCNR_W_FULL;
    n = split(s, f, 7);
    for (int i = n; i < 7; i++)
        f[i] = "";
    memset(&c, 0, sizeof c);
    if (!scanner_parse_hz(f[0], &c.hz))
        return SCNR_W_FREQ;
    if (scanner_hz_blocked(c.hz))
        return SCNR_W_CELL;
    if (rd->can_tune && !rd->can_tune(c.hz))
        return SCNR_W_RANGE;
    if (same_name(f[1], "AUTO") || same_name(f[1], "DIGITAL")) {
        auto_ = 1;                      /* the decoders tried in turn, P25 first */
        mode = RADIO_P25;
        if (*f[6])
            return SCNR_W_CODE;         /* a code is for one mode */
    } else if ((mode = scanner_parse_mode(f[1])) < 0) {
        return SCNR_W_MODE;
    }
    if (!scanner_parse_code(mode, f[6], &code))
        return SCNR_W_CODE;
    pri = flag(f[4]);
    lock = flag(f[5]);
    if (pri < 0 || lock < 0)
        return SCNR_W_FLAG;
    if ((g = scanner_group_add(l, f[3])) < 0)
        return SCNR_W_GROUP;
    c.mode = (int8_t)mode;
    c.group = (uint8_t)g;
    c.flags = (uint8_t)((pri ? SCNR_PRI : 0) | (lock ? SCNR_LOCK : 0) | (auto_ ? SCNR_AUTO : 0));
    for (const char *p = f[2]; *p && k < SCNR_NAME; p++)
        if (*p >= ' ' && *p <= '~')
            c.name[k++] = *p;
    c.name[k] = 0;
    l->code[l->n] = code;
    l->ch[l->n++] = c;
    return SCNR_W_OK;
}

/* a SET line (its first field SET, in any capitals): SCNR_W_OK, the time
 * set in the list's cfg; else SCNR_W_SET */
static int set_line(struct scanner_list *l, char *s)
{
    static const struct {
        const char *name;
        uint32_t lo, hi, unit;
        uint8_t zero_ok;                /* 0 is taken too (below lo) */
        uint8_t which;
    } sets[] = {
        { "DWELL_MS", 50, 5000, 1, 0, 0 },
        { "RESUME_S", 0, 60, 1000, 0, 1 },
        { "PRIORITY_S", 1, 60, 1000, 0, 2 },
        { "BUSY_S", 10, 3600, 1000, 1, 3 },
        { "SKIP_S", 5, 3600, 1000, 0, 4 },
    };
    char *f[4] = { "", "", "", "" };
    int n = split(s, f, 4);
    uint32_t v;

    if (n != 3)
        return SCNR_W_SET;
    for (unsigned i = 0; i < sizeof sets / sizeof sets[0]; i++) {
        if (!same_name(f[1], sets[i].name))
            continue;
        if (!number(f[2], 10, 3600000, &v) || ((v < sets[i].lo || v > sets[i].hi) && !(v == 0 && sets[i].zero_ok)))
            return SCNR_W_SET;
        v *= sets[i].unit;
        switch (sets[i].which) {
        case 0: l->cfg.dwell_ms = v; break;
        case 1: l->cfg.resume_ms = v; break;
        case 2: l->cfg.pri_ms = v; break;
        case 3: l->cfg.busy_ms = v; break;
        default: l->cfg.skip_ms = v; break;
        }
        return SCNR_W_OK;
    }
    return SCNR_W_SET;
}

/* @s starts with the word SET and a comma */
static int is_set(const char *s)
{
    return upper(s[0]) == 'S' && upper(s[1]) == 'E' && upper(s[2]) == 'T' && (s[3] == ',' || s[3] == ' ');
}

static void line_end(struct scanner_rd *rd)
{
    char *s = rd->buf;
    int why;

    rd->buf[rd->len] = 0;
    while (*s == ' ' || *s == '\t')
        s++;
    if (!rd->over && (!*s || *s == '#'))
        goto next;
    if (!rd->over) {                    /* the header, in any capitals */
        int i = 0;

        while (i < 9 && s[i] && upper(s[i]) == "FREQUENCY"[i])
            i++;
        if (i == 9 && (s[9] == ',' || !s[9]))
            goto next;
    }
    if (!rd->over && is_set(s)) {
        if ((why = set_line(rd->l, s)))
            bad(rd->l, rd->line, why);
        goto next;
    }
    rd->l->rows++;
    why = rd->over ? SCNR_W_LONG : row(rd, s);
    if (why)
        bad(rd->l, rd->line, why);
next:
    rd->line++;
    rd->len = 0;
    rd->over = 0;
}

void scanner_rd_more(struct scanner_rd *rd, struct scanner_list *l, int (*can_tune)(uint32_t hz))
{
    memset(rd, 0, sizeof *rd);
    rd->l = l;
    rd->can_tune = can_tune;
    rd->line = 1;
}

void scanner_rd_init(struct scanner_rd *rd, struct scanner_list *l, int (*can_tune)(uint32_t hz))
{
    scanner_rd_more(rd, l, can_tune);
    scanner_list_clear(l);
}

void scanner_rd_feed(struct scanner_rd *rd, const char *p, int n)
{
    static const char bom[3] = { (char)0xEF, (char)0xBB, (char)0xBF };

    for (int i = 0; i < n; i++) {
        char c = p[i];

        if (rd->bom >= 0 && rd->bom < 3 && rd->line == 1) {
            if (c == bom[rd->bom] && rd->len == 0) {
                rd->bom++;
                continue;
            }
            rd->bom = -1;
        }
        if (c == '\n') {
            line_end(rd);
            continue;
        }
        if (c == '\r')
            continue;
        if (rd->len < SCNR_LINE)
            rd->buf[rd->len++] = c;
        else
            rd->over = 1;
    }
}

void scanner_rd_end(struct scanner_rd *rd)
{
    if (rd->len || rd->over)
        line_end(rd);
}

int scanner_list_from_mem(struct scanner_list *l, int (*get)(int ch, struct mem_ch *out), int n_mem)
{
    scanner_list_clear(l);
    for (int i = 0; i < n_mem && l->n < SCNR_MAX_CH; i++) {
        struct mem_ch m;
        struct scanner_ch *c;

        if (!get(i, &m) || !scanner_mode_ok(m.mode) || scanner_hz_blocked(m.hz))
            continue;
        if (!l->n_groups)
            scanner_group_add(l, "MEMORY");
        c = &l->ch[l->n++];
        memset(c, 0, sizeof *c);
        c->hz = m.hz;
        c->mode = m.mode;
        memcpy(c->name, m.name, SCNR_NAME);
        c->name[SCNR_NAME] = 0;
    }
    return l->n;
}

/* ------------------------------------------------------------ the other sources */

void scanner_group_by_band(struct scanner_list *l)
{
    static const struct { uint32_t lo, hi; const char *name; } bands[SCNR_GROUPS] = {
        { 0, 29999999u, "HF" }, { 30000000u, 107999999u, "LOW VHF" }, { 108000000u, 136999999u, "AIR" },
        { 144000000u, 148000000u, "2 M" }, { 162400000u, 162550000u, "WX" },
        { 137000000u, 399999999u, "VHF" }, { 420000000u, 450000000u, "70 CM" }, { 400000000u, 0xFFFFFFFFu, "UHF" },
    };                                  /* the first that holds it */
    int8_t g[SCNR_GROUPS];

    l->n_groups = 0;
    memset(l->group, 0, sizeof l->group);
    for (int b = 0; b < SCNR_GROUPS; b++)
        g[b] = -1;
    for (int pass = 0; pass < 2; pass++) {      /* the groups there are, in order; then each channel's */
        for (int i = 0; i < l->n; i++) {
            int b = 0;

            while (b < SCNR_GROUPS - 1 && (l->ch[i].hz < bands[b].lo || l->ch[i].hz > bands[b].hi))
                b++;
            if (pass)
                l->ch[i].group = (uint8_t)g[b];
            else
                g[b] = 0;
        }
        for (int b = 0; !pass && b < SCNR_GROUPS; b++)
            if (!g[b])
                g[b] = (int8_t)scanner_group_add(l, bands[b].name);
    }
}

int scanner_ch_add(struct scanner_list *l, uint32_t hz, int mode, const char *name, const char *group)
{
    struct scanner_ch *c;
    int g, k = 0;

    if (l->n_bands || l->n >= SCNR_ALL_CH || !scanner_mode_ok(mode) || scanner_hz_blocked(hz) ||
        (g = scanner_group_add(l, group)) < 0)
        return -1;
    c = &l->ch[l->n];
    memset(c, 0, sizeof *c);
    l->code[l->n++] = 0;
    c->hz = hz;
    c->mode = (int8_t)mode;
    c->group = (uint8_t)g;
    for (; name[k] && k < SCNR_NAME; k++)
        c->name[k] = name[k];
    return 0;
}

int scanner_band_add(struct scanner_list *l, uint32_t lo, uint32_t step3, int n, int mode, const char *group)
{
    struct scanner_band *b;
    int g, total = 0;

    for (int i = 0; i < l->n_bands; i++)
        total += l->band[i].n;
    if (l->n_bands >= SCNR_BANDS || n < 1 || n > SCNR_BAND_CH - total || !step3 || !scanner_mode_ok(mode) ||
        (g = scanner_group_add(l, group)) < 0)
        return -1;
    b = &l->band[l->n_bands++];
    b->lo = lo;
    b->step3 = step3;
    b->n = (uint16_t)n;
    b->mode = (int8_t)mode;
    b->group = (uint8_t)g;
    l->n += n;
    return 0;
}

/* how many of @l's channels are in ch[]; the rest are the bands' */
static int written(const struct scanner_list *l)
{
    int n = l->n;

    for (int b = 0; b < l->n_bands; b++)
        n -= l->band[b].n;
    return n;
}

/* channel @i of @l, a band's: its band, and *@k its place in it */
static const struct scanner_band *band_of(const struct scanner_list *l, int i, int *k)
{
    const struct scanner_band *b = l->band;

    for (i -= written(l); i >= b->n; b++)
        i -= b->n;
    *k = i;
    return b;
}

/* channel @i's frequency, group and lockout, wherever it is */
static uint32_t hz_at(const struct scanner_list *l, int i)
{
    const struct scanner_band *b;
    int k;

    if (i < written(l))
        return l->ch[i].hz;
    b = band_of(l, i, &k);
    return b->lo + (uint32_t)((uint64_t)b->step3 * (unsigned)k / 3u);
}

static int group_at(const struct scanner_list *l, int i)
{
    int k;

    return i < written(l) ? l->ch[i].group : band_of(l, i, &k)->group;
}

static int mode_at(const struct scanner_list *l, int i)
{
    int k;

    return i < written(l) ? scanner_ch_mode(&l->ch[i]) : band_of(l, i, &k)->mode;
}

/* one whose mode is found on the air */
static int is_auto(const struct scanner_list *l, int i)
{
    return i >= 0 && i < written(l) && (l->ch[i].flags & SCNR_AUTO);
}

static int locked_at(const struct scanner_list *l, int i)
{
    int k = i - written(l);

    return k < 0 ? (l->ch[i].flags & SCNR_LOCK) != 0 : l->band_lock[k / 8] >> k % 8 & 1;
}

/* ------------------------------------------------------------ a list of several parts */

static uint16_t ch_sig(const struct scanner_list *l, int c0, int n, int g0);
static uint16_t names_sig(const struct scanner_list *l, int g0, int n);

int scanner_from_begin(struct scanner_list *l, int id, const char *name)
{
    struct scanner_from *f = &l->from[l->n_from];

    if (l->n_from >= SCNR_FROMS)
        return -1;
    memset(f, 0, sizeof *f);
    format(f->name, sizeof f->name, "%s", name);
    f->id = (uint8_t)id;
    l->g0 = l->n_groups;
    l->c0 = l->n;
    f->g0 = (uint8_t)l->g0;
    f->c0 = (uint16_t)l->c0;
    f->bad = (uint16_t)l->bad;
    scanner_cfg_default(&l->cfg);       /* the SET lines are this part's alone */
    return 0;
}

void scanner_from_end(struct scanner_list *l)
{
    struct scanner_from *f = &l->from[l->n_from];

    f->n_g = (uint8_t)(l->n_groups - l->g0);
    f->n = f->n_c = (uint16_t)(l->n - l->c0);
    f->bad = (uint16_t)(l->bad - f->bad);
    f->cfg = l->cfg;
    f->list_sig = ch_sig(l, f->c0, f->n_c, f->g0);
    f->group_sig = names_sig(l, f->g0, f->n_g);
    for (int g = l->g0; g < l->n_groups; g++)
        l->group_from[g] = (uint8_t)l->n_from;
    l->n_from++;
    scanner_cfg_default(&l->cfg);
}

void scanner_from_drop(struct scanner_list *l)
{
    l->n = l->c0;
    memset(l->group[l->g0], 0, (unsigned)(l->n_groups - l->g0) * sizeof l->group[0]);
    l->n_groups = l->g0;
    l->bad = l->from[l->n_from].bad;
    memset(&l->code[l->c0], 0, (unsigned)(SCNR_ALL_CH - l->c0) * sizeof l->code[0]);
    scanner_cfg_default(&l->cfg);
}

const struct scanner_from *scanner_from_id(const struct scanner_list *l, int id)
{
    for (int i = 0; i < l->n_from; i++)
        if (l->from[i].id == id)
            return &l->from[i];
    return 0;
}

const struct scanner_from *scanner_from_group(const struct scanner_list *l, int g)
{
    return l->n_from && g >= 0 && g < l->n_groups ? &l->from[l->group_from[g]] : 0;
}

/* channels @a and @b of ch[] are one: where, how and with what code */
static int same_ch(const struct scanner_list *l, int a, int b)
{
    const struct scanner_ch *x = &l->ch[a], *y = &l->ch[b];

    return x->hz == y->hz && l->code[a] == l->code[b] && !((x->flags ^ y->flags) & SCNR_AUTO) &&
           (x->flags & SCNR_AUTO || x->mode == y->mode);        /* (AUTO: mode is the one found last) */
}

/* channel @i, a band's, is ch[@c]'s */
static int same_band_ch(const struct scanner_list *l, int i, int c)
{
    return l->ch[c].hz == hz_at(l, i) && !l->code[c] && !(l->ch[c].flags & SCNR_AUTO) && l->ch[c].mode == mode_at(l, i);
}

static int twin_at(const struct scanner_list *l, int i)
{
    int k = i - written(l);

    return k < 0 ? (l->ch[i].flags & SCNR_TWIN) != 0 : l->band_twin[k / 8] >> k % 8 & 1;
}

/* the band's channel that is ch[@c]'s too, or -1 (the sets' bands do not
 * overlap: one at most) */
static int band_copy(const struct scanner_list *l, int c)
{
    int at = written(l);

    for (int b = 0; b < l->n_bands; at += l->band[b++].n) {
        const struct scanner_band *d = &l->band[b];
        uint64_t n;

        if (l->ch[c].hz < d->lo)
            continue;
        n = ((uint64_t)(l->ch[c].hz - d->lo) * 3u + d->step3 / 2u) / d->step3;
        if (n < d->n && same_band_ch(l, at + (int)n, c))
            return at + (int)n;
    }
    return -1;
}

int scanner_list_twins(struct scanner_list *l)
{
    int w = written(l), twins = 0;

    memset(l->band_twin, 0, sizeof l->band_twin);
    for (int i = 0; i < w; i++)
        l->ch[i].flags &= (uint8_t)~SCNR_TWIN;
    for (int i = 0; l->n_from > 1 && i < w; i++) {
        int k = 0, b = band_copy(l, i) - w;

        /* (twice in one list is as the list says: both, as before) */
        while (k < i && (l->group_from[l->ch[k].group] == l->group_from[l->ch[i].group] || !same_ch(l, i, k)))
            k++;
        if (k < i) {
            l->ch[i].flags |= SCNR_TWIN;
            l->ch[k].flags |= SCNR_TWIN;
            twins++;
        }
        if (b >= 0) {
            twins += !(l->band_twin[b / 8] >> b % 8 & 1);
            l->band_twin[b / 8] |= (uint8_t)(1u << b % 8);
            l->ch[i].flags |= SCNR_TWIN;
        }
    }
    return twins;
}

/* ------------------------------------------------------------ kept between starts */

/* FNV-1a, 32 bits */
static uint32_t fnv(uint32_t h, const void *p, int n)
{
    const uint8_t *b = p;

    while (n-- > 0)
        h = (h ^ *b++) * 16777619u;
    return h;
}

static uint16_t fold(uint32_t h)
{
    uint16_t v = (uint16_t)(h ^ h >> 16);

    return v ? v : 1;                   /* 0 is nothing saved */
}

/* of the @n channels from @c0 on (past those written out: only their
 * number), their groups counted from @g0 */
static uint16_t ch_sig(const struct scanner_list *l, int c0, int n, int g0)
{
    uint32_t h = 2166136261u;
    uint8_t b[8];

    n = n < 0 ? 0 : n > SCNR_MAX_CH ? SCNR_MAX_CH : n;

    b[0] = (uint8_t)n;
    b[1] = (uint8_t)(n >> 8);
    h = fnv(h, b, 2);
    for (int i = c0; i < c0 + n && i < written(l); i++) {
        const struct scanner_ch *c = &l->ch[i];

        for (int k = 0; k < 4; k++)
            b[k] = (uint8_t)(c->hz >> 8 * k);
        /* an AUTO channel's mode changes as it is found: AUTO counts */
        b[4] = c->flags & SCNR_AUTO ? 0xA5 : (uint8_t)c->mode;
        b[5] = (uint8_t)(c->group - g0);
        b[6] = c->flags & (SCNR_PRI | SCNR_LOCK | SCNR_AUTO);
        h = fnv(h, b, 7);
        if (l->code[i]) {               /* none: the same as before codes were read */
            b[0] = (uint8_t)l->code[i];
            b[1] = (uint8_t)(l->code[i] >> 8);
            h = fnv(h, b, 2);
        }
    }
    return fold(h);
}

uint16_t scanner_list_sig(const struct scanner_list *l)
{
    return ch_sig(l, 0, l->n, 0);
}

/* a group name's length, never past its room */
static int name_len(const char *s)
{
    int n = 0;

    while (n < SCNR_GNAME && s[n])
        n++;
    return n;
}

static uint16_t names_sig(const struct scanner_list *l, int g0, int n)
{
    uint32_t h = 2166136261u;
    uint8_t b;

    n = n < 0 ? 0 : n > SCNR_GROUPS ? SCNR_GROUPS : n;
    b = (uint8_t)n;
    h = fnv(h, &b, 1);
    for (int g = g0; g < g0 + n; g++)
        h = fnv(h, l->group[g], name_len(l->group[g]) + 1);
    return fold(h);
}

uint16_t scanner_group_sig(const struct scanner_list *l)
{
    return names_sig(l, 0, l->n_groups);
}

/* the groups and lockouts of part @f: into *@off and @lock[], and back
 * (each only where the signature it was made with is the part's) */
static void part_get(const struct scanner *s, const struct scanner_from *f, uint8_t *off, uint8_t *lock)
{
    *off = 0;
    memset(lock, 0, SCNR_LOCK_BYTES);
    for (int g = 0; g < f->n_g && g < SCNR_GROUPS; g++)
        if (!s->on[f->g0 + g])
            *off |= (uint8_t)(1u << g);
    for (int i = 0; i < f->n_c && i < SCNR_MAX_CH; i++)
        if (s->l->ch[f->c0 + i].flags & SCNR_LOCK)
            lock[i / 8] |= (uint8_t)(1u << i % 8);
}

static int part_apply(struct scanner *s, const struct scanner_from *f, uint16_t group_sig, uint8_t off, uint16_t lock_sig,
                      const uint8_t *lock)
{
    int took = 0;

    if (group_sig && group_sig == f->group_sig) {
        for (int g = 0; g < f->n_g && g < SCNR_GROUPS; g++)
            s->on[f->g0 + g] = !(off >> g & 1);
        took |= SCNR_SAVED_GROUPS;
    }
    if (lock_sig && lock_sig == f->list_sig) {
        for (int i = 0; i < f->n_c && i < SCNR_MAX_CH; i++) {
            if (lock[i / 8] >> i % 8 & 1)
                s->l->ch[f->c0 + i].flags |= SCNR_LOCK;
            else
                s->l->ch[f->c0 + i].flags &= (uint8_t)~SCNR_LOCK;
        }
        took |= SCNR_SAVED_LOCKS;
    }
    return took;
}

/* a list not made of parts, as one */
static struct scanner_from whole(const struct scanner *s)
{
    struct scanner_from f = { .n_g = (uint8_t)s->l->n_groups, .n_c = (uint16_t)written(s->l),
                              .list_sig = s->list_sig, .group_sig = s->group_sig };

    return f;
}

void scanner_saved_get(const struct scanner *s, struct scanner_saved *out)
{
    struct scanner_from f = whole(s);

    memset(out, 0, sizeof *out);
    out->lock_sig = s->list_sig;
    out->group_sig = s->group_sig;
    part_get(s, &f, &out->groups_off, out->lock);
}

int scanner_saved_apply(struct scanner *s, const struct scanner_saved *in)
{
    struct scanner_from f = whole(s);

    return part_apply(s, &f, in->group_sig, in->groups_off, in->lock_sig, in->lock);
}

void scanner_from_get(const struct scanner *s, const struct scanner_from *f, struct scanner_lkeep *out)
{
    out->lock_sig = f->list_sig;
    out->group_sig = f->group_sig;
    part_get(s, f, &out->groups_off, out->lock);
}

int scanner_from_apply(struct scanner *s, const struct scanner_from *f, const struct scanner_lkeep *in)
{
    return part_apply(s, f, in->group_sig, in->groups_off, in->lock_sig, in->lock);
}

int scanner_list_name_ok(const char *name)
{
    int n = 0;

    for (; name[n]; n++)
        if (n >= SCNR_LIST_NAME || !((name[n] >= 'A' && name[n] <= 'Z') || (name[n] >= '0' && name[n] <= '9') ||
                                     name[n] == '_' || name[n] == '-' || name[n] == '~'))
            return 0;
    return n > 0;
}

void scanner_keep_first(struct scanner_keep *k, const struct scanner_saved *sv)
{
    memset(k, 0, sizeof *k);
    k->n = 1;
    strcpy(k->l[0].name, SCNR_LIST_FIRST);
    k->l[0].on = 1;
    k->l[0].groups_off = sv->groups_off;
    k->l[0].lock_sig = sv->lock_sig;
    k->l[0].group_sig = sv->group_sig;
    memcpy(k->l[0].lock, sv->lock, sizeof k->l[0].lock);
}

int scanner_keep_find(const struct scanner_keep *k, const char *name)
{
    for (int i = 0; i < k->n; i++)
        if (!strcmp(k->l[i].name, name))
            return i;
    return -1;
}

int scanner_keep_on(const struct scanner_keep *k)
{
    int n = 0;

    for (int i = 0; i < k->n; i++)
        n += k->l[i].on != 0;
    return n;
}

int scanner_keep_add(struct scanner_keep *k, const char *name)
{
    int at = 1;

    if (!scanner_list_name_ok(name) || !k->n || k->n >= SCNR_LISTS || scanner_keep_find(k, name) >= 0)
        return -1;
    while (at < k->n && strcmp(k->l[at].name, name) < 0)
        at++;
    memmove(&k->l[at + 1], &k->l[at], (unsigned)(k->n - at) * sizeof k->l[0]);
    memset(&k->l[at], 0, sizeof k->l[at]);
    strcpy(k->l[at].name, name);
    k->n++;
    return at;
}

void scanner_keep_drop(struct scanner_keep *k, int i)
{
    if (i < 1 || i >= k->n)
        return;
    k->n--;
    memmove(&k->l[i], &k->l[i + 1], (unsigned)(k->n - i) * sizeof k->l[0]);
    memset(&k->l[k->n], 0, sizeof k->l[0]);
}

int scanner_keep_text(char *out, int size, const struct scanner_keep *k)
{
    static const char hex[] = "0123456789ABCDEF";
    char lock[2 * SCNR_LOCK_BYTES + 1];
    int n = format(out, size, "# ShackBox's own: the scan lists that are on\r\nSETS,%u\r\n", (unsigned)k->sets);

    for (int i = 0; i < k->n; i++) {
        const struct scanner_lkeep *l = &k->l[i];

        for (int b = 0; b < SCNR_LOCK_BYTES; b++) {
            lock[2 * b] = hex[l->lock[b] >> 4];
            lock[2 * b + 1] = hex[l->lock[b] & 15];
        }
        lock[2 * SCNR_LOCK_BYTES] = 0;
        n += format(out + n, size - n, "LIST,%s,%u,%u,%u,%u,%s\r\n", l->name, l->on ? 1u : 0u, (unsigned)l->group_sig,
                    (unsigned)l->groups_off, (unsigned)l->lock_sig, lock);
    }
    return n;
}

/* a line of it (its end cut) into @k: 0 not one, 2 SCANNER's, 1 another */
static int keep_line(struct scanner_keep *k, char *t)
{
    struct scanner_lkeep l;
    char *f[8];
    uint32_t v[4];
    int n = split(t, f, 8), i;

    if (n == 2 && !strcmp(f[0], "SETS") && number(f[1], 10, 0xFFFF, &v[0])) {
        k->sets = (uint16_t)v[0];
        return 1;
    }
    if (n != 7 || strcmp(f[0], "LIST") || !scanner_list_name_ok(f[1]) || !number(f[2], 10, 1, &v[0]) ||
        !number(f[3], 10, 0xFFFF, &v[1]) || !number(f[4], 10, 0xFF, &v[2]) || !number(f[5], 10, 0xFFFF, &v[3]) ||
        strlen(f[6]) != 2 * SCNR_LOCK_BYTES)
        return 0;
    memset(&l, 0, sizeof l);
    strcpy(l.name, f[1]);
    l.on = (uint8_t)v[0];
    l.group_sig = (uint16_t)v[1];
    l.groups_off = (uint8_t)v[2];
    l.lock_sig = (uint16_t)v[3];
    for (int b = 0; b < SCNR_LOCK_BYTES; b++) {
        char h[3] = { f[6][2 * b], f[6][2 * b + 1], 0 };

        if (!number(h, 16, 0xFF, &v[0]))
            return 0;
        l.lock[b] = (uint8_t)v[0];
    }
    i = !strcmp(l.name, SCNR_LIST_FIRST) ? 0 : scanner_keep_add(k, l.name);
    if (i < 0)
        return 0;
    k->l[i] = l;
    return i ? 1 : 2;
}

int scanner_keep_read(struct scanner_keep *k, const char *text, int n)
{
    struct scanner_keep got;
    struct scanner_saved none;
    char t[SCNR_LINE + 1];
    int len = 0, first = 0;             /* SCANNER's line was there */

    memset(&none, 0, sizeof none);
    scanner_keep_first(&got, &none);
    for (int i = 0; i <= n; i++) {
        if (i < n && text[i] != '\n' && text[i] != '\r') {
            if (len < SCNR_LINE)
                t[len++] = text[i];
            continue;
        }
        t[len] = 0;
        len = 0;
        first |= keep_line(&got, t) == 2;
    }
    if (first)
        *k = got;
    return first;
}

_Static_assert(sizeof ((struct settings *)0)->scan_lock == SCNR_LOCK_BYTES, "a lockout bit for every channel");

void scanner_saved_load(struct scanner_saved *sv, const struct settings *set)
{
    memset(sv, 0, sizeof *sv);
    sv->lock_sig = set->scan_lock_sig;
    sv->group_sig = set->scan_group_sig;
    sv->groups_off = set->scan_groups_off;
    memcpy(sv->lock, set->scan_lock, sizeof sv->lock);
    sv->src.kind = set->scan_src;
    sv->src.mode = (int8_t)(set->scan_band_mode - 1);   /* 0: none saved */
    sv->src.lo = set->scan_band_lo;
    sv->src.hi = set->scan_band_hi;
    sv->src.step3 = set->scan_band_step3;
}

void scanner_saved_store(struct settings *set, const struct scanner_saved *sv)
{
    set->scan_lock_sig = sv->lock_sig;
    set->scan_group_sig = sv->group_sig;
    set->scan_groups_off = sv->groups_off;
    memcpy(set->scan_lock, sv->lock, sizeof set->scan_lock);
    set->scan_src = sv->src.kind;
    set->scan_band_mode = (uint8_t)(sv->src.mode + 1);
    set->scan_band_lo = sv->src.lo;
    set->scan_band_hi = sv->src.hi;
    set->scan_band_step3 = sv->src.step3;
}

/* ------------------------------------------------------------ the scan */

void scanner_cfg_default(struct scanner_cfg *c)
{
    c->pri_ms = SCNR_PRI_MS;
    c->busy_ms = SCNR_BUSY_MS;
    c->skip_ms = SCNR_SKIP_MS;
    c->resume_ms = SCNR_RESUME_MS;
    c->dwell_ms = SCNR_DWELL_MS;
}

static int after(uint32_t now, uint32_t t)
{
    return (int32_t)(now - t) >= 0;
}

static int skipped(const struct scanner *s, int i, uint32_t now)
{
    for (int k = 0; k < SCNR_SKIPS; k++)
        if (s->skip_ch[k] == i && !after(now, s->skip_until[k]))
            return 1;
    return 0;
}

/* channel @i is in another part too, and is not scanned as this one's:
 * locked out there, or that part is before this one and its group on */
static int covered(const struct scanner *s, int i)
{
    const struct scanner_list *l = s->l;
    int w = written(l), b;

    if (!twin_at(l, i))
        return 0;
    for (int c = 0; c < w; c++)
        if (c != i && (i < w ? same_ch(l, i, c) : same_band_ch(l, i, c)) &&
            (l->ch[c].flags & SCNR_LOCK || (c < i && s->on[l->ch[c].group])))
            return 1;
    return i < w && (b = band_copy(l, i)) >= 0 && locked_at(l, b);
}

/* channel @i is one of a pass */
static int in_pass(const struct scanner *s, int i)
{
    return s->on[group_at(s->l, i)] && !locked_at(s->l, i) && !scanner_hz_blocked(hz_at(s->l, i)) && !covered(s, i);
}

static int usable(const struct scanner *s, int i, uint32_t now)
{
    if (i < 0 || i >= s->l->n)
        return 0;
    return s->on[group_at(s->l, i)] && !locked_at(s->l, i) && !skipped(s, i, now) &&
           !scanner_hz_blocked(hz_at(s->l, i)) && !covered(s, i);
}

int scanner_count(const struct scanner *s)
{
    int n = 0;

    for (int i = 0; i < s->l->n; i++)
        n += in_pass(s, i);
    return n;
}

int scanner_count_dv(const struct scanner *s)
{
    int n = 0;

    for (int i = 0; i < s->l->n; i++)
        n += in_pass(s, i) && !is_auto(s->l, i) && RADIO_MODE_DV(mode_at(s->l, i));
    return n;
}

int scanner_pass_s(int n, int n_dv)
{
    return n > 0 ? (n * SCNR_CH_MS + n_dv * (SCNR_DV_MS - SCNR_CH_MS) + 999) / 1000 : 0;
}

/* the times of channel @i: its part's own */
static const struct scanner_cfg *cfg_at(const struct scanner *s, int i)
{
    const struct scanner_from *f = i >= 0 && i < s->l->n ? scanner_from_group(s->l, group_at(s->l, i)) : 0;

    return f ? &f->cfg : &s->cfg;
}

const struct scanner_cfg *scanner_cfg_now(const struct scanner *s)
{
    return cfg_at(s, s->cur);
}

int scanner_pri(const struct scanner *s, uint32_t now)
{
    for (int i = 0; i < written(s->l); i++)         /* a band has none */
        if ((s->l->ch[i].flags & SCNR_PRI) && usable(s, i, now))
            return i;
    return -1;
}

static void add_skip(struct scanner *s, int i, uint32_t until)
{
    int k, best = 0;

    for (k = 0; k < SCNR_SKIPS; k++)
        if (s->skip_ch[k] == i || s->skip_ch[k] < 0)
            break;
    if (k == SCNR_SKIPS) {              /* full: the one ending first makes room */
        for (k = 1; k < SCNR_SKIPS; k++)
            if ((int32_t)(s->skip_until[k] - s->skip_until[best]) < 0)
                best = k;
        k = best;
    }
    s->skip_ch[k] = i;
    s->skip_until[k] = until;
}

static void tune(struct scanner *s, int i, uint32_t now)
{
    s->cur = i;
    s->state = SCNR_TUNING;
    s->t = now;
}

/* the reception on cur ended */
static void ended(struct scanner *s, int ch, uint32_t since)
{
    s->ev |= SCNR_EV_ENDED;
    s->ended_ch = ch;
    s->ended_ms = s->last_open - since;
}

static void finish(struct scanner *s)
{
    if (s->state == SCNR_RECEIVING)
        ended(s, s->cur, s->rx_start);
}

/* a look at the priority channel @pri, from cur (receiving there: @rx) */
static void look(struct scanner *s, int pri, int rx, uint32_t now)
{
    s->ret = s->cur;
    s->ret_rx = rx;
    s->ret_start = s->rx_start;
    s->ret_carrier = s->t;
    s->ret_shut = now - s->last_open;
    s->pri_look = 1;
    tune(s, pri, now);
}

/* nothing on cur, by the DSP's readings: no need to wait the dwell out */
static int nothing_here(const struct scanner *s)
{
    return cfg_at(s, s->cur)->dwell_ms <= SCNR_DWELL_MS && scan_look_empty(&s->look);
}

static int pri_due(const struct scanner *s, uint32_t now, int *pri)
{
    *pri = scanner_pri(s, now);
    return *pri >= 0 && *pri != s->cur && after(now, s->pri_due);
}

/* on from cur: the priority channel if it is due, else the next usable */
static void go_next(struct scanner *s, uint32_t now)
{
    int n = s->l->n, pri;

    if (pri_due(s, now, &pri)) {
        look(s, pri, 0, now);
        return;
    }
    for (int k = 1; k <= n; k++) {
        int i = ((s->cur < 0 ? -1 : s->cur) + k) % n;

        if (usable(s, i, now)) {
            tune(s, i, now);
            return;
        }
    }
    s->state = SCNR_EMPTY;
    s->t = now;
}

/* the priority look over, nothing there: back where it was */
static void look_back(struct scanner *s, uint32_t now)
{
    s->pri_look = 0;
    s->pri_due = now + cfg_at(s, s->cur)->pri_ms;
    if (usable(s, s->ret, now)) {
        tune(s, s->ret, now);           /* ret_rx kept: the reception goes on there */
        return;
    }
    if (s->ret_rx)
        ended(s, s->ret, s->ret_start);
    s->ret_rx = 0;
    s->cur = s->ret;
    go_next(s, now);
}

/* off the channel now, as the user or the decoder asked */
static void leave(struct scanner *s, uint32_t now)
{
    if (s->state == SCNR_OFF || s->state == SCNR_EMPTY || s->cur < 0)
        return;
    finish(s);
    if (s->pri_look) {
        look_back(s, now);
        return;
    }
    if (s->ret_rx) {                    /* back from a look, not yet receiving again */
        ended(s, s->cur, s->ret_start);
        s->ret_rx = 0;
    }
    go_next(s, now);
}

void scanner_init(struct scanner *s, struct scanner_list *l, const struct scanner_cfg *cfg)
{
    memset(s, 0, sizeof *s);
    s->l = l;
    s->cfg = *cfg;
    s->list_sig = scanner_list_sig(l);
    s->group_sig = scanner_group_sig(l);
    s->state = SCNR_OFF;
    s->cur = -1;
    s->ret = -1;
    for (int g = 0; g < SCNR_ALL_GROUPS; g++)
        s->on[g] = 1;
    for (int k = 0; k < SCNR_SKIPS; k++)
        s->skip_ch[k] = -1;
}

int scanner_start(struct scanner *s, uint32_t now)
{
    s->cur = -1;
    s->pri_look = s->ret_rx = 0;
    s->ev = 0;
    s->pri_due = now + cfg_at(s, scanner_pri(s, now))->pri_ms;
    if (!s->l->n) {
        s->state = SCNR_OFF;
        return -1;
    }
    go_next(s, now);
    return s->state == SCNR_EMPTY ? -1 : 0;
}

void scanner_stop(struct scanner *s)
{
    s->state = SCNR_OFF;
    s->pri_look = s->ret_rx = 0;
}

int scanner_running(const struct scanner *s)
{
    return s->state != SCNR_OFF;
}

const struct scanner_ch *scanner_cur(const struct scanner *s)
{
    struct scanner_ch *c;

    if (s->state == SCNR_OFF || s->state == SCNR_EMPTY || s->cur < 0 || s->cur >= s->l->n)
        return 0;
    if (s->cur < written(s->l))
        return &s->l->ch[s->cur];
    c = &s->l->band_ch;
    c->hz = hz_at(s->l, s->cur);
    c->mode = (int8_t)mode_at(s->l, s->cur);
    c->group = (uint8_t)group_at(s->l, s->cur);
    c->flags = (uint8_t)(locked_at(s->l, s->cur) ? SCNR_LOCK : 0);
    format(c->name, sizeof c->name, "%u.%04u", (unsigned)(c->hz / 1000000u), (unsigned)(c->hz % 1000000u / 100u));
    return c;
}

uint16_t scanner_cur_code(const struct scanner *s)
{
    return scanner_cur(s) && s->cur < written(s->l) ? s->l->code[s->cur] : 0;
}

void scanner_hold(struct scanner *s, int on)
{
    s->hold = on;
}

void scanner_lockout(struct scanner *s, uint32_t now)
{
    if (!scanner_cur(s))
        return;
    if (s->cur < written(s->l))
        s->l->ch[s->cur].flags |= SCNR_LOCK;
    else
        s->l->band_lock[(s->cur - written(s->l)) / 8] |= (uint8_t)(1u << (s->cur - written(s->l)) % 8);
    leave(s, now);
}

void scanner_unlock_all(struct scanner *s)
{
    for (int i = 0; i < written(s->l); i++)
        s->l->ch[i].flags &= (uint8_t)~SCNR_LOCK;
    memset(s->l->band_lock, 0, sizeof s->l->band_lock);
}

int scanner_locked(const struct scanner *s)
{
    int n = 0;

    for (int i = 0; i < written(s->l); i++)
        n += (s->l->ch[i].flags & SCNR_LOCK) != 0;
    for (unsigned i = 0; s->l->n_bands && i < sizeof s->l->band_lock; i++)
        for (unsigned b = s->l->band_lock[i]; b; b &= b - 1)
            n++;
    return n;
}

int scanner_groups_off(const struct scanner *s)
{
    int n = 0;

    for (int g = 0; g < s->l->n_groups; g++)
        n += !s->on[g];
    return n;
}

void scanner_groups_on(struct scanner *s)
{
    for (int g = 0; g < SCNR_ALL_GROUPS; g++)
        s->on[g] = 1;
}

void scanner_skip(struct scanner *s, uint32_t now, uint32_t ms)
{
    if (!scanner_cur(s))
        return;
    add_skip(s, s->cur, now + ms);
    leave(s, now);
}

void scanner_group_set(struct scanner *s, int g, int on, uint32_t now)
{
    if (g < 0 || g >= SCNR_ALL_GROUPS)
        return;
    s->on[g] = (uint8_t)(on != 0);
    if (!on && scanner_cur(s) && group_at(s->l, s->cur) == g)
        leave(s, now);
}

int scanner_heard_code(struct scanner *s, uint32_t now, uint16_t heard)
{
    if (s->state != SCNR_RECEIVING || !scanner_cur(s) ||
        scanner_code_match(mode_at(s->l, s->cur), scanner_cur_code(s), heard))
        return 0;
    if (!s->hold) {
        add_skip(s, s->cur, now + SCNR_OTHER_MS);
        leave(s, now);
    }
    return 1;
}

int scanner_ch_mode(const struct scanner_ch *c)
{
    return (c->flags & (SCNR_AUTO | SCNR_ANALOG)) == (SCNR_AUTO | SCNR_ANALOG) ? RADIO_FM : c->mode;
}

/* an AUTO channel's decoders, in the order tried (from the one found last) */
static const int8_t det_order[] = { RADIO_P25, RADIO_DMR, RADIO_NXDN96, RADIO_NXDN48, RADIO_YSF, RADIO_DV };
#define DET_N ((int)(sizeof det_order / sizeof det_order[0]))

int scanner_detect(struct scanner *s, uint32_t now, int mode_now, int synced, int *mode)
{
    struct scanner_ch *c;
    int k;

    if (s->state != SCNR_RECEIVING || s->cur < 0 || s->cur >= written(s->l))
        return 0;
    c = &s->l->ch[s->cur];
    if (!(c->flags & SCNR_AUTO) || s->det == 2)
        return 0;
    if (!s->det) {                      /* a reception begins: from the mode found last */
        s->det = 1;
        s->det_n = 0;
        s->det_first = c->mode;
        s->det_t = now;
        if (c->flags & SCNR_ANALOG) {   /* looked at in FM: now the digital modes */
            c->flags &= (uint8_t)~SCNR_ANALOG;
            s->det_ask = now;
            *mode = c->mode;
            return 1;
        }
    }
    if (mode_now != c->mode && now - s->det_ask < SCNR_TUNE_MS) {
        s->det_t = now;                 /* the try's time runs from when the radio is in it */
        return 0;
    }
    if (synced) {                       /* found: kept, and tried first next time */
        s->det = 2;
        return 0;
    }
    if (now - s->det_t < SCNR_TRY_MS)
        return 0;
    if (++s->det_n >= DET_N) {          /* none: FM for the rest of the reception */
        c->mode = s->det_first;
        c->flags |= SCNR_ANALOG;
        s->det = 2;
    } else {
        for (k = 0; k < DET_N && det_order[k] != c->mode; k++)
            ;
        c->mode = det_order[(k + 1) % DET_N];
    }
    s->det_t = s->det_ask = now;
    *mode = scanner_ch_mode(c);
    return 1;
}

int scanner_poll(struct scanner *s, uint32_t now, uint32_t hz_now, int open, uint32_t *hz, int *mode)
{
    int r, pri;

    for (;;) {
        switch (s->state) {
        case SCNR_OFF:
            goto out;
        case SCNR_EMPTY:
            go_next(s, now);
            if (s->state == SCNR_EMPTY)
                goto out;
            continue;
        case SCNR_TUNING:
            if (scanner_hz_blocked(hz_at(s->l, s->cur))) {
                /* never tuned (usable() refuses it already: this is the
                 * last word). Waits as with nothing to scan: the next
                 * poll goes on from here (never a loop in this one) */
                s->pri_look = s->ret_rx = 0;
                s->state = SCNR_EMPTY;
                s->t = now;
                goto out;
            }
            /* an AUTO channel is looked at in FM, where there is a squelch;
             * back to a reception there: in the mode it was in */
            if (is_auto(s->l, s->cur) && (!s->ret_rx || s->pri_look))
                s->l->ch[s->cur].flags |= SCNR_ANALOG;
            *hz = hz_at(s->l, s->cur);
            *mode = mode_at(s->l, s->cur);
            s->ev |= SCNR_EV_TUNE;
            scan_look_begin(&s->look, *hz, *mode);
            s->det_ask = now;
            s->state = SCNR_WAITING;
            s->t = now;
            goto out;
        case SCNR_WAITING:
            if (hz_now != hz_at(s->l, s->cur) && now - s->t < SCNR_TUNE_MS)
                goto out;
            s->state = SCNR_SETTLING;
            s->t = now;
            continue;
        case SCNR_SETTLING:
            if (now - s->t >= SCNR_SETTLE_MS)
                s->t = now;
            else if (nothing_here(s) || scan_look_signal(&s->look))
                s->t += SCNR_SETTLE_MS; /* known already; the dwell, if it comes to that, no shorter */
            else
                goto out;
            s->state = SCNR_LISTENING;
            continue;
        case SCNR_LISTENING:
            if (s->ret_rx && !s->pri_look) {
                /* back from a look: the reception there goes on (or ends
                 * after the resume delay, as any) */
                s->ret_rx = 0;
                s->rx_start = s->ret_start;
                s->state = SCNR_RECEIVING;
                s->t = s->ret_carrier;  /* a carrier through the look: the same one */
                if (RADIO_MODE_DV(mode_at(s->l, s->cur)))
                    s->last_open = now - s->ret_shut;   /* the resume delay goes on from before the look: the
                                                           decoder needs its time to find the call again */
                continue;
            }
            if (open && !scan_look_stale_open(&s->look, now)) {
                if (s->pri_look) {      /* the priority channel takes over */
                    s->pri_look = 0;
                    s->pri_due = now + cfg_at(s, s->cur)->pri_ms;
                    if (s->ret_rx)
                        ended(s, s->ret, s->ret_start);
                    s->ret_rx = 0;
                }
                s->state = SCNR_RECEIVING;
                s->rx_start = s->last_open = s->t = now;
                s->ev |= SCNR_EV_HEARD;
                scan_look_count.heard++;
                s->det = 0;             /* a new reception: an AUTO channel's search anew */
                goto out;
            }
            if (!nothing_here(s) && !after(now, s->t + scan_look_dwell(&s->look, now, cfg_at(s, s->cur)->dwell_ms)))
                goto out;
            if (s->hold && !s->pri_look) {
                if (pri_due(s, now, &pri)) {
                    look(s, pri, 0, now);
                    continue;
                }
                s->t = now;
                goto out;
            }
            if (nothing_here(s))
                scan_look_count.early++;
            else
                scan_look_count.full++;
            if (s->pri_look) {
                look_back(s, now);
                continue;
            }
            go_next(s, now);
            continue;
        case SCNR_RECEIVING:
            /* an AUTO channel's modes being tried: open until that is over,
             * only the right decoder hears the call */
            if (s->det < 2 && is_auto(s->l, s->cur))
                open = 1;
            /* t: when this carrier came up (now while the squelch is shut) */
            if (open)
                s->last_open = now;
            else
                s->t = now;
            if (open && !s->hold && cfg_at(s, s->cur)->busy_ms && now - s->t >= cfg_at(s, s->cur)->busy_ms) {
                finish(s);              /* a carrier that will not go: left a while */
                add_skip(s, s->cur, now + cfg_at(s, s->cur)->skip_ms);
                go_next(s, now);
                continue;
            }
            if (pri_due(s, now, &pri)) {
                look(s, pri, 1, now);
                continue;
            }
            if (!open && now - s->last_open >= cfg_at(s, s->cur)->resume_ms) {
                finish(s);
                if (s->hold && is_auto(s->l, s->cur)) {
                    s->state = SCNR_TUNING;     /* the next call may be in another mode: in FM again */
                    continue;
                }
                if (s->hold) {
                    s->state = SCNR_LISTENING;
                    s->t = now;
                    goto out;
                }
                go_next(s, now);
                continue;
            }
            goto out;
        }
    }
out:
    r = s->ev;
    s->ev = 0;
    return r;
}

/* ------------------------------------------------------------ the log */

/* @s in double quotes into @out (2 * its length + 3), a quote in it twice */
static void quoted(char *out, const char *s)
{
    *out++ = '"';
    for (; *s; s++) {
        if (*s == '"')
            *out++ = '"';
        *out++ = *s;
    }
    *out++ = '"';
    *out = 0;
}

int scanner_add_line(char *out, uint32_t hz, int mode, const char *name, const char *group)
{
    static const struct { int8_t mode; const char *name; } modes[] = {
        { RADIO_FM, "FM" }, { RADIO_AM, "AM" }, { RADIO_P25, "P25" }, { RADIO_DMR, "DMR" }, { RADIO_NXDN96, "NXDN" },
        { RADIO_NXDN48, "NXDN-N" }, { RADIO_DV, "DV" }, { RADIO_YSF, "YSF" },
    };
    char n[2 * SCNR_NAME + 3], cut[SCNR_NAME + 1];
    int k = 0;

    for (; name[k] && k < SCNR_NAME; k++)
        cut[k] = name[k];
    cut[k] = 0;
    quoted(n, cut);
    for (unsigned i = 0; i < sizeof modes / sizeof modes[0]; i++)
        if (modes[i].mode == mode)
            return format(out, SCNR_ADD_LINE, "%u.%06u,%s,%s,%s", (unsigned)(hz / 1000000u),
                          (unsigned)(hz % 1000000u), modes[i].name, n, group);
    return 0;
}

int scanner_log_line(char *out, const struct scanner_heard *h, const char *mode_name)
{
    char utc[24] = "", ids[40] = "", name[2 * SCNR_NAME + 3], code[SCNR_CODE_TEXT];
    int n;

    if (h->date) {
        unsigned y = 1980u + (h->date >> 9), mo = (h->date >> 5) & 15u, d = h->date & 31u;
        unsigned s = (unsigned)h->sod;

        format(utc, sizeof utc, "%04u-%02u-%02uT%02u:%02u:%02uZ", y, mo, d, s / 3600u, s / 60u % 60u, s % 60u);
    }
    if (h->ids)
        format(ids, sizeof ids, "%u,%u,%u", (unsigned)h->src, (unsigned)h->dst, h->to_group ? 1u : 0u);
    else
        format(ids, sizeof ids, ",,");
    quoted(name, h->name);
    scanner_code_text(code, h->mode, h->code);
    n = format(out, SCNR_LOG_LINE, "%s,%u,%u.%06u,%s,%s,%s,%u,%s,%u,%s,%s\r\n", utc, (unsigned)h->up_s,
               (unsigned)(h->hz / 1000000u), (unsigned)(h->hz % 1000000u), mode_name, h->group, name,
               (unsigned)h->len_s, ids, h->crypt ? 1u : 0u, code, scanner_kind_name(h->kind));
    return n < SCNR_LOG_LINE ? n : SCNR_LOG_LINE - 1;
}
