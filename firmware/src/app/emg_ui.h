/* MENU > FIELD > EMERGENCY (emg_ui.c): the radio as an ARES / go-kit
 * receiver, docs/EMERGENCY_MODE.md. Receive and logging only: nothing
 * here keys, asks for transmit or changes a transmit setting.
 *
 *   EMERGENCY MODE?                       (first, over the page: nothing
 *   Loads your nets from EMNETS.CSV ...    changes until CONFIRM; CANCEL,
 *   [ CANCEL ]          [ CONFIRM ]        EXIT or 10 s cancel)
 *
 *   4 nets   15:53:00Z GPS               [TUNE ]
 *   ARES VHF  146.940000 FM T100.0 -0.600 [LOG  ]
 *   ...                                   [KIND ]
 *   Battery 7.40 V, 0.42 A out             CHECK-IN
 *   About 5 h 20 min left
 *   Log 3, 3 on the card: N0CALL CHECK-IN  [ <- ]
 *
 * Confirmed, it dims the screen (and turns the screen saver on), loads
 * the operator's EMNETS.CSV and EMBATT.CSV, and logs check-ins and
 * messages with the GPS's time to EMLOG.TXT and EMLOG.ADI. MULTI picks a
 * net, MULTI pushed or TUNE tunes it (receive). Leaving the page puts the
 * backlight, the screen saver and the frequency and mode back. */
#ifndef EMG_UI_H
#define EMG_UI_H

#include "input.h"
#include "lvgl.h"

/* @by_key: opened by the quick presses (its CANCEL closes the menu, not
 * back to where it was opened from) */
void emg_ui_build(lv_obj_t *root, int top, void (*exit)(void), void (*close)(void), int by_key);
void emg_ui_update(void);               /* often, while it is open */
void emg_ui_dial(int steps);            /* MULTI: the net picked */
void emg_ui_push(void);                 /* MULTI pushed: tune it */
int emg_ui_back(void);                  /* EXIT: 1 if the confirm screen took it (CANCEL) */
void emg_ui_closed(void);               /* @root deleted: everything put back */

/* Every input, before the screen's (radio_ui_input): the quick presses
 * of SET > Function > Emergency Key. 1 when taken. */
int emg_ui_key(const struct input_event *e);

#endif
