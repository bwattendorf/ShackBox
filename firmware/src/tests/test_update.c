/* app/update.c (the online update on the radio's side) and app/upd_sweep.c
 * on card images in RAM (mkfs.vfat, FAT16 and FAT32 of 512-byte clusters),
 * with shackbox-modes' own planner (sbx_upd_*, its PC build: TEST_SRC_update)
 * and manifests signed by tools/upd_testsign.py with a TEST ONLY key.
 * Release files are made up. The card holds the user's own files too
 * (settings, WIFI.TXT, logs, an EEPROM backup): never touched.
 *
 *  - the C side's names match the planner's (temporary names, PENDING,
 *    INSTALLD, PREVIOUS); the allow-list;
 *  - the sweep: a clean card is left byte for byte; lost chains given back,
 *    FAT copies made equal, fsck.fat clean; a chain running into a file's
 *    left; a tree too deep refused with nothing freed;
 *  - a clean update, a rollback, a second update after each;
 *  - every refusal: bad signature, wrong key, older, below min-seq, other
 *    channel, low battery, transmitting: nothing written to the card;
 *  - every failed download (bad hash, short, long, cut connection,
 *    transmitting mid-way, card full before and during): the installed
 *    files as they were, no temporary file, no cluster lost;
 *  - a card write error at each write of an update: one whole release
 *    after the next start;
 *  - a power cut at EVERY card write of an update (download and swap), of
 *    a rollback, and of the recovery itself (for a spread of the update's
 *    cuts): APP.BIN, BOOT.BIN and DSPPROG.BIN never missing at the cut,
 *    and after the next start's recovery the old set or the new set (never
 *    mixed), INSTALLD.TXT saying which, no temporary or bookkeeping file
 *    left, fsck.fat clean (no lost or doubly used clusters, FATs equal);
 *  - the console's card transport (\SHACKBOX\UPDATE\IN). */
#include <stdio.h>
#include <stdlib.h>
#include "host.h"

#ifdef UPD_NO_LIB
/* no PC build of shackbox-modes: stand-ins so this links; main says so.
 * Include the real header first: the structs (sbx_upd_info, sbx_upd_action)
 * are then file-scope, so the stand-ins below are definitions of the
 * header's own prototypes and the compiler refuses to let them drift from
 * it (a stub with a different signature no longer builds). */
#include "shackbox_update.h"
#define STUB(name, ...) int name(__VA_ARGS__) { return -10; }
uint32_t sbx_upd_work_size(void) { return 64; }
STUB(sbx_upd_work_init, void *m, uint32_t l)
void sbx_upd_work_done(void *w) { (void)w; }
STUB(sbx_upd_init_in, void *w, const uint8_t *k, int32_t n, uint32_t s, int32_t c, int32_t a, const uint8_t *m, uint32_t ml)
STUB(sbx_upd_offer_in, void *w, const uint8_t *m, uint32_t l, const uint8_t *i, uint32_t il, uint32_t t)
STUB(sbx_upd_offer_info_in, void *w, struct sbx_upd_info *o)
STUB(sbx_upd_file_info_in, void *w, uint32_t i, char *p, uint32_t *s)
STUB(sbx_upd_start_in, void *w, int32_t b, int32_t t, int32_t c)
STUB(sbx_upd_next_in, void *w, int32_t b, int32_t t, struct sbx_upd_action *o)
STUB(sbx_upd_done_in, void *w, int32_t ok)
STUB(sbx_upd_data_in, void *w, const uint8_t *d, uint32_t l, int32_t b, int32_t t)
STUB(sbx_upd_is_downloading_in, void *w)
STUB(sbx_upd_file_end_in, void *w)
STUB(sbx_upd_download_failed_in, void *w)
STUB(sbx_upd_rollback_in, void *w, const uint8_t *i, uint32_t il, const uint8_t *p, uint32_t pl, int32_t b, int32_t t)
STUB(sbx_upd_confirm_in, void *w)
STUB(sbx_upd_verify_data_in, void *w, const uint8_t *d, uint32_t l)
STUB(sbx_upd_is_verifying_in, void *w)
STUB(sbx_upd_verify_end_in, void *w)
STUB(sbx_upd_verify_failed_in, void *w)
STUB(sbx_upd_verify_missing_in, void *w)
STUB(sbx_upd_kept_text_in, void *w, uint8_t *o, uint32_t c)
STUB(sbx_upd_set_kept_in, void *w, const uint8_t *t, uint32_t l)
STUB(sbx_upd_trial_check_in, void *w, const uint8_t *m, uint32_t l)
STUB(sbx_upd_trial_rollback_in, void *w, const uint8_t *i, uint32_t il, const uint8_t *p, uint32_t pl, int32_t b, int32_t t)
STUB(sbx_upd_recover_in, void *w, const uint8_t *p, uint32_t pl, const uint8_t *i, uint32_t il, const uint8_t *v, uint32_t vl)
STUB(sbx_upd_state_in, void *w)
STUB(sbx_upd_reason_in, void *w)
void sbx_upd_progress_in(void *w, uint32_t *d, uint32_t *t) { *d = *t = 0; }
#endif

void vTaskDelay(uint32_t ticks);
static int sched_held;                  /* vTaskSuspendAll: main.c's app_switch_off */
#define taskSCHEDULER_NOT_STARTED 1
#define taskSCHEDULER_RUNNING 2
#define xTaskGetSchedulerState() (sched_held ? 0 : taskSCHEDULER_RUNNING)
#define StackType_t uint32_t
#define uxTaskGetStackHighWaterMark(t) 610u     /* words */
#include "../fs/fat.c"
#include "../app/update.c"
#include "../app/upd_sweep.c"

/* ------------------------------------------------------------- the card */

static uint8_t *image, *base;
static long image_size;
static long writes;                     /* sd_write calls so far */
static long cut_at = -1;                /* the power goes at this write: it and all after are lost */
static long fail_one = -1;              /* this write alone fails */
static long reads, fail_read = -1;      /* sd_read calls so far; this read alone fails */

/* the sector fail_read met stays unreadable until no_faults()/power_on():
 * the update's second try meets it too; 0 none. Only with @bad_stays. */
static int bad_stays;
static uint32_t bad_sector;
static int card_dead;                   /* no sector can be read */
static long paused, rushed;             /* the card left alone before a second try; not left */
static uint32_t failed_at = ~0u;
static long failed_pause;

int sd_read(uint32_t sector, uint32_t count, void *buffer)
{
    if (sector == failed_at && paused == failed_pause)
        rushed++;
    failed_at = ~0u;
    if (card_dead) {
        reads++;
        return E_CARD;
    }
    if (reads++ == fail_read) {
        if (bad_stays)
            bad_sector = sector;
        failed_at = sector;
        failed_pause = paused;
        return E_CARD;
    }
    if (bad_sector && bad_sector >= sector && bad_sector < sector + count)
        return E_CARD;
    if (!image || (uint64_t)(sector + count) * 512 > (uint64_t)image_size)
        return E_CARD;
    memcpy(buffer, image + (uint64_t)sector * 512, count * 512);
    return 0;
}

int sd_write(uint32_t sector, uint32_t count, const void *buffer)
{
    long w = writes++;

    if (cut_at >= 0 && w >= cut_at)
        return E_CARD;                  /* no power: nothing reaches the card */
    if (w == fail_one)
        return E_CARD;
    if (!image || (uint64_t)(sector + count) * 512 > (uint64_t)image_size)
        return E_CARD;
    memcpy(image + (uint64_t)sector * 512, buffer, count * 512);
    return 0;
}

static const char *img_file;

static int make_image(const char *file, const char *mkfs, int kbytes)
{
    char cmd[200];
    FILE *fp;

    img_file = file;
    format(cmd, sizeof cmd, "rm -f %s; %s %s %d >/dev/null", file, mkfs, file, kbytes);
    if (system(cmd))
        return 0;
    if (!(fp = fopen(file, "rb")))
        return 0;
    fseek(fp, 0, SEEK_END);
    image_size = ftell(fp);
    rewind(fp);
    image = realloc(image, image_size);
    base = realloc(base, image_size);
    image_size = (long)fread(image, 1, image_size, fp);
    fclose(fp);
    return 1;
}

/* fsck.fat on the image: 1 if clean (what it found printed, unless @quiet) */
static int fsck_q(int quiet);

static int fsck(void)
{
    return fsck_q(0);
}

static int fsck_q(int quiet)
{
    char cmd[200];
    FILE *fp = fopen(img_file, "wb");

    fwrite(image, 1, image_size, fp);
    fclose(fp);
    fflush(stdout);
    format(cmd, sizeof cmd, "fsck.fat -n %s >fsck.out 2>&1 || { %s exit 1; }", img_file,
           quiet ? "" : "cat fsck.out;");
    return system(cmd) == 0;
}

static uint32_t free_now(void)
{
    uint32_t at = 2, free = 0, clusters, bytes;

    fat_size(&clusters, &bytes);
    while (at < clusters + 2)
        if (fat_count_free(&at, 4096, &free))
            return 0xFFFFFFFFu;
    return free;
}

/* the radio started again: nothing in RAM, the card mounted afresh */
static void power_on(void)
{
    cut_at = fail_one = fail_read = -1;
    bad_sector = 0;
    cache_valid = 0;
    dirty = 0;
    hint = 2;
    CHECK_EQ(fat_mount(), 0);
}

/* ------------------------------------------------------------ files */

#define BIG (160 * 1024)
static uint8_t back[BIG] __attribute__((aligned(4)));

static int put_file(const char *path, const uint8_t *d, uint32_t n)
{
    static uint8_t al[BIG] __attribute__((aligned(4)));
    char name[13];
    uint32_t dir;
    int r;

    memcpy(al, d, n);
    if ((r = resolve(path, 1, &dir, name)))
        return r;
    return fat_write(dir, name, al, n, 0x5B87, 0);
}

