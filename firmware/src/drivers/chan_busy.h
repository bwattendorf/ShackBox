/* What the receiver knows of the frequency it is on, for a code plug
 * channel's transmit rule (tx_guard.h TXG_CP_FREE, TXG_CP_CC_FREE): is
 * there a signal, and is it the channel's color code. radio.c steps it at
 * every poll while it receives. Pure: the caller's clock and readings.
 *
 * The signal: in FM the noise squelch and the S-meter's (before the tone
 * squelch: a signal without our tone is one), known from SQL 1 up; in every
 * other mode the S-meter over SQL, known only with SQL at its middle or
 * above, as below it the S-meter is not compared (AM's carrier squelch,
 * #288, closes there, but counts for nothing here); in a DV mode a
 * call being received as well, whatever SQL is. DMR sends in one slot of
 * two, so in the DV modes a signal counts for CHAN_DV_HOLD_MS after it.
 * The color code: DMR bursts decoded, for CHAN_CC_HOLD_MS after the last
 * of the channel's; a signal over SQL that nothing is decoded from is not
 * known to be another's.
 * What the radio cannot tell is said so (TXG_AIR_UNKNOWN), and is not
 * "free": also the first CHAN_LISTEN_MS (color code: CHAN_CC_LISTEN_MS)
 * on a frequency, in a mode, for a color code or after transmitting, and
 * while the DSP's readings (the status words) do not come: none since
 * then, or the last one CHAN_STALE_MS old. */
#ifndef CHAN_BUSY_H
#define CHAN_BUSY_H

#include <stdint.h>

#define CHAN_LISTEN_MS    200
#define CHAN_CC_LISTEN_MS 500           /* a few DMR superframe parts: 60 ms a burst of one slot */
#define CHAN_DV_HOLD_MS   300
#define CHAN_CC_HOLD_MS   1000
#define CHAN_STALE_MS     250           /* a reading older than this is none (one every 10 ms or so) */
#define CHAN_CC_MAX       15
#define CHAN_SQL_MID      127           /* radio.c squelch(): below it the S-meter is not compared */

struct chan_in {
    int on;                             /* receiving (not transmitting) */
    uint32_t hz;                        /* where the receiver is */
    int mode, sql;                      /* RADIO_*; 0..255 */
    int fm_open;                        /* FM: the noise and S-meter squelch open */
    int s;                              /* the S-meter over SQL's level: 1, 0; -1 no reading */
    uint32_t reads;                     /* the DSP's readings the squelch was judged by, counted */
    int call;                           /* DV: a call coming in */
    uint32_t bursts;                    /* DMR: bursts whose color code was decoded, counted */
    int cc;                             /* the last one's; -1 none */
    int own;                            /* the one a key-up would send; not 0..CHAN_CC_MAX: not known */
    int decodes;                        /* DMR is decoded in this program at all */
    uint32_t ms;                        /* a running count */
};
struct chan_busy {
    uint32_t hz, since, busy_at, own_at, any_at, bursts, reads, read_at;
    int mode, own, was_on, held, own_held, any_held, live;
};
/* a step; *@carrier and *@cc TXG_AIR_* */
void chan_busy_step(struct chan_busy *b, const struct chan_in *i, int *carrier, int *cc);

#endif
