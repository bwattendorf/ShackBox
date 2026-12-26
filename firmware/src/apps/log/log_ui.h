/* LOG.BIN's page: the one logbook, newest first, a screen at a time. The
 * GUI task draws from the card driver's snapshot (log_card.h). */
#ifndef LOG_UI_H
#define LOG_UI_H

#include "lvgl.h"

void log_ui_build(lv_obj_t *root, int top, void (*exit)(void));
void log_ui_update(void);
void log_ui_closed(void);
void log_ui_main(int steps);            /* MAIN dial: scroll */
int log_ui_back(void);                  /* EXIT: 0 (no sub-view), the app leaves */

#endif
