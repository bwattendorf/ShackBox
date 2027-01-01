/* A repeater to and from REPEATER.CSV: see rptlist.h. */
#include "FreeRTOS.h"
#include "task.h"
#include "csv_edit.h"
#include "errors.h"
#include "fat.h"
#include "lib.h"
#include "log.h"
#include "page_mem.h"
#include "radio.h"
#include "remote.h"
#include "rptlist.h"
#include "rptdir.h"
#include "rptdir_file.h"
#include "tone_sql.h"

#undef LOG_TAG
#define LOG_TAG "rptlist"

#define COLS     24                     /* the library's MAX_COLS */
#define TURN     8                      /* sectors a turn */
#define NEAR_HZ  1000u                  /* the same channel: "145.787" in the list for 145.7875 */

enum { C_FREQ, C_OFFSET, C_INPUT, C_TONE, C_DCS, C_MODE, C_CALL, C_NAME, C_LAT, C_LON, C_N };
static const char *const col_names[C_N][3] = {
    { "FREQUENCY", "OUTPUT", "FREQ" }, { "OFFSET", 0, 0 }, { "INPUT", 0, 0 }, { "TONE", "CTCSS", "PL" },
    { "DCS", 0, 0 }, { "MODE", 0, 0 }, { "CALL", "CALLSIGN", 0 }, { "NAME", "LOCATION", 0 },
    { "LAT", "LATITUDE", 0 }, { "LON", "LONG", "LONGITUDE" },
};
static const char new_head[] = "Frequency,Offset,Tone,DCS,Mode,Call,Name,Lat,Lon";

static const struct { int8_t mode; const char *name; } modes[] = {
    { RADIO_FM, "FM" }, { RADIO_DV, "DSTAR" }, { RADIO_DMR, "DMR" }, { RADIO_YSF, "YSF" }, { RADIO_P25, "P25" },
    { RADIO_NXDN48, "NXDN" }, { RADIO_M17, "M17" },
};

/* a field as it stands in the line, its quotes too */
struct span {
    const char *s;
    int n;
};

struct job {
    struct rpt_save s;
    uint32_t want;                      /* the line to change; 0 add */
    int write, editing, opened;
    struct fat_reader rd;
    uint32_t size, at;
    struct rptdir_lines lines;
    int header;                         /* the header read */
    int8_t col[C_N];                    /* each column's place, -1 not there */
    int n_cols;
    int best;                           /* how good @found is */
    struct rpt_found found;
    int error;                          /* RPTL_* met in a line; 0 */
    char text[CSV_EDIT_TEXT + 1];       /* the new line */
    int have_text;
    struct csv_edit e;
    uint8_t buf[512] __attribute__((aligned(4)));
};

static volatile int state;
static struct job *job;                 /* the remote task's while RPTL_BUSY */
static struct rpt_found found;
static const char *missing;

int rpt_mode_ok(int mode)
{
    for (unsigned i = 0; i < sizeof modes / sizeof modes[0]; i++)
        if (modes[i].mode == mode)
            return 1;
    return 0;
}

/* ------------------------------------------------------------ the texts */

static int upper(int c)
{
    return c >= 'a' && c <= 'z' ? c - 32 : c;
}

static int same_word(const char *a, const char *b)
{
    for (; *a && *b; a++, b++)
        if (upper(*a) != upper(*b))
            return 0;
    return !*a && !*b;
}

/* @s cut at its commas outside quotes: how many, or -1 (more than the
 * library reads, or a quote never closed) */
static int cut(const char *s, int n, struct span f[COLS])
{
    int k = 0, from = 0, quoted = 0;

    for (int i = 0; i <= n; i++) {
        if (i < n && s[i] == '"')
            quoted = !quoted;
        if (i < n && (quoted || s[i] != ','))
            continue;
        if (k == COLS || quoted)
            return -1;
        f[k].s = s + from;
        f[k++].n = i - from;
        from = i + 1;
    }
    return k;
}

