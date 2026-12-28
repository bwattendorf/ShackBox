/* The online update on the radio's side: shackbox-modes' planner (sbx_upd_*)
 * driven against the card through fs/fat.c. See update.h for what it keeps
 * true at every card write, docs/cloud/update-radio.md for the tests. */
#include "FreeRTOS.h"
#include "task.h"
#include "board.h"
#include "update.h"
#include "errors.h"
#include "fat.h"
#include "lib.h"
#include "log.h"
#include "sd_paths.h"
#include "sha256.h"
#include "stage_mem.h"
#include "shackbox_update.h"

#define TAG "update"

static struct {
    const struct upd_io *io;
    uint8_t *mf, *inst, *prev;  /* the offered manifest; INSTALLD.TXT, PREVIOUS.TXT read */
    uint32_t mf_len;
    uint8_t *buf;               /* copying, streaming */
    uint32_t buf_room;
    void *plan;                 /* the planner's area (sbx_upd_work_*), the work memory's head */
    uint8_t *work;              /* the rest: manifests, buffer, the sweep's bitmaps */
    uint32_t work_size;
    uint8_t keys[4 * 32];
    char model[20];
    int nkeys, channel, ready;
    uint32_t seq;
    int offered;                /* mf holds the release on offer */
    int got;                    /* all downloaded and checked, the swap not begun */
    int card_err;               /* the last card action's E_ code */
    int restart_asked;
    int leaky;                  /* a card error this session: lost clusters possible */
    int going_back;             /* a rollback asked for, nothing changed yet */
    uint32_t freed, mirrored;
} u;

/* ------------------------------------------------------------ the radio */

static int battery_ok(void)
{
    return u.io && u.io->battery_ok ? u.io->battery_ok(u.io->ctx) != 0 : 1;
}

static int transmitting(void)
{
    return u.io && u.io->transmitting ? u.io->transmitting(u.io->ctx) != 0 : 0;
}

/* Every file the update writes has this one date and time (2025-12-07
 * 07:05:10), so a file somebody else put there later is told from its own
 * (SBX_UPD_OURS): never the real time, and no other code's stamp (they use
 * the date with 00:00, or the clock). */
#define MARK_DATE 0x5B87
#define MARK_TIME (7 << 11 | 5 << 5 | 10 / 2)

static void stamp(uint16_t *date, uint16_t *time)
{
    *date = MARK_DATE;
    *time = MARK_TIME;
}

/* ------------------------------------------------------------- the card */

/* The card itself failed: not a logical refusal (full, no such file ...).
 * "Could not be read" is never "is not there": whoever decides by what is
 * on the card stops on one, and the next start looks again. */
static int card_error(int r)
{
    return r < 0 && r != E_FULL && r != E_DIRFULL && r != E_NOFILE && r != E_UNUSABLE && r != E_TOOBIG &&
           r != E_NOMEM && r != E_EMPTY;
}

static int note(int r)
{
    if (r) {
        u.card_err = r;
        /* a write that failed may have left a chain no entry points at;
         * the logical refusals leave none */
        if (card_error(r))
            u.leaky = 1;
    }
    return r;
}

/* fat_done(@r), noting a chain not given back (E_NOTFREED: done, but
 * lost clusters left for the next start's sweep) */
static int done_(int r)
{
    if (r == E_NOTFREED)
        u.leaky = 1;
    return fat_done(r);
}

/* Before a second try: the driver has just abandoned the transfer that
 * failed, and the card may still be busy with it. The switch-off comes here
 * with the scheduler held (app_switch_off, upd_trial_clean_end), where
 * FreeRTOS stops at a vTaskDelay: the CPU's own counter then. */
void upd_card_pause(void)
{
    if (xTaskGetSchedulerState() == taskSCHEDULER_RUNNING)
        vTaskDelay(pdMS_TO_TICKS(50));
    else
        delay_ms(50);
}

/* fat_find_in, tried twice */
static int look(uint32_t dir, const char *name, int folder, uint32_t *cluster, uint32_t *size)
{
    int r = fat_find_in(dir, name, folder, cluster, size);

    if (!card_error(r))
        return r;
    upd_card_pause();
    return fat_find_in(dir, name, folder, cluster, size);
}

/* "IC-705/APPS/XARA.BIN": the folders (5 at most) walked from the root (made if @make),
 * the folder's first cluster into *@dir, the name into @name (13 bytes) */
static int resolve(const char *path, int make, uint32_t *dir, char *name)
{
    char part[13];
    uint32_t d = 0, size;
    int n = 0, parts = 0;

    for (const char *p = path;; p++) {
        if (*p == '/' || !*p) {
            if (!n || n > 12)
                return E_NOFILE;
            part[n] = 0;
            if (!*p)
                break;
            if (++parts > 5)
                return E_NOFILE;
            {
                uint32_t c;
                int r = look(d, part, 1, &c, &size);

                if (r == E_NOFILE && make) {
                    uint16_t date, time;

                    stamp(&date, &time);
                    r = fat_mkdir(d, part, date, time, &c);
                }
                if (r)
                    return r;
                d = c;
            }
            n = 0;
            continue;
        }
        if (n >= 12)
            return E_NOFILE;
        part[n++] = *p;
    }
    memcpy(name, part, (unsigned)n + 1);
    *dir = d;
    return 0;
}

/* @at: the file's date and time (fat_find_stamp), or 0. Each read here and
 * below is tried twice: a card's passing error is no reason to stop. */
static int find_at(const char *path, uint32_t *cluster, uint32_t *size, uint32_t *at)
{
    char name[13];
    uint32_t dir;
    int r = resolve(path, 0, &dir, name);

    if (r)
        return r;
    r = fat_find_stamp(dir, name, 0, cluster, size, at);
    if (!card_error(r))
        return r;
    upd_card_pause();
    return fat_find_stamp(dir, name, 0, cluster, size, at);
}

static int find(const char *path, uint32_t *cluster, uint32_t *size)
{
    return find_at(path, cluster, size, 0);
}

/* 1 there, 0 not, < 0 the card's error: not known */
static int there(const char *path)
{
    uint32_t c, s;
    int r = find(path, &c, &s);

    return r == E_NOFILE ? 0 : r ? r : 1;
}

static int read_at(struct fat_reader *rd, uint32_t off, uint8_t *dest, uint32_t n)
{
    int r = fat_read_at(rd, off, dest, n);

    if (!card_error(r))
        return r;
    upd_card_pause();
    return fat_read_at(rd, off, dest, n);
}

/* a small file (a manifest) into @dest: its length; E_NOFILE, E_TOOBIG (its
 * size is no manifest's), or the card's error (card_error) */
static int read_small(const char *path, uint8_t *dest, uint32_t room)
{
    uint32_t c, size;
    int r = find(path, &c, &size);

    if (r)
        return r;
    if (!size || size > room || size > UPD_MANIFEST_MAX)
        return E_TOOBIG;
    r = fat_load(c, size, dest, room);
    if (card_error(r)) {
        upd_card_pause();
        r = fat_load(c, size, dest, room);
    }
    return r ? r : (int)size;
}

