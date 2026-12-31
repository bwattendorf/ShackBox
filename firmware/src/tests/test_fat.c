/* fat.c on card images in RAM, FAT16 and FAT32, made by mkfs.vfat and
 * checked by fsck.fat after the writes */
#include <stdio.h>
#include <stdlib.h>
#include "host.h"
#include "../fs/fat.c"
#include "fat_fail.h"

#define DATE 0x5B87

static uint8_t *image;
static long image_size;

static int make_image(const char *file, const char *mkfs, int kbytes)
{
    char cmd[200];
    FILE *fp;

    format(cmd, sizeof cmd, "rm -f %s; %s %s %d >/dev/null", file, mkfs, file, kbytes);
    if (system(cmd))
        return 0;
    fp = fopen(file, "rb");
    if (!fp)
        return 0;
    fseek(fp, 0, SEEK_END);
    image_size = ftell(fp);
    rewind(fp);
    image = realloc(image, image_size);
    image_size = fread(image, 1, image_size, fp);
    fclose(fp);
    host_card(image, image_size);
    return 1;
}

/* the image back to its file, then fsck.fat on it: 1 if clean */
static int fsck(const char *file)
{
    char cmd[200];
    FILE *fp = fopen(file, "wb");

    fwrite(image, 1, image_size, fp);
    fclose(fp);
    format(cmd, sizeof cmd, "fsck.fat -n %s >fsck.out 2>&1 || { cat fsck.out; exit 1; }", file);
    return system(cmd) == 0;
}

static uint8_t data[300 * 1024] __attribute__((aligned(4)));
static uint8_t back[300 * 1024 + 512] __attribute__((aligned(4)));

static void fill(uint32_t n, unsigned seed)
{
    for (uint32_t i = 0; i < n; i++)
        data[i] = (uint8_t)(i * 7 + seed + (i >> 8));
}

/* @name in @dir has exactly data[0..n) */
static int holds_in(uint32_t dir, const char *name, uint32_t n)
{
    uint32_t cluster, size;

    if (fat_find_in(dir, name, 0, &cluster, &size) || size != n)
        return 0;
    if (fat_load(cluster, size, back, sizeof back))
        return 0;
    return memcmp(back, data, n) == 0;
}

/* \name has exactly data[0..n) */
static int holds(const char *name, uint32_t n)
{
    return holds_in(0, name, n);
}

static int listed;

static void count_entry(const char *name, uint32_t size, int is_dir, void *ctx)
{
    if (host_same(name, ctx))
        listed++;
}

/* the free clusters, counted 100 at a time */
static uint32_t free_now(void)
{
    uint32_t at = 2, free = 0, clusters, bytes;

    fat_size(&clusters, &bytes);
    for (int turns = 0; at < clusters + 2 && turns < 100000; turns++)
        if (fat_count_free(&at, 100, &free))
            return 0xFFFFFFFFu;
    return free;
}

static uint32_t clusters_of(uint32_t n, uint32_t bytes)
{
    return (n + bytes - 1) / bytes;
}

static void test_volume(const char *file, const char *mkfs, int kbytes, const char *type)
{
    uint32_t cluster, size, clusters, bytes, free0;
    char name[13];
    int r = 0, n;

    if (!make_image(file, mkfs, kbytes)) {
        CHECK(!"mkfs.vfat made an image");
        return;
    }
    CHECK_EQ(fat_mount(), 0);
    CHECK_STR(fat_type(), type);
    CHECK_EQ(fat_find_in(0, "NONE.TXT", 0, &cluster, &size), E_NOFILE);

    /* the size mkfs made; all of it free but FAT32's root directory */
    fat_size(&clusters, &bytes);
    CHECK_EQ(bytes, v.spc * 512);
    CHECK_EQ(clusters, v.clusters);
    CHECK((uint64_t)clusters * bytes < (uint64_t)kbytes * 1024);
    CHECK((uint64_t)clusters * bytes > (uint64_t)kbytes * 1024 * 9 / 10);
    free0 = free_now();
    CHECK_EQ(free0, clusters - v.fat32);

    /* a new file, then one over several clusters */
    fill(1000, 1);
    CHECK_EQ(fat_write(0, "hello.txt", data, 1000, DATE, 0), 0);
    CHECK(holds("HELLO.TXT", 1000));
    fill(sizeof data, 2);
    CHECK_EQ(fat_write(0, "BIG.BIN", data, sizeof data, DATE, 0), 0);
    CHECK(holds("BIG.BIN", sizeof data));
    CHECK_EQ(free_now(), free0 - clusters_of(1000, bytes) - clusters_of(sizeof data, bytes));

    /* replaced: longer, then shorter; the old clusters go back */
    fill(5000, 3);
    CHECK_EQ(fat_write(0, "HELLO.TXT", data, 5000, DATE, 0), 0);
    CHECK(holds("HELLO.TXT", 5000));
    fill(10, 4);
    CHECK_EQ(fat_write(0, "HELLO.TXT", data, 10, DATE, 0), 0);
    CHECK(holds("HELLO.TXT", 10));
    CHECK_EQ(fat_find_in(0, "HELLO.TXT", 1, &cluster, &size), E_NOFILE);   /* not a directory */

    listed = 0;
    CHECK_EQ(fat_dir(0, count_entry, "HELLO.TXT"), 0);
    CHECK_EQ(listed, 1);
    CHECK(fsck(file));

    /* in parts (64 KB, 64 KB, the rest), as a big put writes; a file only
     * at the end, and a cancelled one leaves nothing behind */
    {
        struct fat_stream s = { 0, 0, 0 };

        fill(sizeof data, 5);
        CHECK_EQ(fat_stream_add(&s, data, 65536), 0);
        CHECK_EQ(fat_stream_add(&s, data + 65536, 65536), 0);
        CHECK_EQ(fat_find_in(0, "PARTS.BIN", 0, &cluster, &size), E_NOFILE);
        CHECK_EQ(fat_stream_add(&s, data + 131072, 70000), 0);
        CHECK_EQ(fat_stream_end(&s, 0, "PARTS.BIN", DATE, 0), 0);
        CHECK(holds("PARTS.BIN", 201072));
        free0 = free_now();
        CHECK_EQ(fat_stream_add(&s, data, 65536), 0);
        CHECK_EQ(free_now(), free0 - clusters_of(65536, bytes));
        fat_stream_cancel(&s);
        CHECK_EQ(free_now(), free0);    /* all given back */
        CHECK_EQ(s.first, 0);
        CHECK_EQ(fat_find_in(0, "GONE.BIN", 0, &cluster, &size), E_NOFILE);
        CHECK(fsck(file));
        fill(10, 4);                    /* HELLO.TXT's, for the checks below */
    }

    /* and again after mounting afresh */
    CHECK_EQ(fat_mount(), 0);
    CHECK(holds("HELLO.TXT", 10));

    /* a directory, one in it, and files in them; made again: the same one */
    {
        uint32_t d, d2, sub, again, f;

        free0 = free_now();
        CHECK_EQ(fat_mkdir(0, "IC-705", DATE, 0, &d), 0);
        CHECK(d >= 2);
        CHECK_EQ(free_now(), free0 - 1);
        CHECK_EQ(fat_find_in(0, "IC-705", 1, &f, &size), 0);
        CHECK_EQ(f, d);
        CHECK_EQ(fat_mkdir(0, "ic-705", DATE, 0, &again), 0);
        CHECK_EQ(again, d);
        CHECK_EQ(free_now(), free0 - 1);
        CHECK_EQ(fat_mkdir(d, "REC", DATE, 0, &sub), 0);
        CHECK(sub != d);
        CHECK_EQ(fat_write(sub, "REC00001.WAV", data, 10, DATE, 0), 0);
        CHECK_EQ(fat_find_in(sub, "REC00001.WAV", 0, &f, &size), 0);
        CHECK_EQ(size, 10);
        CHECK_EQ(fat_write(sub, "EMPTY.WAV", data, 0, DATE, 0), 0);    /* a name kept, no data */
        CHECK_EQ(fat_find_in(sub, "EMPTY.WAV", 0, &f, &size), 0);
        CHECK_EQ(size, 0);
        listed = 0;
        CHECK_EQ(fat_dir(sub, count_entry, "REC00001.WAV"), 0);
        CHECK_EQ(listed, 1);
        CHECK_EQ(fat_mkdir(0, "HELLO.TXT", DATE, 0, &d2), E_UNUSABLE);  /* a file's name */
        CHECK(holds("HELLO.TXT", 10));
        CHECK(fsck(file));
    }

    /* appended to: made, then grown in odd pieces over sector and
     * cluster ends (from an odd address too); an existing file grown;
     * a file whose size is a whole cluster; nothing broken */
    {
        uint32_t d, f, at = 0, pieces[] = { 1, 41, 470, 511, 512, 513, 1000, 3 * 512 + 7 };
        uint32_t free1;

        CHECK_EQ(fat_mkdir(0, "LOGS", DATE, 0, &d), 0);
        fill(sizeof data, 6);
        free0 = free_now();
        for (int round = 0; round < 6; round++)
            for (unsigned i = 0; i < sizeof pieces / sizeof pieces[0]; i++) {
                CHECK_EQ(fat_append(d, "20261216.CSV", data + at, pieces[i], DATE, 0), 0);
                at += pieces[i];
            }
        CHECK_EQ(fat_find_in(d, "20261216.CSV", 0, &f, &size), 0);
        CHECK_EQ(size, at);
        CHECK_EQ(fat_load(f, size, back, sizeof back), 0);
        CHECK(memcmp(back, data, at) == 0);
        CHECK_EQ(free_now(), free0 - clusters_of(at, bytes));
        CHECK_EQ(fat_append(d, "20261216.CSV", data, 0, DATE, 0), 0);       /* nothing: unchanged */
        CHECK_EQ(fat_find_in(d, "20261216.CSV", 0, &f, &size), 0);
        CHECK_EQ(size, at);
        CHECK_EQ(fat_append(d, "EMPTY.CSV", data, 0, DATE, 0), 0);          /* made, empty */
        CHECK_EQ(fat_find_in(d, "EMPTY.CSV", 0, &f, &size), 0);
        CHECK_EQ(size, 0);
        CHECK(fsck(file));

        /* a file written whole, a cluster long, then appended to (in LOGS:
         * FAT32's root here is one sector, kept for the full-directory check) */
        fill(sizeof data, 7);
        CHECK_EQ(fat_write(d, "WHOLE.BIN", data, bytes, DATE, 0), 0);
        free1 = free_now();
        CHECK_EQ(fat_append(d, "WHOLE.BIN", data + bytes, 5, DATE, 0), 0);
        CHECK(holds_in(d, "WHOLE.BIN", bytes + 5));
        CHECK_EQ(free_now(), free1 - 1);
        CHECK_EQ(fat_append(d, "WHOLE.BIN", data + bytes + 5, 2 * bytes, DATE, 0), 0);
        CHECK(holds_in(d, "WHOLE.BIN", 3 * bytes + 5));
        CHECK(fsck(file));

        /* renamed (a log's rotation): the data under the new name, the
         * old gone, no cluster moved or lost; refused onto a file there
         * already and from a file not there */
        free1 = free_now();
        CHECK_EQ(fat_rename(d, "WHOLE.BIN", "WHOLE1.BIN"), 0);
        CHECK_EQ(fat_find_in(d, "WHOLE.BIN", 0, &f, &size), E_NOFILE);
        CHECK(holds_in(d, "WHOLE1.BIN", 3 * bytes + 5));
        CHECK_EQ(free_now(), free1);
        CHECK_EQ(fat_rename(d, "WHOLE1.BIN", "EMPTY.CSV"), E_UNUSABLE);
        CHECK(holds_in(d, "WHOLE1.BIN", 3 * bytes + 5));
        CHECK_EQ(fat_rename(d, "NONE.BIN", "OTHER.BIN"), E_NOFILE);
        CHECK_EQ(fat_rename(d, "WHOLE1.BIN", "WHOLE.BIN"), 0);
        CHECK(fsck(file));

        /* and after mounting afresh */
        CHECK_EQ(fat_mount(), 0);
        CHECK(holds_in(d, "WHOLE.BIN", 3 * bytes + 5));
        fill(10, 4);                    /* HELLO.TXT's, for the checks below */
    }

    /* files until the directory is full: the error, and nothing broken.
     * FAT16's root has a fixed size; FAT32's is a chain and grows. */
    for (n = 0; n < 2000 && !(r = fat_write(0, (format(name, sizeof name, "F%d.DAT", n), name),
                                            data, 10, DATE, 0)); n++)
        ;
    CHECK_EQ(r, v.fat32 ? 0 : E_DIRFULL);
    CHECK(v.fat32 ? n == 2000 : n > 10);
    CHECK(holds("HELLO.TXT", 10));
    CHECK(fsck(file));

    /* a card error as a replaced file's old clusters are given back: the
     * new file is there, E_NOTFREED, which fat_done() makes 0 with a W
     * line; the same for a delete (lost clusters after this: no fsck) */
    fill(3000, 5);
    CHECK_EQ(fat_delete(0, "F0.DAT"), 0);           /* room in the directory */
    CHECK_EQ(fat_write(0, "OLD.BIN", data, 3000, DATE, 0), 0);
    fill(20, 6);
    fail_freeing(0, "OLD.BIN");
    r = fat_write(0, "OLD.BIN", data, 20, DATE, 0);
    CHECK(host_card_failed());
    CHECK_EQ(r, E_NOTFREED);
    CHECK(holds("OLD.BIN", 20));
    host_text_clear();
    CHECK_EQ(fat_done(r), 0);
    CHECK(host_text_has("old space not freed; run a disk check"));
    host_text_clear();
    CHECK_EQ(fat_done(0), 0);
    CHECK_EQ(fat_done(E_CARD), E_CARD);
    CHECK_EQ(fat_done(E_NOFILE), E_NOFILE);
    CHECK(!host_text_has("disk check"));
    fail_freeing(0, "OLD.BIN");
    CHECK_EQ(fat_delete(0, "OLD.BIN"), E_NOTFREED);
    CHECK(host_card_failed());
    CHECK_EQ(fat_find_in(0, "OLD.BIN", 0, &cluster, &size), E_NOFILE);
    host_card_fail_after(0, 0);

    /* no old clusters (a new file, an empty one deleted): on FAT32 the
     * FSInfo sector is still written after the entry, and an error there
     * is not one: the file is there (gone), nothing left unfreed (the
     * free count is a hint), so 0, not E_NOTFREED and its W line */
    CHECK_EQ(fat_delete(0, "F1.DAT"), 0);
    fail_freeing(0, "NEW.BIN");
    r = fat_write(0, "NEW.BIN", data, 20, DATE, 0);
    CHECK_EQ(host_card_failed(), v.fat32);
    CHECK_EQ(r, 0);
    CHECK(holds("NEW.BIN", 20));
    host_card_fail_after(0, 0);             /* FAT16: no write after the entry, none failed */
    CHECK_EQ(fat_write(0, "NEW.BIN", data, 0, DATE, 0), 0);
    fail_freeing(0, "NEW.BIN");
    r = fat_delete(0, "NEW.BIN");
    CHECK_EQ(host_card_failed(), v.fat32);
    CHECK_EQ(r, 0);
    CHECK_EQ(fat_find_in(0, "NEW.BIN", 0, &cluster, &size), E_NOFILE);
    host_card_fail_after(0, 0);
}