/* field @i's own text, without spaces around it and its quotes */
static const char *value(const struct span *f, int k, int i, char *t, int size)
{
    const char *s, *end;
    int n = 0;

    t[0] = 0;
    if (i < 0 || i >= k)
        return t;
    for (s = f[i].s, end = s + f[i].n; s < end && (*s == ' ' || *s == '\t'); s++)
        ;
    while (end > s && (end[-1] == ' ' || end[-1] == '\t' || end[-1] == '\r'))
        end--;
    if (end - s >= 2 && *s == '"' && end[-1] == '"')
        s++, end--;
    for (; s < end && n < size - 1; s++) {
        if (*s == '"' && s + 1 < end && s[1] == '"')
            s++;
        t[n++] = *s;
    }
    t[n] = 0;
    return t;
}

/* a signed decimal with @places kept: 1 and *@v, or 0 */
static int decimal(const char *t, int places, int32_t *v)
{
    int64_t n = 0;
    int neg = *t == '-', any = 0;

    t += *t == '-' || *t == '+';
    for (; *t >= '0' && *t <= '9'; t++, any = 1)
        if ((n = n * 10 + (*t - '0')) > 10000)
            return 0;
    if (*t == '.')
        t++;
    for (; *t >= '0' && *t <= '9'; t++, any = 1)
        if (places > 0) {
            n = n * 10 + (*t - '0');
            places--;
        }
    if (!any || *t)
        return 0;
    while (places-- > 0)
        n *= 10;
    if (n > INT32_MAX)
        return 0;
    *v = (int32_t)(neg ? -n : n);
    return 1;
}

/* @hz as MHz: three places, more when they are not 0 */
static int mhz_text(char *t, int size, uint32_t hz, const char *sign)
{
    int n = format(t, size, "%s%u.%06u", sign, (unsigned)(hz / 1000000u), (unsigned)(hz % 1000000u));
    int dot = n - 7;

    while (n > dot + 4 && t[n - 1] == '0')
        t[--n] = 0;
    return n;
}

static int degrees_text(char *t, int size, int32_t e7)
{
    uint32_t u = (uint32_t)(e7 < 0 ? -e7 : e7);

    return format(t, size, "%s%u.%05u", e7 < 0 ? "-" : "", (unsigned)(u / 10000000u), (unsigned)(u % 10000000u / 100u));
}

/* what a channel sends from its output, Hz */
static int32_t shift_of(const struct mem_ch *c)
{
    return c->dup == MEM_DUP_MINUS ? -(int32_t)c->offset : c->dup == MEM_DUP_PLUS ? (int32_t)c->offset
         : c->dup == MEM_DUP_SPLIT ? (int32_t)(c->offset - c->hz) : 0;
}

/* the tone in tenths of a hertz, the code as its digits read (023: 23); 0 none */
static int tone_of(const struct mem_ch *c)
{
    return (c->tmode == TONE_TONE || c->tmode == TONE_TSQL) && c->ctcss < TONE_CTCSS_N ? tone_ctcss_dhz[c->ctcss] : 0;
}

static int code_of(const struct mem_ch *c)
{
    return c->tmode == TONE_DTCS ? (c->dcs >> 6 & 7) * 100 + (c->dcs >> 3 & 7) * 10 + (c->dcs & 7) : 0;
}

static const char *mode_of(const struct mem_ch *c)
{
    if (c->mode == RADIO_FM && c->narrow)
        return "NFM";
    for (unsigned i = 0; i < sizeof modes / sizeof modes[0]; i++)
        if (modes[i].mode == c->mode)
            return modes[i].name;
    return "";
}

int rpt_mem_of(const struct sbx_rpt *r, struct mem_ch *c)
{
    int d = r->dcs, left = 0;

    if (rptdir_mem_of(r, c))
        return -1;
    if (r->offset_khz) {
        c->dup = r->offset_khz < 0 ? MEM_DUP_MINUS : MEM_DUP_PLUS;
        c->offset = (uint32_t)(r->offset_khz < 0 ? -r->offset_khz : r->offset_khz) * 1000u;
    }
    if (c->mode != RADIO_FM)
        return 0;
    c->narrow = r->mode == SBX_RPT_NFM;
    if (r->tone_dhz) {
        left = 1;
        for (int i = 0; i < TONE_CTCSS_N; i++)
            if (tone_ctcss_dhz[i] == r->tone_dhz) {
                c->tmode = TONE_TONE;
                c->ctcss = (uint8_t)i;
                left = 0;
            }
    } else if (d) {
        int code = (d / 100 << 6) | (d / 10 % 10 << 3) | d % 10;

        if (d > 0 && d <= 777 && d / 10 % 10 < 8 && d % 10 < 8 && tone_dcs_index(code) >= 0) {
            c->tmode = TONE_DTCS;
            c->dcs = (uint16_t)code;
        } else {
            left = 1;
        }
    }
    return left;
}

