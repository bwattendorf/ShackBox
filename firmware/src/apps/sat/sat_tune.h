/* TRACK's tuning (sat_tune.c): the receive frequency to ask for, given the
 * downlink corrected for Doppler and where the radio is. Integers only,
 * no radio access: the sat task calls it and does the kit_rx_tune()
 * (tests/test_sat_list.c checks it).
 *
 * The operator may turn the dial during a pass (an SSB station a little
 * off the nominal downlink, or a satellite whose frequency drifts, or one
 * anywhere in a transponder's passband): the page hands the turn to
 * sat_tune_turn(), which adds it to their offset; and a
 * frequency the radio reports that was not one of ours is taken as their
 * offset, kept, and the Doppler correction goes on from there. The
 * frequency is asked for again only when it is off by the mode's step:
 * 100 Hz in FM (a channel is kilohertz wide), 10 Hz in SSB and CW. */
#ifndef SAT_TUNE_H
#define SAT_TUNE_H

#include <stdint.h>

#define SAT_TUNE_FM_STEP  100
#define SAT_TUNE_SSB_STEP 10
#define SAT_TUNE_MAX  200000            /* Hz: the dial's furthest from the downlink listed */
#define SAT_TUNE_KEEP     4             /* our last requests, for telling them from the dial */
#define SAT_TUNE_NEAR     2             /* Hz: the radio's rounding of ours */

struct sat_tune {
    uint32_t asked[SAT_TUNE_KEEP];      /* our last requests, newest first; 0 none */
    uint32_t seen;                      /* the radio's frequency at the last step */
    int32_t offset;                     /* the operator's, Hz */
};

void sat_tune_start(struct sat_tune *t);
void sat_tune_turn(struct sat_tune *t, int32_t hz);     /* the dial turned: added to the offset, at most SAT_TUNE_MAX */
/* the frequency to ask for now, 0 to leave it: @want_hz the downlink
 * heard here (sat_doppler_hz), @radio_hz where the radio is (0 unknown),
 * @fm for the coarser step */
uint32_t sat_tune_step(struct sat_tune *t, int64_t want_hz, uint32_t radio_hz, int fm);

#endif
