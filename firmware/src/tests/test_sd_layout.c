/* sd_paths.c on card images in RAM, FAT16 and FAT32: at start \SHACKBOX
 * and its folders are made where missing, a second start writes nothing;
 * a kind's file is read from its new folder first, then its old place;
 * new files go to the new folder, or (no \SHACKBOX) to the old one, made
 * as before; both folders listed. A full card, a card that fails every
 * write, one that times out and a read-only card: the start returns at
 * once after the first failure with one W line, the folders not made
 * stay in the old places, and a card already set up needs no write.
 *
 * Phase 2 (sd_move.c): the files you edit copied once into
 * \SHACKBOX\CONFIG, the old ones renamed *.OLD; a power cut at every write
 * of the move leaves each file whole where it is read from, and the next
 * start finishes it; a full card, a failing one, a file too big or no
 * memory: the file stays in \IC-705 and is used there, one W line. */
#include <stdio.h>
#include <stdlib.h>
#include <stdarg.h>
#include "rtos.h"
#include "../fs/fat.c"
#include "../fs/sd_paths.c"
#include "../fs/sd_move.c"

#define D 0x5B87

static uint8_t *image, *snap;
static long image_size;
static int cut_at, cut_done;            /* the image copied to snap[] after write cut_at */
static uint8_t zeros[64 * 512] __attribute__((aligned(4)));
static uint8_t data[64 * 1024] __attribute__((aligned(4)));

/* ---- the card: host.c's, with writes that can fail (each one, or all
 * after the first @fail_after), and counted */
enum { W_OK, W_FAIL, W_TIMEOUT, W_PROTECT };
static int write_mode, writes, failed_writes;

int sd_read(uint32_t sector, uint32_t count, void *buffer)
{
    if (!image || (long)(sector + count) * 512 > image_size)
        return E_CARD;
    memcpy(buffer, image + sector * 512, count * 512);
    return 0;
}

int sd_write(uint32_t sector, uint32_t count, const void *buffer)
{
    if (!image || (long)(sector + count) * 512 > image_size)
        return E_CARD;
    writes++;
    if (write_mode != W_OK) {
        failed_writes++;
        return write_mode == W_TIMEOUT ? E_TIMEOUT : write_mode == W_PROTECT ? E_UNUSABLE : E_CARD;
    }
    memcpy(image + sector * 512, buffer, count * 512);
    if (cut_at && writes == cut_at) {
        snap = realloc(snap, image_size);
        memcpy(snap, image, image_size);
        cut_done = 1;
    }
    return 0;
}

/* ---- the log: W lines counted, the last kept */
static int warn_lines;
static char last_warn[LOG_LINE_MAX];

void log_write(enum log_level level, const char *tag, const char *fmt, ...)
{
    va_list ap;

    if (level != LOG_WARN)
        return;
    warn_lines++;
    va_start(ap, fmt);
    vsnprintf(last_warn, sizeof last_warn, fmt, ap);
    va_end(ap);
}

static int has(const char *s)
{
    for (const char *p = last_warn; *p; p++) {
        int i = 0;

        while (s[i] && p[i] == s[i])
            i++;
        if (!s[i])
            return 1;
    }
    return 0;
}

/* a fresh card with \IC-705 on it, as card_open leaves it */
static void make_card(int fat32)
{
    uint32_t size;
    FILE *fp;

    image_size = fat32 ? 66000 << 10 : 16 << 20;
    image = realloc(image, image_size);
    if (system(fat32 ? "rm -f sdl.img; mkfs.vfat -C -F 32 -s 1 sdl.img 66000 >/dev/null" :
                       "rm -f sdl.img; mkfs.vfat -C -F 16 sdl.img 16384 >/dev/null") ||
        !(fp = fopen("sdl.img", "rb"))) {
        CHECK(!"mkfs.vfat made an image");
        exit(1);
    }
    CHECK_EQ(fread(image, 1, image_size, fp), image_size);
    fclose(fp);
    write_mode = W_OK;
    cache_valid = 0;
    CHECK_EQ(fat_mount(), 0);
    CHECK_EQ(fat_mkdir(0, SDP_OLD_HOME, D, 0, &ic705_dir), 0);
    CHECK_EQ(fat_find_in(0, SDP_OLD_HOME, 1, &ic705_dir, &size), 0);
    warn_lines = 0;
    last_warn[0] = 0;
    ready = 0;                          /* a new start: sdp_start not run yet */
    for (int f = 0; f < SDF_FILES; f++)
        file_new[f] = 0;
}

/* the image back to its file, then fsck.fat on it: 1 if clean */
static int fsck(void)
{
    FILE *fp = fopen("sdl.img", "wb");

    fwrite(image, 1, image_size, fp);
    fclose(fp);
    return system("fsck.fat -n sdl.img >fsck.out 2>&1 || { cat fsck.out; exit 1; }") == 0;
}

/* folder @a\@b (@b 0: just @a) in the root: its cluster, 0 if none */
static uint32_t folder(const char *a, const char *b, const char *c)
{
    uint32_t d, s;

    if (fat_find_in(0, a, 1, &d, &s) || (b && fat_find_in(d, b, 1, &d, &s)) ||
        (c && fat_find_in(d, c, 1, &d, &s)))
        return 0;
    return d;
}

/* @n bytes of @seed in file @name in @dir */
static void put(uint32_t dir, const char *name, uint32_t n, int seed)
{
    for (uint32_t i = 0; i < n; i++)
        data[i] = (uint8_t)(i * 3 + seed);
    CHECK_EQ(fat_write(dir, name, data, n, D, 0), 0);
}

/* the folder at path @p ("\SHACKBOX\LOGS\DMM") on the card: its
 * cluster, 0 if it is not there */
static uint32_t path_dir(const char *p)
{
    char part[13];
    uint32_t d = 0, s;

    while (*p == '\\')
        p++;
    while (*p) {
        int n = 0;

        for (; *p && *p != '\\'; p++)
            if (n < 12)
                part[n++] = *p;
        part[n] = 0;
        if (fat_find_in(d, part, 1, &d, &s))
            return 0;
        while (*p == '\\')
            p++;
    }
    return d;
}

