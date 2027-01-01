/* SET > Hotspot Passwords (#267): the DMR networks' passwords in one place,
 * each with its own server, in HOTSPOT.TXT on the card (hs_card.h
 * hs_card_pass_put), and the way to EchoLink's and AllStar's. It links
 * nothing and keys nothing: USE sets DV GW's NET and SERVER only. */
#ifndef HSP_UI_H
#define HSP_UI_H
#include "lvgl.h"
/* @voice: opens NET VOICE, where EchoLink and AllStar keep theirs */
void hsp_ui_build(lv_obj_t *root, int top, void (*exit)(void), void (*voice)(void));
void hsp_ui_update(void);
void hsp_ui_closed(void);
#endif
