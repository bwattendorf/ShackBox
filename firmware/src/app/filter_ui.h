/* The FILTERS page (filter_ui.c): FUNCTION > FILTERS, and FILTERS on SET >
 * Tone Control/TBW (#145). What shapes the sound you hear, on one page:
 *
 *                          FILTERS
 *   NR           [ OFF ]  [ - ]     4     [ + ]
 *   AUTO NOTCH   [ OFF ]
 *   NOTCH        [ OFF ]  [ - ]  1000 Hz  [ + ]  [ MID ]
 *   CW PEAK      [ OFF ]                         [ MID ]
 *   BASS                  [ - ]     0     [ + ]
 *   TREBLE                [ - ]     0     [ + ]  [ FLAT ]   [ return ]
 *
 * A finger held on - or + goes on stepping. A row the mode does not have
 * is dimmed; what is set there is kept. NR and AUTO NOTCH are FUNCTION's
 * own; the rest rx_filter.h's. Receive only. */
#ifndef FILTER_UI_H
#define FILTER_UI_H

#include "lvgl.h"

void filter_ui_build(lv_obj_t *root, int top, void (*exit)(void));
void filter_ui_update(void);            /* often, while it is open */
void filter_ui_closed(void);            /* @root deleted */

#endif
