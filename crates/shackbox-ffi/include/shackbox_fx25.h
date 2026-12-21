/* FX.25 for ShackBox (shackbox-modes, crates/fx25 and
 * crates/shackbox-ffi/src/fx25_if.rs).
 *
 * FX.25 wraps an ordinary AX.25 frame in Reed-Solomon check bytes, behind
 * a 64-bit correlation tag that names the code, so a receiver can repair
 * up to half as many bad bytes as there are check bytes (16, 32 or 64).
 * The frame inside is a normal HDLC frame, so a plain AX.25 receiver still
 * reads the same transmission. Written from the FX.25 specification
 * (Stensat Group, draft 0.01.06, 2006).
 *
 * On air: at least 4 flags (0x7E), the bytes from sbx_fx25_encode, at
 * least 2 flags; every byte LSB first through the same NRZI as AX.25, with
 * NO bit stuffing (the frame inside is already stuffed). The APRS
 * modulator's send() stuffs and adds the FCS itself and cannot send this;
 * sbx_fx25_tx_* below (2026-12-21) can: aprs::afsk_line's modulator,
 * library only.
 *
 * Receive: feed every data bit the AFSK demodulator gives (after NRZI) to
 * sbx_fx25_rx_bit INSTEAD of a plain HDLC receiver: it runs one inside and
 * gives each frame once (kind 1 plain, kind 2 repaired by FX.25). A frame
 * is given only with a good FCS; a block that cannot be repaired is kind 3,
 * never a wrong frame.
 *
 * NOT checked against another FX.25 implementation: the Reed-Solomon field
 * polynomial (0x11D) and first root (1) are not in the specification and
 * are from memory. Tested on a PC only (own encoder, synthetic AFSK; the
 * transmit calls read back by this receiver through the APRS demodulator).
 * Nothing here keys a transmitter: a firmware hook must ask through
 * tx_guard and stays locked until the bench check (a second FX.25 TNC). Integers and pointers only; one task. */
#ifndef SHACKBOX_FX25_H
#define SHACKBOX_FX25_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Largest sbx_fx25_encode output: 8 tag bytes and a 255-byte codeblock. */
#define SBX_FX25_OUT_MAX 263

struct sbx_fx25_event {
    uint8_t kind;      /* 1 plain AX.25 frame, 2 FX.25 frame, 3 FX.25 block failed */
    uint8_t tag;       /* FX.25 tag number 1..11 (kinds 2, 3) */
    uint8_t corrected; /* bytes repaired (kind 2) */
    uint8_t reserved;
    uint16_t len;      /* frame bytes without FCS (kinds 1, 2) */
    uint16_t reserved2;
};

struct sbx_fx25_counts {
    uint32_t tags;            /* correlation tags found */
    uint32_t frames;          /* FX.25 blocks that gave a frame */
    uint32_t corrected_bytes; /* bytes repaired in them */
    uint32_t uncorrectable;   /* blocks with too many errors */
    uint32_t no_frame;        /* repaired blocks with no good frame inside */
};

/* Encode frame (len bytes: addresses, control, PID, info; no FCS) with
 * check = 16, 32 or 64 check bytes, in the smallest code that holds it.
 * Returns the bytes written to out (8 tag bytes, then the codeblock), or
 * -1 bad arguments or check count, -2 too long, -3 too short (< 15 bytes),
 * -4 out_size too small. */
int sbx_fx25_encode(const uint8_t *frame, int len, int check,
                    uint8_t *out, int out_size);

/* Longest frame (no FCS) that always fits with check check bytes
 * (whatever its bit stuffing); 0 for another check count. */
int sbx_fx25_max_frame(int check);

/* Start (or restart) the receiver. tag_errors: tag bits allowed wrong,
 * 0..12; below 0 for the default (8). */
void sbx_fx25_rx_init(int tag_errors);

/* One received data bit (0 or 1, after NRZI). Returns 0, or the event's
 * kind with the details in *ev (ev may be NULL). */
int sbx_fx25_rx_bit(int bit, struct sbx_fx25_event *ev);

/* Copy the last frame (kinds 1 and 2; len from the event) into buf.
 * Returns the bytes copied. It stays until the next kind 1 or 2 event. */
int sbx_fx25_rx_frame(uint8_t *buf, int len, int size);

/* FX.25 receive counts since sbx_fx25_rx_init. */
void sbx_fx25_counts(struct sbx_fx25_counts *c);

/* -- transmit, library only: Bell 202 AFSK (LSB first, NRZI, flags
 * around, no stuffing) as frequency samples at 24 kHz, Q15 of 4000 Hz.
 * Memory is the caller's (sbx_fx25_tx_bytes(), 8-byte aligned, ~1.4 KB;
 * the init passes that much through the caller's stack once). */
uint32_t sbx_fx25_tx_bytes(void);
/* dev_hz 500..3500, pre/post flags 1..240. 1 built, 0 refused. */
int  sbx_fx25_tx_init(void *mem, uint32_t bytes, int dev_hz, int pre, int post);
/* encode and queue: the packet's bytes, or -1..-4 as sbx_fx25_encode,
 * -5 busy or bad handle */
int  sbx_fx25_tx_send(void *h, const uint8_t *frame, int len, int check);
int  sbx_fx25_tx_read(void *h, int16_t *out, int n);
int  sbx_fx25_tx_busy(void *h);
void sbx_fx25_tx_abort(void *h);

#ifdef __cplusplus
}
#endif

#endif
