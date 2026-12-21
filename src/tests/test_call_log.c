/* call_log.c on a FAT16 card image in RAM: the RX HISTORY written to
 * \SHACKBOX\CONFIG\CALLLOG.BIN a while after a change and read back at the
 * start, a full list (100 calls, 46 sectors) included; a damaged file
 * ignored. */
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

int main(void)
{
    struct call_entry e;

    make_card();

    /* no file yet */
    call_log_load();
    CHECK_EQ(loaded, 1);
    CHECK_EQ(call_log_count(), 0);
    CHECK_EQ(file_size(), -1);

    /* three calls, then a quiet while: the file */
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

    /* read back at a start: the three, newest first */
    n = 0;
    loaded = 0;
    call_log_load();
    CHECK_EQ(call_log_count(), 3);
    CHECK(call_log_get(0, &e) && e.hz == 147000000);
    CHECK(call_log_get(2, &e) && e.hz == 145000000);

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

    /* a damaged file: ignored */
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
    }

    return check_done("test_call_log");
}
