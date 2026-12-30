/* The CW receive page (cw_ui.c), for MENU's DIGITAL list. While it is open
 * the radio decodes CW from the receive audio (dig_rx.h) and the text runs
 * along under a waterfall of 0 to 1.5 kHz with the decoder's pitch marked
 * (red). The info line: the sender's speed as judged, the pitch, the
 * tone's S/N with a bar. AUTO follows the strongest tone; a touch on the
 * waterfall (snapped to the signal near it) or MULTI (10 Hz a step) sets
 * the pitch and locks it. CLEAR empties the text. COACH opens the contact
 * coach under it (cw_coach_ui.h); its keys alone can send, by the KEYER's
 * way out (kmem.h). */
#ifndef CW_UI_H
#define CW_UI_H

#include "lvgl.h"

void cw_ui_build(lv_obj_t *root, int top, void (*exit)(void));
void cw_ui_update(void);                /* often, while the page is open */
void cw_ui_closed(void);                /* the page's @root deleted: decoding stops */
void cw_ui_dial(int steps);             /* MULTI turned: the pitch */
/* before the page opens (a mode label touched, autoid.h): the pitch on
 * @hz (kept in range) and LOCKed there, as a touch on the waterfall does */
void cw_ui_tune(int hz);
int cw_ui_pitch(void);                  /* the pitch now */

#endif