/* every folder sdp_start makes (sdp_folder_path) there */
static void all_folders(void)
{
    char t[40];

    CHECK(sdp_folders() > SDP_KINDS + 3);
    for (int i = 0; i < sdp_folders(); i++) {
        sdp_folder_path(i, t, sizeof t);
        if (!path_dir(t))
            printf("not made: %s\n", t);
        CHECK(path_dir(t) != 0);
    }
}

/* every folder of the new tree there, sdp_ready says so */
static void all_made(void)
{
    static const char *const top[] = {
        SDP_D_MAPS, SDP_D_SPLASH, SDP_D_SSTV, SDP_D_RECORD, SDP_D_PICTURE, SDP_D_NAVTEX, SDP_D_BBS,
        SDP_D_ACARS, SDP_D_POCSAG, SDP_D_AIS, SDP_D_CONFIG, SDP_D_LOGS, SDP_D_THEMES, SDP_D_WINLINK, SDP_D_MORSE,
    };
    static const char *const logs[] = { SDP_D_DMM, SDP_D_POTA, SDP_D_FOX, SDP_D_TRACK, SDP_D_BOOK,
                                        SDP_D_IMPORT };

    for (unsigned i = 0; i < sizeof top / sizeof top[0]; i++)
        CHECK(folder(SDP_NEW_HOME, top[i], 0) != 0);
    for (unsigned i = 0; i < sizeof logs / sizeof logs[0]; i++)
        CHECK(folder(SDP_NEW_HOME, SDP_D_LOGS, logs[i]) != 0);
    for (int k = 0; k < SDP_KINDS; k++)
        CHECK_EQ(sdp_ready(k), 1);
    all_folders();
    CHECK(folder(SDP_OLD_HOME, SDP_APPS_DIR, 0) != 0);
    CHECK(folder(SDP_OLD_HOME, SDP_SAT_DIR, 0) != 0);
    CHECK(folder(SDP_NEW_HOME, SDP_D_XARA, 0) != 0);
}

static void start(int fat32)
{
    uint8_t *copy;

    make_card(fat32);
    CHECK_EQ(sdp_start(), 0);
    all_made();
    CHECK_EQ(warn_lines, 0);
    CHECK(fsck());
    /* the next start: all there, nothing written */
    copy = malloc(image_size);
    memcpy(copy, image, image_size);
    writes = 0;
    CHECK_EQ(sdp_start(), 0);
    CHECK_EQ(writes, 0);
    CHECK(!memcmp(copy, image, image_size));
    free(copy);
    all_made();
    /* no card: nothing tried, nothing ready, nothing said (card_open did) */
    {
        uint32_t keep = ic705_dir, d, c, s;

        ic705_dir = 0;
        writes = 0;
        CHECK_EQ(sdp_start(), E_NOCARD);
        CHECK_EQ(writes, 0);
        CHECK_EQ(sdp_ready(SDP_SSTV), 0);
        CHECK_EQ(warn_lines, 0);
        CHECK_EQ(sdp_find(SDP_MAPS, WMAP_FILE, &d, &c, &s), E_NOCARD);
        CHECK_EQ(sdp_write_dir(SDP_SSTV, D, 0, &d), E_NOCARD);
        CHECK_EQ(sdp_each(SDP_SSTV, 0, 0), E_NOCARD);
        ic705_dir = keep;
    }
    CHECK_EQ(sdp_ready(-1), 0);
    CHECK_EQ(sdp_ready(SDP_KINDS), 0);
}

/* reads: the new folder first, then the old place */
static void reads(int fat32)
{
    uint32_t d, c, s, old_sstv, maps;

    make_card(fat32);
    /* an older card: WORLD.MAP and SPLASH.BMP in \IC-705, a picture in \IC-705\SSTV */
    put(ic705_dir, WMAP_FILE, 1000, 1);
    put(ic705_dir, SPLASH_NAME, 600, 2);
    CHECK_EQ(fat_mkdir(ic705_dir, SSTV_DIR, D, 0, &old_sstv), 0);
    put(old_sstv, "SSTV0001.BMP", 700, 3);
    /* before the start (or with no \SHACKBOX): the old places */
    CHECK_EQ(sdp_find(SDP_MAPS, WMAP_FILE, &d, &c, &s), 0);
    CHECK_EQ(d, ic705_dir);
    CHECK_EQ(s, 1000);
    CHECK_EQ(sdp_find(SDP_SSTV, "SSTV0001.BMP", &d, &c, &s), 0);
    CHECK_EQ(d, old_sstv);
    CHECK_EQ(sdp_start(), 0);
    /* after: the old files still found where they are, nothing moved */
    CHECK_EQ(sdp_find(SDP_MAPS, WMAP_FILE, &d, &c, &s), 0);
    CHECK_EQ(d, ic705_dir);
    CHECK_EQ(sdp_find(SDP_SPLASH, SPLASH_NAME, &d, &c, &s), 0);
    CHECK_EQ(d, ic705_dir);
    CHECK_EQ(s, 600);
    CHECK_EQ(sdp_find(SDP_SSTV, "SSTV0001.BMP", &d, &c, &s), 0);
    CHECK_EQ(d, old_sstv);
    CHECK_EQ(fat_find_in(ic705_dir, WMAP_FILE, 0, &c, &s), 0);
    /* one in the new folder wins */
    maps = folder(SDP_NEW_HOME, SDP_D_MAPS, 0);
    put(maps, WMAP_FILE, 2000, 4);
    CHECK_EQ(sdp_find(SDP_MAPS, WMAP_FILE, &d, &c, &s), 0);
    CHECK_EQ(d, maps);
    CHECK_EQ(s, 2000);
    /* none anywhere */
    CHECK_EQ(sdp_find(SDP_SSTV, "SSTV0002.BMP", &d, &c, &s), E_NOFILE);
    CHECK_EQ(sdp_find(SDP_SPLASH, "X.BMP", &d, &c, &s), E_NOFILE);
    CHECK_EQ(sdp_find(SDP_KINDS, WMAP_FILE, &d, &c, &s), E_UNUSABLE);
    CHECK(fsck());
}

static char seen[8][13];
static int n_seen;

static void each(const char *name, uint32_t size, int is_dir, void *ctx)
{
    if (!is_dir && n_seen < 8)
        format(seen[n_seen++], 13, "%s", name);
}

