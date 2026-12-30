/* remote/transfer.c's put on card images in RAM (mkfs.vfat, FAT16 and
 * FAT32), as the console runs it: an APP.BIN bigger than the staging
 * area (beta.2's APP.BIN is 1698496 bytes, STAGE_MAX 1572864) goes to the
 * card a piece at a time and replaces the old file only if its header and
 * CRCs are right; a bad one leaves the old file and no clusters behind; a
 * BOOT.BIN bigger than restart.c reads (stage_mem.h BOOT_FILE_MAX) is
 * refused. Then a power cut at each card write of a big APP.BIN
 * put: a valid APP.BIN (the old or the new) is on the card after every
 * one. Then a card write error at each write after the new entry's,
 * as the old file's clusters are given back: the new file is whole and
 * the put says so, and says the old space was not freed (FAT32's FSInfo
 * write, the free count only a hint, not: nothing is); rm the same.
 * Then the SAT page's files (SAT\TLE.TXT, SAT\SATS.TXT): only those two
 * names in only that folder, each up to its size; the folder made once the
 * data are right; a bad CRC or a power cut leaves the old file. Then the
 * apps, APPS\NAME.BIN: only an app's name, only with its header, app
 * block and image CRC right (small, or streamed when big), the folder
 * made once they are; a bad one or a power cut leaves the old app. Then
 * Icom's files refused, by name (FPGA.BIN, *.DAT) and by content (an
 * update package's start, Icom's files' SHA-256), and FPGATEST.BIN and
 * DSPPROG.BIN by the size dsp_files.c reads. Then the Morse trainer's
 * training files, SHACKBOX\MORSE\NAME.TXT: only a training file's name
 * (never its own TRAINER.SET, PROGRESS.BIN, SCORES.TXT), not empty, at
 * most what it reads, only text (printable ASCII, CR, LF). */
#include <stdio.h>
#include <stdlib.h>
#include <sys/mman.h>
#include "host.h"
#include "board.h"

/* the staging area: RAM here, not the radio's address */
static uint8_t stage[STAGE_MAX] __attribute__((aligned(4)));
#undef STAGE
#define STAGE stage

/* the room put has in it (include/stage_mem.h STAGE_ROOM) and the running
 * program's buffers there (STAGE_MEM_LO..STAGE_MEM_HI): BOOT.BIN's, all of
 * it and none, unless a test says APP.BIN's (test_room) */
static uint32_t room = STAGE_MAX, mem_lo, mem_hi;
#define STAGE_ROOM   room
#define STAGE_MEM_LO mem_lo
#define STAGE_MEM_HI mem_hi
#include "stage_mem.h"

/* one of Icom's files' SHA-256, in transfer.c's list for this test only:
 * the test's own text (make_text(.., 20000, 99)), as no Icom file may be
 * here; the real ones are tools/release.py's (test_release.py checks) */
#define ICOM_SHA_TEST "b96c86b912162be96f558cc008a5ee80403816d02cd72d4851b3641c52ff40d8"

#include "../fs/fat.c"
#include "../fs/sd_paths.c"
#include "../remote/card.c"
#include "morse_card.h"              /* MORSE_FILE_MAX: the most a training file holds */
#include "app_image.h"               /* the apps' check (APPS\NAME.BIN): lib/app_image.c, TEST_SRC_transfer */
/* its RAM addresses as 32-bit numbers: not pointers on a 64-bit PC, and
 * not used here (load, shot) */
#pragma GCC diagnostic ignored "-Wpointer-to-int-cast"
#pragma GCC diagnostic ignored "-Wint-to-pointer-cast"
/* what it keeps past the staging area (transfer.c KEPT_LO..KEPT_HI):
 * BOOT.BIN's, nothing, unless a test says APP.BIN's (test_kept) */
static uint32_t kept_lo, kept_hi;
#define KEPT_LO kept_lo
#define KEPT_HI kept_hi
#include "../remote/transfer.c"

/* remote/guard.c (upstream's ee4b374): the radio receiving here; the
 * refusal while it transmits is test_guard's */
int remote_may_leave(const char *what)
{
    (void)what;
    return 1;
}

#define BIG    1698496u                 /* beta.2's APP.BIN */
#define SMALL  100000u

char __image_start[4], __bss_end[4];    /* the program running: not in the way */

/* ------------------------------------------------- the card, the port */

static uint8_t *image;
static long image_size;
static long writes;                     /* sd_write calls so far */
static uint32_t poll_wrote, poll_most;  /* sectors this transfer_poll() wrote, and the most one did */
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

static long reads;                      /* sd_read calls so far */
static uint32_t most_read;              /* the most sectors one of them read */
static long fail_read = -1;             /* this read, and every one after, fails */