/* the chunk streamed at a time: whole clusters of the buffer */
static uint32_t chunk_size(void)
{
    uint32_t clusters, cb;

    fat_size(&clusters, &cb);
    if (!cb)
        return 0;
    return u.buf_room / cb * cb;
}

/* @src copied to @dst, which it replaces in one directory sector if it is
 * there (fat_stream_end); @src stays */
static int copy_file(const char *src, const char *dst)
{
    struct fat_stream s = { 0, 0, 0 };
    struct fat_reader rd;
    uint32_t c, size, dir, chunk = chunk_size();
    char name[13];
    uint16_t date, time;
    int r;

    if (!chunk)
        return E_NOMEM;
    if ((r = find(src, &c, &size)) || (r = resolve(dst, 1, &dir, name)))
        return r;
    fat_reader_open(&rd, c, size);
    for (uint32_t off = 0; off < size; off += chunk) {
        uint32_t n = size - off < chunk ? size - off : chunk;

        if ((r = read_at(&rd, off, u.buf, n))) {
            fat_stream_cancel(&s);
            return note(r);
        }
        if ((r = fat_stream_add(&s, u.buf, n)))
            return note(r);             /* cancelled already */
    }
    stamp(&date, &time);
    return done_(fat_stream_end(&s, dir, name, date, time));
}

static int delete_path(const char *path)
{
    char name[13];
    uint32_t dir;
    uint32_t c, size;
    int r = resolve(path, 0, &dir, name);

    if (!r)
        r = look(dir, name, 0, &c, &size);
    if (r == E_NOFILE)
        return 0;                       /* no such folder or no such file */
    if (r)
        return r;
    r = done_(fat_delete(dir, name));
    return r == E_NOFILE ? 0 : r;
}

/* An installed file (not a temporary .N??, not a kept .P??, not the
 * update's own manifests): one that must never be missing. */
static int installed_file(const char *path)
{
    const char *dot = 0;

    for (const char *p = path; *p; p++)
        if (*p == '.')
            dot = p;
    {
        char upd[40];

        format(upd, sizeof upd, "%s/%s/", SDP_NEW_HOME, SDP_D_UPDATE);
        if (!strncmp(path, upd, strlen(upd)))
            return 0;
    }
    return !(dot && (dot[1] == 'N' || dot[1] == 'P'));
}

/* @src to @dst (replacing it): renamed (one directory sector) when @dst
 * is not there and @src may go; else copied over @dst, then @src deleted
 * unless it is an installed file. 0, E_NOFILE (no @src), or an error. */
static int move(const char *src, const char *dst)
{
    char sn[13], dn[13];
    uint32_t sd, dd, c, s;
    int keep = installed_file(src), r;

    if ((r = resolve(src, 0, &sd, sn)))
        return r;
    if ((r = look(sd, sn, 0, &c, &s)))
        return r;
    if ((r = resolve(dst, 1, &dd, dn)))
        return r;
    if (!keep && dd == sd && look(dd, dn, 0, &c, &s) == E_NOFILE)
        return fat_rename(sd, sn, dn);
    if ((r = copy_file(src, dst)))
        return r;
    return keep ? 0 : delete_path(src);
}

/* ------------------------------------------------------ the allow-list */

static int ends(const char *s, const char *tail)
{
    unsigned a = strlen(s), b = strlen(tail);

    return a >= b && !strcmp(s + a - b, tail);
}

/* the 3-letter extension of a name, the temporary or kept form turned back
 * ("NBI" -> 'B','I' with @base_ext "BIN"): 1 if @name's extension is @ext
 * or its N/P form */
static int ext_is(const char *name, const char *ext)
{
    const char *dot = 0;

    for (const char *p = name; *p; p++)
        if (*p == '.')
            dot = p;
    if (!dot || strlen(dot + 1) != 3)
        return 0;
    if (!strcmp(dot + 1, ext))
        return 1;
    return (dot[1] == 'N' || dot[1] == 'P') && dot[2] == ext[0] && dot[3] == ext[1];
}

static int no_dots_but_one(const char *name)
{
    int dots = 0;

    for (const char *p = name; *p; p++) {
        if (*p == '.')
            dots++;
        else if (!((*p >= 'A' && *p <= 'Z') || (*p >= '0' && *p <= '9') || *p == '_' || *p == '-'))
            return 0;
    }
    return dots == 1;
}

int upd_path_allowed(const char *path)
{
    char a[UPD_PATH], *parts[4];
    int n = 0;

    if (!path || strlen(path) >= sizeof a)
        return 0;
    memcpy(a, path, strlen(path) + 1);
    parts[n++] = a;
    for (char *p = a; *p; p++)
        if (*p == '/') {
            if (n == 4)
                return 0;
            *p = 0;
            parts[n++] = p + 1;
        }
    {
        const char *f = parts[n - 1];

        if (!no_dots_but_one(f) || ext_is(f, "DAT"))
            return 0;
        if (n == 2 && !strcmp(parts[0], SDP_OLD_HOME)) {
            /* the program files of \IC-705, by name (never SETTINGS.BIN,
             * the EEPROM backups, WIFI.TXT, LOG.TXT, IDS.BIN, FPGA.BIN ...).
             * NOT SDP_BOOT: the loader is installed from the card only, never
             * over the air (H1; the manifest reader refuses it too). */
            static const char *const ok[] = { SDP_APP, SDP_DSPPROG, SDP_FPGATEST, WMAP_FILE };
            const char *dot = f;

            while (*dot && *dot != '.')
                dot++;
            for (unsigned i = 0; i < sizeof ok / sizeof ok[0]; i++) {
                const char *o = ok[i], *od = o;

                while (*od && *od != '.')
                    od++;
                if ((unsigned)(dot - f) == (unsigned)(od - o) && !strncmp(f, o, (unsigned)(dot - f)) &&
                    ext_is(f, od + 1))
                    return 1;
            }
            return 0;
        }
        if (n == 3 && !strcmp(parts[0], SDP_OLD_HOME) && !strcmp(parts[1], SDP_APPS_DIR))
            return ext_is(f, "BIN");
        if (n == 3 && !strcmp(parts[0], SDP_NEW_HOME) && !strcmp(parts[1], SDP_D_MAPS))
            return ext_is(f, "MAP");
        if (n == 3 && !strcmp(parts[0], SDP_NEW_HOME) && !strcmp(parts[1], SDP_D_LANG))
            return ext_is(f, "TXT") || ext_is(f, "FNT");
        if (n == 3 && !strcmp(parts[0], SDP_NEW_HOME) && !strcmp(parts[1], SDP_D_UPDATE))
            return ends(f, ".TXT");
        if (n == 2 && !strcmp(parts[0], SDP_NEW_HOME))
            return !strcmp(f, SDP_UPD_BUSY);
    }
    return 0;
}

/* @path's name beside it: extension @c ('N' downloaded, 'P' kept) and the
 * first two letters of its own */