/* @path's bytes into back[]: its size, or -1 if not there */
static long get_file(const char *path)
{
    uint32_t c, size;

    if (find(path, &c, &size))
        return -1;
    if (!size)
        return 0;
    if (size > BIG || fat_load(c, size, back, BIG))
        return -2;
    return size;
}

static int holds(const char *path, const uint8_t *d, uint32_t n)
{
    return get_file(path) == (long)n && !memcmp(back, d, n);
}

/* ------------------------------------------------------------ releases */

/* BOOT.BIN is never updated online (H1): a release never lists it, so the
 * multi-file swap is covered with FPGATEST.BIN in its place. */
#define FILES 4
static const char *const paths[FILES] = {
    "IC-705/APP.BIN", "IC-705/FPGATEST.BIN", "IC-705/DSPPROG.BIN", "IC-705/APPS/XARA.BIN",
};
static const char *const kept[FILES] = {
    "IC-705/APP.PBI", "IC-705/FPGATEST.PBI", "IC-705/DSPPROG.PBI", "IC-705/APPS/XARA.PBI",
};

static int exists(const char *path)
{
    return there(path) == 1;
}

struct rel {
    int n;                              /* files: the first n of paths[] */
    uint8_t *data[FILES];
    uint32_t size[FILES];
    uint8_t mf[UPD_MANIFEST_MAX];
    uint32_t mf_len;
};
static struct rel r1, r2, r3;

static const char *tools = "../../../tools";

static void make_rel(struct rel *r, int n, int seq, const char *key, const char *channel, int min_seq,
                     const uint32_t *sizes)
{
    char cmd[1024], f[40];
    int k;
    FILE *fp;

    r->n = n;
    k = format(cmd, sizeof cmd, "python3 %s/upd_testsign.py sign %s mf.txt %d 0.%d.0-test %s %d", tools, key,
               seq, seq, channel, min_seq);
    for (int i = 0; i < n; i++) {
        r->size[i] = sizes[i];
        r->data[i] = realloc(r->data[i], sizes[i]);
        for (uint32_t j = 0; j < sizes[i]; j++)
            r->data[i][j] = (uint8_t)(j * 7 + seq * 31 + i * 101 + (j >> 8) * 13);
        format(f, sizeof f, "rel%d_%d.bin", seq, i);
        fp = fopen(f, "wb");
        fwrite(r->data[i], 1, sizes[i], fp);
        fclose(fp);
        k += format(cmd + k, sizeof cmd - k, " %s=%s", paths[i], f);
    }
    if (system(cmd)) {
        CHECK(!"upd_testsign.py signed a manifest");
        exit(1);
    }
    fp = fopen("mf.txt", "rb");
    r->mf_len = (uint32_t)fread(r->mf, 1, sizeof r->mf, fp);
    fclose(fp);
}

/* A validly-signed manifest that lists IC-705/BOOT.BIN (H1): the planner
 * must refuse it, so no BOOT.BIN is ever installed online. */
static void make_boot_mf(struct rel *r)
{
    static const uint8_t one[8] = { 1, 2, 3, 4, 5, 6, 7, 8 };
    char cmd[512];
    FILE *fp = fopen("boot.bin", "wb");

    fwrite(one, 1, sizeof one, fp);
    fclose(fp);
    format(cmd, sizeof cmd,
           "python3 %s/upd_testsign.py sign test mf.txt 9 0.9.0-test beta 0 IC-705/BOOT.BIN=boot.bin", tools);
    if (system(cmd)) {
        CHECK(!"upd_testsign.py signed a BOOT manifest");
        exit(1);
    }
    fp = fopen("mf.txt", "rb");
    r->mf_len = (uint32_t)fread(r->mf, 1, sizeof r->mf, fp);
    fclose(fp);
    r->n = 0;
}

/* A validly-signed manifest for another radio model (M1): the planner
 * refuses it, so an IC-7110 release is never offered to an IC-705. */
static void make_other_model_mf(struct rel *r)
{
    static const uint8_t one[8] = { 1, 2, 3, 4, 5, 6, 7, 8 };
    char cmd[512];
    FILE *fp = fopen("app.bin", "wb");

    fwrite(one, 1, sizeof one, fp);
    fclose(fp);
    format(cmd, sizeof cmd,
           "UPD_MODEL=IC-7110 python3 %s/upd_testsign.py sign test mf.txt 9 0.9.0-test beta 0 IC-705/APP.BIN=app.bin",
           tools);
    if (system(cmd)) {
        CHECK(!"upd_testsign.py signed an other-model manifest");
        exit(1);
    }
    fp = fopen("mf.txt", "rb");
    r->mf_len = (uint32_t)fread(r->mf, 1, sizeof r->mf, fp);
    fclose(fp);
    r->n = 0;
}

/* ----------------------------------------------------------- transport */

static struct rel *serving;
static int open_file = -1;
static uint32_t sent;
static int bad_file = -1, bad_at;       /* this byte of this file flipped */
static int short_file = -1;             /* ends a byte early */
static int long_file = -1;              /* a byte too many */
static int drop_file = -1, drop_at;     /* the connection fails after this many bytes */
static int tx_file = -1, tx_at;         /* transmitting from this many bytes on */
static int full_file = -1;              /* the card filled up (by another writer) as this one opens */
static int tx_now, battery_low, restarts, fetch_fail;

static int t_manifest(void *ctx, uint8_t *buf, uint32_t room, uint32_t *len)
{
    if (fetch_fail || !serving || serving->mf_len > room)
        return -1;
    memcpy(buf, serving->mf, serving->mf_len);
    *len = serving->mf_len;
    return 0;
}

static void fill_card(uint32_t leave);

static int t_open(void *ctx, uint32_t index, const char *card_path, uint32_t size)
{
    if (!serving || (int)index >= serving->n || strcmp(card_path, paths[index]) || size != serving->size[index])
        return -1;
    open_file = (int)index;
    sent = 0;
    if ((int)index == full_file)
        fill_card(1);
    return 0;
}

static int t_read(void *ctx, uint8_t *buf, uint32_t room)
{
    uint32_t total, n;
    int i = open_file;

    if (i < 0)
        return -1;
    total = serving->size[i] - (i == short_file) + (i == long_file);
    if (i == drop_file && sent >= (uint32_t)drop_at)
        return -1;
    if (i == tx_file && sent >= (uint32_t)tx_at)
        tx_now = 1;
    n = total - sent;
    if (n > 777)
        n = 777;                        /* odd pieces, as a network gives them */
    if (n > room)
        n = room;
    for (uint32_t k = 0; k < n; k++) {
        uint32_t at = sent + k;

        buf[k] = at < serving->size[i] ? serving->data[i][at] : 0x55;
        if (i == bad_file && at == (uint32_t)bad_at)
            buf[k] ^= 0x10;
    }
    sent += n;
    return (int)n;
}

static void t_close(void *ctx)
{
    open_file = -1;
}

static int t_battery(void *ctx)
{
    return !battery_low;
}

static int t_tx(void *ctx)
{
    return tx_now;
}

static void t_restart(void *ctx)
{
    restarts++;
}

static const struct upd_io io = {
    .fetch_manifest = t_manifest, .file_open = t_open, .file_read = t_read, .file_close = t_close,
    .battery_ok = t_battery, .transmitting = t_tx, .restart = t_restart,
};

static void no_faults(void)
{
    bad_file = short_file = long_file = drop_file = tx_file = full_file = -1;
    tx_now = battery_low = fetch_fail = 0;
}

/* --------------------------------------------------------- the radio */

static uint8_t keys[2 * 32];
static int nkeys;
static uint8_t twork[96 * 1024] __attribute__((aligned(4)));

static void upd_radio_init(uint32_t seq)
{
    CHECK_EQ(upd_init(&io, keys, nkeys, seq, 1, "IC-705", twork, sizeof twork), 0);
}

/* the user's own files, and what an installed R1 is */
static const char *const user[] = {
    "IC-705/SETTINGS.BIN", "IC-705/WIFI.TXT", "IC-705/LOG.TXT", "IC-705/EEPR705.BIN", "SHACKBOX/LOGS/CONTEST.TXT",
};
#define USERS (int)(sizeof user / sizeof user[0])
static uint8_t user_data[USERS][3000];

static void fresh_card(void)
{
    uint32_t d, c;
    char p[UPD_PATH];

    CHECK_EQ(fat_mount(), 0);
    CHECK_EQ(fat_mkdir(0, "IC-705", 0x5B87, 0, &d), 0);
    CHECK_EQ(fat_mkdir_n(0, "SHACKBOX", SDP_HOME_ENTRIES, 0x5B87, 0, &c), 0);
    for (int i = 0; i < USERS; i++) {
        for (int j = 0; j < 3000; j++)
            user_data[i][j] = (uint8_t)(i * 17 + j * 3);
        CHECK_EQ(put_file(user[i], user_data[i], 1000 + 500 * i), 0);
    }
    for (int i = 0; i < r1.n; i++)
        CHECK_EQ(put_file(paths[i], r1.data[i], r1.size[i]), 0);
    bookkeeping_path(p, sizeof p, SDP_UPD_INSTALL);
    CHECK_EQ(put_file(p, r1.mf, r1.mf_len), 0);
}

static int users_intact(void)
{
    for (int i = 0; i < USERS; i++)
        if (!holds(user[i], user_data[i], 1000 + 500 * i))
            return 0;
    return 1;
}

/* 1 the old set (R1: XARA.BIN absent), 2 the new (R2), 0 neither */
static int which_set(struct rel *old, struct rel *new)
{
    int is_old = 1, is_new = 1;

    for (int i = 0; i < FILES; i++) {
        long n = get_file(paths[i]);

        if (i < old->n ? !(n == (long)old->size[i] && !memcmp(back, old->data[i], n)) : n != -1)
            is_old = 0;
        if (i < new->n ? !(n == (long)new->size[i] && !memcmp(back, new->data[i], n)) : n != -1)
            is_new = 0;
    }
    return is_old ? 1 : is_new ? 2 : 0;
}

