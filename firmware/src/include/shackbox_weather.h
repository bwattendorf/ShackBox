/* WEATHER page data for ShackBox (shackbox-modes, crates/weather and
 * crates/shackbox-ffi/src/weather_if.rs): US National Weather Service
 * forecast, current conditions and alerts, NOAA SWPC solar flux, Kp, A
 * and the NOAA R/S/G scales; display units; a cache record for the card;
 * the "why no data" reason; and a fetch planner.
 *
 * This library has NO network code. The firmware loop:
 *   char url[256];
 *   int res = sbx_wx_next_in(work, now, page_open, url, sizeof url);
 *   if (res) {
 *       HTTPS GET url with headers
 *           User-Agent: sbx_wx_user_agent()   ("ShackBox" only: never a
 *                                             call sign or e-mail)
 *           Accept: sbx_wx_accept(res)
 *       then sbx_wx_done_in(work, res, now, status, body, len, max_age, retry_after)
 *       with status 0 when there was no answer at all.
 *   }
 * Call it about once a second while the page is open (and, if background
 * is ON, while it is closed); the planner decides when anything is due.
 * Save the cache record after a good answer; load it at start.
 * Tested on the PC only. Integers and pointers only; one task.
 *
 * MEMORY THE CALLER LENDS: the state (about 3.6 kB) lives in a "work"
 * area the caller gives (sbx_wx_work_size() bytes, any alignment; from its
 * heap while the page is open, say), not in this library's static.
 * sbx_wx_work_init makes it (no data, US units, background OFF; 0, -1 mem
 * NULL, -2 len short); set the units and load the cache record into it;
 * save the record before sbx_wx_work_done, then free it. A work not made,
 * or done: the int calls return SBX_WX_BAD_WORK (next_in 0, units_in 0,
 * unit_label_in ""), the void ones do nothing. */
#ifndef SHACKBOX_WEATHER_H
#define SHACKBOX_WEATHER_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* What sbx_wx_next asks for. */
#define SBX_WX_RES_POINTS    1   /* NWS /points: forecast grid and station list */
#define SBX_WX_RES_ALERTS    2   /* NWS /alerts/active?point= */
#define SBX_WX_RES_FORECAST  3   /* NWS daily forecast (12-hour periods) */
#define SBX_WX_RES_STATIONS  4   /* NWS stations near the grid */
#define SBX_WX_RES_OBS       5   /* NWS latest observation at the station */
#define SBX_WX_RES_SCALES    6   /* SWPC noaa-scales.json */
#define SBX_WX_RES_KP        7   /* SWPC noaa-planetary-k-index.json */
#define SBX_WX_RES_F107      8   /* SWPC f107_cm_flux.json */
#define SBX_WX_RES_GEOMAG    9   /* SWPC daily-geomagnetic-indices.txt (A) */

/* sbx_wx_done results. */
#define SBX_WX_DONE_OK            0
#define SBX_WX_DONE_BAD_RES      -1
#define SBX_WX_DONE_PARSE        -2
#define SBX_WX_DONE_REFUSED      -3
#define SBX_WX_DONE_RATE_LIMITED -4
#define SBX_WX_DONE_OUTSIDE      -5   /* /points 404: not an NWS place */
#define SBX_WX_DONE_NO_ANSWER    -6

/* Why there is no fresh data (sbx_wx_status.reason). */
#define SBX_WX_WHY_OK            0
#define SBX_WX_WHY_WIFI_OFF      1
#define SBX_WX_WHY_NOT_JOINED    2
#define SBX_WX_WHY_NO_POSITION   3
#define SBX_WX_WHY_NO_INTERNET   4
#define SBX_WX_WHY_RATE_LIMITED  5
#define SBX_WX_WHY_REFUSED       6
#define SBX_WX_WHY_OUTSIDE       7
#define SBX_WX_WHY_PARSE_ERROR   8
#define SBX_WX_WHY_STALE         9
#define SBX_WX_WHY_WAITING      10

/* Units settings byte: bits set for metric; 0 is the US default
 * (F, mph, inHg, miles). */
#define SBX_WX_UNIT_C    0x01
#define SBX_WX_UNIT_KMH  0x02
#define SBX_WX_UNIT_HPA  0x04
#define SBX_WX_UNIT_KM   0x08

struct sbx_wx_status {
    int32_t reason;          /* SBX_WX_WHY_* */
    int32_t age;             /* seconds since the last good forecast, -1 none */
    int32_t pos_src;         /* 0 none, 1 GPS, 2 grid square centre */
    int32_t periods;         /* forecast periods kept */
    int32_t alerts;          /* alerts in force now */
    int32_t alerts_red;      /* of which Moderate or worse (show in red) */
    int32_t have_current;    /* current conditions known */
    int32_t alerts_dropped;  /* alerts left out for lack of room */
    char city[25];
    char state[5];
    char station[9];
};

