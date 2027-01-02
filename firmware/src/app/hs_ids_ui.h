/* DV GW > SETUP > LINKS > IDs (#291): the call signs by DMR ID on the card
 * (IDS.BIN): how many, the list's date, and MAKE, which makes it from the
 * USER.CSV you downloaded from RadioID.net and copied to the card
 * (ids_make.h), with its progress and CANCEL. Over SETUP (hotspot_ui.c).
 * It fetches nothing. Closed, the work goes on; the page shows it again. */
#ifndef HS_IDS_UI_H
#define HS_IDS_UI_H
#include "lvgl.h"
void hs_ids_ui_open(lv_obj_t *root, int top, int h);
void hs_ids_ui_update(void);            /* the page's tick */
int hs_ids_ui_back(void);               /* EXIT: 1 it was open, and is closed */
void hs_ids_ui_closed(void);            /* the page under it goes */
#endif
