/* MEMORY channels: see memory.h */
#define LOG_TAG "mem"
#include "FreeRTOS.h"
#include "task.h"
#include "errors.h"
#include "fat.h"
#include "heap_room.h"
#include "lib.h"
#include "log.h"
#include "memory.h"
#include "dv_cs.h"
#include "radio.h"
#include "remote.h"
#include "sd_paths.h"

#define DATE       0x5B87               /* 2025-12-07: no clock yet (as call_log.c) */
#define SAVE_DELAY pdMS_TO_TICKS(3000)  /* a few writes in a row: one file */
#define LINE_MAX   (12 + 16 + 8 + MEM_NAME + 4)

static struct mem_ch chans[MEM_N];
static uint32_t chans_seq = 1;
static int unsaved;
static TickType_t changed_at;
static int keep_file;                      /* MEMORY.CSV is Open705's own: kept before ours is written (the card's task) */
static int card_read;                      /* the card was read: writing may begin */

/* the file's text, both ways (every channel's line, and the comments),
 * and the channels read or to write: from the heap while the card's task
 * reads or writes the file, not kept (about 11 KB) */
#define TEXT_MAX (MEM_N * LINE_MAX + 512)
#define PART     (TEXT_MAX & ~511u)      /* read this much at a time, whole sectors */
#define FILE_MAX (128u * 1024)           /* Open705's own, 1000 channels, is under 70 KB */
struct file_job {
    struct mem_ch ch[MEM_N];
    char text[TEXT_MAX] __attribute__((aligned(4)));
};

static struct file_job *job_take(void)
{
    return heap_room(sizeof(struct file_job)) ? pvPortMalloc(sizeof(struct file_job)) : 0;
}

/* MEMEXT.CSV (the extras beside MEMORY.CSV): read into @old, the new text
 * built into @out, both from the heap only while the card's task works it;
 * a channel's old line found by @off (its start in @old + 1, 0 none) and
 * @len. A line is at most 112 bytes (CHIRP's longest), so 100 of them and
 * the header fit EXT_MAX. */
#define EXT_MAX 14152                      /* SBX_CHIRP_EXT_TEXT_MAX */
#define EXT_LINE 192
struct ext_job {
    char old[EXT_MAX + 1] __attribute__((aligned(4)));
    char out[EXT_MAX] __attribute__((aligned(4)));
    struct mem_ch snap[MEM_N];
    uint16_t off[MEM_N], len[MEM_N];
};

static void memext_load(void);
static int memext_save(void);

/* the radio's own names (radio_ui.c), for the file */
static const char *const names[RADIO_MODES] = {
    "LSB", "USB", "CW", "CW-R", "RTTY", "AM", "FM", "WFM",
    "DV", "DMR", "YSF", "P25", "M17", "NXDN-N", "NXDN", "RTTY-R", "FreeDV",
};

const char *memory_mode_name(int mode)
{
    return mode >= 0 && mode < RADIO_MODES ? names[mode] : "?";
}

int memory_get(int ch, struct mem_ch *out)
{
    if (ch < 0 || ch >= MEM_N)
        return 0;
    taskENTER_CRITICAL();
    *out = chans[ch];
    taskEXIT_CRITICAL();
    return out->hz != 0;
}

void memory_put(int ch, const struct mem_ch *c)
{
    if (ch < 0 || ch >= MEM_N)
        return;
    taskENTER_CRITICAL();
    if (c && c->hz) {
        chans[ch] = *c;
        chans[ch].name[MEM_NAME] = 0;
    } else {
        memset(&chans[ch], 0, sizeof chans[ch]);
    }
    chans_seq++;
    unsaved = 1;
    changed_at = xTaskGetTickCount();
    taskEXIT_CRITICAL();
}

uint32_t memory_seq(void)
{
    return chans_seq;
}

/* ------------------------------------------------------------ the text */

static int upper(int c)
{
    return c >= 'a' && c <= 'z' ? c - 'a' + 'A' : c;
}

static int same_name(const char *a, const char *b)
{
    for (; *a && *b; a++, b++)
        if (upper(*a) != upper(*b))
            return 0;
    return *a == *b;
}

