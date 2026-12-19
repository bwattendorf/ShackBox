/* The DV AUTO REPLY page (dv_reply_ui.c), MENU page 2 > DV A-RPLY.
 *
 *                          DV AUTO REPLY
 *   Auto Reply  [ OFF ] [ ON ] [ VOICE ] [ POSITION ]
 *   [REPLY TX]  OFF (this session only; needs Transmit ON, a touch)
 *   Calls to N0CALL in the RX HISTORY: 2
 *     W1AW    /705   via W1AW  B    145.250   12 min ago
 *     ...
 *                                                         [return]
 *
 * Stock answers a call addressed to our call (its UR is MY) by sending
 * our call, a recorded voice or our position. The choice is kept
 * (settings.dv_reply); REPLY TX (dv_send_ui.c, dv_send.h) arms "ON" for
 * this session only, with the operator at the radio, behind its bench
 * lock; VOICE and POSITION send nothing. Also useful: the calls
 * that would have been answered, from the RX HISTORY (dv_reply_due), so
 * the operator sees who called. */
#ifndef DV_REPLY_UI_H
#define DV_REPLY_UI_H

#include "lvgl.h"

void dv_reply_ui_build(lv_obj_t *root, int top, void (*exit)(void));
void dv_reply_ui_update(void);          /* often, while it is open */
void dv_reply_ui_closed(void);          /* @root deleted */

#endif
