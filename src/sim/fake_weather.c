/* A stand-in for shackbox-modes' weather data (shackbox_weather.h), for the
 * simulator, which links no Rust library. Not the library: a "cache
 * record" here is any file that starts with SBWX, and it gives a made-up
 * place, forecast, alert and space weather (in the units chosen) so the
 * page can be drawn; with none, nothing is known. The reasons follow the
 * library's order roughly (Wi-Fi off, not joined, no position, waiting).
 * The library's own rules are tested in shackbox-modes (crates/weather)
 * and through its PC build by tests/test_wx.c. Nothing is fetched. */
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

uint32_t sbx_wx_state_size(void)
{
    return 0;
}

void sbx_wx_reset(void)
{
    have = asked = asked_pos = 0;
}

void sbx_wx_set_units(uint8_t u)
{
    units = u & 0x0F;
}

uint8_t sbx_wx_units(void)
{
    return units;
}

const char *sbx_wx_unit_label(int q)
{
    switch (q) {
    case 0: return units & SBX_WX_UNIT_C ? "C" : "F";
    case 1: return units & SBX_WX_UNIT_KMH ? "km/h" : "mph";
    case 2: return units & SBX_WX_UNIT_HPA ? "hPa" : "inHg";
    case 3: return units & SBX_WX_UNIT_KM ? "km" : "mi";
    default: return "";
    }
}

void sbx_wx_set_background(int on)
{
    (void)on;
}

void sbx_wx_set_net(int on, int j)
{
    wifi_on = on, joined = j;
}

void sbx_wx_set_position(int fix, int32_t lat, int32_t lon, const char *grid)
{
    (void)lat, (void)lon;
    have_pos = fix || (grid && grid[0]);
}

int sbx_wx_next(uint32_t now, int page_open, char *url, uint32_t len)
{
    (void)now;
    if (!page_open || len < 64)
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

int sbx_wx_done(int res, uint32_t now, int status, const uint8_t *body, uint32_t len, int32_t max_age,
                int32_t retry_after)
{
    (void)res, (void)now, (void)status, (void)body, (void)len, (void)max_age, (void)retry_after;
    return SBX_WX_DONE_NO_ANSWER;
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

int sbx_wx_status(uint32_t now, struct sbx_wx_status *o)
{
    memset(o, 0, sizeof *o);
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

int sbx_wx_period(int i, struct sbx_wx_period *o)
{
    static const char *const names[] = { "Tonight", "Monday", "Monday Night", "Tuesday", "Tuesday Night",
                                         "Wednesday", "Wednesday Night", "Thursday" };
    static const char *const texts[] = { "Chance Snow Showers", "Partly Sunny", "Mostly Cloudy", "Light Snow",
                                         "Snow Likely", "Sunny", "Clear", "Mostly Sunny" };
    static const int16_t c10[] = { -40, 20, -60, -10, -50, 30, -80, 40 };

    if (!have || i < 0 || i >= 8)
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

int sbx_wx_current(struct sbx_wx_current *o)
{
    if (!have)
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

int sbx_wx_alert(uint32_t now, int i, struct sbx_wx_alert *o)
{
    (void)now;
    if (!have || i != 0)
        return -1;
    memset(o, 0, sizeof *o);
    o->severity = 2, o->red = 1;
    o->onset = loaded_at, o->ends = loaded_at + 86400u;
    strcpy(o->event, "Winter Weather Advisory");
    strcpy(o->headline, "Made-up advisory for the simulator: 2 to 4 inches of snow tonight");
    return 0;
}

int sbx_wx_space(struct sbx_wx_space *o)
{
    memset(o, 0xFF, sizeof *o);
    if (!have)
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

int sbx_wx_cache_save(uint8_t *buf, uint32_t len)
{
    (void)buf, (void)len;
    return -1;
}

/* the record's time: bytes 8..11 after "SBWX" and the version, as the
 * stand-in's own (the library's record is checked whole) */
int sbx_wx_cache_load(const uint8_t *buf, uint32_t len)
{
    if (len < 12 || memcmp(buf, "SBWX", 4))
        return -1;
    loaded_at = (uint32_t)buf[8] | (uint32_t)buf[9] << 8 | (uint32_t)buf[10] << 16 | (uint32_t)buf[11] << 24;
    have = 1;
    return 0;
}
