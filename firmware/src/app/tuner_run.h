/* The TUNE key's carrier (tuner.h decides, this keys): the radio put in CW,
 * one key-up of TXG_SRC_TUNE (tx_guard.h, tx_guard_tune_begin), and the mode
 * put back.
 *
 * LOCKED with tuner.h's TUNER_BENCH_OPEN: at 0 tuner_run_start() does
 * nothing.
 *
 * Two tasks: the page says that it wants the carrier (tuner_run_start, then
 * tuner_run_want at each of its polls); the radio's loop does it
 * (tuner_run_poll, from main.c). A page that says nothing for
 * TUNER_RUN_QUIET_MS lets the transmitter go, whatever became of it. */
#ifndef TUNER_RUN_H
#define TUNER_RUN_H

#define TUNER_RUN_ASK_S     20          /* radio_tx_ask's seconds: the rule's key-down in tx_guard */
#define TUNER_RUN_MODE_MS   400         /* the radio in CW by then */
#define TUNER_RUN_SETTLE_MS 20          /* in CW: this long before keying (sweep_tx.h's) */
#define TUNER_RUN_QUIET_MS  500         /* the page not heard for this long: let go */
#define TUNER_RUN_OFF_MS    1500        /* let go: the mode put back by then at the latest */

void tuner_run_start(int pct);          /* the page, tuner_ask() just granted: at @pct at most */
void tuner_run_want(int on);            /* the page, every poll: tuner_want() */
int tuner_run_busy(void);               /* 1: until the mode is back */
int tuner_run_mode(int mode);           /* @mode, or while it runs in its own CW the mode it began in */
void tuner_run_poll(void);              /* the radio's loop */

#endif
