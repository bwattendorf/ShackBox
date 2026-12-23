/* DVDIR.BIN for DV GW SETUP's LIST: see dvdir_card.h */
#define LOG_TAG "hotspot"
#include "FreeRTOS.h"
#include "task.h"
#include "heap_room.h"
#include "fat.h"
#include "lib.h"
#include "log.h"
#include "remote.h"
#include "sd_paths.h"
#include "dvdir_card.h"

static volatile int want;               /* gui task: the page is open */
static volatile int state = DVC_IDLE;   /* remote task's */
static uint8_t *buf;                    /* heap, DVC_READY only */
static uint32_t len;
static int why;

#define BARRIER() __asm__ volatile("" ::: "memory")

void dvdir_card_want(int on)
{
    BARRIER();
    want = on == 1;
}

int dvdir_card_state(const uint8_t **data, uint32_t *n, int *w)
{
    int s = want ? state : DVC_IDLE;

    BARRIER();
    if (s == DVC_IDLE && want)
        s = DVC_LOADING;
    if (data)
        *data = s == DVC_READY ? buf : 0;
    if (n)
        *n = s == DVC_READY ? len : 0;
    if (w)
        *w = s == DVC_FAILED ? why : DVW_NOFILE;
    return s;
}

static void load(void)
{
    uint32_t dir, cluster, size, room;
    uint8_t *t;

    if (!ic705_dir)
        card_open();                    /* as hs_card.c: open the card if it is not */
    if (!ic705_dir || sdp_file_dir(SDF_DVDIR, &dir) || fat_find_in(dir, DVDIR_FILE, 0, &cluster, &size)) {
        why = DVW_NOFILE;
        state = DVC_FAILED;
        return;
    }
    if (size > DVDIR_CARD_MAX) {
        why = DVW_BIG;
        LOGW("%s: %lu bytes, past %lu: not read", DVDIR_FILE, (unsigned long)size, (unsigned long)DVDIR_CARD_MAX);
        state = DVC_FAILED;
        return;
    }
    room = (size + 511) / 512 * 512;    /* whole sectors are read */
    if (!size || !heap_room(room) || !(t = pvPortMalloc(room))) {
        why = size ? DVW_HEAP : DVW_EMPTY;
        state = DVC_FAILED;
        return;
    }
    if (fat_load(cluster, size, t, room)) {
        vPortFree(t);
        why = DVW_READ;
        LOGW("%s: not read", DVDIR_FILE);
        state = DVC_FAILED;
        return;
    }
    buf = t;
    len = size;
    LOGI("%s: %lu bytes read", DVDIR_FILE, (unsigned long)size);
    BARRIER();
    state = DVC_READY;
}

void dvdir_card_poll(void)
{
    if (!want) {
        if (state != DVC_IDLE) {        /* the page closed: give the memory back */
            BARRIER();
            state = DVC_IDLE;
            if (buf)
                vPortFree(buf);
            buf = 0;
            len = 0;
        }
        return;
    }
    if (state == DVC_IDLE) {
        state = DVC_LOADING;
        load();
    }
}
