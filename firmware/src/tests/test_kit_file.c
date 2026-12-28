/* A card app's own files (apps/kit/kit_file.c), on a FAT16 card image in
 * RAM: saved and read back whole, the folders made by the first save only,
 * two apps' files apart, bad names, no card, a file too long, a page that
 * closes before the remote task's turn, no memory; the heap given back
 * each time. */
#include <stdio.h>
#include <stdlib.h>
#include "rtos.h"
#include "../fs/fat.c"
#include "../fs/sd_paths.c"
#include "../apps/kit/kit_file.c"

/* the app: its name as long, and as odd, as one may be (the kit takes 8) */
const struct app_def app_def = { .name = "my notes 2" };

static uint8_t image[16 << 20];
static uint8_t zeros[64 * 512] __attribute__((aligned(4)));
static uint8_t data[KIT_FILE_MAX + 1], back[KIT_FILE_MAX + 1];

int card_open(void)
{
    return 1;                           /* no card, unless make_card() set ic705_dir */
}

static void make_card(void)
{
    uint32_t cluster, size;
    FILE *fp;

    if (system("rm -f kit_file.img; mkfs.vfat -C -F 16 kit_file.img 16384 >/dev/null") ||
        !(fp = fopen("kit_file.img", "rb"))) {
        CHECK(!"mkfs.vfat made an image");
        exit(1);
    }
    CHECK_EQ(fread(image, 1, sizeof image, fp), sizeof image);
    fclose(fp);
    host_card(image, sizeof image);
    CHECK_EQ(fat_mount(), 0);
    CHECK_EQ(fat_write(0, "IC-705", zeros, 512 * v.spc, 0x5B87, 0), 0);
    for (uint32_t i = 0; i < v.root_sectors * 512; i += 32) {
        uint8_t *e = image + v.root_lba * 512 + i;

        if (!memcmp(e, "IC-705     ", 11)) {
            e[11] = 0x10;
            e[28] = e[29] = e[30] = e[31] = 0;
        }
    }
    cache_valid = 0;
    CHECK_EQ(fat_find_in(0, "IC-705", 1, &cluster, &size), 0);
    ic705_dir = cluster;
}


static int turns(void)
{
    for (int i = 0; i < 5 && kit_file_busy(); i++)
        kit_file_poll();
    CHECK_EQ(kit_file_busy(), 0);
    return kit_file_state();
}

static int saved(const char *name, uint32_t n)
{
    CHECK_EQ(kit_file_write(name, data, n), 0);
    CHECK_EQ(kit_file_state(), KIT_FILE_BUSY);
    CHECK_EQ(kit_file_busy(), 1);
    return turns();
}

static int got(const char *name, uint32_t cap)
{
    memset(back, 'x', sizeof back);
    CHECK_EQ(kit_file_read(name, back, cap), 0);
    return turns();
}

static void test_whole(void)
{
    static const uint32_t sizes[] = { 0, 1, 511, 512, 513, 5000, KIT_FILE_MAX };
    size_t used = host_heap_used;
    uint32_t c, size, at;

    CHECK_EQ(kit_file_state(), KIT_FILE_IDLE);
    CHECK_EQ(kit_file_write("A.TXT", data, 5), 0);
    CHECK_EQ(turns(), KIT_FILE_NO_CARD);
    make_card();
    for (uint32_t i = 0; i < sizeof data; i++)
        data[i] = (uint8_t)(i * 31 + 7);
    CHECK_EQ(got("NOTES.TXT", 100), KIT_FILE_NONE);
    CHECK_EQ(kit_file_len(), 0);
    CHECK_EQ(fat_find_in(0, SDP_NEW_HOME, 1, &c, &size), E_NOFILE);  /* a read makes no folder */
    for (unsigned i = 0; i < sizeof sizes / sizeof sizes[0]; i++) {
        CHECK_EQ(saved("NOTES.TXT", sizes[i]), KIT_FILE_DONE);
        CHECK_EQ(got("NOTES.TXT", KIT_FILE_MAX), KIT_FILE_DONE);
        CHECK_EQ(kit_file_len(), sizes[i]);
        CHECK(!memcmp(back, data, sizes[i]));
        CHECK_EQ(back[sizes[i]], 'x');          /* nothing past its end */
    }
    CHECK_EQ(saved("NOTES.TXT", 100), KIT_FILE_DONE);   /* shorter: replaced, not added to */
    CHECK_EQ(got("NOTES.TXT", 100), KIT_FILE_DONE);
    CHECK_EQ(kit_file_len(), 100);
    CHECK_EQ(got("NOTES.TXT", 99), KIT_FILE_TOO_BIG);
    CHECK_EQ(back[0], 'x');
    CHECK_EQ(host_heap_used, used);
    /* where it is: \SHACKBOX\APPDATA\MY_NOTES */
    CHECK_EQ(fat_find_in(0, SDP_NEW_HOME, 1, &at, &size), 0);
    CHECK_EQ(fat_find_in(at, SDP_D_APPDATA, 1, &at, &size), 0);
    CHECK_EQ(fat_find_in(at, "MY_NOTES", 1, &at, &size), 0);
    CHECK_EQ(fat_find_in(at, "NOTES.TXT", 0, &c, &size), 0);
    CHECK_EQ(size, 100);
}

