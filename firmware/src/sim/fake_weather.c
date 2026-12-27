/* A stand-in for shackbox-modes' weather data (shackbox_weather.h), for the
 * simulator, which links no Rust library. Not the library: a "cache
 * record" here is any file that starts with SBWX, and it gives a made-up
 * place, forecast, alert and space weather (in the units chosen) so the
 * page can be drawn; with none, nothing is known. The reasons follow the
 * library's order roughly (Wi-Fi off, not joined, no position, waiting).
 * The library's own rules are tested in shackbox-modes (crates/weather)
 * and through its PC build by tests/test_wx.c. Nothing is fetched. The
 * state the library keeps in the caller's memory is kept here, one copy;
 * the caller's memory only carries a tag, so a work not made (or done) is
 * refused as the library refuses it. */
#include <string.h>
#include "shackbox_weather.h"

static uint8_t units;
static int have, wifi_on, joined, have_pos, asked, asked_pos;
static uint32_t loaded_at;

const char *sbx_wx_user_agent(void)
{
    return "ShackBox";
}

const char *sbx_wx_accept(int res)
{
    (void)res;
    return "application/geo+json";
}

#define TAG 0x31535846u                 /* "FXS1" */

uint32_t sbx_wx_work_size(void)
{
    return 8;
}

int sbx_wx_work_init(void *mem, uint32_t len)
{
    uint32_t t = TAG;

    if (!mem)
        return -1;
    if (len < sbx_wx_work_size())
        return -2;
    memcpy(mem, &t, 4);
    units = 0;
    have = wifi_on = joined = have_pos = asked = asked_pos = 0;
    return 0;
}

static int made(const void *work)
{
    uint32_t t;

    if (!work)
        return 0;
    memcpy(&t, work, 4);
    return t == TAG;
}

void sbx_wx_work_done(void *work)
{
    if (made(work))
        memset(work, 0, 4);
}

void sbx_wx_reset_in(void *work)
{
    if (!made(work))
        return;
    have = asked = asked_pos = 0;
}

void sbx_wx_set_units_in(void *work, uint8_t u)
{
    if (made(work))
        units = u & 0x0F;
}

uint8_t sbx_wx_units_in(void *work)
{
    return made(work) ? units : 0;
}

const char *sbx_wx_unit_label_in(void *work, int q)
{
    if (!made(work))
        return "";
    switch (q) {
    case 0: return units & SBX_WX_UNIT_C ? "C" : "F";
    case 1: return units & SBX_WX_UNIT_KMH ? "km/h" : "mph";
    case 2: return units & SBX_WX_UNIT_HPA ? "hPa" : "inHg";
    case 3: return units & SBX_WX_UNIT_KM ? "km" : "mi";
    default: return "";
    }
}

void sbx_wx_set_background_in(void *work, int on)
{
    (void)work, (void)on;
}

void sbx_wx_set_net_in(void *work, int on, int j)
{
    if (made(work))
        wifi_on = on, joined = j;
}

void sbx_wx_set_position_in(void *work, int fix, int32_t lat, int32_t lon, const char *grid)
{
    (void)lat, (void)lon;
    if (made(work))
        have_pos = fix || (grid && grid[0]);
}

int sbx_wx_next_in(void *work, uint32_t now, int page_open, char *url, uint32_t len)
{
    (void)now;
    if (!made(work) || !page_open || len < 64)
        return 0;
    if (!asked) {                       /* as the library: it does not know Wi-Fi; space weather first */
        asked = 1;
        strcpy(url, "https://services.swpc.noaa.gov/products/noaa-scales.json");
        return SBX_WX_RES_SCALES;
    }
    if (have_pos && !asked_pos) {
        asked_pos = 1;
        strcpy(url, "https://api.weather.gov/points/41.7,-72.7");
        return SBX_WX_RES_POINTS;
    }
    return 0;
}

int sbx_wx_done_in(void *work, int res, uint32_t now, int status, const uint8_t *body, uint32_t len, int32_t max_age,
                int32_t retry_after)
{
    if (!made(work))
        return SBX_WX_BAD_WORK;
    (void)res, (void)now, (void)status, (void)body, (void)len, (void)max_age, (void)retry_after;
    return SBX_WX_DONE_NO_ANSWER;
}

/* the piece-by-piece fetch (app/wx_fetch.c): the simulator has no network
   (fake_hw.c's tcp_stream never opens), so each ends as no connection */