/* the sector of cluster @c's entry in FAT copy @copy (0: the first) */
static uint32_t fat_sector_of(uint32_t c, uint32_t copy)
{
    return v.fat_lba + copy * v.fat_size + c * (v.fat32 ? 4 : 2) / 512;
}

/* the directory sector where @name's entry in @dir is (or would go) */
static uint32_t entry_sector(uint32_t dir, const char *name)
{
    char n83[11];
    uint32_t lba = 0;
    int index, found;

    name83(name, n83);
    CHECK_EQ(dir_slot(dir, n83, &lba, &index, &found), 0);
    return lba;
}

/* A card write error as the cached sector is written back, at the first
 * FAT copy and at the second: the error is returned as before, and the
 * sector is not taken as written. Once a later write succeeds the card
 * holds what the cache did: fsck finds no lost or doubly-used clusters
 * and the FATs alike, and after mounting afresh (the card's copy, not
 * the cache) the files and the free count are as the calls said. */
static void test_write_back_error(const char *file, const char *mkfs, int kbytes)
{
    uint32_t cluster, size, clusters, bytes, free0, d;
    int r, cached_new;

    for (uint32_t copy = 0; copy < 2; copy++) {
        struct fat_stream s = { 0, 0, 0 };

        if (!make_image(file, mkfs, kbytes)) {
            CHECK(!"mkfs.vfat made an image");
            return;
        }
        CHECK_EQ(fat_mount(), 0);
        fat_size(&clusters, &bytes);
        free0 = free_now();

        /* a big put in parts: its chain's FAT sector, changed, is held
         * between the parts; another file's write meets the error writing
         * it back (FAT32: as the root directory's chain is read, where it
         * is taken as the chain's end and the write goes on). That file
         * is then whole or not there. */
        fill(sizeof data, 9);
        CHECK_EQ(fat_stream_add(&s, data, 65536), 0);
        host_card_fail_write(fat_sector_of(s.last, copy), 1);
        r = fat_write(0, "OTHER.TXT", data, 1000, DATE, 0);
        CHECK(host_card_failed());
        host_card_fail_write(0, 0);
        CHECK(r == 0 || r == E_CARD);
        CHECK(r ? fat_find_in(0, "OTHER.TXT", 0, &cluster, &size) == E_NOFILE
                : holds("OTHER.TXT", 1000));
        CHECK_EQ(fat_stream_add(&s, data + 65536, 65536), 0);
        CHECK_EQ(fat_stream_end(&s, 0, "PARTS.BIN", DATE, 0), 0);
        CHECK(fsck(file));
        CHECK_EQ(fat_mount(), 0);
        CHECK(holds("PARTS.BIN", 131072));
        CHECK(r ? fat_find_in(0, "OTHER.TXT", 0, &cluster, &size) == E_NOFILE
                : holds("OTHER.TXT", 1000));
        CHECK_EQ(free_now(), free0 - clusters_of(131072, bytes) - (r ? 0 : clusters_of(1000, bytes)));

        /* a deleted file's clusters given back: that FAT sector's write
         * fails (E_NOTFREED); a rename (a directory sector) after it */
        fill(3000, 5);
        CHECK_EQ(fat_write(0, "OLD.BIN", data, 3000, DATE, 0), 0);
        CHECK_EQ(fat_find_in(0, "OLD.BIN", 0, &cluster, &size), 0);
        free0 = free_now();
        host_card_fail_write(fat_sector_of(cluster, copy), 1);
        CHECK_EQ(fat_delete(0, "OLD.BIN"), E_NOTFREED);
        CHECK(host_card_failed());
        host_card_fail_write(0, 0);
        CHECK_EQ(fat_rename(0, "PARTS.BIN", "PARTS2.BIN"), 0);
        CHECK(fsck(file));
        CHECK_EQ(fat_mount(), 0);
        CHECK_EQ(fat_find_in(0, "OLD.BIN", 0, &cluster, &size), E_NOFILE);
        CHECK_EQ(free_now(), free0 + clusters_of(3000, bytes));

        /* a directory sector: a rename whose write fails; after later
         * writes the card has the name the cache showed */
        host_card_fail_write(entry_sector(0, "PARTS2.BIN"), 1);
        CHECK_EQ(fat_rename(0, "PARTS2.BIN", "PARTS3.BIN"), E_CARD);
        CHECK(host_card_failed());
        host_card_fail_write(0, 0);
        cached_new = !fat_find_in(0, "PARTS3.BIN", 0, &cluster, &size);
        fill(1000, 10);
        CHECK_EQ(fat_write(0, "AFTER.TXT", data, 1000, DATE, 0), 0);
        CHECK(fsck(file));
        CHECK_EQ(fat_mount(), 0);
        CHECK_EQ(!fat_find_in(0, "PARTS3.BIN", 0, &cluster, &size), cached_new);
        CHECK_EQ(!fat_find_in(0, "PARTS2.BIN", 0, &cluster, &size), !cached_new);
        CHECK(holds("AFTER.TXT", 1000));

        /* a directory whose entry's write fails: none made, its cluster
         * given back, nothing of it written later */
        free0 = free_now();
        host_card_fail_write(entry_sector(0, "NEWDIR"), 1);
        CHECK_EQ(fat_mkdir(0, "NEWDIR", DATE, 0, &d), E_CARD);
        CHECK(host_card_failed());
        host_card_fail_write(0, 0);
        CHECK_EQ(fat_write(0, "AFTER2.TXT", data, 1000, DATE, 0), 0);
        CHECK(fsck(file));
        CHECK_EQ(fat_mount(), 0);
        CHECK_EQ(fat_find_in(0, "NEWDIR", 1, &d, &size), E_NOFILE);
        CHECK(holds("AFTER2.TXT", 1000));
        CHECK_EQ(free_now(), free0 - clusters_of(1000, bytes));
    }
}

