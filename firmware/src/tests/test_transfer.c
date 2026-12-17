/* remote/transfer.c's put on card images in RAM (mkfs.vfat, FAT16 and
 * FAT32), as the console runs it: a BOOT.BIN or APP.BIN bigger than the
 * staging area (beta.2's APP.BIN is 1698496 bytes, STAGE_MAX 1572864)
 * goes to the card a piece at a time and replaces the old file only if
 * its header and CRCs are right; a bad one leaves the old file and no
 * clusters behind. Then a power cut at each card write of a big APP.BIN
 * put: a valid APP.BIN (the old or the new) is on the card after every
 * one. Then a card write error at each write after the new entry's,
 * as the old file's clusters are given back: the new file is whole and
 * the put says so, and says the old space was not freed (FAT32's FSInfo
 * write, the free count only a hint, not: nothing is); rm the same. */
#include <stdio.h>
#include <stdlib.h>
#include "host.h"
#include "board.h"

/* the staging area: RAM here, not the radio's address */
static uint8_t stage[STAGE_MAX] __attribute__((aligned(4)));
#undef STAGE
#define STAGE stage

#include "../fs/fat.c"
#include "../remote/card.c"
/* its RAM addresses as 32-bit numbers: not pointers on a 64-bit PC, and
 * not used here (load, shot) */
#pragma GCC diagnostic ignored "-Wpointer-to-int-cast"
#pragma GCC diagnostic ignored "-Wint-to-pointer-cast"
#include "../remote/transfer.c"

#define BIG    1698496u                 /* beta.2's APP.BIN */
#define SMALL  100000u

char __image_start[4], __bss_end[4];    /* the program running: not in the way */

/* ------------------------------------------------- the card, the port */

static uint8_t *image;
static long image_size;
static long writes;                     /* sd_write calls so far */
static long cut_at = -1;                /* the power goes at this write: it and all after are lost */
static long fail_one = -1;              /* this write alone fails */
#define LOGGED 200000
static uint32_t wrote[LOGGED];          /* the first sector of each write */

int sd_init(void)
{
    return 0;
}

int sd_is_sdhc(void)
{
    return 1;
}

int sd_read(uint32_t sector, uint32_t count, void *buffer)
{
    if (!image || (sector + count) * 512 > (uint32_t)image_size)
        return E_CARD;
    memcpy(buffer, image + sector * 512, count * 512);
    return 0;
}

int sd_write(uint32_t sector, uint32_t count, const void *buffer)
{
    long w = writes++;

    if (w < LOGGED)
        wrote[w] = sector;
    if (cut_at >= 0 && w >= cut_at)
        return E_CARD;                  /* no power: nothing reaches the card */
    if (w == fail_one)
        return E_CARD;                  /* a write error: this one only */
    if (!image || (sector + count) * 512 > (uint32_t)image_size)
        return E_CARD;
    memcpy(image + sector * 512, buffer, count * 512);
    return 0;
}

static const uint8_t *feed;             /* what the host sends after "ready" */
static uint32_t feed_left;

int remote_read(void *p, int n)
{
    uint32_t k = (uint32_t)n < feed_left ? (uint32_t)n : feed_left;

    if (k > 4096)
        k = 4096;                       /* a USB packet's worth or so */
    memcpy(p, feed, k);
    feed += k;
    feed_left -= k;
    return (int)k;
}

int remote_open(void)
{
    return 1;
}

int remote_send(const void *p, int n)
{
    return n;
}

void remote_event(enum remote_event e, const char *fmt, ...)
{
}

uint32_t parse_number(const char *s, int base, int *ok)
{
    char *end;
    unsigned long v = strtoul(s, &end, base);

    *ok = *s && !*end;
    return (uint32_t)v;
}

int same_text(const char *a, const char *b)
{
    return host_same(a, b);
}

/* ------------------------------------------------------------ helpers */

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
    return 1;
}

/* the image back to its file, then fsck.fat on it: 1 if clean (what it
 * found printed) */
