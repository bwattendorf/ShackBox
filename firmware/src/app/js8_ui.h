/* The JS8 screen (js8_ui.c) of the card app JS8.BIN (apps/js8/js8_app.c),
 * started from MENU 2 > DIGITAL > JS8 (app_go.h). Plain LVGL, English only
 * (the app has none of ShackBox's language tables). While it shows, the
 * app's js8 task runs the receiver (js8_rx.h); each slot's frames are
 * listed, the newest at the bottom: the time, SNR, tone 0's audio Hz and
 * the text (a message's last frame with the whole message). Keys: SPEED
 * (Normal 15 s, Fast 10 s, Turbo 6 s, Slow 30 s), OFFSET (TX tone 0 back to
 * 1500 Hz; MULTI moves it 10 Hz a step), CLEAR, TX (a typed message sent a
 * frame a slot: js8_tx.h, NOT bench-tested, locked until its bench check),
 * STOP (ends a message being sent), EXIT (back to ShackBox). Slots need the
 * GPS's UTC time.
 *
 * Our JS8 (ported from JS8Core, MIT) decodes our own and JS8Core's frames
 * on a PC; NOT tried on the air or against other JS8 programs. The status
 * line says whether the JSC dictionary is loaded (js8_dict.h); without it
 * JSC text frames show as not readable. */
#ifndef JS8_UI_H
#define JS8_UI_H

#include "lvgl.h"

void js8_ui_build(lv_obj_t *root, int top, void (*exit)(void));
void js8_ui_update(void);               /* often (the gui task's tick) */
void js8_ui_closed(void);               /* leaving: receiving and sending stop */
void js8_ui_dial(int steps);            /* MULTI turned: the TX offset */

#endif