static int sibling_path(const char *path, char c, char *out)
{
    unsigned n = strlen(path);
    const char *dot = 0;

    for (const char *p = path; *p; p++)
        if (*p == '.')
            dot = p;
        else if (*p == '/')
            dot = 0;
    if (!dot || n >= UPD_PATH || strlen(dot + 1) != 3)
        return -1;
    memcpy(out, path, n + 1);
    out[dot - path + 1] = c;
    out[dot - path + 2] = dot[1];
    out[dot - path + 3] = dot[2];
    return 0;
}

int upd_temp_path(const char *path, char *out)
{
    return sibling_path(path, 'N', out);
}

/* --------------------------------------------- the planner's card actions */

static void bookkeeping_path(char *out, int room, const char *name)
{
    format(out, room, "%s/%s/%s", SDP_NEW_HOME, SDP_D_UPDATE, name);
}

static void busy_path(char *out, int room)
{
    format(out, room, "%s/%s", SDP_NEW_HOME, SDP_UPD_BUSY);
}

/* \SHACKBOX\UPDBUSY.TXT made, empty: one directory sector, no cluster
 * (fat_append of nothing), so no power cut while making it loses one */
static int mark_busy(void)
{
    char p[UPD_PATH], name[13];
    uint32_t dir;
    uint16_t date, time;
    int r;

    busy_path(p, sizeof p);
    if ((r = resolve(p, 0, &dir, name)))
        return r == E_NOFILE ? UPD_E_NOTREADY : r;
    stamp(&date, &time);
    return note(fat_append(dir, name, u.buf, 0, date, time));
}

static int unmark_busy(void)
{
    char p[UPD_PATH];

    if (u.leaky) {                      /* kept: the next start gives lost clusters back */
        log_write(LOG_WARN, TAG, "a card error during the update: the card is mended at the next start");
        return 0;
    }
    busy_path(p, sizeof p);
    return note(delete_path(p));
}

/* The trial's starts in a row that have not ended well (H1), one ASCII
 * digit in TRYCOUNT.TXT; 0 when the file is missing or junk, < 0 when it
 * could not be read. Reads into
 * u.buf (fat_load reads whole sectors, so the buffer must be at least one). */
static int trial_count_read(void)
{
    char p[UPD_PATH];
    int r;

    bookkeeping_path(p, sizeof p, SDP_UPD_TRYCNT);
    r = read_small(p, u.buf, u.buf_room);
    if (card_error(r))
        return note(r);
    if (r < 1 || u.buf[0] < '0' || u.buf[0] > '9')
        return 0;
    return u.buf[0] - '0';
}

/* a file of one character */
static int small_write(const char *path, char what)
{
    char name[13];
    uint32_t dir;
    uint16_t date, time;
    uint8_t c = (uint8_t)what;
    int r;

    stamp(&date, &time);
    if ((r = resolve(path, 1, &dir, name)))
        return r;
    return done_(fat_write(dir, name, &c, 1, date, time));
}

static int trial_count_write(int n)
{
    char p[UPD_PATH];

    bookkeeping_path(p, sizeof p, SDP_UPD_TRYCNT);
    return note(small_write(p, (char)('0' + (n < 0 ? 0 : n > 9 ? 9 : n))));
}

/* MIXED.TXT: a cut update was undone, but nothing on the card said what
 * the files were, and one of the new version may be left. The planner has it
 * written before PENDING.TXT goes. Until the next install or way back that
 * works; the page says it. */
static void mixed_over(void)
{
    char p[UPD_PATH];

    bookkeeping_path(p, sizeof p, SDP_UPD_MIXED);
    delete_path(p);
}

int upd_mixed(void)
{
    char p[UPD_PATH];

    bookkeeping_path(p, sizeof p, SDP_UPD_MIXED);
    return there(p) == 1;
}

/* the SHA-256 the signed manifest gives @path, from the text the planner
 * took: 0, or -1 */
static int listed_sha(const char *path, uint8_t out[32])
{
    uint32_t k = (uint32_t)strlen(path), i = 0;

    while (i < u.mf_len) {
        const uint8_t *l = u.mf + i;
        uint32_t left = u.mf_len - i, j = 5 + k + 1;

        if (left > j && !memcmp(l, "file ", 5) && !memcmp(l + 5, path, k) && l[5 + k] == ' ') {
            while (j < left && l[j] >= '0' && l[j] <= '9')
                j++;
            if (left - j < 65 || l[j] != ' ')
                return -1;
            for (int b = 0; b < 64; b++) {
                int c = l[j + 1 + b], v = c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : -1;

                if (v < 0)
                    return -1;
                out[b / 2] = (uint8_t)(b & 1 ? out[b / 2] | v : v << 4);
            }
            return 0;
        }
        while (i < u.mf_len && u.mf[i] != '\n')
            i++;
        i++;
    }
    return -1;
}

/* 1: the card's own @path is the new release's, byte for byte (its size and
 * SHA-256 are the signed manifest's): open in @rd, and no need to ask the
 * network for it. Anything else, a card error too: 0, it is downloaded */
static int have_it(const char *path, uint32_t size, uint32_t chunk, struct fat_reader *rd)
{
    struct sha256 h;
    uint8_t want[32], is[32];
    uint32_t c, has;

    if (!upd_path_allowed(path) || listed_sha(path, want) || find(path, &c, &has) || has != size || !size)
        return 0;
    fat_reader_open(rd, c, size);
    sha256_init(&h);
    for (uint32_t off = 0; off < size; off += chunk) {
        uint32_t n = size - off < chunk ? size - off : chunk;

        if (read_at(rd, off, u.buf, n))
            return 0;
        sha256_add(&h, u.buf, n);
        if (transmitting() || !battery_ok())
            return 0;                   /* the download stops for it at its first byte */
    }
    sha256_end(&h, is);
    if (memcmp(is, want, sizeof is))
        return 0;
    fat_reader_open(rd, c, size);
    return 1;
}

/* The file into its temporary place, from the network, or from the card when
 * it has the same one already: the planner checks either alike. */
static volatile int gone;               /* upd_card_gone: this download's card may not be the one in the slot */

void upd_card_gone(void)
{
    gone = 1;
}

