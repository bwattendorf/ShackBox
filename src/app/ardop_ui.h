/* MENU > DIGITAL > ARDOP (ardop_ui.c, app/ardop.h): ARDOP's ARQ session.
 * Opening the page starts the session task (receive only); closing it
 * ends a session in order and the task with it.
 *
 * CALL opens a keyboard for the station to call ("CALL" or "CALL-SSID");
 * BW steps the bandwidth asked (200, 500, 1000, 2000 Hz); CONNECT calls
 * it (the operator's touch: Transmit ON, the bench lock off; each frame
 * then through tx_guard, 240 an hour in the session); again while a
 * session runs it is DISCONNECT (DISC, then the closing CW ID). STOP ends
 * everything at once without the ID: the page says to identify by hand.
 *
 * The page shows the state (idle, calling, connected, ending), who
 * answered, the bandwidth, the frames heard and sent, the last frame's
 * quality and SNR, on the air or not, whether the 240-an-hour limit is
 * on, and the last refusal. Nothing here keys but ardop.c's CONNECT,
 * DISCONNECT and STOP. */
#ifndef ARDOP_UI_H
#define ARDOP_UI_H

#include "lvgl.h"

void ardop_ui_build(lv_obj_t *root, int top, void (*exit)(void));
void ardop_ui_update(void);
void ardop_ui_closed(void);

#endif