/* the cache emptied (nothing in it waiting to be written): the next read
 * of any sector goes to the card */
static void cache_drop(void)
{
    CHECK_EQ(dirty, 0);
    cache_valid = 0;
}

/* directory @d (one cluster, as fat_mkdir makes it) filled with files,
 * then LAST.TXT (data[0..20000), several clusters) and directory SUB made
 * in the second cluster it grows by, then the first file deleted: a free
 * slot in the first cluster. 1 if all went as it should. */
static int grow_dir(uint32_t d)
{
    char name[13];
    uint32_t c, sub;

    fill(10, 4);
    for (uint32_t n = 0; n < v.spc * 16 - 2; n++)
        if (fat_write(d, (format(name, sizeof name, "G%u.DAT", (unsigned)n), name), data, 10, DATE, 0))
            return 0;
    if (next(d, &c) || c)
        return 0;                       /* full, and still one cluster */
    fill(20000, 8);
    if (fat_write(d, "LAST.TXT", data, 20000, DATE, 0) || fat_mkdir(d, "SUB", DATE, 0, &sub) ||
        next(d, &c) || !c)
        return 0;
    return !fat_delete(d, "G0.DAT") && holds_in(d, "LAST.TXT", 20000);
}

/* A card read error as a directory's or a file's cluster chain is
 * followed: the error, not the chain's end. Taken as the end, a file in
 * the directory's second cluster was not found, and written again as a
 * second entry of the same name (a directory too); a file's load or map
 * said its chain was broken. Nothing is changed on the card. */
static void test_chain_read_error(const char *file, const char *mkfs, int kbytes)
{
    uint32_t d, f, size, last, spc, lba[64], sub;

    if (!make_image(file, mkfs, kbytes)) {
        CHECK(!"mkfs.vfat made an image");
        return;
    }
    CHECK_EQ(fat_mount(), 0);
    CHECK_EQ(fat_mkdir(0, "D", DATE, 0, &d), 0);
    CHECK(grow_dir(d));
    CHECK_EQ(fat_find_in(d, "LAST.TXT", 0, &last, &size), 0);
    CHECK(fsck(file));

    /* the error at D's FAT entry, read as the directory is gone through */
    cache_drop();
    host_card_fail_read(fat_sector_of(d, 0), 1);
    CHECK_EQ(fat_find_in(d, "LAST.TXT", 0, &f, &size), E_CARD);
    CHECK(host_card_read_failed());
    cache_drop();
    host_card_fail_read(fat_sector_of(d, 0), 1);
    listed = 0;
    CHECK_EQ(fat_dir(d, count_entry, "LAST.TXT"), E_CARD);
    cache_drop();
    host_card_fail_read(fat_sector_of(d, 0), 1);
    CHECK_EQ(fat_delete(d, "LAST.TXT"), E_CARD);
    cache_drop();
    host_card_fail_read(fat_sector_of(d, 0), 1);
    CHECK_EQ(fat_write(d, "LAST.TXT", data, 0, DATE, 0), E_CARD);
    cache_drop();
    host_card_fail_read(fat_sector_of(d, 0), 1);
    CHECK_EQ(fat_append(d, "LAST.TXT", data, 10, DATE, 0), E_CARD);
    cache_drop();
    host_card_fail_read(fat_sector_of(d, 0), 1);
    CHECK_EQ(fat_mkdir(d, "SUB", DATE, 0, &sub), E_CARD);
    CHECK(host_card_read_failed());
    host_card_fail_read(0, 0);
    CHECK(holds_in(d, "LAST.TXT", 20000));
    listed = 0;
    CHECK_EQ(fat_dir(d, count_entry, "LAST.TXT"), 0);
    CHECK_EQ(listed, 1);
    listed = 0;
    CHECK_EQ(fat_dir(d, count_entry, "SUB"), 0);
    CHECK_EQ(listed, 1);

    /* the error at the file's first FAT entry, read as it is loaded or mapped */
    cache_drop();
    host_card_fail_read(fat_sector_of(last, 0), 1);
    CHECK_EQ(fat_load(last, 20000, back, sizeof back), E_CARD);
    cache_drop();
    host_card_fail_read(fat_sector_of(last, 0), 1);
    CHECK_EQ(fat_map(last, 20000, lba, 64, &spc), E_CARD);
    CHECK(host_card_read_failed());
    host_card_fail_read(0, 0);
    CHECK(fsck(file));
    CHECK_EQ(fat_mount(), 0);
    CHECK(holds_in(d, "LAST.TXT", 20000));
}

/* card @file made by @mkfs, with STAY.TXT and OLD.BIN, mounted; OLD.BIN
 * deleted, and the write of its FAT sector (the clusters given back)
 * fails: that sector waits in the cache. 1 if all went as it should. */
static int card_with_pending(const char *file, const char *mkfs, int kbytes)
{
    uint32_t cluster, size;

    if (!make_image(file, mkfs, kbytes) || fat_mount())
        return 0;
    fill(3000, 5);
    if (fat_write(0, "STAY.TXT", data, 3000, DATE, 0) ||
        fat_write(0, "OLD.BIN", data, 3000, DATE, 0) ||
        fat_find_in(0, "OLD.BIN", 0, &cluster, &size))
        return 0;
    host_card_fail_write(fat_sector_of(cluster, 0), 1);
    if (fat_delete(0, "OLD.BIN") != E_NOTFREED || !host_card_failed())
        return 0;
    host_card_fail_write(0, 0);
    return dirty;
}

/* A sector waiting to be written (its write failed) when a card is
 * mounted: written to the card it came from when that card is mounted
 * again (after another card or none in between too), never to another
 * card, even one formatted the same way (its FAT where the first's is). */
static void test_mount_pending(const char *mkfs_a, const char *mkfs_b, int kbytes)
{
    uint8_t *a, *b0;
    long a_size;
    uint32_t cluster, size;

    /* mounted again: the sector goes to the same card */
    CHECK(card_with_pending("carda.img", mkfs_a, kbytes));
    CHECK_EQ(fat_mount(), 0);
    CHECK_EQ(fat_find_in(0, "OLD.BIN", 0, &cluster, &size), E_NOFILE);
    CHECK(holds("STAY.TXT", 3000));
    CHECK(fsck("carda.img"));

    /* another card in its place: nothing of the first's written to it, at
     * the mount or after; a W line says the first needs a disk check */
    CHECK(card_with_pending("carda.img", mkfs_a, kbytes));
    a = image;
    a_size = image_size;
    image = 0;
    CHECK(make_image("cardb.img", mkfs_b, kbytes));
    b0 = malloc(image_size);
    memcpy(b0, image, image_size);
    host_text_clear();
    CHECK_EQ(fat_mount(), 0);
    CHECK(memcmp(image, b0, image_size) == 0);
    CHECK(host_text_has("disk check"));
    CHECK_EQ(fat_find_in(0, "STAY.TXT", 0, &cluster, &size), E_NOFILE);
    fill(1000, 6);
    CHECK_EQ(fat_write(0, "B.TXT", data, 1000, DATE, 0), 0);
    CHECK(holds("B.TXT", 1000));
    CHECK(fsck("cardb.img"));
    free(b0);
    free(image);

    /* a card that is not FAT in between: not written, and the first card,
     * back, gets its sector */
    image = a;
    image_size = a_size;
    host_card(image, image_size);
    fill(3000, 5);
    CHECK_EQ(fat_mount(), 0);
    CHECK(holds("STAY.TXT", 3000));
    CHECK(card_with_pending("carda.img", mkfs_a, kbytes));
    a = image;
    b0 = calloc(1, 1 << 20);
    host_card(b0, 1 << 20);
    CHECK_EQ(fat_mount(), E_NOFS);
    for (int i = 0; i < 1 << 20; i++)
        if (b0[i]) {
            CHECK(!"the blank card written");
            break;
        }
    free(b0);
    host_card(a, image_size);
    CHECK_EQ(fat_mount(), 0);
    CHECK_EQ(fat_find_in(0, "OLD.BIN", 0, &cluster, &size), E_NOFILE);
    CHECK(holds("STAY.TXT", 3000));
    CHECK(fsck("carda.img"));
}

/* another call's change waiting in the cache, its write failed: @from's
 * entry in @dir renamed @to in the cached sector, kept to be written by
 * the next write-back (as any sector whose write fails). 1 if it is. */
static int pend_rename(uint32_t dir, const char *from, const char *to)
{
    char from83[11], to83[11];
    uint32_t lba;
    int index, found, failed;

    name83(from, from83);
    name83(to, to83);
    if (dir_slot(dir, from83, &lba, &index, &found) || !found || write_back() ||
        read_sector(lba))
        return 0;
    memcpy(sec + 32 * index, to83, 11);
    dirty = 1;
    host_card_fail_write(lba, 1);
    failed = write_back() == E_CARD && host_card_failed();
    host_card_fail_write(0, 0);
    return failed && dirty && cache_valid && cached == lba;
}

/* A delete whose directory-entry write fails: the error, and the file
 * there whole with its clusters, after later calls too (before, the
 * entry, kept to be written again, went to the card with the next call,
 * and the clusters, never given back, were lost). The same when the
 * sector already held another call's change still to be written: that
 * one is written later, not lost with the delete's. */
