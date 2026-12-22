/* The HamClock web page's feed: see hc_feed.h */
#define LOG_TAG "hamclock"
#include "FreeRTOS.h"
#include "task.h"
#include "heap_room.h"
#include "lib.h"
#include "log.h"
#include "radio.h"
#include "settings.h"
#include "shackbox_hamclock.h"
#include "hc_feed.h"
#include "hc_card.h"
#include "maiden.h"
#include "timeset.h"
#include "world_feed.h"
#include "wifi.h"

#define EXPIRE_EVERY_S 60
#ifndef portTICK_PERIOD_MS
#define portTICK_PERIOD_MS 1            /* the host tests' clock: 1 ms a tick */
#endif

static struct hc_head head;             /* under the lock */
static uint32_t expired_at;             /* the GUI task's */
/* the library's stations, solar values and hotspot callers: lent from the
 * heap while Wi-Fi is switched on (only a browser on it reads them), 0
 * off. The GUI task sets and clears it; every task reads it under the lock */
static void *work;
static int no_room_said;                /* the GUI task's */

/* the lock (hc_lock, hc_unlock): rtos/locks.c's mutex in APP.BIN; the
 * simulator's (sim/fake_hamclock.c) and the host test's do not lock, as
 * they run one thread */

uint32_t hc_unix(int y, int mo, int d, int hh, int mm, int ss)
{
    static const uint16_t before[12] = { 0, 31, 59, 90, 120, 151, 181, 212, 243, 273, 304, 334 };
    int leap = (y % 4 == 0 && y % 100 != 0) || y % 400 == 0;
    int month_days = mo == 2 ? 28 + leap : (mo == 4 || mo == 6 || mo == 9 || mo == 11) ? 30 : 31;
    uint32_t days;

    if (y < 2000 || y > 2105 || mo < 1 || mo > 12 || d < 1 || d > month_days || hh < 0 || hh > 23 ||
        mm < 0 || mm > 59 || ss < 0 || ss > 60)
        return 0;
    /* days from 1970 to the year's start: 365 each and a day each leap year before it */
    days = (uint32_t)(y - 1970) * 365u + (uint32_t)((y - 1969) / 4 - (y - 1901) / 100 + (y - 1601) / 400);
    days += before[mo - 1] + (mo > 2 && leap) + (uint32_t)(d - 1);
    return days * 86400u + (uint32_t)(hh * 3600 + mm * 60 + ss);
}

const char *hc_mode_name(int mode)
{
    /* the radio's own names (memory.c's, radio_ui.c's) */
    static const char *const names[RADIO_MODES] = {
        "LSB", "USB", "CW", "CW-R", "RTTY", "AM", "FM", "WFM",
        "DV", "DMR", "YSF", "P25", "M17", "NXDN-N", "NXDN", "FreeDV",
    };

    return mode >= 0 && mode < RADIO_MODES ? names[mode] : "";
}

void hc_head_make(struct hc_head *h, const struct gps_state *g, uint32_t now_ms, const char *my_grid,
                  uint32_t hz, int mode, uint32_t now_s)
{
    memset(h, 0, sizeof *h);
    h->at_s = now_s;
    if (timeset_ok(g, now_ms)) {
        uint32_t t = hc_unix(g->year, g->month, g->day, g->hh, g->mm, g->ss);

        if (t)
            h->utc = t + (now_ms - g->rmc_ms) / 1000u;   /* the RMC came a moment ago */
    }
    if (g->on && g->fix) {
        h->has_own = 1;
        h->lat_e6 = g->lat_e6;
        h->lon_e6 = g->lon_e6;
    } else if (my_grid) {
        char g4[5];
        int i;

        for (i = 0; i < 4 && my_grid[i]; i++)   /* 4 characters, not always ended by a 0 */
            g4[i] = my_grid[i];
        g4[i] = 0;
        if (i == 4 && !maiden_pos(g4, &h->lat_e6, &h->lon_e6)) {
            h->has_own = 1;
            memcpy(h->grid, g4, 5);
        }
    }
    h->hz = hz;
    format(h->mode, sizeof h->mode, "%s", hc_mode_name(mode));
}

