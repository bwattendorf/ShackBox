/* DVDIR.BIN for DV GW SETUP's LIST (app/dvdir_card.c), from a FAT16 card
 * image in RAM: no file, read whole, given back at close; and #107
 * (2026-12-23 review): the LIST closed and opened again before the remote
 * task's turn must not be handed the last opening's buffer, which that
 * turn frees. Made-up file contents only. */
#include <stdio.h>
#include <stdlib.h>
#include "rtos.h"
#include "../fs/fat.c"
#include "../fs/sd_paths.c"
#include "../app/dvdir_card.c"

static uint8_t image[16 << 20];
static uint8_t zeros[64 * 512] __attribute__((aligned(4)));
static uint8_t text[8192] __attribute__((aligned(4)));

int card_open(void)
{
    return 1;
}

static void make_card(void)
{
    uint32_t cluster, size;
    FILE *fp;

    if (system("rm -f dvdir_card.img; mkfs.vfat -C -F 16 dvdir_card.img 16384 >/dev/null") ||
        !(fp = fopen("dvdir_card.img", "rb"))) {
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

static int polled(void)
{
    for (int i = 0; i < 5; i++)
        dvdir_card_poll();
    return dvdir_card_state(0, 0, 0);
}

int main(void)
{
    const uint8_t *d, *first;
    uint32_t n, dir;
    size_t heap0 = host_heap_used;
    int why;

    make_card();
    dvdir_card_want(1);
    CHECK_EQ(dvdir_card_state(&d, &n, &why), DVC_LOADING);
    CHECK_EQ(polled(), DVC_FAILED);
    dvdir_card_state(&d, &n, &why);
    CHECK_EQ(why, DVW_NOFILE);
    dvdir_card_want(0);
    dvdir_card_poll();
    CHECK_EQ(host_heap_used, heap0);

    for (unsigned i = 0; i < 3000; i++)
        text[i] = (uint8_t)(i * 13 + 5);
    CHECK_EQ(sdp_file_dir(SDF_DVDIR, &dir), 0);
    CHECK_EQ(fat_done(fat_write(dir, DVDIR_FILE, text, 3000, 0x5B87, 0)), 0);
    dvdir_card_want(1);
    CHECK_EQ(polled(), DVC_READY);
    CHECK_EQ(dvdir_card_state(&d, &n, &why), DVC_READY);
    CHECK_EQ(n, 3000);
    CHECK(d && !memcmp(d, text, 3000));
    first = d;

    /* closed and opened again before the remote task's turn: the last
       opening's buffer (freed at that turn) is never handed back */
    dvdir_card_want(0);
    dvdir_card_want(1);
    CHECK(dvdir_card_state(&d, &n, &why) != DVC_READY);
    CHECK(d == 0 && n == 0);
    CHECK_EQ(polled(), DVC_READY);      /* then read again, for this opening */
    CHECK_EQ(dvdir_card_state(&d, &n, &why), DVC_READY);
    CHECK_EQ(n, 3000);
    CHECK(d && !memcmp(d, text, 3000));
    CHECK(host_heap_used - heap0 <= 3072 + 64);     /* one buffer, not two */
    (void)first;
    /* the same while the remote task is mid-way: a turn that saw the
       close, then the reopen before it gave the buffer back */
    dvdir_card_want(0);
    dvdir_card_want(1);
    dvdir_card_poll();                  /* frees the last one, loads anew */
    CHECK_EQ(dvdir_card_state(&d, &n, &why), DVC_READY);
    CHECK(d && !memcmp(d, text, 3000));

    dvdir_card_want(0);
    dvdir_card_poll();
    CHECK_EQ(dvdir_card_state(&d, &n, &why), DVC_IDLE);
    CHECK_EQ(host_heap_used, heap0);
    return check_done("dvdir_card");
}