static int fsck(const char *file)
{
    char cmd[200];
    FILE *fp = fopen(file, "wb");

    fwrite(image, 1, image_size, fp);
    fclose(fp);
    format(cmd, sizeof cmd, "fsck.fat -n %s >fsck.out 2>&1 || { cat fsck.out; exit 1; }", file);
    return system(cmd) == 0;
}

static uint32_t free_now(void)
{
    uint32_t at = 2, free = 0, clusters, bytes;

    fat_size(&clusters, &bytes);
    for (int turns = 0; at < clusters + 2 && turns < 100000; turns++)
        if (fat_count_free(&at, 100, &free))
            return 0xFFFFFFFFu;
    return free;
}

/* a program as mkboot.py makes it: @n bytes, header first */
static void make_prog(uint8_t *f, uint32_t n, uint32_t load, unsigned seed)
{
    struct header *h = (struct header *)f;

    memset(f, 0, 512);
    for (uint32_t i = 512; i < n; i++)
        f[i] = (uint8_t)(i * 13 + seed + (i >> 9));
    memcpy(h->magic, "IC705SDB", 8);
    h->version = 1;
    h->load = load;
    h->size = n - 512;
    h->entry = load;
    h->image_crc = crc32(f + 512, n - 512);
    h->header_crc = crc32(f, 28);
}

/* "put NAME SIZE CRC" with @n bytes of @d after "ready", polled to the end
 * as the console does; the CRC given is @d's unless @crc is non-zero */
static void put(const char *name, const uint8_t *d, uint32_t n, uint32_t crc)
{
    char nm[13], a1[16], a2[16];
    char *argv[] = { nm, a1, a2 };

    format(nm, sizeof nm, "%s", name);
    format(a1, sizeof a1, "%u", n);
    format(a2, sizeof a2, "%x", crc ? crc : crc32(d, n));
    host_text_clear();
    feed = d;
    feed_left = n;
    cmd_put(3, argv);
    for (long i = 0; transfer_busy() && i < 100000000L; i++)
        transfer_poll();
}

static uint8_t file_a[BIG] __attribute__((aligned(4)));
static uint8_t file_b[BIG] __attribute__((aligned(4)));
static uint8_t bad[BIG] __attribute__((aligned(4)));
static uint8_t back[2 * 1024 * 1024] __attribute__((aligned(4)));

/* \IC-705\@name as BOOT.BIN would load it: there, a valid program, @n
 * bytes, and the same as @want */
static int card_holds(const char *name, const uint8_t *want, uint32_t n)
{
    uint32_t cluster, size;

    if (fat_find_in(ic705_dir, name, 0, &cluster, &size) || size != n)
        return 0;
    if (fat_load(cluster, size, back, sizeof back))
        return 0;
    if (check_header(back, size, APP_MAX))
        return 0;
    return memcmp(back, want, n) == 0;
}

/* the radio after a power cut: nothing cached, the card mounted afresh */
static void restart(void)
{
    cut_at = -1;
    fail_one = -1;
    cache_valid = 0;
    dirty = 0;
    hint = 2;
    memset(&rx, 0, sizeof rx);
    feed_left = 0;
    ic705_dir = 0;
}

/* ---------------------------------------------------------- the tests */

