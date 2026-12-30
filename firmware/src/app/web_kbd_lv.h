/* The web keyboard on the screen (web_kbd_lv.c), in the gui task: finds
 * the focused text field for web_kbd.h (the entry popup, ui/entry.h, when
 * one is open; else the on-screen keyboard shown, lv_keyboard, and its
 * text area), and shows "WEB KBD" at the top right while a page is
 * connected and a field is open, with its notes.
 *
 * An on-screen keyboard's Enter (its OK: LV_EVENT_READY) is given to it
 * from the web only when the page that made it marked it with
 * web_kbd_enter_ok(): its READY sends nothing on the air (a setting, a
 * call sign, a password). The transmit lines (PSK, RTTY, Olivia, Hell)
 * are never marked (tools/test_tx_paths.py checks): their OK stays the
 * operator's touch. */
#ifndef WEB_KBD_LV_H
#define WEB_KBD_LV_H

#include <stdint.h>
#include "lvgl.h"

/* the mark, on the lv_keyboard itself: it goes when the keyboard does */
#define WEB_KBD_ENTER_OK_FLAG LV_OBJ_FLAG_USER_4

static inline void web_kbd_enter_ok(lv_obj_t *kb)
{
    lv_obj_add_flag(kb, WEB_KBD_ENTER_OK_FLAG);
}

/* every pass of the gui task's loop, before lv_timer_handler */
void web_kbd_lv_poll(uint32_t now_ms);

#endif
