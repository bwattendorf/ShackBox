/* The PSK receive page (psk_ui.c), for MENU's DIGITAL list: PSK31 and
 * PSK63 (BPSK, Varicode; psk_dec.c) from the receive audio (dig_rx.h). The
 * text runs along under a waterfall of 0 to 3 kHz with the carrier marked
 * (amber, where the AFC has it). A touch on the waterfall (snapped to the
 * signal near it) or MULTI (2 Hz a step) tunes. Keys: MODE PSK31/PSK63,
 * AFC ON/OFF, SQL (squelch, phase quality 0/15/30/50/70 %), CLEAR. The
 * info line: mode, carrier, phase quality, IMD (read on the sender's idle).
 * TX: a line typed and sent in the page's mode at the carrier
 * (psk_tx.h: NOT bench-tested, locked, and refused while the ARM's
 * transmit audio is compiled off). */
#ifndef PSK_UI_H
#define PSK_UI_H

#include "lvgl.h"

#define PSK_UI_31 0                     /* = PSK_DEC_31 */
#define PSK_UI_63 1                     /* = PSK_DEC_63 */
#define PSK_UI_125 2                    /* = PSK_DEC_125 */

void psk_ui_build(lv_obj_t *root, int top, void (*exit)(void));
void psk_ui_update(void);               /* often, while the page is open */
void psk_ui_closed(void);               /* the page's @root deleted: decoding stops */
void psk_ui_dial(int steps);            /* MULTI turned: the carrier */

#endif
