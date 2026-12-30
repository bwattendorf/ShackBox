/* HamClock web page feed for ShackBox (shackbox-modes, crates/hamclock and
 * crates/shackbox-ffi/src/hamclock_if.rs).
 *
 * The decoders (FT8, FT4, WSPR, APRS, digital voice) add each station they
 * can place on the map; the radio's web server answers the page's request
 * (e.g. GET /hamclock/feed.json) with sbx_hamclock_json_in and serves
 * web/hamclock.html, web/hamclock.js and the world map file
 * (\IC-705\WORLD.MAP, raw bytes, e.g. GET /hamclock/world.map). The
 * endpoint names are a suggestion for the firmware; see
 * docs/HAMCLOCK_WEB.md for the JSON.
 *
 * Solar data: whoever can fetch NOAA SWPC's files over HTTPS (an ESP32
 * companion, a PC) hands each whole file to sbx_hamclock_solar_file_in; the
 * library has no network code. Integers and pointers only; call from one
 * task.
 *
 * The stations, solar values and hotspot callers live in a "work" area the
 * caller lends (sbx_hamclock_work_size() bytes, about 6 kB, any alignment;
 * from its heap while the feed is wanted), not in this library's static.
 * sbx_hamclock_work_init makes it empty (0, -1 mem is NULL, -2 len too
 * short); sbx_hamclock_work_done before it is freed. A work not made, or
 * done: the int calls return SBX_HC_BAD_WORK, the others do nothing. */
#ifndef SHACKBOX_HAMCLOCK_H
#define SHACKBOX_HAMCLOCK_H

#include <stdint.h>

/* Endpoints the firmware serves from these calls: docs/HAMCLOCK_ENDPOINTS.md */

