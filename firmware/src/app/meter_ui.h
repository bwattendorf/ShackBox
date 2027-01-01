/* The METER page (meter_ui.c), MENU > RADIO > METER: every meter the radio reads,
 * at once, as bars with figures, a peak held on each.
 *
 *                            METER
 *   S     ==========-------------   S9+10      [   RX   ]
 *   Po    -----------------------   TX only
 *   SWR   -----------------------   TX only
 *   ALC   -----------------------   TX only
 *   COMP  -----------------------   not read
 *   VD    ===========------------   8.1 V
 *   ID    -----------------------   TX only
 *   IBAT  ====-------------------   0.31 A
 *   TEMP  -----------------------   not read   [ return ]
 *
 * All from the backend (radio.h, charger.h), read again at each update:
 *   S     radio.smeter through radio_smeter_db (the radio's calibration);
 *         receiving only
 *   Po    radio_tx_po_mw(FORL), the Po calibration  \
 *   SWR   radio_tx_gamma(FORL, REFL), SWR2 cal       | transmitting only:
 *   ALC   radio_tx_alc_pct(ALCL), the ALC cal        | radio_tx.now
 *   ID    radio_tx_id_ma(IDL), the PA's drain        /
 *   VD    radio_vd_mv, AN7 (BTVIN), the status bar's figure
 *   IBAT  the charger's ADC: the current out of the battery (charger.c)
 * COMP (no compressor reading in the backend) and TEMP (the PA's
 * thermistor goes to the sub-CPU; its reading is not found yet) are not
 * read: they say so, their bars dark. The page sends nothing: it reads. */
#ifndef METER_UI_H
#define METER_UI_H

#include "lvgl.h"

/* the page in @root (under its title bar, @top high); @exit for its
 * return key */
void meter_ui_build(lv_obj_t *root, int top, void (*exit)(void));
void meter_ui_update(void);             /* often, while it is open */
void meter_ui_closed(void);             /* @root deleted */

#endif
