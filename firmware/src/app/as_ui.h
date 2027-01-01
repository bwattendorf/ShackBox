/* AllStar's view (as_ui.c) of MENU > DV > NET VOICE, over that page
 * (net_voice_ui.c): the link, the nodes the operator calls, CALL and END,
 * and SETUP (the node number, its password, ON / OFF) kept in the card's
 * ALLSTAR.TXT (allstar.h). The PTT talks to the network while linked and
 * nothing goes on the air (as_run.h). The password is typed on the radio
 * alone (ui/secret_kbd.h) and never shown. docs/ALLSTAR.md. */
#ifndef AS_UI_H
#define AS_UI_H

#include "lvgl.h"

void as_ui_open(lv_obj_t *root, int top);
int as_ui_is_open(void);
void as_ui_update(void);
int as_ui_back(void);                   /* EXIT: 1 if a view here closed */
void as_ui_closed(void);                /* the page went: its objects with it */
int as_ui_saving(void);                 /* the card's file being written: cfg_file.h is ours */
/* the view, just opened, on its SETUP once the card's file is read (SET >
 * App Settings, menu_nav.h), and whether it is still going there or on it */
void as_ui_setup(void);
int as_ui_in_setup(void);

#endif
