/* Voice frames for a DV transmitter in place of its encoder's (dv_feed.c):
 * the hotspot's network -> RF path (app/hs_air.h). A mode's transmitter
 * (dstar.c, dmr.c, ysf.c, nxdn.c, m17.c, p25.c) keeps its own framing, modulator,
 * header and terminator; only the 20 ms voice frames come from the feed,
 * and the IDs in its header from the feed's fields.
 *
 * Who sets it: the voc task (app/voc_cmd.c link_run), at a transmission's
 * start, ONLY when tx_guard says the hotspot keyed it (tx_guard_keyed_src()
 * == TXG_SRC_HOTSPOT); 0 for every other transmission, so a PTT never
 * sends network frames and the hotspot never sends the microphone (the voc
 * task gives a hotspot transmission silence in place of the microphone:
 * dv_send_mic). Nothing here keys anything. */
#ifndef DV_FEED_H
#define DV_FEED_H

#include <stdint.h>

#define DV_FEED_N 160                   /* transmit audio samples a frame: 20 ms at LINK_AUDIO_RATE */

struct dv_feed {
    /* the next frame of @codec (call_rx.h's: 1 AMBE+2, 2 D-STAR, 9 bytes;
       3 IMBE, 18 bytes (P25); 4 Codec 2, 8 bytes) into @f, which has room
       for that codec's frame; 1 given, 0 none now (the mode sends its
       silence) */
    int (*take)(int codec, uint8_t *f);
    char my[12];                        /* D-STAR MY1, YSF / M17 source: the network's caller; "" ours */
    char my2[5];                        /* D-STAR MY2 */
    char rpt1[9], rpt2[9];              /* D-STAR: the hotspot's (our call B / G); "" DIRECT */
    char dst[11];                       /* YSF / M17 destination; "" ALL */
    uint32_t src_id, dst_id;            /* DMR: the caller's ID, the talk group (or a private call's ID); 0 ours / SET's */
    uint8_t priv;                       /* DMR: 1 a private call to dst_id */
    uint8_t cc;                         /* DMR colour code 0..15; > 15 SET's */
};

/* the feed of the transmission now (the voc task's; the modes read it) */
extern const struct dv_feed *volatile dv_feed;
/* the hotspot's feed, registered by its task (app/hs_air.c); the voc task
 * hands it to the modes only for a hotspot key-up */
extern const struct dv_feed *volatile dv_feed_hotspot;

/* a mode's encode step under the feed: @nin counts the transmit audio's
 * samples; every DV_FEED_N the feed's next frame into @f: 1 a frame, 0
 * none (not due yet, or the feed had none) */
#define DV_FEED_MAX 18                  /* bytes of the longest frame (IMBE) */
int dv_feed_step(int *nin, int codec, uint8_t *f);

#endif
