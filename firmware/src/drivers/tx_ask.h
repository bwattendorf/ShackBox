/* What radio.c's tx_poll does with a request of the hotspot's before it
 * looks at it as at any other (radio_tx_ask_at, radio.h). Pure, so that the
 * host tests run the same (tests/test_hs_air.c, test_hs_e2e.c). It can only
 * take a request away, never make one: whatever is left still goes through
 * every check of tx_poll and tx_guard.
 *
 * The hotspot's task looks at the frequency and the mode, then asks; the
 * radio's task keys a poll later, and may have carried out a retune in
 * between. So the ask names the place it was made for, and any other is
 * refused. Its stop is asked again at every poll until the transmitter is
 * off (hs_air.c), so one that is not for this moment is dropped. */
#ifndef TX_ASK_H
#define TX_ASK_H

#include <stdint.h>

/* the request @want taken (seconds, 0 stop) as it stands, or -1 dropped:
 * a start for another place than @hz (the frequency shown) and @mode, or
 * while anything transmits (@on); a stop with nothing on, of a transmission
 * that is not the hotspot's (@ours 0), or already ending (@ending: the
 * mode's terminator is going out, and a stop would cut it) */
static inline int tx_ask_hotspot(int want, uint32_t at_hz, int at_mode, uint32_t hz, int mode, int on, int ours,
                                 int ending)
{
    if (want > 0)
        return !on && at_hz && at_hz == hz && at_mode == mode ? want : -1;
    if (want == 0)
        return on && ours && !ending ? 0 : -1;
    return -1;
}

/* what the hotspot's request for @seconds (0 stop) puts there: -1, nothing
 * (its own ask still waiting is taken back), for a stop while it is not the
 * one keyed (@ours 0). It would be dropped anyway, but until then it would
 * hide another's stop written over it: a bare 0, which has no name. One
 * keyed that very moment is stopped by its next poll (hs_air.c) */
static inline int tx_ask_put(int seconds, int ours)
{
    return seconds > 0 ? seconds : ours ? 0 : -1;
}

/* 1 if @src may put its request where @pending (-1 none) of @pending_src
 * waits: the hotspot never over another's, start or stop */
static inline int tx_ask_may_put(int pending, int pending_src, int src)
{
    return pending < 0 || pending_src == src;
}

#endif
