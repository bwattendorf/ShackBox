/* WEATHER page data for ShackBox (shackbox-modes, crates/weather and
 * crates/shackbox-ffi/src/weather_if.rs): US National Weather Service
 * forecast, current conditions and alerts; Open-Meteo's current, daily and
 * hour-by-hour forecast for outside NWS coverage (the world source,
 * SBX_WX_RES_WORLD, chosen when /points says the place is outside the US);
 * NOAA SWPC solar flux, Kp, A and the NOAA R/S/G scales; display units; a
 * cache record for the card; the "why no data" reason; and a fetch planner.
 *
 * This library has NO network code (no sockets, no TLS). The firmware
 * does the I/O; the library builds the request, reads the HTTP answer in
 * any piece size, follows redirects (3 at most, https on the same host
 * only), reduces the JSON into a lent answer buffer and updates the page's
 * data and the planner. Sources: the NWS (api.weather.gov), NOAA SWPC
 * (services.swpc.noaa.gov) and Open-Meteo (api.open-meteo.com) only. The
 * request carries only Host,
 * User-Agent ("ShackBox" only: never a version, call sign or e-mail),
 * Accept and Connection: close. The radio's position goes to the NWS, or
 * to Open-Meteo outside NWS coverage, in the URL (4 decimals). The
 * firmware loop:
 *
 *   uint8_t *buf = malloc(sbx_wx_fetch_buf_size());   (16 kB; for this
 *                                        request only, or kept)
 *   char url[560], host[32]; uint8_t req[640];        (the world forecast
 *                                        URL/request is the longest)
 *   int res = sbx_wx_next_in(work, now, page_open, url, sizeof url);
 *   while (res) {
 *       int n = sbx_wx_request_in(work, host, sizeof host, req, sizeof req);
 *       connect TLS to host:443 (server name = host), send req[0..n);
 *       how = SBX_WX_END_NO_CONNECTION if that failed, else:
 *       for each piece received:
 *           if (sbx_wx_feed_in(work, piece, len, buf, size) != SBX_WX_FEED_MORE)
 *               break;
 *       close; how = SBX_WX_END_CLOSED, _TIMEOUT or _RESET;
 *       int r = sbx_wx_finish_in(work, now, how, buf, size);
 *       if (r != SBX_WX_DONE_REDIRECT) break;   (a redirect: send again)
 *   }
 *
 * Or, with the firmware's own HTTP client, GET url with User-Agent
 * sbx_wx_user_agent() and Accept sbx_wx_accept(res), and hand the whole
 * decoded answer to sbx_wx_done_in(work, res, now, status, body, len,
 * max_age, retry_after), status 0 when there was no answer at all.
 * Call sbx_wx_next_in about once a second while the page is open (and, if
 * background is ON, while it is closed); it asks for nothing while Wi-Fi
 * is off or not joined (sbx_wx_set_net_in). Save the cache record after a
 * good answer; load it at start.
 * Tested on the PC only. Integers and pointers only; one task.
 *
 * MEMORY THE CALLER LENDS: the state (about 4 kB, with the request in
 * progress) lives in a "work"
 * area the caller gives (sbx_wx_work_size() bytes, any alignment; from its
 * heap while the page is open, say), not in this library's static.
 * sbx_wx_work_init makes it (no data, US units, background OFF; 0, -1 mem
 * NULL, -2 len short); set the units and load the cache record into it;
 * save the record before sbx_wx_work_done, then free it. A work not made,
 * or done: the int calls return SBX_WX_BAD_WORK (next_in 0, units_in 0,
 * unit_label_in ""), the void ones do nothing. The 16 kB answer buffer
 * (sbx_wx_fetch_buf_size) is a second, separate loan, needed only from
 * the first sbx_wx_feed_in to the sbx_wx_finish_in of one request. */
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
#define SBX_WX_RES_WORLD    10   /* Open-Meteo: current + daily + hourly, outside NWS coverage */

/* sbx_wx_done results. */
#define SBX_WX_DONE_OK            0
#define SBX_WX_DONE_BAD_RES      -1
#define SBX_WX_DONE_PARSE        -2
#define SBX_WX_DONE_REFUSED      -3
#define SBX_WX_DONE_RATE_LIMITED -4
#define SBX_WX_DONE_OUTSIDE      -5   /* /points 404: not an NWS place */
#define SBX_WX_DONE_NO_ANSWER    -6
#define SBX_WX_DONE_REDIRECT      1   /* sbx_wx_finish_in only: send again */

/* sbx_wx_feed_in results. */
#define SBX_WX_FEED_MORE    0   /* keep reading */
#define SBX_WX_FEED_DONE    1   /* answer complete: close, sbx_wx_finish_in */
#define SBX_WX_FEED_ERROR  -1   /* answer refused: close, sbx_wx_finish_in */