static int download(const struct sbx_upd_action *a)
{
    struct fat_reader own;
    uint32_t taken = 0;
    int mine;
    struct fat_stream s = { 0, 0, 0 };
    uint32_t chunk = chunk_size(), fill = 0, dir, size;
    char name[13], mpath[SBX_UPD_PATH];
    uint16_t date, time;
    int r;

    if (!chunk) {
        note(E_NOMEM);
        return sbx_upd_download_failed_in(u.plan);
    }
    if (!upd_path_allowed(a->path) || sbx_upd_file_info_in(u.plan, a->index, mpath, &size) ||
        (r = note(resolve(a->path, 1, &dir, name))))
        return sbx_upd_download_failed_in(u.plan);
    mine = have_it(mpath, a->size, chunk, &own);
    if (!mine && u.io->file_open(u.io->ctx, a->index, mpath, a->size))
        return sbx_upd_download_failed_in(u.plan);
    for (;;) {
        int n;

        if (mine) {                     /* whole chunks: @fill is 0 */
            n = (int)(a->size - taken < chunk ? a->size - taken : chunk);
            if (n && note(read_at(&own, taken, u.buf, (uint32_t)n)))
                n = -1;
            else if (n && u.io->copied)
                u.io->copied(u.io->ctx, (uint32_t)n);
            taken += n > 0 ? (uint32_t)n : 0;
            if (gone)
                n = -1;
        } else {
            n = u.io->file_read(u.io->ctx, u.buf + fill, chunk - fill);
        }
        if (n < 0) {                    /* the connection failed */
            if (!gone)
                fat_stream_cancel(&s);
            if (!mine && u.io->file_close)
                u.io->file_close(u.io->ctx);
            return sbx_upd_download_failed_in(u.plan);
        }
        if (n == 0)
            break;
        if ((uint32_t)n > chunk - fill)
            n = (int)(chunk - fill);
        sbx_upd_data_in(u.plan, u.buf + fill, (uint32_t)n, battery_ok(), transmitting());
        if (!sbx_upd_is_downloading_in(u.plan)) {    /* too long, low battery, transmitting */
            if (!gone)
                fat_stream_cancel(&s);
            if (!mine && u.io->file_close)
                u.io->file_close(u.io->ctx);
            return 0;
        }
        fill += (uint32_t)n;
        if (fill == chunk) {
            if (note(fat_stream_add(&s, u.buf, chunk))) {
                if (!mine && u.io->file_close)
                    u.io->file_close(u.io->ctx);
                return sbx_upd_download_failed_in(u.plan);
            }
            fill = 0;
        }
    }
    if (!mine && u.io->file_close)
        u.io->file_close(u.io->ctx);
    if (fill && note(fat_stream_add(&s, u.buf, fill)))
        return sbx_upd_download_failed_in(u.plan);
    /* named only now, in one directory sector (the planner checks the size
     * and SHA-256 next: a bad one is deleted with the rest) */
    stamp(&date, &time);
    if (note(done_(fat_stream_end(&s, dir, name, date, time))))
        return sbx_upd_download_failed_in(u.plan);
    return sbx_upd_file_end_in(u.plan);
}

/* Re-read a file from the card and hand every byte to the planner, which
 * checks it against the signed manifest (H2): the bytes that LANDED on the
 * card, not the ones that arrived over Wi-Fi. */
static int verify_file(const struct sbx_upd_action *a)
{
    struct fat_reader rd;
    uint32_t c, size, chunk = chunk_size();
    int r;

    if (!chunk) {
        note(E_NOMEM);
        return sbx_upd_verify_failed_in(u.plan);
    }
    if ((r = note(find(a->path, &c, &size))))
        return sbx_upd_verify_failed_in(u.plan);
    fat_reader_open(&rd, c, size);
    for (uint32_t off = 0; off < size; off += chunk) {
        uint32_t n = size - off < chunk ? size - off : chunk;

        if ((r = note(read_at(&rd, off, u.buf, n))))
            return sbx_upd_verify_failed_in(u.plan);
        sbx_upd_verify_data_in(u.plan, u.buf, n);
        if (!sbx_upd_is_verifying_in(u.plan))   /* too long: a mismatch already */
            return 0;
    }
    return sbx_upd_verify_end_in(u.plan);
}

/* A file as it is, whatever its size, to the planner (what is about to be
 * replaced, a kept copy, what is in place before it goes back). */
static int hash_file(const struct sbx_upd_action *a)
{
    struct fat_reader rd;
    uint32_t c, size, chunk = chunk_size();
    int r;

    if (!chunk) {
        note(E_NOMEM);
        return sbx_upd_verify_failed_in(u.plan);
    }
    if ((r = find(a->path, &c, &size))) {
        if (r == E_NOFILE)
            return sbx_upd_verify_missing_in(u.plan);
        note(r);
        return sbx_upd_verify_failed_in(u.plan);
    }
    fat_reader_open(&rd, c, size);
    for (uint32_t off = 0; off < size; off += chunk) {
        uint32_t n = size - off < chunk ? size - off : chunk;

        if (note(read_at(&rd, off, u.buf, n)))
            return sbx_upd_verify_failed_in(u.plan);
        sbx_upd_verify_data_in(u.plan, u.buf, n);
    }
    return sbx_upd_verify_end_in(u.plan);
}

/* Did the update write the file at @path itself (MARK_DATE, MARK_TIME)? */
static int whose_file(const struct sbx_upd_action *a)
{
    uint32_t c, size, at;

    if (note(find_at(a->path, &c, &size, &at)))
        return sbx_upd_verify_failed_in(u.plan);
    return sbx_upd_done_in(u.plan, at == ((uint32_t)MARK_DATE << 16 | MARK_TIME));
}

/* Room for the way back? Each kept file is copied over the one in place,
 * then deleted, one after the other: the largest one, and a margin. */
static int room_to_go_back(void)
{
    struct sbx_upd_info info;
    uint32_t clusters, cb, need = 0, at = 2, free = 0;

    fat_size(&clusters, &cb);
    if (!cb || sbx_upd_offer_info_in(u.plan, &info))
        return 0;
    for (uint32_t i = 0; i < info.nfiles; i++) {
        char path[SBX_UPD_PATH], kept[UPD_PATH];
        uint32_t size, c, old;

        if (sbx_upd_file_info_in(u.plan, i, path, &size) || sibling_path(path, 'P', kept))
            return 0;
        if (!find(kept, &c, &old) && (old + cb - 1) / cb > need)
            need = (old + cb - 1) / cb;
    }
    need += 4;
    while (at < clusters + 2 && free < need)
        if (fat_count_free(&at, 4096, &free))
            return 0;
    return free >= need;
}

static int act(const struct sbx_upd_action *a)
{
    char name[13];
    uint32_t dir;
    uint16_t date, time;
    int r;

    if (a->kind == SBX_UPD_RESTART) {
        u.restart_asked = 1;
        return 1;
    }
    if (gone)                           /* the marker stays on its card, whose next start clears up */
        return a->kind == SBX_UPD_DELETE;
    if (!upd_path_allowed(a->path) || ((a->kind == SBX_UPD_RENAME || a->kind == SBX_UPD_MOVE_IF ||
                                        a->kind == SBX_UPD_COPY) && !upd_path_allowed(a->path2))) {
        log_write(LOG_ERROR, TAG, "refused a card action outside the update's files: %s", a->path);
        return 0;
    }
    switch (a->kind) {
    case SBX_UPD_DELETE:
        return note(delete_path(a->path)) == 0;
    case SBX_UPD_EXISTS:
        return there(a->path) == 1;
    case SBX_UPD_COPY:
        return note(copy_file(a->path, a->path2)) == 0;
    case SBX_UPD_RENAME:
    case SBX_UPD_MOVE_IF:
        if (u.going_back) {             /* the way back's first change: is there room for all of it? */
            u.going_back = 0;
            if (!room_to_go_back()) {
                u.card_err = E_FULL;
                return 0;
            }
        }
        r = move(a->path, a->path2);
        if (r == E_NOFILE && !there(a->path))
            return a->kind == SBX_UPD_MOVE_IF;
        return note(r) == 0;
    case SBX_UPD_SAVE_PENDING:
    case SBX_UPD_SAVE_KEPT: {
        const uint8_t *text = u.mf;
        uint32_t n = u.mf_len;

        if (a->kind == SBX_UPD_SAVE_KEPT) {     /* u.prev: read only at a rollback or recovery */
            if ((r = sbx_upd_kept_text_in(u.plan, u.prev, UPD_MANIFEST_MAX)) <= 0)
                return 0;
            text = u.prev;
            n = (uint32_t)r;
        }
        if (ends(a->path, SDP_UPD_MIXED)) {     /* one character says it; a full card is no reason to stop here */
            r = note(small_write(a->path, '1'));
            return !card_error(r);
        }
        stamp(&date, &time);
        if (note(resolve(a->path, 1, &dir, name)))
            return 0;
        return note(done_(fat_write(dir, name, text, n, date, time))) == 0;
    }
    default:
        return 0;
    }
}