static void test_delete_error(const char *file, const char *mkfs, int kbytes)
{
    uint32_t cluster, size, clusters, bytes, free0, lba;

    if (!make_image(file, mkfs, kbytes)) {
        CHECK(!"mkfs.vfat made an image");
        return;
    }
    CHECK_EQ(fat_mount(), 0);
    fat_size(&clusters, &bytes);
    fill(3000, 5);
    CHECK_EQ(fat_write(0, "DEL.BIN", data, 3000, DATE, 0), 0);
    CHECK_EQ(fat_write(0, "RENA.TXT", data, 10, DATE, 0), 0);
    free0 = free_now();
    host_card_fail_write(entry_sector(0, "DEL.BIN"), 1);
    CHECK_EQ(fat_delete(0, "DEL.BIN"), E_CARD);
    CHECK(host_card_failed());
    host_card_fail_write(0, 0);
    CHECK(holds("DEL.BIN", 3000));
    fill(1000, 6);
    CHECK_EQ(fat_write(0, "AFTER.TXT", data, 1000, DATE, 0), 0);
    CHECK(fsck(file));
    CHECK_EQ(fat_mount(), 0);
    fill(3000, 5);
    CHECK(holds("DEL.BIN", 3000));
    CHECK_EQ(free_now(), free0 - clusters_of(1000, bytes));

    /* a change waiting in the sector (a rename whose write failed), then
     * the delete's write in the same sector fails */
    CHECK_EQ(entry_sector(0, "RENA.TXT"), entry_sector(0, "DEL.BIN"));
    CHECK(pend_rename(0, "RENA.TXT", "RENB.TXT"));
    host_card_fail_write(entry_sector(0, "DEL.BIN"), 1);
    CHECK_EQ(fat_delete(0, "DEL.BIN"), E_CARD);
    CHECK(host_card_failed());
    host_card_fail_write(0, 0);
    CHECK_EQ(fat_write(0, "AFTER2.TXT", data, 1000, DATE, 0), 0);
    CHECK(fsck(file));
    CHECK_EQ(fat_mount(), 0);
    CHECK(holds("DEL.BIN", 3000));
    CHECK_EQ(fat_find_in(0, "RENB.TXT", 0, &cluster, &size), 0);
    CHECK_EQ(fat_find_in(0, "RENA.TXT", 0, &cluster, &size), E_NOFILE);

    /* and deleted once the card works */
    CHECK_EQ(fat_delete(0, "DEL.BIN"), 0);
    CHECK_EQ(fat_find_in(0, "DEL.BIN", 0, &cluster, &size), E_NOFILE);
    CHECK(fsck(file));

    /* a card that says the entry's write failed though it was done: the
     * file gone, its clusters given back, 0 (before: E_CARD, and the
     * clusters, the file gone from the card, lost) */
    fill(3000, 5);
    CHECK_EQ(fat_write(0, "DEL2.BIN", data, 3000, DATE, 0), 0);
    free0 = free_now();
    host_card_fail_write(entry_sector(0, "DEL2.BIN"), 1);
    host_card_fail_written(1);
    CHECK_EQ(fat_delete(0, "DEL2.BIN"), 0);
    CHECK(host_card_failed());
    host_card_fail_write(0, 0);
    host_card_fail_written(0);
    CHECK_EQ(fat_find_in(0, "DEL2.BIN", 0, &cluster, &size), E_NOFILE);
    CHECK(fsck(file));
    CHECK_EQ(fat_mount(), 0);
    CHECK_EQ(fat_find_in(0, "DEL2.BIN", 0, &cluster, &size), E_NOFILE);
    CHECK_EQ(free_now(), free0 + clusters_of(3000, bytes));

    /* the write fails and the sector cannot be read back (the first read
     * of it as the entry is found): not known whether the file is there,
     * so its clusters are kept, never given back while it may point at
     * them, and a W line asks for a disk check */
    CHECK_EQ(fat_write(0, "DEL3.BIN", data, 3000, DATE, 0), 0);
    lba = entry_sector(0, "DEL3.BIN");
    free0 = free_now();
    cache_drop();
    host_text_clear();
    host_card_fail_write(lba, 1);
    host_card_fail_read(lba, 2);
    CHECK_EQ(fat_delete(0, "DEL3.BIN"), E_CARD);
    CHECK(host_card_failed());
    CHECK(host_card_read_failed());
    host_card_fail_write(0, 0);
    host_card_fail_read(0, 0);
    CHECK(host_text_has("disk check"));
    CHECK(holds("DEL3.BIN", 3000));     /* this card had not written it */
    CHECK(fsck(file));
    CHECK_EQ(fat_mount(), 0);
    CHECK(holds("DEL3.BIN", 3000));
    CHECK_EQ(free_now(), free0);
}

/* A rename whose directory-entry write fails: the error, and the file
 * under its old name, after later calls and mounting afresh too (before,
 * the new name, kept in the cache to be written again, went to the card
 * with the next call: the rename said failed was done after all). A card
 * that says the write failed though it was done: renamed, 0. The sector
 * cannot be read back: the error, not known which name the card has;
 * nothing written later. */
static void test_rename_error(const char *file, const char *mkfs, int kbytes)
{
    uint32_t cluster, size, lba;

    if (!make_image(file, mkfs, kbytes)) {
        CHECK(!"mkfs.vfat made an image");
        return;
    }
    CHECK_EQ(fat_mount(), 0);
    fill(3000, 5);
    CHECK_EQ(fat_write(0, "RENA.TXT", data, 3000, DATE, 0), 0);
    lba = entry_sector(0, "RENA.TXT");
    host_card_fail_write(lba, 1);
    CHECK_EQ(fat_rename(0, "RENA.TXT", "RENB.TXT"), E_CARD);
    CHECK(host_card_failed());
    host_card_fail_write(0, 0);
    CHECK(holds("RENA.TXT", 3000));
    CHECK_EQ(fat_find_in(0, "RENB.TXT", 0, &cluster, &size), E_NOFILE);
    fill(1000, 6);
    CHECK_EQ(fat_write(0, "AFTER.TXT", data, 1000, DATE, 0), 0);
    CHECK(fsck(file));
    CHECK_EQ(fat_mount(), 0);
    fill(3000, 5);
    CHECK(holds("RENA.TXT", 3000));
    CHECK_EQ(fat_find_in(0, "RENB.TXT", 0, &cluster, &size), E_NOFILE);

    /* the card has it after all */
    host_card_fail_write(lba, 1);
    host_card_fail_written(1);
    CHECK_EQ(fat_rename(0, "RENA.TXT", "RENB.TXT"), 0);
    CHECK(host_card_failed());
    host_card_fail_write(0, 0);
    host_card_fail_written(0);
    CHECK(holds("RENB.TXT", 3000));
    CHECK_EQ(fat_find_in(0, "RENA.TXT", 0, &cluster, &size), E_NOFILE);
    CHECK(fsck(file));
    CHECK_EQ(fat_mount(), 0);
    CHECK(holds("RENB.TXT", 3000));
    CHECK_EQ(fat_find_in(0, "RENA.TXT", 0, &cluster, &size), E_NOFILE);

    /* the write fails and the sector cannot be read back (before it, it
     * is read as the new name is looked for, and on FAT32 again as the
     * old one is found, the FAT read between): the card's name, the old
     * one, kept */
    cache_drop();
    host_card_fail_write(lba, 1);
    host_card_fail_read(lba, v.fat32 ? 3 : 2);
    CHECK_EQ(fat_rename(0, "RENB.TXT", "RENC.TXT"), E_CARD);
    CHECK(host_card_failed());
    CHECK(host_card_read_failed());
    host_card_fail_write(0, 0);
    host_card_fail_read(0, 0);
    fill(1000, 6);
    CHECK_EQ(fat_write(0, "AFTER2.TXT", data, 1000, DATE, 0), 0);
    CHECK(fsck(file));
    CHECK_EQ(fat_mount(), 0);
    fill(3000, 5);
    CHECK(holds("RENB.TXT", 3000));
    CHECK_EQ(fat_find_in(0, "RENC.TXT", 0, &cluster, &size), E_NOFILE);

    /* and renamed once the card works */
    CHECK_EQ(fat_rename(0, "RENB.TXT", "RENC.TXT"), 0);
    CHECK(holds("RENC.TXT", 3000));
    CHECK(fsck(file));
}

/* the cluster alloc() takes next, 0 if none */
static uint32_t next_free(void)
{
    for (uint32_t i = 0; i < v.clusters; i++) {
        uint32_t c = 2 + (hint - 2 + i) % v.clusters, e;

        if (fat_get(c, &e))
            return 0;
        if (!e)
            return c;
    }
    return 0;
}

/* A directory made as the card fails: the error, no directory, and its
 * cluster not lost. The write of the FAT sector marking the cluster used
 * fails (at each FAT copy): before, that sector stayed to be written by
 * the next call, the cluster used and in no directory. The entry's write
 * fails and a read of that FAT sector fails (the first read of it, the
 * second, ...): where that is as the cluster is given back, it cannot be,
 * and a W line asks for a disk check. */