/* @s (ends at 0) as a whole number, at most @max: 1, or 0 if not one */
static int number(const char *s, uint32_t max, uint32_t *v)
{
    uint32_t n = 0;

    if (!*s)
        return 0;
    for (; *s; s++) {
        if (*s < '0' || *s > '9' || n > (max - (uint32_t)(*s - '0')) / 10)
            return 0;
        n = n * 10 + (uint32_t)(*s - '0');
    }
    *v = n;
    return 1;
}

/* "146.52", "146.520000" (MHz) or "146520000" (Hz) as Hz: 1, or 0 */
static int frequency(const char *s, uint32_t *hz)
{
    uint32_t mhz = 0, frac = 0;
    int digits = 0;
    const char *dot = strchr(s, '.');

    if (!dot)
        return number(s, 1000000000u, hz) && *hz;
    for (const char *p = s; p < dot; p++) {
        if (*p < '0' || *p > '9' || mhz > 1000)
            return 0;
        mhz = mhz * 10 + (uint32_t)(*p - '0');
    }
    for (const char *p = dot + 1; *p; p++) {
        if (*p < '0' || *p > '9' || digits == 6)
            return 0;
        frac = frac * 10 + (uint32_t)(*p - '0');
        digits++;
    }
    if (dot == s && !digits)
        return 0;
    for (; digits < 6; digits++)
        frac *= 10;
    *hz = mhz * 1000000u + frac;
    return *hz != 0 && mhz <= 1000;
}

int memory_parse_hz(const char *s, uint32_t *hz)
{
    return frequency(s, hz);
}

int memory_parse_mode(const char *s)
{
    for (int m = 0; m < RADIO_MODES; m++)
        if (same_name(s, names[m]))
            return m;
    return -1;
}

/* @f without the spaces around it, in place */
static char *trim(char *f)
{
    char *e;

    while (*f == ' ' || *f == '\t')
        f++;
    e = f + strlen(f);
    while (e > f && (e[-1] == ' ' || e[-1] == '\t'))
        *--e = 0;
    return f;
}

/* one line, @line (its own copy, changed); 1 a channel, 0 nothing to
 * read, -1 a bad line */
static int parse_line(char *line, struct mem_ch *out_list)
{
    char *f[4];
    int k = 0;
    uint32_t ch, hz;
    struct mem_ch c;

    line = trim(line);
    if (!*line || *line == '#')
        return 0;
    f[k++] = line;
    for (char *p = line; *p; p++)
        if (*p == ',') {
            *p = 0;
            if (k == 4)
                return -1;              /* a comma in the name */
            f[k++] = p + 1;
        }
    for (int i = 0; i < k; i++)
        f[i] = trim(f[i]);
    if (same_name(f[0], "CH"))
        return 0;                       /* the header line */
    if (k < 3 || !number(f[0], MEM_N, &ch) || ch < 1 || !frequency(f[1], &hz))
        return -1;
    memset(&c, 0, sizeof c);
    c.hz = hz;
    c.mode = (int8_t)memory_parse_mode(f[2]);
    if (c.mode < 0)
        return -1;
    if (k == 4) {
        int n = 0;

        for (const char *p = f[3]; *p && n < MEM_NAME; p++)
            if (*p >= ' ' && *p < 0x7F)
                c.name[n++] = *p;
    }
    out_list[ch - 1] = c;
    return 1;
}

/* the next field of the line at *@p, NUL-ended, a pair of double quotes
 * around it taken off (two inside are one); *@p moves on, 0 at the end */
static char *quoted_field(char **p)
{
    char *f = *p, *in = f, *to = f;
    int quoted = *in == '"';

    in += quoted;
    for (; *in && (quoted || *in != ','); in++) {
        if (quoted && *in == '"') {
            if (in[1] != '"') {
                quoted = 0;
                continue;
            }
            in++;
        }
        *to++ = *in;
    }
    *p = *in ? in + 1 : 0;
    *to = 0;
    return f;
}

/* one line (changed) of Open705 0.8.0's own MEMORY.CSV, a file of the same
 * name with other columns: Group,CH,Name,Frequency,Mode, Group and CH
 * 00..99, or a group's name with CH empty. 1 a channel, into @c; 0 a
 * group's name or the header; -1 not such a line. */