/* The planner's actions until it has none (or, @before_swap, until its
 * next is not a download): 0, or UPD_E_ARG */
static int run(int before_swap)
{
    for (int guard = 0; guard < 10000; guard++) {
        struct sbx_upd_action a;
        int k = sbx_upd_next_in(u.plan, battery_ok(), transmitting(), &a);

        if (k < 0)
            return UPD_E_ARG;
        if (k == SBX_UPD_NONE)
            return 0;
        if (k == SBX_UPD_DOWNLOAD) {
            download(&a);
            continue;
        }
        if (k == SBX_UPD_VERIFY) {
            verify_file(&a);
            continue;
        }
        if (k == SBX_UPD_HASH && upd_path_allowed(a.path)) {
            hash_file(&a);
            continue;
        }
        if (k == SBX_UPD_OURS && upd_path_allowed(a.path)) {
            whose_file(&a);
            continue;
        }
        if (before_swap && k == SBX_UPD_DELETE) {
            char prev[UPD_PATH];

            /* the swap's first action (PREVIOUS.TXT deleted, before any
             * installed file is touched): held for upd_install */
            bookkeeping_path(prev, sizeof prev, SDP_UPD_PREV);
            if (!strcmp(a.path, prev))
                return 0;
        }
        sbx_upd_done_in(u.plan, act(&a));
    }
    return UPD_E_ARG;
}

/* ------------------------------------------------------------------ API */

int upd_init(const struct upd_io *io, const uint8_t *keys32, int nkeys, uint32_t installed_seq,
             int channel, const char *model, uint8_t *work, uint32_t work_size)
{
    uint32_t ps = upd_plan_size();
    int r;

    upd_end();
    if (!io || !io->fetch_manifest || !io->file_open || !io->file_read || !keys32 || nkeys < 1 ||
        nkeys > 4 || !model || !model[0] || strlen(model) >= sizeof u.model || !work ||
        ((uintptr_t)work & 3) || work_size < ps + UPD_WORK_MIN)
        return UPD_E_ARG;
    /* the planner in the work memory's head, the rest after it */
    if ((r = sbx_upd_work_init(work, ps)) ||
        (r = sbx_upd_init_in(work, keys32, nkeys, installed_seq, channel, 0,
                             (const uint8_t *)model, (uint32_t)strlen(model)))) {
        sbx_upd_work_done(work);
        return r < 0 ? r : UPD_E_ARG;
    }
    memset(&u, 0, sizeof u);
    u.plan = work;
    work += ps;
    work_size -= ps;
    u.io = io;
    memcpy(u.keys, keys32, (unsigned)nkeys * 32);
    u.nkeys = nkeys;
    memcpy(u.model, model, strlen(model) + 1);
    u.seq = installed_seq;
    u.channel = channel;
    u.work = work;
    u.work_size = work_size;
    u.mf = work;
    u.inst = work + UPD_MANIFEST_MAX;
    u.prev = work + 2 * UPD_MANIFEST_MAX;
    u.buf = work + 3 * UPD_MANIFEST_MAX;
    u.buf_room = work_size - 3 * UPD_MANIFEST_MAX;
    u.ready = 1;
    return 0;
}

/* an install or a way back finished since the program started: the card's
 * TRIAL.TXT is no longer about the program running (kept over upd_init) */
static int changed;

int upd_card_changed(void)
{
    return changed;
}

static volatile int working;

void upd_set_working(int on)
{
    working = on;
}

int upd_working(void)
{
    return working;
}

int upd_in_use(void)
{
    return u.ready;
}

uint32_t upd_plan_size(void)
{
    return (sbx_upd_work_size() + 3) & ~3u;
}

void upd_end(void)
{
    if (u.plan)
        sbx_upd_work_done(u.plan);
    memset(&u, 0, sizeof u);
}

/* the planner idle again, as after upd_init: a job it took on is not begun */
static void upd_forget(void)
{
    sbx_upd_init_in(u.plan, u.keys, u.nkeys, u.seq, u.channel, 0, (const uint8_t *)u.model,
                    (uint32_t)strlen(u.model));
    u.offered = u.got = 0;
}

/* 1 yes (one of the marks is there), 0 no, < 0 not known (the card's error) */
static int need_recovery(void)
{
    static const char *const marks[] = { SDP_UPD_PENDING, SDP_UPD_DL };
    char p[UPD_PATH];
    int r, err = 0;

    for (int i = 0; i < 3; i++) {
        if (i < 2)
            bookkeeping_path(p, sizeof p, marks[i]);
        else
            busy_path(p, sizeof p);
        if ((r = there(p)) > 0)
            return 1;
        if (r < 0)
            err = r;
        if (r == E_NOCARD)
            break;                      /* nor will the others be */
    }
    return err;
}

/* 0 the card is in order, else what a job answers instead of starting */
static int not_in_order(void)
{
    int r = need_recovery();

    if (r < 0)
        note(r);
    return !r ? 0 : r < 0 ? UPD_E_CARD : UPD_E_RECOVER;
}

int upd_recovery_needed(void)
{
    int r = need_recovery();

    return r < 0 ? note(r), UPD_E_CARD : r;
}

int upd_check(uint32_t now_s)
{
    char p[UPD_PATH];
    uint32_t len = 0;
    int il, r, v;

    if (!u.ready)
        return UPD_E_ARG;
    if (sbx_upd_state_in(u.plan) == 2)
        return -1;                      /* busy */
    if ((r = not_in_order()))
        return r;
    u.offered = u.got = 0;
    if (u.io->fetch_manifest(u.io->ctx, u.mf, UPD_MANIFEST_MAX, &len) || !len || len > UPD_MANIFEST_MAX)
        return UPD_E_FETCH;
    u.mf_len = len;
    bookkeeping_path(p, sizeof p, SDP_UPD_INSTALL);
    il = read_small(p, u.inst, UPD_MANIFEST_MAX);
    v = sbx_upd_offer_in(u.plan, u.mf, len, il > 0 ? u.inst : 0, il > 0 ? (uint32_t)il : 0, now_s);
    if (v >= 0)
        u.offered = 1;
    return v;
}

