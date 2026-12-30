/* The SWR trip on the screen (tx_box_ui.c): tx_guard has cut a transmission
 * over 5:1 and holds the transmitter off until the operator says so. A box
 * stays on every page with RESET (as SET > Function > TX Protection:
 * tx_guard_clear, refused while the PTT is held) and x, which only hides it;
 * a transmission refused for it shows it again. The sweep clears its own.
 * NEVER TRANSMITS, changes no limit. The GUI task. */
#ifndef TX_BOX_UI_H
#define TX_BOX_UI_H

void tx_box_update(void);               /* every turn */

#endif
