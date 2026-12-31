/* The DSP's files from the SD card (dsp_files.h). The remote task owns
 * the card, so it reads them, once, as soon as the card is open; the dsp
 * task waits for that before it starts the DSP. */
#define LOG_TAG "dsp"
#include "FreeRTOS.h"
#include "task.h"
#include "dsp_files.h"
#include "errors.h"
#include "fat.h"
#include "log.h"
#include "remote.h"
#include "sd_paths.h"
#include "sha256.h"
#include "tx_guard.h"

#define FPGA_FILE  SDP_FPGA
#define PROG_FILE  SDP_DSPPROG
#define OURS_FILE  SDP_FPGATEST        /* Open705's FPGA design: started with if chosen */
#define FPGA_ROOM  SDP_FPGA_MAX         /* the flash keeps 0x80000 for it */
#define PROG_ROOM  SDP_DSPPROG_MAX      /* and 0x40000 for the program */

/* read from the card before they are used, so in the RAM under the program
 * (app.ld .lowram, not cleared at start), out of the 6 MB it has. One FPGA
 * buffer for FPGA.BIN and our FPGATEST.BIN both: there is no room for a
 * second 512 KiB, in the 6 MB or under it. With FPGATEST.BIN read (SET >
 * Function > FPGA: Open705 (test), and the file on the card) FPGA.BIN is
 * not read; should ours not start, stock's FPGA comes from the
 * image flash (dsp_start with no image), as when FPGA.BIN is not there. */
static uint8_t fpga_data[FPGA_ROOM] __attribute__((section(".lowram"), aligned(4)));
static uint8_t prog_data[PROG_ROOM] __attribute__((section(".lowram"), aligned(4)));
static struct dsp_image fpga = { fpga_data, 0 }, prog = { prog_data, 0 };
static int fpga_ours;                   /* fpga holds FPGATEST.BIN, not FPGA.BIN */
static volatile int ours_there;         /* FPGATEST.BIN on the card at start, or at the last look */
static volatile int ours_release = -1;  /* it is the release's design, at the last look; -1 not looked at */
static volatile int done;               /* dsp_files_load() has run */
static volatile unsigned look_asked, looked;    /* dsp_files_look's last ask; the last looked for */

/* \IC-705\@name into @img's buffer (@room bytes); its size, 0 if none */
static void load(const char *name, struct dsp_image *img, uint32_t room)
{
    uint32_t cluster, size;
    int r;

    img->size = 0;
    if ((r = fat_find_in(ic705_dir, name, 0, &cluster, &size))) {
        if (r != E_NOFILE)
            LOGW("%s: %s", name, error_name(r));
        return;
    }
    if (size > room) {
        LOGW("%s: %lu bytes, room for %lu", name, (unsigned long)size,
                   (unsigned long)room);
        return;
    }
    if ((r = fat_load(cluster, size, (uint8_t *)img->data, room))) {
        LOGW("%s: %s", name, error_name(r));
        return;
    }
    img->size = size;
    LOGI("%s on the card, %lu bytes", name, (unsigned long)size);
}

void dsp_files_load(int want_ours)
{
    if (ic705_dir || !card_open()) {
        uint32_t cluster, size;

        ours_there = fat_find_in(ic705_dir, OURS_FILE, 0, &cluster, &size) == 0;
        if (want_ours && ours_there)    /* SET > Function > FPGA: Open705 (test) */
            load(OURS_FILE, &fpga, FPGA_ROOM);
        else
            fpga.size = 0;
        fpga_ours = fpga.size != 0;
        if (!fpga_ours)
            load(FPGA_FILE, &fpga, FPGA_ROOM);
        load(PROG_FILE, &prog, PROG_ROOM);
    }
    __asm__ volatile("" ::: "memory");  /* the files in place before the flag */
    done = 1;
}

void dsp_files_wait(uint32_t ms, const struct dsp_image **f, const struct dsp_image **p)
{
    for (uint32_t t = 0; !done && t < ms; t += 10)
        vTaskDelay(pdMS_TO_TICKS(10));
    *f = done && fpga.size && !fpga_ours ? &fpga : 0;
    *p = done && prog.size ? &prog : 0;
}

const struct dsp_image *dsp_files_ours(void)
{
    return done && fpga_ours && fpga.size ? &fpga : 0;
}

int dsp_files_ours_present(void)
{
    return done && ours_there;
}

unsigned dsp_files_look(void)
{
    return ++look_asked;                /* the gui task's alone */
}

/* FPGATEST.BIN on the card: the release's design? Read in pieces, as the
 * buffer may hold the image the radio runs on; a read error is a no */
static int card_release(uint32_t cluster, uint32_t size)
{
    static uint8_t piece[4096] __attribute__((aligned(4)));
    struct fat_reader r;
    struct sha256 h;
    uint8_t sha[32];

    if (!tx_guard_release_fpga_size(size))
        return 0;
    fat_reader_open(&r, cluster, size);
    sha256_init(&h);
    for (uint32_t at = 0; at < size; at += sizeof piece) {
        uint32_t n = size - at < sizeof piece ? size - at : sizeof piece;

        if (fat_read_at(&r, at, piece, n))
            return 0;
        sha256_add(&h, piece, n);
    }
    sha256_end(&h, sha);
    return tx_guard_is_release_fpga(size, sha);
}

int dsp_files_ours_release(void)
{
    return ours_release;
}

void dsp_files_poll(void)
{
    uint32_t cluster, size;
    unsigned want = look_asked;         /* the asks made before this look */

    if (!done || want == looked)
        return;
    if (ic705_dir || !card_open()) {
        ours_there = fat_find_in(ic705_dir, OURS_FILE, 0, &cluster, &size) == 0;
        ours_release = ours_there && card_release(cluster, size);
    }
    __asm__ volatile("" ::: "memory");  /* the answer before the count */
    looked = want;
}

unsigned dsp_files_looked(void)
{
    return looked;
}

const struct dsp_image *dsp_files_fpga(const char *name)
{
    if (!ic705_dir && card_open())
        return 0;
    fpga_ours = 0;                      /* the buffer is @name's from now on */
    load(name, &fpga, FPGA_ROOM);
    return fpga.size ? &fpga : 0;
}
