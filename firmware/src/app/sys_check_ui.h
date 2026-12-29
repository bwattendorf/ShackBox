/* SET > System Check: the page (sys_check_ui.c, sys_check.h). A line for
 * each part, drawn again each second, and BUG REPORT (bug_card.h), which
 * writes these lines too. */
#ifndef SYS_CHECK_UI_H
#define SYS_CHECK_UI_H

#include "lvgl.h"

void sys_check_ui_build(lv_obj_t *root, int top, void (*exit)(void));
void sys_check_ui_update(void);
void sys_check_ui_closed(void);

#endif