/* each of APP.BIN, FPGATEST.BIN, DSPPROG.BIN on the card, whole, of one of
 * the two releases (BOOT.BIN loads APP.BIN, which mends the rest; BOOT.BIN
 * itself is never updated online) */
static int none_missing(struct rel *a, struct rel *b)
{
    for (int i = 0; i < 3; i++) {
        long n = get_file(paths[i]);

        if (!((n == (long)a->size[i] && !memcmp(back, a->data[i], n)) ||
              (n == (long)b->size[i] && !memcmp(back, b->data[i], n))))
            return 0;
    }
    return 1;
}

static int no_leftovers(void)
{
    char p[UPD_PATH];

    for (int i = 0; i < FILES; i++) {
        char t[UPD_PATH];

        upd_temp_path(paths[i], t);
        if (get_file(t) != -1)
            return 0;
    }
    busy_path(p, sizeof p);
    if (exists(p))
        return 0;
    bookkeeping_path(p, sizeof p, SDP_UPD_DL);
    if (exists(p))
        return 0;
    bookkeeping_path(p, sizeof p, SDP_UPD_PENDING);
    return !exists(p);
}

static int installed_is(struct rel *r)
{
    char p[UPD_PATH];

    bookkeeping_path(p, sizeof p, SDP_UPD_INSTALL);
    return holds(p, r->mf, r->mf_len);
}

static int previous_is(struct rel *r)
{
    char p[UPD_PATH];

    bookkeeping_path(p, sizeof p, SDP_UPD_PREV);
    return r ? holds(p, r->mf, r->mf_len) : get_file(p) == -1;
}

/* the next start: recovery until there is nothing to mend */
static int start_radio(uint32_t seq)
{
    int r = 0, n = 0;

    power_on();
    upd_radio_init(seq);
    while (n < 4 && (r = upd_recover()) == 1)
        n++;
    CHECK_EQ(r, 0);
    return n;
}

/* ---------------------------------------------------------------- tests */

static void test_names(void)
{
    struct sbx_upd_action a;
    char t[UPD_PATH], p[UPD_PATH];
    uint32_t size;

    /* the planner's own actions name the files the C side spells */
    power_on();
    upd_radio_init(1);
    serving = &r2;
    CHECK_EQ(sbx_upd_offer_in(u.plan, r2.mf, r2.mf_len, 0, 0, 0), 0);
    CHECK_EQ(sbx_upd_start_in(u.plan, 1, 0, 0), 0);
    for (int i = 0; i < r2.n; i++) {
        CHECK_EQ(sbx_upd_next_in(u.plan, 1, 0, &a), SBX_UPD_DOWNLOAD);
        CHECK_EQ(sbx_upd_file_info_in(u.plan, a.index, p, &size), 0);
        CHECK_EQ(upd_temp_path(p, t), 0);
        CHECK_STR(a.path, t);
        CHECK(upd_path_allowed(a.path));
        CHECK_EQ(sbx_upd_data_in(u.plan, r2.data[i], r2.size[i], 1, 0), 0);
        CHECK_EQ(sbx_upd_file_end_in(u.plan), 0);
    }
    /* the before-swap re-reads (H2): each temporary file checked from the
     * card. This sequence test has no real card, so the right bytes are
     * fed straight in (verify_file does it from the card in the firmware). */
    while (sbx_upd_next_in(u.plan, 1, 0, &a) == SBX_UPD_VERIFY) {
        CHECK(upd_path_allowed(a.path));
        sbx_upd_verify_data_in(u.plan, r2.data[a.index], r2.size[a.index]);
        CHECK_EQ(sbx_upd_verify_end_in(u.plan), 0);
    }
    CHECK_EQ(a.kind, SBX_UPD_DELETE);
    bookkeeping_path(p, sizeof p, SDP_UPD_PREV);
    CHECK_STR(a.path, p);
    for (int k = 0; k < 20 && sbx_upd_next_in(u.plan, 1, 0, &a) != SBX_UPD_SAVE_PENDING; k++) {
        CHECK(upd_path_allowed(a.path));
        if (a.kind == SBX_UPD_HASH) {   /* what is about to be replaced: nothing, on this card */
            CHECK_EQ(sbx_upd_verify_missing_in(u.plan), 0);
            continue;
        }
        if (a.kind == SBX_UPD_SAVE_KEPT) {
            bookkeeping_path(p, sizeof p, SDP_UPD_KEPT);
            CHECK_STR(a.path, p);
            size = 1;
        }
        sbx_upd_done_in(u.plan, 1);
    }
    CHECK_EQ(size, 1);                  /* the way back was written first */
    bookkeeping_path(p, sizeof p, SDP_UPD_PENDING);
    CHECK_STR(a.path, p);
    for (int k = 0; k < 40; k++) {
        int kind = sbx_upd_next_in(u.plan, 1, 0, &a);

        if (kind == SBX_UPD_RENAME && !strcmp(a.path, p)) {
            bookkeeping_path(t, sizeof t, SDP_UPD_INSTALL);
            CHECK_STR(a.path2, t);
            break;
        }
        CHECK(kind != SBX_UPD_NONE);
        CHECK(upd_path_allowed(a.path));
        if (kind == SBX_UPD_VERIFY) {   /* the after-swap re-reads: before the commit */
            sbx_upd_verify_data_in(u.plan, r2.data[a.index], r2.size[a.index]);
            CHECK_EQ(sbx_upd_verify_end_in(u.plan), 0);
            continue;
        }
        sbx_upd_done_in(u.plan, 1);
    }

    /* the allow-list */
    {
        static const char *const yes[] = {
            "IC-705/APP.BIN", "IC-705/APP.NBI", "IC-705/DSPPROG.PBI", "IC-705/FPGATEST.BIN", "IC-705/WORLD.MAP",
            "IC-705/APPS/XARA.BIN", "IC-705/APPS/XARA.NBI", "SHACKBOX/MAPS/RI.MAP", "SHACKBOX/LANG/JA.TXT",
            "SHACKBOX/LANG/JA.NFN", "SHACKBOX/UPDATE/PENDING.TXT", "SHACKBOX/UPDBUSY.TXT",
        };
        static const char *const no[] = {
            /* BOOT.BIN and its temporary/kept forms: card only, never OTA (H1) */
            "IC-705/BOOT.BIN", "IC-705/BOOT.NBI", "IC-705/BOOT.PBI",
            "IC-705/SETTINGS.BIN", "IC-705/SETTINGS.BAK", "IC-705/WIFI.TXT", "IC-705/LOG.TXT", "IC-705/EEPR705.BIN",
            "IC-705/EEPR706.BIN", "IC-705/IDS.BIN", "IC-705/FPGA.BIN", "IC-705/705E140.DAT", "705E140.DAT",
            "IC-705/APPS/X.DAT", "IC-705/APPS/X.TXT", "SHACKBOX/LOGS/CONTEST.TXT", "SHACKBOX/CONFIG/MEMORY.CSV",
            "SHACKBOX/MAPS/WORLD.DAT", "IC-705/app.bin", "IC-705/../APP.BIN", "IC-705//APP.BIN", "APP.BIN",
            "IC-705/APP.BIN/X", "IC-705/APPS/A/B.BIN", "SHACKBOX/WIFI.TXT", "IC-705/HOOK.BIN", "IC-705/APP.XBI",
        };
        for (unsigned i = 0; i < sizeof yes / sizeof yes[0]; i++)
            CHECK(upd_path_allowed(yes[i]));
        for (unsigned i = 0; i < sizeof no / sizeof no[0]; i++)
            if (upd_path_allowed(no[i])) {
                printf("test_update: allowed, should not be: %s\n", no[i]);
                CHECK(!"refused");
            }
    }
}

