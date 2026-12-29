/* CHIRP.CSV on the card: see chirp_file.h */
#undef LOG_TAG
#define LOG_TAG "chirp"
#include "FreeRTOS.h"
#include "task.h"
#include "chirp_file.h"
#include "duplex.h"
#include "errors.h"
#include "fat.h"
#include "heap_room.h"
#include "lib.h"
#include "log.h"
#include "radio.h"
#include "remote.h"
#include "sd_paths.h"
#include "sd.h"
#include "radio_region.h"

#define DATE  0x5B87                    /* 2025-12-07: no clock yet (as memory.c) */
#define LBA_N 64                        /* clusters mapped: 128 KB at 2 KB a cluster */
#define OLD_MAX (64 * 1024)             /* a MEMORY.CSV copied to MEMORY.OLD at most */
#define BARRIER() __asm__ volatile("" ::: "memory")

/* MEMEXT.CSV's first lines (docs/cloud/chirp-import.md) */
#define EXT_HEAD "# ShackBox memory channel extras: a line counts only if CH and FREQUENCY match MEMORY.CSV\r\n" \
                 "CH,FREQUENCY,DUPLEX,OFFSET,TXSQ,RXSQ,SKIP,NARROW,TX,COMMENT\r\n"

enum { JOB_NONE, JOB_IMPORT, JOB_EXPORT, JOB_EXPORT_REPLACE, JOB_APPLY };

/* the import's heap block, kept until chirp_file_done(); the reader's
 * work area at its end (sbx_chirp_work_size() bytes, while reading) */
struct job {
    struct chirp_import imp;
    uint32_t lba[LBA_N];
    uint8_t sector[512] __attribute__((aligned(4)));
    sbx_chirp_report rep;
    sbx_chirp_chan chan;
    uint8_t work[] __attribute__((aligned(8)));
};

static struct job *job;
static volatile int asked = JOB_NONE;
static volatile int state = CHIRP_F_IDLE;
static volatile int forget;             /* done while busy: the outcome not wanted */
static int exported, applied, ext_ok;

/* ------------------------------------------------------------ the place */

uint32_t chirp_file_dir(void)
{
    uint32_t dir;

    if (!ic705_dir && card_open())
        return 0;
    return ic705_dir && !sdp_file_dir(SDF_CHIRP, &dir) ? dir : 0;
}

const char *chirp_file_path(void)
{
    static char t[40];                  /* (the gui task's) */

    sdp_file_path(SDF_CHIRP, t, sizeof t);
    return t;
}

/* ------------------------------------------------------------ the GUI task */

static void ask(int what)
{
    if (state == CHIRP_F_BUSY)
        return;
    if (what != JOB_APPLY)
        chirp_file_done();
    asked = what;
    BARRIER();
    state = CHIRP_F_BUSY;
}

void chirp_file_import(void)
{
    ask(JOB_IMPORT);
}

void chirp_file_export(int replace)
{
    ask(replace ? JOB_EXPORT_REPLACE : JOB_EXPORT);
}

int chirp_file_state(void)
{
    int s = state;

    BARRIER();
    return s;
}

const struct chirp_import *chirp_file_import_list(void)
{
    return state == CHIRP_F_READ && job ? &job->imp : 0;
}

int chirp_file_exported(void)
{
    return state == CHIRP_F_WROTE ? exported : 0;
}

int chirp_file_apply(void)
{
    if (state != CHIRP_F_READ || !job || !job->imp.taken)
        return 0;
    ask(JOB_APPLY);
    return 1;
}

int chirp_file_applied(int *ext_written)
{
    if (ext_written)
        *ext_written = state == CHIRP_F_APPLIED && ext_ok;
    return state == CHIRP_F_APPLIED ? applied : 0;
}

void chirp_file_done(void)
{
    if (state == CHIRP_F_BUSY) {
        forget = 1;                     /* the remote task's: it lets it go when done */
        return;
    }
    if (job) {
        vPortFree(job);
        job = 0;
    }
    state = CHIRP_F_IDLE;
}

void chirp_file_ranges(char *out, int size, const struct chirp_import *imp)
{
    int n = 0;

    out[0] = 0;
    for (int ch = 0; ch < MEM_N; ch++) {
        int end = ch, k;
        char t[16];

        if (!imp->set[ch])
            continue;
        while (end + 1 < MEM_N && imp->set[end + 1])
            end++;
        k = end > ch ? format(t, sizeof t, "%s%d-%d", n ? ", " : "", ch + 1, end + 1)
                     : format(t, sizeof t, "%s%d", n ? ", " : "", ch + 1);
        if (n + k + 5 > size) {         /* room for ", ..." and the 0 */
            if (n + 5 <= size)
                format(out + n, size - n, "%s...", n ? ", " : "");
            return;
        }
        memcpy(out + n, t, (unsigned)k + 1);
        n += k;
        ch = end;
    }
}

