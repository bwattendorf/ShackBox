/* MENU > MAPS > WEATHER's words (wx.c): shackbox-modes' weather data
 * (shackbox_weather.h) as the page's lines, and its units. No LVGL and no
 * network here, so the host test (tests/test_wx.c) runs it.
 *
 * The data comes from the cache record on the card
 * (\SHACKBOX\CONFIG\WEATHER.BIN, the library's own layout); this firmware
 * fetches nothing: the page shows what the library's planner would fetch,
 * and why there is no fresh data. The library's state lives in memory the
 * page lends while it is open (wx_ui.c: sbx_wx_work_*): the lines are
 * written in the units held there, @wx. */
#ifndef WX_H
#define WX_H

#include <stdint.h>
#include "shackbox_weather.h"

#define WX_QUANTITIES 4                 /* temperature, speed, pressure, distance (sbx_wx_unit_label_in) */

/* the units byte (settings.h wx_units, SBX_WX_UNIT_*) with quantity @q's
 * unit switched (US <-> metric); other bits as they were, unknown ones
 * dropped */
uint8_t wx_units_switch(uint8_t units, int q);
/* the byte as kept in the settings: only SBX_WX_UNIT_* bits; 0 the US
 * units (an older settings file) */
uint8_t wx_units_of(uint8_t saved);

/* tenths as a whole number, rounded half away from zero: -25 -> -3 */
int wx_round10(int32_t x10);
/* what the page's first line names: the town (the US source gives one),
 * "your position" (the world source gives none, #168), or nothing yet */
enum { WX_PLACE_NONE, WX_PLACE_TOWN, WX_PLACE_HERE };
int wx_place(const struct sbx_wx_status *st);
/* @age seconds as "45 min", "3 h 20 min", "2 days" */
void wx_age_text(int32_t age, char *out, int size);
/* a 12-hour period: "Tonight  28F  40%  NW 5-10 mph  Chance Snow" */
void wx_period_text(void *wx, const struct sbx_wx_period *p, char *out, int size);
/* a world-source day: "Thu  5/-1C  60%  NW 20 km/h  Light rain" (high/low) */
void wx_day_text(void *wx, const struct sbx_wx_day *d, char *out, int size);
/* a world-source hour: "14z  5C  45%  NW 18 km/h  Rain" (the hour, UTC) */
void wx_hour_text(void *wx, const struct sbx_wx_hour *h, char *out, int size);
/* the conditions now: "Now 28F (feels 20F), NW 12 mph gusts 20, 30.12 inHg, 65%  Light Snow" */
void wx_current_text(void *wx, const struct sbx_wx_current *c, char *out, int size);
/* space weather: "SFI 152  Kp 2.33  A 8  R0 S0 G1"; "" if nothing known */
void wx_space_text(const struct sbx_wx_space *s, char *out, int size);
/* what sbx_wx_next_in asked for, short ("forecast", "alerts") */
const char *wx_res_name(int res);

#endif
