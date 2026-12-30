/* A satellite's uplink (sat_up.c): where to send so that it hears us where
 * it should. No doubles, no radio (tests/test_sat_list.c); the Doppler is
 * sat_look.h sat_uplink_hz.
 *
 * FM: its channel. A transponder: as far from the middle of its uplink as
 * the station listened to is from the middle of the downlink, the other
 * way round if it inverts, and @trim, the operator's own. */
#ifndef SAT_UP_H
#define SAT_UP_H

#include <stdint.h>
#include "sat_list.h"

#define SAT_UP_TRIM_STEP 50             /* Hz a touch */
#define SAT_UP_TRIM_MAX  3000

/* where the satellite should hear us, Hz; 0: outside its passband, or no uplink */
uint32_t sat_up_at(const struct sat_entry *e, int32_t moved, int32_t trim);
/* the mode to send in, SAT_MODE_*: the other sideband if it inverts */
int sat_up_mode(const struct sat_entry *e);
/* how far from its middle anything sent may be: the passband or the
 * channel, with the Doppler and the signal's own width */
uint32_t sat_up_room(const struct sat_entry *e);

#endif