/* writes: to the new folder once it is there, else the old one, made as before */
static void writes_go_new(int fat32)
{
    uint32_t d, old_rec, c, s;
    char t[40];

    make_card(fat32);
    /* no \SHACKBOX yet (its start failed, or not run): \IC-705\REC made, as before */
    CHECK_EQ(sdp_write_dir(SDP_RECORD, D, 0, &d), 0);
    CHECK_EQ(fat_find_in(ic705_dir, REC_DIR, 1, &old_rec, &s), 0);
    CHECK_EQ(d, old_rec);
    put(old_rec, "REC00001.WAV", 100, 5);
    CHECK_EQ(sdp_write_dir(SDP_MAPS, D, 0, &d), 0);               /* \IC-705 itself */
    CHECK_EQ(d, ic705_dir);
    sdp_path(SDP_RECORD, SDP_AT_WRITE, t, sizeof t);
    CHECK_STR(t, "\\IC-705\\REC");
    CHECK_EQ(sdp_start(), 0);
    sdp_path(SDP_RECORD, SDP_AT_WRITE, t, sizeof t);
    CHECK_STR(t, "\\SHACKBOX\\RECORD");
    CHECK_EQ(sdp_write_dir(SDP_RECORD, D, 0, &d), 0);
    CHECK_EQ(d, folder(SDP_NEW_HOME, SDP_D_RECORD, 0));
    put(d, "REC00002.WAV", 100, 6);
    CHECK_EQ(sdp_write_dir(SDP_NAVTEX, D, 0, &d), 0);
    CHECK_EQ(d, folder(SDP_NEW_HOME, SDP_D_NAVTEX, 0));
    CHECK_EQ(fat_find_in(ic705_dir, NAVTEX_DIR, 1, &c, &s), E_NOFILE);    /* the old one not made */
    /* both listed, the new folder first */
    n_seen = 0;
    CHECK_EQ(sdp_each(SDP_RECORD, each, 0), 0);
    CHECK_EQ(n_seen, 2);
    CHECK_STR(seen[0], "REC00002.WAV");
    CHECK_STR(seen[1], "REC00001.WAV");
    CHECK_EQ(sdp_find(SDP_RECORD, "REC00001.WAV", &d, &c, &s), 0);
    CHECK_EQ(d, old_rec);
    /* a new folder empty, no old one: listed, nothing in it */
    n_seen = 0;
    CHECK_EQ(sdp_each(SDP_SSTV, each, 0), 0);
    CHECK_EQ(n_seen, 0);
    CHECK(fsck());
    /* the paths for the screen */
    sdp_path(SDP_BBS, SDP_AT_NEW, t, sizeof t);
    CHECK_STR(t, "\\SHACKBOX\\BBS");
    sdp_path(SDP_PICTURE, SDP_AT_OLD, t, sizeof t);
    CHECK_STR(t, "\\IC-705\\PICTURE");
    sdp_path(SDP_MAPS, SDP_AT_OLD, t, sizeof t);
    CHECK_STR(t, "\\IC-705");
    sdp_path(SDP_SSTV, SDP_AT_WRITE, t, sizeof t);
    CHECK_STR(t, "\\SHACKBOX\\SSTV");
    sdp_path(99, SDP_AT_NEW, t, sizeof t);
    CHECK_STR(t, "?");
    /* the logs' folders: in \SHACKBOX\LOGS, their old ones in \IC-705 */
    sdp_path(SDP_DMM, SDP_AT_NEW, t, sizeof t);
    CHECK_STR(t, "\\SHACKBOX\\LOGS\\DMM");
    sdp_path(SDP_POTA, SDP_AT_OLD, t, sizeof t);
    CHECK_STR(t, "\\IC-705\\POTA");
    sdp_path(SDP_FOX, SDP_AT_WRITE, t, sizeof t);
    CHECK_STR(t, "\\SHACKBOX\\LOGS\\FOX");
    sdp_path(SDP_CONFIG, SDP_AT_OLD, t, sizeof t);
    CHECK_STR(t, "\\IC-705");
    CHECK_EQ(sdp_write_dir(SDP_FOX, D, 0, &d), 0);
    CHECK_EQ(d, folder(SDP_NEW_HOME, SDP_D_LOGS, SDP_D_FOX));
    CHECK_EQ(fat_find_in(ic705_dir, FOX_DIR, 1, &c, &s), E_NOFILE);
    /* an older card's \IC-705\DMM still read */
    {
        uint32_t old_dmm;

        CHECK_EQ(fat_mkdir(ic705_dir, DMM_DIR, D, 0, &old_dmm), 0);
        put(old_dmm, "D261216.CSV", 50, 8);
        CHECK_EQ(sdp_find(SDP_DMM, "D261216.CSV", &d, &c, &s), 0);
        CHECK_EQ(d, old_dmm);
    }
    CHECK(fsck());
}

/* no \SHACKBOX: the logs' folders made in \IC-705 as before */
static void logs_old(void)
{
    uint32_t d, old, s;

    make_card(1);
    CHECK_EQ(sdp_write_dir(SDP_POTA, D, 0, &d), 0);
    CHECK_EQ(fat_find_in(ic705_dir, POTA_DIR, 1, &old, &s), 0);
    CHECK_EQ(d, old);
    CHECK_EQ(sdp_write_dir(SDP_LOGS, D, 0, &d), 0);
    CHECK_EQ(d, ic705_dir);
}

/* ---- phase 2: the files moved into CONFIG */

static uint8_t got[400 * 1024] __attribute__((aligned(4)));

/* file @name of @dir into got[]: its size; -1 if none, -2 not read */
static long get(uint32_t dir, const char *name)
{
    uint32_t c, s;

    if (fat_find_in(dir, name, 0, &c, &s))
        return -1;
    if (s && fat_load(c, s, got, sizeof got))
        return -2;
    return (long)s;
}

/* 1 if file @name of @dir is @n bytes of @seed, as put() writes them */
static int same(uint32_t dir, const char *name, uint32_t n, int seed)
{
    if (get(dir, name) != (long)n)
        return 0;
    for (uint32_t i = 0; i < n; i++)
        if (got[i] != (uint8_t)(i * 3 + seed))
            return 0;
    return 1;
}

/* the radio started again: fat.c's state and sd_paths.c's as at power-on */
static void restart(void)
{
    cache_valid = 0;
    hint = 2;                           /* fat.c's free-cluster search starts over, as at a power-on */
    CHECK_EQ(fat_mount(), 0);
    ready = 0;
    for (int f = 0; f < SDF_FILES; f++)
        file_new[f] = 0;
    warn_lines = 0;
    last_warn[0] = 0;
}

