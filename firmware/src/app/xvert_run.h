/* The transverter in use (#158, xvert_run.c): what ACCEPT on its page sets.
 *
 * On: the radio goes to the transverter's receive frequency, SPLIT carries
 * its transmit one (cross-band when it takes two bands), and with the link
 * SPLIT's frequency follows the dial. tx_guard gets its limits and its
 * power first (tx_guard_xvert). Off: SPLIT, Cross-band Split and DUP as
 * they were.
 *
 * TRANSMIT IS LOCKED: XVERT_TX_BENCHED is 0 until the check in
 * docs/TRANSVERTERS.md, and with a transverter on nothing keys, whoever
 * asks. "xvert unlock" on the USB console opens it for that check (not
 * saved). A restart, or a card app, with one on: receive as usual, and no
 * transmission until the page has it again or turns it OFF; the radio
 * cannot tell whether it is still connected.
 *
 * The gui task's, but xvert_run_unlock (one word). */
#ifndef XVERT_RUN_H
#define XVERT_RUN_H
#include "xvert.h"

#ifndef XVERT_TX_BENCHED
#define XVERT_TX_BENCHED 0
#endif

enum { XVR_OFF, XVR_WAS_ON, XVR_ON };
struct settings;
void xvert_run_load(const struct settings *s);  /* at the start */
int xvert_run_state(void);              /* XVR_* */
const struct xvert *xvert_run_now(void);        /* the one on, or 0 */
/* ACCEPT: 0; -1 the radio is sending; -2 it cannot receive there */
int xvert_run_accept(const struct xvert *x);
int xvert_run_off(void);                /* 0, or -1 sending */
void xvert_run_dial(uint32_t hz);       /* where the radio is now: often */
int xvert_run_tx_locked(void);
void xvert_run_unlock(int on);          /* the USB console's */
/* the main screen's line instead of the VFO's: "XV 10489.750.0", while
 * sending "TX 2400.250.0". 1; 0 none on */
int xvert_run_text(char *t, int size, uint32_t hz, int sending);

#endif