/* How the connection ended (sbx_wx_finish_in). */
#define SBX_WX_END_CLOSED         0   /* closed (by either side) */
#define SBX_WX_END_NO_CONNECTION  1   /* DNS, connect or TLS failed */
#define SBX_WX_END_TIMEOUT        2   /* nothing more arrived in time */
#define SBX_WX_END_RESET          3   /* the connection broke */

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
    int32_t source;          /* 0 NWS (12-hour periods, US), 1 world (daily + hourly) */
    int32_t periods;         /* forecast rows: NWS periods, or world days */
    int32_t hours;           /* hour-by-hour rows (world source only) */
    int32_t alerts;          /* alerts in force now (none on the world source) */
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

/* A day of the world (Open-Meteo) daily forecast, in the chosen units;
 * -1 where unknown. Read with sbx_wx_day_in on the world source. */
struct sbx_wx_day {
    uint32_t date;           /* the day's start, UTC seconds since 1970 */
    int32_t has_hi, hi_x10;  /* high temperature, tenths of the chosen degrees */
    int32_t has_lo, lo_x10;  /* low temperature */
    int32_t pop;             /* greatest chance of precipitation that day, % */
    int32_t wind_hi_x10;     /* greatest wind, tenths of mph or km/h */
    int32_t wind_dir;        /* dominant direction, degrees */
    char wind_dir_name[4];   /* "NW" */
    char text[33];           /* "Light rain" */
};

/* An hour of the world hour-by-hour forecast, in the chosen units; -1
 * where unknown. Read with sbx_wx_hour_in on the world source. */
struct sbx_wx_hour {
    uint32_t time;           /* the hour's start, UTC seconds since 1970 */
    int32_t has_temp, temp_x10;
    int32_t pop;             /* chance of precipitation, % */
    int32_t wind_x10;        /* wind, tenths of mph or km/h */
    int32_t wind_dir;        /* degrees */
    char wind_dir_name[4];
    char text[33];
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
/* The request for the fetch sbx_wx_next_in (or a redirect) started: host
 * (NUL-terminated; TLS to port 443, also the server name) and the request
 * bytes. Returns the request length, or -1 (none in progress, or a buffer
 * too small: 32 and 400 bytes are plenty), or SBX_WX_BAD_WORK. */
int sbx_wx_request_in(void *work, char *host, uint32_t host_len, uint8_t *req, uint32_t req_len);
/* Size of the answer buffer for sbx_wx_feed_in/sbx_wx_finish_in (16384). */
uint32_t sbx_wx_fetch_buf_size(void);
/* Bytes received, any piece size. buf: the same answer buffer for every
 * feed and the finish of one request. Returns SBX_WX_FEED_* or
 * SBX_WX_BAD_WORK. */
int sbx_wx_feed_in(void *work, const uint8_t *data, uint32_t len, uint8_t *buf, uint32_t buf_len);
/* The connection ended (SBX_WX_END_*): SBX_WX_DONE_REDIRECT (send
 * sbx_wx_request_in again on a new connection) or the SBX_WX_DONE_*
 * result; SBX_WX_DONE_BAD_RES when no request is in progress. A cut,
 * malformed or too big answer is SBX_WX_DONE_PARSE; no answer at all is
 * SBX_WX_DONE_NO_ANSWER; a redirect not followed is SBX_WX_DONE_REFUSED. */
int sbx_wx_finish_in(void *work, uint32_t now, int how, uint8_t *buf, uint32_t buf_len);

/* How the last request (sbx_wx_finish_in) ended, for the firmware's log:
 * no URL, no position, no body. */
struct sbx_wx_reply {
    int32_t res;        /* SBX_WX_RES_*; 0 none yet */
    int32_t status;     /* HTTP status read; 0 no status line */
    uint32_t kept;      /* bytes of the reduced body kept (2xx only) */
    int32_t done;       /* SBX_WX_DONE_* */
    char why[24];       /* the library's reason ("Http(BadChunk)", "read NotJson",
                           "no answer", "status", "bad redirect"); "" taken */
};
/* 0, -1 out NULL, or SBX_WX_BAD_WORK. */
int sbx_wx_last_reply_in(void *work, struct sbx_wx_reply *out);

/* A whole decoded answer from the firmware's own HTTP client (instead of
 * sbx_wx_request_in/feed_in/finish_in). max_age from Cache-Control and
 * retry_after in seconds, -1 if none. */
int sbx_wx_done_in(void *work, int res, uint32_t now, int http_status, const uint8_t *body, uint32_t len,
                   int32_t max_age, int32_t retry_after);

int sbx_wx_status_in(void *work, uint32_t now, struct sbx_wx_status *out);
const char *sbx_wx_reason_text(int reason);
int sbx_wx_period_in(void *work, int i, struct sbx_wx_period *out);
int sbx_wx_current_in(void *work, struct sbx_wx_current *out);
/* Day i (0 today) and hour i (0 the current hour) of the world forecast,
 * used outside NWS coverage (status.source == 1). 0, or -1 (no such row,
 * or not on the world source), or SBX_WX_BAD_WORK. */
int sbx_wx_day_in(void *work, int i, struct sbx_wx_day *out);
int sbx_wx_hour_in(void *work, int i, struct sbx_wx_hour *out);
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
