/* The NETS app's card side: see nets_card.h. */
#undef LOG_TAG
#define LOG_TAG "nets"
#include "nets_card.h"
#include "FreeRTOS.h"
#include "task.h"
#include "fat.h"
#include "gps.h"
#include "handover.h"
#include "lib.h"
#include "log.h"
#include "nets_clock.h"
#include "sd_paths.h"
#include "shackbox_netfinder.h"
#include "timeset.h"
#include "tz.h"
#include "tz_clock.h"

#define BARRIER() __asm__ volatile("" ::: "memory")
#define CHUNK 4096                      /* a read step (a multiple of 512) */

/* the library's list memory, lent for the whole run (about 10 kB) */
static uint8_t work[12 * 1024] __attribute__((aligned(8)));
static void *wk;                        /* the handle once made and loaded */
static volatile int loaded;
static int file_err = NETS_FILE_OK;
static uint32_t n_added, n_folded, n_errors;
static struct nets_clock clk;
static uint8_t chunk[CHUNK];

void nets_card_start(void)
{
    struct handover h;

    nets_clock_start(&clk, handover_peek(HANDOVER, &h) ? h.utc : 0, 0);
}

/* read the file into the list, streaming it so no big buffer is needed */
static int read_nets(void *w)
{
    struct fat_reader rd;
    uint32_t dir, cluster, size, off = 0;

    if (sdp_file_dir(SDF_NETS, &dir))
        return NETS_FILE_NO_CARD;
    if (fat_find_in(dir, sdp_file_name(SDF_NETS), 0, &cluster, &size))
        return NETS_FILE_NO_FILE;
    sbx_net_import_begin(w);
    if (size) {
        fat_reader_open(&rd, cluster, size);
        while (off < size) {
            uint32_t n = size - off < CHUNK ? size - off : CHUNK;

            if (fat_read_at(&rd, off, chunk, n)) {
                LOGW("%s: read error", sdp_file_name(SDF_NETS));
                sbx_net_import_end(w);
                return NETS_FILE_TOO_BIG;   /* a bad read: treated as unreadable */
            }
            sbx_net_import_feed(w, chunk, n);
            off += n;
        }
    }
    sbx_net_import_end(w);
    sbx_net_import_stats(w, &n_added, &n_folded, &n_errors);
    return NETS_FILE_OK;
}

void nets_card_ready(void)
{
    void *w;

    if (loaded)
        return;
    w = 0;
    if (sbx_net_work_init(work, sizeof work) == 0)
        w = work;
    if (!w) {
        file_err = NETS_FILE_NO_MEM;
    } else {
        file_err = read_nets(w);
        wk = w;
    }
    BARRIER();
    loaded = 1;
}

int nets_card_loaded(void)
{
    int l = loaded;

    BARRIER();
    return l;
}

void *nets_card_work(void)
{
    return nets_card_loaded() ? wk : 0;
}

int nets_card_file_error(void)
{
    return file_err;
}

void nets_card_counts(uint32_t *added, uint32_t *folded, uint32_t *errors)
{
    *added = n_added;
    *folded = n_folded;
    *errors = n_errors;
}

static uint32_t now_ms(void)
{
    return (uint32_t)(xTaskGetTickCount() * portTICK_PERIOD_MS);
}

uint32_t nets_card_now_utc(void)
{
    uint32_t ms = now_ms();
    uint32_t utc, gps_unix = timeset_unix(&gps, ms);

    nets_clock_now(&clk, gps_unix, ms, &utc);
    return utc;
}

int nets_card_offset_min(void)
{
    return tz_clock_offset_q() * 15;
}

void nets_card_apply_zone(void)
{
    if (wk)
        sbx_net_set_radio_zone(wk, nets_card_offset_min(), TZ_NONE);
}
