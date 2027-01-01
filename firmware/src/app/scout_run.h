/* Scout on the radio (scout_run.c): scout.h's band hopping driven from the
 * gui task every 100 ms (main.c, the simulator's sim_main.c), whether its
 * page is open or not. It asks the FT8 receiver (ft8_rx.h) to decode for
 * it, tunes with radio_request (USB, FT8's dials) only in the gap between
 * slots, and hands each decode to scout_heard. Receive only.
 *
 * One receiver, so one user at a time:
 *   - the D-STAR hotspot (MENU > DV > DV GW): Scout does not start while it is
 *     linked, and LINK is refused while Scout runs (hotspot.c);
 *   - the FT8 and WSPR pages: opening either stops Scout (menu_ui.c), the
 *     frequency and mode given back first, and a note says so;
 *   - FT8 in background: held off while Scout runs (ft8_rx.c), and goes
 *     on by itself afterwards on an FT8 dial;
 *   - anyone else tuning the radio (the dial, a band key, MEMORY, SAT's
 *     TRACK ...): Scout stops and leaves the new frequency alone.
 * At STOP the frequency and mode from before the start are given back.
 * The last scan stays (on the page and the CLOCK map) until the next. */
#ifndef SCOUT_RUN_H
#define SCOUT_RUN_H

#include "scout.h"

void scout_run_poll(void);              /* the gui task, every 100 ms */
/* START: SCOUT_OK, or SCOUT_E_* (scout_run_refusal says why) */
int scout_run_start(void);
/* stop (@why SCOUT_END_*); nothing if not running */
void scout_run_stop(int why);
int scout_run_running(void);
const struct scout *scout_run_get(void);
const char *scout_run_refusal(int e);   /* SCOUT_E_* as a note */
const char *scout_run_end_text(int end);    /* SCOUT_END_* as a few words */
/* the operator's choices (the page) */
int scout_run_tick_band(int i, int on);
void scout_run_set_slots(int n);

#endif