/* Is there room on the card: every new file twice (downloaded, then
 * copied over the installed one), every installed one it replaces once
 * (its kept copy), and a margin? */
static int room_enough(void)
{
    struct sbx_upd_info info;
    uint32_t clusters, cb, need = 16, at = 2, free = 0;

    fat_size(&clusters, &cb);
    if (!cb || sbx_upd_offer_info_in(u.plan, &info))
        return 0;
    for (uint32_t i = 0; i < info.nfiles; i++) {
        char path[SBX_UPD_PATH];
        uint32_t size, c, old;

        if (sbx_upd_file_info_in(u.plan, i, path, &size))
            return 0;
        need += 2 * ((size + cb - 1) / cb);
        if (!find(path, &c, &old))
            need += (old + cb - 1) / cb;
    }
    while (at < clusters + 2 && free < need)
        if (fat_count_free(&at, 4096, &free))
            return 0;
    return free >= need;
}

int upd_file_fits(const char *path, uint32_t size)
{
    if (!strcmp(path, SDP_OLD_HOME "/" SDP_BOOT))
        return size <= BOOT_FILE_MAX;
    if (!strcmp(path, SDP_OLD_HOME "/" SDP_APP))
        return size <= APP_MAX - APP_MIN;       /* boot/main.c would not load it */
    return 1;
}

/* every file of the offer usable once installed (upd_file_fits) */
static int files_fit(void)
{
    struct sbx_upd_info info;

    if (sbx_upd_offer_info_in(u.plan, &info))
        return 0;
    for (uint32_t i = 0; i < info.nfiles; i++) {
        char path[SBX_UPD_PATH];
        uint32_t size;

        if (sbx_upd_file_info_in(u.plan, i, path, &size))
            return 0;
        if (!upd_file_fits(path, size)) {
            log_write(LOG_ERROR, TAG, "%s: %lu bytes, more than ShackBox can start: not downloaded", path,
                      (unsigned long)size);
            return 0;
        }
    }
    return 1;
}

int upd_get(int consent)
{
    char p[UPD_PATH];
    int r, st;

    if (!u.ready)
        return UPD_E_ARG;
    if (u.got)
        return 0;
    if (!u.offered)
        return UPD_E_STATE;
    st = sbx_upd_state_in(u.plan);
    if (st != 1 && st != 3)
        return UPD_E_STATE;
    if (!battery_ok())
        return -6;
    if (transmitting())
        return -7;
    {   /* the planner's own refusals, before anything is written */
        struct sbx_upd_info info;

        if (sbx_upd_offer_info_in(u.plan, &info))
            return UPD_E_STATE;
        if (info.verdict == 4)
            return -3;
        if (info.verdict == 3 && !(consent & 2))
            return -5;
        if (info.seq <= u.seq && !(consent & 1))
            return -4;
    }
    if (!files_fit())
        return UPD_E_TOOBIG;
    u.card_err = 0;
    u.leaky = 0;
    if (!room_enough()) {
        u.card_err = E_FULL;
        return UPD_E_FULL;
    }
    /* the marker first (no cluster), then what may leave lost clusters */
    if ((r = mark_busy()))
        return r == UPD_E_NOTREADY ? r : UPD_E_CARD;
    bookkeeping_path(p, sizeof p, SDP_UPD_DL);
    {
        char name[13];
        uint32_t dir;
        uint16_t date, time;

        stamp(&date, &time);
        if (note(resolve(p, 1, &dir, name)) || note(done_(fat_write(dir, name, u.mf, u.mf_len, date, time)))) {
            unmark_busy();
            return UPD_E_CARD;
        }
    }
    if ((r = sbx_upd_start_in(u.plan, battery_ok(), transmitting(), consent))) {
        delete_path(p);
        unmark_busy();
        return r;
    }
    gone = 0;
    run(1);
    if (gone) {
        log_write(LOG_WARN, TAG, "the card was opened again under the download: stopped");
        gone = 0;
        return UPD_E_NOTREADY;
    }
    if (sbx_upd_state_in(u.plan) == 2) {         /* every file in, the swap next */
        u.got = 1;
        return 0;
    }
    /* stopped: the planner deleted the temporary files */
    delete_path(p);
    unmark_busy();
    return UPD_E_FAILED;
}

int upd_install(int consent)
{
    char p[UPD_PATH];
    int r, st;

    if (!u.ready)
        return UPD_E_ARG;
    if (!u.got && (r = upd_get(consent)))
        return r;
    /* downloaded earlier (upd_get): the radio may have changed since */
    if (transmitting())
        return -7;
    if (!battery_ok())
        return -6;
    /* no count of an earlier trial may be left when this one begins */
    bookkeeping_path(p, sizeof p, SDP_UPD_TRYCNT);
    if (note(delete_path(p)))
        return UPD_E_CARD;              /* still downloaded: INSTALL again */
    u.got = 0;
    u.restart_asked = 0;
    run(0);
    st = sbx_upd_state_in(u.plan);
    if (st == 6) {
        log_write(LOG_ERROR, TAG, "the old version is not all back (card error %d): the next start tries again",
                  u.card_err);
        return UPD_E_BROKEN;            /* the marker kept */
    }
    bookkeeping_path(p, sizeof p, SDP_UPD_DL);
    delete_path(p);
    if (st == 4)
        mixed_over();                   /* before the marker goes: cut here, the next start does it */
    unmark_busy();
    u.offered = 0;
    if (st == 4) {
        changed = 1;
        log_write(LOG_INFO, TAG, "installed; restarting");
        if (u.restart_asked && u.io->restart)
            u.io->restart(u.io->ctx);
        return 0;
    }
    return UPD_E_FAILED;
}

/* the card's KEPT.TXT to the planner, by way of u.prev; the card's error
 * if it could not be read */
static int give_kept(void)
{
    char p[UPD_PATH];
    int n;

    bookkeeping_path(p, sizeof p, SDP_UPD_KEPT);
    n = read_small(p, u.prev, UPD_MANIFEST_MAX);
    if (card_error(n))
        return n;
    if (n > 0)
        sbx_upd_set_kept_in(u.plan, u.prev, (uint32_t)n);
    return 0;
}

