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
 * RECEIVE ONLY. Integers and pointers only; one task. */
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

#ifdef __cplusplus
}
#endif

#endif