/* the sweep on its own */
static void test_sweep(void)
{
    uint32_t freed, mirrored, free0, d;
    char p[UPD_PATH];

    /* a clean card: not a byte changed */
    power_on();
    {
        char name[13];

        CHECK_EQ(resolve("IC-705/APPS/X", 1, &d, name), 0);    /* the folder LOST.BIN goes to */
    }
    memcpy(base, image, image_size);
    CHECK_EQ(upd_sweep(twork, sizeof twork, &freed, &mirrored), 0);
    CHECK_EQ(freed, 0);
    CHECK_EQ(mirrored, 0);
    CHECK(!memcmp(base, image, image_size));
    free0 = free_now();

    /* a chain never named (a download cut), a file's chain left after its
     * entry was deleted (a delete cut), FAT copies that differ */
    {
        struct fat_stream s = { 0, 0, 0 };
        uint32_t c, size;

        CHECK_EQ(fat_stream_add(&s, r2.data[0], 20 * 512), 0);
        write_back();
        CHECK_EQ(put_file("IC-705/APPS/LOST.BIN", r2.data[1], 3000), 0);
        CHECK_EQ(find("IC-705/APPS/LOST.BIN", &c, &size), 0);
        {   /* the entry marked deleted, the chain kept: as a cut fat_delete */
            uint32_t dir, lba;
            char name[13], n83[11];
            int index, found;

            CHECK_EQ(resolve("IC-705/APPS/LOST.BIN", 0, &dir, name), 0);
            name83(name, n83);
            CHECK_EQ(dir_slot(dir, n83, &lba, &index, &found), 0);
            CHECK_EQ(read_sector(lba), 0);
            sec[32 * index] = 0xE5;
            dirty = 1;
            CHECK_EQ(write_back(), 0);
        }
        /* FAT copy 2's first sector made to differ */
        image[(v.fat_lba + v.fat_size) * 512 + 100] ^= 0xFF;
        CHECK(!fsck_q(1));
        power_on();
        CHECK_EQ(upd_sweep(twork, sizeof twork, &freed, &mirrored), 0);
        CHECK_EQ(freed, 20 + 6);
        CHECK_EQ(mirrored, 1);
        /* the FSInfo count as the update's end leaves it: unknown */
        busy_path(p, sizeof p);
        CHECK_EQ(fat_append(0, "X.TXT", back, 0, 0, 0), 0);
        CHECK_EQ(fat_delete(0, "X.TXT"), 0);
        CHECK(fsck());
        CHECK_EQ(free_now(), free0);
        CHECK(users_intact());
        CHECK_EQ(which_set(&r1, &r2), 1);
    }

    /* too little memory: refused, nothing changed */
    {
        struct fat_stream s = { 0, 0, 0 };

        CHECK_EQ(fat_stream_add(&s, r2.data[0], 4 * 512), 0);
        write_back();
        memcpy(base, image, image_size);
        power_on();
        CHECK_EQ(upd_sweep(twork, upd_sweep_need() - 4, &freed, &mirrored), E_NOMEM);
        CHECK(!memcmp(base, image, image_size));
        CHECK(upd_sweep_need() <= sizeof twork);
    }

    /* a lost chain that runs into a file's chain: left (a disk check's
     * work); the file whole */
    {
        uint32_t c, size, nx;
        int kind;

        power_on();
        CHECK_EQ(upd_sweep(twork, sizeof twork, &freed, &mirrored), 0);  /* the one above */
        CHECK_EQ(freed, 4);
        CHECK_EQ(put_file("IC-705/APPS/KEEP.BIN", r2.data[2], 4000), 0);
        CHECK_EQ(find("IC-705/APPS/KEEP.BIN", &c, &size), 0);
        {   /* a free cluster pointed at the file's second cluster */
            uint32_t at = 0, e;

            for (uint32_t k = 2000; k < v.clusters && !at; k++)
                if (!fat_get(k, &e) && !e)
                    at = k;
            CHECK(at);
            CHECK_EQ(fat_get(c, &nx), 0);
            CHECK_EQ(fat_set(at, nx), 0);
            CHECK_EQ(write_back(), 0);
        }
        power_on();
        CHECK_EQ(upd_sweep(twork, sizeof twork, &freed, &mirrored), 0);
        CHECK_EQ(freed, 0);
        CHECK(holds("IC-705/APPS/KEEP.BIN", r2.data[2], 4000));
        CHECK(!fsck_q(1));                 /* still there: fsck's to mend */
        (void)kind;
    }

    /* folders deeper than the sweep walks: refused before anything freed */
    {
        uint32_t dir = 0;

        CHECK(make_image(img_file, "mkfs.vfat -C -F 16 -s 1", 8192));
        power_on();
        for (int k = 0; k < SWEEP_DEPTH + 1; k++)
            CHECK_EQ(fat_mkdir(dir, "D", 0x5B87, 0, &dir), 0);
        {
            struct fat_stream s = { 0, 0, 0 };

            CHECK_EQ(fat_stream_add(&s, r2.data[0], 512), 0);
            write_back();
        }
        memcpy(base, image, image_size);
        power_on();
        CHECK_EQ(upd_sweep(twork, sizeof twork, &freed, &mirrored), E_CHAIN);
        CHECK_EQ(freed, 0);
        CHECK(!memcmp(base, image, image_size));
    }
    (void)d;
}

/* a whole update R1 -> R2, by the steps the operator takes */
static int install(struct rel *r, uint32_t seq, int consent)
{
    int v;

    serving = r;
    upd_radio_init(seq);
    if ((v = upd_check(0)) < 0)
        return v;
    return upd_install(consent);
}

static void test_clean(void)
{
    uint32_t free0;

    power_on();
    restarts = 0;
    no_faults();
    free0 = free_now();
    CHECK_EQ(install(&r2, 1, 0), 0);
    CHECK_EQ(restarts, 1);
    CHECK_EQ(which_set(&r1, &r2), 2);
    CHECK(installed_is(&r2));
    CHECK(previous_is(&r1));
    for (int i = 0; i < r1.n; i++)
        CHECK(holds(kept[i], r1.data[i], r1.size[i]));
    CHECK_EQ(get_file(kept[3]), -1);    /* XARA.BIN was not there before */
    CHECK(no_leftovers());
    CHECK(users_intact());
    CHECK(fsck());
    /* the next start: nothing to mend */
    CHECK_EQ(start_radio(2), 0);
    CHECK(free_now() < free0);

    /* rollback: R1 back, XARA.BIN gone, the kept files used */
    restarts = 0;
    upd_radio_init(2);
    CHECK_EQ(upd_rollback(), 0);
    CHECK_EQ(restarts, 1);
    CHECK_EQ(which_set(&r1, &r2), 1);
    CHECK(installed_is(&r1));
    CHECK(previous_is(0));
    for (int i = 0; i < FILES; i++)
        CHECK_EQ(get_file(kept[i]), -1);
    CHECK(no_leftovers());
    CHECK(users_intact());
    CHECK(fsck());
    /* nothing more to roll back */
    upd_radio_init(1);
    CHECK_EQ(upd_rollback(), -8);

    /* a second update after the rollback, then a third on top of it */
    power_on();
    CHECK_EQ(install(&r2, 1, 0), 0);
    CHECK_EQ(which_set(&r1, &r2), 2);
    power_on();
    CHECK_EQ(install(&r3, 2, 0), 0);
    CHECK_EQ(which_set(&r2, &r3), 2);
    CHECK(installed_is(&r3));
    CHECK(previous_is(&r2));
    for (int i = 0; i < r2.n; i++)
        CHECK(holds(kept[i], r2.data[i], r2.size[i]));
    CHECK(no_leftovers());
    CHECK(users_intact());
    CHECK(fsck());
    /* and its rollback goes to R2 */
    upd_radio_init(3);
    CHECK_EQ(upd_rollback(), 0);
    CHECK_EQ(which_set(&r2, &r3), 1);
    CHECK(installed_is(&r2));
    CHECK(fsck());
}

/* M1: a release signed for another radio model is refused at the check,
 * before anything is written. */
static void test_model(void)
{
    static struct rel other;

    power_on();
    no_faults();
    writes = 0;
    upd_radio_init(1);
    make_other_model_mf(&other);
    serving = &other;
    CHECK_EQ(upd_check(0), -11);        /* wrong model */
    CHECK_EQ(writes, 0);
    CHECK_EQ(which_set(&r1, &r2), 1);
}

/* H2: every file is re-read from the card and checked against the signed
 * manifest before and after the swap. A file that the card stores wrong
 * (here: a temporary file corrupted after the before-swap check passes) is
 * caught by the after-swap re-read, and the old version is put back. */
static void test_verify_card(void)
{
    char t[UPD_PATH];
    long n;

    power_on();
    no_faults();
    serving = &r2;
    upd_radio_init(1);
    CHECK_EQ(upd_check(0), 0);
    CHECK_EQ(upd_get(0), 0);            /* downloaded, before-swap re-read passed */
    /* the card now holds wrong bytes for APP.BIN (a fake/failing card): the
     * before-swap check already passed, so only the after-swap re-read can
     * catch it */
    CHECK_EQ(upd_temp_path("IC-705/APP.BIN", t), 0);
    n = get_file(t);
    CHECK(n > 0);
    back[0] ^= 0x40;
    CHECK_EQ(put_file(t, back, (uint32_t)n), 0);
    CHECK_EQ(upd_install(0), UPD_E_FAILED);
    CHECK_EQ(upd_reason(), 1);          /* bad hash */
    CHECK_EQ(which_set(&r1, &r2), 1);   /* old version put back */
    CHECK(installed_is(&r1));
    CHECK(no_leftovers());
    CHECK(users_intact());
    CHECK(fsck());
}

/* a core install (APP.BIN / DSPPROG.BIN) is on trial: it leaves TRIAL.TXT
 * and is kept only after a good boot (upd_confirm); otherwise the old
 * version is put back by itself (upd_trial_boot over its budget). (H1) */
static void test_trial(void)
{
    char tp[UPD_PATH];

    bookkeeping_path(tp, sizeof tp, SDP_UPD_TRIAL);

    /* install R2 (a core release): the TRIAL marker is on the card */
    power_on();
    restarts = 0;
    no_faults();
    CHECK_EQ(install(&r2, 1, 0), 0);
    CHECK_EQ(which_set(&r1, &r2), 2);
    CHECK(exists(tp));
    CHECK_EQ(upd_trial_needed(), 1);

    /* a good boot: confirm keeps R2 and drops only the marker; GO BACK
     * (the kept R1) is still there */
    upd_radio_init(2);
    CHECK_EQ(upd_confirm(), 0);
    CHECK(!exists(tp));
    CHECK_EQ(upd_trial_needed(), 0);
    CHECK_EQ(which_set(&r1, &r2), 2);
    CHECK(previous_is(&r1));
    for (int i = 0; i < r1.n; i++)
        CHECK(holds(kept[i], r1.data[i], r1.size[i]));
    CHECK(no_leftovers());
    CHECK(users_intact());
    CHECK(fsck());

    /* install R3 on top (a core release again): on trial, then too many
     * un-confirmed boots -> the old version (R2) is put back by itself */
    CHECK_EQ(install(&r3, 2, 0), 0);
    CHECK_EQ(which_set(&r2, &r3), 2);
    CHECK(exists(tp));
    upd_radio_init(3);
    restarts = 0;
    CHECK_EQ(upd_trial_boot(2), 0);   /* boot 1: kept on trial */
    CHECK(exists(tp));
    CHECK_EQ(restarts, 0);
    upd_radio_init(3);
    CHECK_EQ(upd_trial_boot(2), 0);   /* boot 2: kept */
    CHECK(exists(tp));
    CHECK_EQ(restarts, 0);
    upd_radio_init(3);
    CHECK_EQ(upd_trial_boot(2), 0);   /* over budget: revert, restart */
    CHECK_EQ(restarts, 1);
    CHECK(!exists(tp));
    CHECK_EQ(which_set(&r2, &r3), 1);
    CHECK(installed_is(&r2));
    CHECK(no_leftovers());
    CHECK(users_intact());
    CHECK(fsck());
}