int sd_read(uint32_t sector, uint32_t count, void *buffer)
{
    long r = reads++;

    if (count > most_read)
        most_read = count;
    if (fail_read >= 0 && r >= fail_read)
        return E_CARD;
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
    poll_wrote += count;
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

/* the host on the port: there, the cable (USB) or the network; what it
 * took of the bytes sent (a get's, a shot's), at most @send_cap a call
 * (0: all) */
static int host_there = 1, host_local = 1, send_cap;
static uint8_t *took;
static uint32_t took_n, took_room;
static uint32_t tx_from = 0xFFFFFFFFu;  /* a transmission begins once this many were taken */
static long reads_at_tx;                /* sd_read calls when it began */
static uint32_t gone_from = 0xFFFFFFFFu;    /* the host goes once this many were taken */

struct radio_tx_state radio_tx;

int remote_open(void)
{
    return host_there;
}

int remote_local(void)
{
    return host_local;
}

int remote_send(const void *p, int n)
{
    if (!host_there)
        return 0;
    if (send_cap && n > send_cap)
        n = send_cap;
    if (took && took_n + n <= took_room)
        memcpy(took + took_n, p, n);
    took_n += n;
    if (took_n >= tx_from && !radio_tx.on) {
        radio_tx.on = 1;
        reads_at_tx = reads;
    }
    if (took_n >= gone_from)
        host_there = 0;                 /* the cable pulled, the client gone */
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
static int put(const char *name, const uint8_t *d, uint32_t n, uint32_t crc)
{
    char nm[40], a1[16], a2[16];
    char *argv[] = { nm, a1, a2 };
    int r;

    format(nm, sizeof nm, "%s", name);
    format(a1, sizeof a1, "%u", n);
    format(a2, sizeof a2, "%x", crc ? crc : crc32(d, n));
    host_text_clear();
    feed = d;
    feed_left = n;
    r = cmd_put(3, argv);
    poll_most = 0;
    for (long i = 0; transfer_busy() && i < 100000000L; i++) {
        poll_wrote = 0;
        transfer_poll();
        if (poll_wrote > poll_most)
            poll_most = poll_wrote;
    }
    return r;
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

    /* a BOOT.BIN this big (below BOOT_MAX, but past what restart.c reads,
     * stage_mem.h BOOT_FILE_MAX): refused before "ready", nothing taken */
    make_prog(bad, BIG, 0x20100000, 7);
    put("BOOT.BIN", bad, BIG, 0);
    CHECK(host_text_has("error: BOOT.BIN: 1698496 bytes; it takes at most 786432"));
    CHECK(!host_text_has("ready"));
    CHECK_EQ(feed_left, BIG);
    {
        uint32_t c, sz;

        CHECK(fat_find_in(ic705_dir, "BOOT.BIN", 0, &c, &sz) != 0);     /* none made */
    }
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

/* ------------------------------------------- the SAT page's files */

/* text of @n bytes, different for each @seed */
static void make_text(uint8_t *f, uint32_t n, unsigned seed)
{
    for (uint32_t i = 0; i < n; i++)
        f[i] = i % 70 == 69 ? '\n' : (uint8_t)('0' + (i * 7 + seed) % 43);
}

/* \IC-705\SAT\@name on the card, @n bytes, the same as @want */
static int sat_holds(const char *name, const uint8_t *want, uint32_t n)
{
    uint32_t dir, cluster, size;

    if (fat_find_in(ic705_dir, "SAT", 1, &dir, &size))
        return 0;
    if (fat_find_in(dir, name, 0, &cluster, &size) || size != n)
        return 0;
    if (n && fat_load(cluster, size, back, sizeof back))
        return 0;
    return memcmp(back, want, n) == 0;
}

/* \IC-705\SAT there (as a folder) */
static int sat_dir_there(void)
{
    uint32_t dir, size;

    return fat_find_in(ic705_dir, "SAT", 1, &dir, &size) == 0;
}

/* a put refused before "ready": usage (@usage) or an error, nothing
 * taken in or written, nothing on the card changed */
static void refused(const char *name, const uint8_t *d, uint32_t n, int usage)
{
    uint32_t free0 = free_now();
    int r;

    writes = 0;
    r = put(name, d, n, 0);
    if (usage)
        CHECK_EQ(r, CMD_USAGE);
    else
        CHECK(r == CMD_OK && host_text_has("error:"));
    CHECK(!host_text_has("ready"));
    CHECK(!host_text_has("ok "));
    CHECK_EQ(feed_left, n);             /* left for the command line, as any refused put */
    CHECK_EQ(writes, 0);
    CHECK_EQ(free_now(), free0);
}

static void test_sat(const char *file, const char *mkfs, int kbytes)
{
    static const char *const others[] = {
        "SAT\\APP.BIN", "SAT\\TLE.BAK", "SAT\\TLE", "SAT\\TLE.TXT.", "SAT\\TLE.TX",
        "BBS\\TLE.TXT", "SATS\\TLE.TXT", "SA\\TLE.TXT", "SSTV\\SATS.TXT",
        "SAT\\..\\APP.BIN", "..\\TLE.TXT", "..\\SAT\\TLE.TXT", "SAT\\.\\TLE.TXT",
        "SAT\\SUB\\TLE.TXT", "\\SAT\\TLE.TXT", "\\IC-705\\SAT\\TLE.TXT", "SAT\\\\TLE.TXT",
        "SAT\\", "\\TLE.TXT", "C:\\SAT\\TLE.TXT", "SAT\\TLE.TXT ", "SAT:TLE.TXT",
        "SAT\\TLE.TXT\\", "/SAT/TLE.TXT", "SAT/../APP.BIN",
    };
    uint32_t d, free0;

    restart();
    if (!make_image(file, mkfs, kbytes)) {
        CHECK(!"mkfs.vfat made an image");
        return;
    }
    CHECK_EQ(fat_mount(), 0);
    CHECK_EQ(fat_mkdir(0, "IC-705", 0x5B87, 0, &d), 0);
    CHECK_EQ(card_open(), 0);

    /* other folders and names, traversal: refused as a bad name, and the
     * SAT folder not made by any of them */
    make_text(file_a, 20000, 1);
    for (unsigned i = 0; i < sizeof others / sizeof others[0]; i++)
        refused(others[i], file_a, 20000, 1);
    CHECK(!sat_dir_there());

    /* too big: refused before "ready", with the limit */
    refused("SAT\\TLE.TXT", file_a, SDP_SAT_TLE_MAX + 1, 0);
    CHECK(host_text_has("at most 49152"));
    refused("SAT\\SATS.TXT", file_a, SDP_SAT_SATS_MAX + 1, 0);
    CHECK(host_text_has("at most 8192"));
    CHECK(!sat_dir_there());

    /* the transfer's CRC wrong: nothing written, not even the folder */
    free0 = free_now();
    put("SAT\\TLE.TXT", file_a, 20000, 0x12345678);
    CHECK(host_text_has("ready"));
    CHECK(host_text_has("CRC"));
    CHECK(!host_text_has("ok "));
    CHECK_EQ(feed_left, 0);
    CHECK(!sat_dir_there());
    CHECK_EQ(free_now(), free0);

    /* right: the folder made, the file there, and the note that the page
     * reads it when it opens */
    CHECK_EQ(put("SAT\\TLE.TXT", file_a, 20000, 0), CMD_OK);
    CHECK(host_text_has("ok SAT\\TLE.TXT 20000 bytes written"));
    CHECK(host_text_has("next time the page opens"));
    CHECK(sat_holds("TLE.TXT", file_a, 20000));
    CHECK(fsck(file));

    /* the other one, as sat/sats.txt (slash, lower case): the same folder */
    make_text(file_b, 3000, 2);
    put("sat/sats.txt", file_b, 3000, 0);
    CHECK(host_text_has("ok SAT\\SATS.TXT 3000 bytes written"));
    CHECK(sat_holds("SATS.TXT", file_b, 3000));
    CHECK(sat_holds("TLE.TXT", file_a, 20000));
    CHECK(fat_find_in(ic705_dir, "SATS.TXT", 0, &d, &free0) == E_NOFILE);  /* not in \IC-705 itself */
    CHECK(fat_find_in(ic705_dir, "TLE.TXT", 0, &d, &free0) == E_NOFILE);

    /* each at its limit exactly: taken, replacing the old (its space back) */
    free0 = free_now();
    make_text(file_a, SDP_SAT_TLE_MAX, 3);
    put("Sat\\Tle.Txt", file_a, SDP_SAT_TLE_MAX, 0);
    CHECK(host_text_has("ok SAT\\TLE.TXT 49152 bytes written"));
    CHECK(sat_holds("TLE.TXT", file_a, SDP_SAT_TLE_MAX));
    make_text(file_b, SDP_SAT_SATS_MAX, 4);
    put("SAT\\SATS.TXT", file_b, SDP_SAT_SATS_MAX, 0);
    CHECK(host_text_has("ok SAT\\SATS.TXT 8192 bytes written"));
    CHECK(sat_holds("SATS.TXT", file_b, SDP_SAT_SATS_MAX));
    CHECK(fsck(file));

    /* a bad CRC now: the old file kept whole, no clusters lost */
    free0 = free_now();
    make_text(bad, SDP_SAT_TLE_MAX, 5);
    put("SAT\\TLE.TXT", bad, SDP_SAT_TLE_MAX, 0x12345678);
    CHECK(host_text_has("CRC"));
    CHECK(sat_holds("TLE.TXT", file_a, SDP_SAT_TLE_MAX));
    CHECK_EQ(free_now(), free0);

    /* an empty SATS.TXT is a file too */
    put("SAT\\SATS.TXT", file_b, 0, 0);
    CHECK(host_text_has("ok SAT\\SATS.TXT 0 bytes written"));
    CHECK(sat_holds("SATS.TXT", file_b, 0));

    /* a power cut at each write of a TLE.TXT put: the old one or the new
     * one, never a part */
    {
        uint8_t *base = malloc(image_size);
        long k, olds = 0, news = 0, broken = 0;
        int done = 0;

        make_text(bad, 30000, 6);
        memcpy(base, image, image_size);
        for (k = 0; !done && k < 10000; k++) {
            memcpy(image, base, image_size);
            restart();
            CHECK_EQ(card_open(), 0);
            writes = 0;
            cut_at = k;
            put("SAT\\TLE.TXT", bad, 30000, 0);
            done = writes <= cut_at;
            restart();
            if (card_open())
                broken++;
            else if (sat_holds("TLE.TXT", file_a, SDP_SAT_TLE_MAX))
                olds++;
            else if (sat_holds("TLE.TXT", bad, 30000))
                news++;
            else
                broken++;
        }
        printf("test_transfer: %s: a power cut at each write of a SAT\\TLE.TXT put: "
               "old %ld, new %ld, neither %ld\n", file, olds, news, broken);
        CHECK(done);
        CHECK_EQ(broken, 0);
        CHECK(olds > 0);
        CHECK(news > 0);
        memcpy(image, base, image_size);
        restart();
        free(base);
        CHECK_EQ(card_open(), 0);
    }

    /* a file called SAT where the folder goes: an error, that file kept,
     * nothing written in its place */
    {
        uint32_t c, size;

        restart();
        CHECK(make_image(file, mkfs, kbytes));
        CHECK_EQ(fat_mount(), 0);
        CHECK_EQ(fat_mkdir(0, "IC-705", 0x5B87, 0, &d), 0);
        CHECK_EQ(card_open(), 0);
        make_text(file_b, 100, 7);
        CHECK_EQ(fat_write(ic705_dir, "SAT", file_b, 100, 0x5B87, 0), 0);
        free0 = free_now();
        put("SAT\\TLE.TXT", file_a, 20000, 0);
        CHECK(host_text_has("a file has that name; SAT\\TLE.TXT not written"));
        CHECK(!host_text_has("ok "));
        CHECK(!sat_dir_there());
        CHECK_EQ(fat_find_in(ic705_dir, "SAT", 0, &c, &size), 0);
        CHECK_EQ(size, 100);
        CHECK_EQ(free_now(), free0);
        CHECK(fsck(file));
    }
    restart();
}

/* ------------------------------------------- the apps: APPS\NAME.BIN */

/* an app as mkboot.py --app makes it: a program loaded at 0x20010400,
 * @n bytes, with its app block (name @name, version 0.1) */
static void make_app(uint8_t *f, uint32_t n, const char *name, unsigned seed)
{
    make_prog(f, n, 0x20010400, seed);
    CHECK_EQ(app_block_make(f + APP_BLOCK_AT, name, "0.1", 0), 0);
}

/* \IC-705\APPS\@name on the card, @n bytes, the same as @want */
static int app_holds(const char *name, const uint8_t *want, uint32_t n)
{
    uint32_t dir, cluster, size;

    if (fat_find_in(ic705_dir, "APPS", 1, &dir, &size))
        return 0;
    if (fat_find_in(dir, name, 0, &cluster, &size) || size != n)
        return 0;
    if (fat_load(cluster, size, back, sizeof back))
        return 0;
    return memcmp(back, want, n) == 0;
}

/* \IC-705\@name on the card, @n bytes, the same as @want */
static int card_file_is(const char *name, const uint8_t *want, uint32_t n)
{
    uint32_t cluster, size;

    if (fat_find_in(ic705_dir, name, 0, &cluster, &size) || size != n)
        return 0;
    if (fat_load(cluster, size, back, sizeof back))
        return 0;
    return memcmp(back, want, n) == 0;
}

/* \IC-705\APPS there (as a folder) */
static int apps_dir_there(void)
{
    uint32_t dir, size;

    return fat_find_in(ic705_dir, "APPS", 1, &dir, &size) == 0;
}

/* a put taken in whole (after "ready") but not written: @why said,
 * nothing on the card changed, no clusters lost */
static void not_written(const char *name, const uint8_t *d, uint32_t n, const char *why)
{
    uint32_t free0 = free_now();

    put(name, d, n, 0);
    CHECK(host_text_has("ready"));
    CHECK(host_text_has(why));
    CHECK(host_text_has("not written"));
    CHECK(!host_text_has("ok "));
    CHECK_EQ(feed_left, 0);
    CHECK_EQ(free_now(), free0);
    if (!host_text_has(why))
        printf("  not_written %s: wanted \"%s\"\n", name, why);
}

static void test_apps(const char *file, const char *mkfs, int kbytes)
{
    /* not an app's name in APPS: an error, before "ready", the folder not made */
    static const char *const names[] = {
        "APPS\\APP.BIN", "APPS\\BOOT.BIN", "APPS\\XARA.TXT", "APPS\\XARA", "APPS\\TOOLONGNM.BIN",
        "APPS\\SUB\\XARA.BIN", "APPS\\..\\APP.BIN", "APPS\\.BIN", "APPS\\XA RA.BIN", "APPS\\",
        "APPS\\XARA.BIN.", "APPS\\X.Y.BIN", "APPS\\\\XARA.BIN", "APPS/../APP.BIN",
    };
    /* other folders, and the folder's name spelled wrong: usage, as any
     * folder put does not know */
    static const char *const usage[] = {
        "APP\\XARA.BIN", "APPSX\\XARA.BIN", "\\APPS\\XARA.BIN", "..\\APPS\\XARA.BIN",
        "IC-705\\APPS\\XARA.BIN",
    };
    uint32_t d, free0;

    restart();
    if (!make_image(file, mkfs, kbytes)) {
        CHECK(!"mkfs.vfat made an image");
        return;
    }
    CHECK_EQ(fat_mount(), 0);
    CHECK_EQ(fat_mkdir(0, "IC-705", 0x5B87, 0, &d), 0);
    CHECK_EQ(card_open(), 0);

    make_app(file_a, SMALL, "XARA", 1);
    for (unsigned i = 0; i < sizeof names / sizeof names[0]; i++) {
        refused(names[i], file_a, SMALL, 0);
        CHECK(host_text_has("not an app's file name"));
    }
    for (unsigned i = 0; i < sizeof usage / sizeof usage[0]; i++)
        refused(usage[i], file_a, SMALL, 1);
    CHECK(!apps_dir_there());

    /* while an app has the staging area: refused */
    remote_stage_lent = 1;
    refused("APPS\\XARA.BIN", file_a, SMALL, 0);
    CHECK(host_text_has("not while an app runs"));
    remote_stage_lent = 0;
    CHECK(!apps_dir_there());

    /* a small app: the folder made, the app there; lower case and a slash too */
    CHECK_EQ(put("APPS\\XARA.BIN", file_a, SMALL, 0), CMD_OK);
    CHECK(host_text_has("ok APPS\\XARA.BIN 100000 bytes written"));
    CHECK(app_holds("XARA.BIN", file_a, SMALL));
    CHECK_EQ(fat_find_in(ic705_dir, "XARA.BIN", 0, &d, &free0), E_NOFILE);  /* not in \IC-705 */
    make_app(file_b, SMALL + 512, "HAMCLOCK", 2);
    put("apps/hamclock.bin", file_b, SMALL + 512, 0);
    CHECK(host_text_has("ok APPS\\HAMCLOCK.BIN 100512 bytes written"));
    CHECK(app_holds("HAMCLOCK.BIN", file_b, SMALL + 512));
    CHECK(app_holds("XARA.BIN", file_a, SMALL));
    CHECK(fsck(file));

    /* small and wrong: not written, the old app kept */
    make_prog(bad, SMALL, 0x20010400, 3);           /* a program, no app block */
    not_written("APPS\\XARA.BIN", bad, SMALL, "not a ShackBox app");
    make_app(bad, SMALL, "XARA", 4);
    bad[SMALL - 7] ^= 0x10;                         /* its image damaged */
    not_written("APPS\\XARA.BIN", bad, SMALL, "image CRC wrong");
    make_app(bad, SMALL, "XARA", 5);
    bad[APP_BLOCK_AT + 9] ^= 0x01;                  /* its app block damaged */
    not_written("APPS\\XARA.BIN", bad, SMALL, "app block damaged");
    make_app(bad, SMALL, "XARA", 6);
    bad[0] = 'X';                                   /* no header at all */
    not_written("APPS\\XARA.BIN", bad, SMALL, "no IC705SDB header");
    make_prog(bad, SMALL, 0x206F0000, 7);           /* its end past APP_MAX */
    CHECK_EQ(app_block_make(bad + APP_BLOCK_AT, "XARA", "0.1", 0), 0);
    not_written("APPS\\XARA.BIN", bad, SMALL, "load address out of range");
    CHECK(app_holds("XARA.BIN", file_a, SMALL));

    /* the transfer's CRC wrong: nothing written */
    free0 = free_now();
    make_app(bad, SMALL, "XARA", 8);
    put("APPS\\XARA.BIN", bad, SMALL, 0x12345678);
    CHECK(host_text_has("CRC"));
    CHECK(!host_text_has("ok "));
    CHECK(app_holds("XARA.BIN", file_a, SMALL));
    CHECK_EQ(free_now(), free0);

    /* a big app (more than the staging area): streamed, checked as it
     * comes, named only at the end */
    make_app(file_b, BIG, "XARA", 9);
    put("APPS\\XARA.BIN", file_b, BIG, 0);
    CHECK(host_text_has("ok APPS\\XARA.BIN 1698496 bytes written"));
    CHECK(app_holds("XARA.BIN", file_b, BIG));
    CHECK_EQ(feed_left, 0);
    CHECK(fsck(file));

    /* big and wrong: refused at the first piece or at the end, the old one kept */
    make_prog(bad, BIG, 0x20010400, 10);            /* no app block */
    writes = 0;
    not_written("APPS\\XARA.BIN", bad, BIG, "not a ShackBox app");
    CHECK(writes < 10);                             /* nothing of it to the card */
    make_app(bad, BIG, "XARA", 11);
    bad[BIG - 1000] ^= 0x40;
    not_written("APPS\\XARA.BIN", bad, BIG, "image CRC wrong");
    make_app(bad, BIG, "XARA", 12);
    bad[APP_BLOCK_AT + 44] = 2;                     /* a flag not known */
    not_written("APPS\\XARA.BIN", bad, BIG, "app block damaged");
    CHECK(app_holds("XARA.BIN", file_b, BIG));
    CHECK(fsck(file));

    /* a power cut at each write of a small app put: the old one or the
     * new one, never a part */
    {
        uint8_t *base = malloc(image_size);
        long k, olds = 0, news = 0, broken = 0;
        int done = 0;

        make_app(file_a, 300000, "XARA", 13);
        memcpy(base, image, image_size);
        for (k = 0; !done && k < 10000; k++) {
            memcpy(image, base, image_size);
            restart();
            CHECK_EQ(card_open(), 0);
            writes = 0;
            cut_at = k;
            put("APPS\\XARA.BIN", file_a, 300000, 0);
            done = writes <= cut_at;
            restart();
            if (card_open())
                broken++;
            else if (app_holds("XARA.BIN", file_b, BIG))
                olds++;
            else if (app_holds("XARA.BIN", file_a, 300000))
                news++;
            else
                broken++;
        }
        printf("test_transfer: %s: a power cut at each write of an APPS\\XARA.BIN put: "
               "old %ld, new %ld, neither %ld\n", file, olds, news, broken);
        CHECK(done);
        CHECK_EQ(broken, 0);
        CHECK(olds > 0);
        CHECK(news > 0);
        memcpy(image, base, image_size);
        restart();
        free(base);
    }

    /* a file called APPS where the folder goes: an error, that file kept */
    {
        uint32_t c, size;

        restart();
        CHECK(make_image(file, mkfs, kbytes));
        CHECK_EQ(fat_mount(), 0);
        CHECK_EQ(fat_mkdir(0, "IC-705", 0x5B87, 0, &d), 0);
        CHECK_EQ(card_open(), 0);
        make_text(file_b, 100, 7);
        CHECK_EQ(fat_write(ic705_dir, "APPS", file_b, 100, 0x5B87, 0), 0);
        make_app(file_a, SMALL, "XARA", 14);
        free0 = free_now();
        put("APPS\\XARA.BIN", file_a, SMALL, 0);
        CHECK(host_text_has("a file has that name; APPS\\XARA.BIN not written"));
        CHECK(!host_text_has("ok "));
        CHECK_EQ(fat_find_in(ic705_dir, "APPS", 0, &c, &size), 0);
        CHECK_EQ(size, 100);
        CHECK_EQ(free_now(), free0);
        make_app(file_a, BIG, "XARA", 15);
        put("APPS\\XARA.BIN", file_a, BIG, 0);
        CHECK(host_text_has("a file has that name; APPS\\XARA.BIN not written"));
        CHECK_EQ(free_now(), free0);
        CHECK(fsck(file));
    }
    restart();
}

/* --------------------------------- never Icom's; ShackBox's by size */

static void test_refusals(const char *file, const char *mkfs, int kbytes)
{
    /* Icom's by name (tools/release.py ICOM_NAMES: those a put could name) */
    static const char *const icom[] = {
        "FPGA.BIN", "fpga.bin", "705E140.DAT", "705sdb40.dat", "705J141.DAT", "X.DAT",
    };
    uint32_t d, free0;

    restart();
    if (!make_image(file, mkfs, kbytes)) {
        CHECK(!"mkfs.vfat made an image");
        return;
    }
    CHECK_EQ(fat_mount(), 0);
    CHECK_EQ(fat_mkdir(0, "IC-705", 0x5B87, 0, &d), 0);
    CHECK_EQ(card_open(), 0);

    make_text(file_a, SMALL, 1);
    for (unsigned i = 0; i < sizeof icom / sizeof icom[0]; i++) {
        refused(icom[i], file_a, SMALL, 0);
        CHECK(host_text_has("Icom"));
    }

    /* FPGATEST.BIN (VA3BPF's FPGA, not ours to read) and DSPPROG.BIN: by
     * the size dsp_files.c reads; empty refused too */
    refused("FPGATEST.BIN", file_a, SDP_FPGA_MAX + 1, 0);
    CHECK(host_text_has("at most 524288"));
    refused("fpgatest.bin", file_a, 0, 0);
    CHECK(host_text_has("empty"));
    refused("DSPPROG.BIN", file_a, SDP_DSPPROG_MAX + 1, 0);
    CHECK(host_text_has("at most 262144"));
    refused("DSPPROG.BIN", file_a, 0, 0);
    CHECK(host_text_has("empty"));
    make_text(file_a, SDP_FPGA_MAX, 2);
    put("FPGATEST.BIN", file_a, SDP_FPGA_MAX, 0);
    CHECK(host_text_has("ok FPGATEST.BIN 524288 bytes written"));
    CHECK(card_file_is("FPGATEST.BIN", file_a, SDP_FPGA_MAX));
    make_text(file_b, SDP_DSPPROG_MAX, 3);
    put("dspprog.bin", file_b, SDP_DSPPROG_MAX, 0);
    CHECK(host_text_has("ok DSPPROG.BIN 262144 bytes written"));
    CHECK(card_file_is("DSPPROG.BIN", file_b, SDP_DSPPROG_MAX));

    /* Icom's by content, any name: an update package's start (small and
     * big), one of Icom's files' SHA-256 (the test's stand-in) */
    make_text(bad, SMALL, 4);
    memcpy(bad, "D\0wU", 4);
    not_written("X.BIN", bad, SMALL, "Icom update package");
    make_text(bad, BIG, 5);
    memcpy(bad, "D\0wU", 4);
    writes = 0;
    not_written("X.BIN", bad, BIG, "Icom update package");
    CHECK(writes < 10);                 /* nothing of it to the card */
    make_text(bad, 20000, 99);
    not_written("DSPPROG.BIN", bad, 20000, "Icom's");
    CHECK(card_file_is("DSPPROG.BIN", file_b, SDP_DSPPROG_MAX));
    bad[0] ^= 1;                        /* any other file */
    put("DSPPROG.BIN", bad, 20000, 0);
    CHECK(host_text_has("ok DSPPROG.BIN 20000 bytes written"));

    /* the rest of \IC-705 as before (the ID database, WORLD.MAP, ...) */
    make_text(file_a, SMALL, 6);
    put("WORLD.MAP", file_a, SMALL, 0);
    CHECK(host_text_has("ok WORLD.MAP 100000 bytes written"));
    free0 = free_now();
    CHECK(free0 != 0xFFFFFFFFu);
    CHECK(fsck(file));
    restart();
}

/* put, rm and load over the network (Wi-Fi console, web page): refused
 * without CONSOLE_PASSWORD, nothing written or deleted; as before with
 * one; the cable always */
static void test_network_writes(const char *file, const char *mkfs, int kbytes)
{
    char nm[16] = "WORLD.MAP", a0[16] = "20600000", a1[16] = "16", a2[16] = "0";
    char *rm_argv[] = { nm }, *load_argv[] = { a0, a1, a2 };
    uint32_t d;

    restart();
    if (!make_image(file, mkfs, kbytes)) {
        CHECK(!"mkfs.vfat made an image");
        return;
    }
    CHECK_EQ(fat_mount(), 0);
    CHECK_EQ(fat_mkdir(0, "IC-705", 0x5B87, 0, &d), 0);
    CHECK_EQ(card_open(), 0);
    make_text(file_a, SMALL, 7);
    make_text(file_b, SMALL, 8);
    put("WORLD.MAP", file_a, SMALL, 0);     /* the cable */
    CHECK(card_file_is("WORLD.MAP", file_a, SMALL));

    host_local = 0;                         /* the network, no password */
    remote_set_net_password(0);
    put("WORLD.MAP", file_b, SMALL, 0);
    CHECK(host_text_has("CONSOLE_PASSWORD"));
    CHECK(card_file_is("WORLD.MAP", file_a, SMALL));
    put("APP.BIN", file_b, SMALL, 0);
    CHECK(host_text_has("CONSOLE_PASSWORD"));
    host_text_clear();
    cmd_rm(1, rm_argv);
    CHECK(host_text_has("CONSOLE_PASSWORD"));
    CHECK(card_file_is("WORLD.MAP", file_a, SMALL));
    host_text_clear();
    cmd_load(3, load_argv);
    CHECK(host_text_has("CONSOLE_PASSWORD"));
    CHECK(!transfer_busy());

    remote_set_net_password(1);             /* with one: as before */
    put("WORLD.MAP", file_b, SMALL, 0);
    CHECK(host_text_has("ok WORLD.MAP 100000 bytes written"));
    CHECK(card_file_is("WORLD.MAP", file_b, SMALL));
    host_text_clear();
    cmd_rm(1, rm_argv);
    CHECK(host_text_has("ok WORLD.MAP deleted"));

    /* a settings file with Transmit ON: written with it OFF, and said;
       over the network and the cable alike, under any name (the rule on
       good and bad files: test_settings.c) */
    for (int k = 0; k < 4; k++) {
        const char *name = k & 2 ? "SETTINGS.BAK" : "SETTINGS.BIN";
        enum { N = sizeof(struct settings), TX = SETTINGS_HEADER + offsetof(struct settings, tx_enable) };

        host_local = k & 1;
        memset(file_b, 0x11, SETTINGS_HEADER + N);
        memcpy(file_b, "IC705SET", 8);
        file_b[10] = N & 255, file_b[11] = N >> 8;
        for (int on = 1; on >= 0; on--) {       /* sent; then what is on the card */
            uint32_t crc;

            file_b[TX] = on ? 0xA7 : 0;
            crc = crc32(file_b + SETTINGS_HEADER, N);
            for (int i = 0; i < 4; i++)
                file_b[16 + i] = (uint8_t)(crc >> 8 * i);
            if (on)
                put(name, file_b, SETTINGS_HEADER + N, 0);
            CHECK(host_text_has("Transmit is OFF in it as written"));
        }
        CHECK(card_file_is(name, file_b, SETTINGS_HEADER + N));
        put(name, file_b, SETTINGS_HEADER + N, 0);
        CHECK(!host_text_has("Transmit is OFF"));
        CHECK(card_file_is(name, file_b, SETTINGS_HEADER + N));
    }

    remote_set_net_password(0);             /* the cable needs none */
    host_local = 1;
    put("WORLD.MAP", file_a, SMALL, 0);
    CHECK(card_file_is("WORLD.MAP", file_a, SMALL));
    CHECK(fsck(file));
    restart();
}

/* ------------------------ the Morse trainer's files: SHACKBOX\MORSE\NAME.TXT */

/* ------------- the memory channels: CONFIG\MEMORY.CSV and MEMEXT.CSV (test_memory.c: the files themselves) */

static int mem_waiting, mem_puts, mem_ext, mem_ret;
static const char *mem_no;

int memory_unsaved(void) { return mem_waiting; }
const char *memory_file_why(int ext, char *text) { (void)ext; CHECK(strlen(text) < 14152); return mem_no; }
int memory_file_put(int ext, const uint8_t *text, uint32_t n, uint16_t date, uint16_t time)
{
    (void)text; (void)n; (void)date; (void)time;
    mem_puts++;
    mem_ext = ext;
    return mem_ret;
}

static void test_mem_put(void)
{
    static const char *const other[] = { "CONFIG\\WIFI.TXT", "CONFIG\\SETTINGS.BIN", "CONFIG\\MEMORY.CSVX",
        "CONFIG\\MEMORY.CS", "CONFIG\\..\\MEMORY.CSV", "\\CONFIG\\MEMORY.CSV", "CONFIGMEMORY.CSV" };

    make_text(file_a, 12000, 3);
    for (unsigned i = 0; i < sizeof other / sizeof other[0]; i++)
        refused(other[i], file_a, 100, 1);
    refused("CONFIG\\MEMORY.CSV", file_a, 0, 0);
    refused("CONFIG\\MEMORY.CSV", file_a, 14152, 0);
    CHECK_EQ(mem_puts, 0);
    CHECK_EQ(put("config/memext.csv", file_a, 14151, 0), CMD_OK);
    CHECK(host_text_has("ok CONFIG\\MEMEXT.CSV 14151 bytes written"));
    CHECK(mem_puts == 1 && mem_ext == 1);
    put("CONFIG\\MEMORY.CSV", file_a, 500, 0);
    CHECK(host_text_has("ok CONFIG\\MEMORY.CSV 500 bytes written"));
    CHECK(mem_puts == 2 && mem_ext == 0);
    put("CONFIG\\MEMORY.CSV", file_a, 500, 0x12345678);     /* damaged on the way */
    CHECK(host_text_has("CRC") && mem_puts == 2);
    mem_no = "3 lines are not right";
    not_written("CONFIG\\MEMORY.CSV", file_a, 500, "3 lines are not right");
    mem_no = 0;
    mem_waiting = 1;
    not_written("CONFIG\\MEMORY.CSV", file_a, 500, "just changed on the radio");
    mem_waiting = 0;
    CHECK_EQ(mem_puts, 2);
    mem_ret = E_NOMEM;
    put("CONFIG\\MEMORY.CSV", file_a, 500, 0);
    CHECK(host_text_has("ok CONFIG") && host_text_has("next start"));
    mem_ret = E_TOOBIG;
    put("CONFIG\\MEMORY.CSV", file_a, 500, 0);
    CHECK(!host_text_has("ok CONFIG") && host_text_has("writing CONFIG\\MEMORY.CSV"));
    mem_ret = 0;
    mem_puts = 0;
}

/* \SHACKBOX\MORSE\@name on the card, @n bytes, the same as @want */
static int morse_holds(const char *name, const uint8_t *want, uint32_t n)
{
    uint32_t dir, cluster, size;

    if (sdp_new_dir(SDP_MORSE, &dir))
        return 0;
    if (fat_find_in(dir, name, 0, &cluster, &size) || size != n)
        return 0;
    if (fat_load(cluster, size, back, sizeof back))
        return 0;
    return memcmp(back, want, n) == 0;
}

static void test_morse(const char *file, const char *mkfs, int kbytes)
{
    /* in the folder, but not a training file's name: an error before "ready"
     * (the trainer's own files among them: never put) */
    static const char *const names[] = {
        "SHACKBOX\\MORSE\\SCORES.TXT", "SHACKBOX\\MORSE\\TRAINER.SET", "SHACKBOX\\MORSE\\PROGRESS.BIN",
        "SHACKBOX\\MORSE\\MORSE.TMP", "SHACKBOX\\MORSE\\TOOLONGNM.TXT", "SHACKBOX\\MORSE\\CALLS",
        "SHACKBOX\\MORSE\\CALLS.TXT.", "SHACKBOX\\MORSE\\A.B.TXT", "SHACKBOX\\MORSE\\SUB\\CALLS.TXT",
        "SHACKBOX\\MORSE\\..\\CALLS.TXT", "SHACKBOX\\MORSE\\", "SHACKBOX\\MORSE\\CA LS.TXT",
        "SHACKBOX\\MORSE\\.TXT", "SHACKBOX\\MORSE\\CALLS.BIN", "\\SHACKBOX\\MORSE\\scores.txt",
        "SHACKBOX\\MORSE\\\\CALLS.TXT", "SHACKBOX/MORSE/../../IC-705/APP.BIN",
    };
    /* other folders, or the folder spelled wrong: usage */
    static const char *const usage[] = {
        "SHACKBOX\\CALLS.TXT", "MORSE\\CALLS.TXT", "SHACKBOX\\MORSEX\\CALLS.TXT",
        "SHACKBOX\\CONFIG\\CALLS.TXT", "\\\\SHACKBOX\\MORSE\\CALLS.TXT", "IC-705\\MORSE\\CALLS.TXT",
        "..\\SHACKBOX\\MORSE\\CALLS.TXT", "SHACKBOXMORSE\\CALLS.TXT",
    };
    uint32_t d, dir, size, free0;

    restart();
    if (!make_image(file, mkfs, kbytes)) {
        CHECK(!"mkfs.vfat made an image");
        return;
    }
    CHECK_EQ(fat_mount(), 0);
    CHECK_EQ(fat_mkdir(0, "IC-705", 0x5B87, 0, &d), 0);
    CHECK_EQ(card_open(), 0);
    CHECK_EQ(sdp_start(), 0);           /* \SHACKBOX and its folders, MORSE among them */

    make_text(file_a, 20000, 1);
    for (unsigned i = 0; i < sizeof names / sizeof names[0]; i++) {
        refused(names[i], file_a, 20000, 0);
        CHECK(host_text_has("not a Morse training file's name"));
    }
    for (unsigned i = 0; i < sizeof usage / sizeof usage[0]; i++)
        refused(usage[i], file_a, 20000, 1);

    /* bigger than the trainer reads, or empty: refused before "ready" */
    refused("SHACKBOX\\MORSE\\CALLS.TXT", file_a, MORSE_FILE_MAX + 1, 0);
    CHECK(host_text_has("at most 32768"));
    refused("SHACKBOX\\MORSE\\CALLS.TXT", file_a, 0, 0);
    CHECK(host_text_has("empty"));
    CHECK(!morse_holds("CALLS.TXT", file_a, 20000));

    /* a training file: written in \SHACKBOX\MORSE; any case, either slash,
     * a leading one; the most the trainer reads; CR LF lines */
    CHECK_EQ(put("SHACKBOX\\MORSE\\CALLS.TXT", file_a, 20000, 0), CMD_OK);
    CHECK(host_text_has("ok SHACKBOX\\MORSE\\CALLS.TXT 20000 bytes written"));
    CHECK(morse_holds("CALLS.TXT", file_a, 20000));
    make_text(file_b, MORSE_FILE_MAX, 2);
    for (uint32_t i = 68; i < MORSE_FILE_MAX; i += 70)
        file_b[i] = '\r';
    put("/shackbox/morse/qso_1.txt", file_b, MORSE_FILE_MAX, 0);
    CHECK(host_text_has("ok SHACKBOX\\MORSE\\QSO_1.TXT 32768 bytes written"));
    CHECK(morse_holds("QSO_1.TXT", file_b, MORSE_FILE_MAX));
    put("\\SHACKBOX\\MORSE\\W-1.TXT", file_a, 100, 0);
    CHECK(host_text_has("ok SHACKBOX\\MORSE\\W-1.TXT 100 bytes written"));
    CHECK(morse_holds("W-1.TXT", file_a, 100));

    /* not text (a NUL, a tab, a byte over 126, Icom's package start): taken
     * in, not written, the old file kept */
    memcpy(bad, file_a, 20000);
    bad[5000] = 0;
    not_written("SHACKBOX\\MORSE\\CALLS.TXT", bad, 20000, "not text");
    bad[5000] = '\t';
    not_written("SHACKBOX\\MORSE\\CALLS.TXT", bad, 20000, "byte 5000");
    bad[5000] = 0xC3;
    not_written("SHACKBOX\\MORSE\\CALLS.TXT", bad, 20000, "not text");
    memcpy(bad, "D\0wU", 4);
    not_written("SHACKBOX\\MORSE\\NEW.TXT", bad, 20000, "Icom update package");
    CHECK(morse_holds("CALLS.TXT", file_a, 20000));
    CHECK(sdp_find(SDP_MORSE, "NEW.TXT", &dir, &d, &size) != 0);

    /* the transfer's CRC wrong: not written, the old file kept */
    free0 = free_now();
    put("SHACKBOX\\MORSE\\CALLS.TXT", file_b, 20000, 0x12345678);
    CHECK(host_text_has("CRC"));
    CHECK(!host_text_has("ok "));
    CHECK(morse_holds("CALLS.TXT", file_a, 20000));
    CHECK_EQ(free_now(), free0);

    /* a new one replaces the old */
    put("SHACKBOX\\MORSE\\CALLS.TXT", file_b, 20000, 0);
    CHECK(host_text_has("ok SHACKBOX\\MORSE\\CALLS.TXT 20000 bytes written"));
    CHECK(morse_holds("CALLS.TXT", file_b, 20000));
    test_mem_put();
    CHECK(fsck(file));
    restart();
}

/* ------------ street maps and the BBS's stories: SHACKBOX\MAPS, SHACKBOX\BBS */

static int rescans;

void aprs_map_card_rescan(void) { rescans++; }

static void put_le32(uint8_t *d, uint32_t v)
{
    for (int i = 0; i < 4; i++)
        d[i] = (uint8_t)(v >> 8 * i);
}

/* a version 2 map's header over @n bytes of noise: what put looks at */
static void make_map(uint8_t *f, uint32_t n, unsigned seed)
{
    for (uint32_t i = 0; i < n; i++)
        f[i] = (uint8_t)(i * 29 + seed + (i >> 8));
    memset(f, 0, 136);
    memcpy(f, "O7MP", 4);
    f[4] = 2;
    put_le32(f + 28, n - 136 - 16);     /* the data; 16 bytes of index */
    put_le32(f + 132, crc32(f, 132));
}

static int kind_holds(int k, const char *name, const uint8_t *want, uint32_t n)
{
    uint32_t dir, cluster, size;

    return !sdp_find(k, name, &dir, &cluster, &size) && size == n &&
           !fat_load(cluster, size, back, sizeof back) && !memcmp(back, want, n);
}

static int plug_rescans;

void cp_card_rescan(void) { plug_rescans++; }

/* the code plug: CONFIG\CODEPLUG.BIN, a big one streamed, a small one not */
static void test_plug(const char *file, const char *mkfs, int kbytes)
{
    static const char *const usage[] = { "CONFIG\\CODEPLUG.BI", "CONFIG\\CODEPLUG.BINX", "CONFIG\\X.BIN",
        "\\CONFIG\\CODEPLUG.BIN", "CONFIG\\..\\CODEPLUG.BIN", "CONFIGCODEPLUG.BIN" };
    const char *name = "CONFIG\\CODEPLUG.BIN";
    const uint32_t big = BIG / 512 * 512;
    uint32_t d, old, free0;

    restart();
    if (!make_image(file, mkfs, kbytes)) {
        CHECK(!"mkfs.vfat made an image");
        return;
    }
    CHECK_EQ(fat_mount(), 0);
    CHECK_EQ(fat_mkdir(0, "IC-705", 0x5B87, 0, &d), 0);
    CHECK_EQ(card_open(), 0);
    CHECK_EQ(sdp_start(), 0);
    CHECK(big > STAGE_ROOM);
    plug_rescans = 0;
    for (uint32_t i = 0; i < big; i++) {
        file_a[i] = (uint8_t)(i * 31 + (i >> 9));
        file_b[i] = (uint8_t)(i * 7 + (i >> 9));
    }
    memcpy(file_a, "SBCP", 4);
    memcpy(file_b, "SBCP", 4);
    put_le32(file_a + 8, big / 512);
    put_le32(file_b + 8, big / 512);
    for (unsigned i = 0; i < sizeof usage / sizeof usage[0]; i++)
        refused(usage[i], file_a, 5120, 1);
    refused(name, file_a, 0, 0);

    put("config/codeplug.bin", file_a, big, 0);
    CHECK(host_text_has("ok CONFIG\\CODEPLUG.BIN"));
    CHECK_EQ(sdp_new_dir(SDP_CONFIG, &d), 0);
    CHECK_EQ(fat_find_in(d, "CODEPLUG.BIN", 0, &old, &free0), 0);      /* where cp_card.c looks */
    CHECK(kind_holds(SDP_CONFIG, "CODEPLUG.BIN", file_a, big));
    CHECK_EQ(plug_rescans, 1);
    put(name, file_b, big, 0);
    CHECK(kind_holds(SDP_CONFIG, "CODEPLUG.BIN", file_b, big));
    CHECK_EQ(plug_rescans, 2);

    /* damaged on the way, not a code plug, cut, a failing card: the old one stays */
    free0 = free_now();
    put(name, file_a, big, 0x12345678);
    CHECK(host_text_has("CRC") && !host_text_has("ok "));
    not_written(name, file_a, big - 512, "header says");
    not_written(name, file_a, big - 1, "header says");
    not_written(name, file_a, 511, "not a code plug");
    memcpy(bad, file_a, big);
    bad[0] = 'X';
    not_written(name, bad, big, "not a code plug");
    not_written(name, bad, 5120, "not a code plug");
    writes = 0;
    fail_one = 3;
    not_written(name, file_a, big, "writing: ");
    CHECK(writes > 3);
    fail_one = -1;
    CHECK_EQ(free_now(), free0);
    CHECK(kind_holds(SDP_CONFIG, "CODEPLUG.BIN", file_b, big));
    CHECK_EQ(plug_rescans, 2);

    memcpy(bad, file_a, 5120);
    put_le32(bad + 8, 10);
    put(name, bad, 5120, 0);
    CHECK(kind_holds(SDP_CONFIG, "CODEPLUG.BIN", bad, 5120));
    CHECK_EQ(plug_rescans, 3);
}

static void test_maps(const char *file, const char *mkfs, int kbytes)
{
    static const char *const names[] = {
        "SHACKBOX\\MAPS\\WORLD.MAP", "SHACKBOX\\MAPS\\A.O7M.BIN", "SHACKBOX\\MAPS\\TOOLONGNM.O7M",
        "SHACKBOX\\MAPS\\.O7M", "SHACKBOX\\MAPS\\", "SHACKBOX\\MAPS\\..\\A.O7M", "SHACKBOX/MAPS/X/A.O7M",
        "SHACKBOX\\MAPS\\A B.O7M", "SHACKBOX\\MAPS\\AAAAAAAAAAAAAAAAAAAAAAAAAAAAAA.O7M",
        "SHACKBOX\\BBS\\MSG00001.TXT", "SHACKBOX\\BBS\\PKT.CFG", "SHACKBOX\\BBS\\ZORK1.SAV",
        "SHACKBOX\\BBS\\..\\A.Z3", "SHACKBOX\\BBS\\Z3",
    };
    static const char *const usage[] = {
        "SHACKBOX\\A.O7M", "MAPS\\A.O7M", "SHACKBOX\\MAPSX\\A.O7M", "IC-705\\BBS\\A.Z3", "BBS\\A.Z3",
        "\\\\SHACKBOX\\MAPS\\A.O7M", "SHACKBOX\\LOGS\\A.O7M",
    };
    const uint32_t big = BIG - 3u;      /* more than the room: streamed */
    uint32_t d, old, free0;

    restart();
    if (!make_image(file, mkfs, kbytes)) {
        CHECK(!"mkfs.vfat made an image");
        return;
    }
    CHECK_EQ(fat_mount(), 0);
    CHECK_EQ(fat_mkdir(0, "IC-705", 0x5B87, 0, &d), 0);
    CHECK_EQ(card_open(), 0);
    CHECK_EQ(sdp_start(), 0);
    CHECK(big > STAGE_ROOM);
    rescans = 0;
    make_map(file_a, big, 1);
    make_map(file_b, big, 2);
    for (unsigned i = 0; i < sizeof names / sizeof names[0]; i++) {
        refused(names[i], file_a, 20000, 0);
        CHECK(host_text_has("NAME 1 to 8 of A-Z"));
    }
    for (unsigned i = 0; i < sizeof usage / sizeof usage[0]; i++)
        refused(usage[i], file_a, 20000, 1);
    refused("SHACKBOX\\MAPS\\A.O7M", file_a, 0, 0);

    /* a big one, streamed; replaced; a damaged one leaves it */
    CHECK_EQ(put("shackbox/maps/sne.o7m", file_a, big, 0), CMD_OK);
    CHECK(host_text_has("ok SHACKBOX\\MAPS\\SNE.O7M"));
    CHECK(kind_holds(SDP_MAPS, "SNE.O7M", file_a, big));
    CHECK_EQ(rescans, 1);
    put("SHACKBOX\\MAPS\\SNE.O7M", file_b, big, 0);
    CHECK(kind_holds(SDP_MAPS, "SNE.O7M", file_b, big));
    CHECK_EQ(rescans, 2);
    free0 = free_now();
    put("SHACKBOX\\MAPS\\SNE.O7M", file_a, big, 0x12345678);
    CHECK(host_text_has("CRC") && !host_text_has("ok "));
    CHECK_EQ(free_now(), free0);
    memcpy(bad, file_a, big);
    bad[20] ^= 1;
    not_written("SHACKBOX\\MAPS\\SNE.O7M", bad, big, "header is damaged");
    not_written("SHACKBOX\\MAPS\\SNE.O7M", bad, 5000, "header is damaged");
    not_written("SHACKBOX\\MAPS\\SNE.O7M", file_a, big - 100, "cut short");
    not_written("SHACKBOX\\MAPS\\SNE.O7M", file_a, 60, "header is damaged");
    memcpy(bad, "D\0wU", 4);
    not_written("SHACKBOX\\MAPS\\SNE.O7M", bad, big, "Icom update package");
    memcpy(bad, "PK\3\4", 4);
    not_written("SHACKBOX\\MAPS\\NEW.O7M", bad, big, "not a street map");
    memcpy(bad, "O7MP\3", 5);
    not_written("SHACKBOX\\MAPS\\NEW.O7M", bad, 5000, "newer ShackBox");
    CHECK(kind_holds(SDP_MAPS, "SNE.O7M", file_b, big));

    /* a small version 1 map */
    make_map(bad, 5000, 3);
    bad[4] = 1;
    not_written("SHACKBOX\\MAPS\\V1.O7M", bad, 5000, "length");
    put_le32(bad + 32, 5000 - 40);
    put("SHACKBOX\\MAPS\\V1.O7M", bad, 5000, 0);
    CHECK(kind_holds(SDP_MAPS, "V1.O7M", bad, 5000));
    CHECK_EQ(rescans, 3);

    /* the card fails part way: all of it still taken in (none of it left
     * for the command line), nothing written, the old map there */
    writes = 0;
    fail_one = 3;
    free0 = free_now();
    not_written("SHACKBOX\\MAPS\\SNE.O7M", file_a, big, "writing: ");
    CHECK(writes > 3);
    fail_one = -1;
    CHECK_EQ(free_now(), free0);
    CHECK(kind_holds(SDP_MAPS, "SNE.O7M", file_b, big));
    CHECK_EQ(rescans, 3);

    /* a story: new ones in \SHACKBOX\BBS, one setup put in \IC-705\BBS there */
    for (uint32_t i = 0; i < 90000; i++)
        bad[i] = (uint8_t)(i * 7);
    bad[0] = 3;
    bad[26] = 90000 / 2 >> 8;
    bad[27] = (uint8_t)(90000 / 2);
    CHECK_EQ(fat_mkdir(ic705_dir, "BBS", 0x5B87, 0, &old), 0);
    CHECK_EQ(fat_write(old, "ZORK2.Z3", file_a, 1000, 0x5B87, 0), 0);
    put("SHACKBOX\\BBS\\ZORK1.Z3", bad, 90000, 0);
    CHECK(host_text_has("ok SHACKBOX\\BBS\\ZORK1.Z3 90000"));
    CHECK(kind_holds(SDP_BBS, "ZORK1.Z3", bad, 90000));
    CHECK(!sdp_new_dir(SDP_BBS, &d) && !fat_find_in(d, "ZORK1.Z3", 0, &old, &free0));
    put("SHACKBOX\\BBS\\ZORK2.Z3", bad, 90000, 0);
    CHECK(kind_holds(SDP_BBS, "ZORK2.Z3", bad, 90000));
    CHECK(fat_find_in(d, "ZORK2.Z3", 0, &old, &free0) == E_NOFILE);
    not_written("SHACKBOX\\BBS\\ZORK1.Z3", bad, 80000, "cut short");
    refused("SHACKBOX\\BBS\\ZORK1.Z3", bad, ZM_SIZE_MAX + 1, 0);
    bad[0] = 5;
    not_written("SHACKBOX\\BBS\\ZORK1.Z3", bad, 90000, "not a version 3 story");
    make_text(bad, 1000, 4);
    put("SHACKBOX\\BBS\\ZORK.LIC", bad, 1000, 0);
    CHECK(kind_holds(SDP_BBS, "ZORK.LIC", bad, 1000));
    bad[9] = 1;
    not_written("SHACKBOX\\BBS\\ZORK.LIC", bad, 1000, "not text");
    CHECK_EQ(rescans, 3);
    CHECK(fsck(file));
    restart();
}

/* ------------------------------------------- get: files off the card */

#define LOGN 300000u                    /* LOG.TXT here: more than a part, not a whole number of them */
static uint8_t took_buf[LOGN + 4096];

/* "get" with the words of @line, polled to the end as the console does;
 * its return. The host's bytes in took_buf/took_n; the card's reads
 * counted from 0. */
static int get_cmd(const char *line)
{
    char buf[100], *argv[8], *s = buf;
    int argc = 0, r;

    format(buf, sizeof buf, "%s", line);
    while (*s && argc < 8) {
        while (*s == ' ')
            *s++ = 0;
        if (!*s)
            break;
        argv[argc++] = s;
        while (*s && *s != ' ')
            s++;
    }
    host_text_clear();
    took = took_buf;
    took_n = 0;
    took_room = sizeof took_buf;
    reads = 0;
    most_read = 0;
    r = cmd_get(argc, argv);
    for (long i = 0; transfer_busy() && i < 10000000L; i++)
        transfer_poll();
    return r;
}

/* the last get sent @shown (as the header names it), @size bytes long,
 * from @off: @want's @n bytes, their CRC, the prompt; and is over */
static int sent(const char *shown, uint32_t size, uint32_t off, const uint8_t *want, uint32_t n)
{
    char head[80], crc[24];

    format(head, sizeof head, "get %s %u %u %u\n", shown, (unsigned)size, (unsigned)off, (unsigned)n);
    format(crc, sizeof crc, "crc %08x\n", (unsigned)crc32(want, n));
    return host_text_has(head) && host_text_has(crc) && host_text_has(PROMPT) &&
           !host_text_has("error") && took_n == n && !memcmp(took_buf, want, n) && !transfer_busy();
}

/* a get refused before any card read: @usage (CMD_USAGE) or an error
 * said, nothing sent, nothing left running */
static void get_refused_ok(const char *line, int usage)
{
    int r = get_cmd(line);

    if (usage)
        CHECK_EQ(r, CMD_USAGE);
    else
        CHECK(r == CMD_OK && host_text_has("error: "));
    CHECK_EQ(took_n, 0);
    CHECK_EQ(reads, 0);
    CHECK(!transfer_busy());
    if (r != (usage ? CMD_USAGE : CMD_OK) || took_n || reads)
        printf("  refused? get %s\n", line);
}

/* a file @name in @dir, @n bytes of @d */
static void card_file(uint32_t dir, const char *name, const uint8_t *d, uint32_t n)
{
    CHECK_EQ(fat_write(dir, name, d, n, 0x5B87, 0), 0);
}

static void test_get(const char *file, const char *mkfs, int kbytes)
{
    static const char *const bad_names[] = {
        "..\\LOG.TXT", "LOGS\\..\\WIFI.TXT", "IC-705\\LOG.TXT", "\\IC-705\\LOG.TXT",
        "LOGS\\POTA\\A261217.ADI", "NOPE\\X.TXT", "REC\\X.WAV", "LOG.TXT.", "TOOLONGNAME.TXT",
        "LOGS\\", "\\LOG.TXT", "C:\\LOG.TXT", "LOG.TXT x", "LOG.TXT 1 y", "LOG.TXT 1 2 3",
        "SHACKBOX\\LOGS\\SCANLOG.CSV", "LOGS\\\\SCANLOG.CSV", "LOG*.TXT",
    };
    static const char *const not_on_network[] = {
        "WIFI.TXT", "SETTINGS.BIN", "EEPR705.BIN", "APP.BIN", "MEMORY.CSV", "LOGS\\SCANLOG.CSV",
        "LOGS\\LOG.TXT", "POTA\\A261217.ADI", "SAT\\TLE.TXT", "CONFIG\\MEMORY.CSV",
        "CONFIG\\WIFI.TXT", "LOG4.TXT", "LOG.BAK", "NOPE.TXT",
    };
    static const char *const wifi_names[] = {
        "WIFI.TXT", "wifi.txt", "Wifi.Txt", "CONFIG\\WIFI.TXT", "logs/wifi.txt", "SAT\\WIFI.TXT",
        "WIFI.TXT 0 10",
        "LOOKUP.TXT", "lookup.txt", "CONFIG\\LOOKUP.TXT", "CONFIG\\Lookup.Txt 0 10",   /* the call look-up's logins */
    };
    uint32_t d, sat, logs, pota;

    restart();
    memset(&get, 0, sizeof get);
    memset(&tx, 0, sizeof tx);
    if (!make_image(file, mkfs, kbytes)) {
        CHECK(!"mkfs.vfat made an image");
        return;
    }
    CHECK_EQ(fat_mount(), 0);
    CHECK_EQ(fat_mkdir(0, "IC-705", 0x5B87, 0, &d), 0);
    CHECK_EQ(card_open(), 0);
    CHECK_EQ(sdp_start(), 0);           /* \SHACKBOX and its folders */
    make_text(file_a, LOGN, 11);
    make_text(file_b, 64 * 1024, 12);
    card_file(ic705_dir, "LOG.TXT", file_a, LOGN);
    card_file(ic705_dir, "LOG1.TXT", file_b, 5000);
    card_file(ic705_dir, "LOG2.TXT", file_b, 0);
    card_file(ic705_dir, "WIFI.TXT", (const uint8_t *)"SSID=x\r\nPASSWORD=y\r\n", 20);
    card_file(ic705_dir, "SETTINGS.BIN", file_b + 1, 1000);
    card_file(ic705_dir, "MEMORY.CSV", file_b + 2, 700);
    CHECK_EQ(fat_mkdir(ic705_dir, "SAT", 0x5B87, 0, &sat), 0);
    card_file(sat, "TLE.TXT", file_b + 3, 20000);
    CHECK_EQ(sdp_new_dir(SDP_LOGS, &logs), 0);
    card_file(logs, "SCANLOG.CSV", file_b + 4, 9000);
    CHECK_EQ(sdp_new_dir(SDP_POTA, &pota), 0);
    card_file(pota, "A261217.ADI", file_b + 5, 4097);

    /* the log, whole, over the cable: its size, the bytes, their CRC; read
     * a part at a time (never the whole file in RAM) */
    get_cmd("LOG.TXT");
    CHECK(sent("LOG.TXT", LOGN, 0, file_a, LOGN));
    CHECK(most_read <= GET_PART / 512);
    CHECK(reads >= LOGN / GET_PART);
    /* a part: from an odd byte, to the end, nothing at the end */
    get_cmd("log.txt 1000 5000");
    CHECK(sent("LOG.TXT", LOGN, 1000, file_a + 1000, 5000));
    get_cmd("LOG.TXT 299990");
    CHECK(sent("LOG.TXT", LOGN, 299990, file_a + 299990, 10));
    get_cmd("LOG.TXT 4095 99999999");
    CHECK(sent("LOG.TXT", LOGN, 4095, file_a + 4095, LOGN - 4095));
    get_cmd("LOG.TXT 300000");
    CHECK(sent("LOG.TXT", LOGN, LOGN, file_a, 0));
    get_cmd("LOG2.TXT");                /* empty */
    CHECK(sent("LOG2.TXT", 0, 0, file_b, 0));
    get_cmd("LOG.TXT 300001");
    CHECK(host_text_has("error: LOG.TXT is 300000 bytes: no byte 300001"));
    CHECK_EQ(took_n, 0);
    CHECK(!transfer_busy());
    /* a host that takes a little at a time: all of it, right */
    send_cap = 100;
    get_cmd("LOG1.TXT");
    CHECK(sent("LOG1.TXT", 5000, 0, file_b, 5000));
    send_cap = 0;

    /* the card layout's folders, by name (\SHACKBOX's, then the old place) */
    get_cmd("LOGS\\SCANLOG.CSV");
    CHECK(sent("LOGS\\SCANLOG.CSV", 9000, 0, file_b + 4, 9000));
    get_cmd("pota/a261217.adi");
    CHECK(sent("POTA\\A261217.ADI", 4097, 0, file_b + 5, 4097));
    get_cmd("SAT\\TLE.TXT");
    CHECK(sent("SAT\\TLE.TXT", 20000, 0, file_b + 3, 20000));
    get_cmd("CONFIG\\MEMORY.CSV");      /* not moved yet: \IC-705's */
    CHECK(sent("CONFIG\\MEMORY.CSV", 700, 0, file_b + 2, 700));
    get_cmd("SETTINGS.BIN");
    CHECK(sent("SETTINGS.BIN", 1000, 0, file_b + 1, 1000));

    /* not there, or a folder: an error, nothing sent */
    get_cmd("NOPE.TXT");
    CHECK(host_text_has("error: NOPE.TXT: "));
    CHECK_EQ(took_n, 0);
    get_cmd("SAT");
    CHECK(host_text_has("error: SAT: "));
    CHECK_EQ(took_n, 0);
    get_cmd("LOGS\\NOPE.CSV");
    CHECK(host_text_has("error: LOGS\\NOPE.CSV: "));
    CHECK(!transfer_busy());

    /* WIFI.TXT: never, over the cable either, in any folder or case (the
     * CONFIG one would be \IC-705's) */
    for (unsigned i = 0; i < sizeof wifi_names / sizeof wifi_names[0]; i++) {
        get_refused_ok(wifi_names[i], 0);
        CHECK(host_text_has("passwords"));
    }
    /* a logbook certificate: never sent, over the cable either, in any
     * folder or case (docs/LOGGING_DESIGN.md B5.7). The files need not be
     * on the card: the refusal comes before any read */
    static const char *const cert_names[] = {
        "K1ABC.P12", "k1abc.p12", "CONFIG\\K1ABC.P12", "C1.SEA", "config\\c1.sea",
        "C1.CRT", "CONFIG\\C7.CRT", "IC-705.P12", "LOGS\\X.P12",
    };
    card_file(ic705_dir, "K1ABC.P12", file_b, 1900);   /* present, still refused */
    for (unsigned i = 0; i < sizeof cert_names / sizeof cert_names[0]; i++) {
        get_refused_ok(cert_names[i], 0);
        CHECK(host_text_has("certificate"));
    }

    /* not a name of the layout: usage, nothing read */
    for (unsigned i = 0; i < sizeof bad_names / sizeof bad_names[0]; i++)
        get_refused_ok(bad_names[i], 1);

    /* over the network: the log only */
    host_local = 0;
    get_cmd("LOG.TXT");
    CHECK(sent("LOG.TXT", LOGN, 0, file_a, LOGN));
    get_cmd("log1.txt 10 20");
    CHECK(sent("LOG1.TXT", 5000, 10, file_b + 10, 20));
    get_cmd("LOG3.TXT");                /* allowed, not there */
    CHECK(host_text_has("error: LOG3.TXT: "));
    CHECK(!host_text_has("network"));
    for (unsigned i = 0; i < sizeof not_on_network / sizeof not_on_network[0]; i++)
        get_refused_ok(not_on_network[i], 0);
    get_cmd("SETTINGS.BIN");
    CHECK(host_text_has("over the network only the log"));
    /* the certificate files: refused over the network with their own reason,
     * not the generic "network only the log" */
    for (unsigned i = 0; i < sizeof cert_names / sizeof cert_names[0]; i++) {
        get_refused_ok(cert_names[i], 0);
        CHECK(host_text_has("certificate"));
    }
    host_local = 1;

    /* transmitting: refused before the card is read */
    radio_tx.on = 1;
    get_refused_ok("LOG.TXT", 0);
    CHECK(host_text_has("not while transmitting"));
    host_local = 0;
    get_refused_ok("LOG.TXT", 0);
    host_local = 1;
    radio_tx.on = 0;

    /* a transmission begins part way: no card read after it, the rest
     * zeros (the stream whole for the host), then the error, no CRC */
    tx_from = 10000;
    get_cmd("LOG.TXT");
    CHECK_EQ(took_n, LOGN);
    CHECK(!memcmp(took_buf, file_a, 3 * GET_PART));
    {
        int zeros = 1;

        for (uint32_t i = 3 * GET_PART; i < LOGN; i++)
            zeros &= took_buf[i] == 0;
        CHECK(zeros);
    }
    CHECK_EQ(reads, reads_at_tx);
    CHECK(host_text_has("error: transmitting at byte 12288"));
    CHECK(!host_text_has("crc "));
    CHECK(host_text_has(PROMPT));
    CHECK(!transfer_busy());
    tx_from = 0xFFFFFFFFu;
    radio_tx.on = 0;

    /* a card error part way: the same; then again, right */
    {
        get_cmd("LOG.TXT");
        fail_read = reads / 2;
        get_cmd("LOG.TXT");
        fail_read = -1;
        CHECK_EQ(took_n, LOGN);
        CHECK(host_text_has("error: "));
        CHECK(host_text_has(" at byte "));
        CHECK(!host_text_has("crc "));
        CHECK(!transfer_busy());
        get_cmd("LOG.TXT");
        CHECK(sent("LOG.TXT", LOGN, 0, file_a, LOGN));
    }

    /* the host gone part way: it stops, nothing left running */
    gone_from = 50000;
    get_cmd("LOG.TXT");
    CHECK(took_n < LOGN);
    CHECK(!host_text_has("crc "));
    CHECK(!transfer_busy());
    gone_from = 0xFFFFFFFFu;
    host_there = 1;
    get_cmd("LOG.TXT");
    CHECK(sent("LOG.TXT", LOGN, 0, file_a, LOGN));

    /* nothing on the card changed */
    CHECK(fsck(file));
    took = 0;
    restart();
}

/* ------------------- APP.BIN's room: USB's window (include/stage_mem.h) */

#define APP_ROOM STAGE_USB_SIZE         /* 786432: then APP.BIN's buffers */
#define MID      1000000u               /* past APP.BIN's room, within BOOT.BIN's */
#define GUARD    0xA5

/* the staging area past APP.BIN's room: its buffers there (FT8's ring,
 * RECORD's), which put must never write */
static void guard_set(void)
{
    memset(stage + APP_ROOM, GUARD, STAGE_MAX - APP_ROOM);
}

static int guard_whole(void)
{
    for (uint32_t i = APP_ROOM; i < STAGE_MAX; i++)
        if (stage[i] != GUARD)
            return 0;
    return 1;
}

static void test_room(const char *file, const char *mkfs, int kbytes)
{
    char a0[16] = "20900000", a1[16] = "1000", a2[16] = "0";
    char *load_argv[] = { a0, a1, a2 };
    uint32_t d;

    restart();
    if (!make_image(file, mkfs, kbytes)) {
        CHECK(!"mkfs.vfat made an image");
        return;
    }
    CHECK_EQ(fat_mount(), 0);
    CHECK_EQ(fat_mkdir(0, "IC-705", 0x5B87, 0, &d), 0);
    CHECK_EQ(card_open(), 0);
    room = APP_ROOM;
    mem_lo = STAGE_MEM_START;
    mem_hi = STAGE_MEM_END;
    guard_set();

    /* as big as the room: held whole, as a small one */
    make_text(file_a, APP_ROOM, 21);
    put("WORLD.MAP", file_a, APP_ROOM, 0);
    CHECK(host_text_has("ok WORLD.MAP 786432 bytes written"));
    CHECK(card_file_is("WORLD.MAP", file_a, APP_ROOM));
    CHECK(guard_whole());

    /* bigger than the room (BOOT.BIN held these whole): streamed, in
     * pieces no bigger than the room; nothing past it written */
    make_text(file_b, APP_ROOM + 1, 22);
    put("WORLD.MAP", file_b, APP_ROOM + 1, 0);
    CHECK(host_text_has("ok WORLD.MAP 786433 bytes written"));
    CHECK(card_file_is("WORLD.MAP", file_b, APP_ROOM + 1));
    CHECK(guard_whole());
    make_text(file_a, MID, 23);
    put("WORLD.MAP", file_a, MID, 0);
    CHECK(host_text_has("ok WORLD.MAP 1000000 bytes written"));
    CHECK(card_file_is("WORLD.MAP", file_a, MID));
    CHECK(guard_whole());

    /* a big APP.BIN and a 1 MB BOOT.BIN: streamed, their headers and
     * image CRCs checked piece by piece, as before */
    make_prog(file_b, BIG, 0x20100000, 24);
    put("APP.BIN", file_b, BIG, 0);
    CHECK(host_text_has("ok APP.BIN 1698496 bytes written"));
    CHECK(card_holds("APP.BIN", file_b, BIG));
    CHECK(guard_whole());
    /* USB is answered between the pieces: never long at the card in one go
     * (128 KB, and what the FAT needs) */
    CHECK(poll_most > 0);
    CHECK(poll_most <= 160 * 1024 / 512);
    /* BOOT.BIN: as big as restart.c reads (BOOT_FILE_MAX, the room)
     * held whole and written; its image damaged, refused; one byte more,
     * or 1 MB (within BOOT_MAX), refused before "ready", the old one kept */
    make_prog(file_a, BOOT_FILE_MAX, 0x20700000, 25);
    put("BOOT.BIN", file_a, BOOT_FILE_MAX, 0);
    CHECK(host_text_has("ok BOOT.BIN 786432 bytes written"));
    CHECK(card_file_is("BOOT.BIN", file_a, BOOT_FILE_MAX));
    CHECK(guard_whole());
    make_prog(bad, BOOT_FILE_MAX, 0x20700000, 26);
    bad[BOOT_FILE_MAX - 1000] ^= 0x40;
    put("BOOT.BIN", bad, BOOT_FILE_MAX, 0);
    CHECK(host_text_has("image CRC wrong"));
    CHECK(card_file_is("BOOT.BIN", file_a, BOOT_FILE_MAX));
    make_prog(bad, BOOT_FILE_MAX + 1, 0x20700000, 27);
    put("BOOT.BIN", bad, BOOT_FILE_MAX + 1, 0);
    CHECK(host_text_has("error: BOOT.BIN: 786433 bytes; it takes at most 786432"));
    CHECK(!host_text_has("ready"));
    CHECK_EQ(feed_left, BOOT_FILE_MAX + 1);
    make_prog(bad, MID, 0x20700000, 28);
    put("BOOT.BIN", bad, MID, 0);
    CHECK(host_text_has("error: BOOT.BIN: 1000000 bytes; it takes at most 786432"));
    CHECK(card_file_is("BOOT.BIN", file_a, BOOT_FILE_MAX));
    CHECK(guard_whole());

    /* restart.c's read of BOOT.BIN (card.c load_boot): into USB's window
     * only, whatever room the program has (an app's is all of the staging
     * area, its cached part lent to its heap): as big as the window, read;
     * one byte more (copied to the card some other way), refused, nothing
     * past the window written */
    for (int r = 0; r < 2; r++) {
        const struct header *h;

        room = r ? STAGE_MAX : APP_ROOM;
        memset(stage, 0, APP_ROOM);
        host_text_clear();
        h = load_boot(stage);
        CHECK(h != 0);
        CHECK(h && !memcmp(stage, file_a, BOOT_FILE_MAX));
        CHECK(guard_whole());
        make_prog(bad, BOOT_FILE_MAX + 1, 0x20700000, 29);
        card_file(ic705_dir, "BOOT.BIN", bad, BOOT_FILE_MAX + 1);
        host_text_clear();
        CHECK(load_boot(stage) == 0);
        CHECK(host_text_has("BOOT.BIN: "));
        CHECK(guard_whole());
        card_file(ic705_dir, "BOOT.BIN", file_a, BOOT_FILE_MAX);
    }
    room = APP_ROOM;

    /* "load" over the buffers: refused before "ready", nothing taken */
    host_text_clear();
    cmd_load(3, load_argv);
    CHECK(host_text_has("not free RAM"));
    CHECK(host_text_has("staging area, 20900000..209bffff"));
    CHECK(!host_text_has("ready"));
    CHECK(!transfer_busy());
    format(a0, sizeof a0, "%s", "209bfff0");   /* its last bytes */
    format(a1, sizeof a1, "%s", "16");
    host_text_clear();
    cmd_load(3, load_argv);
    CHECK(host_text_has("not free RAM"));
    CHECK(!transfer_busy());
    format(a0, sizeof a0, "%s", "208ffc00");   /* USB's window up to them: as before */
    format(a1, sizeof a1, "%s", "1024");
    host_text_clear();
    cmd_load(3, load_argv);
    CHECK(host_text_has("ready"));
    CHECK(transfer_busy());
    transfer_cancel();
    format(a1, sizeof a1, "%s", "1025");       /* one byte into them */
    host_text_clear();
    cmd_load(3, load_argv);
    CHECK(host_text_has("not free RAM"));
    CHECK(!transfer_busy());
    CHECK(guard_whole());
    CHECK(fsck(file));

    room = STAGE_MAX;                   /* BOOT.BIN's again */
    mem_lo = mem_hi = 0;
    restart();
}

/* "load" while APP.BIN runs: never over what it keeps after the staging
 * area (rtos/app.ld __kept_start..__kept_end: the copy loop, REMOTE_STAY
 * and REMOTE_WHY, the hand-over, .midbss, the log, .highram), each edge;
 * the 32 KB under the stacks still free; BOOT.BIN's as before */
static int load_ok(uint32_t a, uint32_t n)
{
    char a0[16], a1[16], a2[16] = "0";
    char *argv[] = { a0, a1, a2 };
    int r;

    format(a0, sizeof a0, "%08lx", a);
    format(a1, sizeof a1, "%lu", n);
    host_text_clear();
    cmd_load(3, argv);
    r = host_text_has("ready") && transfer_busy();
    if (transfer_busy())
        transfer_cancel();
    if (!r && !host_text_has("not free RAM"))
        CHECK(!"load either ready or refused as not free RAM");
    return r;
}

static void test_kept(void)
{
    static const struct { uint32_t a, n; } in[] = {
        { 0x209C0000, 1 },              /* the copy loop's first byte */
        { 0x209C0100, 4 },              /* REMOTE_STAY */
        { 0x209C0104, 64 },             /* REMOTE_WHY */
        { 0x209C0200, 256 },            /* the hand-over */
        { 0x209C0400, 8 },              /* .midbss's first bytes */
        { 0x209C7FFC, 4 },              /* MID's last */
        { 0x209C8000, 64 },             /* the log's header */
        { 0x209D0000, 64 },             /* the log's end, the gap after it */
        { 0x209D1000, 4 },              /* HIGH's first bytes */
        { 0x209E7FFF, 1 },              /* HIGH's last byte */
        { 0x209E7000, 0x1001 },         /* from HIGH into the launch block */
        { RAM_LAUNCH, 16 },             /* the launch block (lib/launch.h) */
        { RAM_LAUNCH + RAM_LAUNCH_SIZE - 1, 2 },
    };

    restart();
    for (int k = 0; k < 2; k++) {
        /* BOOT.BIN's (none kept), then APP.BIN's */
        kept_lo = k ? 0x209C0000 : 0;
        kept_hi = k ? RAM_LAUNCH + RAM_LAUNCH_SIZE : 0;
        for (unsigned i = 0; i < sizeof in / sizeof in[0]; i++)
            if (load_ok(in[i].a, in[i].n) != !k) {
                printf("test_kept: load %08lx %lu with %s running: %s\n", (unsigned long)in[i].a,
                       (unsigned long)in[i].n, k ? "APP.BIN" : "BOOT.BIN", k ? "taken" : "refused");
                CHECK(!"as the program running keeps it");
            }
        CHECK(load_ok(0x209BFC00, 0x400));             /* the staging area to its end */
        CHECK(load_ok(0x209BFC00, 0x401) == !k);       /* one byte into the copy loop */
        CHECK(load_ok(RAM_LAUNCH + RAM_LAUNCH_SIZE, 1));    /* the free 28 KB under the stacks */
        CHECK(load_ok(RAM_LAUNCH + RAM_LAUNCH_SIZE, RAM_STACK - RAM_LAUNCH - RAM_LAUNCH_SIZE));
        CHECK(!load_ok(RAM_LAUNCH + RAM_LAUNCH_SIZE, RAM_STACK - RAM_LAUNCH - RAM_LAUNCH_SIZE + 1));
    }
    CHECK(!load_ok(0x209C0000, 16));
    CHECK(host_text_has("nor what it keeps after them, 209c0000..209e8fff"));
    kept_lo = kept_hi = 0;
    CHECK(load_ok(0x209C0000, 16));
    CHECK(!host_text_has("nor what it keeps"));
    restart();
}

/* the console's picture of the screen: none while a password is typed, and
 * one that had begun goes on black */
extern int host_private;
static void test_shot(void)
{
    const uint32_t all = LCD_W * LCD_H * 2;
    uint8_t *lcd = mmap(0, all, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_32BIT, -1, 0);
    uint32_t i;

    CHECK(lcd != MAP_FAILED);
    memset(lcd, 0x5A, all);
    GR2_BASE = (uint32_t)(uintptr_t)lcd;
    took = malloc(took_room = all);
    took_n = 0;
    host_private = 1;
    host_text_clear();
    CHECK_EQ(cmd_shot(0, 0), CMD_OK);
    CHECK(host_text_has("hidden while a password is typed"));
    CHECK(!tx.left);
    CHECK_EQ(took_n, 0);

    host_private = 0;
    cmd_shot(0, 0);
    for (i = 0; i < 10; i++)
        transfer_poll();
    CHECK_EQ(took_n, 10 * 4096);
    host_private = 1;                   /* the keys open meanwhile */
    while (tx.left)
        transfer_poll();
    CHECK_EQ(took_n, all);
    for (i = 0; i < 10 * 4096 && took[i] == 0x5A; i++)
        ;
    CHECK_EQ(i, 10 * 4096);
    for (; i < all && !took[i]; i++)
        ;
    CHECK_EQ(i, all);
    host_private = 0;
    free(took);
    took = 0;
    took_n = took_room = 0;
    munmap(lcd, all);
}

int main(void)
{
    test_shot();
    test_kept();
    test_room("xroom16.img", "mkfs.vfat -C -F 16", 32768);
    test_room("xroom32.img", "mkfs.vfat -C -F 32 -s 1", 66000);
    test_get("xget16.img", "mkfs.vfat -C -F 16", 32768);
    test_get("xget32.img", "mkfs.vfat -C -F 32 -s 1", 66000);
    test_volume("xfer16.img", "mkfs.vfat -C -F 16", 32768);
    test_volume("xfer32.img", "mkfs.vfat -C -F 32 -s 1", 66000);
    test_sat("xsat16.img", "mkfs.vfat -C -F 16", 32768);
    test_sat("xsat32.img", "mkfs.vfat -C -F 32 -s 1", 66000);
    test_apps("xapps16.img", "mkfs.vfat -C -F 16", 32768);
    test_apps("xapps32.img", "mkfs.vfat -C -F 32 -s 1", 66000);
    test_refusals("xicom16.img", "mkfs.vfat -C -F 16", 32768);
    test_refusals("xicom32.img", "mkfs.vfat -C -F 32 -s 1", 66000);
    test_morse("xmorse16.img", "mkfs.vfat -C -F 16", 32768);
    test_morse("xmorse32.img", "mkfs.vfat -C -F 32 -s 1", 66000);
    test_maps("xmaps16.img", "mkfs.vfat -C -F 16", 32768);
    test_plug("xmaps16.img", "mkfs.vfat -C -F 16", 32768);
    test_maps("xmaps32.img", "mkfs.vfat -C -F 32 -s 1", 66000);
    test_plug("xmaps32.img", "mkfs.vfat -C -F 32 -s 1", 66000);
    test_network_writes("xnet16.img", "mkfs.vfat -C -F 16", 32768);
    return check_done("test_transfer");
}