static void moves(int fat32)
{
    uint32_t d, cfg, logs;
    char t[48];

    make_card(fat32);
    put(ic705_dir, MEM_FILE, 2000, 11);
    put(ic705_dir, CALL_LOG_FILE, 5000, 12);
    put(ic705_dir, DTMF_FILE, 0, 13);
    put(ic705_dir, CHIRP_FILE, 60000, 14);
    put(ic705_dir, SCAN_LOG, 700, 15);
    put(ic705_dir, IDS_FILE, 100, 16);  /* not one to move */
    put(ic705_dir, SDP_SETTINGS, 300, 17);
    /* before the start, or with no \SHACKBOX: \IC-705, nothing moved */
    CHECK_EQ(sdp_file_dir(SDF_MEMORY, &d), 0);
    CHECK_EQ(d, ic705_dir);
    CHECK_EQ(sdp_file_dir(SDF_HOME, &d), 0);
    CHECK_EQ(d, ic705_dir);
    CHECK_EQ(sdp_file_dir(SDF_SCANLOG, &d), 0);
    CHECK_EQ(d, ic705_dir);
    sdp_file_path(SDF_MEMORY, t, sizeof t);
    CHECK_STR(t, "\\IC-705\\MEMORY.CSV");
    writes = 0;
    CHECK_EQ(sdp_move(), 0);
    CHECK_EQ(writes, 0);
    CHECK(same(ic705_dir, MEM_FILE, 2000, 11));

    CHECK_EQ(sdp_start(), 0);
    CHECK_EQ(sdp_move(), 0);
    CHECK_EQ(warn_lines, 0);
    CHECK_EQ(host_heap_blocks, 0);      /* the copy's block given back */
    cfg = folder(SDP_NEW_HOME, SDP_D_CONFIG, 0);
    logs = folder(SDP_NEW_HOME, SDP_D_LOGS, 0);
    CHECK(cfg && logs);
    CHECK(same(cfg, MEM_FILE, 2000, 11));
    CHECK(same(cfg, CALL_LOG_FILE, 5000, 12));
    CHECK(same(cfg, DTMF_FILE, 0, 13));
    CHECK(same(cfg, CHIRP_FILE, 60000, 14));
    CHECK(same(ic705_dir, "MEMORY.OLD", 2000, 11));
    CHECK(same(ic705_dir, "CALLLOG.OLD", 5000, 12));
    CHECK(same(ic705_dir, "DTMF.OLD", 0, 13));
    CHECK(same(ic705_dir, "CHIRP.OLD", 60000, 14));
    CHECK_EQ(get(ic705_dir, MEM_FILE), -1);
    CHECK_EQ(get(ic705_dir, CALL_LOG_FILE), -1);
    CHECK_EQ(get(ic705_dir, CHIRP_FILE), -1);
    CHECK_EQ(get(cfg, SDP_MOVE_TMP), -1);
    CHECK_EQ(get(cfg, "MEMORY.OLD"), -1);
    /* not moved: the log (it starts afresh in LOGS), the others */
    CHECK(same(ic705_dir, SCAN_LOG, 700, 15));
    CHECK_EQ(get(logs, SCAN_LOG), -1);
    CHECK(same(ic705_dir, IDS_FILE, 100, 16));
    CHECK(same(ic705_dir, SDP_SETTINGS, 300, 17));
    for (int f = 0; f < SDF_FILES; f++) {
        CHECK_EQ(sdp_file_dir(f, &d), 0);
        CHECK_EQ(d, sdp_file_kind(f) == SDP_CONFIG ? cfg : logs);
    }
    sdp_file_path(SDF_MEMORY, t, sizeof t);
    CHECK_STR(t, "\\SHACKBOX\\CONFIG\\MEMORY.CSV");
    sdp_file_path(SDF_SCANLOG, t, sizeof t);
    CHECK_STR(t, "\\SHACKBOX\\LOGS\\SCANLOG.CSV");
    CHECK(fsck());

    /* the next start: nothing to move, nothing written */
    restart();
    writes = 0;
    CHECK_EQ(sdp_start(), 0);
    CHECK_EQ(sdp_move(), 0);
    CHECK_EQ(writes, 0);
    CHECK_EQ(warn_lines, 0);
    sdp_file_path(SDF_CALLLOG, t, sizeof t);
    CHECK_STR(t, "\\SHACKBOX\\CONFIG\\CALLLOG.BIN");

    /* a file put in \IC-705 after the move (by hand, an older tool): it is
     * the one used, as before; CONFIG's, different, kept as MEMORY.OLD */
    put(ic705_dir, MEM_FILE, 3000, 18);
    restart();
    CHECK_EQ(sdp_start(), 0);
    CHECK_EQ(sdp_move(), 0);
    CHECK_EQ(warn_lines, 1);
    CHECK(has("kept there as MEMORY.OLD"));
    CHECK(same(cfg, MEM_FILE, 3000, 18));
    CHECK(same(cfg, "MEMORY.OLD", 2000, 11));
    CHECK(same(ic705_dir, "MEMORY.OLD", 3000, 18));
    CHECK_EQ(get(ic705_dir, MEM_FILE), -1);
    /* the same bytes as CONFIG's (a cut before the old one was renamed):
     * nothing kept, nothing said */
    put(ic705_dir, CALL_LOG_FILE, 5000, 12);
    restart();
    CHECK_EQ(sdp_start(), 0);
    CHECK_EQ(sdp_move(), 0);
    CHECK_EQ(warn_lines, 0);
    CHECK(same(cfg, CALL_LOG_FILE, 5000, 12));
    CHECK_EQ(get(cfg, "CALLLOG.OLD"), -1);
    CHECK(same(ic705_dir, "CALLLOG.OLD", 5000, 12));
    CHECK_EQ(host_heap_blocks, 0);
    CHECK(fsck());

    /* Fix 2026-12-23: DVDIR.BIN (DV GW SETUP's LIST) put over USB or
     * Wi-Fi lands in \IC-705 and must reach CONFIG like REFLECT.CSV, or
     * the LIST page never sees it without a card reader */
    CHECK_EQ(sdp_file_moved(SDF_DVDIR), 1);
    CHECK_EQ(sdp_file_moved(SDF_STATIONS), 1);  /* the same: your own list, read only */
    put(ic705_dir, DVDIR_FILE, 3000, 31);
    restart();
    CHECK_EQ(sdp_start(), 0);
    CHECK_EQ(sdp_move(), 0);
    CHECK(same(cfg, DVDIR_FILE, 3000, 31));
    CHECK_EQ(get(ic705_dir, DVDIR_FILE), -1);
    CHECK_EQ(host_heap_blocks, 0);
    CHECK(fsck());

    /* no such file, no card */
    CHECK_STR(sdp_file_name(-1), "?");
    CHECK_STR(sdp_file_name(SDF_FILES), "?");
    CHECK_STR(sdp_file_name(SDF_RPT), RPT_FILE);
    CHECK_EQ(sdp_file_dir(SDF_FILES, &d), E_UNUSABLE);
    CHECK_EQ(sdp_file_moved(SDF_SCANLOG), 0);
    CHECK_EQ(sdp_file_moved(SDF_LAYOUT), 1);
    CHECK_EQ(sdp_file_kind(-1), -1);
    sdp_file_path(99, t, sizeof t);
    CHECK_STR(t, "?");
    {
        uint32_t keep = ic705_dir;

        ic705_dir = 0;
        CHECK_EQ(sdp_move(), E_NOCARD);
        CHECK_EQ(sdp_file_dir(SDF_MEMORY, &d), E_NOCARD);
        ic705_dir = keep;
    }
}

