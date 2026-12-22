/* P25 Phase 2 (TDMA) receive-only follower for ShackBox (shackbox-modes,
 * crates/p25p2 and crates/shackbox-ffi/src/p25p2_if.rs). RECEIVE ONLY:
 * nothing here keys the radio. Phase 2 puts two voice slots on one 12.5 kHz
 * channel (6000 baud H-DQPSK, a 30 ms burst per slot, twelve bursts to a
 * 360 ms superframe). Feed the FM discriminator of whatever the radio is
 * tuned to (24 kHz, 5 units a Hz) to sbx_p25p2_demod to get dibits; it is
 * the outbound H-DQPSK, which a frequency discriminator shows as a 4-level
 * signal. Hand an aligned superframe (12*180 dibits) to sbx_p25p2_superframe;
 * then poll call events (talkgroup, source unit, encryption) and pull the
 * raw 72-bit voice frames. The half-rate AMBE+2 vocoder is NOT included
 * (patent/licence): voice frames are handed over undecoded, flagged
 * encrypted when the call is, and never decrypted. Set the system identity
 * (WACN, system ID, colour code) from the Phase 1 control channel that
 * granted the TDMA channel, so the data scrambler can be removed.
 *
 * PC-tested only, on synthetic signals from our own encoder: not tried on a
 * radio or a real system. Streaming superframe acquisition from a live
 * sample stream (resolving the exact burst index from the ISCH location and
 * ultraframe fields) needs the standard's ISCH tables and a radio and is
 * left for the firmware/bench step; sbx_p25p2_find_sync is a helper toward
 * it. The inbound H-CPM is not decoded (a follower listens to the outbound).
 * Integers and pointers only; one task. */
#ifndef SHACKBOX_P25P2_H
#define SHACKBOX_P25P2_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define SBX_P25P2_SUPERFRAME_DIBITS 2160 /* 12 bursts * 180 dibits */

/* event kinds */
#define SBX_P25P2_EV_CALL_START  1
#define SBX_P25P2_EV_CALL_UPDATE 2
#define SBX_P25P2_EV_CALL_END    3
#define SBX_P25P2_EV_ENCRYPTED   4
#define SBX_P25P2_EV_SYSTEM      5

struct sbx_p25p2_event {
    uint8_t  kind;    /* SBX_P25P2_EV_* */
    uint8_t  flags;   /* call start: 1 encrypted; encrypted: algorithm ID */
    uint8_t  slot;    /* logical slot 0 or 1 */
    uint8_t  pad;
    uint16_t group;   /* talkgroup */
    uint16_t kid;     /* encrypted: key ID */
    uint32_t source;  /* source unit */
    uint32_t wacn;    /* system event */
    uint16_t sysid;
    uint16_t color;
};

struct sbx_p25p2_status {
    uint8_t  have_system;
    uint8_t  pad;
    uint16_t sysid;
    uint32_t wacn;
    uint16_t color;
    uint16_t pad2;
    uint32_t sacch_ok;
    uint32_t facch_ok;
    uint32_t crc_bad;
    uint32_t rs_bad;
    uint32_t voice_frames;
};

/* Reset everything. */
void sbx_p25p2_init(void);

/* System identity for descrambling (WACN 20-bit, system ID 12-bit, colour
 * code 12-bit). */
void sbx_p25p2_set_system(uint32_t wacn, uint32_t sysid, uint32_t color);

/* Discriminator polarity: 0 normal, 1 inverted. */
void sbx_p25p2_set_polarity(int polarity);

/* Demodulate n discriminator samples to dibits (0..3) in out[0..max);
 * returns the count written. */
int sbx_p25p2_demod(const int16_t *disc, int n, uint8_t *out, int max);

/* Find a superframe sync in a dibit buffer; returns the dibit offset of an
 * aligned superframe, or -1. */
int sbx_p25p2_find_sync(const uint8_t *dibits, int n);

/* Process one aligned superframe of SBX_P25P2_SUPERFRAME_DIBITS dibits.
 * Returns 1 if accepted. */
int sbx_p25p2_superframe(const uint8_t *dibits, int n);

/* Next call event: 1 and *out filled, or 0 if none. */
int sbx_p25p2_event(struct sbx_p25p2_event *out);

/* Pull the next voice frame: 9 bytes (72 bits, MSB first), its slot and
 * whether it is encrypted. Returns 1 if a frame was returned, else 0. */
int sbx_p25p2_voice(uint8_t *bytes, int *slot, int *encrypted);

/* Fill the status/counters. */
void sbx_p25p2_status(struct sbx_p25p2_status *out);

#ifdef __cplusplus
}
#endif

#endif /* SHACKBOX_P25P2_H */
