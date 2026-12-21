/* call_log.c on a FAT16 card image in RAM: the RX HISTORY written to
 * \SHACKBOX\CONFIG\CALLLOG.BIN a while after a change and read back at the
 * start, a full list (100 calls, 46 sectors) included; a damaged file
 * ignored. The file's block is lent from the heap only while it is read
 * or written: none taken between calls, refused with no room (no crash,
 * the malloc-failed hook never reached), the write then tried again a
 * while later and the start's read waited for, nothing written over the
 * card's file before it has been read. */
#include <stdio.h>
#include <stdlib.h>
#include "rtos.h"
#include "settings.h"
#include "fat.h"
#include "sd_paths.h"
#include "../app/call_log.c"

void settings_get(struct settings *s)
{
    memset(s, 0, sizeof *s);            /* dv_rx_latest 0: every call kept */
}

int dv_keep_latest(struct call_entry *l, int k, const struct call_entry *e)
{
    (void)e;
    CHECK(!"dv_keep_latest called with RX History's latest-only off");
    return k + 0 * (l != 0);
}

static uint8_t image[16 << 20];
static uint8_t got[32768];
static uint32_t config;                 /* \SHACKBOX\CONFIG */

static void make_card(void)
{
    uint32_t home;
    FILE *fp;

    if (system("rm -f calllog.img; mkfs.vfat -C -F 16 calllog.img 16384 >/dev/null") ||
        !(fp = fopen("calllog.img", "rb"))) {
        CHECK(!"mkfs.vfat made an image");
        exit(1);
    }
    CHECK_EQ(fread(image, 1, sizeof image, fp), sizeof image);
    fclose(fp);
    host_card(image, sizeof image);
    CHECK_EQ(fat_mount(), 0);
    CHECK_EQ(fat_mkdir(0, SDP_OLD_HOME, 0x5B87, 0, &ic705_dir), 0);
    CHECK_EQ(fat_mkdir(0, SDP_NEW_HOME, 0x5B87, 0, &home), 0);
    CHECK_EQ(fat_mkdir(home, SDP_D_CONFIG, 0x5B87, 0, &config), 0);
}

/* CALLLOG.BIN into got[]: its size, -1 none */
static int file_size(void)
{
    uint32_t cl, size;

    if (fat_find_in(config, CALL_LOG_FILE, 0, &cl, &size))
        return -1;
    if (size > sizeof got)
        return -2;
    CHECK_EQ(fat_load(cl, size, got, sizeof got), 0);
    return (int)size;
}

static void add(uint32_t hz)
{
    struct call_entry e;

    memset(&e, 0, sizeof e);
    e.hz = hz;
    e.mode = CALL_DSTAR;
    call_log_add(&e);
}

/* the list after a quiet while: written (the poll's lent block given back) */
static void settle(void)
{
    host_rtos_ticks += SAVE_DELAY;
    call_log_poll();
}

/* the heap filled until @left bytes are free: the block that does it */
static void *fill_to(size_t left)
{
    return pvPortMalloc(xPortGetFreeHeapSize() - left);
}

