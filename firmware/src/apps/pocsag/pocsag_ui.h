/* MENU > DIGITAL > POCSAG (pocsag_ui.c): pager messages, receive only
 * (docs/POCSAG.md). Opening the page keeps the frequency the radio is on
 * if it was in FM (or a digital voice mode), else tunes DAPNET's amateur
 * paging channel (439.9875 MHz), and puts the radio on the digital modes'
 * receive path there (DMR's: a 12.5 kHz channel, the flat discriminator)
 * for the decoder (pocsag_rx.h), which refuses every keying while the
 * page is open; closing it stops the decoder and puts the radio back on
 * the frequency and mode it had.
 *
 * The list: the newest page first, a row each (UTC, RIC, function, bit
 * rate, the start of the text; "ERR!" when codewords could not be put
 * right). A touch on a row, or MULTI and the READ key, opens the page
 * whole.
 *
 * Keys:
 *   CHAN    the frequency the page found (if it was FM), or DAPNET's
 *   BAUD    ALL (512, 1200 and 2400 side by side), 512, 1200, 2400
 *   RIC     the address filter: a pager address typed, or ALL (empty)
 *   SAVE    the pages to \SHACKBOX\POCSAG\POCSAG.TXT (on at start)
 *   READ    the page picked, whole; LIST back to the list
 * BACK closes the reader first. Listening to paging is not allowed
 * everywhere: the page says so. Nothing here transmits. */
#ifndef POCSAG_UI_H
#define POCSAG_UI_H

#include "lvgl.h"

void pocsag_ui_build(lv_obj_t *root, int top, void (*exit)(void));
void pocsag_ui_update(void);            /* often, while the page is open */
void pocsag_ui_closed(void);            /* the page's @root deleted: decoding stops, the radio back */
void pocsag_ui_dial(int steps);         /* MULTI: the page picked */
int pocsag_ui_back(void);               /* BACK: 1 if the reader closed first */

#endif
