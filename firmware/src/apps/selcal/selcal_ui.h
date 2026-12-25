/* MENU > DIGITAL > SELCAL (selcal_ui.c): aircraft SELCAL (selective
 * calling) alert, receive only (docs/MANUAL.md). The page opens the main
 * receiver's audio and runs the decoder (selcal_rx.h); it keeps the
 * receiver where ShackBox left it (tune with MAIN to the aeronautical
 * channel in AM or USB). Each decoded four-character code is listed,
 * newest first, and the code chosen in \SHACKBOX\CONFIG\SELCAL.TXT raises
 * an alert.
 *
 * Keys: TONES (SELCAL-16 / SELCAL-32), CLEAR (forget the list), EXIT.
 * Airband listening is allowed in the US; in the UK and Germany it is an
 * offence and Japan forbids divulging what is heard: the page says so.
 * Nothing here transmits. The kit page shell (apps/kit/kit_page.h) draws
 * the status bar and the title; build() gets the body and @top. */
#ifndef SELCAL_UI_H
#define SELCAL_UI_H

#include "lvgl.h"

void selcal_ui_build(lv_obj_t *root, int top, void (*exit)(void));
void selcal_ui_update(void);            /* every pass of the gui task */
void selcal_ui_closed(void);            /* the page's root deleted */

#endif
