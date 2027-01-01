/* The PICTURE page (pic_ui.c), MENU > DV > PICTURE: D-STAR pictures (pic.h).
 *
 *   LIVE      the picture coming in, drawn part by part, and what is said of it
 *   HISTORY   those kept, six at a time
 *   VIEWER    one of them, or a RAW file's sidecar; its zoom
 *   SEND      one made ready to go out, as it will be received; its key sends
 *             it (app/dv_send.c DVS_PIC, bench-locked), STOP while it does
 *
 * Only a touch on SEND's key sends: the dial and MULTI pick, and MULTI's
 * push does nothing there. Leaving SEND, or the page, does not stop it: a strip
 * on every other page says how much has gone, with its STOP; tuning, another
 * mode and Transmit OFF end it (dv_send.c). */
#ifndef PIC_UI_H
#define PIC_UI_H

#include "lvgl.h"

void pic_ui_build(lv_obj_t *root, int top, void (*exit)(void));
void pic_ui_update(void);               /* often, while the page is open */
void pic_ui_strip(void);                /* every turn, any page: the strip, and the end of one sent */
int pic_ui_shown(void);                 /* the page is open */
void pic_ui_closed(void);               /* the page's @root deleted */
void pic_ui_dial(int steps);            /* the MAIN dial, MULTI: the file picked */
void pic_ui_push(void);                 /* MULTI pressed: HISTORY, the picture picked, its zoom */
int pic_ui_back(void);                  /* EXIT: 1 if it closed a view */

#endif