static void test_mkdir_error(const char *file, const char *mkfs, int kbytes)
{
    uint32_t c, d, lba, size, clusters, bytes, free0;
    int warned = 0, reached = 0;

    for (uint32_t copy = 0; copy < 2; copy++) {
        if (!make_image(file, mkfs, kbytes)) {
            CHECK(!"mkfs.vfat made an image");
            return;
        }
        CHECK_EQ(fat_mount(), 0);
        fat_size(&clusters, &bytes);
        free0 = free_now();
        c = next_free();
        CHECK(c >= 2);
        host_card_fail_write(fat_sector_of(c, copy), 1);
        CHECK_EQ(fat_mkdir(0, "NEWDIR", DATE, 0, &d), E_CARD);
        CHECK(host_card_failed());
        host_card_fail_write(0, 0);
        fill(1000, 6);
        CHECK_EQ(fat_write(0, "AFTER.TXT", data, 1000, DATE, 0), 0);
        CHECK(fsck(file));
        CHECK_EQ(fat_mount(), 0);
        CHECK_EQ(fat_find_in(0, "NEWDIR", 1, &d, &size), E_NOFILE);
        CHECK_EQ(free_now(), free0 - clusters_of(1000, bytes));
    }

    for (uint32_t nth = 1; nth <= 6; nth++) {
        int has;

        if (!make_image(file, mkfs, kbytes)) {
            CHECK(!"mkfs.vfat made an image");
            return;
        }
        CHECK_EQ(fat_mount(), 0);
        c = next_free();
        lba = entry_sector(0, "NEWDIR");
        cache_drop();
        host_text_clear();
        host_card_fail_write(lba, 1);
        host_card_fail_read(fat_sector_of(c, 0), nth);
        CHECK_EQ(fat_mkdir(0, "NEWDIR", DATE, 0, &d), E_CARD);
        host_card_fail_write(0, 0);
        host_card_fail_read(0, 0);
        fill(1000, 6);
        CHECK_EQ(fat_write(0, "AFTER.TXT", data, 1000, DATE, 0), 0);
        CHECK_EQ(fat_find_in(0, "NEWDIR", 1, &d, &size), E_NOFILE);
        has = host_text_has("disk check");
        warned += has;
        CHECK(has || fsck(file));
    }
    CHECK(warned);                      /* the read as the cluster is given back was among them */

    /* a card that says the entry's write failed though it was done: the
     * directory made, 0, its cluster its own (before: E_CARD, and the
     * cluster given back though the directory's entry points at it, for
     * the next file to take) */
    CHECK(make_image(file, mkfs, kbytes));
    CHECK_EQ(fat_mount(), 0);
    fat_size(&clusters, &bytes);
    free0 = free_now();
    d = 0;
    host_card_fail_write(entry_sector(0, "NEWDIR"), 1);
    host_card_fail_written(1);
    CHECK_EQ(fat_mkdir(0, "NEWDIR", DATE, 0, &d), 0);
    CHECK(host_card_failed());
    host_card_fail_write(0, 0);
    host_card_fail_written(0);
    CHECK_EQ(fat_find_in(0, "NEWDIR", 1, &c, &size), 0);
    CHECK_EQ(c, d);
    fill(1000, 6);
    CHECK_EQ(fat_write(0, "AFTER.TXT", data, 1000, DATE, 0), 0);
    CHECK_EQ(fat_write(d, "IN.TXT", data, 10, DATE, 0), 0);
    CHECK(fsck(file));
    CHECK_EQ(fat_mount(), 0);
    CHECK(holds("AFTER.TXT", 1000));
    CHECK(holds_in(d, "IN.TXT", 10));
    CHECK_EQ(free_now(), free0 - 1 - clusters_of(1000, bytes) - clusters_of(10, bytes));

    /* the write fails and the sector cannot be read back: not known
     * whether the directory is there, so its cluster is kept (here a lost
     * cluster: no fsck), never given back while an entry may point at it,
     * and a W line asks for a disk check. The sector's nth read fails:
     * the reads before the write (no write then) passed over, the first
     * after it is the read-back. */
    for (uint32_t nth = 1; nth <= 8; nth++) {
        int wrote;

        CHECK(make_image(file, mkfs, kbytes));
        CHECK_EQ(fat_mount(), 0);
        free0 = free_now();
        lba = entry_sector(0, "NEWDIR");
        cache_drop();
        host_text_clear();
        host_card_fail_write(lba, 1);
        host_card_fail_read(lba, nth);
        CHECK_EQ(fat_mkdir(0, "NEWDIR", DATE, 0, &d), E_CARD);
        wrote = host_card_failed();
        CHECK(host_card_read_failed());
        host_card_fail_write(0, 0);
        host_card_fail_read(0, 0);
        if (!wrote)
            continue;                   /* a read before the write */
        CHECK(host_text_has("disk check"));
        CHECK_EQ(fat_find_in(0, "NEWDIR", 1, &d, &size), E_NOFILE);
        CHECK_EQ(free_now(), free0 - 1);
        reached = 1;
        break;
    }
    CHECK(reached);                     /* the write and its read-back */
}

/* A write whose directory-entry write fails: the error, the file as it
 * was (its old data and clusters), the new chain given back, after later
 * calls too (before, the entry, kept to be written again, went to the
 * card with the next call: the file was the new one though the write had
 * failed, and its old clusters were lost). A new name in parts: no file.
 * A change already waiting in that sector (a rename's failed write) is
 * written, not lost with the entry's. */
static void test_entry_error(const char *file, const char *mkfs, int kbytes)
{
    uint32_t cluster, size, clusters, bytes, free0, lba;
    struct fat_stream s = { 0, 0, 0 };

    if (!make_image(file, mkfs, kbytes)) {
        CHECK(!"mkfs.vfat made an image");
        return;
    }
    CHECK_EQ(fat_mount(), 0);
    fat_size(&clusters, &bytes);
    fill(3000, 5);
    CHECK_EQ(fat_write(0, "OLD.BIN", data, 3000, DATE, 0), 0);
    CHECK_EQ(fat_write(0, "RENA.TXT", data, 10, DATE, 0), 0);
    free0 = free_now();
    fill(5000, 7);
    host_card_fail_write(entry_sector(0, "OLD.BIN"), 1);
    CHECK_EQ(fat_write(0, "OLD.BIN", data, 5000, DATE, 0), E_CARD);
    CHECK(host_card_failed());
    host_card_fail_write(0, 0);
    fill(3000, 5);
    CHECK(holds("OLD.BIN", 3000));
    fill(1000, 6);
    CHECK_EQ(fat_write(0, "AFTER.TXT", data, 1000, DATE, 0), 0);
    CHECK(fsck(file));
    CHECK_EQ(fat_mount(), 0);
    fill(3000, 5);
    CHECK(holds("OLD.BIN", 3000));
    CHECK_EQ(free_now(), free0 - clusters_of(1000, bytes));

    /* a new name, in parts */
    free0 = free_now();
    fill(65536, 8);
    CHECK_EQ(fat_stream_add(&s, data, 65536), 0);
    host_card_fail_write(entry_sector(0, "NEW.BIN"), 1);
    CHECK_EQ(fat_stream_end(&s, 0, "NEW.BIN", DATE, 0), E_CARD);
    CHECK(host_card_failed());
    host_card_fail_write(0, 0);
    CHECK_EQ(fat_find_in(0, "NEW.BIN", 0, &cluster, &size), E_NOFILE);
    fill(1000, 6);
    CHECK_EQ(fat_write(0, "AFTER2.TXT", data, 1000, DATE, 0), 0);
    CHECK(fsck(file));
    CHECK_EQ(fat_mount(), 0);
    CHECK_EQ(fat_find_in(0, "NEW.BIN", 0, &cluster, &size), E_NOFILE);
    CHECK_EQ(free_now(), free0 - clusters_of(1000, bytes));

    /* a change waiting in the sector (a rename whose write failed); the
     * entry's in the same sector, after that change is written, fails
     * too (the sector found first: on FAT32 finding it reads the FAT,
     * which writes the waiting change) */
    lba = entry_sector(0, "OLD.BIN");
    CHECK_EQ(entry_sector(0, "RENA.TXT"), lba);
    fill(5000, 7);
    CHECK_EQ(fat_stream_add(&s, data, 5000), 0);
    CHECK(pend_rename(0, "RENA.TXT", "RENB.TXT"));
    host_card_fail_write(lba, 2);
    CHECK_EQ(fat_stream_end(&s, 0, "OLD.BIN", DATE, 0), E_CARD);
    CHECK(host_card_failed());
    host_card_fail_write(0, 0);
    fill(1000, 6);
    CHECK_EQ(fat_write(0, "AFTER3.TXT", data, 1000, DATE, 0), 0);
    CHECK(fsck(file));
    CHECK_EQ(fat_mount(), 0);
    fill(3000, 5);
    CHECK(holds("OLD.BIN", 3000));
    CHECK_EQ(fat_find_in(0, "RENB.TXT", 0, &cluster, &size), 0);
    CHECK_EQ(fat_find_in(0, "RENA.TXT", 0, &cluster, &size), E_NOFILE);
    CHECK_EQ(free_now(), free0 - 2 * clusters_of(1000, bytes));

    /* the entry's write fails and its sector cannot be read back: not
     * known whether the file is the new one, so its new chain is kept
     * (lost clusters, a W line), never given back while the file may
     * point at it */
    host_text_clear();
    fill(5000, 7);
    lba = entry_sector(0, "OLD.BIN");
    host_card_fail_write(lba, 1);
    host_card_fail_read(lba, 2);        /* the first: as the entry is found */
    CHECK_EQ(fat_write(0, "OLD.BIN", data, 5000, DATE, 0), E_CARD);
    CHECK(host_card_failed());
    CHECK(host_card_read_failed());
    host_card_fail_write(0, 0);
    host_card_fail_read(0, 0);
    CHECK(host_text_has("disk check"));
    fill(3000, 5);
    CHECK(holds("OLD.BIN", 3000));

    /* a card that says the entry's write failed though it was done: the
     * file is the new one, its old chain given back (nothing lost or
     * doubly used: fsck) */
    CHECK(make_image(file, mkfs, kbytes));
    CHECK_EQ(fat_mount(), 0);
    fill(3000, 5);
    CHECK_EQ(fat_write(0, "OLD.BIN", data, 3000, DATE, 0), 0);
    free0 = free_now();
    fill(5000, 7);
    host_card_fail_write(entry_sector(0, "OLD.BIN"), 1);
    host_card_fail_written(1);
    CHECK_EQ(fat_write(0, "OLD.BIN", data, 5000, DATE, 0), 0);
    CHECK(host_card_failed());
    host_card_fail_write(0, 0);
    host_card_fail_written(0);
    CHECK(holds("OLD.BIN", 5000));
    CHECK(fsck(file));
    CHECK_EQ(fat_mount(), 0);
    CHECK(holds("OLD.BIN", 5000));
    CHECK_EQ(free_now(), free0 + clusters_of(3000, bytes) - clusters_of(5000, bytes));

    /* and written once the card works */
    fill(5000, 7);
    CHECK_EQ(fat_write(0, "OLD.BIN", data, 5000, DATE, 0), 0);
    CHECK(holds("OLD.BIN", 5000));
    CHECK(fsck(file));
}

/* An append as the card fails: the error, and the file as it was (its
 * size, its data, its clusters), or, 0, the file appended to; never the
 * size in the cache and another on the card, nor clusters lost.
 * - The entry's write (the new size) fails: before, the change stayed to
 *   be written by the next call: the append said failed was done after
 *   all (written twice if the caller tried again).
 * - A new cluster is marked used and then cannot be linked to the file
 *   (a read error on the FAT sector of the file's last cluster): before,
 *   it was lost (in no chain, not given back). */
