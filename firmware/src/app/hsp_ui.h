/* SET > Hotspot Passwords (#267): the DMR networks' passwords in one place,
 * each with its own server, in HOTSPOT.TXT on the card (hs_card.h
 * hs_card_pass_put), and the way to EchoLink's and AllStar's. SERVER
 * picks one from DVDIR.BIN's list, or is typed. It links nothing and keys
 * nothing: USE sets DV GW's NET, SERVER and PORT only, and TEST, when it
 * is touched, logs in far enough to see the password taken or refused and
 * out again (hs_login.h). */
#ifndef HSP_UI_H
#define HSP_UI_H
#include "lvgl.h"
/* @voice: opens NET VOICE, where EchoLink and AllStar keep theirs */
void hsp_ui_build(lv_obj_t *root, int top, void (*exit)(void), void (*voice)(void));
void hsp_ui_update(void);
void hsp_ui_closed(void);
#endif
