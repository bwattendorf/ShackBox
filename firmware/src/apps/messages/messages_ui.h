/* MESSAGES.BIN's screen (apps/messages/messages_ui.c): a list of saved
 * messages and drafts, a form editor for the ARRL radiogram and the
 * ICS-213 General Message, a read-aloud view, save and delete. It writes
 * forms to the card; it never sends. The gui task, all of it; it is the
 * only caller of the message-text library (shackbox_traffic.h). */
#ifndef MESSAGES_UI_H
#define MESSAGES_UI_H

#include "lvgl.h"

void msg_ui_build(lv_obj_t *root, int top, void (*exit)(void));
void msg_ui_update(void);
void msg_ui_closed(void);
void msg_ui_multi(int steps);           /* MULTI: scroll the list in view */
int msg_ui_back(void);                  /* EXIT: close a view first (1), else leave (0) */

/* the console's "ui open NAME": LIST, RADIOGRAM or ICS; "" names them */
int msg_ui_open(const char *name);
/* the console's "ui page": the view shown now */
const char *msg_ui_page_name(void);

#endif