/* ------------------------------------------------------------ a line */

/* the new line into j->text, over @old's fields (0 a new one): RPTL_BUSY,
 * or why not */
static int build(struct job *j, const struct span *old, int k)
{
    const struct mem_ch *c = &j->s.c;
    int32_t shift = shift_of(c);
    int n = 0, cols = old && k > j->n_cols ? k : j->n_cols;
    char v[C_N][2 * RPTL_NAME + 3];
    int put[C_N] = { 0 };

    memset(v, 0, sizeof v);
    mhz_text(v[C_FREQ], sizeof v[0], c->hz, "");
    if (shift) {
        mhz_text(v[C_OFFSET], sizeof v[0], (uint32_t)(shift < 0 ? -shift : shift), shift < 0 ? "-" : "+");
        mhz_text(v[C_INPUT], sizeof v[0], c->hz + (uint32_t)shift, "");
    }
    if (tone_of(c))
        format(v[C_TONE], sizeof v[0], "%d.%d", tone_of(c) / 10, tone_of(c) % 10);
    if (code_of(c))
        format(v[C_DCS], sizeof v[0], "%03d", code_of(c));
    format(v[C_MODE], sizeof v[0], "%s", mode_of(c));
    for (int i = C_FREQ; i <= C_MODE; i++)
        put[i] = 1;
    if (j->s.name[0]) {
        int at = 0;

        v[C_NAME][at++] = '"';
        for (const char *s = j->s.name; *s; s++) {
            if (*s == '"')
                v[C_NAME][at++] = '"';
            v[C_NAME][at++] = *s < ' ' || *s > '~' ? '?' : *s;
        }
        v[C_NAME][at++] = '"';
        put[C_NAME] = 1;
    }
    if (j->s.pos) {
        degrees_text(v[C_LAT], sizeof v[0], j->s.lat_e7);
        degrees_text(v[C_LON], sizeof v[0], j->s.lon_e7);
        put[C_LAT] = put[C_LON] = 1;
    }
    /* a column this one needs and the list has not: said, never left out
     * as if it were saved */
    missing = 0;
    for (int i = C_N - 1; i >= 0; i--)
        if (put[i] && v[i][0] && j->col[i] < 0 && !(i == C_MODE && c->mode == RADIO_FM && !c->narrow) &&
            !(i == C_OFFSET && j->col[C_INPUT] >= 0) && !(i == C_INPUT && j->col[C_OFFSET] >= 0))
            missing = col_names[i][0];
    if (missing)
        return RPTL_COLUMN;

    for (int i = 0; i < cols; i++) {
        const char *t = old && i < k ? old[i].s : "";
        int len = old && i < k ? old[i].n : 0;

        for (int w = 0; w < C_N; w++)
            if (j->col[w] == i && put[w]) {
                t = v[w];
                len = (int)strlen(t);
            }
        if (n + len + 2 > (int)sizeof j->text)
            return RPTL_BIG;
        if (i)
            j->text[n++] = ',';
        memcpy(j->text + n, t, (size_t)len);
        n += len;
    }
    j->text[n] = 0;
    j->have_text = 1;
    return RPTL_BUSY;
}

