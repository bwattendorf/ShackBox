/* The NAVTEX receive page (navtex_ui.c), for MENU's DIGITAL list. While it
 * is open the radio decodes NAVTEX (SITOR-B: CCIR 476 FEC, 100 baud,
 * 170 Hz shift; ITU-R M.476-5, M.540-2) from the receive audio (dig_rx.h,
 * shackbox-modes' decoder) and the live text runs along under a waterfall
 * of 0 to 1.5 kHz with the two tones marked.
 *
 * Keys:
 *   TUNE    518 kHz (international), 490 kHz (national), 4209.5 kHz: the
 *           radio to USB, 1 kHz under, so the tones sit at 915 / 1085 Hz
 *   MSGS    the messages heard (navtex_rx.h): a list (B1 station, B2 kind,
 *           B3B4 serial) and the one picked; MULTI picks, a touch on the
 *           text pages down
 *   FILTER  stations and kinds to hide; A, B, D, L and serial 00 are never
 *           hidden (M.540-2 § 2.1.2), and how much is hidden is shown
 *   AUTO    AUTO SAVE to \IC-705\NAVTEX\ (on at start)
 *   SAVE    (MSGS) the message picked to the card; CLEAR (else) the live text
 * A touch on the waterfall, or MULTI (10 Hz a step) outside MSGS, moves
 * the centre between the tones. Receive only. */
#ifndef NAVTEX_UI_H
#define NAVTEX_UI_H

#include "lvgl.h"

void navtex_ui_build(lv_obj_t *root, int top, void (*exit)(void));
void navtex_ui_update(void);            /* often, while the page is open */
void navtex_ui_closed(void);            /* the page's @root deleted: decoding stops */
void navtex_ui_dial(int steps);         /* MULTI turned */
int navtex_ui_back(void);               /* BACK: 1 if a view closed first */

#endif
