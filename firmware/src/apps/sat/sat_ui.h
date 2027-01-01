/* MENU > FIELD > SAT (sat_ui.c), receive only: the next passes of the
 * satellites in \IC-705\SAT\TLE.TXT (and SATS.TXT) for our place, a sky
 * plot of the chosen one's pass (north up, east right, the horizon the
 * outer ring, 30 and 60 degrees inside), where it is now, its downlink as
 * heard here, and TRACK, which keeps the receive frequency on that during
 * the pass (sat_trk.h). Touch a pass to choose it. No transmit anywhere.
 *
 * The return key and EXIT go back to where it was opened from; leaving the page
 * turns TRACK off. */
#ifndef SAT_UI_H
#define SAT_UI_H

#include "lvgl.h"

void sat_ui_build(lv_obj_t *root, int top, void (*exit)(void));
void sat_ui_update(void);               /* often, while the page is open */
void sat_ui_closed(void);               /* the page's @root deleted: the task ends */
void sat_ui_dial(int steps);            /* MAIN: the receiver off the downlink, while TRACK is on */
void sat_ui_multi(int steps);           /* MULTI: the same, 1 kHz a step */

#endif
