/* memory.c: MEMORY.CSV's text both ways, and the file on a FAT16 card
 * image in RAM (as test_settings.c), in \IC-705 or (made) in
 * \SHACKBOX\CONFIG (sd_paths.h) */
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include "rtos.h"
#include "../fs/fat.c"
#include "fat_fail.h"
#include "../fs/sd_paths.c"
#include "../app/memory.c"

static uint8_t image[16 << 20];
static uint8_t zeros[64 * 512] __attribute__((aligned(4)));
static struct mem_ch got[MEM_N];

/* @needle somewhere in @hay */
static int has(const char *hay, const char *needle)
{
    for (; *hay; hay++)
        if (!strncmp(hay, needle, strlen(needle)))
            return 1;
    return 0;
}

static void make_card(void)
{
    uint32_t cluster, size;
    FILE *fp;

    if (system("rm -f mem.img; mkfs.vfat -C -F 16 mem.img 16384 >/dev/null") ||
        !(fp = fopen("mem.img", "rb"))) {
        CHECK(!"mkfs.vfat made an image");
        exit(1);
    }
    CHECK_EQ(fread(image, 1, sizeof image, fp), sizeof image);
    fclose(fp);
    host_card(image, sizeof image);
    CHECK_EQ(fat_mount(), 0);
    CHECK(v.spc * 512 <= sizeof zeros);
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

static void test_parse(void)
{
    int bad = -1;
    int n = memory_parse("# a comment\r\n"
                         "CH,FREQUENCY,MODE,NAME\r\n"
                         "1,146.520000,FM,Calling\r\n"
                         "  2 , 7.074 , usb , FT8 40m  \n"       /* spaces, case, LF only */
                         "3,145230000,fm\r\n"                      /* Hz; no name */
                         "\r\n"
                         "100,162.55,FM,NOAA\r\n"
                         "101,146.52,FM,past the end\r\n"          /* bad: CH */
                         "4,146.52,XX,no such mode\r\n"            /* bad: mode */
                         "5,abc,FM,not a number\r\n"               /* bad: frequency */
                         "6,1.2345678,FM,seven decimals\r\n"       /* bad: frequency */
                         "7,146.52,FM,a,comma\r\n"                 /* bad: a comma in the name */
                         "8,0,FM,zero\r\n"                         /* bad: no frequency */
                         "9,146.52,FM,a name much longer than sixteen", got, &bad);

    CHECK_EQ(n, 5);
    CHECK_EQ(bad, 6);
    CHECK_EQ(got[0].hz, 146520000u);
    CHECK_EQ(got[0].mode, RADIO_FM);
    CHECK(host_same(got[0].name, "Calling"));
    CHECK_EQ(got[1].hz, 7074000u);
    CHECK_EQ(got[1].mode, RADIO_USB);
    CHECK(host_same(got[1].name, "FT8 40m"));
    CHECK_EQ(got[2].hz, 145230000u);
    CHECK(host_same(got[2].name, ""));
    CHECK_EQ(got[99].hz, 162550000u);
    CHECK_EQ(got[3].hz, 0u);
    CHECK_EQ(got[6].hz, 0u);
    CHECK_EQ(got[8].hz, 146520000u);
    CHECK(host_same(got[8].name, "a name much long"));      /* MEM_NAME characters */

    /* nothing at all; a file of comments */
    CHECK_EQ(memory_parse("", got, &bad), 0);
    CHECK_EQ(bad, 0);
    CHECK_EQ(memory_parse("# only\r\n# comments\r\n", got, 0), 0);
    /* a channel given twice: the last line wins, counted once */
    CHECK_EQ(memory_parse("1,146.52,FM,a\r\n1,147.0,FM,b\r\n", got, 0), 1);
    CHECK_EQ(got[0].hz, 147000000u);
}

/* the fields on their own, for other files (mpad.c) */
static void test_fields(void)
{
    uint32_t hz = 0;

    CHECK_EQ(memory_parse_hz("7.074", &hz), 1);
    CHECK_EQ(hz, 7074000u);
    CHECK_EQ(memory_parse_hz("145230000", &hz), 1);
    CHECK_EQ(hz, 145230000u);
    CHECK_EQ(memory_parse_hz("1.2345678", &hz), 0);
    CHECK_EQ(memory_parse_hz("", &hz), 0);
    CHECK_EQ(memory_parse_mode("cw-r"), RADIO_CWR);
    CHECK_EQ(memory_parse_mode("rtty-r"), RADIO_RTTYR);     /* saved and recalled by name */
    CHECK_STR(memory_mode_name(RADIO_RTTYR), "RTTY-R");
    CHECK_EQ(memory_parse_mode("NXDN-N"), RADIO_NXDN48);
    CHECK_EQ(memory_parse_mode("XX"), -1);
}

/* format, then parse: the same channels */
static void test_round_trip(void)
{
    static struct mem_ch a[MEM_N];
    static char t[MEM_N * 80 + 512];
    int n;

    memset(a, 0, sizeof a);
    a[0] = (struct mem_ch){ 146520000, RADIO_FM, "Calling" };
    a[41] = (struct mem_ch){ 3573000, RADIO_USB, "" };
    a[99] = (struct mem_ch){ 1000000000, RADIO_AM, "edge" };
    n = memory_format(t, sizeof t, a);
    CHECK(n > 0);
    CHECK(has(t, "1,146.520000,FM,Calling\r\n"));
    CHECK(has(t, "42,3.573000,USB,\r\n"));
    CHECK_EQ(memory_parse(t, got, 0), 3);
    CHECK(!memcmp(a, got, sizeof a));
    /* every channel full, the longest names: still fits the file's buffer */
    for (int i = 0; i < MEM_N; i++) {
        a[i] = (struct mem_ch){ 470000000 + (uint32_t)i, RADIO_NXDN48, "" };
        memset(a[i].name, 'W', MEM_NAME);
    }
    {
        static struct file_job j;

        CHECK(memory_format(j.text, TEXT_MAX, a) > 0);
    }
    /* too small a buffer: -1, not a cut file */
    CHECK_EQ(memory_format(t, 300, a), -1);
}

/* a change goes to the card SAVE_DELAY after it, and comes back at a start */
static void test_card(void)
{
    struct mem_ch c = { 162550000, RADIO_FM, "NOAA" }, out;
    uint32_t cluster, size;

    make_card();
    memset(chans, 0, sizeof chans);
    card_read = unsaved = 0;
    memory_load();                      /* no file yet */
    CHECK_EQ(fat_find_in(ic705_dir, MEM_FILE, 0, &cluster, &size), E_NOFILE);
    memory_put(4, &c);
    CHECK_EQ(memory_get(4, &out), 1);
    CHECK_EQ(memory_get(5, &out), 0);
    memory_poll();                      /* too soon */
    CHECK(fat_find_in(ic705_dir, MEM_FILE, 0, &cluster, &size) != 0);
    host_rtos_ticks += SAVE_DELAY;
    memory_poll();
    CHECK_EQ(fat_find_in(ic705_dir, MEM_FILE, 0, &cluster, &size), 0);

    memset(chans, 0, sizeof chans);       /* as after a restart */
    card_read = 0;
    memory_load();
    CHECK_EQ(memory_get(4, &out), 1);
    CHECK_EQ(out.hz, 162550000u);
    CHECK(host_same(out.name, "NOAA"));

    memory_put(4, 0);                   /* emptied: gone from the file too */
    host_rtos_ticks += SAVE_DELAY;
    memory_poll();
    memset(chans, 0, sizeof chans);
    memory_load();
    CHECK_EQ(memory_get(4, &out), 0);

    /* a card error as the old file's clusters are given back: the file
     * is written, so not "again in a while" (and again, and again) */
    memory_put(6, &c);
    CHECK(fail_freeing(ic705_dir, MEM_FILE));
    host_text_clear();
    host_rtos_ticks += SAVE_DELAY;
    memory_poll();
    CHECK(host_card_failed());
    CHECK(host_text_has("old space not freed; run a disk check"));
    CHECK(!host_text_has(MEM_FILE));
    CHECK_EQ(unsaved, 0);
    memset(chans, 0, sizeof chans);
    memory_load();
    CHECK_EQ(memory_get(6, &out), 1);
    CHECK_EQ(out.hz, 162550000u);
    host_card_fail_after(0, 0);

    /* the file's text and channels from the heap only while read or
     * written; no room: not written now, still unsaved, written later */
    CHECK_EQ(host_heap_used, 0);
    memory_put(7, &c);
    host_heap_largest = sizeof(struct file_job) - 1;
    host_rtos_ticks += SAVE_DELAY;
    memory_poll();
    CHECK_EQ(unsaved, 1);
    CHECK_EQ(host_heap_full, 0);
    memset(chans, 0, sizeof chans);
    memory_load();                      /* no room to read: nothing changed */
    CHECK_EQ(memory_get(6, &out), 0);
    host_heap_largest = (size_t)-1;
    memory_put(7, &c);
    host_rtos_ticks += SAVE_DELAY;
    memory_poll();
    CHECK_EQ(unsaved, 0);
    memset(chans, 0, sizeof chans);
    memory_load();
    CHECK_EQ(memory_get(7, &out), 1);
    CHECK_EQ(memory_get(6, &out), 0);   /* (emptied by the memset before the write) */
    CHECK_EQ(host_heap_used, 0);
}

/* with \SHACKBOX\CONFIG on the card: written and read there; one left
 * in \IC-705 (not moved: the card was full) used there until it is */
static void test_card_config(void)
{
    struct mem_ch c = { 145500000, RADIO_FM, "CALL" }, out;
    uint32_t cluster, size, home, cfg;

    make_card();
    memset(chans, 0, sizeof chans);
    card_read = unsaved = 0;
    CHECK_EQ(fat_mkdir(0, SDP_NEW_HOME, 0x5B87, 0, &home), 0);
    CHECK_EQ(fat_mkdir(home, SDP_D_CONFIG, 0x5B87, 0, &cfg), 0);
    memory_load();
    memory_put(2, &c);
    host_rtos_ticks += SAVE_DELAY;
    memory_poll();
    CHECK_EQ(fat_find_in(cfg, MEM_FILE, 0, &cluster, &size), 0);
    CHECK_EQ(fat_find_in(ic705_dir, MEM_FILE, 0, &cluster, &size), E_NOFILE);
    memset(chans, 0, sizeof chans);
    card_read = 0;
    memory_load();
    CHECK_EQ(memory_get(2, &out), 1);
    CHECK_EQ(out.hz, 145500000u);

    /* only \IC-705's: read and written there */
    CHECK_EQ(fat_rename(cfg, MEM_FILE, "X.CSV"), 0);
    CHECK_EQ(fat_find_in(cfg, "X.CSV", 0, &cluster, &size), 0);
    {
        static uint8_t copy[4096] __attribute__((aligned(4)));

        CHECK(size < sizeof copy);
        CHECK_EQ(fat_load(cluster, size, copy, sizeof copy), 0);
        CHECK_EQ(fat_write(ic705_dir, MEM_FILE, copy, size, 0x5B87, 0), 0);
    }
    memset(chans, 0, sizeof chans);
    card_read = 0;
    memory_load();
    CHECK_EQ(memory_get(2, &out), 1);
    memory_put(3, &c);
    host_rtos_ticks += SAVE_DELAY;
    memory_poll();
    CHECK_EQ(fat_find_in(cfg, MEM_FILE, 0, &cluster, &size), E_NOFILE);
    memset(chans, 0, sizeof chans);
    memory_load();
    CHECK_EQ(memory_get(3, &out), 1);
}

int main(void)
{
    test_parse();
    test_fields();
    test_round_trip();
    test_card();
    test_card_config();
    return check_done("test_memory");
}
