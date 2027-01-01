/* EchoLink's view (el_ui.c) of MENU > DV > NET VOICE, over that page
 * (net_voice_ui.c): the contact and what the other station says of itself,
 * the stations the operator calls or has looked for, FIND and END, and
 * SETUP (call sign, name, place, password, ON / OFF) kept in the card's
 * ECHOLINK.TXT (echolink.h). The PTT talks to EchoLink from a touch on a
 * station until END and nothing goes on the air (el_run.h). The password is
 * typed on the radio alone (ui/secret_kbd.h) and never shown. */
#ifndef EL_UI_H
#define EL_UI_H

#include "lvgl.h"

void el_ui_open(lv_obj_t *root, int top);
int el_ui_is_open(void);
void el_ui_update(void);
int el_ui_back(void);                   /* EXIT: 1 if a view here closed */
void el_ui_closed(void);                /* the page went: its objects with it */
int el_ui_saving(void);                 /* the card's file being written: cfg_file.h is ours */
/* the view, just opened, on its SETUP once the card's file is read (SET >
 * App Settings, menu_nav.h), and whether it is still going there or on it */
void el_ui_setup(void);
int el_ui_in_setup(void);

#endif
