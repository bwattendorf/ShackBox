/* The DV REPEATER MONITOR page (dv_rpt_ui.c), SET > DV Repeater Monitor
 * Set: listen to a repeater's input, receive only.
 *
 *                       DV REPEATER MONITOR
 *   Input shift  [-600k] [+600k] [-1.6M] [+1.6M] [-5M] [+5M]
 *   Output       145.250.00   (the frequency tuned)
 *   Input        144.650.00
 *               [ LISTEN INPUT ]
 *   Receiving on the input
 *   Receive only. Leaving the page tunes back to the output.   [return]
 *
 * LISTEN INPUT tunes the receiver to the output + the shift (the mode
 * kept), as stock's repeater monitor listens to the input; touched again,
 * or the page left, back to the output. The shift is kept in the
 * settings (dv_rpt_shift). From a code plug channel (cp_tune.h) it goes
 * back to that channel. Open705 keeps no duplex or offset with a
 * channel, so the shift is this page's own. */
#ifndef DV_RPT_UI_H
#define DV_RPT_UI_H

#include "lvgl.h"

void dv_rpt_ui_build(lv_obj_t *root, int top, void (*exit)(void));
void dv_rpt_ui_update(void);            /* often, while it is open */
void dv_rpt_ui_closed(void);            /* @root deleted: back to the output */

#endif