const char *chirp_file_drop_name(int i)
{
    static const char *const names[CHIRP_DROPS_N] = { "name", "comment", "D-STAR calls", "power" };

    return i >= 0 && i < CHIRP_DROPS_N ? names[i] : "?";
}

/* ------------------------------------------------------------ staging */

static void keep_line(struct chirp_line *list, int *n, const sbx_chirp_report *rep, int why)
{
    if (*n >= CHIRP_FIRST)
        return;
    list[*n].line = (int)rep->line;
    list[*n].ch = rep->ch;
    list[*n].why = why;
    ++*n;
}

void chirp_file_stage(struct chirp_import *imp, const sbx_chirp_report *rep, const sbx_chirp_chan *c)
{
    imp->rows++;
    if (rep->outcome == SBX_CHIRP_SKIPPED || c->ch < 1 || c->ch > MEM_N || imp->set[c->ch - 1]) {
        imp->skipped++;                 /* (the library refuses a Location again itself) */
        keep_line(imp->refused, &imp->n_refused, rep,
                  rep->outcome == SBX_CHIRP_SKIPPED ? rep->why : SBX_CHIRP_WHY_LOCATION_REPEAT);
        return;
    }
    imp->set[c->ch - 1] = 1;
    imp->ch[c->ch - 1] = *c;
    imp->taken++;
    if (rep->outcome == SBX_CHIRP_RX_ONLY || c->rx_only) {
        imp->rx_only++;
        keep_line(imp->rxo, &imp->n_rxo, rep, c->rx_only ? c->rx_only : rep->why);
    }
    for (int i = 0; i < CHIRP_DROPS_N; i++)
        if (c->drops & (1u << i))
            imp->drops[i]++;
}

int chirp_file_has_extras(const sbx_chirp_chan *c)
{
    return c->duplex != SBX_CHIRP_DUPLEX_SIMPLEX || c->tx_sq || c->rx_sq || c->skip || c->narrow ||
           c->rx_only || c->comment[0] || c->route[0][0];
}

/* ------------------------------------------------------------ the remote task */

/* @n bytes of the file through the reader; each row staged. 0, or <0. */
static int feed(const uint8_t *p, uint32_t n)
{
    while (n) {
        uint32_t used = 0;
        int r = sbx_chirp_feed_in(job->work, p, n, &used, &job->rep, &job->chan);

        if (r < 0)
            return r;
        if (used > n)
            used = n;
        p += used;
        n -= used;
        if (r == 1)
            chirp_file_stage(&job->imp, &job->rep, &job->chan);
        else
            break;                      /* all taken */
    }
    return 0;
}

/* the file through the reader (its work area set up): CHIRP_F_* */
static int read_rows(uint32_t cluster, uint32_t size)
{
    uint32_t spc;
    int k, r;

    if ((k = fat_map(cluster, size, job->lba, LBA_N, &spc)) < 0) {
        LOGW("%s: %s", CHIRP_FILE, error_name(k));
        return k == E_TOOBIG ? CHIRP_F_BIG : CHIRP_F_ERROR;
    }
    for (uint32_t o = 0; o < size; o += 512) {
        uint32_t n = size - o < 512 ? size - o : 512;

        if ((r = sd_read(job->lba[o / (512 * spc)] + o / 512 % spc, 1, job->sector))) {
            LOGW("%s: %s", CHIRP_FILE, error_name(r));
            return CHIRP_F_ERROR;
        }
        if (feed(job->sector, n))
            return CHIRP_F_ERROR;
    }
    while ((r = sbx_chirp_end_in(job->work, &job->rep, &job->chan)) == 1)
        chirp_file_stage(&job->imp, &job->rep, &job->chan);
    if (r < 0)
        return CHIRP_F_ERROR;
    r = sbx_chirp_header_in(job->work);
    LOGI("%s: %d rows, %d channels staged (%d receive-only), %d refused", CHIRP_FILE, job->imp.rows,
         job->imp.taken, job->imp.rx_only, job->imp.skipped);
    return r == SBX_CHIRP_H_OK ? CHIRP_F_READ : r == SBX_CHIRP_H_NOTCHIRP ? CHIRP_F_NOTCHIRP : CHIRP_F_EMPTY;
}

