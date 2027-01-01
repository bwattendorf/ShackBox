/* The SWR page (swr_ui.c), MENU > RADIO > SWR.
 *
 *                              SWR
 *   LAST TRANSMISSION  145.5000 MHz                [ STEP  ]
 *   SWR 1.3    Po 1.15 W   at its end              [ BAR   ]
 *   inf |                                          [ START ]
 *     3 |- - - - - - - - - - - - - - - - - -       locked:
 *     2 |- - - - - - - - - - - -x- - - - - -       bench check
 *   1.5 |- - - - - - - - - - - - - - - - - -       first
 *     1 +-----------------------------------
 *       144.000                     148.000        [return ]
 *   Sweep transmits: locked, bench check first
 *
 * Stock's SWR graph sweeps the band by transmitting a carrier on each
 * step. Nothing may go on the air before a bench check with a dummy load,
 * so here the sweep's keys are there but locked (a touch says so) and the
 * page only reads: the SWR of the last transmission, made anyhow (PTT),
 * from the readings radio.c kept at its end (radio_tx.now: FORL, REFL)
 * through the radio's SWR calibration for the band it was on
 * (radio_tx.band), marked on the graph of the band the radio is on if it
 * falls in it; live while a transmission is on.
 *
 * START is the antenna sweep (sweep_tx.h; Bruce, 2026-12-18): locked by
 * GEN_TX_BENCH_SWEEP 0 (a touch says so) until its bench check; then,
 * with Transmit ON and a callsign set, a carrier step by step across the
 * amateur band the radio is on, up to 5 %, and the callsign in CW at the
 * end. While it runs START is STOP; closing the page stops it too. The
 * graph then shows the sweep: a dot a step (SWR against frequency), red
 * at the top for a step over 5:1, the lowest ringed, and under it the
 * lowest SWR, the 2:1 bandwidth and the steps over 5:1. STEP and BAR
 * stay locked. */
#ifndef SWR_UI_H
#define SWR_UI_H

#include "lvgl.h"

/* the page in @root (under its title bar, @top high); @exit for its
 * return key */
void swr_ui_build(lv_obj_t *root, int top, void (*exit)(void));
void swr_ui_update(void);               /* often, while it is open */
void swr_ui_closed(void);               /* @root deleted */

#endif