static int open705_line(char *line, struct mem_ch *c)
{
    char *f[5] = { 0 }, *p = trim(line);
    uint32_t v;
    int k = 0, n = 0;

    while (p && k < 5)
        f[k++] = trim(quoted_field(&p));
    if (k < 3 || p)
        return -1;
    if (same_name(f[0], "Group") && same_name(f[1], "CH"))
        return 0;
    if (!number(f[0], 99, &v))
        return -1;
    if (!*f[1])
        return 0;
    if (k != 5 || !number(f[1], 99, &v))
        return -1;
    memset(c, 0, sizeof *c);
    c->mode = (int8_t)memory_parse_mode(f[4]);
    if (c->mode < 0 || !frequency(f[3], &c->hz))
        return -1;
    if (!strchr(f[3], '.')) {           /* always MHz there: "145" */
        if (c->hz > 1000)
            return -1;
        c->hz *= 1000000u;
    }
    for (const char *s = f[2]; *s && n < MEM_NAME; s++)
        if (*s >= ' ' && *s < 0x7F)
            c->name[n++] = *s == ',' ? ' ' : *s;    /* no commas in our file */
    return 1;
}

/* the text read a part at a time */
struct mem_rd {
    struct mem_ch *list;
    char line[96];
    int n, bad;
    int open705;                        /* channels read from Open705's own lines */
    int more;                           /* ... past the last of ours: not in the list */
};

static void rd_line(struct mem_rd *r)
{
    char copy[sizeof r->line];
    struct mem_ch c;
    int v, ch = 0;

    r->line[r->n] = 0;
    memcpy(copy, r->line, sizeof copy);
    r->n = 0;
    if (parse_line(copy, r->list) >= 0)
        return;
    if ((v = open705_line(r->line, &c)) < 0)
        r->bad++;
    if (v <= 0)
        return;
    while (ch < MEM_N && r->list[ch].hz)
        ch++;                           /* one after another, in the file's order */
    if (ch < MEM_N)
        r->list[ch] = c;
    else
        r->more++;
    r->open705++;
}

static void rd_text(struct mem_rd *r, const char *in, uint32_t n)
{
    for (; n; n--, in++) {
        if (*in == '\n')
            rd_line(r);
        else if (*in != '\r' && r->n < (int)sizeof r->line - 1)
            r->line[r->n++] = *in;
    }
}

/* the channels found, one given twice counted once */
static int rd_end(struct mem_rd *r)
{
    int found = 0;

    if (r->n)
        rd_line(r);
    for (int i = 0; i < MEM_N; i++)
        found += r->list[i].hz != 0;
    return found;
}

int memory_parse(const char *in, struct mem_ch *out_list, int *bad)
{
    struct mem_rd r = { .list = out_list };
    int found;

    memset(out_list, 0, MEM_N * sizeof out_list[0]);
    rd_text(&r, in, strlen(in));
    found = rd_end(&r);
    if (bad)
        *bad = r.bad;
    return found;
}

int memory_format(char *out, int size, const struct mem_ch *in)
{
    int n = format(out, size,
                   "# Open705 memory channels: CH,FREQUENCY (MHz),MODE,NAME\r\n"
                   "# CH 1..%d; MODE as the radio shows it; NAME up to %d characters,\r\n"
                   "# no commas. The radio rewrites this file when they are changed on it.\r\n"
                   "CH,FREQUENCY,MODE,NAME\r\n", MEM_N, MEM_NAME);

    for (int i = 0; i < MEM_N; i++) {
        const struct mem_ch *c = &in[i];

        if (!c->hz)
            continue;
        if (n >= size - LINE_MAX)
            return -1;
        n += format(out + n, size - n, "%d,%lu.%06lu,%s,%s\r\n", i + 1,
                    (unsigned long)(c->hz / 1000000u), (unsigned long)(c->hz % 1000000u),
                    memory_mode_name(c->mode), c->name);
    }
    return n < size ? n : -1;
}

/* --------------------------------------------- the extras (MEMEXT.CSV)
 *
 * MEMEXT.CSV holds, beside MEMORY.CSV, a channel's repeater shift, CTCSS
 * or DCS tone and FM-N width. Its columns, as the CHIRP import writes them
 * (crates/chirp, docs/CHIRP.md), are
 *   CH,FREQUENCY,DUPLEX,OFFSET,TXSQ,RXSQ,SKIP,NARROW,TX,COMMENT
 * with DUPLEX "", "-", "+", "split" or "off"; OFFSET in MHz for "-"/"+",
 * for "split" the transmit frequency itself;
 * TXSQ/RXSQ "" or "T<Hz>" (a CTCSS tone, "T88.5") or "D<nnn><N|R>" (a DCS
 * code, "D023N"); NARROW "N". The reader here keeps the shift/tone/width;
 * SKIP, TX (the receive-only mark) and COMMENT are the CHIRP import's and
 * are not set on this radio. */

