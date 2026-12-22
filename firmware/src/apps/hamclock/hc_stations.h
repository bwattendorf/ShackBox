/* STATIONS.CSV into the world map's station list (hc_stations.c): the
 * operator's own list of where stations are, \SHACKBOX\CONFIG\STATIONS.CSV
 * (hs_pos.h's format), as the HamClock app plots them. Pure: no RTOS, no
 * LVGL, no card, so the host test runs it. Each line is "CALL,GRID" or
 * "CALL,LAT,LON" (decimal degrees, hs_pos_deg); '#' starts a comment;
 * blank lines are passed over; a malformed line, or one longer than
 * HC_LINE_MAX characters, is skipped whole and counted. */
#ifndef HC_STATIONS_H
#define HC_STATIONS_H

#include <stdint.h>
#include "world_st.h"

#define HC_LINE_MAX 63                  /* a station line's characters at most */

/* what a load made of the file */
struct hc_load {
    int placed;                         /* on the list */
    int skipped;                        /* malformed or over-long lines */
    int over;                           /* good lines past the list's WST_N */
};

/* @csv (NUL-ended) into @l, each placeable line one station, source
 * WST_APRS, not approximate. A call already on @l keeps the time it was
 * first placed (so it fades, world_st.h); only a call new to @l is
 * stamped @now_s; calls no longer in @csv go. The first WST_N placeable
 * lines are kept; the rest are counted in @st->over (@st may be 0). The
 * count placed. */
int hc_stations_load(struct wst_list *l, const char *csv, uint32_t now_s, struct hc_load *st);

/* a tap at @x, @y on a @w x @h world map (world_map.h's projection): the
 * station on the map at @now_s nearest to it within @r pixels, its index
 * in @l; -1 none */
int hc_stations_hit(const struct wst_list *l, int x, int y, int w, int h, int r, uint32_t now_s);

#endif
