/* MENU > DIGITAL > ACARS (acars_ui.c): aircraft text messages on the VHF
 * airband, receive only (docs/ACARS.md). Opening the page tunes the radio
 * to the ACARS channel chosen (131.550 MHz at first) in AM and starts the
 * decoder (acars_rx.h); closing it stops the decoder and puts the radio
 * back on the frequency and mode it had (if the page tuned it).
 *
 * The list: the newest message first, a row each (UTC, registration,
 * flight, label, the start of the text; "BCS!" when the block check
 * failed). A touch on a row, or MULTI and the READ key, opens the message
 * whole: its head, when and where, the position as text marked
 * UNCONFIRMED (never on the map), and the text (a touch pages down).
 *
 * Keys:
 *   CHAN    the next ACARS channel (131.550, 131.725, 130.025, 129.125,
 *           130.450, 131.125 MHz), AM; refused where the radio cannot
 *   SAVE    the messages to \SHACKBOX\ACARS\ACARS.TXT (on at start)
 *   READ    the message picked, whole; LIST back to the list
 * BACK closes the reader first. Listening to or keeping airband data is
 * restricted in some countries: the page says so. Nothing here transmits. */
#ifndef ACARS_UI_H
#define ACARS_UI_H

#include "lvgl.h"

void acars_ui_build(lv_obj_t *root, int top, void (*exit)(void));
void acars_ui_update(void);             /* often, while the page is open */
void acars_ui_closed(void);             /* the page's @root deleted: decoding stops, the radio back */
void acars_ui_dial(int steps);          /* MULTI: the message picked */
int acars_ui_back(void);                /* BACK: 1 if the reader closed first */

#endif
