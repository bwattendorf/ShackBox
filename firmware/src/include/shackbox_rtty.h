/* RTTY (ITA2 Baudot, FSK) for ShackBox (shackbox-modes, crates/rtty and
 * crates/shackbox-ffi/src/rtty_if.rs).
 *
 * Receive: push SSB audio (8000, 12000, 24000 or 48000 Hz, signed 16-bit
 * mono) and read decoded ASCII. Integers and pointers only.
 *
 * Baud codes: 0 = 45.45, 1 = 50, 2 = 75, 3 = 100. The tones are `mark_hz`
 * and `mark_hz + shift_hz` (2125 / 2295 is the amateur custom); `reverse`
 * puts space below mark. */
/* SDK: private */
/* Transmit: queue text, then run tx_sample like a struct dv_mode (3
 * frequency samples per call, Q15 of 4000 Hz, at 24 kHz). Characters Baudot
 * lacks are dropped on send. Nothing goes on the air before a bench check of
 * deviation and spectrum. */
/* SDK: public */
#ifndef SHACKBOX_RTTY_H
#define SHACKBOX_RTTY_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

int  sbx_rtty_rx_init(int rate_hz, int baud_code, int mark_hz, int shift_hz, int reverse); /* 0, or -1 */
void sbx_rtty_rx_set_usos(int on);                 /* unshift on space, default on */
void sbx_rtty_rx_set_squelch(int tenths);          /* default sbx_rtty_default_squelch() */
int  sbx_rtty_default_squelch(void);
void sbx_rtty_rx_push(const int16_t *x, int n);
int  sbx_rtty_rx_read(char *out, int cap);         /* decoded characters; CR LF as sent */
int  sbx_rtty_rx_signal(void);                     /* 1 while a tone pair is up */
int  sbx_rtty_rx_lost(void);                       /* dropped because the 256-byte ring was full */

/* SDK: private */
int  sbx_rtty_tx_config(int baud_code, int mark_hz, int shift_hz, int reverse); /* 0, or -1 */
int  sbx_rtty_tx_send(const char *text);           /* bytes taken (queue is 256) */
int  sbx_rtty_tx_queued(void);
void sbx_rtty_tx_keep_open(int on);                /* idle on mark when dry instead of ending */
void sbx_rtty_tx_start(void);
int  sbx_rtty_tx_sample(int16_t mic, int16_t *out3);   /* 1 while sending */
void sbx_rtty_tx_stop(void);
/* SDK: public */

#ifdef __cplusplus
}
#endif
#endif
