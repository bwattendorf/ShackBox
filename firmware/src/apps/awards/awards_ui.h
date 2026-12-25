/* AWARDS.BIN's page (kit_page.h): the award counts from the radio's own
 * log, and a key to export the new contacts as ADIF for upload on a PC.
 * The gui task; it reads the counts the card task worked out. */
#ifndef AWARDS_UI_H
#define AWARDS_UI_H

#include "lvgl.h"

void awards_ui_build(lv_obj_t *root, int top, void (*exit)(void));
void awards_ui_update(void);
void awards_ui_closed(void);
void awards_ui_main(int steps);
void awards_ui_multi(int steps);
int awards_ui_back(void);

#endif
