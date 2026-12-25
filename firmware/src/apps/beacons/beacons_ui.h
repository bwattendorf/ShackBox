/* MENU > DIGITAL > BEACONS (beacons_ui.c), receive only: the NCDXF/IARU
 * International Beacon Project monitor. Eighteen beacons share five HF
 * bands (20/17/15/12/10 m); every ten seconds one beacon is on each band,
 * stepping round a 180-second cycle aligned to the UTC hour. From the
 * published NCDXF/IARU timetable (crates/ncdxf, docs/PROVENANCE.md), not
 * from any program's code; the schedule and geometry are the library's
 * (shackbox_ncdxf.h). Nothing here transmits or connects.
 *
 * The page shows, for each band, the beacon transmitting on it now, its
 * location, and the great-circle distance and bearing to it from the
 * operator's place (the GPS fix, else SET > My Station's grid). The UTC
 * time comes from the GPS; without it the schedule cannot be known and the
 * page says so. The distance and bearing need a place; without one they
 * are left blank.
 *
 * Keys:
 *   TUNE  the chosen band's beacon frequency in CW (receive only); a
 *         touch on a band row, or MULTI, chooses the band
 * EXIT goes back to the section it was opened from. */
#ifndef BEACONS_UI_H
#define BEACONS_UI_H

#include <stdint.h>
#include "lvgl.h"

#define BEACONS_BANDS 5

/* A still picture of the schedule now, filled by beacons_snapshot(); no
 * LVGL, integers and static strings only, so any task may ask for it. */
struct beacons_snap {
    int have_time;                      /* the UTC time is known (the GPS) */
    int have_pos;                       /* a place is known (a fix or a grid) */
    int from_fix;                       /* the place is a GPS fix, not the grid */
    uint32_t utc;                       /* Unix seconds, 0 when not known */
    int slot;                           /* the cycle slot 0..17 */
    int secs;                           /* seconds 0..9 into the current turn */
    char utc_str[12];                   /* "12:34:56", or "--" */
    char grid[8];                       /* the grid used (when from it), else "" */
    struct {
        int beacon;                     /* beacon index 0..17, -1 when no time */
        uint32_t khz;                   /* the band's beacon frequency */
        const char *call;               /* the beacon's callsign ("" if none) */
        const char *qth;                /* its location ("" if none) */
        int have_geo;                   /* dist_km and brg are set */
        uint32_t dist_km;
        uint32_t brg;                   /* initial bearing, degrees 0..359 */
    } band[BEACONS_BANDS];
};

/* Fill @s from the clock and the operator's place (receive only). */
void beacons_snapshot(struct beacons_snap *s);

void beacons_ui_build(lv_obj_t *root, int top, void (*exit)(void));
void beacons_ui_update(void);           /* often, while the page is open */
void beacons_ui_closed(void);           /* the page's @root deleted */
void beacons_ui_dial(int steps);        /* MULTI: choose the band */

#endif
