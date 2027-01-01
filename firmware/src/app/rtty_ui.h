/* The RTTY receive page (rtty_ui.c), a tile of MENU > DIGITAL. While it is
 * open the radio decodes RTTY (ITA2, FSK) from the receive audio
 * (dig_rx.h) and the text runs along under a waterfall of 0 to 3 kHz with
 * the mark (amber) and space (cyan) tones marked. A touch on the waterfall
 * (snapped to the signal near it) or MULTI (10 Hz a step) moves the mark.
 * Keys: SHIFT 170/200/425/850 Hz, BAUD 45.45/50/75, REV (space below mark),
 * UOS (unshift on space), CLEAR. Receive only. */
#ifndef RTTY_UI_H
#define RTTY_UI_H

#include "lvgl.h"

void rtty_ui_build(lv_obj_t *root, int top, void (*exit)(void));
void rtty_ui_update(void);              /* often, while the page is open */
void rtty_ui_closed(void);              /* the page's @root deleted: decoding stops */
void rtty_ui_dial(int steps);           /* MULTI turned: the mark */

#endif
