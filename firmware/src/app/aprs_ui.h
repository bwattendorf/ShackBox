/* The APRS page (aprs_ui.c): receive, and one position beacon per press
 * of BEACON (aprs_tx.h: on gen_tx in FM, NOT bench-tested, locked until
 * its bench check; never again by itself; the status line says what
 * became of it; closing the page stops it). While it is open the radio
 * decodes APRS on the FM receive audio (aprs_rx.h); TUNE goes to 144.390
 * MHz FM, the US APRS channel. The frequency and mode ride on the title's
 * line. Two views, the top key between them:
 *   - the list: the stations heard, the newest first, by call or the
 *     nearest first (the key under it); each its call, its symbol (table
 *     and code, "/>" a car), the distance and bearing from the GPS
 *     position, how long ago, and under them its comment and the
 *     digipeaters of its last frame. MULTI picks one; a touch opens its
 *     card (aprs_full.h), a hold the station page (stn_ui.h);
 *   - the radar: us in the middle, north up, each station at its bearing
 *     and distance, fading with age (gone after 2 hours), the picked one
 *     amber, range rings 1-2-5 apart. MULTI (or IN, OUT) zooms; a dot
 *     touched opens its card.
 * MAP, from the list: the full-screen map (aprs_full.h).
 * Without a GPS fix the list has no distances and the radar nothing. */
#ifndef APRS_UI_H
#define APRS_UI_H

#include "lvgl.h"

void aprs_ui_build(lv_obj_t *root, int top, void (*exit)(void));
void aprs_ui_update(void);              /* often, while the page is open */
void aprs_ui_closed(void);              /* the page's @root deleted: decoding and a beacon stop */
int aprs_ui_back(void);                 /* EXIT: from the map or a card a step back, 1; 0 the page's own */
void aprs_ui_dial(int steps);           /* MULTI turned: the list's pick, or the radar's zoom */

#endif