static void header(struct job *j, const struct span *f, int k)
{
    char t[16];

    j->n_cols = k;
    for (int c = 0; c < C_N; c++) {
        j->col[c] = -1;
        for (int i = 0; i < k; i++)     /* of two with one name the last, as the library */
            for (int a = 0; a < 3 && col_names[c][a]; a++)
                if (same_word(value(f, k, i, t, sizeof t), col_names[c][a]))
                    j->col[c] = (int8_t)i;
    }
    j->header = 1;
    for (int c = C_FREQ; c < C_N; c = c == C_FREQ ? C_LAT : c + 1)
        if (j->col[c] < 0) {            /* the library reads no list without these */
            missing = col_names[c][0];
            j->error = RPTL_COLUMN;
        }
}

/* one line of the list */
static void one_line(const char *s, int n)
{
    struct job *j = job;
    struct span f[COLS];
    int32_t hz, off = 0, v, tone = 0, code = 0;
    char t[32], o[16], g[16];
    int k, score, same;

    while (n && (s[n - 1] == '\r' || s[n - 1] == ' ' || s[n - 1] == '\t'))
        n--;
    while (n && (*s == ' ' || *s == '\t'))
        s++, n--;
    if (j->error || !n || *s == '#' || (k = cut(s, n, f)) < 0)
        return;
    if (!j->header) {
        header(j, f, k);
        return;
    }
    if (!decimal(value(f, k, j->col[C_FREQ], t, sizeof t), 6, &hz) || hz <= 0 ||
        (uint32_t)hz - j->s.c.hz + NEAR_HZ - 1 > 2 * (NEAR_HZ - 1))
        return;
    if (j->want) {                      /* the line to write over, found again */
        if (j->lines.lines == j->want)
            j->error = n >= RPTDIR_LINE - 2 ? RPTL_BIG : build(j, f, k) == RPTL_BUSY ? 0 : missing ? RPTL_COLUMN : RPTL_BIG;
        return;
    }
    if (value(f, k, j->col[C_OFFSET], t, sizeof t)[0])
        decimal(t, 6, &off);
    else if (value(f, k, j->col[C_INPUT], t, sizeof t)[0] && decimal(t, 6, &v))
        off = v - hz;
    decimal(value(f, k, j->col[C_TONE], t, sizeof t), 1, &tone);
    decimal(value(f, k, j->col[C_DCS], t, sizeof t), 0, &code);
    value(f, k, j->col[C_MODE], t, sizeof t);
    v = off - shift_of(&j->s.c);
    same = v > -(int32_t)NEAR_HZ && v < (int32_t)NEAR_HZ;
    score = 1 + same;
    same = same && tone == tone_of(&j->s.c) && code == code_of(&j->s.c) &&
           (same_word(t[0] ? t : "FM", mode_of(&j->s.c)) || (same_word(t, "DV") && j->s.c.mode == RADIO_DV));
    score += 2 * same;
    if (score <= j->best)
        return;
    j->best = score;
    j->found.line = j->lines.lines;
    j->found.same = same;
    value(f, k, j->col[C_NAME], j->found.name, sizeof j->found.name);
    value(f, k, j->col[C_CALL], j->found.call, sizeof j->found.call);
    rptdir_offset_text(o, sizeof o, off / 1000);
    rptdir_tone_text(g, sizeof g, tone, code);
    {
        char m[12];

        mhz_text(m, sizeof m, (uint32_t)hz, "");
        format(j->found.text, sizeof j->found.text, "%s%s%s%s%s %s", m, o[0] ? " " : "", o, g[0] ? " " : "", g,
               t[0] ? t : "FM");
    }
}

/* ------------------------------------------------------------ the GUI task's side */

static int ask(const struct rpt_save *s, int write, uint32_t line)
{
    struct job *j;

    if (state == RPTL_BUSY)
        return -1;
    if (!(j = page_mem_take(sizeof *j, "repeater list"))) {
        state = RPTL_NOMEM;
        return 0;
    }
    memset(j, 0, sizeof *j);
    j->s = *s;
    j->write = write;
    j->want = line;
    j->s.name[RPTL_NAME] = 0;
    taskENTER_CRITICAL();
    job = j;
    state = RPTL_BUSY;
    taskEXIT_CRITICAL();
    return 0;
}

int rptlist_look(const struct rpt_save *s)
{
    return ask(s, 0, 0);
}

int rptlist_write(const struct rpt_save *s, uint32_t line)
{
    return ask(s, 1, line);
}