/* a power cut after each write of a move: each file is whole where it is
 * read from (the old one or the new), none is lost, and the next start
 * finishes the move as if there had been no cut */
static void power_cuts(int fat32)
{
    uint32_t d, cfg;
    uint8_t *base;
    int total = 0, bad = 0, cut;

    make_card(fat32);
    CHECK_EQ(sdp_start(), 0);
    cfg = folder(SDP_NEW_HOME, SDP_D_CONFIG, 0);
    put(ic705_dir, MEM_FILE, 2000, 21); /* yours, put there after a move */
    put(cfg, MEM_FILE, 1500, 22);       /* the radio's, different: kept */
    put(ic705_dir, CALL_LOG_FILE, 4000, 23);
    put(ic705_dir, CHIRP_FILE, 9000, 24);
    put(cfg, CHIRP_FILE, 9000, 24);     /* the same bytes: a cut after step 4 */
    put(ic705_dir, HOME_FILE, 700, 25);
    base = malloc(image_size);
    memcpy(base, image, image_size);
    for (cut = 0;; cut++) {
        int ok = 1;

        memcpy(image, base, image_size);
        restart();
        writes = 0, cut_at = cut, cut_done = 0;
        CHECK_EQ(sdp_start(), 0);
        CHECK_EQ(sdp_move(), 0);
        cut_at = 0;
        if (!cut) {
            total = writes;
            CHECK(total >= 15);
            continue;
        }
        if (cut > total)
            break;
        CHECK(cut_done);
        memcpy(image, snap, image_size);        /* the card as the power left it */
        restart();
        /* each file whole where it is read from */
        ok &= !sdp_file_dir(SDF_MEMORY, &d) && (same(d, MEM_FILE, 2000, 21) || same(d, MEM_FILE, 1500, 22));
        ok &= !sdp_file_dir(SDF_CALLLOG, &d) && same(d, CALL_LOG_FILE, 4000, 23);
        ok &= !sdp_file_dir(SDF_CHIRP, &d) && same(d, CHIRP_FILE, 9000, 24);
        ok &= !sdp_file_dir(SDF_HOME, &d) && same(d, HOME_FILE, 700, 25);
        /* neither MEMORY.CSV lost */
        ok &= same(ic705_dir, MEM_FILE, 2000, 21) || same(ic705_dir, "MEMORY.OLD", 2000, 21) ||
              same(cfg, MEM_FILE, 2000, 21);
        ok &= same(cfg, MEM_FILE, 1500, 22) || same(cfg, "MEMORY.OLD", 1500, 22);
        /* the next start finishes it */
        ok &= !sdp_start() && !sdp_move();
        ok &= same(cfg, MEM_FILE, 2000, 21) && same(cfg, "MEMORY.OLD", 1500, 22) &&
              same(ic705_dir, "MEMORY.OLD", 2000, 21) && get(ic705_dir, MEM_FILE) == -1;
        ok &= same(cfg, CALL_LOG_FILE, 4000, 23) && same(ic705_dir, "CALLLOG.OLD", 4000, 23) &&
              get(ic705_dir, CALL_LOG_FILE) == -1;
        ok &= same(cfg, CHIRP_FILE, 9000, 24) && get(cfg, "CHIRP.OLD") == -1 && get(ic705_dir, CHIRP_FILE) == -1;
        ok &= same(cfg, HOME_FILE, 700, 25) && get(ic705_dir, HOME_FILE) == -1;
        ok &= get(cfg, SDP_MOVE_TMP) == -1;
        ok &= !sdp_file_dir(SDF_MEMORY, &d) && d == cfg;
        if (!ok) {
            printf("  the power cut after write %d of %d\n", cut, total);
            bad++;
        }
    }
    CHECK_EQ(bad, 0);
    CHECK(cut > 15);
    free(base);
}

/* every free cluster taken by a stream never ended (a failed add would
 * give them back): exactly the free ones are added */
static void fill(struct fat_stream *st)
{
    uint32_t at = 2, nfree = 0, clusters, cb, per;

    fat_size(&clusters, &cb);
    while (at <= clusters + 1)
        CHECK_EQ(fat_count_free(&at, 4096, &nfree), 0);
    per = sizeof zeros / cb;
    for (; nfree >= per; nfree -= per)
        CHECK_EQ(fat_stream_add(st, zeros, per * cb), 0);
    for (; nfree; nfree--)
        CHECK_EQ(fat_stream_add(st, zeros, cb), 0);
}

/* the card full: nothing moved, the files used in \IC-705; one W line;
 * moved at a start with room */
