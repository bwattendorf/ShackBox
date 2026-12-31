/* The packet link's channel access (pkt_csma.c), apart from the tasks so
 * the host tests check it: the transmitter is never keyed while the
 * channel is busy, and once it is clear the link keys with p-persistence
 * on slot times, as a KISS TNC's PERSIST and SLOTTIME (the KISS protocol,
 * K9NG and KA9Q 1987; AX.25 2.2 section 6.4's channel access). Busy (DCD)
 * is the radio's squelch open or a frame heard less than PKT_DCD_HOLD_MS
 * ago (pkt_dcd): with the squelch left open the channel is always busy and
 * nothing is sent (set the squelch so it closes on a quiet channel).
 *
 * TXDELAY (flags before the frame, for the far receiver to open) and the
 * tail are the library's modulator's (sbx_aprs_set_txdelay; pkt_link.h). */
#ifndef PKT_CSMA_H
#define PKT_CSMA_H

#include <stdint.h>

#define PKT_PERSIST      63             /* p = 64/256: 1 in 4 a slot */
#define PKT_SLOT_MS      100
#define PKT_DCD_HOLD_MS  300            /* busy this long after a frame heard */

struct pkt_csma {
    uint8_t p;                          /* persistence 0..255 */
    uint16_t slot_ms;
    uint32_t in_slot;                   /* ms of the clear channel in this slot */
    uint32_t rng;
};

void pkt_csma_init(struct pkt_csma *c, int p, int slot_ms, uint32_t seed);
/* Every poll: @busy the channel now (pkt_dcd), @want frames are waiting,
 * @dt_ms since the last call. 1: key now (the wait starts again after);
 * 0: not now. Never 1 while @busy or without @want. */
int pkt_csma_poll(struct pkt_csma *c, int busy, int want, uint32_t dt_ms);
/* busy: @channel_busy (radio.h; the squelch open on plain noise is not, #238), or @hearing a frame, or @since_frame_ms since the
 * last frame heard is PKT_DCD_HOLD_MS or less */
int pkt_dcd(int channel_busy, int hearing, uint32_t since_frame_ms);

#endif