int hc_solar_kind(const char *name)
{
    static const struct {
        const char *name;
        int kind;
    } kinds[] = {
        { "kp", SBX_HC_KP_JSON },
        { "f107", SBX_HC_F107_JSON },
        { "xray", SBX_HC_XRAY_JSON },
        { "dsolar", SBX_HC_DAILY_SOLAR },
        { "dgeomag", SBX_HC_DAILY_GEOMAG },
    };

    for (unsigned i = 0; name && i < sizeof kinds / sizeof kinds[0]; i++) {
        const char *a = name, *b = kinds[i].name;

        while (*a && *b && (*a | 0x20) == *b)
            a++, b++;
        if (!*a && !*b)
            return kinds[i].kind;
    }
    return -1;
}

/* the GUI task: the library's memory lent when @want and not yet, given
 * back when not @want; a heap without the room says so once and is asked
 * again next time */
static void lend(int want)
{
    uint32_t n = sbx_hamclock_work_size();
    void *m;

    if (want && !work) {
        if (!heap_room(n) || !(m = pvPortMalloc(n))) {
            if (!no_room_said)
                LOGW("no room in the heap for the web page's stations (%lu bytes)", (unsigned long)n);
            no_room_said = 1;
            return;
        }
        if (sbx_hamclock_work_init(m, n)) {
            vPortFree(m);
            return;
        }
        if (!hc_lock()) {               /* asked again next time */
            sbx_hamclock_work_done(m);
            vPortFree(m);
            return;
        }
        work = m;
        hc_unlock();
        no_room_said = 0;
        hc_solar_reload();              /* the card's SWPC files read into it */
    } else if (!want && work) {
        if (!hc_lock())
            return;
        m = work;
        work = 0;
        hc_unlock();
        sbx_hamclock_work_done(m);
        vPortFree(m);
    }
}

int hc_feed_lent(void)
{
    return work != 0;
}

void hc_feed_poll(void)
{
    struct settings s;
    struct hc_head h;
    uint32_t now = world_feed_now();
    int wifi_on = 0;

    (void)wifi_address(&wifi_on);
    lend(wifi_on);
    settings_get(&s);
    hc_head_make(&h, &gps, (uint32_t)(xTaskGetTickCount() * portTICK_PERIOD_MS), s.ft8_grid, radio.hz,
                 radio.mode, now);
    if (!hc_lock())
        return;
    head = h;
    if (now - expired_at >= EXPIRE_EVERY_S) {
        expired_at = now;
        sbx_hamclock_expire_in(work, now, HC_EXPIRE_S);  /* nothing with no work */
    }
    hc_unlock();
}

void hc_feed_spot(const char *call, int src, int fix, const char *grid, int32_t lat_e6, int32_t lon_e6,
                  const char *mode, uint32_t khz, int snr)
{
    uint32_t now = world_feed_now();

    if (!hc_lock())
        return;
    (void)sbx_hamclock_spot_in(work, call, src, fix, grid, lat_e6, lon_e6, mode, khz, snr, now);
    hc_unlock();
}

int hc_feed_json(char *out, uint32_t cap)
{
    uint32_t now = world_feed_now(), utc;
    int n;

    if (!out || !hc_lock())
        return -1;
    utc = head.utc ? head.utc + (now - head.at_s) : 0;
    n = !work ? HC_FEED_OFF :
        sbx_hamclock_json_in(work, now, utc, head.has_own, head.lat_e6, head.lon_e6, head.grid[0] ? head.grid : 0,
                             head.hz, head.mode[0] ? head.mode : 0, out, cap);
    hc_unlock();
    return n;
}

int hc_feed_solar(int kind, const uint8_t *buf, uint32_t len)
{
    int r;

    if (!buf || !hc_lock())
        return -1;
    r = !work ? HC_FEED_OFF : sbx_hamclock_solar_file_in(work, kind, buf, len);
    hc_unlock();
    return r;
}
