/* The hotspot map's card files: see hs_card.h */
#define LOG_TAG "hotspot"
#include "FreeRTOS.h"
#include "task.h"
#include "heap_room.h"
#include "fat.h"
#include "lib.h"
#include "log.h"
#include "remote.h"
#include "sd_paths.h"
#include "hs_card.h"

enum { HCF_NONE, HCF_READING, HCF_DONE };

static volatile int state = HCF_NONE;
static char *stations;                  /* heap; 0 none */
static struct hs_cache *cache;          /* heap; 0 none */

#define BARRIER() __asm__ volatile("" ::: "memory")

void hs_card_request(void)
{
    if (state == HCF_NONE) {
        BARRIER();
        state = HCF_READING;
    }
}

const char *hs_card_stations(void)
{
    return state == HCF_DONE ? stations : 0;
}

const struct hs_cache *hs_card_cache(void)
{
    return state == HCF_DONE ? cache : 0;
}

/* @name in \SHACKBOX\CONFIG into a new heap buffer, NUL-ended: it, or 0 */
static char *load(uint32_t dir, const char *name, uint32_t max)
{
    uint32_t cluster, size, room;
    char *t;

    if (fat_find_in(dir, name, 0, &cluster, &size))
        return 0;
    if (size > max) {
        LOGW("%s: past %lu bytes: not read", name, (unsigned long)max);
        return 0;
    }
    room = (size + 511) / 512 * 512;    /* whole sectors are read */
    if (!heap_room(room + 1) || !(t = pvPortMalloc(room + 1)))
        return 0;
    if (size && fat_load(cluster, size, (uint8_t *)t, room)) {
        vPortFree(t);
        LOGW("%s: not read", name);
        return 0;
    }
    t[size] = 0;
    return t;
}

void hs_card_poll(void)
{
    uint32_t dir;
    char *text;

    if (state != HCF_READING)
        return;
    if ((ic705_dir || !card_open()) && ic705_dir && !sdp_new_dir(SDP_CONFIG, &dir)) {
        stations = load(dir, STATIONS_FILE, HS_CARD_MAX);
        if ((text = load(dir, LOOKUP_FILE, HSC_TEXT)) != 0) {
            if (heap_room(sizeof *cache) && (cache = pvPortMalloc(sizeof *cache)) != 0)
                hs_cache_read(cache, text);
            vPortFree(text);
        }
        LOGI("map: %s %s, %s %d calls", STATIONS_FILE, stations ? "read" : "none", LOOKUP_FILE,
             cache ? cache->n : 0);
    }
    BARRIER();
    state = HCF_DONE;
}
