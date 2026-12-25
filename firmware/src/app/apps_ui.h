/* MENU > DIGITAL > APPS (apps_ui.c, apps.h, docs/APPS.md): the apps in
 * \IC-705\APPS, one row each (name, version, size, or why it is
 * refused; more than fit: MULTI); touch one, then START: ShackBox hands the radio to it, and
 * its EXIT brings ShackBox back here, on the same frequency and mode. */
#ifndef APPS_UI_H
#define APPS_UI_H

#include "lvgl.h"

void apps_ui_build(lv_obj_t *root, int top, void (*exit)(void));
void apps_ui_update(void);
void apps_ui_closed(void);
void apps_ui_dial(int steps);           /* MULTI: the app picked; the list moves with it */

#endif