int sbx_wx_request_in(void *work, char *host, uint32_t host_len, uint8_t *req, uint32_t req_len)
{
    static const char r[] = "GET / HTTP/1.1\r\nHost: api.weather.gov\r\nUser-Agent: ShackBox\r\n\r\n";

    if (!made(work))
        return SBX_WX_BAD_WORK;
    if (host_len < 16 || req_len < sizeof r)
        return -1;
    strcpy(host, "api.weather.gov");
    memcpy(req, r, sizeof r - 1);
    return (int)sizeof r - 1;
}

uint32_t sbx_wx_fetch_buf_size(void)
{
    return 16384;
}

int sbx_wx_feed_in(void *work, const uint8_t *data, uint32_t len, uint8_t *buf, uint32_t buf_len)
{
    (void)data, (void)len, (void)buf, (void)buf_len;
    return made(work) ? SBX_WX_FEED_MORE : SBX_WX_BAD_WORK;
}

int sbx_wx_finish_in(void *work, uint32_t now, int how, uint8_t *buf, uint32_t buf_len)
{
    (void)now, (void)how, (void)buf, (void)buf_len;
    return made(work) ? SBX_WX_DONE_NO_ANSWER : SBX_WX_BAD_WORK;
}

int sbx_wx_last_reply_in(void *work, struct sbx_wx_reply *out)
{
    if (!made(work))
        return SBX_WX_BAD_WORK;
    if (!out)
        return -1;
    memset(out, 0, sizeof *out);
    out->done = SBX_WX_DONE_NO_ANSWER;
    memcpy(out->why, "no answer", sizeof "no answer");
    return 0;
}

/* tenths of C into the chosen unit's tenths */
static int32_t temp(int32_t c10)
{
    return units & SBX_WX_UNIT_C ? c10 : c10 * 9 / 5 + 320;
}

static int32_t speed(int32_t kmh10)
{
    return units & SBX_WX_UNIT_KMH ? kmh10 : kmh10 * 621 / 1000;
}

int sbx_wx_status_in(void *work, uint32_t now, struct sbx_wx_status *o)
{
    memset(o, 0, sizeof *o);
    if (!made(work))
        return SBX_WX_BAD_WORK;
    o->reason = !wifi_on ? SBX_WX_WHY_WIFI_OFF : !joined ? SBX_WX_WHY_NOT_JOINED
              : !have_pos ? SBX_WX_WHY_NO_POSITION : SBX_WX_WHY_WAITING;
    if (have && now && now - loaded_at > 3 * 3600)
        o->reason = o->reason == SBX_WX_WHY_WAITING ? SBX_WX_WHY_STALE : o->reason;
    o->age = have && now >= loaded_at ? (int32_t)(now - loaded_at) : -1;
    o->pos_src = have_pos ? 2 : 0;
    o->periods = have ? 8 : 0;
    o->alerts = o->alerts_red = have;
    o->have_current = have;
    if (have) {
        strcpy(o->city, "Anytown");
        strcpy(o->state, "CT");
        strcpy(o->station, "KXYZ");
    }
    return 0;
}

const char *sbx_wx_reason_text(int r)
{
    static const char *const t[] = {
        "", "Wi-Fi is off", "Wi-Fi is not joined to a network", "No position: no GPS fix and no grid square set",
        "No internet through this Wi-Fi", "Weather service busy (rate limit), will retry",
        "Weather service refused the request", "No NWS forecast for this position (US only)",
        "Weather answer could not be read", "Forecast is old: open the page on Wi-Fi to refresh",
        "Getting the forecast",
    };

    return r >= 0 && r <= SBX_WX_WHY_WAITING ? t[r] : "";
}

int sbx_wx_period_in(void *work, int i, struct sbx_wx_period *o)
{
    static const char *const names[] = { "Tonight", "Monday", "Monday Night", "Tuesday", "Tuesday Night",
                                         "Wednesday", "Wednesday Night", "Thursday" };
    static const char *const texts[] = { "Chance Snow Showers", "Partly Sunny", "Mostly Cloudy", "Light Snow",
                                         /* a long NWS phrase, so the page's day line shows it ends in "..." */
                                         "Slight Chance Rain And Snow Showers then Areas Of Fog", "Sunny",
                                         "Clear", "Mostly Sunny" };
    static const int16_t c10[] = { -40, 20, -60, -10, -50, 30, -80, 40 };

    if (!made(work) || !have || i < 0 || i >= 8)
        return -1;
    memset(o, 0, sizeof *o);
    o->start = loaded_at + (uint32_t)i * 43200u;
    o->end = o->start + 43200u;
    o->is_day = i % 2;
    o->has_temp = 1;
    o->temp_x10 = temp(c10[i]);
    o->pop = i % 3 ? 20 : 40;
    o->wind_lo_x10 = speed(80);
    o->wind_hi_x10 = speed(160);
    o->wind_dir = 315;
    strcpy(o->wind_dir_name, "NW");
    strcpy(o->name, names[i]);
    strcpy(o->text, texts[i]);
    return 0;
}

