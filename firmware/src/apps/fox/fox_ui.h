/* MENU > FIELD > FOX (fox_ui.c): fox hunting, the hound's side, receive
 * only (docs/FOX.md). While RUN is on, a reading a second: the S-meter in
 * dB, the band scope's level at the tuned frequency, the GPS's position
 * and UTC (fox_log.h); each to the card (fox_card.h). The map: the
 * operator in the middle, north up, the readings as dots from blue (weak)
 * to red (strong), the strongest ringed, the best guess (a violet cross
 * and its spread), the bearings marked by hand (amber lines from where
 * each was dropped) and where they cross (red).
 *
 * The MAIN dial sets the bearing to mark, 5 degrees a click; MARK drops
 * it from here. MULTI: the map's range. ATT (HF) and RF (gain 100 % to 6 %)
 * so the strength still changes close in. CLEAR (touched twice) empties
 * the map and starts a new file. Without a GPS fix the readings go on
 * without a position (on the card, not on the map) and the page says so.
 *
 * The track's memory is taken when the page opens and given back when it
 * closes (fox_card.h); leaving the page ends the run. The return key and
 * EXIT go back to where it was opened from. Nothing here transmits. */
#ifndef FOX_UI_H
#define FOX_UI_H

#include "lvgl.h"

void fox_ui_build(lv_obj_t *root, int top, void (*exit)(void));
void fox_ui_update(void);               /* often, while the page is open: the readings too */
void fox_ui_closed(void);               /* the page's @root deleted: the block given back */
void fox_ui_dial(int steps);            /* MAIN: the bearing to mark */
void fox_ui_zoom(int steps);            /* MULTI: the map's range (clockwise: in) */

#endif