static void move_full(int fat32)
{
    struct fat_stream st = { 0, 0, 0 };
    uint32_t d, cfg;
    char t[48];

    make_card(fat32);
    put(ic705_dir, MEM_FILE, 2000, 31);
    put(ic705_dir, DTMF_FILE, 300, 32);
    CHECK_EQ(sdp_start(), 0);
    cfg = folder(SDP_NEW_HOME, SDP_D_CONFIG, 0);
    fill(&st);
    warn_lines = 0;
    CHECK_EQ(sdp_move(), E_FULL);
    CHECK_EQ(warn_lines, 1);
    CHECK(has("\\IC-705\\MEMORY.CSV not moved"));
    CHECK(has("stay in \\IC-705"));
    CHECK_EQ(host_heap_blocks, 0);
    CHECK_EQ(sdp_file_dir(SDF_MEMORY, &d), 0);
    CHECK_EQ(d, ic705_dir);
    CHECK(same(d, MEM_FILE, 2000, 31));
    CHECK_EQ(sdp_file_dir(SDF_DTMF, &d), 0);
    CHECK_EQ(d, ic705_dir);
    CHECK_EQ(get(cfg, SDP_MOVE_TMP), -1);
    CHECK_EQ(get(cfg, MEM_FILE), -1);
    sdp_file_path(SDF_MEMORY, t, sizeof t);
    CHECK_STR(t, "\\IC-705\\MEMORY.CSV");
    fat_stream_cancel(&st);
    CHECK(fsck());
    /* room again */
    restart();
    CHECK_EQ(sdp_start(), 0);
    CHECK_EQ(sdp_move(), 0);
    CHECK(same(cfg, MEM_FILE, 2000, 31));
    CHECK(same(cfg, DTMF_FILE, 300, 32));
    CHECK(fsck());
}

/* a card that fails each write, times out, or is write protected: one
 * try, one W line, the files used where they are; nothing hangs */
static void move_failing(int fat32, int mode, int want)
{
    uint32_t d;

    make_card(fat32);
    put(ic705_dir, MEM_FILE, 2000, 41);
    put(ic705_dir, MPAD_FILE, 100, 42);
    CHECK_EQ(sdp_start(), 0);
    write_mode = mode;
    writes = 0;
    warn_lines = 0;
    CHECK_EQ(sdp_move(), want);
    CHECK_EQ(warn_lines, 1);
    CHECK(has("\\IC-705\\MEMORY.CSV not moved"));
    CHECK(writes >= 1 && writes <= 2);
    CHECK_EQ(host_heap_blocks, 0);
    write_mode = W_OK;
    cache_valid = 0;
    CHECK_EQ(sdp_file_dir(SDF_MEMORY, &d), 0);
    CHECK_EQ(d, ic705_dir);
    CHECK(same(d, MEM_FILE, 2000, 41));
    CHECK_EQ(sdp_file_dir(SDF_MPAD, &d), 0);
    CHECK_EQ(d, ic705_dir);
}

/* a file past SDP_MOVE_MAX, or no room in the heap for one: it stays and
 * is used where it is, a W line each; the others are moved */
static void move_too_big(void)
{
    struct fat_stream st = { 0, 0, 0 };
    uint32_t d, cfg;

    make_card(0);
    put(ic705_dir, MEM_FILE, 2000, 51);
    put(ic705_dir, MPAD_FILE, 100, 52);
    for (int i = 0; i < 5; i++)         /* 320 KB */
        CHECK_EQ(fat_stream_add(&st, data, sizeof data), 0);
    CHECK_EQ(fat_stream_end(&st, ic705_dir, CHIRP_FILE, D, 0), 0);
    CHECK_EQ(sdp_start(), 0);
    cfg = folder(SDP_NEW_HOME, SDP_D_CONFIG, 0);
    host_heap_largest = 1000;           /* MEMORY.CSV's 2 KB do not fit, MPAD.CSV's do */
    CHECK_EQ(sdp_move(), 0);
    host_heap_largest = (size_t)-1;
    CHECK_EQ(warn_lines, 2);
    CHECK_EQ(host_heap_blocks, 0);
    CHECK_EQ(sdp_file_dir(SDF_MEMORY, &d), 0);
    CHECK_EQ(d, ic705_dir);
    CHECK(same(d, MEM_FILE, 2000, 51));
    CHECK_EQ(sdp_file_dir(SDF_CHIRP, &d), 0);
    CHECK_EQ(d, ic705_dir);
    CHECK_EQ(get(d, CHIRP_FILE), 5 * (long)sizeof data);
    CHECK(has("\\IC-705\\CHIRP.CSV: 327680 bytes, too big to move"));
    CHECK_EQ(sdp_file_dir(SDF_MPAD, &d), 0);
    CHECK_EQ(d, cfg);
    CHECK(same(d, MPAD_FILE, 100, 52));
    CHECK(fsck());
}

/* the card fills while it makes \SHACKBOX\SPLASH: what was made is used,
 * the rest stays in the old places; one W line; the start goes on */
static void full_card(int fat32)
{
    uint32_t d, home, maps, old_sstv, s, c, at = 2, nfree = 0, clusters, cb, per;
    struct fat_stream st = { 0, 0, 0 };

    make_card(fat32);
    CHECK_EQ(fat_mkdir(ic705_dir, SSTV_DIR, D, 0, &old_sstv), 0);
    CHECK_EQ(fat_mkdir(0, SDP_NEW_HOME, D, 0, &home), 0);
    CHECK_EQ(fat_mkdir(home, SDP_D_MAPS, D, 0, &maps), 0);
    /* every free cluster taken by a stream never ended (a failed add
     * would give them back: exactly the free ones are added) */
    fat_size(&clusters, &cb);
    while (at <= clusters + 1)
        CHECK_EQ(fat_count_free(&at, 4096, &nfree), 0);
    per = sizeof zeros / cb;
    for (; nfree >= per; nfree -= per)
        CHECK_EQ(fat_stream_add(&st, zeros, per * cb), 0);
    for (; nfree; nfree--)
        CHECK_EQ(fat_stream_add(&st, zeros, cb), 0);
    {
        uint32_t c2;

        CHECK_EQ(alloc(0, &c2), E_FULL);    /* full */
    }
    writes = 0;
    CHECK_EQ(sdp_start(), E_FULL);
    CHECK_EQ(warn_lines, 1);
    CHECK(has("\\SHACKBOX\\SPLASH not made"));
    CHECK(has("stay in \\IC-705"));
    CHECK_EQ(sdp_ready(SDP_MAPS), 1);
    CHECK_EQ(sdp_ready(SDP_SPLASH), 0);
    CHECK_EQ(sdp_ready(SDP_BBS), 0);
    CHECK_EQ(writes, 0);                /* nothing written past the failure */
    /* SSTV's new files: the old folder */
    CHECK_EQ(sdp_write_dir(SDP_SSTV, D, 0, &d), 0);
    CHECK_EQ(d, old_sstv);
    CHECK_EQ(sdp_write_dir(SDP_MAPS, D, 0, &d), 0);
    CHECK_EQ(d, maps);
    CHECK_EQ(sdp_find(SDP_SPLASH, SPLASH_NAME, &d, &c, &s), E_NOFILE);
    /* no folder left anywhere: what the card says */
    CHECK_EQ(sdp_write_dir(SDP_RECORD, D, 0, &d), E_FULL);
    fat_stream_cancel(&st);
    CHECK(fsck());
}