static void test_volume(const char *file, const char *mkfs, int kbytes)
{
    uint32_t d, free0;

    restart();
    if (!make_image(file, mkfs, kbytes)) {
        CHECK(!"mkfs.vfat made an image");
        return;
    }
    CHECK_EQ(fat_mount(), 0);
    CHECK_EQ(fat_mkdir(0, "IC-705", 0x5B87, 0, &d), 0);
    CHECK_EQ(card_open(), 0);
    CHECK(ic705_dir >= 2);

    /* an APP.BIN that fits the staging area, as before */
    make_prog(file_a, SMALL, 0x20100000, 1);
    put("APP.BIN", file_a, SMALL, 0);
    CHECK(host_text_has("ok APP.BIN 100000 bytes written"));
    CHECK(card_holds("APP.BIN", file_a, SMALL));

    /* a big one: streamed, checked, in place */
    make_prog(file_b, BIG, 0x20100000, 2);
    put("APP.BIN", file_b, BIG, 0);
    CHECK(host_text_has("ok APP.BIN 1698496 bytes written"));
    CHECK(card_holds("APP.BIN", file_b, BIG));
    CHECK_EQ(feed_left, 0);
    CHECK(fsck(file));
    free0 = free_now();

    /* its image damaged (the header and the transfer's CRC right): not
     * written, the old one kept, no clusters lost */
    make_prog(bad, BIG, 0x20100000, 3);
    bad[BIG - 1000] ^= 0x40;
    put("APP.BIN", bad, BIG, 0);
    CHECK(host_text_has("image CRC wrong"));
    CHECK(!host_text_has("ok APP.BIN"));
    CHECK(card_holds("APP.BIN", file_b, BIG));
    CHECK_EQ(free_now(), free0);
    CHECK(fsck(file));

    /* no header: refused at the first piece, the rest taken in (not left
     * for the command line) but not written */
    make_prog(bad, BIG, 0x20100000, 4);
    bad[0] = 'X';
    writes = 0;
    put("APP.BIN", bad, BIG, 0);
    CHECK(host_text_has("no IC705SDB header"));
    CHECK_EQ(feed_left, 0);
    CHECK(writes < 10);                 /* nothing of it to the card */
    CHECK(card_holds("APP.BIN", file_b, BIG));
    CHECK_EQ(free_now(), free0);

    /* loading past APP_MAX (BOOT.BIN's place) */
    make_prog(bad, BIG, 0x20600000, 5);
    put("APP.BIN", bad, BIG, 0);
    CHECK(host_text_has("load address out of range"));
    CHECK(card_holds("APP.BIN", file_b, BIG));
    CHECK_EQ(free_now(), free0);

    /* the transfer's CRC wrong */
    make_prog(bad, BIG, 0x20100000, 6);
    put("APP.BIN", bad, BIG, 0x12345678);
    CHECK(host_text_has("CRC"));
    CHECK(!host_text_has("ok APP.BIN"));
    CHECK(card_holds("APP.BIN", file_b, BIG));
    CHECK_EQ(free_now(), free0);
    CHECK(fsck(file));

    /* BOOT.BIN the same way (below BOOT_MAX) */
    make_prog(bad, BIG, 0x20100000, 7);
    put("BOOT.BIN", bad, BIG, 0);
    CHECK(host_text_has("ok BOOT.BIN 1698496 bytes written"));
    CHECK(card_holds("BOOT.BIN", bad, BIG));
    CHECK(fsck(file));

    /* a power cut at each card write of a big APP.BIN put (file_b on the
     * card, file_a the new one), from a radio just started (nothing
     * cached), until a put the power outlasts: the radio restarted
     * finds a valid APP.BIN, the old until the new is whole, then the new */
    {
        uint8_t *base = malloc(image_size);
        long k, olds = 0, news = 0, broken = 0, total = 0;
        int done = 0;

        make_prog(file_a, BIG, 0x20100000, 8);
        memcpy(base, image, image_size);
        for (k = 0; !done && k < 100000; k++) {
            memcpy(image, base, image_size);
            restart();
            CHECK_EQ(card_open(), 0);
            writes = 0;
            cut_at = k;
            put("APP.BIN", file_a, BIG, 0);
            done = writes <= cut_at;    /* the power outlasted it */
            total = writes;
            CHECK(!done || host_text_has("ok APP.BIN 1698496 bytes written"));
            restart();
            if (card_open()) {
                broken++;
                continue;
            }
            if (card_holds("APP.BIN", file_b, BIG))
                olds++;
            else if (card_holds("APP.BIN", file_a, BIG))
                news++;
            else
                broken++;
        }
        printf("test_transfer: %s: a power cut at each of %ld writes: old APP.BIN %ld, "
               "new %ld, neither %ld\n", file, total, olds, news, broken);
        CHECK(done);
        CHECK(k > 4);
        CHECK_EQ(broken, 0);
        CHECK(olds > 0);
        CHECK(news > 0);
        CHECK(fsck(file));              /* the last, uncut: clean */
        memcpy(image, base, image_size);
        restart();
        free(base);
    }

    /* a card write error at each write after the new entry's (the old
     * file's chain given back, FAT32's free count marked unknown), that
     * write alone: the new APP.BIN is on the card and the put says it was
     * written, and that the old one's space was not freed (not when the
     * write is FAT32's FSInfo: nothing is then); then rm */
    {
        static const char *const warn = "warning: card error freeing the old APP.BIN's space";
        uint8_t *base = malloc(image_size);
        uint32_t *seq = malloc(LOGGED * sizeof *seq);
        long last_dir, n, tried = 0, told = 0, hints = 0;
        uint32_t dir_lba;

        make_prog(file_a, BIG, 0x20100000, 9);
        memcpy(base, image, image_size);
        for (int rm = 0; rm < 2; rm++) {
            char nm[] = "APP.BIN";
            char *argv[] = { nm };

            /* the writes, none failing: the entry's the last in the folder */
            memcpy(image, base, image_size);
            restart();
            CHECK_EQ(card_open(), 0);
            dir_lba = cluster_lba(ic705_dir);
            writes = 0;
            if (rm) {
                host_text_clear();
                cmd_rm(1, argv);
                CHECK(host_text_has("ok APP.BIN deleted"));
            } else {
                put("APP.BIN", file_a, BIG, 0);
                CHECK(host_text_has("ok APP.BIN 1698496 bytes written"));
            }
            CHECK(!host_text_has("warning"));
            n = writes < LOGGED ? writes : LOGGED;
            last_dir = -1;
            for (long i = 0; i < n; i++)
                if (wrote[i] >= dir_lba && wrote[i] < dir_lba + v.spc)
                    last_dir = i;
            CHECK(last_dir >= 0);
            CHECK(n - last_dir >= 2);           /* the old chain freed after it */
            memcpy(seq, wrote, n * sizeof *seq); /* these writes' sectors, kept from the runs' */
            for (long i = last_dir + 1; i < n; i++) {
                /* FAT32's FSInfo write (the free count, a hint): nothing
                 * left unfreed, so done with no warning */
                int hint = v.fsinfo_lba && seq[i] == v.fsinfo_lba;

                memcpy(image, base, image_size);
                restart();
                CHECK_EQ(card_open(), 0);
                writes = 0;
                fail_one = i;
                if (rm) {
                    host_text_clear();
                    cmd_rm(1, argv);
                    told += host_text_has("ok APP.BIN deleted") && host_text_has(warn) != hint;
                } else {
                    put("APP.BIN", file_a, BIG, 0);
                    told += host_text_has("ok APP.BIN 1698496 bytes written") &&
                            host_text_has(warn) != hint;
                }
                hints += hint;
                CHECK(!host_text_has(rm ? "error:" : "writing APP.BIN"));  /* not as failed */
                fail_one = -1;
                tried++;
                restart();
                CHECK_EQ(card_open(), 0);
                if (rm)
                    CHECK_EQ(fat_find_in(ic705_dir, "APP.BIN", 0, &d, &free0), E_NOFILE);
                else
                    CHECK(card_holds("APP.BIN", file_a, BIG));
            }
        }
        printf("test_transfer: %s: a write error at each of %ld writes after the entry: "
               "told %ld (FSInfo, no warning: %ld)\n", file, tried, told, hints);
        CHECK(tried > 0);
        CHECK_EQ(told, tried);
        CHECK_EQ(hints > 0, v.fat32 != 0);  /* FAT32: its FSInfo write among them */
        memcpy(image, base, image_size);
        restart();
        free(seq);
        free(base);
    }
}

int main(void)
{
    test_volume("xfer16.img", "mkfs.vfat -C -F 16", 32768);
    test_volume("xfer32.img", "mkfs.vfat -C -F 32 -s 1", 66000);
    return check_done("test_transfer");
}
