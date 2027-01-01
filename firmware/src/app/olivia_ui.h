/* The OLIVIA page (olivia_ui.c), a tile of MENU > DIGITAL. While it is open
 * the ft8 task runs Olivia's receiver (olivia_rx.h) in the receivers'
 * work area (FT8 receive gives way until it closes) and the text it reads
 * runs in the box, newest at the bottom. Keys: MODE (8/250, 8/500,
 * 16/500, 32/1000, 4/250, 16/1000: tones / bandwidth), CENTRE (back to
 * 1500 Hz; MULTI moves it 10 Hz a step), CLEAR, TX (a typed line sent in
 * the page's mode and band: olivia_tx.h, NOT bench-tested, locked until
 * its bench check), STOP (ends a line being sent), return. Closing the
 * page stops a line being sent and lets the work area go.
 *
 * Our receiver and transmitter are tested against each other only (the
 * transmitter is our own constant-envelope waveform), not against other
 * Olivia programs. */
#ifndef OLIVIA_UI_H
#define OLIVIA_UI_H

#include "lvgl.h"

void olivia_ui_build(lv_obj_t *root, int top, void (*exit)(void));
void olivia_ui_update(void);            /* often, while the page is open */
void olivia_ui_closed(void);            /* the page's @root deleted: receiving and sending stop */
void olivia_ui_dial(int steps);         /* MULTI turned: the centre */

#endif