/* refused at the offer or the touch: not one card write */
static void test_refusals(void)
{
    static struct rel bad, other, low, chan, old;
    uint32_t sz[FILES] = { 3000, 2000, 1000, 500 };

    power_on();
    no_faults();
    make_rel(&other, 3, 2, "other", "beta", 0, sz);
    make_rel(&low, 3, 9, "test", "beta", 5, sz);
    make_rel(&chan, 3, 9, "test", "release", 0, sz);
    make_rel(&old, 3, 0, "test", "beta", 0, sz);
    bad = r2;
    bad.mf[bad.mf_len - 10] ^= 1;       /* the signature */

    writes = 0;
    serving = &bad;
    upd_radio_init(1);
    CHECK_EQ(upd_check(0), -22);
    CHECK_EQ(upd_install(0), UPD_E_STATE);
    serving = &other;
    CHECK_EQ(upd_check(0), -22);        /* a key the radio does not trust */
    CHECK_EQ(upd_get(0), UPD_E_STATE);
    bad = r2;
    bad.mf[20] ^= 1;                    /* the text */
    serving = &bad;
    CHECK_EQ(upd_check(0), -22);
    serving = &low;
    CHECK_EQ(upd_check(0), 4);          /* too old: below min-seq */
    CHECK_EQ(upd_install(3), -3);
    serving = &chan;
    CHECK_EQ(upd_check(0), 3);
    CHECK_EQ(upd_install(0), -5);
    serving = &old;
    CHECK_EQ(upd_check(0), 2);
    CHECK_EQ(upd_install(0), -4);
    serving = &r1;
    CHECK_EQ(upd_check(0), 1);          /* the same */
    CHECK_EQ(upd_install(0), -4);
    serving = &r2;
    CHECK_EQ(upd_check(0), 0);
    battery_low = 1;
    CHECK_EQ(upd_install(0), -6);
    battery_low = 0;
    tx_now = 1;
    CHECK_EQ(upd_install(0), -7);
    tx_now = 0;
    fetch_fail = 1;
    CHECK_EQ(upd_check(0), UPD_E_FETCH);
    fetch_fail = 0;
    CHECK_EQ(writes, 0);
    CHECK_EQ(which_set(&r1, &r2), 1);

    /* an oversized file (bigger than ShackBox can use once installed,
     * include/stage_mem.h): offered, but refused before anything is
     * written. upd_file_fits still guards the loader's card-path size,
     * though BOOT.BIN can no longer be offered online at all (H1). */
    {
        static struct rel big;
        uint32_t bsz[FILES] = { 3000, 1000, 1000, 500 };

        CHECK(upd_file_fits("IC-705/BOOT.BIN", BOOT_FILE_MAX));
        CHECK(!upd_file_fits("IC-705/BOOT.BIN", BOOT_FILE_MAX + 1));
        CHECK(upd_file_fits("IC-705/APP.BIN", 3u << 20));
        CHECK(upd_file_fits("IC-705/APPS/BOOT.BIN", BOOT_FILE_MAX + 1));
        make_rel(&big, 3, 9, "test", "beta", 0, bsz);
        serving = &big;
        CHECK_EQ(upd_check(0), 0);      /* a normal release still offers */
        CHECK_EQ(which_set(&r1, &r2), 1);
        /* an APP.BIN one byte over what BOOT.BIN can load: offered, and
         * neither downloaded nor installed */
        CHECK(upd_file_fits("IC-705/APP.BIN", APP_MAX - APP_MIN));
        CHECK(!upd_file_fits("IC-705/APP.BIN", APP_MAX - APP_MIN + 1));
        bsz[0] = APP_MAX - APP_MIN + 1;
        make_rel(&big, 3, 9, "test", "beta", 0, bsz);
        writes = 0;
        CHECK_EQ(upd_check(0), 0);
        CHECK_EQ(upd_get(0), UPD_E_TOOBIG);
        CHECK_EQ(upd_install(0), UPD_E_TOOBIG);
        CHECK_EQ(writes, 0);
        CHECK_EQ(which_set(&r1, &r2), 1);
    }

    /* BOOT.BIN is never updated online (H1): a validly-signed manifest
     * that lists it is refused at the check (BootOta, -31), before
     * anything is written; the loader is installed from the card only. */
    {
        static struct rel boot;

        make_boot_mf(&boot);
        serving = &boot;
        CHECK_EQ(upd_check(0), -31);
        CHECK_EQ(writes, 0);
        CHECK_EQ(which_set(&r1, &r2), 1);
    }

    /* an update cut off: check and rollback wait for the recovery */
    {
        char p[UPD_PATH];

        busy_path(p, sizeof p);
        CHECK_EQ(put_file(p, back, 0), 0);
        serving = &r2;
        CHECK_EQ(upd_check(0), UPD_E_RECOVER);
        CHECK_EQ(upd_rollback(), UPD_E_RECOVER);
        CHECK_EQ(start_radio(1), 1);
        CHECK(no_leftovers());
    }
}

/* a download that fails: the card as it was, no cluster lost */
static void failed(const char *what, int reason)
{
    uint32_t free0 = free_now(), c, size;
    int r, apps = !find("IC-705/APPS", &c, &size) || !resolve("IC-705/APPS/X", 0, &c, (char[13]){ 0 });

    memcpy(base, image, image_size);
    serving = &r2;
    upd_radio_init(1);
    CHECK_EQ(upd_check(0), 0);
    r = upd_install(0);
    if (r != UPD_E_FAILED || upd_reason() != reason)
        printf("test_update: %s: %d, reason %d (want %d)\n", what, r, upd_reason(), reason);
    CHECK_EQ(r, UPD_E_FAILED);
    CHECK_EQ(upd_reason(), reason);
    if (full_file >= 0)
        CHECK_EQ(fat_delete(0, "FILLER.BIN"), 0);
    CHECK_EQ(which_set(&r1, &r2), 1);
    CHECK(installed_is(&r1));
    CHECK(no_leftovers());
    CHECK(users_intact());
    /* the same room, but for the folder IC-705\APPS if XARA.BIN's download made it */
    CHECK_EQ(free_now() + (!apps && !resolve("IC-705/APPS/X", 0, &c, (char[13]){ 0 })), free0);
    CHECK(fsck());
    no_faults();
    memcpy(image, base, image_size);
    power_on();
}

static void fill_card(uint32_t leave)
{
    static uint8_t blank[64 * 1024] __attribute__((aligned(4)));
    uint32_t clusters, cb, f = free_now();
    struct fat_stream s = { 0, 0, 0 };

    fat_size(&clusters, &cb);
    while (f > leave) {
        uint32_t n = f - leave > sizeof blank / cb ? sizeof blank / cb : f - leave;

        CHECK_EQ(fat_stream_add(&s, blank, n * cb), 0);
        f -= n;
    }
    CHECK_EQ(fat_stream_end(&s, 0, "FILLER.BIN", 0x5B87, 0), 0);
}

static void test_failed_downloads(void)
{
    power_on();
    no_faults();
    for (int i = 0; i < r2.n; i++) {
        bad_file = i, bad_at = (int)r2.size[i] / 2;
        failed("bad hash", 1);
        bad_file = i, bad_at = 0;
        failed("bad hash at 0", 1);
        short_file = i;
        failed("short", 3);
        long_file = i;
        failed("long", 2);
        drop_file = i, drop_at = (int)r2.size[i] / 3;
        failed("connection cut", 3);
        drop_file = i, drop_at = 0;
        failed("connection cut at 0", 3);
        tx_file = i, tx_at = (int)r2.size[i] / 2;
        failed("transmitting", 5);
        full_file = i;
        failed("card full", 3);         /* the planner's "cut"; upd_card_error says why: */
    }
    /* card full: why said; and too little room seen before anything is written */
    {
        uint32_t free0;
        int r;

        memcpy(base, image, image_size);
        full_file = 1;
        serving = &r2;
        upd_radio_init(1);
        CHECK_EQ(upd_check(0), 0);
        CHECK_EQ(upd_install(0), UPD_E_FAILED);
        CHECK_EQ(upd_card_error(), E_FULL);
        no_faults();
        memcpy(image, base, image_size);
        power_on();
        fill_card(100);
        free0 = free_now();
        memcpy(base, image, image_size);
        upd_radio_init(1);
        CHECK_EQ(upd_check(0), 0);
        writes = 0;
        r = upd_install(0);
        CHECK_EQ(r, UPD_E_FULL);
        CHECK_EQ(writes, 0);
        CHECK_EQ(free_now(), free0);
        CHECK(!memcmp(base, image, image_size));
        CHECK_EQ(fat_delete(0, "FILLER.BIN"), 0);
    }
    /* RETRY after a failure: installs */
    {
        power_on();
        bad_file = 0, bad_at = 5;
        serving = &r2;
        upd_radio_init(1);
        CHECK_EQ(upd_check(0), 0);
        CHECK_EQ(upd_install(0), UPD_E_FAILED);
        no_faults();
        CHECK_EQ(upd_install(0), 0);
        CHECK_EQ(which_set(&r1, &r2), 2);
        CHECK(fsck());
    }
}

/* the outcome after a cut and the next start: one whole release */
static long olds, news;

static void after_cut(struct rel *a, struct rel *b, uint32_t seq_a, const char *what, long k)
{
    int s, ok;

    power_on();
    ok = none_missing(a, b);
    if (!ok)
        printf("test_update: %s: a program file missing or broken at the cut at write %ld\n", what, k);
    CHECK(ok);
    start_radio(seq_a);
    s = which_set(a, b);
    if (!s || !no_leftovers() || !users_intact() || !(s == 1 ? installed_is(a) : installed_is(b))) {
        printf("test_update: %s: cut at write %ld: set %d, leftovers %d, users %d\n", what, k, s,
               !no_leftovers(), !users_intact());
        CHECK(!"one whole release");
    }
    olds += s == 1;
    news += s == 2;
    if (!fsck()) {
        printf("test_update: %s: cut at write %ld: fsck\n", what, k);
        CHECK(!"fsck clean");
    }
}

/* a power cut at each card write of the update R1 -> R2 (download and
 * swap); with @fail_mode a card write error there instead (that write only,
 * in the same session), then the next start */
