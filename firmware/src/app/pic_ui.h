/* The PICTURE page (pic_ui.c), MENU > PICTURE: D-STAR pictures, receive
 * only (pic.h).
 *
 *                            PICTURE
 *   RX N0CALL /705: 1.2 kB data, kept                         [  VIEW  ]
 *   Icom's picture format is not documented: data kept raw    [CAPTURE ]
 *   what came of the last job                                 [  FAST  ]
 *   RAW00003.BIN          raw     2.3 kB                      [   ▲    ]
 *   RAW00002.BIN          raw    68.1 kB                      [   ▼    ]
 *   CAT.JPG               JPEG   41.0 kB                      [TX lock ]
 *                                                             [ return ]
 *
 * The D-STAR receiver keeps every call that carries fast data (CAPTURE
 * FAST; ANY: slow "simple data" too, D-PRS included; OFF: none) as
 * \IC-705\PICTURE\RAWnnnnn.BIN with a sidecar, the page open or not.
 * The picture inside is not taken apart: Icom's framing is not publicly
 * documented, so the page says so. VIEW (or a second touch on a row)
 * shows a RAW file's sidecar, or a JPEG in the folder fitted to the page
 * (baseline only); VIEW again, EXIT or return closes it. A touch on a
 * row, ▲ ▼ or the MAIN dial picks. Sending is not here: TX is locked
 * until the receive side is checked on the bench. */
#ifndef PIC_UI_H
#define PIC_UI_H

#include "lvgl.h"

void pic_ui_build(lv_obj_t *root, int top, void (*exit)(void));
void pic_ui_update(void);               /* often, while the page is open */
int pic_ui_shown(void);                 /* the page is open */
void pic_ui_closed(void);               /* the page's @root deleted */
void pic_ui_dial(int steps);            /* the MAIN dial, MULTI: the file picked */
void pic_ui_push(void);                 /* MULTI pressed: the file picked shown */
int pic_ui_back(void);                  /* EXIT: 1 if it closed the viewer */

#endif