int sbx_wx_current_in(void *work, struct sbx_wx_current *o)
{
    if (!made(work) || !have)
        return -1;
    memset(o, 0, sizeof *o);
    o->time = loaded_at;
    o->has_temp = 1, o->temp_x10 = temp(-20);
    o->has_dew = 1, o->dew_x10 = temp(-60);
    o->has_feels = 1, o->feels_x10 = temp(-70);
    o->wind_dir = 300, o->wind_x10 = speed(190), o->gust_x10 = speed(320);
    o->press = units & SBX_WX_UNIT_HPA ? 10192 : 3010;
    o->press_dec = units & SBX_WX_UNIT_HPA ? 1 : 2;
    o->rh = 65;
    o->vis_x10 = units & SBX_WX_UNIT_KM ? 160 : 100;
    strcpy(o->wind_dir_name, "WNW");
    strcpy(o->text, "Light Snow");
    strcpy(o->station, "KXYZ");
    return 0;
}

/* The world source (Open-Meteo, outside NWS coverage). The stand-in keeps
 * to the NWS view (world == 0), so these answer -1; the real library's
 * world rules are tested in shackbox-modes and its PC build. The symbols
 * exist so the simulator and the WX_FAKE_LIB test build link. */
static int world;

int sbx_wx_day_in(void *work, int i, struct sbx_wx_day *o)
{
    if (!made(work) || !have || !world || i < 0 || i >= 4)
        return -1;
    memset(o, 0, sizeof *o);
    o->date = loaded_at + (uint32_t)i * 86400u;
    o->has_hi = 1, o->hi_x10 = temp(20 - (int32_t)i * 10);
    o->has_lo = 1, o->lo_x10 = temp(-30 - (int32_t)i * 10);
    o->pop = i % 3 ? 20 : 60;
    o->wind_hi_x10 = speed(180);
    o->wind_dir = 315;
    strcpy(o->wind_dir_name, "NW");
    strcpy(o->text, "Light rain");
    return 0;
}

int sbx_wx_hour_in(void *work, int i, struct sbx_wx_hour *o)
{
    if (!made(work) || !have || !world || i < 0 || i >= 12)
        return -1;
    memset(o, 0, sizeof *o);
    o->time = loaded_at + (uint32_t)i * 3600u;
    o->has_temp = 1, o->temp_x10 = temp(-20);
    o->pop = 30;
    o->wind_x10 = speed(150);
    o->wind_dir = 300;
    strcpy(o->wind_dir_name, "NW");
    strcpy(o->text, "Rain");
    return 0;
}

int sbx_wx_alert_in(void *work, uint32_t now, int i, struct sbx_wx_alert *o)
{
    (void)now;
    if (!made(work) || !have || i != 0)
        return -1;
    memset(o, 0, sizeof *o);
    o->severity = 2, o->red = 1;
    o->onset = loaded_at, o->ends = loaded_at + 86400u;
    strcpy(o->event, "Winter Weather Advisory");
    strcpy(o->headline, "Made-up advisory for the simulator: 2 to 4 inches of snow tonight");
    return 0;
}

int sbx_wx_space_in(void *work, struct sbx_wx_space *o)
{
    memset(o, 0xFF, sizeof *o);
    if (!made(work) || !have)
        return -1;
    o->sfi_x10 = 1520, o->sfi_t = loaded_at;
    o->kp_x100 = 233, o->kp_t = loaded_at;
    o->a = 8, o->a_t = loaded_at;
    o->r = 0, o->s = 0, o->g = 1, o->scales_t = loaded_at;
    return 0;
}

uint32_t sbx_wx_cache_size(void)
{
    return 3164;
}

int sbx_wx_cache_save_in(void *work, uint8_t *buf, uint32_t len)
{
    (void)work, (void)buf, (void)len;
    return -1;
}

/* the record's time: bytes 8..11 after "SBWX" and the version, as the
 * stand-in's own (the library's record is checked whole) */
int sbx_wx_cache_load_in(void *work, const uint8_t *buf, uint32_t len)
{
    if (!made(work) || len < 12 || memcmp(buf, "SBWX", 4))
        return -1;
    loaded_at = (uint32_t)buf[8] | (uint32_t)buf[9] << 8 | (uint32_t)buf[10] << 16 | (uint32_t)buf[11] << 24;
    have = 1;
    return 0;
}