/* @trial: by itself, not the operator's GO BACK */
static int go_back(int trial)
{
    char ip[UPD_PATH], pp[UPD_PATH];
    int il, pl, r, st;

    if (!u.ready)
        return UPD_E_ARG;
    if ((r = not_in_order()))
        return r;
    bookkeeping_path(ip, sizeof ip, SDP_UPD_INSTALL);
    bookkeeping_path(pp, sizeof pp, SDP_UPD_PREV);
    il = read_small(ip, u.inst, UPD_MANIFEST_MAX);
    r = card_error(il) ? il : give_kept();
    /* none after a radio's first online update: KEPT.TXT is enough */
    pl = r ? 0 : read_small(pp, u.prev, UPD_MANIFEST_MAX);
    if (r || card_error(pl)) {
        note(r ? r : pl);
        return UPD_E_CARD;              /* not read: nothing decided, nothing changed */
    }
    if (il <= 0)
        return -8;
    u.card_err = 0;
    u.leaky = 0;
    r = (trial ? sbx_upd_trial_rollback_in : sbx_upd_rollback_in)(
        u.plan, u.inst, (uint32_t)il, pl > 0 ? u.prev : 0, pl > 0 ? (uint32_t)pl : 0, battery_ok(),
        transmitting());
    if (r)
        return r;                       /* refused: nothing written */
    if ((r = mark_busy())) {
        upd_forget();
        return r == UPD_E_NOTREADY ? r : UPD_E_CARD;
    }
    u.offered = u.got = 0;
    u.restart_asked = 0;
    u.going_back = 1;
    run(0);
    u.going_back = 0;
    st = sbx_upd_state_in(u.plan);
    if (st == 6) {
        log_write(LOG_ERROR, TAG, "the old version is not all back (card error %d): the next start tries again",
                  u.card_err);
        return UPD_E_BROKEN;
    }
    if (st == 4)
        mixed_over();
    unmark_busy();
    if (st == 4) {
        changed = 1;
        if (u.restart_asked && u.io->restart)
            u.io->restart(u.io->ctx);
        return 0;
    }
    if (u.card_err == E_FULL)
        return UPD_E_FULL;
    return sbx_upd_reason_in(u.plan) == 8 ? -30 : UPD_E_FAILED;   /* -30: a kept file missing or damaged */
}

int upd_rollback(void)
{
    return go_back(0);
}

/* A cut download: its temporary files deleted, then DOWNLOAD.TXT. 0, or
 * UPD_E_CARD: still there for the next start. */
static int drop_download(void)
{
    char dp[UPD_PATH];
    struct sbx_upd_info info;
    int r, dl;

    bookkeeping_path(dp, sizeof dp, SDP_UPD_DL);
    if ((r = there(dp)) < 0)
        return note(r), UPD_E_CARD;
    if (!r)
        return 0;
    dl = read_small(dp, u.mf, UPD_MANIFEST_MAX);
    if (card_error(dl))
        return note(dl), UPD_E_CARD;
    if (dl > 0 && sbx_upd_offer_in(u.plan, u.mf, (uint32_t)dl, 0, 0, 0) >= 0 &&
        !sbx_upd_offer_info_in(u.plan, &info)) {
        for (uint32_t i = 0; i < info.nfiles; i++) {
            char path[SBX_UPD_PATH], tmp[UPD_PATH];
            uint32_t size;

            if (sbx_upd_file_info_in(u.plan, i, path, &size) || upd_temp_path(path, tmp))
                continue;
            if (upd_path_allowed(tmp) && note(delete_path(tmp)))
                return UPD_E_CARD;
        }
    }
    if (note(delete_path(dp)))
        return UPD_E_CARD;
    u.offered = 0;
    return 0;
}

/* MIXED.TXT is only written when no signed manifest on the card says what
 * is installed. With a signed INSTALLD.TXT beside it an install has worked
 * since, and was cut before it could delete the mark. */
static void mixed_ended(void)
{
    char p[UPD_PATH];
    int n;

    if (!upd_mixed())
        return;
    bookkeeping_path(p, sizeof p, SDP_UPD_INSTALL);
    n = read_small(p, u.inst, UPD_MANIFEST_MAX);
    if (n > 0 && sbx_upd_offer_in(u.plan, u.inst, (uint32_t)n, 0, 0, 0) >= 0)
        mixed_over();
    u.offered = 0;
}

int upd_recover(void)
{
    char p[UPD_PATH], ip[UPD_PATH], vp[UPD_PATH];
    int r, pl, il, vl, mended = 0;

    if (!u.ready)
        return UPD_E_ARG;
    if (!(r = need_recovery()))
        return 0;
    if (r < 0) {
        note(r);
        return UPD_E_CARD;              /* not known, so nothing done */
    }
    log_write(LOG_WARN, TAG, "an update was cut off: mending the card");
    u.card_err = 0;
    u.leaky = 0;
    /* the marker stays until the end: a cut here is mended next time */
    if ((r = mark_busy()) && r != UPD_E_NOTREADY)
        return UPD_E_CARD;
    if ((r = upd_sweep(u.work, u.work_size, &u.freed, &u.mirrored)))
        log_write(LOG_WARN, TAG, "lost clusters not given back (%d): run a disk check "
                  "(chkdsk /f, fsck.fat -a)", r);
    else if (u.freed || u.mirrored)
        log_write(LOG_WARN, TAG, "%u lost clusters given back, %u FAT sectors mended",
                  (unsigned)u.freed, (unsigned)u.mirrored);
    if (r == E_CARD || r == E_TIMEOUT || r == E_NOCARD)
        return UPD_E_CARD;
    mixed_ended();
    /* a cut swap or rollback: the planner puts the old files back. What
     * cannot be read stops here, PENDING.TXT kept: junk is what was read
     * and is none, or what is not there. */
    bookkeeping_path(p, sizeof p, SDP_UPD_PENDING);
    bookkeeping_path(ip, sizeof ip, SDP_UPD_INSTALL);
    bookkeeping_path(vp, sizeof vp, SDP_UPD_PREV);
    if ((r = there(p)) < 0) {
        note(r);
        return UPD_E_CARD;
    }
    if (r) {
        int st;

        r = give_kept();                /* before PREVIOUS.TXT is read: the same buffer */
        pl = read_small(p, u.mf, UPD_MANIFEST_MAX);
        il = read_small(ip, u.inst, UPD_MANIFEST_MAX);
        vl = read_small(vp, u.prev, UPD_MANIFEST_MAX);
        if (!r)
            r = card_error(pl) ? pl : card_error(il) ? il : card_error(vl) ? vl : 0;
        if (r) {
            note(r);
            return UPD_E_CARD;
        }
        if (pl <= 0) {
            /* cut while saved: nothing was swapped */
            if (note(delete_path(p)))
                return UPD_E_CARD;
        } else {
            u.restart_asked = 0;
            if ((r = sbx_upd_recover_in(u.plan, u.mf, (uint32_t)pl, il > 0 ? u.inst : 0, il > 0 ? (uint32_t)il : 0,
                                     vl > 0 ? u.prev : 0, vl > 0 ? (uint32_t)vl : 0)))
                return r;
            run(0);
            st = sbx_upd_state_in(u.plan);
            if (st == 6 || there(p))
                return UPD_E_BROKEN;    /* the marker kept: tried again next start */
            if (sbx_upd_reason_in(u.plan) == 9)
                log_write(LOG_WARN, TAG, "program files copied by hand since: left as they are");
            if (sbx_upd_reason_in(u.plan) == 10)
                log_write(LOG_WARN, TAG, "nothing said what was there before: a file of the new version may be left");
            mended = u.restart_asked;
        }
    }
    r = drop_download();
    if (!r && unmark_busy())
        r = UPD_E_CARD;
    if (r)
        log_write(LOG_WARN, TAG, "a cut download is not cleared (card error %d): at the next start", u.card_err);
    else
        log_write(LOG_INFO, TAG, "the card is mended%s", mended ? "; restarting" : "");
    /* the program running is not the card's any more, whatever is left to clear */
    if (mended && u.io->restart)
        u.io->restart(u.io->ctx);
    return r ? r : 1;
}

