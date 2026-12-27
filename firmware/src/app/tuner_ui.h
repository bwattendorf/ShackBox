/* MENU > DIGITAL > TUNER: an antenna tuner on a steady carrier, without a
 * cable (the ATU-10, docs/TUNER_ATU10.md). The sequence is app/tuner.h's.
 *
 *   14.100.00 MHz                                     [ TUNE  ]
 *   Locked                                            [ TUNER ]
 *   TX locked: bench check first                      [ POWER ]
 *   BEFORE      AFTER       POWER       TIME LEFT
 *   4.5         1.3         2.0 W       12 s
 *   No cable: ...                                     [  <-   ]
 *
 * TUNE is LOCKED in this build (TUNER_BENCH_OPEN 0) and says so. The page
 * reads the transmitter's meters and asks for nothing: no transmit entry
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
#endif

#endif
