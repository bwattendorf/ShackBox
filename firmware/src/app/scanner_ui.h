/* SCAN > SCANNER (scanner_ui.c): the scanner's page, and the scanner while
 * it runs (scanner.h; docs/SCANNER.md). Receive only: nothing here keys or
 * transmits; it only tunes (radio_request) and listens.
 *
 *   SCANNING                                                 [SOURCE]
 *   County Fire Disp                                    [SCANNER.CSV]
 *   155.475000 MHz  FM  FIRE  PRI                    [2 OFF: ALL ON]
 *   TG 100 from 1234567                              (digital, when decoded)
 *   [FIRE] [POLICE] [EMS] [WX] ...                    (groups on / off)
 *   Heard: 14:46:55 155.475 FIRE County Fire Disp 12 s
 *   [STOP] [HOLD] [SKIP] [LOCKOUT] [UNLOCK 2]                  [return]
 *
 * Opening the page takes what SOURCE says, \SHACKBOX\CONFIG\SCANNER.CSV at
 * first (with none, the memory channels in FM, AM and the digital modes),
 * and starts the scan. SOURCE's keys: the list, the memories, a band typed,
 * the built-in sets (scanner_sets.h), and ADD: a channel into the list.
 * Leaving the page leaves it running: a chip in the status bar shows it
 * ("SCANNER", or the channel's name on a signal); a touch on it, or any
 * key on the main screen, stops it. Stopped, its heap block is given back
 * (the log written first). The groups turned off and the lockouts are
 * kept in the settings (scanner.h scanner_saved) and put back at the next
 * start, on the same list.
 * A call the decoder flags encrypted is not decoded: "ENCRYPTED" and on. */
#ifndef SCANNER_UI_H
#define SCANNER_UI_H

#include "lvgl.h"

void scanner_ui_build(lv_obj_t *root, int top, void (*exit)(void));
void scanner_ui_update(void);           /* often, while the page is open */
void scanner_ui_closed(void);           /* the page's @root deleted */

/* the scanner itself, from scan_ui.c (the gui task) */
void scanner_ui_poll(void);
int scanner_ui_running(void);
int scanner_ui_hopping(void);           /* ... and on no signal, nor held */
void scanner_ui_stop(void);

#endif
