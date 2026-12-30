/* The HamClock app's screen (hc_ui.c): a full-size world map with the
 * gray line, the sun and the moon, the operator's own place, and the
 * stations the operator's \SHACKBOX\CONFIG\STATIONS.CSV places (the
 * hotspot's and decoders' own saved positions, hs_pos.h); and a LOOKUP
 * view of the cached call records on the card (lookup_view.h). Receive
 * and display only: it fetches nothing, keys nothing, writes nothing.
 *
 * Pure LVGL on the pure helpers (world_map.h, sun.h, moon.h, world_st.h,
 * hc_stations.h) and the card readers; no ShackBox pages, so it links
 * into a standalone app (apps/kit, docs/APPS.md) and the screen simulator
 * alike. The app's app_def (hamclock_app.c) drives it; the simulator
 * renders it with made-up data (sim/sim_main.c). */
#ifndef HC_UI_H
#define HC_UI_H

#include "heard.h"
#include "lvgl.h"

/* the GUI task: build the screen on @root, @exit called for EXIT/return */
/* the panel beside the map: its width, and what its one-line texts may be
 * (hc_ui.c clips what is wider: "Sun -12 deg, gray line" ended at "gra" on
 * the radio, 2026-12-25). hc_ui_too_wide: how many of the widest texts of
 * each do not fit (the simulator's "hamclock state"; must be 0) */
#define HC_PANEL_W   114
#define HC_F_GRID    "%s %s"            /* "FN31pr GPS" */
#define HC_F_SUN     "Sun %d deg"
#define HC_F_MOON    "Moon %d, %d"
#define HC_F_COUNT   "Stations %d"
int hc_ui_too_wide(void);

void hc_ui_build(lv_obj_t *root, void (*exit)(void));
/* the GUI task, every 100 ms while open (the app kit's gui_tick): the
 * map's shading, the sun and moon, the stations and the texts */
void hc_ui_tick(void);
/* the GUI task: a key or dial the LVGL widgets did not take; 1 if used */
struct input_event;
int hc_ui_input(const struct input_event *e);
/* the page's @root being deleted: the map's memory given back */
void hc_ui_closed(void);

/* The app's start: ShackBox's UTC from the hand-over (Unix seconds, 0 not
 * known) at @at_ms on the GUI's ms clock (lv_tick_get). Any time, before
 * hc_ui_build too; the app's own GPS takes over once it has the time
 * (hc_clock.h). */
void hc_ui_set_start_utc(uint32_t utc, uint32_t at_ms);
/* The stations to plot, as \SHACKBOX\CONFIG\STATIONS.CSV's text
 * (NUL-ended; "CALL,GRID" or "CALL,LAT,LON" lines, '#' a comment). The
 * app hands it the file it read from the card; the simulator a made-up
 * string. NULL or "" clears the map. Parsed at the next tick. */
void hc_ui_set_stations(const char *csv);
/* STATIONS.CSV was @size bytes, more than the app reads (@max): said on
 * the screen in place of the stations; @size 0 clears it */
void hc_ui_stations_too_big(uint32_t size, uint32_t max);
/* The land outline: WORLD.MAP's pixels (world_map.h's layout, WMAP_BYTES)
 * and colours as the app read them into its own buffers (world_card.h),
 * kept by the caller for as long as the screen lives; @px NULL draws the
 * grid-only map. @note (a string that lives on, "" none) is shown over
 * the map, as the CLOCK page shows why its map is not all there ("WORLD
 * map file missing", ...). Any time, before hc_ui_build too. */
struct wmap_info;
void hc_ui_set_land(const uint8_t *px, const struct wmap_info *info, const char *note);
/* The cached call records to show in the LOOKUP view, as
 * \SHACKBOX\CONFIG\LOOKUP.BIN's bytes (sbx_lookup_cache_* slots); NULL/0
 * none. The app hands it the file it read; the simulator a made-up one. */
void hc_ui_set_lookup(const uint8_t *file, uint32_t len);
/* who heard our own call, as ShackBox left it on the card (HEARD.BIN,
 * app/heard.h): a line from us to each, gone two hours after its report.
 * @s stays the caller's and does not change after. */
void hc_ui_set_heard(const sbx_heard_spot *s, int n, int have_own, int32_t own_lat_e6, int32_t own_lon_e6, int64_t as_of_utc);
/* the call the LOOKUP view shows (a station tapped, or a made-up one) */
void hc_ui_lookup_call(const char *call);
/* show the MAP (0) or the LOOKUP view (1); for the app's console and the
 * simulator (the on-screen LOOKUP/MAP keys do the same) */
void hc_ui_view(int lookup);
/* one line of what the screen shows, for the simulator's tests:
 * "time=gps utc=12:34:56 sun=1 stations=7 view=map ..." */
void hc_ui_state(char *out, int size);

#endif
