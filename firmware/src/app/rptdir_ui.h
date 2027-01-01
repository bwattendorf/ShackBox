/* MENU > DV > RPT DIR (rptdir_ui.c): the repeaters nearest the radio
 * from the user's own list on the card (docs/RPTDIR.md, rptdir.h). Receive
 * only: nothing here transmits.
 *
 * The position: the GPS's fix, else the grid square in SET > My Station.
 * The list (16 at most) nearest first: output, shift, tone, mode, distance
 * and bearing, call and name. RANGE (25, 50, 100, 250 km, any), BAND (all,
 * 2 m, 70 cm, 6 m, 10 m) and AHEAD (only those within 60 degrees of the
 * GPS's course, when moving) search the file again; so does moving a
 * kilometre, and RELOAD. MULTI picks a row; touching a row picks it and
 * tunes the radio to its output in its mode (radio_request); the shift and
 * the tone are shown, not set: this firmware has neither. SAVE puts the
 * row picked (output, mode, call and name) into the first empty MEMORY
 * channel.
 *
 * The answer's memory (about 1.2 KB) is taken when the page opens and
 * given back when it closes, as is the card job's (rptdir_file.h). The
 * return key and EXIT go back to where it was opened from. */
#ifndef RPTDIR_UI_H
#define RPTDIR_UI_H

#include "lvgl.h"

void rptdir_ui_build(lv_obj_t *root, int top, void (*exit)(void));
void rptdir_ui_update(void);            /* often, while the page is open */
void rptdir_ui_closed(void);            /* the page's @root deleted: the memory given back */
void rptdir_ui_dial(int steps);         /* MULTI: the row picked */

#endif
