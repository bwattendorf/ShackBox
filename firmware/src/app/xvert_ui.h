/* The Transverter page (SET > Function > Transverter; xvert_run.h): the
 * card's list, the frequencies on the air, ACCEPT and OFF. It keys nothing. */
#ifndef XVERT_UI_H
#define XVERT_UI_H
#include "lvgl.h"
void xvert_ui_build(lv_obj_t *root, int top, void (*exit)(void));
void xvert_ui_update(void);
void xvert_ui_closed(void);
void xvert_ui_value(char *t, int size);         /* the row's: OFF, or its name */
#endif
