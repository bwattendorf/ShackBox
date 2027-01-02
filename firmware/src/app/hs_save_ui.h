/* DV GW > SAVED (#268): the saved hotspot setups (hs_save.h), a touch to
 * choose, USE to take one, SAVE the setup of now under a name, DELETE with a
 * second touch. Over DV GW's page (hotspot_ui.c). It links nothing itself
 * and never changes what is transmitted. */
#ifndef HS_SAVE_UI_H
#define HS_SAVE_UI_H
#include "lvgl.h"
void hs_save_ui_open(lv_obj_t *root, int top, int h);
void hs_save_ui_update(void);           /* the page's tick */
int hs_save_ui_is_open(void);
int hs_save_ui_back(void);              /* EXIT: 1 it was open, and is closed */
void hs_save_ui_closed(void);           /* the page under it goes */
#endif
