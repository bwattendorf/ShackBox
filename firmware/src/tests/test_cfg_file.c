/* A \SHACKBOX\CONFIG file read into a page's lent buffer (cfg_file.c), from
 * a FAT16 card image in RAM: no card, no file, the file whole with its
 * NUL, an empty one, one too big for the buffer, a page closed before the
 * remote task's turn (its buffer never written), the heap given back each
 * time. Made-up file contents only. */
#include <stdio.h>
#include <stdlib.h>
#include "rtos.h"
#include "../fs/fat.c"
#include "../fs/sd_paths.c"
#include "../app/cfg_file.c"

static uint8_t image[16 << 20];
static uint8_t zeros[64 * 512] __attribute__((aligned(4)));
static uint8_t text[16 * 1024] __attribute__((aligned(4)));

int card_open(void)
{
    return 1;                           /* no card, unless make_card() set ic705_dir */
}

static void make_card(void)
{
    uint32_t cluster, size;
    FILE *fp;

    if (system("rm -f cfg_file.img; mkfs.vfat -C -F 16 cfg_file.img 16384 >/dev/null") ||
        !(fp = fopen("cfg_file.img", "rb"))) {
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

static void put_file(int n)
{
    CHECK_EQ(fat_done(fat_write(ic705_dir, PRESETS_FILE, text, (uint32_t)n, 0x5B87, 0)), 0);
}

/* asked, and the remote task's turns run until it is done */
static int run(char *buf, int cap)
{
    cfg_file_read(SDF_PRESETS, buf, cap);
    for (int i = 0; i < 10 && cfg_file_state() == CFG_F_BUSY; i++)
        cfg_file_poll();
    return cfg_file_state();
}

static void test_card(void)
{
    static char buf[4096];
    size_t used = host_heap_used;
    int n;

    ic705_dir = 0;
    CHECK_EQ(run(buf, sizeof buf), CFG_F_NOCARD);
    CHECK_EQ(cfg_file_len(), 0);
    make_card();
    CHECK_EQ(run(buf, sizeof buf), CFG_F_NOFILE);
    CHECK_EQ(host_heap_used, used);

    n = format((char *)text, sizeof text, "# presets\r\nFT8 40m;7074000;USB;1;FT8\r\n");
    put_file(n);
    memset(buf, 'x', sizeof buf);
    CHECK_EQ(run(buf, sizeof buf), CFG_F_READ);
    CHECK_EQ(cfg_file_len(), n);
    CHECK(!memcmp(buf, text, (unsigned)n));
    CHECK_EQ(buf[n], 0);
    CHECK_EQ(host_heap_used, used);

    put_file(0);
    CHECK_EQ(run(buf, sizeof buf), CFG_F_READ);
    CHECK_EQ(cfg_file_len(), 0);
    CHECK_EQ(buf[0], 0);

    /* the file and its NUL must fit: one byte short is too big */
    memset(text, 'a', 100);
    put_file(100);
    CHECK_EQ(run(buf, 100), CFG_F_BIG);
    CHECK_EQ(cfg_file_len(), 0);
    CHECK_EQ(run(buf, 101), CFG_F_READ);
    CHECK_EQ(cfg_file_len(), 100);
    CHECK_EQ(buf[100], 0);
    CHECK_EQ(host_heap_used, used);
}

/* the page closed before the remote task's turn: nothing written into its
 * buffer, the job idle again; and closed after the read: the state kept */
static void test_cancel(void)
{
    static char buf[256];
    size_t used = host_heap_used;

    memset(text, 'b', 50);
    put_file(50);
    memset(buf, 'x', sizeof buf);
    cfg_file_read(SDF_PRESETS, buf, sizeof buf);
    CHECK_EQ(cfg_file_state(), CFG_F_BUSY);
    cfg_file_cancel();
    CHECK_EQ(cfg_file_state(), CFG_F_NONE);
    cfg_file_poll();
    CHECK_EQ(cfg_file_state(), CFG_F_NONE);
    CHECK_EQ(buf[0], 'x');
    CHECK_EQ(host_heap_used, used);
    /* no buffer lent: refused at once, nothing for the remote task */
    cfg_file_read(SDF_PRESETS, 0, 10);
    CHECK_EQ(cfg_file_state(), CFG_F_BIG);
}

/* #103 (2026-12-23): WEATHER.BIN was only read, never written. Written
 * whole, then read back as the page does when it opens again; a page
 * closed before the remote task's turn writes nothing; no card: failed */
static void test_write(void)
{
    static char rec[3164], back[3165];
    size_t used = host_heap_used;
    uint32_t dir, cluster, size;

    for (unsigned i = 0; i < sizeof rec; i++)
        rec[i] = (char)(i * 7 + 1);
    cfg_file_write(SDF_WEATHER, rec, (int)sizeof rec);
    CHECK_EQ(cfg_file_state(), CFG_F_BUSY);
    for (int i = 0; i < 10 && cfg_file_state() == CFG_F_BUSY; i++)
        cfg_file_poll();
    CHECK_EQ(cfg_file_state(), CFG_F_SAVED);
    CHECK_EQ(host_heap_used, used);
    cfg_file_read(SDF_WEATHER, back, sizeof back);
    for (int i = 0; i < 10 && cfg_file_state() == CFG_F_BUSY; i++)
        cfg_file_poll();
    CHECK_EQ(cfg_file_state(), CFG_F_READ);
    CHECK_EQ(cfg_file_len(), (int)sizeof rec);
    CHECK(!memcmp(back, rec, sizeof rec));
    /* written again (a later answer): replaced, not added to */
    rec[0] = 'Z';
    cfg_file_write(SDF_WEATHER, rec, 100);
    cfg_file_poll();
    CHECK_EQ(cfg_file_state(), CFG_F_SAVED);
    CHECK_EQ(sdp_file_dir(SDF_WEATHER, &dir), 0);
    CHECK_EQ(fat_find_in(dir, sdp_file_name(SDF_WEATHER), 0, &cluster, &size), 0);
    CHECK_EQ(size, 100);
    /* the page closed first: nothing written */
    cfg_file_write(SDF_WEATHER, rec, (int)sizeof rec);
    cfg_file_cancel();
    cfg_file_poll();
    CHECK_EQ(fat_find_in(dir, sdp_file_name(SDF_WEATHER), 0, &cluster, &size), 0);
    CHECK_EQ(size, 100);
    CHECK_EQ(host_heap_used, used);
    /* no buffer: refused at once */
    cfg_file_write(SDF_WEATHER, 0, 10);
    CHECK_EQ(cfg_file_state(), CFG_F_FAILED);
    /* no card */
    ic705_dir = 0;
    cfg_file_write(SDF_WEATHER, rec, 10);
    cfg_file_poll();
    CHECK_EQ(cfg_file_state(), CFG_F_NOCARD);
}

int main(void)
{
    test_card();
    test_cancel();
    test_write();
    return check_done("cfg_file");
}
