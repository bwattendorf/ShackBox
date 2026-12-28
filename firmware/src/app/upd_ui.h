/* SET > Online Update (upd_ui.c): ShackBox's update over Wi-Fi from
 * shackbox.app, by the operator's touch only (no background check):
 * CHECK fetches the signed manifest and shows what it offers and its
 * notes; DOWNLOAD fetches every file to a temporary name and checks it
 * against the manifest; INSTALL swaps them in and restarts; GO BACK puts
 * the kept previous version back and restarts. What it shows and allows
 * is upd_view.c's; the work is upd_run.c's, in the task that owns the
 * card. Refused while keyed, while Transmit is ON, on a low battery. */
#ifndef UPD_UI_H
#define UPD_UI_H

#include "lvgl.h"

/* the page under @root's title bar (@top high); @exit: the return key */
void upd_ui_build(lv_obj_t *root, int top, void (*exit)(void));
void upd_ui_update(void);
void upd_ui_watch(void);                 /* every turn of the screen, whatever page is open */               /* often, while it is open */
void upd_ui_closed(void);               /* @root deleted */

#endif