struct sbx_wx_period {       /* -1 where unknown */
    uint32_t start, end;     /* UTC seconds since 1970 */
    int32_t is_day;
    int32_t has_temp;
    int32_t temp_x10;        /* tenths of the chosen degrees */
    int32_t pop;             /* chance of precipitation, % */
    int32_t wind_lo_x10;     /* tenths of mph or km/h */
    int32_t wind_hi_x10;
    int32_t wind_dir;        /* degrees */
    char wind_dir_name[4];   /* "NW" */
    char name[17];           /* "Tonight" */
    char text[65];           /* "Chance Snow Showers" */
};

struct sbx_wx_current {      /* -1 where unknown */
    uint32_t time;
    int32_t has_temp, temp_x10;
    int32_t has_dew, dew_x10;
    int32_t has_feels, feels_x10;   /* wind chill or heat index */
    int32_t wind_dir;
    int32_t wind_x10;
    int32_t gust_x10;
    int32_t press;           /* hundredths of inHg or tenths of hPa */
    int32_t press_dec;       /* decimals in press: 2 or 1 */
    int32_t rh;              /* % */
    int32_t vis_x10;         /* tenths of miles or km */
    char wind_dir_name[4];
    char text[33];           /* "Light Snow" */
    char station[9];
};

struct sbx_wx_alert {
    int32_t severity;        /* 0 Extreme, 1 Severe, 2 Moderate, 3 Minor, 4 Unknown */
    int32_t red;             /* 1: show in red */
    uint32_t onset;
    uint32_t ends;
    char event[41];          /* "Winter Storm Warning" */
    char headline[97];
};

struct sbx_wx_space {        /* -1 where unknown, times 0 */
    int32_t sfi_x10;  uint32_t sfi_t;
    int32_t kp_x100;  uint32_t kp_t;
    int32_t a;        uint32_t a_t;
    int32_t r, s, g;         /* NOAA scales now, 0..5 */
    uint32_t scales_t;
    int32_t g_fc[3];         /* today, tomorrow, day after */
    int32_t r_minor_pct[3];
    int32_t r_major_pct[3];
};

const char *sbx_wx_user_agent(void);
const char *sbx_wx_accept(int res);
#define SBX_WX_BAD_WORK (-9)
uint32_t sbx_wx_work_size(void);
int  sbx_wx_work_init(void *mem, uint32_t len);
void sbx_wx_work_done(void *work);

/* Forget all data and plans (units and background stay). */
void sbx_wx_reset_in(void *work);
void sbx_wx_set_units_in(void *work, uint8_t units);
uint8_t sbx_wx_units_in(void *work);
/* 0 temperature, 1 speed, 2 pressure, 3 distance. */
const char *sbx_wx_unit_label_in(void *work, int quantity);
/* Background fetching once an hour with the page closed: OFF by default. */
void sbx_wx_set_background_in(void *work, int on);
void sbx_wx_set_net_in(void *work, int wifi_on, int joined);
/* grid: the operator's locator (NULL or "" if none), used with no fix. */
void sbx_wx_set_position_in(void *work, int have_fix, int32_t lat_udeg, int32_t lon_udeg, const char *grid);

/* SBX_WX_RES_* with the URL in url (NUL-terminated), or 0: nothing due. */
int sbx_wx_next_in(void *work, uint32_t now, int page_open, char *url, uint32_t url_len);
/* max_age from Cache-Control and retry_after in seconds, -1 if none. */
int sbx_wx_done_in(void *work, int res, uint32_t now, int http_status, const uint8_t *body, uint32_t len,
                   int32_t max_age, int32_t retry_after);

int sbx_wx_status_in(void *work, uint32_t now, struct sbx_wx_status *out);
const char *sbx_wx_reason_text(int reason);
int sbx_wx_period_in(void *work, int i, struct sbx_wx_period *out);
int sbx_wx_current_in(void *work, struct sbx_wx_current *out);
/* i-th alert in force at now, most important first. */
int sbx_wx_alert_in(void *work, uint32_t now, int i, struct sbx_wx_alert *out);
int sbx_wx_space_in(void *work, struct sbx_wx_space *out);

uint32_t sbx_wx_cache_size(void);
/* Returns the bytes written (sbx_wx_cache_size()) or -1. */
int sbx_wx_cache_save_in(void *work, uint8_t *buf, uint32_t len);
/* 0, or -1: not a sound record (nothing changes). */
int sbx_wx_cache_load_in(void *work, const uint8_t *buf, uint32_t len);

#ifdef __cplusplus
}
#endif

#endif
