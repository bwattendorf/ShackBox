/* 9600 baud G3RUH FSK packet receive for ShackBox (shackbox-modes,
 * crates/g3ruh and crates/shackbox-ffi/src/g3ruh_if.rs).
 *
 * Push FM discriminator samples (signed 16-bit, any scale, either
 * polarity, 24000 Hz or more); a low-pass, DC removal and a data slicer
 * with Gardner clock recovery find the bits, then the G3RUH descrambler
 * (1 + x^12 + x^17), NRZI and HDLC give AX.25 frames.
 *
 * NEEDS A WIDE DISCRIMINATOR: 9600 baud with 3 kHz deviation needs an IF
 * filter of about +-7 kHz and the discriminator output unfiltered to
 * about 5 kHz. Open705's FM path (24 kHz, narrow FM filter) does not give
 * that yet; this waits for DSP work. Tested on synthetic samples only
 * (24 and 48 kHz); never on a radio or against another station.
 * Integers and pointers only; one task.
 *
 * TRANSMIT IS LIBRARY ONLY (sbx_g3ruh_tx_*, added 2026-12-21): an AX.25
 * frame into frequency samples (Q15 of 4000 Hz) for direct FM: HDLC with
 * FCS and stuffing, NRZI, the same scrambler, a raised-cosine pulse
 * (roll-off 0.5, our own shape, not G3RUH's EPROM filter), so the
 * baseband ends at 7.2 kHz. Read back by this receiver only (PC tests);
 * never against another 9600 TNC, never keyed. NOTHING HERE KEYS: a
 * firmware hook must ask through tx_guard (Transmit OFF by default, the
 * power cap, SWR trip, watchdog) and stays locked until the bench check
 * (deviation, spectrum, a second TNC). Whether the SHARC's FM modulator
 * passes a 7 kHz baseband is not known. Memory is the caller's
 * (sbx_g3ruh_tx_bytes(), 8-byte aligned; ~2.5 KB, and the init passes
 * that much through the caller's stack once). */
#ifndef SHACKBOX_G3RUH_H
#define SHACKBOX_G3RUH_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

struct sbx_g3ruh_status {
    uint32_t bits;      /* bits decided */
    uint32_t frames;    /* frames with a good FCS */
    uint32_t dropped;   /* good frames lost to a full queue (4 frames) */
    int32_t dcd;        /* 1 while the eye is open */
    int32_t eye_pct;    /* eye opening 0..100 */
    int32_t clock_ppm;  /* bit clock correction (positive: sender slow) */
    int32_t dc;         /* DC removed, input units */
};

int  sbx_g3ruh_init(int rate_hz);   /* 0, or -1 if refused */
void sbx_g3ruh_reset(void);
void sbx_g3ruh_push(const int16_t *x, int n);
int  sbx_g3ruh_waiting(void);
/* Raw frame (no FCS); its length, or 0 if none waits. */
int  sbx_g3ruh_read_frame(uint8_t *out, int cap);
/* Next frame as NUL-terminated TNC2 text; length, 0 none, -1 not AX.25
 * or too long (the frame is used up either way). */
int  sbx_g3ruh_read_tnc2(char *out, int cap);
void sbx_g3ruh_status(struct sbx_g3ruh_status *out);

/* -- transmit, library only (see above). The handle is the memory. */
uint32_t sbx_g3ruh_tx_bytes(void);
/* rate_hz 24000..96000 (the frequency path: 24000), dev_hz 1000..3500,
 * pre/post flags 1..400. 1 built, 0 refused. */
int  sbx_g3ruh_tx_init(void *mem, uint32_t bytes, int rate_hz, int dev_hz, int pre, int post);
/* frame without FCS, 1..330 bytes. 1 queued, 0 refused. */
int  sbx_g3ruh_tx_send(void *h, const uint8_t *frame, int len);
/* up to n samples; fewer only at the end, 0 when idle */
int  sbx_g3ruh_tx_read(void *h, int16_t *out, int n);
int  sbx_g3ruh_tx_busy(void *h);
void sbx_g3ruh_tx_abort(void *h);

#ifdef __cplusplus
}
#endif

#endif