static void test_append_error(const char *file, const char *mkfs, int kbytes)
{
    uint32_t cluster, size, clusters, bytes, free0, last;
    int r, hit = 0;

    if (!make_image(file, mkfs, kbytes)) {
        CHECK(!"mkfs.vfat made an image");
        return;
    }
    CHECK_EQ(fat_mount(), 0);
    fat_size(&clusters, &bytes);
    fill(8000, 3);
    CHECK_EQ(fat_write(0, "LOG.TXT", data, 3000, DATE, 0), 0);
    free0 = free_now();
    host_card_fail_write(entry_sector(0, "LOG.TXT"), 1);
    CHECK_EQ(fat_append(0, "LOG.TXT", data + 3000, 5000, DATE, 0), E_CARD);
    CHECK(host_card_failed());
    host_card_fail_write(0, 0);
    CHECK(holds("LOG.TXT", 3000));
    CHECK_EQ(fat_write(0, "AFTER.TXT", data, 1000, DATE, 0), 0);
    CHECK(holds("LOG.TXT", 3000));
    CHECK(fsck(file));
    CHECK_EQ(fat_mount(), 0);
    CHECK(holds("LOG.TXT", 3000));
    CHECK_EQ(free_now(), free0 - clusters_of(1000, bytes));
    CHECK_EQ(fat_append(0, "LOG.TXT", data + 3000, 5000, DATE, 0), 0);
    CHECK(holds("LOG.TXT", 8000));
    CHECK(fsck(file));

    /* the read error at the nth read of the last cluster's FAT sector; the
     * new clusters (from 1000) in another FAT sector */
    for (uint32_t nth = 1; nth <= 4; nth++) {
        CHECK(make_image(file, mkfs, kbytes));
        CHECK_EQ(fat_mount(), 0);
        hint = 2;                       /* the file at the start, as on a new card */
        CHECK_EQ(fat_write(0, "LOG.TXT", data, 3000, DATE, 0), 0);
        CHECK_EQ(fat_find_in(0, "LOG.TXT", 0, &cluster, &size), 0);
        for (last = cluster; !next(last, &cluster) && cluster; last = cluster)
            ;
        hint = 1000;
        CHECK(fat_sector_of(hint, 0) != fat_sector_of(last, 0));
        cache_drop();
        host_card_fail_read(fat_sector_of(last, 0), nth);
        r = fat_append(0, "LOG.TXT", data + 3000, 5000, DATE, 0);
        hit += host_card_read_failed();
        host_card_fail_read(0, 0);
        CHECK(r == 0 || r == E_CARD);
        CHECK(holds("LOG.TXT", r ? 3000 : 8000));
        CHECK_EQ(fat_write(0, "AFTER.TXT", data, 1000, DATE, 0), 0);
        CHECK(fsck(file));
        CHECK_EQ(fat_mount(), 0);
        CHECK(holds("LOG.TXT", r ? 3000 : 8000));
    }
    CHECK(hit >= 2);                    /* as the file is followed, and as a new cluster is linked */
}

/* FAT32: the write of the FSInfo sector (its free count set to unknown)
 * fails as a directory is made or a file appended to: done all the same,
 * 0. The free count is a hint that no one may take as true without
 * checking it; the directory, its entry written, is there (before,
 * fat_mkdir said it had failed, and fat_append that the data had not been
 * added, though both were done). The FSInfo sector stays to be written
 * with the next write-back, as any. */
static void test_fsinfo_error(const char *file, const char *mkfs, int kbytes)
{
    uint32_t c, d, size, free0, clusters, bytes;
    int r;

    if (!make_image(file, mkfs, kbytes)) {
        CHECK(!"mkfs.vfat made an image");
        return;
    }
    CHECK_EQ(fat_mount(), 0);
    CHECK(v.fsinfo_lba);
    host_card_fail_write(v.fsinfo_lba, 1);
    CHECK_EQ(fat_mkdir(0, "NEWDIR", DATE, 0, &d), 0);
    CHECK(host_card_failed());
    host_card_fail_write(0, 0);
    CHECK_EQ(fat_find_in(0, "NEWDIR", 1, &c, &size), 0);
    CHECK_EQ(c, d);

    fill(3000, 5);
    CHECK_EQ(fat_write(0, "LOG.TXT", data, 1000, DATE, 0), 0);
    host_card_fail_write(v.fsinfo_lba, 1);
    CHECK_EQ(fat_append(0, "LOG.TXT", data + 1000, 2000, DATE, 0), 0);
    CHECK(host_card_failed());
    host_card_fail_write(0, 0);
    CHECK(holds("LOG.TXT", 3000));
    CHECK_EQ(fat_write(d, "IN.TXT", data, 1000, DATE, 0), 0);
    CHECK(fsck(file));
    CHECK_EQ(fat_mount(), 0);
    CHECK_EQ(fat_find_in(0, "NEWDIR", 1, &c, &size), 0);
    CHECK_EQ(c, d);
    CHECK(holds_in(d, "IN.TXT", 1000));
    CHECK(holds("LOG.TXT", 3000));

    /* a file replaced and one deleted, their old clusters given back (the
     * FAT written), then the FSInfo write fails: 0, not E_NOTFREED, and
     * no "old space not freed" W line from fat_done(): nothing is (before,
     * both said so and asked for a disk check that had nothing to mend) */
    fat_size(&clusters, &bytes);
    free0 = free_now();
    fill(5000, 7);
    host_card_fail_write(v.fsinfo_lba, 1);
    r = fat_write(0, "LOG.TXT", data, 5000, DATE, 0);
    CHECK(host_card_failed());
    host_card_fail_write(0, 0);
    CHECK_EQ(r, 0);
    host_text_clear();
    CHECK_EQ(fat_done(r), 0);
    CHECK(!host_text_has("disk check"));
    CHECK(holds("LOG.TXT", 5000));
    host_card_fail_write(v.fsinfo_lba, 1);
    r = fat_delete(d, "IN.TXT");
    CHECK(host_card_failed());
    host_card_fail_write(0, 0);
    CHECK_EQ(r, 0);
    CHECK_EQ(fat_find_in(d, "IN.TXT", 0, &c, &size), E_NOFILE);
    CHECK(fsck(file));
    CHECK_EQ(fat_mount(), 0);
    CHECK(holds("LOG.TXT", 5000));
    CHECK_EQ(free_now(), free0 + clusters_of(3000, bytes) - clusters_of(5000, bytes) +
                         clusters_of(1000, bytes));
}

/* directory @d's clusters, @n of them, the first's "." and ".." kept,
 * all deleted entries: no end mark. 1 if written. */
static int no_end(uint32_t d, uint32_t n)
{
    uint32_t c = d;

    for (uint32_t k = 0; k < n; k++) {
        for (uint32_t i = 0; i < v.spc; i++) {
            if (sd_read(cluster_lba(c) + i, 1, back))
                return 0;
            for (int e = k || i ? 0 : 2; e < 16; e++)
                memset(back + 32 * e, 0xE5, 32);
            if (sd_write(cluster_lba(c) + i, 1, back))
                return 0;
        }
        if (k + 1 < n && (next(c, &c) || !c))
            return 0;
    }
    return 1;
}

/* the same, every entry a file's (empty, of one name): no free one */
static int all_used(uint32_t d, uint32_t n)
{
    uint32_t c = d;

    for (uint32_t k = 0; k < n; k++) {
        for (uint32_t i = 0; i < v.spc; i++) {
            if (sd_read(cluster_lba(c) + i, 1, back))
                return 0;
            for (int e = k || i ? 0 : 2; e < 16; e++) {
                memset(back + 32 * e, 0, 32);
                memcpy(back + 32 * e, "USED    DAT\x20", 12);
            }
            if (sd_write(cluster_lba(c) + i, 1, back))
                return 0;
        }
        if (k + 1 < n && (next(c, &c) || !c))
            return 0;
    }
    return 1;
}

/* A directory whose cluster chain loops (its cluster linked to itself)
 * with no end mark in it: the walk stops at 4096 sectors (2 MiB, the most
 * a directory can hold) with E_CHAIN, as dir_slot does; before, it ended
 * as at the directory's end: "no such file" (a mkdir then made another
 * in the broken directory) and a listing that looked whole. A directory
 * of exactly 4096 sectors, its chain whole, ends as before. */
static void test_dir_loop(const char *file, const char *mkfs, int kbytes)
{
    uint32_t d, c, f, size, n, made = 0;

    if (!make_image(file, mkfs, kbytes)) {
        CHECK(!"mkfs.vfat made an image");
        return;
    }
    CHECK_EQ(fat_mount(), 0);
    CHECK_EQ(fat_mkdir(0, "LOOP", DATE, 0, &d), 0);
    CHECK(no_end(d, 1));
    CHECK_EQ(fat_set(d, d), 0);
    CHECK_EQ(write_back(), 0);
    cache_drop();
    CHECK_EQ(fat_find_in(d, "X.TXT", 0, &f, &size), E_CHAIN);
    CHECK_EQ(fat_find_in(d, "SUB", 1, &f, &size), E_CHAIN);
    listed = 0;
    CHECK_EQ(fat_dir(d, count_entry, "X.TXT"), E_CHAIN);
    fill(10, 1);
    CHECK_EQ(fat_mkdir(d, "SUB", DATE, 0, &f), E_CHAIN);
    CHECK_EQ(fat_write(d, "X.TXT", data, 10, DATE, 0), E_CHAIN);
    CHECK_EQ(fat_append(d, "X.TXT", data, 10, DATE, 0), E_CHAIN);
    CHECK_EQ(fat_delete(d, "X.TXT"), E_CHAIN);
    CHECK_EQ(fat_rename(d, "X.TXT", "Y.TXT"), E_CHAIN);

    /* 4096 sectors exactly */
    CHECK(make_image(file, mkfs, kbytes));
    CHECK_EQ(fat_mount(), 0);
    CHECK_EQ(fat_mkdir(0, "BIG", DATE, 0, &d), 0);
    n = 4096 / v.spc;
    c = d;
    for (uint32_t k = 1; k < n; k++)
        made += !alloc(c, &c);
    CHECK_EQ(made, n - 1);
    CHECK_EQ(write_back(), 0);
    CHECK(no_end(d, n));
    cache_drop();
    CHECK_EQ(fat_find_in(d, "X.TXT", 0, &f, &size), E_NOFILE);
    listed = 0;
    CHECK_EQ(fat_dir(d, count_entry, "X.TXT"), 0);
    CHECK_EQ(fat_write(d, "X.TXT", data, 10, DATE, 0), 0);
    CHECK(holds_in(d, "X.TXT", 10));
    CHECK_EQ(fat_delete(d, "X.TXT"), 0);
    CHECK_EQ(fat_find_in(d, "X.TXT", 0, &f, &size), E_NOFILE);
    CHECK(fsck(file));
}

/* fat_mkdir_n: a folder made for @entries entries holds that many (less
 * "." and "..") on 512-byte clusters, where fat_mkdir's one cluster holds
 * 14 (int16.1: \SHACKBOX's 15 folders did not fit); its chain is as long
 * as asked, capped; one found is not changed; fsck is happy */
static uint32_t chain_len(uint32_t c)
{
    uint32_t n = 0;

    while (c && n < 100000) {
        n++;
        if (next(c, &c))
            return 0;
    }
    return n;
}

