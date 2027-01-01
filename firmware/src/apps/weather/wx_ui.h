/* MENU > MAPS > WEATHER (wx_ui.c): the weather and space weather
 * (docs/WEATHER.md) from the library's cache record on the card,
 * \SHACKBOX\CONFIG\WEATHER.BIN, read when the page opens: alerts first in
 * red, the conditions now, the 12-hour periods of today and the next three
 * days, the place and how old the data is, the solar flux, Kp, A and the
 * NOAA R/S/G scales. Never a bare "no data": the library's reason (Wi-Fi
 * off, not joined, no position ...) and the last data with its age.
 *
 * With Wi-Fi joined and the time known the library's planner says what to
 * fetch and wx_fetch.c does. TEMP, WIND, PRESS and DIST switch each unit (US or
 * metric), kept in the settings (byte 860, docs/SETTINGS_MAP.md).
 *
 * The cache record's buffer (3.1 KB) is taken from the heap when the page
 * opens and given back once the record is read. The return key and EXIT
 * go back to where it was opened from. */
#ifndef WX_UI_H
#define WX_UI_H

#include "lvgl.h"

void wx_ui_build(lv_obj_t *root, int top, void (*exit)(void));
void wx_ui_update(void);                /* often, while the page is open */
void wx_ui_closed(void);                /* the page's @root deleted: the buffer given back */
void wx_ui_say(void);                   /* the console's "weather": Wi-Fi, the last fetch (no place, no URL) */

#endif
