/* The WEATHER page's radar view (wx_radar_ui.c): the US radar mosaic round
 * the radio, over the page while it is open. The picture comes from the
 * National Weather Service over a checked link (app/net_get.h), only while
 * this view is open: at its opening, at a touch of NEARER, WIDER or US, and
 * every WXR_UI_AGAIN_MS. All its memory is taken at the opening and given
 * back at the close. The gui task, all of it. Wi-Fi and the screen only. */
#ifndef WX_RADAR_UI_H
#define WX_RADAR_UI_H

#include <stdint.h>
#include "lvgl.h"

#define WXR_UI_AGAIN_MS 300000          /* a new picture while it stays open */
#define WXR_UI_RETRY_MS 30000           /* after one that did not come */

/* the view over @root under the title bar (@top): 0, or -1 no memory */
int wx_radar_ui_open(lv_obj_t *root, int top);
int wx_radar_ui_is_open(void);
/* every pass while it is open. @link: the one connection is free; @joined
 * Wi-Fi; @utc Unix seconds, 0 not known */
void wx_radar_ui_update(int link, int joined, uint32_t utc);
/* closed: a fetch under way let go, the memory back */
void wx_radar_ui_close(void);
/* the page is going (its root with it): as wx_radar_ui_close, the objects left */
void wx_radar_ui_gone(void);
/* one line for the console */
void wx_radar_ui_say(void);

#endif