static void test_mkdir_n(const char *file, const char *mkfs, int kbytes)
{
    char name[13];
    uint32_t d, one, again, n, per;
    int r = 0;

    if (!make_image(file, mkfs, kbytes)) {
        CHECK(!"mkfs.vfat made an image");
        return;
    }
    CHECK_EQ(fat_mount(), 0);
    per = v.spc * 16;
    CHECK_EQ(fat_mkdir_n(0, "WIDE", 64, DATE, 0, &d), 0);
    CHECK_EQ(chain_len(d), (64 + per - 1) / per);
    fill(10, 3);
    for (n = 0; n < 2000 && !(r = fat_mkdir(d, (format(name, sizeof name, "D%u", (unsigned)n), name),
                                            DATE, 0, &one)) &&
                chain_len(d) == (64 + per - 1) / per; n++)
        ;
    CHECK_EQ(r, 0);
    CHECK_EQ(n, (64 + per - 1) / per * per - 2);       /* all of its chain used, then one more */
    CHECK_EQ(chain_len(d), (64 + per - 1) / per + 1);
    CHECK(n >= 62);
    CHECK_EQ(fat_mkdir(0, "NARROW", DATE, 0, &one), 0);
    CHECK_EQ(chain_len(one), 1);
    CHECK_EQ(fat_mkdir_n(0, "WIDE", 640, DATE, 0, &again), 0);  /* found: as it was */
    CHECK_EQ(again, d);
    CHECK_EQ(fat_mkdir_n(0, "HUGE", 100000, DATE, 0, &one), 0);
    CHECK_EQ(chain_len(one), FAT_MKDIR_MAX_CLUSTERS);  /* capped */
    CHECK_EQ(fat_write(one, "X.TXT", data, 10, DATE, 0), 0);
    CHECK(holds_in(one, "X.TXT", 10));
    CHECK(fsck(file));
}

/* files NAME0.EXT .. of 10 bytes (data[]'s) made in @dir until it holds
 * @entries entries, "." and ".." counted: 1 if all were made */
static int fill_dir(uint32_t dir, const char *ext, uint32_t from, uint32_t to)
{
    char name[13];
    int r;

    for (uint32_t i = from; i < to; i++) {
        format(name, sizeof name, "A%u.%s", (unsigned)i, ext);
        if ((r = fat_write(dir, name, data, 10, DATE, 0))) {
            printf("test_fat: %s: %s\n", name, error_name(r));
            return 0;
        }
    }
    return 1;
}

static int all_there(uint32_t dir, const char *ext, uint32_t from, uint32_t to)
{
    char name[13];

    for (uint32_t i = from; i < to; i++) {
        format(name, sizeof name, "A%u.%s", (unsigned)i, ext);
        if (!holds_in(dir, name, 10)) {
            printf("test_fat: %s is not as it was written\n", name);
            return 0;
        }
    }
    return 1;
}

/* The online update in a folder of one cluster, as a PC makes it: with
 * 4 KB clusters it holds 128 entries. \IC-705\APPS has 46 apps, an update
 * keeps the 46 before it (.PBI), and the next one's 46 come beside them
 * (.NBI): the 35th was E_DIRFULL ("card error -13"), at every try. */
static void test_update_folder(void)
{
    uint32_t d, bytes, clusters;

    if (!make_image("card16.img", "mkfs.vfat -C -F 16 -s 8", 32768)) {
        CHECK(!"mkfs.vfat made an image");
        return;
    }
    CHECK_EQ(fat_mount(), 0);
    fat_size(&clusters, &bytes);
    CHECK_EQ(bytes, 4096);
    CHECK_EQ(fat_mkdir(0, "APPS", DATE, 0, &d), 0);
    fill(10, 3);
    CHECK(fill_dir(d, "BIN", 0, 46));
    CHECK(fill_dir(d, "PBI", 0, 46));
    CHECK_EQ(chain_len(d), 1);
    CHECK(fill_dir(d, "NBI", 0, 46));
    CHECK_EQ(chain_len(d), 2);
    CHECK(all_there(d, "BIN", 0, 46));
    CHECK(all_there(d, "PBI", 0, 46));
    CHECK(all_there(d, "NBI", 0, 46));
    CHECK(fsck("card16.img"));
}

/* A full folder gets a cluster more: for a new file, one appended to and
 * a folder; the files before it stay, no cluster is lost, and it is the
 * same after mounting afresh. What needs no new entry works in a full
 * folder without one. */
static void test_dir_grows(const char *file, const char *mkfs, int kbytes)
{
    uint32_t d, sub, f, size, free0, per, full;

    if (!make_image(file, mkfs, kbytes)) {
        CHECK(!"mkfs.vfat made an image");
        return;
    }
    CHECK_EQ(fat_mount(), 0);
    per = v.spc * 16;
    full = per - 2;
    CHECK_EQ(fat_mkdir(0, "D", DATE, 0, &d), 0);
    fill(10, 3);
    CHECK(fill_dir(d, "DAT", 0, full));
    CHECK_EQ(chain_len(d), 1);

    /* full to its last entry: no new entry needed, so it stays one cluster */
    free0 = free_now();
    CHECK_EQ(fat_rename(d, "A0.DAT", "B0.DAT"), 0);
    CHECK_EQ(fat_rename(d, "B0.DAT", "A0.DAT"), 0);
    CHECK_EQ(fat_rename(d, "NONE.DAT", "B0.DAT"), E_NOFILE);
    CHECK_EQ(fat_delete(d, "NONE.DAT"), E_NOFILE);
    CHECK_EQ(fat_write(d, "A1.DAT", data, 10, DATE, 0), 0);
    CHECK_EQ(chain_len(d), 1);
    CHECK_EQ(free_now(), free0);

    /* a new file: a cluster for the folder and one for the file */
    CHECK_EQ(fat_write(d, "NEW.DAT", data, 10, DATE, 0), 0);
    CHECK_EQ(chain_len(d), 2);
    CHECK_EQ(free_now(), free0 - 2);
    CHECK(holds_in(d, "NEW.DAT", 10));
    CHECK(all_there(d, "DAT", 0, full));
    CHECK(fsck(file));

    /* full again: a file made by fat_append, its data in it */
    CHECK(fill_dir(d, "TXT", 0, per - 1));
    CHECK_EQ(chain_len(d), 2);
    CHECK_EQ(fat_append(d, "LOG.CSV", data, 4, DATE, 0), 0);
    CHECK_EQ(chain_len(d), 3);
    CHECK_EQ(fat_append(d, "LOG.CSV", data + 4, 6, DATE, 0), 0);
    CHECK(holds_in(d, "LOG.CSV", 10));
    CHECK(fsck(file));

    /* and again: a folder */
    CHECK(fill_dir(d, "BIN", 0, per - 1));
    CHECK_EQ(chain_len(d), 3);
    CHECK_EQ(fat_mkdir(d, "SUB", DATE, 0, &sub), 0);
    CHECK_EQ(chain_len(d), 4);
    CHECK_EQ(fat_find_in(d, "SUB", 1, &f, &size), 0);
    CHECK_EQ(f, sub);
    CHECK_EQ(fat_write(sub, "IN.DAT", data, 10, DATE, 0), 0);

    CHECK(fsck(file));
    CHECK_EQ(fat_mount(), 0);
    cache_drop();
    CHECK(all_there(d, "DAT", 0, full));
    CHECK(all_there(d, "TXT", 0, per - 1));
    CHECK(all_there(d, "BIN", 0, per - 1));
    CHECK(holds_in(d, "NEW.DAT", 10));
    CHECK(holds_in(d, "LOG.CSV", 10));
    CHECK(holds_in(sub, "IN.DAT", 10));

    /* what cannot grow: the most a folder can hold (4096 sectors) and a
     * chain with no end mark (its last cluster marked free), both left
     * as they are */
    {
        uint32_t c, n = 4096 / v.spc, made = 0;

        CHECK_EQ(fat_mkdir(0, "BIG", DATE, 0, &d), 0);
        c = d;
        for (uint32_t k = 1; k < n; k++)
            made += !alloc(c, &c);
        CHECK_EQ(made, n - 1);
        CHECK_EQ(write_back(), 0);
        CHECK(all_used(d, n));
        cache_drop();
        free0 = free_now();
        CHECK_EQ(fat_write(d, "NEW.DAT", data, 10, DATE, 0), E_DIRFULL);
        CHECK_EQ(chain_len(d), n);
        CHECK_EQ(free_now(), free0);

        CHECK_EQ(fat_mkdir(0, "BROKEN", DATE, 0, &d), 0);
        CHECK(all_used(d, 1));
        CHECK_EQ(fat_set(d, 0), 0);
        CHECK_EQ(write_back(), 0);
        cache_drop();
        CHECK_EQ(fat_write(d, "NEW.DAT", data, 10, DATE, 0), E_CHAIN);
        CHECK_EQ(fat_get(d, &c), 0);
        CHECK_EQ(c, 0);
    }
}

/* A folder grown with the card's power gone, or one write failing, at
 * each write of it: every file that was there is still there and whole,
 * the folder shows no entry nobody made, the disk check finds lost
 * clusters at most (after a failed write: nothing), and the same file
 * goes in at the next try. A card with no free cluster: E_FULL, nothing
 * changed. */
static int entries_n;

static void count_all(const char *name, uint32_t size, int is_dir, void *ctx)
{
    (void)name;
    (void)size;
    (void)is_dir;
    (void)ctx;
    entries_n++;
}

