/* The PICTURE page (pic_ui.c), MENU > PICTURE: D-STAR pictures, receive
 * only (pic.h).
 *
 *   LIVE      the picture coming in, drawn part by part, and what is said of it
 *   HISTORY   those kept, six at a time
 *   VIEWER    one of them, or a RAW file's sidecar; its zoom
 *
 * Nothing here transmits. */
#ifndef PIC_UI_H
#define PIC_UI_H

#include "lvgl.h"

void pic_ui_build(lv_obj_t *root, int top, void (*exit)(void));
void pic_ui_update(void);               /* often, while the page is open */
int pic_ui_shown(void);                 /* the page is open */
void pic_ui_closed(void);               /* the page's @root deleted */
void pic_ui_dial(int steps);            /* the MAIN dial, MULTI: the file picked */
void pic_ui_push(void);                 /* MULTI pressed: HISTORY, the picture picked, its zoom */
int pic_ui_back(void);                  /* EXIT: 1 if it closed a view */

#endif
