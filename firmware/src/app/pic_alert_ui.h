/* Picture alert on the screen (pic_alert_ui.c): a D-STAR picture is coming
 * in while another page is open (pic_alert.h says when that is so).
 *
 *   the small picture  at the right of the main screen, drawn as its parts
 *                      come: who sends it, how much is here; a touch opens
 *                      MENU > DV > PICTURE, its x closes it; gone PA_STAY_MS after
 *                      the end
 *   the mark           "PIC" on the status bar, on any page, until PICTURE
 *                      is opened; a touch opens it
 *   the beep           one short note when it begins, two rising ones when
 *                      it is whole, a low one when parts are missing; in the
 *                      speaker, over the voice (alert_tone.h)
 *
 * SET > Function > Picture Alert: ON, NO BEEP, OFF. Nothing with PICTURE's
 * CAPTURE OFF: no picture is taken then. NEVER TRANSMITS. The GUI task. */
#ifndef PIC_ALERT_UI_H
#define PIC_ALERT_UI_H

#include "lvgl.h"

void pic_alert_update(lv_obj_t *screen);        /* every turn; @screen the radio's own */

#endif