#ifdef __cplusplus
extern "C" {
#endif

/* Sources */
#define SBX_HC_FT8   1
#define SBX_HC_FT4   2
#define SBX_HC_WSPR  3
#define SBX_HC_APRS  4
#define SBX_HC_DV    5
/* How the place is known */
#define SBX_HC_AT_GRID    0   /* the middle of grid */
#define SBX_HC_AT_POS     1   /* a position the station sent (lat/lon) */
#define SBX_HC_AT_PREFIX  2   /* its call prefix's point (lat/lon, approximate) */
#define SBX_HC_NO_SNR  (-128)

#define SBX_HC_BAD_WORK (-9)
uint32_t sbx_hamclock_work_size(void);
int  sbx_hamclock_work_init(void *mem, uint32_t len);
void sbx_hamclock_work_done(void *work);

void sbx_hamclock_clear_in(void *work);
int  sbx_hamclock_count_in(void *work);
/* forget stations heard more than max_age seconds before now */
void sbx_hamclock_expire_in(void *work, uint32_t now, uint32_t max_age);
/* Add or refresh a station (96 kept: the same call and source replaces its
 * entry, a full table gives up its oldest). call: 1-12 of A-Z 0-9 / -.
 * grid used for SBX_HC_AT_GRID (2-8 characters), lat/lon (microdegrees)
 * for the others. mode: "DMR", "D-STAR"... or NULL for the source's name.
 * khz 0 = unknown. now: any seconds clock, the same one given to
 * sbx_hamclock_json_in. 0, or -1 if refused. */
int  sbx_hamclock_spot_in(void *work, const char *call, int src, int fix,
                          const char *grid, int32_t lat_e6, int32_t lon_e6,
                          const char *mode, uint32_t khz, int snr, uint32_t now);

/* SWPC files, whole */
#define SBX_HC_KP_JSON       1   /* products/noaa-planetary-k-index.json */
#define SBX_HC_F107_JSON     2   /* json/f107_cm_flux.json */
#define SBX_HC_XRAY_JSON     3   /* json/goes/primary/xrays-6-hour.json */
#define SBX_HC_DAILY_SOLAR   4   /* text/daily-solar-indices.txt */
#define SBX_HC_DAILY_GEOMAG  5   /* text/daily-geomagnetic-indices.txt */
/* Read a file and keep its newest values (where newer than those kept).
 * 0, or -1 for NULL, an unknown kind or a file that does not read. */
int  sbx_hamclock_solar_file_in(void *work, int kind, const uint8_t *buf, uint32_t len);
void sbx_hamclock_solar_clear_in(void *work);

struct sbx_hamclock_solar {
    int32_t  sfi_x10;     /* 10.7 cm flux, tenths of sfu; -1 unknown */
    int32_t  ssn;         /* sunspot number; -1 unknown */
    int32_t  a;           /* planetary A; -1 unknown */
    int32_t  kp_x100;     /* planetary K, hundredths; -1 unknown */
    char     xray[8];     /* "B1.6", NUL-terminated; "" unknown */
    uint32_t sfi_t, ssn_t, a_t, kp_t, xray_t;   /* UTC each is for; 0 unknown */
};
/* 0, or -1 for NULL */
int  sbx_hamclock_solar_get_in(void *work, struct sbx_hamclock_solar *out);

/* The page's JSON into out (not NUL-terminated). utc: seconds since 1970,
 * 0 unknown. has_own 0 leaves the position out; grid NULL or "" works it
 * out from the position. hz 0 leaves the radio out; mode ("USB", "FM"...)
 * may be NULL. Returns the length (always whole JSON: the oldest stations
 * are left out if they do not fit), 0 if not even an empty list fits, -1
 * for a NULL buffer. */
int  sbx_hamclock_json_in(void *work, uint32_t now, uint32_t utc, int has_own,
                          int32_t own_lat_e6, int32_t own_lon_e6, const char *grid,
                          uint32_t hz, const char *mode, char *out, uint32_t cap);
/* Each station in the feed carries "age" and "fade" (percent: 100 for
 * 15 min, then down to just above 25 at 1 h); stations an hour old or
 * older are left out. */

/* --- Hotspot callers (GET /hamclock/hotspot.json) ---------------------
 * The hotspot adds each over it carries. 16 kept: the same call replaces
 * its entry (keeping a place already known when the new over has none),
 * a full table gives up its oldest. */
#define SBX_HC_DIR_RF   0   /* from a radio, heard by the 705 */
#define SBX_HC_DIR_NET  1   /* from the network */
#define SBX_HC_NO_PLACE (-1) /* fix: no place known (listed, not drawn) */
void sbx_hamclock_hotspot_clear_in(void *work);
int  sbx_hamclock_hotspot_count_in(void *work);
void sbx_hamclock_hotspot_expire_in(void *work, uint32_t now, uint32_t max_age);
/* mode: "DMR", "YSF", "D-STAR", "M17", "P25", "NXDN" (1-8 of A-Z 0-9 -).
 * tg: talk group or numbered room, 0 = none, then room: a name (1-16 of
 * letters, digits, space and -_./#) or NULL. fix: SBX_HC_NO_PLACE,
 * SBX_HC_AT_GRID (grid), SBX_HC_AT_POS or SBX_HC_AT_PREFIX (lat/lon,
 * microdegrees). now: the clock given to sbx_hamclock_hotspot_json_in.
 * 0, or -1 if refused. */
int  sbx_hamclock_hotspot_caller_in(void *work, const char *call, const char *mode,
                                    int dir, uint32_t tg, const char *room, int fix,
                                    const char *grid, int32_t lat_e6,
                                    int32_t lon_e6, uint32_t now);
/* The hotspot document: on 1 when running, its mode (NULL: left out),
 * where it is linked (tg, else room, else none). Length (not
 * NUL-terminated, whole JSON, the oldest callers left out if they do not
 * fit), 0 if not even an empty list fits, -1 for NULL out or a bad room. */
int  sbx_hamclock_hotspot_json_in(void *work, uint32_t now, int on, const char *mode,
                                  uint32_t tg, const char *room, char *out,
                                  uint32_t cap);

/* --- Solar and propagation panel (GET /hamclock/space.json) -----------
 * rec: the WEATHER cache record (sbx_wx_cache_save's bytes, or
 * \SHACKBOX\CONFIG\WEATHER.BIN as read), NULL/0 for none; SWPC files
 * given to sbx_hamclock_solar_file_in are merged in (newer wins). utc:
 * seconds since 1970, 0 unknown. now: the stations' clock (for "heard"
 * on each band group in the last 30 min). wx_why: the WEATHER page's
 * SBX_WX_WHY_* from sbx_wx_status, 0 if none. Holds SFI, Kp, A, SSN,
 * X-ray, NOAA R/S/G now and the next days, ages, source, a reason when
 * there is no fresh data, and the band-condition ESTIMATE (day/night).
 * Length (whole JSON; SBX_HC_SPACE_MAX is always enough), 0 if it does
 * not fit, -1 for NULL out. */
#define SBX_HC_SPACE_MAX 1536
int  sbx_hamclock_space_json_in(void *work, const uint8_t *rec, uint32_t rec_len,
                                uint32_t utc, uint32_t now, int wx_why, char *out,
                                uint32_t cap);
/* The same in two steps, so the web task need not hold the record: its
 * space weather kept in work by the task that reads the card (0, or -1 not
 * sound: what was kept stays), then the document from it, as above. */
int  sbx_hamclock_space_rec_in(void *work, const uint8_t *rec, uint32_t rec_len);
int  sbx_hamclock_space_kept_json_in(void *work, uint32_t utc, uint32_t now, int wx_why,
                                     char *out, uint32_t cap);

#ifdef __cplusplus
}
#endif
#endif