static void test_cuts(int fail_mode)
{
    uint8_t *start = malloc(image_size);
    long k, total = 0;
    int done = 0;
    const char *what = fail_mode ? "write error" : "power cut";

    power_on();
    no_faults();
    memcpy(start, image, image_size);
    olds = news = 0;
    for (k = 0; !done && k < 20000; k++) {
        memcpy(image, start, image_size);
        power_on();
        writes = 0;
        if (fail_mode)
            fail_one = k;
        else
            cut_at = k;
        install(&r2, 1, 0);
        done = writes <= k;
        total = writes;
        after_cut(&r1, &r2, 1, what, k);
    }
    printf("test_update: %s: %s at each of %ld writes of an update: old release %ld, new %ld\n", img_file, what,
           total, olds, news);
    CHECK(done);
    CHECK(olds > 0);
    CHECK(news > 0);
    CHECK_EQ(olds + news, k);
    memcpy(image, start, image_size);
    free(start);
}

/* \IC-705\APPS full to its last entry (a folder a PC made is one cluster,
 * and an update puts its apps beside those there): the update goes in,
 * the folder's files stay, and a power cut at each write leaves the old
 * release or the new one, as ever. Before, "card error -13" at every try. */
static void test_full_folder(void)
{
    char p[UPD_PATH];
    uint32_t d, size, clusters, bytes, c, n = 0;
    int r = 0;

    power_on();
    no_faults();
    fat_size(&clusters, &bytes);
    CHECK_EQ(put_file("IC-705/APPS/U0.BIN", r1.data[0], 10), 0);
    CHECK_EQ(look(0, "IC-705", 1, &d, &size), 0);
    CHECK_EQ(look(d, "APPS", 1, &d, &size), 0);
    CHECK_EQ(next(d, &c), 0);
    CHECK_EQ(c, 0);                     /* one cluster */
    for (n = 1; n < bytes / 32 - 2 && !r; n++) {
        format(p, sizeof p, "IC-705/APPS/U%u.BIN", (unsigned)n);
        r = put_file(p, r1.data[0], 10);
    }
    CHECK_EQ(r, 0);
    CHECK_EQ(next(d, &c), 0);
    CHECK_EQ(c, 0);                     /* still one, and full */
    test_cuts(0);
    power_on();
    restarts = 0;
    CHECK_EQ(install(&r2, 1, 0), 0);
    CHECK_EQ(restarts, 1);
    CHECK_EQ(which_set(&r1, &r2), 2);
    CHECK(no_leftovers());
    while (n--) {
        format(p, sizeof p, "IC-705/APPS/U%u.BIN", (unsigned)n);
        CHECK(holds(p, r1.data[0], 10));
    }
    CHECK(fsck());
}

/* a power cut at each write of a rollback R2 -> R1 */
static void test_rollback_cuts(void)
{
    uint8_t *start = malloc(image_size);
    long k, total = 0;
    int done = 0;

    power_on();
    no_faults();
    memcpy(base, image, image_size);
    CHECK_EQ(install(&r2, 1, 0), 0);
    memcpy(start, image, image_size);
    olds = news = 0;
    for (k = 0; !done && k < 20000; k++) {
        memcpy(image, start, image_size);
        power_on();
        upd_radio_init(2);
        writes = 0;
        cut_at = k;
        upd_rollback();
        done = writes <= k;
        total = writes;
        after_cut(&r1, &r2, 2, "rollback", k);
    }
    printf("test_update: %s: a power cut at each of %ld writes of a rollback: old release %ld, new %ld\n",
           img_file, total, olds, news);
    CHECK(done);
    CHECK(olds > 0);
    CHECK(news > 0);
    memcpy(image, base, image_size);
    power_on();
    free(start);
}

/* a power cut during the recovery itself, at each of its writes, for a
 * spread of the update's cut points: still one whole release after the
 * start after that */
static void test_recovery_cuts(void)
{
    uint8_t *start = malloc(image_size), *cut = malloc(image_size);
    long total, points = 0, runs = 0;

    power_on();
    no_faults();
    memcpy(start, image, image_size);
    writes = 0;
    install(&r2, 1, 0);
    total = writes;
    memcpy(image, start, image_size);
    for (long k = 1; k < total; k += total / 23 + 1) {
        long j;
        int done = 0;

        memcpy(image, start, image_size);
        power_on();
        cut_at = k;
        install(&r2, 1, 0);
        power_on();
        memcpy(cut, image, image_size);
        points++;
        for (j = 0; !done && j < 20000; j++) {
            memcpy(image, cut, image_size);
            power_on();
            upd_radio_init(1);
            writes = 0;
            cut_at = j;
            upd_recover();
            done = writes <= j;
            after_cut(&r1, &r2, 1, "recovery", k * 100000 + j);
            runs++;
        }
    }
    printf("test_update: %s: a power cut at each write of the recovery, after %ld of the update's cuts: "
           "%ld starts, old release %ld, new %ld\n", img_file, points, runs, olds, news);
    CHECK(points > 10);
    memcpy(image, start, image_size);
    power_on();
    free(start);
    free(cut);
}

/* get, then install later; and a start in between deletes the download */
static void test_get(void)
{
    char p[UPD_PATH];

    power_on();
    no_faults();
    memcpy(base, image, image_size);
    serving = &r2;
    upd_radio_init(1);
    CHECK_EQ(upd_check(0), 0);
    CHECK_EQ(upd_get(0), 0);
    CHECK_EQ(which_set(&r1, &r2), 1);   /* nothing installed yet */
    bookkeeping_path(p, sizeof p, SDP_UPD_DL);
    CHECK(exists(p));
    CHECK_EQ(upd_install(0), 0);
    CHECK_EQ(which_set(&r1, &r2), 2);
    CHECK(no_leftovers());
    memcpy(image, base, image_size);

    power_on();
    upd_radio_init(1);
    CHECK_EQ(upd_check(0), 0);
    CHECK_EQ(upd_get(0), 0);
    CHECK_EQ(start_radio(1), 1);        /* the radio switched off before INSTALL */
    CHECK_EQ(which_set(&r1, &r2), 1);
    CHECK(no_leftovers());
    CHECK(fsck());
    memcpy(image, base, image_size);
    power_on();
}

/* ------------------------------------------- over Wi-Fi (app/upd_net.c) */
/* The whole update over the Wi-Fi transport, against a fake Wi-Fi stream
 * and a fake shackbox.app (upd_fake_net.h) serving the releases at
 * /update/beta/: a good install; a manifest not signed by a trusted key
 * (refused before any file is fetched, nothing written); a file that does
 * not match its signed SHA-256; one cut short by the server; Wi-Fi lost
 * in the middle of a file. After each failure the old version runs, no
 * leftovers, the user's files whole, the card clean, and the next start
 * has nothing to mend. The notes line shown; a cut download seen at
 * start (upd_recovery_needed). */
#include "upd_fake_net.h"
#define HEAP_ROOM_H                     /* heap_room() is further down */
static int heap_room(size_t n);
static int heap_blocks;
static void *pvPortMalloc(size_t n)
{
    heap_blocks++;
    return malloc(n);
}
#define vPortFree net_free              /* its own count, not the console's below */
static void net_free(void *p)
{
    heap_blocks--;
    free(p);
}
#include "../app/https_get.c"
#include "../app/upd_net.c"
#undef vPortFree

static struct upd_net net;
static struct rel *net_rel;
static uint8_t net_mf[UPD_MANIFEST_MAX];
static uint32_t net_mf_len;
static int net_bad_file = -1;           /* this file served with one byte flipped */
static uint8_t net_bad[64 * 1024];

static int net_packed, net_packs;       /* the server has every file packed too; served */

/* file @i of the release packed by Python's zlib (one byte flipped before
 * for net_bad_file: it unpacks well, to the wrong bytes) */
static const uint8_t *net_pack_of(int i, uint32_t *len)
{
    static uint8_t z[128 * 1024];
    uint8_t *d = net_rel->data[i];
    FILE *fp = fopen("np.d", "wb");
    int ok;

    CHECK(fp != 0);
    if (i == net_bad_file)
        d[net_rel->size[i] / 2] ^= 0x10;
    fwrite(d, 1, net_rel->size[i], fp);
    if (i == net_bad_file)
        d[net_rel->size[i] / 2] ^= 0x10;
    fclose(fp);
    ok = system("python3 -c \"import zlib;open('np.z','wb').write(zlib.compress(open('np.d','rb').read(),9))\"");
    CHECK_EQ(ok, 0);
    fp = fopen("np.z", "rb");
    CHECK(fp != 0);
    *len = (uint32_t)fread(z, 1, sizeof z, fp);
    fclose(fp);
    remove("np.d");
    remove("np.z");
    return z;
}

static void net_route(const char *path, struct fs_answer *a)
{
    static const char dir[] = "/update/beta/";

    memset(a, 0, sizeof *a);
    a->status = 404;
    if (strncmp(path, dir, sizeof dir - 1))
        return;
    path += sizeof dir - 1;
    if (!strcmp(path, "MANIFEST.TXT")) {
        a->status = 200;
        a->body = net_mf;
        a->len = net_mf_len;
        return;
    }
    for (int i = 0; i < net_rel->n && net_packed; i++)
        if (!strncmp(path, paths[i], strlen(paths[i])) && !strcmp(path + strlen(paths[i]), UPD_NET_PACKED)) {
            a->status = 200;
            a->body = net_pack_of(i, &a->len);
            net_packs++;
            return;
        }
    for (int i = 0; i < net_rel->n; i++)
        if (!strcmp(path, paths[i])) {
            a->status = 200;
            a->body = net_rel->data[i];
            a->len = net_rel->size[i];
            if (i == net_bad_file) {
                memcpy(net_bad, net_rel->data[i], net_rel->size[i]);
                net_bad[net_rel->size[i] / 2] ^= 0x10;
                a->body = net_bad;
            }
            return;
        }
}

