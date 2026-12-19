/* The Hellschreiber receive page (hell_ui.c), for MENU's DIGITAL list.
 * While it is open the radio receives Feld Hell or FSK Hell from the receive
 * audio (hell_rx.h) at full resolution (14 slots a column), and the picture
 * runs along two lines, each column drawn twice, one copy over the other
 * (hell_strip.h), under a waterfall of 0 to 3 kHz with the tone marked (red;
 * FSK's blank tone green). A touch on the waterfall (snapped to the signal
 * near it; FSK: to the pair) or MULTI (10 Hz a step) sets the tone. Keys:
 * MODE (FELD, FSK: ink low and blank 245 Hz above, as IZ8BLY's FSK-Hell, or
 * FSK-R: ink high), AUTO (the letters stood upright and the slant taken out
 * from the text itself), SLIP (where a column starts, a slot on; turns AUTO
 * off), CONTRAST (of the columns to come), CLEAR, TX (a typed line sent
 * with the page's mode: FSK or FSK-R as FSK Hell with the page's pair,
 * hell_tx.h; FELD as Feld Hell on the page's tone, feld_tx.h, refused
 * while the ARM's transmit audio is compiled off; each NOT bench-tested
 * and locked until its bench check), return. The picture's buffer is taken from the heap when the
 * page opens and given back when it closes. */
#ifndef HELL_UI_H
#define HELL_UI_H

#include "lvgl.h"

void hell_ui_build(lv_obj_t *root, int top, void (*exit)(void));
void hell_ui_update(void);              /* often, while the page is open */
void hell_ui_closed(void);              /* the page's @root deleted: receiving stops */
void hell_ui_dial(int steps);           /* MULTI turned: the tone */
/* the tone (audio Hz, the ink tone for FSK) the page uses from now on: at
 * once if it is open, else when it next opens (hell_ui_build); for a caller
 * that found a Hell signal (the scope's mode labels). The mode is kept. */
void hell_ui_preset(int tone_hz);
int hell_ui_tone(void);                 /* the tone now (the ink tone for FSK) */

#endif
