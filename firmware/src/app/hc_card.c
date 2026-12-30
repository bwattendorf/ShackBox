/* The card's part of the HamClock web page: see hc_card.h */
#define LOG_TAG "hamclock"
#include "FreeRTOS.h"
#include "task.h"
#include "heap_room.h"
#include "fat.h"
#include "lib.h"
#include "log.h"
#include "remote.h"
#include "sd_paths.h"
#include "world_map.h"
#include "shackbox_hamclock.h"
#include "hc_card.h"
#include "hc_feed.h"

#define KIND_WX     0                   /* not one of SBX_HC_*: the WEATHER page's record */
#define MAP_RETRY_S 30                  /* a map not had: asked again after this */

/* WORLD.MAP: the remote task makes and frees map[]; the Wi-Fi task holds it */
static uint8_t *map;
static uint32_t map_len;
static volatile int map_state = HC_MAP_NONE, map_holds;
static volatile uint32_t map_used_at, map_failed_at;

/* the solar files: the remote task's but for reload */
static const struct {
    const char *name;
    int kind;
} files[HC_SOLAR_FILES] = {
    { SDP_HC_KP, SBX_HC_KP_JSON },
    { SDP_HC_F107, SBX_HC_F107_JSON },
    { SDP_HC_XRAY, SBX_HC_XRAY_JSON },
    { SDP_HC_DSOLAR, SBX_HC_DAILY_SOLAR },
    { SDP_HC_DGEOMAG, SBX_HC_DAILY_GEOMAG },
    { WEATHER_FILE, KIND_WX },
};
static struct {
    uint32_t cluster, size;             /* as last read; 0 0 not read */
} seen[HC_SOLAR_FILES];
static volatile int reload = 1;         /* look at the first turn */
static uint32_t looked_at;
static int solar_reads;

/* ------------------------------------------------------------ the Wi-Fi task */

int hc_map_want(uint32_t now_s, const uint8_t **data, uint32_t *len)
{
    int r;

    taskENTER_CRITICAL();
    map_used_at = now_s;
    if (map_state == HC_MAP_OK && map) {
        map_holds++;
        *data = map;
        *len = map_len;
    } else if (map_state == HC_MAP_NONE ||
               (map_state != HC_MAP_READING && now_s - map_failed_at >= MAP_RETRY_S)) {
        map_state = HC_MAP_READING;
    }
    r = map_state;
    taskEXIT_CRITICAL();
    return r;
}

void hc_map_drop(void)
{
    taskENTER_CRITICAL();
    if (map_holds > 0)
        map_holds--;
    taskEXIT_CRITICAL();
}

/* ------------------------------------------------------------ any task */

void hc_solar_reload(void)
{
    reload = 2;                         /* every file read again, changed or not */
}

int hc_solar_read_count(void)
{
    return solar_reads;
}

/* ------------------------------------------------------------ pure */

static int is_json(int kind)
{
    return kind == SBX_HC_KP_JSON || kind == SBX_HC_F107_JSON || kind == SBX_HC_XRAY_JSON;
}

void hc_solar_window(int kind, uint32_t size, uint32_t *off, uint32_t *n)
{
    if (size <= HC_SOLAR_MAX) {
        *off = 0;
        *n = size;
    } else if (kind == SBX_HC_F107_JSON) {  /* the newest first: its head */
        *off = 0;
        *n = HC_SOLAR_MAX;
    } else {                            /* the newest last: its tail, from a sector's start */
        *off = (size - HC_SOLAR_MAX + 511u) & ~511u;
        *n = size - *off;
    }
}

int hc_solar_trim(int kind, uint8_t *buf, uint32_t n, uint32_t off, uint32_t size, uint32_t *start)
{
    uint32_t s = 0, e = n, i;

    if (off > 0) {                      /* cut in front: from the first whole record */
        if (is_json(kind)) {
            /* SWPC's records are flat objects: the first "{" after a "}"
             * starts a whole one; what is before it becomes the "[" */
            for (i = 0; i < n && buf[i] != '}'; i++)
                ;
            for (i++; i < n && buf[i] != '{'; i++)
                ;
            if (i >= n || buf[i - 1] == '}')
                return -1;
            buf[i - 1] = '[';
            s = i - 1;
        } else {                        /* the first whole line */
            for (i = 0; i < n && buf[i] != '\n'; i++)
                ;
            if (i >= n)
                return -1;
            s = i + 1;
        }
    }
    if (off + n < size && is_json(kind)) {  /* cut at the end: after the last whole record */
        for (i = n - 1; i > s && buf[i - 1] != '}'; i--)
            ;
        if (i <= s)
            return -1;
        buf[i] = ']';                   /* buf[i - 1] is the "}" */
        e = i + 1;
    }       /* text: the reader leaves a last line with no newline */
    if (e <= s)
        return -1;
    *start = s;
    return (int)(e - s);
}

