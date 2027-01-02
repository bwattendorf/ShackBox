/* SET > Time Set > NTP Function: ON or OFF, the server (one of the list, or a
 * name typed), and how the last question ended (qso_ntp.h). Over the page's
 * list; a touch on its row opens it. No server is chosen for the owner, and
 * nothing is asked while it is OFF. */
#ifndef NTP_UI_H
#define NTP_UI_H

#include "lvgl.h"

void ntp_ui_open(lv_obj_t *root, int top);
int ntp_ui_is_open(void);
int ntp_ui_back(void);                  /* EXIT: 1 it was open, and is closed */
void ntp_ui_closed(void);               /* the page under it goes */
/* the row's value in the list: OFF, how old the time is, or what is missing */
void ntp_ui_value(char *t, int size);

#endif