int upd_trial_needed(void)
{
    char p[UPD_PATH];
    int r = need_recovery();

    if (r)                              /* a cut swap/rollback is mended first */
        return r < 0 ? UPD_E_CARD : 0;
    bookkeeping_path(p, sizeof p, SDP_UPD_TRIAL);
    r = there(p);
    return r < 0 ? UPD_E_CARD : r;
}

/* TRIAL.TXT and the count gone: 0, or UPD_E_CARD */
static int drop_trial(void)
{
    char p[UPD_PATH];
    int r;

    bookkeeping_path(p, sizeof p, SDP_UPD_TRIAL);
    r = note(delete_path(p));
    bookkeeping_path(p, sizeof p, SDP_UPD_TRYCNT);
    return note(delete_path(p)) || r ? UPD_E_CARD : 0;
}

int upd_trial_boot(int budget)
{
    char tp[UPD_PATH];
    int n, r;

    if (!u.ready)
        return UPD_E_ARG;
    bookkeeping_path(tp, sizeof tp, SDP_UPD_TRIAL);
    u.card_err = 0;
    u.leaky = 0;
    if ((r = there(tp)) < 0)
        return note(r), UPD_E_CARD;
    if (!r)
        return 0;                       /* nothing on trial */
    /* is what runs the release on trial, or has the owner put another there? */
    r = read_small(tp, u.mf, UPD_MANIFEST_MAX);
    if (card_error(r)) {
        note(r);
        return UPD_E_CARD;              /* not read this time: the trial goes on */
    }
    if (r <= 0 || sbx_upd_trial_check_in(u.plan, u.mf, (uint32_t)r)) {
        log_write(LOG_WARN, TAG, "TRIAL.TXT cannot be read: the new version is kept (GO BACK still available)");
        return drop_trial();
    }
    run(0);
    switch (sbx_upd_reason_in(u.plan)) {
    case 9:
        log_write(LOG_WARN, TAG, "program files copied by hand since: kept, the trial is over");
        return 0;
    case 6:
        return UPD_E_CARD;              /* not counted, nothing changed */
    default:
        break;
    }
    if ((n = trial_count_read()) < 0)
        return UPD_E_CARD;
    if (n < budget) {
        (void)trial_count_write(n + 1); /* this start, until it ends well (upd_trial_clean_end) */
        log_write(LOG_INFO, TAG, "a new version is on trial (%d of %d starts did not end well): kept once it runs well",
                  n, budget);
        return 0;
    }
    log_write(LOG_WARN, TAG, "%d starts of the new version did not end well: putting the old one back", n);
    if ((r = go_back(1)))               /* the count stays: the next start tries again */
        log_write(LOG_ERROR, TAG, "the old version could not be put back: %d (card error %d)", r, u.card_err);
    return r;
}

void upd_trial_clean_end(void)
{
    char p[UPD_PATH];

    bookkeeping_path(p, sizeof p, SDP_UPD_TRYCNT);
    delete_path(p);
}

int upd_confirm(void)
{
    if (drop_trial())
        return UPD_E_CARD;
    log_write(LOG_INFO, TAG, "the new version started well: kept (GO BACK still available)");
    return 0;
}

int upd_offer(struct sbx_upd_info *out)
{
    if (!u.ready || !u.offered)
        return UPD_E_STATE;
    return sbx_upd_offer_info_in(u.plan, out) ? UPD_E_STATE : 0;
}

int upd_downloaded(void)
{
    return u.ready && u.got;
}

void upd_progress(uint32_t *done, uint32_t *total)
{
    *done = *total = 0;
    if (u.ready)
        sbx_upd_progress_in(u.plan, done, total);
}

int upd_notes(char *out, int room)
{
    static const char key[] = "\nnotes ";

    if (room < 1)
        return -1;
    out[0] = 0;
    if (!u.ready || !u.offered)
        return -1;
    /* the signed manifest the planner took: the notes line, if any, comes
     * right after min-seq, before the first file line */
    for (uint32_t i = 0; i + sizeof key - 1 < u.mf_len; i++) {
        if (u.mf[i] != '\n')
            continue;
        if (i + 6 <= u.mf_len && !memcmp(u.mf + i, "\nfile ", 6))
            break;
        if (!memcmp(u.mf + i, key, sizeof key - 1)) {
            int n = 0;

            for (uint32_t k = i + sizeof key - 1; k < u.mf_len && u.mf[k] != '\n' && n < room - 1; k++)
                out[n++] = (char)u.mf[k];
            out[n] = 0;
            return n;
        }
    }
    return 0;
}

int upd_state(void)
{
    return sbx_upd_state_in(u.plan);
}

int upd_reason(void)
{
    return sbx_upd_reason_in(u.plan);
}

int upd_card_error(void)
{
    return u.card_err;
}

void upd_sweep_counts(uint32_t *freed, uint32_t *mirrored)
{
    *freed = u.freed;
    *mirrored = u.mirrored;
}

int upd_status(char *buf, int room)
{
    static const char *const states[] = { "idle", "offer", "busy", "failed", "done", "rolled back", "BROKEN" };
    static const char *const reasons[11] = { "", "bad hash", "too long", "cut", "low battery",
                                           "transmitting", "card error", "aborted", "not restorable",
                                           "files copied by hand", "a new file may be left" };
    struct sbx_upd_info info;
    uint32_t done = 0, total = 0;
    int st = sbx_upd_state_in(u.plan), re = sbx_upd_reason_in(u.plan);

    if (!u.ready)
        return format(buf, room, "update: not set up");
    sbx_upd_progress_in(u.plan, &done, &total);
    if (u.offered && !sbx_upd_offer_info_in(u.plan, &info))
        return format(buf, room, "update: %s%s%s; offered %s (seq %u, %u files, %u bytes)%s; %u/%u bytes; card error %d",
                      st >= 0 && st <= 6 ? states[st] : "?", re > 0 && re <= 10 ? ", " : "",
                      re > 0 && re <= 10 ? reasons[re] : "", info.label, (unsigned)info.seq,
                      (unsigned)info.nfiles, (unsigned)info.total, u.got ? ", downloaded" : "",
                      (unsigned)done, (unsigned)total, u.card_err);
    return format(buf, room, "update: %s%s%s; installed seq %u; card error %d; swept %u lost clusters, %u FAT sectors",
                  st >= 0 && st <= 6 ? states[st] : "?", re > 0 && re <= 10 ? ", " : "",
                  re > 0 && re <= 10 ? reasons[re] : "", (unsigned)u.seq, u.card_err,
                  (unsigned)u.freed, (unsigned)u.mirrored);
}