/* a TXSQ/RXSQ field @s: 0 none, 1 a CTCSS tone (*@v its index), 2 a DCS
 * code (*@v the code, *@inv its polarity); -1 if it is not one */
static int ext_sq(const char *s, int *v, int *inv)
{
    if (!*s)
        return 0;
    if (s[0] == 'T') {                  /* "T88.5": tenths of a hertz */
        uint32_t whole = 0, tenth;
        const char *p = s + 1, *dot = strchr(s, '.');

        if (!dot || !p[0])
            return -1;
        for (; p < dot; p++) {
            if (*p < '0' || *p > '9' || whole > 3000)
                return -1;
            whole = whole * 10 + (uint32_t)(*p - '0');
        }
        if (dot[1] < '0' || dot[1] > '9' || dot[2])
            return -1;
        tenth = (uint32_t)(dot[1] - '0');
        for (int i = 0; i < TONE_CTCSS_N; i++)
            if (tone_ctcss_dhz[i] == whole * 10 + tenth) {
                *v = i;
                return 1;
            }
        return -1;
    }
    if (s[0] == 'D' && s[1] && s[2] && s[3] && (s[4] == 'N' || s[4] == 'R') && !s[5]) {
        int code = 0;

        for (int i = 1; i <= 3; i++) {
            if (s[i] < '0' || s[i] > '7')
                return -1;
            code = code * 8 + (s[i] - '0');
        }
        if (tone_dcs_index(code) < 0)
            return -1;
        *v = code;
        *inv = s[4] == 'R';
        return 1;                       /* 1 here too: the kind is told by DCS below */
    }
    return -1;
}

int memory_ext_parse_line(char *line, int *ch, struct mem_ch *out)
{
    char *f[13];
    int k = 0;
    uint32_t n, hz;
    int tk, rk, tv = 0, rv = 0, tinv = 0, rinv = 0, td, rd;

    line = trim(line);
    if (!*line || *line == '#')
        return 0;
    f[k++] = line;
    for (char *p = line; *p; p++)
        if (*p == ',') {
            *p = 0;
            if (k == 13)
                return -1;              /* too many fields */
            f[k++] = p + 1;
        }
    for (int i = 0; i < k; i++)
        f[i] = trim(f[i]);
    if (same_name(f[0], "CH"))
        return 0;                       /* the header line */
    if ((k != 10 && k != 13) || !number(f[0], MEM_N, &n) || n < 1 || !frequency(f[1], &hz))
        return -1;
    memset(out, 0, sizeof *out);
    out->hz = hz;
    /* DUPLEX and OFFSET */
    if (!*f[2])
        out->dup = MEM_DUP_SIMPLEX;
    else if (!strcmp(f[2], "-"))
        out->dup = MEM_DUP_MINUS;
    else if (!strcmp(f[2], "+"))
        out->dup = MEM_DUP_PLUS;
    else if (same_name(f[2], "split") && *f[3])
        out->dup = MEM_DUP_SPLIT;
    else if (same_name(f[2], "split") || same_name(f[2], "off"))
        out->dup = MEM_DUP_SIMPLEX;     /* nothing to set: kept verbatim, no shift */
    else
        return -1;
    if (out->dup != MEM_DUP_SIMPLEX && *f[3] && !frequency(f[3], &out->offset))
        return -1;
    if (k == 13 && (*f[10] || *f[11] || *f[12]) &&          /* D-STAR's route, whole or not at all */
        (dv_cs_take(DV_CS_UR, *f[10] ? f[10] : "CQCQCQ", out->ur) || dv_cs_take(DV_CS_R1, f[11], out->r1) ||
         dv_cs_take(DV_CS_R2, f[12], out->r2) || dv_cs_pair(out->r1, out->r2)))
        return -1;
    /* TXSQ and RXSQ: our one combined tone mode (tone_sql.h) */
    td = f[4][0] == 'D';
    rd = f[5][0] == 'D';
    tk = ext_sq(f[4], &tv, &tinv);
    rk = ext_sq(f[5], &rv, &rinv);
    if (tk < 0 || rk < 0)
        return -1;
    if (td || rd) {                     /* a DCS code either way: DTCS */
        out->tmode = TONE_DTCS;
        out->dcs = (uint16_t)(td ? tv : rv);
        out->dcs_inv = (uint8_t)(td ? tinv : rinv);
    } else if (tk && rk) {              /* a tone sent and wanted back: TSQL */
        out->tmode = TONE_TSQL;
        out->ctcss = (uint8_t)tv;
    } else if (tk) {                    /* sent only: TONE */
        out->tmode = TONE_TONE;
        out->ctcss = (uint8_t)tv;
    } else if (rk) {                    /* wanted back only: as TSQL (decode) */
        out->tmode = TONE_TSQL;
        out->ctcss = (uint8_t)rv;
    } else {
        out->tmode = TONE_OFF;
    }
    if (!strcmp(f[7], "N"))
        out->narrow = 1;
    else if (*f[7])
        return -1;
    out->ext_keep = 1;
    *ch = (int)n;
    return 1;
}

