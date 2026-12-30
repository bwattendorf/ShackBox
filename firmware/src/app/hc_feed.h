/* The HamClock web page's feed (hc_feed.c; docs/HAMCLOCK_WEB.md): the
 * library's station table and solar values (include/shackbox_hamclock.h,
 * shackbox-modes, MIT) behind one lock, as three tasks use them:
 *
 *   the GUI task     the stations as the world map's feed places them
 *                    (world_feed.c: hc_feed_spot), and once a second our
 *                    place, UTC, the frequency and the mode (hc_feed_poll),
 *                    the stations past HC_EXPIRE_S taken off
 *                    and the hotspot's callers (world_feed.c hs_poll:
 *                    hc_feed_hotspot, hc_feed_caller)
 *   the remote task  SWPC's solar files from the card (hc_card.c), and the
 *                    WEATHER page's record (hc_feed_wx)
 *   the Wi-Fi task   the page's JSON (web.c: hc_feed_json, hc_feed_space,
 *                    hc_feed_callers) and solar files sent from a browser
 *                    (hc_feed_solar)
 *
 * The library's stations, solar values and hotspot callers live in memory
 * lent from the heap (sbx_hamclock_work_size(), about 6 KB) while Wi-Fi is
 * switched on, as only a browser on it reads them: taken by hc_feed_poll
 * when Wi-Fi is on (and the heap has the room), the card's solar files then
 * read into it again (hc_solar_reload); given back when Wi-Fi is off, the
 * stations gone with it. With none, stations are not kept and the calls
 * below that answer say HC_FEED_OFF.
 *
 * Nothing here transmits or reaches the network by itself. */
#ifndef HC_FEED_H
#define HC_FEED_H

#include <stdint.h>
#include "gps.h"

#define HC_JSON_MAX 8192                /* the feed's answer: the head and about 55 stations */
#define HC_SPACE_MAX 1536               /* SBX_HC_SPACE_MAX: the solar panel, always enough */
#define HC_HOT_MAX   4608               /* the hotspot's callers: all 16 */
#define HC_ROOM      17                 /* a room's name and the 0 */
#define HC_EXPIRE_S 3600                /* the page stops drawing a station after an hour */
#define HC_GRID     7                   /* "FN31pr" and the 0 */
#define HC_MODE     8                   /* "NXDN-N" and the 0 */
#define HC_FEED_OFF (-2)                /* no memory lent: Wi-Fi off, or no room */

/* What goes before the stations, as hc_feed_poll last saw it */
struct hc_head {
    uint32_t at_s;                      /* world_feed_now() when taken */
    uint32_t utc;                       /* UTC then, seconds since 1970; 0 not known */
    int has_own;
    int32_t lat_e6, lon_e6;             /* our place: the GPS's fix, else the grid set */
    char grid[HC_GRID];                 /* the grid set ("" with a GPS fix: the library works it out) */
    uint32_t hz;                        /* tuned; 0 not yet */
    char mode[HC_MODE];                 /* "USB" */
};

/* ---- pure, for the tests */
/* UTC as seconds since 1970; 0 for a date before 2000 or not a date */
uint32_t hc_unix(int y, int mo, int d, int hh, int mm, int ss);
/* the head from the GPS (@g, its clock @now_ms), the grid set (@my_grid, 4
 * characters, need not end in 0), the radio's @hz and @mode (RADIO_*), at
 * @now_s (world_feed_now()) */
void hc_head_make(struct hc_head *h, const struct gps_state *g, uint32_t now_ms, const char *my_grid,
                  uint32_t hz, int mode, uint32_t now_s);
/* "USB" for RADIO_USB; "" for none */
const char *hc_mode_name(int mode);
/* a solar file's kind (SBX_HC_KP_JSON ..) from its name in the page's
 * upload ("kp", "f107", "xray", "dsolar", "dgeomag", any case); -1 none */
int hc_solar_kind(const char *name);

/* ---- the lock: any task. 1 held (or no scheduler yet), 0 not to be had */
int hc_lock(void);
void hc_unlock(void);

/* the GUI task */
void hc_feed_poll(void);                /* once a second, after world_feed_poll: lends or gives back */
/* any task: 1 while the library's memory is lent */
int hc_feed_lent(void);
/* a station placed (SBX_HC_* source and fix; @grid for SBX_HC_AT_GRID,
 * else @lat/@lon; @mode NULL for the source's name; @khz 0 not known;
 * @snr SBX_HC_NO_SNR not known), heard now */
void hc_feed_spot(const char *call, int src, int fix, const char *grid, int32_t lat_e6, int32_t lon_e6,
                  const char *mode, uint32_t khz, int snr);

/* the hotspot: @on (LINK), its default network's @mode ("DMR"; 0 none) and
 * where it is linked, @tg else @room (0 or "" none) */
void hc_feed_hotspot(int on, const char *mode, uint32_t tg, const char *room);
/* a station it heard: @net 0 from RF, 1 from the network; @fix SBX_HC_AT_POS,
 * SBX_HC_AT_PREFIX, or SBX_HC_NO_PLACE; last heard at @at_s (world_feed_now()) */
void hc_feed_caller(const char *call, const char *mode, int net, uint32_t tg, const char *room, int fix,
                    int32_t lat_e6, int32_t lon_e6, uint32_t at_s);

/* the remote task: the WEATHER page's record (WEATHER.BIN) read, its space
 * weather kept: as hc_feed_solar */
int hc_feed_wx(const uint8_t *rec, uint32_t len);
/* any task: the solar and propagation panel, the hotspot's callers: as
 * hc_feed_json */
int hc_feed_space(char *out, uint32_t cap);
int hc_feed_callers(char *out, uint32_t cap);

/* any task (the Wi-Fi task): the page's JSON into @out (whole JSON, never
 * half a station): its length, HC_FEED_OFF, or <= 0 */
int hc_feed_json(char *out, uint32_t cap);
/* any task: an SWPC file, whole (kind SBX_HC_*): 0, -1 if it does not
 * read, HC_FEED_OFF with no memory lent (read again when it is) */
int hc_feed_solar(int kind, const uint8_t *buf, uint32_t len);

#endif