static const struct upd_io net_io = {
    .ctx = &net,
    .fetch_manifest = upd_net_manifest, .file_open = upd_net_open, .file_read = upd_net_read,
    .file_close = upd_net_close, .battery_ok = t_battery, .transmitting = t_tx, .restart = t_restart,
};

static void net_serve(struct rel *r)
{
    fs_reset();
    fs_route = net_route;
    net_rel = r;
    memcpy(net_mf, r->mf, r->mf_len);
    net_mf_len = r->mf_len;
    net_bad_file = -1;
    upd_net_init(&net, 1, 1797600000u, fs_now, fs_nap);
    CHECK_EQ(upd_init(&net_io, keys, nkeys, 1, 1, "IC-705", twork, sizeof twork), 0);
}

/* the link let go */
static int net_closed(void)
{
    return fs.state != TCPS_OPEN && fs.state != TCPS_OPENING && fs.opens == fs.closes;
}

/* after a failure: R1 still, as it was */
static void net_unchanged(const char *what, uint32_t free0)
{
    if (!installed_is(&r1) || !no_leftovers())
        printf("test_update: over Wi-Fi, %s: the card changed\n", what);
    CHECK_EQ(which_set(&r1, &r2), 1);
    CHECK(installed_is(&r1));
    CHECK(no_leftovers());
    CHECK(users_intact());
    CHECK(net_closed());
    CHECK(fsck());
    CHECK_EQ(start_radio(1), 0);        /* the next start: nothing to mend */
    CHECK(!upd_recovery_needed());
    CHECK(no_leftovers());
    (void)free0;
}

static void test_net(void)
{
    uint32_t free0;
    int r;

    power_on();
    no_faults();
    memcpy(base, image, image_size);

    /* a good install, R1 to R2, every byte over the fake Wi-Fi */
    net_serve(&r2);
    CHECK(!upd_recovery_needed());
    CHECK_EQ(upd_check(0), 0);
    CHECK(fs.secure && fs.port == 443 && !strcmp(fs.host, "shackbox.app"));
    CHECK(!strcmp(fs.paths[0], "/update/beta/MANIFEST.TXT"));
    CHECK_EQ(upd_install(0), 0);
    CHECK_EQ(which_set(&r1, &r2), 2);
    CHECK(installed_is(&r2));
    CHECK(previous_is(&r1));
    CHECK(no_leftovers());
    CHECK(users_intact());
    CHECK(net_closed());
    CHECK_EQ(fs.requests, 1 + r2.n);
    CHECK(fsck());
    memcpy(image, base, image_size);
    power_on();

    /* the same from a server with every file packed: only those asked for */
    net_packed = 1;
    net_packs = 0;
    net_serve(&r2);
    CHECK_EQ(upd_check(0), 0);
    CHECK_EQ(upd_install(0), 0);
    CHECK_EQ(which_set(&r1, &r2), 2);
    CHECK(installed_is(&r2));
    CHECK(previous_is(&r1));
    CHECK(no_leftovers());
    CHECK(users_intact());
    CHECK(net_closed());
    CHECK_EQ(net_packs, r2.n);
    CHECK_EQ(fs.requests, 1 + r2.n);
    CHECK_EQ(heap_blocks, 0);
    CHECK(fsck());
    memcpy(image, base, image_size);
    power_on();
    /* one that unpacks to other bytes than the signed manifest's: refused */
    net_serve(&r2);
    net_bad_file = 1;
    free0 = free_now();
    CHECK_EQ(upd_check(0), 0);
    CHECK_EQ(upd_install(0), UPD_E_FAILED);
    CHECK_EQ(upd_reason(), 1);
    CHECK_EQ(heap_blocks, 0);
    net_unchanged("a bad packed file", free0);
    net_packed = 0;
    memcpy(image, base, image_size);
    power_on();

    /* a file the card has already, byte for byte, is not asked for; one of
     * the same size with one byte other is */
    for (int bad = 0; bad < 2; bad++) {
        static uint8_t f[70000];

        memcpy(f, r2.data[1], r2.size[1]);
        f[r2.size[1] - 1] ^= (uint8_t)bad;
        CHECK_EQ(put_file(paths[1], f, r2.size[1]), 0);
        net_serve(&r2);
        CHECK_EQ(upd_check(0), 0);
        CHECK_EQ(upd_install(0), 0);
        CHECK_EQ(which_set(&r1, &r2), 2);
        CHECK(installed_is(&r2));
        CHECK(no_leftovers());
        CHECK(users_intact());
        CHECK_EQ(fs.requests, 1 + r2.n - !bad);
        CHECK(fsck());
        /* and GO BACK gives back what was there before, that file too */
        CHECK_EQ(upd_rollback(), 0);
        CHECK_EQ(get_file(paths[1]), (long)r2.size[1]);
        CHECK(!memcmp(back, f, r2.size[1]));
        CHECK_EQ(get_file(paths[0]), (long)r1.size[0]);
        CHECK(fsck());
        memcpy(image, base, image_size);
        power_on();
    }

    /* not signed by a trusted key: refused, not one file asked for */
    net_serve(&r2);
    {
        char *v = fs_strstr((char *)net_mf, "0.2.0-test");

        CHECK(v != 0);
        if (v)
            v[4] = '1';                 /* 0.2.1-test: the signed text changed */
    }
    free0 = free_now();
    writes = 0;
    r = upd_check(0);
    if (r != -22)
        printf("test_update: over Wi-Fi, a changed manifest: %d (want -22)\n", r);
    CHECK_EQ(r, -22);
    CHECK_EQ(fs.requests, 1);
    CHECK_EQ(writes, 0);
    CHECK_EQ(free_now(), free0);
    net_unchanged("a changed manifest", free0);
    memcpy(image, base, image_size);
    power_on();

    /* a file that does not match the signed manifest */
    net_serve(&r2);
    net_bad_file = 1;
    free0 = free_now();
    CHECK_EQ(upd_check(0), 0);
    r = upd_install(0);
    if (r != UPD_E_FAILED || upd_reason() != 1)
        printf("test_update: over Wi-Fi, a bad file: %d, reason %d (want 1)\n", r, upd_reason());
    CHECK_EQ(r, UPD_E_FAILED);
    CHECK_EQ(upd_reason(), 1);
    net_unchanged("a bad file", free0);
    memcpy(image, base, image_size);
    power_on();

    /* cut short by the server, then Wi-Fi lost, in the middle of APP.BIN */
    for (int c = 0; c < 2; c++) {
        net_serve(&r2);
        CHECK_EQ(upd_check(0), 0);
        if (c == 0)
            fs.close_at = 4000;     /* at every try */
        else {
            fs.lose_at = 4000;
            fs.lose_state = TCPS_NO_NET;
        }
        free0 = free_now();
        r = upd_install(0);
        if (r != UPD_E_FAILED || upd_reason() != 3)
            printf("test_update: over Wi-Fi, %s: %d, reason %d (want 3)\n", c ? "Wi-Fi lost" : "cut short", r,
                   upd_reason());
        CHECK_EQ(r, UPD_E_FAILED);
        CHECK_EQ(upd_reason(), 3);
        CHECK_EQ(net.err, c ? UPN_NO_WIFI : UPN_SHORT);  /* the module says Wi-Fi went */
        net_unchanged(c ? "Wi-Fi lost" : "cut short", free0);
        memcpy(image, base, image_size);
        power_on();
    }

    /* the manifest's notes, shown; a download left at a power cut is seen at start */
    {
        static struct rel r4;
        static const uint32_t s4[FILES] = { 43777, 19000, 9512, 5000 };
        char notes[80];

        setenv("UPD_NOTES", "Fixes: FM squelch. 70 cm still in testing.", 1);
        make_rel(&r4, 4, 2, "test", "beta", 1, s4);
        unsetenv("UPD_NOTES");
        net_serve(&r4);
        CHECK_EQ(upd_check(0), 0);
        CHECK_EQ(upd_notes(notes, sizeof notes), 42);
        CHECK_STR(notes, "Fixes: FM squelch. 70 cm still in testing.");
        CHECK_EQ(upd_get(0), 0);
        CHECK(upd_downloaded());
        CHECK(upd_recovery_needed());   /* the radio switched off here */
        CHECK_EQ(start_radio(1), 1);
        CHECK(!upd_recovery_needed());
        CHECK_EQ(which_set(&r1, &r2), 1);
        CHECK(no_leftovers());
        CHECK(fsck());
        net_serve(&r2);
        CHECK_EQ(upd_check(0), 0);
        CHECK_EQ(upd_notes(notes, sizeof notes), 0);    /* none in R2's */
        for (int i = 0; i < FILES; i++)
            free(r4.data[i]), r4.data[i] = 0;
    }
    no_faults();
    memcpy(image, base, image_size);
    power_on();
}

/* ----------------------------------------- the console's card transport */

#define UPDATE_KEYS_H                   /* the test's key, not the (empty) built-in list */
#define UPD_NKEYS 1
#define UPD_INSTALLED_SEQ 1
#define UPD_CHANNEL 1
#define UPD_MODEL "IC-705"
static const uint8_t *upd_keys = keys;
#include "radio.h"
/* the heap: what the console's update holds, and whether the planner in a
 * block was still live (not marked done) when the block went back */