static int import(void)
{
    uint32_t dir, cluster, size, ws = sbx_chirp_work_size();
    sbx_chirp_opts o;
    int s;

    if (!(dir = chirp_file_dir()))
        return CHIRP_F_NOCARD;
    if (fat_find_in(dir, CHIRP_FILE, 0, &cluster, &size))
        return CHIRP_F_NOFILE;
    if (!size)
        return CHIRP_F_EMPTY;
    if (size > CHIRP_FILE_MAX)
        return CHIRP_F_BIG;
    if (!heap_room(sizeof *job + ws) || !(job = pvPortMalloc(sizeof *job + ws)))
        return CHIRP_F_NOMEM;
    memset(job, 0, sizeof *job);
    /* the receive-only mark's table: the library's copy of tx_guard's for
     * the plan in force (US or Japan; the UK, EU and narrow plans lie
     * within the US one, and tx_guard still holds each radio to its own
     * plan at every key-up, whatever the mark says) */
    o.region = radio_region_jp() ? SBX_CHIRP_REGION_JP : SBX_CHIRP_REGION_US;
    o.stock_plan = -1;
    o.can_tune = radio_can_tune;
    if (sbx_chirp_init_in(job->work, ws, &o))
        return CHIRP_F_ERROR;
    s = read_rows(cluster, size);
    sbx_chirp_work_done(job->work);     /* the staged channels stay, the reader is done */
    return s;
}

/* @name of @dir into a block from the heap (to free), its length into *@n;
 * 0 with *@r 0 when there is no such file (or it is empty), else *@r the
 * card's error */
static uint8_t *load(uint32_t dir, const char *name, uint32_t max, uint32_t *n, int *r)
{
    uint32_t cluster, size, room;
    uint8_t *b;

    *n = 0;
    if ((*r = fat_find_in(dir, name, 0, &cluster, &size)) || !size) {
        if (*r == E_NOFILE)
            *r = 0;
        return 0;
    }
    if (size > max) {
        *r = E_TOOBIG;
        return 0;
    }
    room = (size + 511) / 512 * 512;    /* fat_load reads whole sectors */
    if (!heap_room(room) || !(b = pvPortMalloc(room))) {
        *r = E_NOMEM;
        return 0;
    }
    if ((*r = fat_load(cluster, size, b, room))) {
        vPortFree(b);
        return 0;
    }
    *n = size;
    return b;
}

/* @name copied to @old in @dir, if it is there: 0 or the card's error.
 * Its text kept in *@keep (to free) when @keep is not 0. */
static int backup(uint32_t dir, const char *name, const char *old, uint32_t max, uint8_t **keep, uint32_t *n)
{
    uint8_t *b;
    int r;

    b = load(dir, name, max, n, &r);
    if (b && (r = fat_done(fat_write(dir, old, b, *n, DATE, 0))))
        LOGW("%s: %s", old, error_name(r));
    else if (b)
        LOGI("%s copied to %s", name, old);
    if (keep && !r)
        *keep = b;
    else
        vPortFree(b);
    return r;
}

/* the CH of a MEMEXT.CSV line, 0 for a comment, the header or a bad one */
static int line_ch(const uint8_t *s, uint32_t n)
{
    int ch = 0;
    uint32_t i = 0;

    while (i < n && s[i] >= '0' && s[i] <= '9' && ch <= MEM_N)
        ch = ch * 10 + (s[i++] - '0');
    return i && i < n && s[i] == ',' && ch >= 1 && ch <= MEM_N ? ch : 0;
}

/* MEMEXT.CSV's new text into @out: the head, then by channel the staged
 * channels' extras, and the old file's lines for the others. Its length,
 * or -1 if it does not fit. */
static int ext_text(char *out, int size, const uint8_t *old, uint32_t n_old, int *lines)
{
    int n = format(out, size, "%s", EXT_HEAD);

    *lines = 0;
    for (int ch = 1; ch <= MEM_N; ch++) {
        if (job->imp.set[ch - 1]) {
            int k;

            if (!chirp_file_has_extras(&job->imp.ch[ch - 1]))
                continue;
            if ((k = sbx_chirp_ext_line(&job->imp.ch[ch - 1], out + n, (uint32_t)(size - n))) < 0)
                return -1;
            n += k;
            ++*lines;
            continue;
        }
        for (uint32_t at = 0; old && at < n_old;) {     /* the old lines for this one, kept */
            uint32_t end = at, len;

            while (end < n_old && old[end] != '\n')
                end++;
            len = end - at;
            while (len && old[at + len - 1] == '\r')
                len--;
            if (line_ch(old + at, len) == ch) {
                if (n + (int)len + 3 > size)
                    return -1;
                memcpy(out + n, old + at, len);
                n += (int)len;
                out[n++] = '\r';
                out[n++] = '\n';
                ++*lines;
            }
            at = end + 1;
        }
    }
    return n < size ? n : -1;
}

