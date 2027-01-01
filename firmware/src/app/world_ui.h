/* MENU > MAPS > CLOCK: the world map page (world_ui.c), receive and
 * display only, in the spirit of a ham's wall clock.
 *
 * The map: WORLD.MAP from the card (world_file.h; the heap only while the
 * page is open), a degree a pixel, with day, the gray line (the sun 0..6
 * degrees down), nautical twilight and night shaded from the sun's place
 * now (sun.h; the GPS's UTC), a 30-degree grid, the sun, our place (the
 * GPS's fix, else SET > My Station's grid), and the stations heard
 * (world_feed.h): FT8 green, FT4 cyan, WSPR violet, APRS amber, digital
 * voice red; filled where the station's own locator or position placed
 * it, hollow where only its call's prefix did (approximate); fading with
 * age. Scout's scan (MENU > MAPS > SCOUT, scout_run.h), running or the
 * last, over them: a square a locator and band in the band's colour, and
 * under the map, in the place of the digital voice calls, its time and
 * the bands listened to. No map file: the grid
 * alone and "WORLD map file missing".
 *
 * Beside it: UTC and local time and date, our grid, the sun's elevation
 * here, the hotspot's link, the farthest station heard in the last hour;
 * under it, the stations by source and the last digital voice calls.
 * Nothing that the radio does not have (no solar flux, no K index).
 *
 * The return key and EXIT go straight back to the radio's screen. */
#ifndef WORLD_UI_H
#define WORLD_UI_H

#include "lvgl.h"

void world_ui_build(lv_obj_t *root, int top, void (*exit)(void));
void world_ui_update(void);             /* often, while the page is open */
void world_ui_closed(void);             /* the page's @root deleted: the map's memory given back */

#endif
