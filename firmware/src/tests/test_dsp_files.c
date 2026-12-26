/* app/dsp_files.c with fat.c on a FAT16 card image in RAM: FPGA.BIN and
 * our FPGATEST.BIN share one buffer, so which one the dsp task is given */
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include "host.h"
#include "FreeRTOS.h"
#include "../fs/fat.c"

void vTaskDelay(TickType_t t);          /* below: the host's FreeRTOS.h has none */

#include "../app/dsp_files.c"

void vTaskDelay(TickType_t t)
{
    host_rtos_ticks += t;
}

int card_open(void)
{
    return ic705_dir ? 0 : -1;
}

static uint8_t image[16 << 20];         /* mkfs.vfat writes it, 16 MB */
static uint8_t zeros[64 * 512] __attribute__((aligned(4)));
static uint8_t stock[3000], ours_img[2000], dsp_prog[1000];

static void make_card(void)
{
    uint32_t cluster, size;
    FILE *fp;

    if (system("rm -f dspf.img; mkfs.vfat -C -F 16 dspf.img 16384 >/dev/null") ||
        !(fp = fopen("dspf.img", "rb"))) {
        CHECK(!"mkfs.vfat made an image");
        exit(1);
    }
    CHECK_EQ(fread(image, 1, sizeof image, fp), sizeof image);
    fclose(fp);
    host_card(image, sizeof image);
    CHECK_EQ(fat_mount(), 0);

    /* \IC-705: a cluster of zeros made a directory (fat.c makes none) */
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

static void put(const char *name, const uint8_t *data, uint32_t n)
{
    CHECK_EQ(fat_write(ic705_dir, name, data, n, 0x5B87, 0), 0);
}

static int holds(const struct dsp_image *img, const uint8_t *want, uint32_t n)
{
    return img && img->size == n && !memcmp(img->data, want, n);
}

int main(void)
{
    const struct dsp_image *f, *p;

    for (uint32_t i = 0; i < sizeof stock; i++)
        stock[i] = (uint8_t)(i * 7 + 1);
    for (uint32_t i = 0; i < sizeof ours_img; i++)
        ours_img[i] = (uint8_t)(i * 13 + 5);
    for (uint32_t i = 0; i < sizeof dsp_prog; i++)
        dsp_prog[i] = (uint8_t)(i * 3);
    make_card();

    /* FPGA.BIN and DSPPROG.BIN: stock's FPGA image, no ours */
    put("FPGA.BIN", stock, sizeof stock);
    put("DSPPROG.BIN", dsp_prog, sizeof dsp_prog);
    dsp_files_load(0);
    dsp_files_wait(0, &f, &p);
    CHECK(holds(f, stock, sizeof stock));
    CHECK(holds(p, dsp_prog, sizeof dsp_prog));
    CHECK(!dsp_files_ours());
    CHECK(!dsp_files_ours_present());
    CHECK_EQ(dsp_files_ours_release(), -1);     /* not looked at: not known */
    /* ours asked for (SET > Function > FPGA), no FPGATEST.BIN: stock's */
    done = 0;
    dsp_files_load(1);
    dsp_files_wait(0, &f, &p);
    CHECK(holds(f, stock, sizeof stock));
    CHECK(!dsp_files_ours());
    CHECK(!dsp_files_ours_present());

    /* FPGATEST.BIN put on the card after the start (the console's "put",
     * 2026-12-19 int16.3: SET > Function > FPGA said "FPGATEST.BIN is not
     * on the card" until a restart): seen once the menu asks for a look
     * (dsp_files_look) and the remote task has looked (dsp_files_poll) */
    {
        unsigned n = dsp_files_looked(), ask;

        put("FPGATEST.BIN", ours_img, sizeof ours_img);
        CHECK(!dsp_files_ours_present());       /* as read at the start */
        dsp_files_poll();
        CHECK_EQ(dsp_files_looked(), n);        /* nobody asked: no look */
        ask = dsp_files_look();
        CHECK(ask != n);
        CHECK_EQ(dsp_files_looked(), n);        /* asked, not looked yet */
        CHECK(!dsp_files_ours_present());
        dsp_files_poll();
        CHECK_EQ(dsp_files_looked(), ask);
        CHECK(dsp_files_ours_present());
        CHECK_EQ(dsp_files_ours_release(), 0);  /* another design than the release's */
        CHECK(!dsp_files_ours());               /* seen only: not read, not started */
        dsp_files_wait(0, &f, &p);
        CHECK(holds(f, stock, sizeof stock));   /* the start's files as they were */
        dsp_files_poll();
        CHECK_EQ(dsp_files_looked(), ask);      /* one look an ask */
    }

    /* FPGATEST.BIN too, the setting Stock: not read, FPGA.BIN is; only
     * seen there */
    put("FPGATEST.BIN", ours_img, sizeof ours_img);
    done = 0;
    dsp_files_load(0);
    dsp_files_wait(0, &f, &p);
    CHECK(holds(f, stock, sizeof stock));
    CHECK(!dsp_files_ours());
    CHECK(dsp_files_ours_present());
    CHECK(holds(p, dsp_prog, sizeof dsp_prog));

    /* the setting Open705 (test): ours, in the one buffer; no FPGA.BIN
     * image then (stock's from the flash), never ours given as FPGA.BIN */
    done = 0;
    dsp_files_load(1);
    dsp_files_wait(0, &f, &p);
    CHECK(holds(dsp_files_ours(), ours_img, sizeof ours_img));
    CHECK(dsp_files_ours_present());
    CHECK(!f);
    CHECK(holds(p, dsp_prog, sizeof dsp_prog));

    /* "fpga try NAME" reads into the same buffer: no longer ours */
    CHECK(holds(dsp_files_fpga("FPGA.BIN"), stock, sizeof stock));
    CHECK(!dsp_files_ours());
    dsp_files_wait(0, &f, &p);
    CHECK(holds(f, stock, sizeof stock));

    /* the release's design by its hash, read in pieces off the card: its
     * size with other bytes is not it; the file itself, where the
     * environment has it (SBX_FPGATEST_BIN) */
    {
        static uint8_t img[TXG_RELEASE_FPGA_SIZE + 1];
        const char *path = getenv("SBX_FPGATEST_BIN");
        FILE *fp = path ? fopen(path, "rb") : 0;

        put("FPGATEST.BIN", img, TXG_RELEASE_FPGA_SIZE);
        dsp_files_look();
        dsp_files_poll();
        CHECK_EQ(dsp_files_ours_release(), 0);
        if (fp) {
            CHECK_EQ(fread(img, 1, sizeof img, fp), TXG_RELEASE_FPGA_SIZE);
            fclose(fp);
            put("FPGATEST.BIN", img, TXG_RELEASE_FPGA_SIZE);
            dsp_files_look();
            dsp_files_poll();
            CHECK_EQ(dsp_files_ours_release(), 1);
            CHECK(holds(f, stock, sizeof stock));       /* the buffer in use left alone */
        }
    }
    return check_done("test_dsp_files");
}
