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
#include "errors.h"
#include "hs_card.h"
#include "nt_core.h"
#include "refl_list.h"

/* a password to be written (hs_card_pass_put) */
static struct {
    char host[sizeof ((struct nt_pass *)0)->host], pass[sizeof ((struct nt_pass *)0)->pass];
    volatile int state;
} put;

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

const char *hs_card_dmr_host(const char *word)
{
    for (int i = 0; state == HCF_DONE && dmr_pass && i < dmr_pass_n; i++)
        for (const char *t = dmr_pass[i].host; *t; t++)
            if (!strncmp(t, word, strlen(word)))
                return dmr_pass[i].host;
    return 0;
}

int hs_card_pass_put(const char *host, const char *pass)
{
    if (put.state == HCP_BUSY || !host[0] || strlen(host) >= sizeof put.host || strlen(pass) >= sizeof put.pass)
        return -1;
    memcpy(put.host, host, strlen(host) + 1);
    memcpy(put.pass, pass, strlen(pass) + 1);
    BARRIER();
    put.state = HCP_BUSY;
    return 0;
}

int hs_card_pass_state(void)
{
    return put.state;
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

#define PUT_DATE 0x5B87                 /* 2025-12-07: no clock here (as cfg_file.c) */

/* HOTSPOT.TXT read, put.host's line changed, written: 0, or -1 with the
 * file as it was. The new list takes the place of the old one, which the
 * hotspot's task may be reading this moment: kept until the next save. */
static int put_pass(void)
{
    static struct nt_pass *old;
    struct nt_pass *fresh = 0, *was;
    char *in = 0, *out = 0;
    const char *got;
    uint32_t dir, cluster, size;
    int n = 0, len = -1, k = 0, r = -1;

    if ((!ic705_dir && card_open()) || !ic705_dir || sdp_new_dir(SDP_CONFIG, &dir))
        return -1;
    r = fat_find_in(dir, HOTSPOT_FILE, 0, &cluster, &size);
    if (r && r != E_NOFILE)
        return -1;
    if (!r) {                           /* there: read whole, or left alone */
        if (!(in = load(dir, HOTSPOT_FILE, HOTSPOT_TXT_MAX)))
            return -1;
        n = (int)size;
    }
    r = -1;
    if (heap_room(HOTSPOT_TXT_MAX + 4) && (out = pvPortMalloc(HOTSPOT_TXT_MAX + 4)) != 0 &&
        heap_room(NT_PASS_MAX * sizeof *fresh) && (fresh = pvPortMalloc(NT_PASS_MAX * sizeof *fresh)) != 0)
        len = nt_card_pass_put(in ? in : "", n, put.host, put.pass, out, HOTSPOT_TXT_MAX + 1);
    if (len >= 0) {
        k = nt_card_pass(out, len, fresh, NT_PASS_MAX);
        got = nt_pass_for(fresh, k, put.host);
        /* (past NT_PASS_MAX servers it would never be read: not written) */
        if (got && !strcmp(got, put.pass))
            r = fat_done(fat_write(dir, HOTSPOT_FILE, (const uint8_t *)out, (uint32_t)len, PUT_DATE, 0));
    }
    if (in) {
        memset(in, 0, (unsigned)n);
        vPortFree(in);
    }
    if (out) {
        memset(out, 0, HOTSPOT_TXT_MAX + 4);
        vPortFree(out);
    }
    if (r) {
        if (fresh) {
            memset(fresh, 0, NT_PASS_MAX * sizeof *fresh);
            vPortFree(fresh);
        }
        return -1;
    }
    was = dmr_pass;
    taskENTER_CRITICAL();
    dmr_pass_n = 0;
    BARRIER();
    dmr_pass = fresh;
    dmr_pass_n = k;
    taskEXIT_CRITICAL();
    if (old) {
        memset(old, 0, NT_PASS_MAX * sizeof *old);
        vPortFree(old);
    }
    old = was;
    return 0;
}

void hs_card_poll(void)
{
    uint32_t dir, rdir;
    char *text;

    if (put.state == HCP_BUSY && state != HCF_READING) {
        int r;

        if (state == HCF_NONE) {        /* the card's first read before it */
            state = HCF_READING;
        } else {
            r = put_pass();
            memset(put.pass, 0, sizeof put.pass);
            LOGI("%s: a DMR password %s", HOTSPOT_FILE, r ? "not saved" : "saved");
            BARRIER();
            put.state = r ? HCP_FAILED : HCP_SAVED;
            return;
        }
    }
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
