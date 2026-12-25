/* MENU > DIGITAL > DSC (dsc_ui.c): marine Digital Selective Calling,
 * receive only (docs/MANUAL.md). Opening the page tunes the radio to a DSC
 * calling/distress frequency (2187.5 kHz at first, USB) and starts the
 * decoder (dsc_rx.h); closing it stops the decoder and puts the radio back
 * on the frequency and mode it had (if the page tuned it).
 *
 * The list: the newest call first, a row each (UTC, format, sender MMSI,
 * the nature of a distress or the category). A touch on a row, or MULTI
 * and the READ key, opens the call whole: its format, who it is from and
 * to, the nature of distress, position and time, telecommands, the raw
 * message and the end-of-sequence.
 *
 * Keys:
 *   CHAN    the next DSC frequency (2187.5, 4207.5, 6312, 8414.5, 12577,
 *           16804.5 kHz USB, and VHF channel 70 FM); refused where the
 *           radio cannot
 *   SAVE    the calls to \SHACKBOX\DSC\DSC.TXT (on at start)
 *   READ    the call picked, whole; LIST back to the list
 * BACK closes the reader first. Nothing here keys or transmits. */
#ifndef DSC_UI_H
#define DSC_UI_H

#include "lvgl.h"

void dsc_ui_build(lv_obj_t *root, int top, void (*exit)(void));
void dsc_ui_update(void);               /* often, while the page is open */
void dsc_ui_closed(void);               /* the page's @root deleted: decoding stops, the radio back */
void dsc_ui_dial(int steps);            /* MULTI: the call picked */
int dsc_ui_back(void);                  /* BACK: 1 if the reader closed first */

#endif
