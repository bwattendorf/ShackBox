/* MENU > TOOLS > TUNER: the antenna and its tuner, tested and set up. The
 * tune's sequence and the test's arithmetic are app/tuner.h's.
 *
 *   TEST 14.100.00 MHz                          Sending a carrier
 *   The tuner is working. Any key or touch stops.
 *
 *        1     1.5     2        3      5     10
 *   SWR  [=========green|==amber==|  red       ]           4.5
 *   Po   [======                               ]         2.0 W
 *   [BEFORE 4.5] [AFTER --] [BEST 1.8] [TIME LEFT 12 s] [ TUNE ]
 *   ---------------------------------------------------------------
 *   SETUP  how the chosen tuner is started (no control cable ...)
 *   [TUNER      ATU-10] [POWER         2 W]              [  <-  ]
 *
 * TEST. The two bars and their figures are live whenever the radio
 * transmits, whoever keyed it: TUNE's carrier, or the operator's own PTT,
 * key or carrier ("TX"), so an antenna or a tuner with knobs is set up on
 * one's own carrier too. Receiving, they are dark and the line above says
 * to key the radio. BEFORE, AFTER and BEST (the lowest SWR of the key-down,
 * marked on the bar) stay after the carrier until the next one; TIME LEFT
 * counts while TUNE's carrier runs.
 *
 * SETUP. TUNER (the tuner's type) and POWER (the tune power) are the two
 * settings, with how that tuner is started in words.
 *
 * TUNE is LOCKED in this build (TUNER_BENCH_OPEN 0) and says so on the key
 * ("TX LOCKED") and when pressed. The page reads the transmitter's meters,
 * as the main screen's and METER's do (radio_tx.now, radio_tx_po_mw,
 * radio_tx_gamma, radio_tx_swr_x10), and asks for nothing: no transmit entry
 * point is named here (tools/test_tx_paths.py). */
#ifndef TUNER_UI_H
#define TUNER_UI_H

#include "lvgl.h"

void tuner_ui_build(lv_obj_t *root, int top, void (*exit)(void));
void tuner_ui_update(void);             /* often, while it is open */
void tuner_ui_closed(void);             /* @root deleted: a tune stopped */
#ifdef SIM
/* the simulator's: the sequence run through made-up readings to @state
 * (enum tuner_state), its end by @why (0: the usual one), and held there */
void tuner_ui_sim(int state, int why);
/* the simulator's: the operator's own carrier, made up and held: a reading
 * of @swr (x 10; under 10 none) at @mw forward, one more each call; @mw
 * under 0: let go */
void tuner_ui_sim_key(int swr, int mw);
#endif

#endif