static void test_refused(void)
{
    static const char *const bad[] = { "", "A", ".TXT", "A.", "a.txt", "NINECHARS.TXT", "A.TEXT", "A B.TXT", "..",
                                       "..\\A.TXT", "X\\A.TXT", "X/A.TXT", "A.TX.T" };
    static const char *const good[] = { "A.B", "12345678.123", "A_B-C.D-E" };
    size_t used = host_heap_used;
    int full = host_heap_full;

    for (unsigned i = 0; i < sizeof bad / sizeof bad[0]; i++) {
        CHECK_EQ(kit_file_read(bad[i], back, 10), -1);
        CHECK_EQ(kit_file_write(bad[i], data, 10), -1);
    }
    for (unsigned i = 0; i < sizeof good / sizeof good[0]; i++)
        CHECK_EQ(saved(good[i], 10), KIT_FILE_DONE);
    CHECK_EQ(kit_file_read(0, back, 10), -1);
    CHECK_EQ(kit_file_read("A.B", 0, 10), -1);
    CHECK_EQ(kit_file_read("A.B", back, 0), -1);
    CHECK_EQ(kit_file_write("A.B", 0, 1), -1);
    CHECK_EQ(kit_file_write("A.B", data, KIT_FILE_MAX + 1), -1);
    /* one at a time: a second one refused, the first done as asked */
    CHECK_EQ(kit_file_write("A.B", data, 20), 0);
    CHECK_EQ(kit_file_write("A.B", data, 30), -1);
    CHECK_EQ(kit_file_read("A.B", back, 30), -1);
    CHECK_EQ(turns(), KIT_FILE_DONE);
    CHECK_EQ(got("A.B", 100), KIT_FILE_DONE);
    CHECK_EQ(kit_file_len(), 20);
    /* no memory: refused, never the malloc-failed hook (which stops the radio) */
    host_heap_largest = 64;
    CHECK_EQ(kit_file_write("A.B", data, 1000), -1);
    CHECK_EQ(got("A.B", 100), KIT_FILE_FAILED);
    host_heap_largest = (size_t)-1;
    CHECK_EQ(host_heap_full, full);
    CHECK_EQ(host_heap_used, used);
}

/* a page that closes: a read never touches its buffer again; a save is done */
static void test_cancel(void)
{
    size_t used = host_heap_used;

    memset(back, 'x', sizeof back);
    CHECK_EQ(kit_file_read("A.B", back, 100), 0);
    kit_file_cancel();
    CHECK_EQ(kit_file_state(), KIT_FILE_IDLE);
    CHECK_EQ(turns(), KIT_FILE_IDLE);
    CHECK_EQ(back[0], 'x');
    CHECK_EQ(kit_file_write("LAST.TXT", data, 33), 0);
    kit_file_cancel();
    CHECK_EQ(kit_file_busy(), 1);
    CHECK_EQ(turns(), KIT_FILE_IDLE);
    CHECK_EQ(got("LAST.TXT", 100), KIT_FILE_DONE);
    CHECK_EQ(kit_file_len(), 33);
    CHECK_EQ(host_heap_used, used);
}

