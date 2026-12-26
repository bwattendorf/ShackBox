/* LOG.BIN's backup, tidy and crash recovery (apps/log/log_card.c,
 * apps/log/log_tidy.c) on a real FAT card image: the real driver compacts the
 * one logbook to BOOK\LOG.NEW, checks it and renames, and after a power cut at
 * ANY step log_recover() leaves BOOK\LOG.ADI whole, losing no contact. The
 * winning set (highest revision wins; a deletion drops a contact; an
 * unnumbered record is always kept) is read back with qso_resolve and compared
 * before and after. Calls made up (K1AAA..). Needs the library
 * (SBX_MODES_HOST_LIB) and a FAT image maker (mkfs.vfat or tools/mkfat.py). */
#include <stdio.h>
#include <stdlib.h>
#include "host.h"

#ifdef LOG_CUT_NO_LIB
int main(void)
{
    printf("test_log_cut: not run: no shackbox-modes PC build (SBX_MODES_HOST_LIB)\n");
    return check_done("test_log_cut");
}
#else
#include "rtos.h"
#include "shackbox_logj.h"
#include "qso_resolve.h"
#include "../fs/fat.c"
#include "../fs/sd_paths.c"

/* the one part of apps/kit/app_kit.h log_card.c needs (the rest wants LVGL) */
#define APP_KIT_H
struct app_kit_span {
    uint8_t *at;
    uint32_t len;
    const char *what;
};
int app_kit_spans(struct app_kit_span *out, int max);
#include "../apps/log/log_card.c"

static uint8_t ram[256 * 1024] __attribute__((aligned(8)));

int app_kit_spans(struct app_kit_span *s, int max)
{
    (void)max;
    s[0].at = ram;
    s[0].len = sizeof ram;
    return 1;
}

const char *kit_launch_arg(const char *key)
{
    (void)key;
    return 0;                           /* export not exercised here */
}

static uint8_t image[16 << 20];
static uint8_t adi[8192];
static uint32_t adi_n;

/* append one ADIF record (made up) to the original log text */
static void rec(const char *call, uint32_t id, uint32_t rev, int deleted)
{
    struct sbx_logj_entry e;
    int n;

    memset(&e, 0, sizeof e);
    e.call = call;
    e.date = 20261220;
    e.time = 120000 + id;               /* distinct, same day */
    e.mode = "FT8";
    e.freq_hz = 14074000;
    e.id = id;
    e.rev = rev;
    e.deleted = deleted;
    e.tsrc = 'M';
    n = sbx_logj_write(&e, adi + adi_n, (uint32_t)(sizeof adi - adi_n));
    CHECK(n > 0);
    adi_n += (uint32_t)n;
}

/* the original log: K1AAA, a corrected K2BBB (rev1 wins), a deleted K3CCC,
 * an unnumbered K4DDD. Winners after resolution: K1AAA, K2BBB, K4DDD (3). */
static void build_original(void)
{
    adi_n = 0;
    adi_n += (uint32_t)format((char *)adi, sizeof adi, "ShackBox logbook <EOH>\r\n");
    rec("K1AAA", 1, 0, 0);
    rec("K2BBB", 2, 0, 0);
    rec("K2BBB", 2, 1, 0);              /* a correction: rev 1 wins */
    rec("K3CCC", 3, 0, 0);
    rec("K3CCC", 3, 1, 1);              /* a deletion: K3CCC is gone */
    rec("K4DDD", 0, 0, 0);              /* unnumbered: always kept */
}

/* the winning, non-deleted calls of the file @name in BOOK, sorted and
 * joined ("K1AAA,K2BBB,K4DDD"); "" if the file is missing. */
static char wbuf[4096];
static struct {
    char list[64][16];
    int n;
} W;

static int scmp(const char *a, const char *b)
{
    while (*a && *a == *b) {
        a++;
        b++;
    }
    return (int)(uint8_t)*a - (int)(uint8_t)*b;
}

static void win_call_cb(const struct sbx_logj_entry *e, void *u)
{
    (void)u;
    if (W.n < 64)
        format(W.list[W.n++], 16, "%s", e->call);
}

static void win_emit(const uint8_t *r, uint32_t n, void *u)
{
    uint8_t line[512];

    (void)u;
    sbx_logj_read(r, n, line, sizeof line, 0, win_call_cb, 0, 0);
}

