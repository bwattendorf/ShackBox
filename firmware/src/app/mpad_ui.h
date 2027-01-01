/* The MPAD page (MENU > RADIO > MPAD; mpad_ui.c): the memo pad's MPAD_N memos
 * (mpad.h), newest first, in two columns of five. A touch on a memo tunes
 * the radio to it (receive) and closes the menu; WRITE puts the frequency
 * and mode the radio is on at the top, the oldest dropped; CLEAR empties
 * the pad on a second press within 3 s. */
#ifndef MPAD_UI_H
#define MPAD_UI_H

#include "lvgl.h"

/* the page under @root's title bar (@top high); @exit on its return key,
 * @done once the radio is tuned to a memo */
void mpad_ui_build(lv_obj_t *root, int top, void (*exit)(void), void (*done)(void));
void mpad_ui_update(void);
void mpad_ui_closed(void);

#endif
