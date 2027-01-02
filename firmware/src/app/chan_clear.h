/* The radio's side of drivers/chan_listen.h: what the receiver says now,
 * given to a listener of the caller's own. For the transmissions the radio
 * starts by itself: ARDOP's and XARA's calls (app/ardop_tx.c,
 * apps/xara/xara_tx.c), the hotspot's (app/hotspot.c) and D-STAR's auto
 * reply (app/dv_send.c). Each asks chan_listen_state() before it asks for a
 * transmission, never after: not in tx_guard, where a no would end a
 * session in the middle.
 *
 * Reads only: nothing here tunes, keys or changes what the receiver does.
 * Integers only, no lock: any task, each its own listener. */
#ifndef CHAN_CLEAR_H
#define CHAN_CLEAR_H

#include <stdint.h>
#include "chan_listen.h"
#include "chan_tone.h"

/* No noise reads so much: S9+10 dB below 50 MHz, where a bad band is S8 or
 * S9; S5 above, where an empty channel is S0 to S2 (and where
 * modes/dmr_rptx.h takes somebody to be there) */
#define CHAN_LOUD_HF_DB   10
#define CHAN_LOUD_VHF_DB  (-24)
#define CHAN_LOUD_VHF_HZ  50000000u

/* every 10 ms or so; @ms the caller's running milliseconds; @call: a
 * digital voice call is being received on the air */
void chan_clear_step(struct chan_listen *l, uint32_t ms, int call);
/* the receive sound, 12 kHz, for a signal of ours @bw Hz wide round 1500 Hz */
void chan_clear_sound(struct chan_listen *l, struct chan_tone *t, uint32_t ms, const int16_t *s, int n, int bw);

#endif
