/* P25 TRUNK's screen (p25t_ui.c): the system, who is talking, and recent
 * trunking events, on the kit's page (apps/kit/kit_page.h). RECEIVE ONLY:
 * while the page is open the follower reads the control channel off the
 * 12.5 kHz discriminator and every keying is refused (p25t_run.h). HOLD
 * follows only the active talk group, LOCK locks it out (RAM only), CLEAR
 * drops the run-time holds and the list, RELOAD reads TRUNK.CSV again.
 * Nothing here keys or transmits. See docs/MANUAL.md. */
#ifndef P25T_UI_H
#define P25T_UI_H

#include "lvgl.h"

void p25t_ui_build(lv_obj_t *root, int top, void (*exit)(void));
void p25t_ui_update(void);
void p25t_ui_closed(void);

#endif
