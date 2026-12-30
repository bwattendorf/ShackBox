/* D-PRS: our own position in D-STAR's slow data (issue #170), so gateways
 * that pass D-PRS on put us on the APRS map.
 *
 * SET > DV My Station > Send Position, OFF by default, saved. It keys
 * nothing and changes nothing on the air but the slow data of a D-STAR
 * transmission the operator makes anyway: two of every 24 superframes
 * (modes/dstar_core.h dstar_tx_slow_text), from about 0.8 s in, then every
 * 10 s. Never in a hotspot key-up. The place is the GPS's at the key-up:
 * no fix, nothing sent; it is not saved and not logged. The symbol and the
 * comment are "aprs set"'s.
 *
 * NOT BENCH-TESTED: DPRS_TX_BENCHED is 0 until a D-STAR receiver has read
 * it from the dummy load. Until then the row will not go ON; "dprs unlock"
 * on the USB console opens it for that check (not saved). */
#ifndef DPRS_TX_H
#define DPRS_TX_H

#include "settings.h"

#ifndef DPRS_TX_BENCHED
#define DPRS_TX_BENCHED 0
#endif
#define DPRS_SAVED_ON 0x5A              /* settings.dprs_tx; anything else OFF */

int dprs_tx_locked(void);
void dprs_tx_unlock(int on);            /* the USB console's */
int dprs_tx_on(const struct settings *s);       /* chosen, and not locked */
/* The row's touch: ON <-> OFF in @s. 0, or -1: locked, @s left OFF */
int dprs_tx_toggle(struct settings *s);
/* modes/dstar.h dstar_tx_pos: the line, 0 none */
int dprs_tx_line(const struct settings *s, char *out);

#endif