int memory_ext_any(const struct mem_ch *c)
{
    return c->dup != MEM_DUP_SIMPLEX || c->tmode != TONE_OFF || c->narrow || c->ur[0];
}

/* a TXSQ/RXSQ column for @c into @out (@size): its length. @tx: the send
 * side (TONE and TSQL send; TONE does not open on it) */
static int ext_sq_fmt(char *out, int size, const struct mem_ch *c, int tx)
{
    int send = c->tmode == TONE_TONE || c->tmode == TONE_TSQL || c->tmode == TONE_DTCS;
    int recv = c->tmode == TONE_TSQL || c->tmode == TONE_DTCS;

    if (!(tx ? send : recv))
        return 0;
    if (c->tmode == TONE_DTCS) {
        int code = c->dcs;

        return format(out, size, "D%d%d%d%c", (code >> 6) & 7, (code >> 3) & 7, code & 7,
                      c->dcs_inv ? 'R' : 'N');
    }
    {
        uint16_t dhz = c->ctcss < TONE_CTCSS_N ? tone_ctcss_dhz[c->ctcss] : 0;

        return format(out, size, "T%u.%u", dhz / 10, dhz % 10);
    }
}

int memory_ext_format_line(char *out, int size, int ch, const struct mem_ch *c)
{
    const char *dup = c->dup == MEM_DUP_MINUS ? "-" : c->dup == MEM_DUP_PLUS ? "+" :
                      c->dup == MEM_DUP_SPLIT ? "split" : "";
    int n;

    n = format(out, size, "%d,%lu.%06lu,%s,", ch,
               (unsigned long)(c->hz / 1000000u), (unsigned long)(c->hz % 1000000u), dup);
    if (c->dup != MEM_DUP_SIMPLEX)
        n += format(out + n, size > n ? size - n : 0, "%lu.%06lu",
                    (unsigned long)(c->offset / 1000000u), (unsigned long)(c->offset % 1000000u));
    n += format(out + n, size > n ? size - n : 0, ",");
    n += ext_sq_fmt(out + n, size > n ? size - n : 0, c, 1);
    n += format(out + n, size > n ? size - n : 0, ",");
    n += ext_sq_fmt(out + n, size > n ? size - n : 0, c, 0);
    /* SKIP, NARROW, TX (receive-only), COMMENT */
    n += format(out + n, size > n ? size - n : 0, ",,%s,,", c->narrow ? "N" : "");
    if (c->ur[0]) {                     /* UR,RPT1,RPT2: read back by dv_cs_take, a command as its letter */
        char u[9], r1[9], r2[9];

        dv_cs_trim(c->ur, 8, u);
        dv_cs_trim(c->r1, 8, r1);
        dv_cs_trim(c->r2, 8, r2);
        n += format(out + n, size > n ? size - n : 0, ",%s,%s,%s", trim(u), r1, r2);
    }
    n += format(out + n, size > n ? size - n : 0, "\r\n");
    return n < size ? n : -1;
}

/* ------------------------------------------------------------ the card */

