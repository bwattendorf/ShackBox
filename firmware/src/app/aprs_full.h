/* The APRS page's full-screen map and its station card (aprs_full.c), over
 * the page (aprs_ui.c), which owns both and gives them the stations.
 *
 *   - the map: the whole screen under the status bar, north up, moved with a finger; every
 *     station heard in the last two hours that sent its place, by its
 *     symbol, with its call where there is room; our own place; the card's
 *     streets and towns under them (aprs_map_card.h). + and - or MULTI
 *     zoom; the locate key goes back to our own place and stays on it. A
 *     station touched opens its card.
 *   - the card: one station: a small map around it, how far and which way,
 *     its place, course, speed and height, its words and its path. STATION
 *     opens the station page (stn_ui.h). The small map touched: the big
 *     one, there.
 *
 * It shows; it never tunes, keys or sends. The GUI task. */
#ifndef APRS_FULL_H
#define APRS_FULL_H

#include "lvgl.h"
#include "aprs_rx.h"

/* the page's: @snap its copy of the stations (kept while the page is
 * open), @station opens the station page on a call, @left the map's or
 * the card's own return key led back to the page (@map: the map's) */
struct aprs_full_page {
    lv_obj_t *root;
    const struct aprs_snap *snap;
    void (*station)(const char *call);
    void (*left)(int map);
};
void aprs_full_init(const struct aprs_full_page *p);
void aprs_full_map(void);
void aprs_full_card(const char *call);
int aprs_full_on(void);                 /* one of them covers the page */
void aprs_full_update(int fresh);       /* each pass of the GUI task; @fresh: @snap is new */
void aprs_full_dial(int steps);
int aprs_full_back(void);               /* as its return key: 1, or 0 neither shows */
void aprs_full_close(void);             /* the page's root is deleted, and these with it */

#endif
