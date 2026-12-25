/* A 1200-baud packet monitor for ShackBox (shackbox-modes, crates/aprs,
 * crates/fx25, crates/il2p and crates/shackbox-ffi/src/pktmon_if.rs).
 *
 * Push FM discriminator samples (signed 16-bit, any scale, either polarity,
 * 24000 Hz); one Bell 202 AFSK demodulator turns them into NRZI-decoded data
 * bits, and each bit is given to a combined plain-AX.25 + FX.25 receiver and
 * to an IL2P receiver. Every frame heard — plain AX.25, FX.25-repaired or
 * IL2P — is formatted as a TNC2 monitor line ("SRC>DST,path:info") with a
 * frame-type code and queued; sbx_pktmon_read takes them one at a time.
 *
 * It reuses the same decoders the FX.25, IL2P and APRS interfaces expose, so
 * nothing is duplicated. Receive only: NOTHING HERE KEYS A TRANSMITTER, and
 * nothing here asks the transmit gate. For 9600 baud G3RUH use
 * shackbox_g3ruh.h; for an operator's own connected-mode links use
 * shackbox_axsw.h.
 *
 * IL2P's optional trailing CRC is expected off (a monitor cannot know what a
 * sender uses; a frame still decodes whether or not the sender appends the
 * CRC, at a slightly higher chance of a false frame in noise: see
 * shackbox_il2p.h).
 *
 * Tested on a PC only (own encoder and AFSK modulator, read back through this
 * monitor); never on a radio or against another station. Integers and
 * pointers only; one task. */
#ifndef SHACKBOX_PKTMON_H
#define SHACKBOX_PKTMON_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* sbx_pktmon_frame.kind */
#define SBX_PKTMON_AX25 1   /* plain AX.25 */
#define SBX_PKTMON_FX25 2   /* FX.25 (Reed-Solomon repaired) */
#define SBX_PKTMON_IL2P 3   /* IL2P */

/* sbx_pktmon_frame.ftype: the AX.25 frame type (modulo 8), a label only */
#define SBX_PKTMON_FT_I    0   /* information (connected data) */
#define SBX_PKTMON_FT_RR   1
#define SBX_PKTMON_FT_RNR  2
#define SBX_PKTMON_FT_REJ  3
#define SBX_PKTMON_FT_SREJ 4
#define SBX_PKTMON_FT_SABM 5
#define SBX_PKTMON_FT_SABME 6
#define SBX_PKTMON_FT_DISC 7
#define SBX_PKTMON_FT_DM   8
#define SBX_PKTMON_FT_UA   9
#define SBX_PKTMON_FT_FRMR 10
#define SBX_PKTMON_FT_UI   11  /* unconnected (APRS and the like) */
#define SBX_PKTMON_FT_XID  12
#define SBX_PKTMON_FT_TEST 13
#define SBX_PKTMON_FT_U    14  /* another unnumbered frame */

struct sbx_pktmon_frame {
    uint8_t kind;       /* SBX_PKTMON_AX25 / _FX25 / _IL2P */
    uint8_t ftype;      /* SBX_PKTMON_FT_* */
    uint16_t corrected; /* bytes repaired (FX.25, IL2P); 0 otherwise */
    uint16_t len;       /* TNC2 text length put in the caller's buffer */
};

struct sbx_pktmon_counts {
    uint32_t ax25;      /* plain AX.25 frames */
    uint32_t fx25;      /* FX.25-repaired frames */
    uint32_t il2p;      /* IL2P frames */
    uint32_t corrected; /* bytes repaired across FX.25 and IL2P */
    uint32_t dropped;   /* frames lost to a full queue */
};

/* Start (or restart) the monitor: the decoders reset, the queue emptied,
 * the counts zeroed. */
void sbx_pktmon_init(void);

/* Empty the queue and zero the counts, leaving the decoders' bit-level
 * state (a frame half received is not lost). */
void sbx_pktmon_clear(void);

/* Push n discriminator samples (24 kHz). Nothing before sbx_pktmon_init or
 * with bad arguments. */
void sbx_pktmon_push(const int16_t *x, int n);

/* Copy the oldest queued frame's TNC2 text into out (NUL-terminated, cut to
 * cap) and its details into *info (if not NULL), and remove it from the
 * queue. Returns the text length (without the NUL), or 0 if none waits. */
int sbx_pktmon_read(char *out, int cap, struct sbx_pktmon_frame *info);

/* Frames waiting to be read. */
int sbx_pktmon_available(void);

/* The monitor counts since sbx_pktmon_init. */
void sbx_pktmon_counts(struct sbx_pktmon_counts *c);

#ifdef __cplusplus
}
#endif

#endif