static void test_grow_error(const char *file, const char *mkfs, int kbytes)
{
    uint32_t d, f, size, full, c;
    uint8_t *start;
    long k, total = 0;
    int r, before;

    if (!make_image(file, mkfs, kbytes)) {
        CHECK(!"mkfs.vfat made an image");
        return;
    }
    CHECK_EQ(fat_mount(), 0);
    full = v.spc * 16 - 2;
    CHECK_EQ(fat_mkdir(0, "D", DATE, 0, &d), 0);
    fill(10, 3);
    CHECK(fill_dir(d, "DAT", 0, full));
    /* the next free clusters hold old data, as on a card in use: only a
     * zeroed cluster is an empty piece of a folder */
    memset(back, 'a', v.spc * 512);
    for (c = hint; c < hint + 4; c++)
        CHECK_EQ(sd_write(cluster_lba(c), v.spc, back), 0);
    entries_n = 0;
    CHECK_EQ(fat_dir(d, count_all, 0), 0);
    before = entries_n;
    CHECK_EQ(write_back(), 0);
    start = malloc(image_size);
    memcpy(start, image, image_size);

    for (int cut = 0; cut < 2; cut++) {
        for (k = 0; k < 100; k++) {
            uint32_t was = hint;

            memcpy(image, start, image_size);
            cache_drop();
            CHECK_EQ(fat_mount(), 0);
            if (cut) {
                host_card_cut_after(k);
            } else {
                host_card_fail_one(k);
            }
            r = fat_write(d, "NEW.DAT", data, 10, DATE, 0);
            total = host_card_writes();
            host_card_cut_after(-1);    /* and no write error */
            if (cut) {                  /* the radio started again */
                dirty = 0;
                cache_valid = 0;
            }
            CHECK_EQ(fat_mount(), 0);
            CHECK(all_there(d, "DAT", 0, full));
            entries_n = 0;
            CHECK_EQ(fat_dir(d, count_all, 0), 0);
            CHECK_EQ(entries_n, before + !fat_find_in(d, "NEW.DAT", 0, &f, &size));
            if (!r)
                CHECK(holds_in(d, "NEW.DAT", 10));
            CHECK_EQ(fat_write(d, "NEW.DAT", data, 10, DATE, 0), 0);
            CHECK(holds_in(d, "NEW.DAT", 10));
            CHECK(all_there(d, "DAT", 0, full));
            CHECK_EQ(chain_len(d), 2);
            if (!cut)
                CHECK(fsck(file));
            hint = was;
            if (total <= k)
                break;                  /* the whole of it went before the fault */
        }
        CHECK(k > 5);
        CHECK(k < 100);
        printf("test_fat: %s: a full folder grown, %s at each of %ld writes\n", file,
               cut ? "power cut" : "write error", k);
    }

    /* no free cluster for it */
    memcpy(image, start, image_size);
    cache_drop();
    CHECK_EQ(fat_mount(), 0);
    CHECK_EQ(fat_delete(d, "A0.DAT"), 0);
    while (!alloc(0, &c))
        ;
    CHECK_EQ(write_back(), 0);
    CHECK_EQ(fat_write(d, "E0.DAT", data, 0, DATE, 0), 0);      /* empty: the free entry */
    CHECK_EQ(fat_write(d, "E1.DAT", data, 0, DATE, 0), E_FULL);
    CHECK_EQ(chain_len(d), 1);
    CHECK(all_there(d, "DAT", 1, full));
    free(start);
}

/* fat_read_at: a file read a part at a time, never loaded whole (the
 * console's get): every part matches the file, in order, backwards and
 * at random, over cluster ends and through a fragmented chain; parts past
 * the end, an odd offset, a chain shorter than its size and a card error
 * refused, and a retry after the error reads right */
static void test_read_at(const char *file, const char *mkfs, int kbytes)
{
    static uint8_t part[8 * 1024 + 512] __attribute__((aligned(4)));
    uint32_t f, g, size, gsize, at, clusters, bytes;
    struct fat_reader r;
    int bad = 0;

    if (!make_image(file, mkfs, kbytes)) {
        CHECK(!"mkfs.vfat made an image");
        return;
    }
    CHECK_EQ(fat_mount(), 0);
    fat_size(&clusters, &bytes);
    /* two files grown in turn: each one's chain jumps over the other's */
    fill(sizeof data, 9);
    for (at = 0; at < 40 * 1024; at += 1500) {
        CHECK_EQ(fat_append(0, "FRAG.TXT", data + at, 1500, DATE, 0), 0);
        CHECK_EQ(fat_append(0, "OTHER.TXT", data, 700, DATE, 0), 0);
    }
    CHECK_EQ(fat_find_in(0, "FRAG.TXT", 0, &f, &size), 0);
    CHECK_EQ(size, at);
    fat_reader_open(&r, f, size);
    /* in order, a part of each length from 1 byte to over a cluster */
    {
        uint32_t lens[] = { 512, 1, 1024, 4096, 511, 513, 8192, 2048 };

        for (uint32_t o = 0, i = 0; o < size; i++) {
            uint32_t n = lens[i % 8], k = n < size - o ? n : size - o;

            if (fat_read_at(&r, o, part, k) || memcmp(part, data + o, k))
                bad++;
            o += (k + 511) / 512 * 512;
        }
        CHECK_EQ(bad, 0);
    }
    /* backwards, a sector at a time */
    for (int32_t o = (int32_t)((size - 1) / 512 * 512); o >= 0; o -= 512) {
        uint32_t k = size - o < 512 ? size - o : 512;

        if (fat_read_at(&r, (uint32_t)o, part, k) || memcmp(part, data + o, k))
            bad++;
    }
    CHECK_EQ(bad, 0);
    /* at random */
    srand(7);
    for (int i = 0; i < 300; i++) {
        uint32_t o = (uint32_t)rand() % size / 512 * 512, k = 1 + (uint32_t)rand() % 8192;

        if (k > size - o)
            k = size - o;
        if (fat_read_at(&r, o, part, k) || memcmp(part, data + o, k))
            bad++;
    }
    CHECK_EQ(bad, 0);
    /* the last part to the byte, and nothing past the end */
    CHECK_EQ(fat_read_at(&r, (size - 1) / 512 * 512, part, size - (size - 1) / 512 * 512), 0);
    CHECK_EQ(fat_read_at(&r, size - 1 - (size - 1) % 512, part, size % 512 + 1 + 512), E_TOOBIG);
    CHECK_EQ(fat_read_at(&r, size + 512, part, 0), E_TOOBIG);
    CHECK_EQ(fat_read_at(&r, 100, part, 10), E_TOOBIG);     /* not a sector's start */
    CHECK_EQ(fat_read_at(&r, 0, part, 0xFFFFFFFFu), E_TOOBIG);
    /* a size longer than the chain (a damaged entry): E_CHAIN, not data
     * from clusters that are not the file's */
    CHECK_EQ(fat_find_in(0, "OTHER.TXT", 0, &g, &gsize), 0);
    fat_reader_open(&r, g, gsize + 4 * bytes);
    CHECK_EQ(fat_read_at(&r, (gsize + 2 * bytes) / 512 * 512, part, 512), E_CHAIN);
    CHECK_EQ(fat_read_at(&r, 0, part, 512), 0);             /* back to the start: fine */
    CHECK(!memcmp(part, data, 512));
    /* a card error on the way: the error, then a retry reads right */
    fat_reader_open(&r, f, size);
    cache_drop();
    host_card_fail_read(fat_sector_of(f, 0), 1);
    CHECK_EQ(fat_read_at(&r, (size - 1) / 512 * 512, part, 1), E_CARD);
    CHECK(host_card_read_failed());
    host_card_fail_read(0, 0);
    CHECK_EQ(fat_read_at(&r, (size - 1) / 512 * 512, part, 1), 0);
    CHECK_EQ(part[0], data[(size - 1) / 512 * 512]);
    /* an empty file reads nothing, and nothing more */
    CHECK_EQ(fat_write(0, "EMPTY.TXT", data, 0, DATE, 0), 0);
    CHECK_EQ(fat_find_in(0, "EMPTY.TXT", 0, &g, &gsize), 0);
    fat_reader_open(&r, g, gsize);
    CHECK_EQ(fat_read_at(&r, 0, part, 0), 0);
    CHECK_EQ(fat_read_at(&r, 0, part, 1), E_TOOBIG);
    CHECK(fsck(file));
}

int main(void)
{
    test_read_at("card16.img", "mkfs.vfat -C -F 16", 32768);
    test_read_at("card32.img", "mkfs.vfat -C -F 32 -s 1", 66000);
    test_volume("card16.img", "mkfs.vfat -C -F 16", 32768, "FAT16");
    test_volume("card32.img", "mkfs.vfat -C -F 32 -s 1", 66000, "FAT32");
    test_write_back_error("card16.img", "mkfs.vfat -C -F 16", 32768);
    test_write_back_error("card32.img", "mkfs.vfat -C -F 32 -s 1", 66000);
    test_chain_read_error("card16.img", "mkfs.vfat -C -F 16", 32768);
    test_chain_read_error("card32.img", "mkfs.vfat -C -F 32 -s 1", 66000);
    test_mount_pending("mkfs.vfat -C -F 16 -i 1111AAAA", "mkfs.vfat -C -F 16 -i 2222BBBB", 32768);
    test_mount_pending("mkfs.vfat -C -F 32 -s 1 -i 1111AAAA", "mkfs.vfat -C -F 32 -s 1 -i 2222BBBB",
                       66000);
    test_delete_error("card16.img", "mkfs.vfat -C -F 16", 32768);
    test_delete_error("card32.img", "mkfs.vfat -C -F 32 -s 1", 66000);
    test_rename_error("card16.img", "mkfs.vfat -C -F 16", 32768);
    test_rename_error("card32.img", "mkfs.vfat -C -F 32 -s 1", 66000);
    test_mkdir_error("card16.img", "mkfs.vfat -C -F 16", 32768);
    test_mkdir_error("card32.img", "mkfs.vfat -C -F 32 -s 1", 66000);
    test_entry_error("card16.img", "mkfs.vfat -C -F 16", 32768);
    test_entry_error("card32.img", "mkfs.vfat -C -F 32 -s 1", 66000);
    test_append_error("card16.img", "mkfs.vfat -C -F 16", 32768);
    test_append_error("card32.img", "mkfs.vfat -C -F 32 -s 1", 66000);
    test_fsinfo_error("card32.img", "mkfs.vfat -C -F 32 -s 1", 66000);   /* FAT16 has none */
    test_dir_loop("card16.img", "mkfs.vfat -C -F 16", 32768);
    test_dir_loop("card32.img", "mkfs.vfat -C -F 32 -s 1", 66000);
    test_mkdir_n("card16.img", "mkfs.vfat -C -F 16", 32768);
    test_mkdir_n("card32.img", "mkfs.vfat -C -F 32 -s 1", 66000);
    test_update_folder();
    test_dir_grows("card16.img", "mkfs.vfat -C -F 16", 32768);
    test_dir_grows("card32.img", "mkfs.vfat -C -F 32 -s 1", 66000);
    test_grow_error("card16.img", "mkfs.vfat -C -F 16", 32768);
    test_grow_error("card32.img", "mkfs.vfat -C -F 32 -s 1", 66000);
    return check_done("test_fat");
}