static int apply(void)
{
    uint32_t mdir, edir, n_mem = 0, n_ext = 0;
    uint8_t *ext_old = 0;
    char *text;
    int r, len, lines;

    applied = ext_ok = 0;
    if (!job || !chirp_file_dir())
        return CHIRP_F_NOCARD;
    if (sdp_file_dir(SDF_MEMORY, &mdir) || sdp_file_dir(SDF_MEMEXT, &edir))
        return CHIRP_F_ERROR;
    /* the .OLD copies first: without them nothing changes */
    if ((r = backup(mdir, MEM_FILE, MEM_OLD_FILE, OLD_MAX, 0, &n_mem)) ||
        (r = backup(edir, MEMEXT_FILE, MEMEXT_OLD_FILE, CHIRP_EXT_MAX, &ext_old, &n_ext))) {
        LOGW("not imported: the .OLD copies not made (%s)", error_name(r));
        return CHIRP_F_NOBACKUP;
    }
    for (int ch = 0; ch < MEM_N; ch++)
        if (job->imp.set[ch]) {
            const sbx_chirp_chan *c = &job->imp.ch[ch];
            struct mem_ch m;

            memset(&m, 0, sizeof m);
            m.hz = c->rx_hz;
            m.mode = (int8_t)c->mode;
            memcpy(m.name, c->name, MEM_NAME);
            m.name[MEM_NAME] = 0;
            memory_put(ch, &m);
            applied++;
        }
    memory_flush();                     /* MEMORY.CSV now, not in a few seconds */
    if (!heap_room(CHIRP_EXT_MAX) || !(text = pvPortMalloc(CHIRP_EXT_MAX))) {
        LOGW("%s: no memory to write it", MEMEXT_FILE);
    } else {
        len = ext_text(text, CHIRP_EXT_MAX, ext_old, n_ext, &lines);
        if (len < 0)
            LOGW("%s: does not fit", MEMEXT_FILE);
        else if (!lines && !ext_old)
            ext_ok = 1;                 /* nothing to keep: no file needed */
        else if ((r = fat_done(fat_write(edir, MEMEXT_FILE, (const uint8_t *)text, (uint32_t)len, DATE, 0))))
            LOGW("%s: %s", MEMEXT_FILE, error_name(r));
        else
            ext_ok = 1;
        vPortFree(text);
    }
    vPortFree(ext_old);
    if (ext_ok)
        memory_reload_ext();            /* the channels keep the extras just written */
    LOGI("%s: %d channels imported (%d receive-only); %s %s", CHIRP_FILE, applied, job->imp.rx_only,
         MEMEXT_FILE, ext_ok ? "written" : "NOT written");
    return CHIRP_F_APPLIED;
}

static int export(int replace)
{
    uint32_t dir, cluster, size, room = (CHIRP_ROW_MAX * (MEM_N + 1) + 3) & ~3u;
    char *text;
    int n, k, r;

    exported = 0;
    if (!(dir = chirp_file_dir()))
        return CHIRP_F_NOCARD;
    if (!replace && !fat_find_in(dir, CHIRP_FILE, 0, &cluster, &size))
        return CHIRP_F_EXISTS;
    if (!heap_room(room) || !(text = pvPortMalloc(room)))
        return CHIRP_F_NOMEM;
    n = chirp_format_header(text, (int)room);
    for (int ch = 0; ch < MEM_N && n >= 0; ch++) {
        struct mem_ch c;

        if (!memory_get(ch, &c))
            continue;
        if ((c.dup == MEM_DUP_MINUS || c.dup == MEM_DUP_PLUS) && !c.offset)
            c.offset = duplex_offset_default(duplex_band(c.hz));        /* what a recall would use (mem_extra.c) */
        k = chirp_format_row(text + n, (int)room - n, ch, &c);
        n = k < 0 ? -1 : n + k;
        exported += k >= 0;
    }
    r = n < 0 ? E_TOOBIG : fat_done(fat_write(dir, CHIRP_FILE, (const uint8_t *)text, (uint32_t)n, DATE, 0));
    vPortFree(text);
    if (r) {
        LOGW("%s: %s", CHIRP_FILE, error_name(r));
        return CHIRP_F_ERROR;
    }
    LOGI("%s: %d channels written", CHIRP_FILE, exported);
    return CHIRP_F_WROTE;
}

void chirp_file_poll(void)
{
    int s, what;

    if (state != CHIRP_F_BUSY)
        return;
    what = asked;
    if (what == JOB_IMPORT) {
        s = import();
    } else if (what == JOB_APPLY) {
        s = forget ? CHIRP_F_IDLE : apply();    /* let go before it began: nothing changed */
    } else {
        s = export(what == JOB_EXPORT_REPLACE);
    }
    if (s != CHIRP_F_READ && job) {     /* only a read list is kept, for the page */
        vPortFree(job);
        job = 0;
    }
    asked = JOB_NONE;
    if (forget && job) {
        vPortFree(job);
        job = 0;
    }
    if (forget)
        s = CHIRP_F_IDLE;
    forget = 0;
    BARRIER();
    state = s;
}
