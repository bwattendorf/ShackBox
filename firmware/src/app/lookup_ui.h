/* SET > Function > Lookup Logins: the QRZ and HamQTH logins of LOOKUP.TXT
 * (lookup_net.h) typed on the radio, over the page. It says which are there
 * and never shows one: a password is stars as it is typed, but for SHOW. */
#ifndef LOOKUP_UI_H
#define LOOKUP_UI_H

#include "lvgl.h"

void lookup_ui_open(lv_obj_t *root, int top);
int lookup_ui_back(void);               /* EXIT: the keyboard, then the panel closed: 1; 0 nothing open */
void lookup_ui_closed(void);            /* the page went, and this with it */

#endif