static int heap_out, heap_short, freed_live;
void vPortFree(void *p);
void vPortFree(void *p)
{
    if (p) {
        heap_out--;
        if (sbx_upd_state_in(p) >= 0)   /* the planner sits at the block's head */
            freed_live++;
    }
    free(p);
}
int same_text(const char *a, const char *b)
{
    return host_same(a, b);
}
/* FreeRTOS for the console's task: run at once, here */
typedef void *TaskHandle_t;
typedef uint32_t StackType_t;
#define HEAP_TASK(words) ((size_t)(words) * 4 + 512)
#define tskIDLE_PRIORITY 0
#define pdPASS 1
#define portTASK_USES_FLOATING_POINT()     /* the FPU is always there on the PC */
static int task_short;                  /* no room for the update's task */
static int heap_room(size_t n)
{
    return !task_short;
}
static int tasks_made;
int xTaskCreate(void (*fn)(void *), const char *name, uint32_t words, void *arg, int prio, TaskHandle_t *t)
{
    tasks_made++;
    fn(arg);
    return pdPASS;
}
void vTaskDelete(void *t)
{
}
void vTaskDelay(uint32_t ticks)
{
    CHECK(!sched_held);                 /* FreeRTOS's assert: the crash screen, not off */
    paused++;
    host_rtos_ticks += ticks;           /* a wait takes its time: upd_net.c's pause ends */
}
static int fed;                         /* the watchdog fed while the console waits */
#define WATCHDOG_H
void watchdog_feed(void)
{
    fed++;
}
volatile int radio_vd_mv = 7400;
struct radio_tx_state radio_tx;
static int card_work, worked, keyed;    /* tx_guard_card_work: now, times said; tx_guard_keyed_now */
#define TX_GUARD_H
__attribute__((weak)) void tx_guard_card_work(int on)   /* (test_upd_run's own) */
{
    card_work = on;
    worked += on != 0;
}
__attribute__((weak)) int tx_guard_keyed_now(void)
{
    return keyed;
}
void *page_mem_take(size_t n, const char *what)
{
    void *p;

    (void)what;
    if (heap_short)                     /* the heap has not the room: refused, as page_mem.c does */
        return 0;
    if ((p = malloc(n)))
        heap_out++;
    return p;
}
#include "../app/update_cmd.c"

static void test_console(void)
{
    char *argv[3];
    char a0[16];

    power_on();
    no_faults();
    /* a session somebody else has open (the page): refused, left as it is */
    upd_radio_init(1);
    argv[0] = a0;
    format(a0, sizeof a0, "check");
    host_text_clear();
    CHECK_EQ(cmd_update(1, argv), CMD_OK);
    CHECK(host_text_has("has a release open"));
    host_text_clear();
    CHECK_EQ(cmd_update(0, argv), CMD_OK);
    CHECK(host_text_has("the remote task's stack: 2440 bytes never used"));
    CHECK_EQ(upd_in_use(), 1);
    CHECK(work == 0);
    upd_end();
    memcpy(base, image, image_size);
    {   /* a release copied to \SHACKBOX\UPDATE\IN */
        char p[UPD_PATH + 16];

        for (int i = 0; i < r2.n; i++) {
            format(p, sizeof p, "SHACKBOX/UPDATE/IN/%s", paths[i]);
            CHECK_EQ(put_file(p, r2.data[i], r2.size[i]), 0);
        }
        CHECK_EQ(put_file("SHACKBOX/UPDATE/IN/MANIFEST.TXT", r2.mf, r2.mf_len), 0);
    }
    tasks_made = worked = 0;
    argv[0] = a0;
    format(a0, sizeof a0, "check");
    host_text_clear();
    cmd_update(1, argv);
    CHECK(host_text_has("update check: 0"));
    format(a0, sizeof a0, "install");
    cmd_update(1, argv);
    CHECK(host_text_has("update install: 0"));
    CHECK(host_text_has("restart the radio"));
    CHECK_EQ(worked, 1);                /* install, not check: no key-up while it ran */
    CHECK_EQ(card_work, 0);             /* and again after it */
    CHECK_EQ(which_set(&r1, &r2), 2);
    CHECK(installed_is(&r2));
    CHECK(fsck());
    format(a0, sizeof a0, "rollback");
    host_text_clear();
    cmd_update(1, argv);
    CHECK(host_text_has("update rollback: 0"));
    CHECK_EQ(worked, 2);
    CHECK_EQ(card_work, 0);
    CHECK_EQ(which_set(&r1, &r2), 1);
    format(a0, sizeof a0, "status");
    host_text_clear();
    cmd_update(1, argv);
    CHECK(host_text_has("update:"));
    format(a0, sizeof a0, "nonsense");
    CHECK_EQ(cmd_update(1, argv), CMD_USAGE);
    CHECK_EQ(tasks_made, 3);            /* check, install, rollback: each in the task */
    /* every session gave its memory back, the planner marked done first */
    CHECK(work == 0);
    CHECK_EQ(heap_out, 0);
    CHECK_EQ(freed_live, 0);

    /* no room for the task alone, or RF on: refused, and key-ups go on */
    for (int how = 0; how < 3; how++) {
        task_short = how == 0;
        radio_tx.on = how == 1;
        keyed = how == 2;
        worked = 0;
        host_text_clear();
        format(a0, sizeof a0, "rollback");
        CHECK_EQ(cmd_update(1, argv), CMD_OK);
        CHECK(host_text_has(how ? "update rollback: -7" : "no room in the heap for the update's task"));
        CHECK_EQ(worked, 1);
        CHECK_EQ(card_work, 0);
        CHECK_EQ(tasks_made, 3);
        CHECK(work == 0);
        CHECK_EQ(heap_out, 0);
        task_short = radio_tx.on = keyed = 0;
    }

    /* no room in the heap: refused with a note, no task, no planner, the
     * card untouched; with room again it works */
    {
        uint8_t *before = malloc(image_size);

        memcpy(before, image, image_size);
        heap_short = 1;
        host_text_clear();
        format(a0, sizeof a0, "check");
        CHECK_EQ(cmd_update(1, argv), CMD_OK);
        CHECK(host_text_has("no room in the heap for the update"));
        CHECK(!host_text_has("update check:"));
        CHECK_EQ(tasks_made, 3);
        CHECK(work == 0);
        CHECK_EQ(heap_out, 0);
        CHECK(u.plan == 0);              /* no planner made */
        CHECK(!memcmp(before, image, image_size));
        heap_short = 0;
        host_text_clear();
        CHECK_EQ(cmd_update(1, argv), CMD_OK);
        CHECK(host_text_has("update check: 0"));
        CHECK_EQ(tasks_made, 4);
        CHECK(work != 0);                /* a release on offer: kept for the next step */
        CHECK_EQ(heap_out, 1);
        format(a0, sizeof a0, "nonsense");
        CHECK_EQ(cmd_update(1, argv), CMD_USAGE);
        CHECK(work != 0);                /* still on offer */
        free(before);
    }
    /* the planner ended with the session: its old memory is refused */
    {
        uint8_t *plan = (uint8_t *)u.plan;

        CHECK(plan == work);
        CHECK(sbx_upd_state_in(plan) >= 0);
        upd_end();
        CHECK(sbx_upd_state_in(plan) < 0);
        CHECK(u.plan == 0);
        CHECK_EQ(upd_check(0), UPD_E_ARG);
        vPortFree(work);
        work = 0;
        CHECK_EQ(heap_out, 0);
        CHECK_EQ(freed_live, 0);
    }
    memcpy(image, base, image_size);
    power_on();
}

static void run_volume(const char *file, const char *mkfs, int kbytes, int full)
{
    if (!make_image(file, mkfs, kbytes)) {
        CHECK(!"mkfs.vfat made an image");
        return;
    }
    fresh_card();
    CHECK(fsck());
    memcpy(base, image, image_size);
    {
        uint8_t *clean = malloc(image_size);

        memcpy(clean, image, image_size);
        test_names();
        memcpy(image, clean, image_size);
        test_clean();
        memcpy(image, clean, image_size);
        test_verify_card();
        memcpy(image, clean, image_size);
        test_model();
        memcpy(image, clean, image_size);
        test_trial();
        memcpy(image, clean, image_size);
        test_refusals();
        memcpy(image, clean, image_size);
        test_failed_downloads();
        memcpy(image, clean, image_size);
        test_get();
        test_net();
        memcpy(image, clean, image_size);
        test_console();
        memcpy(image, clean, image_size);
        test_cuts(0);
        memcpy(image, clean, image_size);
        test_full_folder();
        if (full) {
            memcpy(image, clean, image_size);
            test_cuts(1);
            memcpy(image, clean, image_size);
            test_rollback_cuts();
            memcpy(image, clean, image_size);
            test_recovery_cuts();
        }
        memcpy(image, clean, image_size);
        power_on();
        test_sweep();                   /* last: it leaves the card as it likes */
        free(clean);
    }
}

int main(int argc, char **argv)
{
    static const uint32_t s1[FILES] = { 41000, 20500, 9000 }, s2[FILES] = { 43777, 19000, 9512, 5000 },
                          s3[FILES] = { 47000, 21000, 9600, 5100 };
    char pub[100];
    FILE *fp;

#ifdef UPD_NO_LIB
    printf("test_update: NOT RUN: no PC build of shackbox-modes (cargo build --release -p shackbox-ffi; "
           "SBX_MODES_HOST_LIB), 0 checks, 0 failed\n");
    return 0;
#endif
    if (getenv("UPD_TOOLS"))
        tools = getenv("UPD_TOOLS");
    {   /* the TEST key the radio trusts (and the second one in the list) */
        char cmd[200];

        format(cmd, sizeof cmd, "python3 %s/upd_testsign.py pub test > pub.txt", tools);
        if (system(cmd) || !(fp = fopen("pub.txt", "r")) || !fgets(pub, sizeof pub, fp)) {
            printf("test_update: tools/upd_testsign.py did not run, 1 checks, 1 failed\n");
            return 1;
        }
        fclose(fp);
        for (int i = 0; i < 32; i++) {
            unsigned b;

            sscanf(pub + 2 * i, "%2x", &b);
            keys[i] = (uint8_t)b;
        }
        memset(keys + 32, 0x42, 32);    /* another key in the list: not used to sign */
        nkeys = 2;
    }
    make_rel(&r1, 3, 1, "test", "beta", 0, s1);
    make_rel(&r2, 4, 2, "test", "beta", 1, s2);
    make_rel(&r3, 4, 3, "test", "beta", 1, s3);
    run_volume("upd16.img", "mkfs.vfat -C -F 16 -s 1", 8192, 1);
    run_volume("upd32.img", "mkfs.vfat -C -F 32 -s 1", 34000, argc > 1 || 1);
    return check_done("test_update");
}