/* a big file in parts, from any byte, in any order; its end; changed
 * between two parts; no such file */
static void test_parts(void)
{
    static uint8_t big_one[300001] __attribute__((aligned(4)));
    uint32_t at, c, size, seed = 5;
    size_t used = host_heap_used;

    for (uint32_t i = 0; i < sizeof big_one; i++)
        big_one[i] = (uint8_t)(i * 7 + (i >> 8) * 31 + (i >> 16));
    CHECK_EQ(fat_find_in(0, SDP_NEW_HOME, 1, &at, &size), 0);
    CHECK_EQ(fat_find_in(at, SDP_D_APPDATA, 1, &at, &size), 0);
    CHECK_EQ(fat_find_in(at, "MY_NOTES", 1, &at, &size), 0);
    CHECK_EQ(fat_write(at, "BIG.WAD", big_one, sizeof big_one, 0x5B87, 0), 0);
    for (int i = 0; i < 400; i++) {
        uint32_t from, n, want;

        seed = seed * 1103515245u + 12345;
        from = (seed >> 4) % (sizeof big_one + 2000);
        seed = seed * 1103515245u + 12345;
        n = i % 5 == 4 ? KIT_FILE_MAX : 1 + (seed >> 8) % 3000;
        if (i % 7 == 0)
            from &= ~511u;
        want = from >= sizeof big_one ? 0 : sizeof big_one - from < n ? (uint32_t)sizeof big_one - from : n;
        memset(back, 'x', sizeof back);
        CHECK_EQ(kit_file_read_at("BIG.WAD", from, back, n), 0);
        CHECK_EQ(turns(), KIT_FILE_DONE);
        CHECK_EQ(kit_file_len(), want);
        CHECK_EQ(kit_file_size(), sizeof big_one);
        CHECK(!memcmp(back, big_one + from, want));
        CHECK_EQ(back[want], 'x');
    }
    CHECK_EQ(got("BIG.WAD", KIT_FILE_MAX), KIT_FILE_TOO_BIG);   /* whole: as before */
    /* written again between two parts: the new one's bytes */
    CHECK_EQ(saved("NEW.BIN", 40000), KIT_FILE_DONE);
    CHECK_EQ(kit_file_read_at("NEW.BIN", 39000, back, 5000), 0);
    CHECK_EQ(turns(), KIT_FILE_DONE);
    CHECK_EQ(kit_file_len(), 1000);
    data[39000] ^= 0xFF;
    CHECK_EQ(saved("NEW.BIN", 40000), KIT_FILE_DONE);
    CHECK_EQ(kit_file_size(), 0);               /* a save has none */
    CHECK_EQ(kit_file_read_at("NEW.BIN", 39000, back, 5000), 0);
    CHECK_EQ(turns(), KIT_FILE_DONE);
    CHECK(!memcmp(back, data + 39000, 1000));
    data[39000] ^= 0xFF;
    CHECK_EQ(kit_file_read_at("NO.WAD", 0, back, 100), 0);
    CHECK_EQ(turns(), KIT_FILE_NONE);
    CHECK_EQ(kit_file_read_at("BIG.WAD", 0, back, KIT_FILE_MAX + 1), -1);
    CHECK_EQ(kit_file_read_at("BIG.WAD", 0, 0, 10), -1);
    CHECK_EQ(kit_file_read_at("big.wad", 0, back, 10), -1);
    /* the page closes first: not touched */
    back[0] = 'x';
    CHECK_EQ(kit_file_read_at("BIG.WAD", 100, back, 10), 0);
    kit_file_cancel();
    CHECK_EQ(turns(), KIT_FILE_IDLE);
    CHECK_EQ(back[0], 'x');
    CHECK_EQ(host_heap_used, used);
    (void)c;
}

int main(void)
{
    test_whole();
    test_refused();
    test_cancel();
    test_parts();
    return check_done("kit_file");
}