/* a card that fails each write (an error, a time-out) or is write
 * protected: one try, one W line, the old places; nothing hangs */
static void failing_card(int fat32, int mode, int want)
{
    uint32_t d, s;

    make_card(fat32);
    write_mode = mode;
    writes = failed_writes = 0;
    CHECK_EQ(sdp_start(), want);
    CHECK_EQ(warn_lines, 1);
    CHECK(has("\\SHACKBOX not made"));
    CHECK(writes >= 1 && writes <= 2);  /* the first write failed; no more tried */
    for (int k = 0; k < SDP_KINDS; k++)
        CHECK_EQ(sdp_ready(k), 0);
    write_mode = W_OK;
    cache_valid = 0;                    /* what fat.c held of the failed write */
    CHECK_EQ(fat_find_in(0, SDP_NEW_HOME, 1, &d, &s), E_NOFILE);
    CHECK_EQ(sdp_write_dir(SDP_MAPS, D, 0, &d), 0);
    CHECK_EQ(d, ic705_dir);
}

/* a read-only card set up before: no write needed, all used */
static void read_only_ready(int fat32)
{
    make_card(fat32);
    CHECK_EQ(sdp_start(), 0);
    write_mode = W_PROTECT;
    writes = 0;
    CHECK_EQ(sdp_start(), 0);
    CHECK_EQ(writes, 0);
    CHECK_EQ(warn_lines, 0);
    all_made();
    write_mode = W_OK;
}

/* a file named SHACKBOX in the root: not a folder, so the old places; it
 * is left as it is, and \IC-705's folders are made all the same */
static void file_in_the_way(void)
{
    uint32_t d, old, s;

    make_card(0);
    put(0, SDP_NEW_HOME, 10, 7);
    CHECK_EQ(sdp_start(), E_UNUSABLE);
    CHECK_EQ(warn_lines, 1);
    CHECK(has("\\SHACKBOX not made: a file has that name (left as it is)"));
    CHECK(same(0, SDP_NEW_HOME, 10, 7));
    CHECK(folder(SDP_OLD_HOME, SDP_APPS_DIR, 0) != 0);
    CHECK(folder(SDP_OLD_HOME, SDP_SAT_DIR, 0) != 0);
    for (int k = 0; k < SDP_KINDS; k++)
        CHECK_EQ(sdp_ready(k), 0);
    CHECK_EQ(sdp_write_dir(SDP_SSTV, D, 0, &d), 0);
    CHECK_EQ(fat_find_in(ic705_dir, SSTV_DIR, 1, &old, &s), 0);
    CHECK_EQ(d, old);
    CHECK(fsck());
}

/* files where \SHACKBOX\LOGS and \IC-705\APPS go: each left as it is,
 * one W line each; what is in LOGS not made, its kinds in the old places;
 * every other folder made. The next start: the same, nothing written. */
static void files_in_the_way(int fat32)
{
    uint32_t home, d, c, s;
    uint8_t *copy;

    make_card(fat32);
    CHECK_EQ(fat_mkdir_n(0, SDP_NEW_HOME, SDP_HOME_ENTRIES, D, 0, &home), 0);
    put(home, SDP_D_LOGS, 100, 3);
    put(ic705_dir, SDP_APPS_DIR, 50, 4);
    CHECK_EQ(sdp_start(), E_UNUSABLE);
    CHECK_EQ(warn_lines, 2);
    CHECK(has("\\IC-705\\APPS not made: a file has that name (left as it is)"));
    CHECK(same(home, SDP_D_LOGS, 100, 3));
    CHECK(same(ic705_dir, SDP_APPS_DIR, 50, 4));
    CHECK_EQ(sdp_ready(SDP_LOGS), 0);
    CHECK_EQ(sdp_ready(SDP_DMM), 0);
    CHECK_EQ(sdp_ready(SDP_POTA), 0);
    CHECK_EQ(sdp_ready(SDP_FOX), 0);
    CHECK_EQ(sdp_ready(SDP_TRACK), 0);
    for (int k = 0; k < SDP_KINDS; k++)
        if (k != SDP_LOGS && k != SDP_DMM && k != SDP_POTA && k != SDP_FOX && k != SDP_TRACK &&
            k != SDP_BOOK && k != SDP_IMPORT)
            CHECK_EQ(sdp_ready(k), 1);
    CHECK(folder(SDP_NEW_HOME, SDP_D_MORSE, 0) != 0);   /* after LOGS in the order: made */
    CHECK(folder(SDP_NEW_HOME, SDP_D_XARA, 0) != 0);
    CHECK(folder(SDP_OLD_HOME, SDP_SAT_DIR, 0) != 0);   /* after APPS: made */
    CHECK_EQ(fat_find_in(ic705_dir, SDP_APPS_DIR, 1, &c, &s), E_NOFILE);
    /* the logs go where they went before \SHACKBOX */
    CHECK_EQ(sdp_write_dir(SDP_POTA, D, 0, &d), 0);
    CHECK_EQ(fat_find_in(ic705_dir, POTA_DIR, 1, &c, &s), 0);
    CHECK_EQ(d, c);
    CHECK(fsck());
    copy = malloc(image_size);
    memcpy(copy, image, image_size);
    writes = warn_lines = 0;
    CHECK_EQ(sdp_start(), E_UNUSABLE);
    CHECK_EQ(writes, 0);
    CHECK_EQ(warn_lines, 2);
    CHECK(!memcmp(copy, image, image_size));
    free(copy);
}

/* each folder made holds SDP_DIR_ENTRIES entries, even where a cluster is
 * 512 bytes (16 entries: fat.c does not grow a folder) */