int rptlist_state(void)
{
    return state;
}

const struct rpt_found *rptlist_found(void)
{
    return &found;
}

const char *rptlist_column(void)
{
    return missing ? missing : "";
}

void rptlist_done(void)
{
    if (state != RPTL_BUSY)
        state = RPTL_IDLE;
}

/* ------------------------------------------------------------ the remote task's */

/* a few sectors more read: RPTL_BUSY while there are more, 0 at the end, or why not */
static int more(struct job *j, uint32_t dir)
{
    uint32_t cluster = 0;
    int r;

    if (!j->opened) {
        csv_edit_recover(dir, REPEATER_FILE, REPEATER_TMP);
        r = fat_find_in(dir, REPEATER_FILE, 0, &cluster, &j->size);
        if (r == E_NOFILE)
            j->size = 0;
        else if (r)
            return RPTL_ERROR;
        if (j->size > RPTDIR_FILE_MAX)
            return RPTL_BIG;
        fat_reader_open(&j->rd, cluster, j->size);
        rptdir_lines_init(&j->lines);
        j->opened = 1;
    }
    for (int k = 0; k < TURN && j->at < j->size; k++) {
        uint32_t n = j->size - j->at < sizeof j->buf ? j->size - j->at : (uint32_t)sizeof j->buf;

        if ((r = fat_read_at(&j->rd, j->at, j->buf, n))) {
            LOGW("%s: %s", REPEATER_FILE, error_name(r));
            return RPTL_ERROR;
        }
        rptdir_lines_feed(&j->lines, (const char *)j->buf, (int)n, one_line);
        j->at += n;
    }
    if (j->at < j->size)
        return RPTL_BUSY;
    rptdir_lines_end(&j->lines, one_line);
    return j->error;
}

/* the list read: the line in hand, its writing begun */
static int begin_edit(struct job *j, uint32_t dir)
{
    int r, fresh = !j->header;

    if (j->want && !j->have_text)
        return RPTL_ERROR;             /* not the list looked at: changed since */
    if (!j->want) {
        struct span f[COLS];

        if (j->size + CSV_EDIT_TEXT > RPTDIR_FILE_MAX)
            return RPTL_BIG;
        if (fresh)
            header(j, f, cut(new_head, (int)strlen(new_head), f));
        if ((r = build(j, 0, 0)) != RPTL_BUSY)
            return r;
        if (fresh && j->size) {         /* comments alone: the header goes after them */
            int h = (int)strlen(new_head), n = (int)strlen(j->text);

            if (h + 2 + n >= (int)sizeof j->text)
                return RPTL_BIG;
            memmove(j->text + h + 2, j->text, (size_t)n + 1);
            memcpy(j->text, new_head, (size_t)h);
            memcpy(j->text + h, "\r\n", 2);
        }
    }
    r = csv_edit_begin(&j->e, dir, REPEATER_FILE, REPEATER_TMP, REPEATER_OLD, j->want, new_head, j->text);
    j->editing = !r;
    return r ? RPTL_ERROR : RPTL_BUSY;
}

void rptlist_poll(void)
{
    struct job *j;
    uint32_t dir;
    int r;

    if (state != RPTL_BUSY || !(j = job))
        return;
    if (!ic705_dir || sdp_file_dir(SDF_REPEATER, &dir)) {
        r = RPTL_NOCARD;
    } else if (j->editing) {
        r = csv_edit_step(&j->e, TURN);
        r = r == 1 ? RPTL_BUSY : r ? RPTL_ERROR : RPTL_SAVED;
    } else if (!(r = more(j, dir))) {
        r = j->write ? begin_edit(j, dir) : RPTL_LOOKED;
    }
    if (r == RPTL_BUSY)
        return;
    if (r == RPTL_LOOKED)
        found = j->found;
    if (r == RPTL_SAVED)
        LOGI("%s: %s", REPEATER_FILE, j->want ? "a line changed" : "a line added");
    taskENTER_CRITICAL();
    job = 0;
    state = r;
    taskEXIT_CRITICAL();
    vPortFree(j);
}
