/* The D-STAR auto reply on the screen (dv_send_ui.c): the DV A-RPLY
 * page's REPLY TX key and its line, and the badge on every screen while it
 * is ON. dv_send.h has the rules. */
#ifndef DV_SEND_UI_H
#define DV_SEND_UI_H

#include "lvgl.h"

/* the gui task, every 100 ms: "AUTO REPLY ON" at the top of every screen
 * while armed, gone when it is OFF */
void dv_send_badge(void);

/* the DV A-RPLY page (dv_reply_ui.c): the key at @x, @y in @root and its
 * line beside it; the key arms it (a touch: this one) or turns it OFF */
void dv_send_ui_build(lv_obj_t *root, int x, int y);
void dv_send_ui_update(void);           /* often, while the page is open */
void dv_send_ui_closed(void);           /* @root deleted */

#endif
