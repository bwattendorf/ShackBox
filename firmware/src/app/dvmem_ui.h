/* MENU > DV > DV MEMORY (dvmem_ui.c): the repeaters of \SHACKBOX\CONFIG\RPT.CSV (rpt.h),
 * read when the page opens, six rows a page: name, R1 (or FM), the
 * output frequency, and the group (or, with NEAR, the distance).
 *
 * A touch picks a repeater, a second touch on it (or USE, or MULTI
 * pushed) uses it: for DV, R1 and R2 are set from it and UR to CQCQCQ
 * (MENU > DV > CS's settings), and the receiver is tuned to its output in DV
 * (FM for an FM one), as MEMORY tunes; the menu closes. Receive only:
 * nothing transmits. MAIN or MULTI moves the choice; the arrows a page.
 * GROUP shows one group at a time (ALL, then each group in the file's
 * order); NEAR, with a GPS fix and positions in the file, orders them by
 * distance, nearest first. No file: "No RPT.CSV on the card". */
#ifndef DVMEM_UI_H
#define DVMEM_UI_H

#include "lvgl.h"

/* the page under @root's title bar (@top high); @exit on its return key,
 * @done once the radio is tuned to a repeater */
void dvmem_ui_build(lv_obj_t *root, int top, void (*exit)(void), void (*done)(void));
void dvmem_ui_update(void);
void dvmem_ui_closed(void);
void dvmem_ui_dial(int steps);          /* the choice, @steps rows */
void dvmem_ui_push(void);               /* USE */

#endif
