/* HamClock web page feed for ShackBox (shackbox-modes, crates/hamclock and
 * crates/shackbox-ffi/src/hamclock_if.rs).
 *
 * The decoders (FT8, FT4, WSPR, APRS, digital voice) add each station they
 * can place on the map; the radio's web server answers the page's request
 * (e.g. GET /hamclock/feed.json) with sbx_hamclock_json and serves
 * web/hamclock.html, web/hamclock.js and the world map file
 * (\IC-705\WORLD.MAP, raw bytes, e.g. GET /hamclock/world.map). The
 * endpoint names are a suggestion for the firmware; see
 * docs/HAMCLOCK_WEB.md for the JSON.
 *
 * Solar data: whoever can fetch NOAA SWPC's files over HTTPS (an ESP32
 * companion, a PC) hands each whole file to sbx_hamclock_solar_file; the
 * library has no network code. Integers and pointers only; call from one
 * task. */
#ifndef SHACKBOX_HAMCLOCK_H
#define SHACKBOX_HAMCLOCK_H

#include <stdint.h>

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

void sbx_hamclock_clear(void);
int  sbx_hamclock_count(void);
/* forget stations heard more than max_age seconds before now */
void sbx_hamclock_expire(uint32_t now, uint32_t max_age);
/* Add or refresh a station (96 kept: the same call and source replaces its
 * entry, a full table gives up its oldest). call: 1-12 of A-Z 0-9 / -.
 * grid used for SBX_HC_AT_GRID (2-8 characters), lat/lon (microdegrees)
 * for the others. mode: "DMR", "D-STAR"... or NULL for the source's name.
 * khz 0 = unknown. now: any seconds clock, the same one given to
 * sbx_hamclock_json. 0, or -1 if refused. */
int  sbx_hamclock_spot(const char *call, int src, int fix, const char *grid,
                       int32_t lat_e6, int32_t lon_e6, const char *mode,
                       uint32_t khz, int snr, uint32_t now);

/* SWPC files, whole */
#define SBX_HC_KP_JSON       1   /* products/noaa-planetary-k-index.json */
#define SBX_HC_F107_JSON     2   /* json/f107_cm_flux.json */
#define SBX_HC_XRAY_JSON     3   /* json/goes/primary/xrays-6-hour.json */
#define SBX_HC_DAILY_SOLAR   4   /* text/daily-solar-indices.txt */
#define SBX_HC_DAILY_GEOMAG  5   /* text/daily-geomagnetic-indices.txt */
/* Read a file and keep its newest values (where newer than those kept).
 * 0, or -1 for NULL, an unknown kind or a file that does not read. */
int  sbx_hamclock_solar_file(int kind, const uint8_t *buf, uint32_t len);
void sbx_hamclock_solar_clear(void);

struct sbx_hamclock_solar {
    int32_t  sfi_x10;     /* 10.7 cm flux, tenths of sfu; -1 unknown */
    int32_t  ssn;         /* sunspot number; -1 unknown */
    int32_t  a;           /* planetary A; -1 unknown */
    int32_t  kp_x100;     /* planetary K, hundredths; -1 unknown */
    char     xray[8];     /* "B1.6", NUL-terminated; "" unknown */
    uint32_t sfi_t, ssn_t, a_t, kp_t, xray_t;   /* UTC each is for; 0 unknown */
};
/* 0, or -1 for NULL */
int  sbx_hamclock_solar_get(struct sbx_hamclock_solar *out);

/* The page's JSON into out (not NUL-terminated). utc: seconds since 1970,
 * 0 unknown. has_own 0 leaves the position out; grid NULL or "" works it
 * out from the position. hz 0 leaves the radio out; mode ("USB", "FM"...)
 * may be NULL. Returns the length (always whole JSON: the oldest stations
 * are left out if they do not fit), 0 if not even an empty list fits, -1
 * for a NULL buffer. */
int  sbx_hamclock_json(uint32_t now, uint32_t utc, int has_own, int32_t own_lat_e6,
                       int32_t own_lon_e6, const char *grid, uint32_t hz,
                       const char *mode, char *out, uint32_t cap);

#ifdef __cplusplus
}
#endif
#endif
