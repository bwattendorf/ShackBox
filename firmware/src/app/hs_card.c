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
#include "nt_core.h"
#include "refl_list.h"

enum { HCF_NONE, HCF_READING, HCF_DONE };

static volatile int state = HCF_NONE;
static char *stations;                  /* heap; 0 none */
static struct hs_cache *cache;          /* heap; 0 none */
static char *refl;                      /* REFLECT.CSV's text, heap; 0 none */
static int refl_n, refl_bad;            /* its entries and bad lines */
static int refl_big;                    /* 1: on the card but past REFL_LIST_MAX, not read */
static struct nt_pass *dmr_pass;        /* HOTSPOT.TXT's DMR_PASSWORD lines, heap; 0 none */
static int dmr_pass_n;
static struct hs_xnet *nets;            /* its NET lines, heap; 0 none */
#define HOTSPOT_TXT_MAX 2048            /* bytes: eight passwords, three networks, notes */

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

int hs_card_done(void)
{
    return state == HCF_DONE;
}

const char *hs_card_refl(int *entries, int *bad)
{
    int done = state == HCF_DONE;

    if (entries)
        *entries = done ? refl_n : 0;
    if (bad)
        *bad = done ? refl_bad : 0;
    return done ? refl : 0;
}

int hs_card_refl_big(void)
{
    return state == HCF_DONE && refl_big;
}

const char *hs_card_dmr_own(const char *host)
{
    return state == HCF_DONE && dmr_pass && host[0] ? nt_pass_for(dmr_pass, dmr_pass_n, host) : 0;
}

const char *hs_card_dmr_plain(void)
{
    return state == HCF_DONE && dmr_pass ? nt_pass_for(dmr_pass, dmr_pass_n, "") : 0;
}

const struct hs_xnet *hs_card_nets(void)
{
    return state == HCF_DONE ? nets : 0;
}

/* the NET lines of @text kept, if there is one */
static void read_nets(const char *text)
{
    int n = 0;

    if (!heap_room(HS_LINK_N * sizeof *nets) || !(nets = pvPortMalloc(HS_LINK_N * sizeof *nets)))
        return;
    n = hs_nets_read(text, (int)strlen(text), nets);
    if (!n) {
        vPortFree(nets);
        nets = 0;
        return;
    }
    for (int i = 0; i < HS_LINK_N; i++)
        if (nets[i].bad)
            LOGW("NET%d not used: %s", i + 1, hs_xnet_why(nets[i].bad));
    LOGI("%s: %d NET lines", HOTSPOT_FILE, n);
}

/* @name in \SHACKBOX\CONFIG into a new heap buffer, NUL-ended: it, or 0
 * (*@big, if given, set to 1 when it is there but past @max) */
static char *load_big(uint32_t dir, const char *name, uint32_t max, int *big)
{
    uint32_t cluster, size, room;
    char *t;

    if (big)
        *big = 0;
    if (fat_find_in(dir, name, 0, &cluster, &size))
        return 0;
    if (size > max) {
        LOGW("%s: past %lu bytes: not read", name, (unsigned long)max);
        if (big)
            *big = 1;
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

static char *load(uint32_t dir, const char *name, uint32_t max)
{
    return load_big(dir, name, max, 0);
}

void hs_card_poll(void)
{
    uint32_t dir, rdir;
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
        /* the reflector host list (refl_list.h): where sdp_move left it */
        if (!sdp_file_dir(SDF_REFL, &rdir) && (refl = load_big(rdir, REFL_FILE, REFL_LIST_MAX, &refl_big)) != 0)
            refl_count(refl, &refl_n, &refl_bad);
        LOGI("%s: %s, %d reflectors, %d bad lines skipped", REFL_FILE,
             refl ? "read" : refl_big ? "too big" : "none", refl_n,
             refl_bad);
        if ((text = load(dir, HOTSPOT_FILE, HOTSPOT_TXT_MAX)) != 0) {
            /* never logged; hs_net_configure registers the password it
               logs in with (this one or SETUP's) with log_secret within
               100 ms: not here, where a file without one would unregister
               SETUP's */
            int good = 0, bad = 0;      /* lines, counted */

            if (heap_room(NT_PASS_MAX * sizeof *dmr_pass) &&
                (dmr_pass = pvPortMalloc(NT_PASS_MAX * sizeof *dmr_pass)) != 0)
                dmr_pass_n = nt_card_pass(text, (int)strlen(text), dmr_pass, NT_PASS_MAX);
            for (int i = 0; i < dmr_pass_n; i++)
                dmr_pass[i].bad ? bad++ : good++;
            read_nets(text);

            memset(text, 0, strlen(text));
            vPortFree(text);
            LOGI("%s: %d DMR passwords%s", HOTSPOT_FILE, good, bad ? ", some not taken (too long or a control character)" : "");
        }
    }
    BARRIER();
    state = HCF_DONE;
}