int main(void)
{
    size_t used0 = host_heap_used;
    struct call_entry e;
    int blocks0 = host_heap_blocks;

    make_card();

    /* no file yet: read at once, nothing lent and nothing kept */
    call_log_load();
    CHECK_EQ(loaded, 1);
    CHECK_EQ(call_log_count(), 0);
    CHECK_EQ(host_heap_used, used0);
    CHECK_EQ(file_size(), -1);

    /* three calls, then a quiet while: the file, the block given back */
    add(145000000);
    add(146000000);
    add(147000000);
    call_log_poll();                    /* not quiet yet: nothing */
    CHECK_EQ(file_size(), -1);
    settle();
    CHECK_EQ(file_size(), HEADER + 3 * (int)sizeof(struct call_entry));
    CHECK(!memcmp(got, "IC705LOG", 8));
    CHECK_EQ(le(got + 10, 2), 3);
    CHECK_EQ(le(got + 12, 4), crc32(got + HEADER, 3 * sizeof(struct call_entry)));
    CHECK_EQ(host_heap_used, used0);
    CHECK_EQ(host_heap_blocks, blocks0);

    /* read back at a start: the three, newest first */
    n = 0;
    loaded = 0;
    call_log_load();
    CHECK_EQ(call_log_count(), 3);
    CHECK(call_log_get(0, &e) && e.hz == 147000000);
    CHECK(call_log_get(2, &e) && e.hz == 145000000);
    CHECK_EQ(host_heap_used, used0);

    /* no room in the heap to write: nothing written, nothing taken, the
     * hook never reached; written once the room is back, a while later */
    {
        void *f = fill_to(FILE_ROOM + HEAP_MARGIN - 1);

        CHECK(f != 0);
        add(148000000);
        settle();
        CHECK_EQ(host_heap_full, 0);
        CHECK_EQ(file_size(), HEADER + 3 * (int)sizeof(struct call_entry));
        CHECK_EQ(dirty, 1);
        vPortFree(f);
        call_log_poll();                /* a refusal waits SAVE_DELAY too */
        CHECK_EQ(file_size(), HEADER + 3 * (int)sizeof(struct call_entry));
        settle();
        CHECK_EQ(file_size(), HEADER + 4 * (int)sizeof(struct call_entry));
        CHECK_EQ(dirty, 0);
        CHECK_EQ(host_heap_used, used0);
    }

    /* a full list: 100 calls, 23,216 bytes, 46 sectors: written, and read
     * back whole at the next start (fat_load reads whole sectors) */
    for (int i = 0; i < CALL_LOG_N + 5; i++)
        add(430000000 + i);
    settle();
    CHECK_EQ(file_size(), HEADER + CALL_LOG_N * (int)sizeof(struct call_entry));
    n = 0;
    loaded = 0;
    call_log_load();
    CHECK_EQ(call_log_count(), CALL_LOG_N);
    CHECK(call_log_get(0, &e) && e.hz == 430000000 + CALL_LOG_N + 4);
    CHECK(call_log_get(CALL_LOG_N - 1, &e) && e.hz == 430000005);
    CHECK_EQ(host_heap_used, used0);

    /* no room to read it at the start: not read, nothing written over the
     * card's file meanwhile (a call heard is kept for later); read a
     * while after the room is back, then the whole list written */
    {
        void *f;

        call_log_clear();
        loaded = 0;
        load_asked = 0;
        f = fill_to(FILE_ROOM + HEAP_MARGIN - 1);
        CHECK(f != 0);
        call_log_load();
        CHECK_EQ(loaded, 0);
        CHECK_EQ(call_log_count(), 0);
        CHECK_EQ(host_heap_full, 0);
        add(50000000);
        settle();
        CHECK_EQ(loaded, 0);
        CHECK_EQ(file_size(), HEADER + CALL_LOG_N * (int)sizeof(struct call_entry));
        vPortFree(f);
        settle();                       /* read now: the new call first */
        CHECK_EQ(loaded, 1);
        CHECK_EQ(call_log_count(), CALL_LOG_N);
        CHECK(call_log_get(0, &e) && e.hz == 50000000);
        CHECK(call_log_get(1, &e) && e.hz == 430000000 + CALL_LOG_N + 4);
        settle();
        CHECK_EQ(file_size(), HEADER + CALL_LOG_N * (int)sizeof(struct call_entry));
        CHECK_EQ(le(got + HEADER + 8, 4), 50000000);
        CHECK_EQ(host_heap_used, used0);
    }

    /* a damaged file: ignored, the block given back */
    {
        uint32_t cl, size;

        CHECK_EQ(fat_find_in(config, CALL_LOG_FILE, 0, &cl, &size), 0);
        got[HEADER + 3] ^= 1;
        CHECK_EQ(fat_write(config, CALL_LOG_FILE, got, size, 0x5B87, 0), 0);
        n = 0;
        loaded = 0;
        call_log_load();
        CHECK_EQ(loaded, 1);
        CHECK_EQ(call_log_count(), 0);
        CHECK_EQ(host_heap_used, used0);
    }

    /* many rounds: nothing kept */
    for (int i = 0; i < 50; i++) {
        add(7000000 + i);
        settle();
    }
    CHECK_EQ(host_heap_used, used0);
    CHECK_EQ(host_heap_blocks, blocks0);
    CHECK_EQ(host_heap_full, 0);
    return check_done("test_call_log");
}