void memory_load(void)
{
    struct file_job *j;
    struct mem_rd r = { 0 };
    struct fat_reader fr;
    uint32_t dir, cluster, size;
    int found, e = 0;

    card_read = 1;
    if (!ic705_dir || sdp_file_dir(SDF_MEMORY, &dir) || fat_find_in(dir, MEM_FILE, 0, &cluster, &size))
        return;                         /* none yet: written at the first change */
    if (!(j = job_take())) {
        LOGW("%s: no room in the heap to read it", MEM_FILE);
        return;
    }
    memset(j->ch, 0, sizeof j->ch);
    r.list = j->ch;
    fat_reader_open(&fr, cluster, size);
    for (uint32_t at = 0, n; at < size && size <= FILE_MAX && !e; at += n) {
        n = size - at < PART ? size - at : PART;
        if (!(e = fat_read_at(&fr, at, (uint8_t *)j->text, n)))
            rd_text(&r, j->text, n);
    }
    if (size > FILE_MAX || e) {
        LOGW("%s: too big, or not read", MEM_FILE);
        vPortFree(j);
        return;
    }
    found = rd_end(&r);
    taskENTER_CRITICAL();
    memcpy(chans, j->ch, sizeof chans);
    chans_seq++;
    taskEXIT_CRITICAL();
    vPortFree(j);
    keep_file = r.open705 > 0;
    if (r.open705)
        LOGW("%s is Open705's: %d of its channels read, %d more do not fit; kept as %s at the first change",
             MEM_FILE, r.open705 - r.more, r.more, MEM_705_FILE);
    if (r.bad)
        LOGW("%s: %d channels, %d lines skipped (not CH,FREQUENCY,MODE,NAME)", MEM_FILE, found, r.bad);
    else
        LOGI("%s: %d channels", MEM_FILE, found);
    memext_load();
}

/* MEMEXT.CSV's extras into the channels already loaded: each line whose CH
 * and FREQUENCY match a channel takes effect (the shift, tone and width);
 * other lines (a channel not there, or a different frequency) are left for
 * MEMORY.CSV to catch up, and kept as they are on the next write. */
static void memext_load(void)
{
    char *buf, *line, *nl;
    uint32_t dir, cluster, size;
    int kept = 0, bad = 0, ch;
    struct mem_ch x;

    if (sdp_file_dir(SDF_MEMEXT, &dir) || fat_find_in(dir, MEMEXT_FILE, 0, &cluster, &size))
        return;                         /* none: the channels keep their defaults */
    if (!heap_room(EXT_MAX + 1) || !(buf = pvPortMalloc(EXT_MAX + 1))) {
        LOGW("%s: no room in the heap to read it", MEMEXT_FILE);
        return;
    }
    if (size >= EXT_MAX || fat_load(cluster, size, (uint8_t *)buf, EXT_MAX)) {
        LOGW("%s: too big, or not read", MEMEXT_FILE);
        vPortFree(buf);
        return;
    }
    buf[size] = 0;
    for (line = buf; *line; line = nl) {
        char one[EXT_LINE];
        int n = 0;

        nl = line;
        while (*nl && *nl != '\n')
            nl++;
        for (char *p = line; p < nl && n < (int)sizeof one - 1; p++)
            if (*p != '\r')
                one[n++] = *p;
        one[n] = 0;
        if (*nl)
            nl++;
        int r = memory_ext_parse_line(one, &ch, &x);
        if (r < 0) {
            bad++;
            continue;
        }
        if (r == 0 || ch < 1 || ch > MEM_N)
            continue;
        taskENTER_CRITICAL();
        if (chans[ch - 1].hz == x.hz) {     /* the same channel MEMORY.CSV holds */
            chans[ch - 1].dup = x.dup;
            chans[ch - 1].offset = x.offset;
            chans[ch - 1].tmode = x.tmode;
            chans[ch - 1].ctcss = x.ctcss;
            chans[ch - 1].dcs = x.dcs;
            chans[ch - 1].dcs_inv = x.dcs_inv;
            chans[ch - 1].narrow = x.narrow;
            memcpy(chans[ch - 1].ur, x.ur, sizeof x.ur);
            memcpy(chans[ch - 1].r1, x.r1, sizeof x.r1);
            memcpy(chans[ch - 1].r2, x.r2, sizeof x.r2);
            chans[ch - 1].ext_keep = 1;
            kept++;
        }
        taskEXIT_CRITICAL();
    }
    if (kept) {
        taskENTER_CRITICAL();
        chans_seq++;                    /* the list shows the extras */
        taskEXIT_CRITICAL();
    }
    vPortFree(buf);
    if (bad)
        LOGW("%s: %d channels, %d lines skipped", MEMEXT_FILE, kept, bad);
    else
        LOGI("%s: %d channels", MEMEXT_FILE, kept);
}