/* ------------------------------------------------------------ the remote task */

static int map_load(void)
{
    uint32_t dir, cluster, size, room;
    uint8_t *p;

    if (!ic705_dir && card_open())
        return HC_MAP_NOCARD;
    if (!ic705_dir)
        return HC_MAP_NOCARD;
    if (sdp_find(SDP_MAPS, WMAP_FILE, &dir, &cluster, &size))  /* \SHACKBOX\MAPS, else \IC-705 */
        return HC_MAP_NOFILE;
    if (!size || size > WMAP_MAX)
        return HC_MAP_BAD;
    room = (size + 511) / 512 * 512;    /* whole sectors are read */
    if (!heap_room(room) || !(p = pvPortMalloc(room)))
        return HC_MAP_NOMEM;
    if (fat_load(cluster, size, p, room)) {
        vPortFree(p);
        LOGW("%s: not read", WMAP_FILE);
        return HC_MAP_BAD;
    }
    map = p;                            /* the state says it is there only after */
    map_len = size;
    return HC_MAP_OK;
}

static void map_poll(uint32_t now_s)
{
    uint8_t *drop = 0;

    if (map_state == HC_MAP_READING) {
        int s = map_load();

        taskENTER_CRITICAL();
        map_state = s;
        if (s != HC_MAP_OK)
            map_failed_at = now_s;
        taskEXIT_CRITICAL();
        if (s == HC_MAP_OK)
            LOGI("%s for the web page: %lu bytes", WMAP_FILE, (unsigned long)map_len);
    }
    /* not asked for a while and nobody sending it: back to the heap */
    taskENTER_CRITICAL();
    if (map_state == HC_MAP_OK && !map_holds && now_s - map_used_at > HC_MAP_KEEP_S) {
        drop = map;
        map = 0;
        map_len = 0;
        map_state = HC_MAP_NONE;
    }
    taskEXIT_CRITICAL();
    if (drop)
        vPortFree(drop);
}

/* file @f (at @cluster, @size) read and its values kept: 0, or -1 if it
 * could not be read now (the heap, the card: tried again next time) */
static int solar_read(int f, uint32_t cluster, uint32_t size)
{
    struct fat_reader r;
    uint32_t off, n, start;
    uint8_t *buf;
    int len, got;

    hc_solar_window(files[f].kind, size, &off, &n);
    if (!n)
        return 0;
    if (!heap_room((n + 511) / 512 * 512) || !(buf = pvPortMalloc((n + 511) / 512 * 512)))
        return -1;
    fat_reader_open(&r, cluster, size);
    if (fat_read_at(&r, off, buf, n)) {
        vPortFree(buf);
        LOGW("%s: not read", files[f].name);
        return -1;
    }
    len = hc_solar_trim(files[f].kind, buf, n, off, size, &start);
    got = len <= 0 ? -1 :
          files[f].kind == KIND_WX ? hc_feed_wx(buf + start, (uint32_t)len) :
          hc_feed_solar(files[f].kind, buf + start, (uint32_t)len);
    if (!got) {
        solar_reads++;
        LOGI("%s: solar values read", files[f].name);
    } else if (got != HC_FEED_OFF) {      /* off: read again when the feed is lent */
        LOGW("%s: not an SWPC file of that kind", files[f].name);
    }
    vPortFree(buf);
    return 0;
}

static void solar_poll(uint32_t now_s)
{
    int all = reload == 2;

    if (!reload && now_s - looked_at < HC_SOLAR_EVERY_S)
        return;
    looked_at = now_s;
    reload = 0;
    if (!ic705_dir && card_open())
        return;
    for (int f = 0; f < HC_SOLAR_FILES; f++) {
        uint32_t dir, cluster, size;

        if (sdp_find(SDP_CONFIG, files[f].name, &dir, &cluster, &size)) {
            seen[f].cluster = seen[f].size = 0;
            continue;
        }
        if (!all && seen[f].cluster == cluster && seen[f].size == size)
            continue;                   /* as last read */
        if (!solar_read(f, cluster, size)) {
            seen[f].cluster = cluster;
            seen[f].size = size;
        }
    }
}

void hc_card_poll(uint32_t now_s)
{
    map_poll(now_s);
    solar_poll(now_s);
}
