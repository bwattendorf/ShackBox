/* WWV.BIN's screen (wwv_ui.c): a ShackBox page on the kit's page shell
 * (apps/kit/kit_page.h). It shows the UTC date and time decoded from the
 * WWV/WWVH 100 Hz time code, the daylight-saving and leap-second flags,
 * the UT1 correction, the confidence and the lock state, so the operator
 * can check or set the radio's clock with no GPS and no Wi-Fi. It only
 * DISPLAYS the time; it never changes the radio's clock. Receive only. */
#ifndef WWV_UI_H
#define WWV_UI_H

#include "lvgl.h"

void wwv_ui_build(lv_obj_t *root, int top, void (*exit)(void));
void wwv_ui_update(void);
void wwv_ui_closed(void);
void wwv_ui_dial(int steps);            /* MAIN: fine tune, 100 Hz a step */
void wwv_ui_multi(int steps);           /* MULTI: step through the WWV frequencies */

#endif
