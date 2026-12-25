/* SET > DV MODES > dPMR: dPMR calls heard (called and calling IDs,
 * channel code, voice or data, how each ended), voice through the
 * AMBE+2 decoder (untested on dPMR). RECEIVE ONLY: while the page is open
 * every keying is refused (dpmr_rx.h's listener). Opening it puts the
 * radio on the 6.25 kHz digital receive path (NXDN48's) on the frequency
 * found or a dPMR446 channel; closing it puts the radio back as it was.
 * See docs/DPMR.md. */
#ifndef DPMR_UI_H
#define DPMR_UI_H

#include "lvgl.h"

void dpmr_ui_build(lv_obj_t *root, int top, void (*exit)(void));
void dpmr_ui_update(void);
void dpmr_ui_closed(void);

#endif