static void winners_of(const char *name, char *out, int cap)
{
    uint32_t dir, cl, size;
    static struct qso_rslot slots[256];
    struct fat_reader rd;

    W.n = 0;
    out[0] = 0;
    if (sdp_find(SDP_BOOK, name, &dir, &cl, &size) || !size)
        return;
    fat_reader_open(&rd, cl, size);
    CHECK_EQ(fat_read_at(&rd, 0, (uint8_t *)wbuf,
                         size <= sizeof wbuf ? size : sizeof wbuf), 0);
    memset(slots, 0, sizeof slots);
    qso_rslv_feed((const uint8_t *)wbuf, size, slots, 256, win_emit, 0);
    for (int i = 1; i < W.n; i++)               /* insertion sort the small list */
        for (int j = i; j > 0 && scmp(W.list[j - 1], W.list[j]) > 0; j--) {
            char t[16];
            format(t, 16, "%s", W.list[j - 1]);
            format(W.list[j - 1], 16, "%s", W.list[j]);
            format(W.list[j], 16, "%s", t);
        }
    for (int i = 0; i < W.n; i++) {
        int k = 0;
        while (out[k])
            k++;
        format(out + k, cap - k, "%s%s", i ? "," : "", W.list[i]);
    }
}

static uint32_t book_dir;

static void make_card(void)
{
    uint32_t cluster;
    FILE *fp;

    if (system("rm -f cut.img; mkfs.vfat -C -F 16 cut.img 16384 >/dev/null") ||
        !(fp = fopen("cut.img", "rb"))) {
        CHECK(!"mkfs.vfat made an image");
        exit(1);
    }
    CHECK_EQ(fread(image, 1, sizeof image, fp), sizeof image);
    fclose(fp);
    host_card(image, sizeof image);
    CHECK_EQ(fat_mount(), 0);
    CHECK_EQ(fat_mkdir(0, "IC-705", 0x5B87, 0, &cluster), 0);
    ic705_dir = cluster;
    CHECK_EQ(sdp_start(), 0);
    CHECK_EQ(sdp_write_dir(SDP_BOOK, 0x5B87, 0, &book_dir), 0);
}

/* write @data as @name in BOOK */
static void put_book(const char *name, const uint8_t *data, uint32_t n)
{
    CHECK_EQ(fat_done(fat_write(book_dir, name, data, n, 0x5B87, 0)), 0);
}

static int in_book(const char *name)
{
    uint32_t dir, cl, size;
    return sdp_find(SDP_BOOK, name, &dir, &cl, &size) == 0;
}

static void settle(void)
{
    for (int i = 0; i < 40; i++)
        log_poll();
}

