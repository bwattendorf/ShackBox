/* Is there something on this digital voice channel? For the scans (SCAN and
 * SCANNER, issue #295). In the digital modes radio.squelch_open is always 1
 * (drivers/radio.c squelch(): the audio is silent without a call, so nothing
 * has to shut it), and a scan that goes by it stays on an empty channel
 * until its time limit. What says that a station is there is the mode's own
 * decoder: this is "open" from it, in place of the squelch.
 *
 * Open once the decoder has found its mode on this channel: a count that
 * goes on with each frame of a signal and that noise and FM audio do not
 * move (dv_look_count).
 * It stays open while the decoder's frames come, and DV_LOOK_HOLD_MS after
 * the last one (a fade); then it is shut until the mode is found again.
 *
 * A digital signal takes longer to know than a carrier: D-STAR's sync comes
 * each 420 ms. So the scan must listen DV_LOOK_TRY_MS, not its usual dwell,
 * before it leaves a channel in these modes (dv_look_dwell).
 *
 * Receive only; it tunes nothing. dv_look_step is pure logic, and is tested
 * with the radio's decoders and the scanner's own state machine
 * (tests/test_dv_look.c). The scans ask scan_ui.c's scan_ui_open. */
#ifndef DV_LOOK_H
#define DV_LOOK_H

#include <stdint.h>
#include "radio.h"

#define DV_LOOK_ANEW_MS 60              /* on the channel this long: the decoder to begin anew (anew, below) */
#define DV_LOOK_FROM_MS 100             /* on the channel this long before the count is its own: as SCAN_SETTLE_MS */
#define DV_LOOK_TRY_MS  700             /* the dwell, after that: a clean signal takes 0.4 s at most (test_dv_look) */
#define DV_LOOK_HOLD_MS 1000            /* no frame for this long: gone */

struct dv_look {
    uint32_t hz;                        /* the channel the radio is on */
    int mode;
    uint32_t at;                        /* ... since */
    uint32_t count;                     /* the decoder's count at the last step */
    uint32_t moved;                     /* how far it went here */
    uint32_t seen;                      /* when it last moved */
    uint8_t known;                      /* 0: no channel yet (all zeros) */
    uint8_t asked, counting, open;
    uint8_t anew;                       /* 1 after the one step at which the caller is to start the
                                           mode's receiver again (rx_start, by the voc task): it keeps
                                           the channel before's sync, and DMR, D-STAR and M17 would go
                                           on with it here. Not on the first channel after all zeros: the
                                           radio was there already, maybe in a call */
};

/* @mode's decoder's count now: one more with each frame of a signal in that
 * mode (scanner_found.h's; D-STAR and M17: a call's frames). 0 for a mode
 * without one */
uint32_t dv_look_count(int mode);
/* at every poll of a scan, the radio in a digital voice mode (RADIO_MODE_DV):
 * it is on @hz in @mode, @count as dv_look_count gives it.
 * 1: open. Another channel or mode begins anew by itself */
int dv_look_step(struct dv_look *l, uint32_t now_ms, uint32_t hz, int mode, uint32_t count);
/* the dwell for a channel in @mode, @ms in every mode but the digital ones */
static inline uint32_t dv_look_dwell(int mode, uint32_t ms)
{
    return RADIO_MODE_DV(mode) && ms < DV_LOOK_TRY_MS ? DV_LOOK_TRY_MS : ms;
}

#endif
