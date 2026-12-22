/* STATIONS.CSV into the world map's station list (hc_stations.c): the
 * operator's own list of where stations are, \SHACKBOX\CONFIG\STATIONS.CSV
 * (hs_pos.h's format), as the HamClock app plots them. Pure: no RTOS, no
 * LVGL, no card, so the host test runs it. Each line is "CALL,GRID" or
 * "CALL,LAT,LON" (decimal degrees); '#' starts a comment; blank lines and
 * malformed lines are skipped. */
#ifndef HC_STATIONS_H
#define HC_STATIONS_H

#include <stdint.h>
#include "world_st.h"

/* parse decimal degrees "41.5" / "-0.12" in @s[0..@n) to degrees x 10^6,
 * @lon 1 keeps it in -180..180, 0 in -90..90: 0 and *@out, or -1 */
int hc_deg(const char *s, int n, int lon, int32_t *out);

/* @csv (NUL-ended) into @l (cleared first), each placeable line one
 * station at @now_s, source WST_APRS, not approximate: the count placed */
int hc_stations_load(struct wst_list *l, const char *csv, uint32_t now_s);

#endif