void memory_reload_ext(void)
{
    memext_load();                      /* merge the file's extras; nothing saved */
}

/* Open705's own MEMORY.CSV in @dir, maybe with more channels than fit
 * here: kept as MEMORY.705, never written over. 0, or a card error. */
static int keep_705(uint32_t dir)
{
    int r;

    if (!keep_file)
        return 0;
    r = fat_done(fat_delete(dir, MEM_705_FILE));
    if (!r || r == E_NOFILE)
        r = fat_rename(dir, MEM_FILE, MEM_705_FILE);
    if (!r || r == E_NOFILE)
        keep_file = r = 0;
    return r;
}

/* ------------------------------------------- a list from the computer */

int memory_unsaved(void)
{
    return unsaved;
}

const char *memory_file_why(int ext, char *text)
{
    static char why[64];
    struct mem_rd r = { 0 };
    struct file_job *j;
    int line = 0, found;

    if (ext) {
        for (char *p = text; *p;) {
            char one[EXT_LINE];
            int n = 0, ch;
            struct mem_ch x;

            line++;
            for (; *p && *p != '\n'; p++)
                if (*p != '\r' && n < (int)sizeof one - 1)
                    one[n++] = *p;
            if (*p)
                p++;
            one[n] = 0;
            if (memory_ext_parse_line(one, &ch, &x) < 0) {
                format(why, sizeof why, "line %d is not a channel's extras", line);
                return why;
            }
        }
        return 0;
    }
    if (!(j = job_take()))
        return "no room in the radio's memory to check it: try again";
    memset(j->ch, 0, sizeof j->ch);
    r.list = j->ch;
    rd_text(&r, text, strlen(text));
    found = rd_end(&r);
    vPortFree(j);
    if (r.open705)
        return "Open705's own list, not CH,FREQUENCY,MODE,NAME";
    if (r.bad) {
        format(why, sizeof why, "%d lines are not CH,FREQUENCY,MODE,NAME", r.bad);
        return why;
    }
    return found ? 0 : "no channels in it";
}

int memory_file_put(int ext, const uint8_t *text, uint32_t n, uint16_t date, uint16_t time)
{
    uint32_t dir, seq = chans_seq;
    int r = sdp_file_dir(ext ? SDF_MEMEXT : SDF_MEMORY, &dir);

    if (!r && !ext)
        r = keep_705(dir);
    if (!r)
        r = fat_done(fat_write(dir, ext ? MEMEXT_FILE : MEM_FILE, text, n, date, time));
    if (r || ext)
        return r;
    memory_load();
    return seq == chans_seq ? E_NOMEM : 0;  /* written, but not in use: at the next start */
}

static void save(void)
{
    struct file_job *j = job_take();
    uint32_t dir;
    int n, r;

    if (!j) {
        LOGW("%s: no room in the heap to write it: tried again", MEM_FILE);
        taskENTER_CRITICAL();
        changed_at = xTaskGetTickCount();   /* still unsaved: again in a while */
        taskEXIT_CRITICAL();
        return;
    }
    taskENTER_CRITICAL();
    memcpy(j->ch, chans, sizeof j->ch);
    unsaved = 0;                          /* a change from here on writes again */
    taskEXIT_CRITICAL();
    n = memory_format(j->text, TEXT_MAX, j->ch);
    if (n < 0) {
        LOGW("%s: does not fit", MEM_FILE);
        vPortFree(j);
        return;
    }
    r = sdp_file_dir(SDF_MEMORY, &dir);
    if (!r)
        r = keep_705(dir);
    if (!r)
        r = fat_done(fat_write(dir, MEM_FILE, (const uint8_t *)j->text, (uint32_t)n, DATE, 0));
    vPortFree(j);
    if (!r)
        r = memext_save();                /* the extras beside it */
    if (r) {
        LOGW("%s: %s", MEM_FILE, error_name(r));
        taskENTER_CRITICAL();
        unsaved = 1;                      /* again in a while */
        changed_at = xTaskGetTickCount();
        taskEXIT_CRITICAL();
    }
}