int main(void)
{
    char before[256], after[256];

    build_original();

    /* ---- 1) a clean tidy end to end ---- */
    make_card();
    put_book(BOOK_LOG_FILE, adi, adi_n);
    winners_of(BOOK_LOG_FILE, before, sizeof before);
    CHECK_STR(before, "K1AAA,K2BBB,K4DDD");    /* deletion dropped, rev1 kept */

    log_start();
    settle();
    CHECK_EQ(log_tidy_begin(), 0);
    settle();
    CHECK_EQ(log_edit_status(), LGE_DONE);
    CHECK_EQ(log_tidy_kept(), 3);
    winners_of(BOOK_LOG_FILE, after, sizeof after);
    CHECK_STR(after, "K1AAA,K2BBB,K4DDD");     /* same contacts, now compacted */
    CHECK(in_book(BOOK_BAK_FILE));             /* the pre-tidy log kept as a backup */
    {
        char bak[256];
        winners_of(BOOK_BAK_FILE, bak, sizeof bak);
        CHECK_STR(bak, "K1AAA,K2BBB,K4DDD");   /* the backup holds every contact too */
    }
    CHECK(!in_book(BOOK_IDX_FILE));            /* stale caches invalidated */
    CHECK(!in_book(BOOK_CALLS_FILE));
    CHECK(!in_book(BOOK_NEW_FILE));

    /* ---- 2) a power cut at EVERY step: recovery loses no contact ---- *
     * the tidy's writes in order are: LOG.NEW (the winners), then rename
     * LOG.ADI -> LOG.BAK, then LOG.NEW -> LOG.ADI, then drop the caches. A
     * cut leaves one of these file sets; build each and check log_recover(). */

    /* winners-only text, for the LOG.NEW / post-rename files */
    static uint8_t comp[8192];
    uint32_t comp_n;
    {
        /* the compacted file is whatever the clean tidy produced in (1) */
        uint32_t dir, cl, size;
        struct fat_reader rd;
        CHECK_EQ(sdp_find(SDP_BOOK, BOOK_LOG_FILE, &dir, &cl, &size), 0);
        fat_reader_open(&rd, cl, size);
        CHECK_EQ(fat_read_at(&rd, 0, comp, size), 0);
        comp_n = size;
    }

    struct { int adi, bak, nw; const char *name; } cut[] = {
        { 1, 0, 1, "cut while writing LOG.NEW (ADI intact)" },   /* NEW maybe partial */
        { 1, 0, 1, "cut after LOG.NEW, before any rename" },
        { 0, 1, 1, "cut after ADI->BAK, before NEW->ADI" },
        { 1, 1, 1, "cut after both files exist (stray NEW)" },
        { 0, 1, 0, "cut leaving only LOG.BAK" },
    };
    for (unsigned i = 0; i < sizeof cut / sizeof cut[0]; i++) {
        make_card();
        if (cut[i].adi)
            put_book(BOOK_LOG_FILE, adi, adi_n);        /* the original (every revision) */
        if (cut[i].bak)
            put_book(BOOK_BAK_FILE, adi, adi_n);        /* backup = the original */
        if (cut[i].nw)
            put_book(BOOK_NEW_FILE, comp, comp_n);      /* the compacted winners */

        CHECK(log_recover() >= 0);
        CHECK(in_book(BOOK_LOG_FILE));                  /* a log exists again */
        CHECK(!in_book(BOOK_NEW_FILE));                 /* no half-finished NEW left */
        winners_of(BOOK_LOG_FILE, after, sizeof after);
        /* no contact is lost: every winner of the original is present */
        if (scmp(after, "K1AAA,K2BBB,K4DDD")) {
            printf("  [%s] winners=%s\n", cut[i].name, after);
            CHECK(!"no contact lost after the cut");
        } else {
            CHECK(1);
        }
    }

    /* ---- 3) a real write failure during the tidy: it fails cleanly and the
     * original log is untouched (ADI still whole) ---- */
    make_card();
    put_book(BOOK_LOG_FILE, adi, adi_n);
    log_leaving();
    log_start();
    settle();
    /* fail the next card write: the LOG.NEW stream (or its rename) cannot land */
    host_card_fail_write(1, 1);
    (void)log_tidy_begin();
    settle();
    host_card_fail_write(0, 0);
    log_recover();                                      /* whatever state, make ADI whole */
    CHECK(in_book(BOOK_LOG_FILE));
    winners_of(BOOK_LOG_FILE, after, sizeof after);
    CHECK_STR(after, "K1AAA,K2BBB,K4DDD");              /* nothing lost */

    /* ---- 4) "awards only" import: new contacts go to AWDLOG.ADI, not the
     * browsable LOG.ADI; a contact already in LOG.ADI is not re-added; the
     * same file twice adds nothing ---- */
    make_card();
    put_book(BOOK_LOG_FILE, adi, adi_n);                /* the browsable log */
    {
        /* an import file: a new DX contact, plus K1AAA (already in the log) */
        static uint8_t imp[2048];
        uint32_t n = 0, dir, cl, size;
        struct sbx_logj_entry e;
        int k;

        memset(&e, 0, sizeof e);
        e.call = "DL1XYZ"; e.date = 20261221; e.time = 131400; e.mode = "FT8";
        e.freq_hz = 14074000; e.tsrc = 'M';
        k = sbx_logj_write(&e, imp, sizeof imp); CHECK(k > 0); n += (uint32_t)k;
        e.call = "K1AAA"; e.date = 20261220; e.time = 120001;   /* already logged (id 1) */
        k = sbx_logj_write(&e, imp + n, sizeof imp - n); CHECK(k > 0); n += (uint32_t)k;
        CHECK_EQ(sdp_write_dir(SDP_IMPORT, 0x5B87, 0, &dir), 0);
        CHECK_EQ(fat_done(fat_write(dir, "AW.ADI", imp, n, 0x5B87, 0)), 0);

        log_leaving();
        log_start();
        settle();
        CHECK_EQ(log_import_awards_begin(), 0);
        settle();
        CHECK_EQ(log_edit_status(), LGE_DONE);
        CHECK_EQ(log_import_count(), 1);               /* only DL1XYZ (K1AAA already logged) */
        CHECK(in_book(BOOK_AWDLOG_FILE));              /* it went to the awards-only log */
        CHECK_EQ(sdp_find(SDP_BOOK, BOOK_AWDLOG_FILE, &dir, &cl, &size), 0);
        /* LOG.ADI is unchanged (awards-only keeps nothing in the browsable log) */
        winners_of(BOOK_LOG_FILE, after, sizeof after);
        CHECK_STR(after, "K1AAA,K2BBB,K4DDD");
        /* the same file again adds nothing (dedup against LOG.ADI and AWDLOG.ADI) */
        log_leaving();
        log_start();
        settle();
        CHECK_EQ(log_import_awards_begin(), 0);
        settle();
        CHECK_EQ(log_import_count(), 0);
        CHECK_EQ(log_import_skipped(), 2);             /* DL1XYZ now in AWDLOG, K1AAA in LOG */
    }

    return check_done("test_log_cut");
}
#endif
