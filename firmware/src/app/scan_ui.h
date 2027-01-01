/* The SCAN page (scan_ui.c), MENU > RADIO > SCAN, and the scan itself (scan.h)
 * while it runs.
 *
 *                             SCAN
 *   [ PROGRAM SCAN   144.000 - 148.000 MHz, 20 kHz FM ]
 *   [ MEMORY SCAN    3 channels                       ]
 *   RESUME  [ ON ]   on after a signal ends; OFF: ends on it
 *                                                    [return]
 *
 * PROGRAM scans the band the radio is on (the band key's range) in its
 * mode and tuning step; on GENE, outside the bands, the scope's window.
 * MEMORY goes along the memory channels that hold one, each in its mode.
 * Either starts at once and closes the menu; a chip in the status bar
 * says it is scanning ("SCAN" amber, "HOLD" on a signal). A touch on the
 * chip, any key, or the MAIN dial stops it, where it is. The squelch
 * decides: turn SQL up until the noise is quiet first. */
#ifndef SCAN_UI_H
#define SCAN_UI_H

#include "lvgl.h"

void scan_ui_build(lv_obj_t *root, int top, void (*exit)(void), void (*done)(void));
void scan_ui_update(void);              /* often, while the page is open */
void scan_ui_closed(void);              /* the page's @root deleted */

/* the scan itself, from radio_ui.c (the gui task) */
void scan_ui_poll(void);                /* often: drives the scan and its chip */
int scan_ui_running(void);
void scan_ui_stop(void);

#endif