static void room_in_folders(int fat32)
{
    char name[13];
    uint32_t d;

    make_card(fat32);
    CHECK_EQ(sdp_start(), 0);
    d = path_dir("\\" SDP_NEW_HOME "\\" SDP_D_SSTV);
    CHECK(d != 0);
    for (int i = 0; i < SDP_DIR_ENTRIES - 2; i++) {     /* "." and ".." */
        format(name, sizeof name, "P%04d.BIN", i);
        if (fat_write(d, name, data, 1, D, 0)) {
            printf("room_in_folders(%d): file %d not written\n", fat32, i);
            CHECK(!"every file fits");
            break;
        }
    }
    d = path_dir("\\" SDP_OLD_HOME "\\" SDP_APPS_DIR);
    CHECK(d != 0);
    for (int i = 0; i < 40; i++) {
        format(name, sizeof name, "A%04d.BIN", i);
        CHECK_EQ(fat_write(d, name, data, 1, D, 0), 0);
    }
    CHECK(fsck());
}

/* the card has room for too little of a folder: it is not made at all
 * (no cluster of it kept, the card as it was), one W line, the start
 * goes on with what was made */
static void half_made(int fat32)
{
    struct fat_stream st = { 0, 0, 0 };
    uint32_t home, at = 2, nfree = 0, clusters, cb, per, left;
    uint8_t *copy;

    make_card(fat32);
    CHECK_EQ(fat_mkdir_n(0, SDP_NEW_HOME, SDP_HOME_ENTRIES, D, 0, &home), 0);
    fat_size(&clusters, &cb);
    CHECK(cb / 32 * 2 < SDP_DIR_ENTRIES);       /* a folder made needs 3 clusters at least */
    while (at <= clusters + 1)
        CHECK_EQ(fat_count_free(&at, 4096, &nfree), 0);
    nfree -= 2;                                 /* two clusters left free */
    per = sizeof zeros / cb;
    for (; nfree >= per; nfree -= per)
        CHECK_EQ(fat_stream_add(&st, zeros, per * cb), 0);
    for (; nfree; nfree--)
        CHECK_EQ(fat_stream_add(&st, zeros, cb), 0);
    CHECK_EQ(write_back(), 0);                  /* the stream's FAT on the card first */
    copy = malloc(image_size);
    memcpy(copy, image, image_size);
    writes = 0;
    CHECK_EQ(sdp_start(), E_FULL);
    CHECK_EQ(warn_lines, 1);
    CHECK(has("\\SHACKBOX\\MAPS not made: card full"));
    CHECK_EQ(fat_find_in(home, SDP_D_MAPS, 1, &at, &left), E_NOFILE);
    for (int k = 0; k < SDP_KINDS; k++)
        CHECK_EQ(sdp_ready(k), 0);
    at = 2;
    left = 0;
    while (at <= clusters + 1)
        CHECK_EQ(fat_count_free(&at, 4096, &left), 0);
    CHECK_EQ(left, 2);                          /* the two given back */
    CHECK(!memcmp(copy, image, image_size));    /* nothing of it on the card */
    free(copy);
    fat_stream_cancel(&st);
    CHECK(fsck());
}

/* tools/card_folders.txt, the PC tools' list, is sdp_folder_path's, line
 * for line ('#' lines skipped, "/" for "\") */
static void tools_list(void)
{
    static char text[4096];
    FILE *f = fopen("../../../tools/card_folders.txt", "rb");
    size_t n = f ? fread(text, 1, sizeof text - 1, f) : 0;
    char *p = text, t[40];
    int i = 0;

    if (f)
        fclose(f);
    CHECK(n > 0);
    text[n] = 0;
    while (*p) {
        char *e = p;

        while (*e && *e != '\n')
            e++;
        if (*e)
            *e++ = 0;
        if (*p && *p != '#') {
            CHECK(i < sdp_folders());
            sdp_folder_path(i++, t, sizeof t);
            for (char *c = t; *c; c++)
                if (*c == '\\')
                    *c = '/';
            if (strcmp(p, t + 1))
                printf("tools/card_folders.txt: %s, the radio's: %s\n", p, t + 1);
            CHECK(!strcmp(p, t + 1));
        }
        p = e;
    }
    CHECK_EQ(i, sdp_folders());
}

int main(void)
{
    for (int fat32 = 0; fat32 < 2; fat32++) {
        start(fat32);
        reads(fat32);
        writes_go_new(fat32);
        full_card(fat32);
        failing_card(fat32, W_FAIL, E_CARD);
        failing_card(fat32, W_TIMEOUT, E_TIMEOUT);
        failing_card(fat32, W_PROTECT, E_UNUSABLE);
        read_only_ready(fat32);
        moves(fat32);
        power_cuts(fat32);
        move_full(fat32);
        move_failing(fat32, W_FAIL, E_CARD);
        move_failing(fat32, W_TIMEOUT, E_TIMEOUT);
        move_failing(fat32, W_PROTECT, E_UNUSABLE);
        files_in_the_way(fat32);
        room_in_folders(fat32);
        half_made(fat32);
    }
    file_in_the_way();
    tools_list();
    logs_old();
    /* a folder by its name, as the console's get takes it: each kind's, in
     * any case; none other, and no old folder's name (\IC-705\REC) */
    for (int k = 0; k < SDP_KINDS; k++) {
        char t[40], *name = t;

        sdp_path(k, SDP_AT_NEW, t, sizeof t);
        for (char *c = t; *c; c++)      /* after the last backslash */
            if (*c == '\\')
                name = c + 1;
        CHECK_EQ(sdp_kind_named(name), k);
        for (char *c = name; *c; c++)
            *c = (char)(*c >= 'A' && *c <= 'Z' ? *c + 32 : *c);
        CHECK_EQ(sdp_kind_named(name), k);
    }
    CHECK_EQ(sdp_kind_named("REC"), -1);
    CHECK_EQ(sdp_kind_named("IC-705"), -1);
    CHECK_EQ(sdp_kind_named(SDP_NEW_HOME), -1);
    CHECK_EQ(sdp_kind_named(""), -1);
    CHECK_EQ(sdp_kind_named("LOGSX"), -1);
    CHECK_EQ(sdp_kind_named(0), -1);
    move_too_big();
    free(image);
    free(snap);
    return check_done("test_sd_layout");
}
