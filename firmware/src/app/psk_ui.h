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

void psk_ui_build(lv_obj_t *root, int top, void (*exit)(void));
void psk_ui_update(void);               /* often, while the page is open */
void psk_ui_closed(void);               /* the page's @root deleted: decoding stops */
void psk_ui_dial(int steps);            /* MULTI turned: the carrier */

/* For other pages (the scope's mode labels): open this page (or, if it is
 * open, retune it) decoding @mode (PSK_UI_31 or PSK_UI_63) with the carrier
 * at @audio_hz in the receive audio (USB: the signal's RF less the dial;
 * LSB: the dial less the signal's RF), kept to 200..3000 Hz; the AFC
 * finds the signal from there (within 0.8 of the baud rate: 25 Hz for
 * PSK31, 50 Hz for PSK63). From the gui task. EXIT goes back as from MENU
 * (to the DIGITAL list). */
void psk_ui_open_tuned(int audio_hz, int mode);

#endif