/* MEMEXT.CSV beside MEMORY.CSV: rewritten from the channels, keeping a
 * channel's own line (its SKIP/receive-only/COMMENT columns, the CHIRP
 * import's) as it was while the channel has not been re-stored (ext_keep);
 * a re-stored channel gets a fresh line from what the radio held; a channel
 * with no extra is left out. Returns 0, E_NOMEM with no heap (so the caller
 * writes it later), or a card error. The file is always rewritten whole
 * (just the two header lines when nothing has an extra), as MEMORY.CSV is. */
static int memext_save(void)
{
    struct ext_job *e;
    uint32_t dir, cluster, size;
    int n, r, ch;
    struct mem_ch x;
    struct mem_ch *snap;

    if (sdp_file_dir(SDF_MEMEXT, &dir))
        return 0;                       /* no place for it yet */
    if (!heap_room(sizeof *e) || !(e = pvPortMalloc(sizeof *e)))
        return E_NOMEM;
    snap = e->snap;
    taskENTER_CRITICAL();
    memcpy(snap, chans, sizeof e->snap);
    taskEXIT_CRITICAL();
    memset(e->off, 0, sizeof e->off);
    memset(e->len, 0, sizeof e->len);
    e->old[0] = 0;
    /* the old file, to keep each channel's own columns verbatim */
    if (!fat_find_in(dir, MEMEXT_FILE, 0, &cluster, &size) && size < EXT_MAX &&
        !fat_load(cluster, size, (uint8_t *)e->old, EXT_MAX)) {
        char *line, *nl;

        e->old[size] = 0;
        for (line = e->old; *line; line = nl) {
            char one[EXT_LINE];
            int m = 0;
            uint32_t len;

            nl = line;
            while (*nl && *nl != '\n')
                nl++;
            len = (uint32_t)(nl - line);
            while (len && line[len - 1] == '\r')
                len--;                  /* the CRLF is added back when copied */
            for (uint32_t p = 0; p < len && m < (int)sizeof one - 1; p++)
                one[m++] = line[p];
            one[m] = 0;
            if (memory_ext_parse_line(one, &ch, &x) == 1 && ch >= 1 && ch <= MEM_N) {
                e->off[ch - 1] = (uint16_t)(line - e->old) + 1;
                e->len[ch - 1] = (uint16_t)len;
            }
            if (*nl)
                nl++;
        }
    }
    n = format(e->out, EXT_MAX,
               "# ShackBox memory channel extras: a line counts only if CH and FREQUENCY match MEMORY.CSV\r\n"
               "CH,FREQUENCY,DUPLEX,OFFSET,TXSQ,RXSQ,SKIP,NARROW,TX,COMMENT\r\n");
    for (int i = 0; i < MEM_N && n >= 0; i++) {
        struct mem_ch *c = &snap[i];

        if (!c->hz || !(c->ext_keep || memory_ext_any(c)))
            continue;
        if (c->ext_keep && e->off[i]) {         /* keep the channel's own line */
            uint16_t len = e->len[i];

            if ((uint32_t)n + len + 2 >= EXT_MAX) {
                n = -1;
                break;
            }
            memcpy(e->out + n, e->old + e->off[i] - 1, len);
            n += len;
            e->out[n++] = '\r';
            e->out[n++] = '\n';
        } else {                                /* a fresh line from the radio */
            int k = memory_ext_format_line(e->out + n, EXT_MAX - n, i + 1, c);

            n = k < 0 ? -1 : n + k;
        }
    }
    if (n < 0) {
        LOGW("%s: does not fit", MEMEXT_FILE);
        vPortFree(e);
        return E_TOOBIG;
    }
    r = fat_done(fat_write(dir, MEMEXT_FILE, (const uint8_t *)e->out, (uint32_t)n, DATE, 0));
    vPortFree(e);
    if (r)
        LOGW("%s: %s", MEMEXT_FILE, error_name(r));
    return r;
}

void memory_poll(void)
{
    if (card_read && unsaved && ic705_dir && xTaskGetTickCount() - changed_at >= SAVE_DELAY)
        save();
}

void memory_flush(void)
{
    if (card_read && unsaved && ic705_dir)
        save();
}
