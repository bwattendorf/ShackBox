/* FM Hell for ShackBox (shackbox-modes, crates/hell/src/fm.rs and
 * crates/shackbox-ffi/src/fmhell_if.rs).
 *
 * The same picture as Feld Hell (7 pixels a column, 7 columns a character,
 * 122.5 pixels a second), but each pixel is a FREQUENCY: ink is the upper of
 * two frequencies a shift apart, blank the lower. That is what Open705's FM
 * paths carry, so both ways are real dv_mode hooks: receive takes the FM
 * discriminator (24 kHz, 5 units a Hz), transmit gives 3 frequency samples a
 * call (Q15 of 4000 Hz).
 *
 * The default shift is 245 Hz, that of IZ8BLY's FSK-Hell (980 Hz black and
 * 1225 Hz white, i.e. ink LOW: see sbx_fmhell_tx_polarity and the receiver's
 * `reverse`). This is not the MSK "FM-Hell" of IZ8BLY and ZL1BPU (phase
 * continuous, 105 or 245 baud). Nothing was available to test against, so
 * both ends must be set to agree.
 * Receive gives columns of seven grey pixels (top first, 0 off .. 255 on) for
 * a scrolling picture; there is no text. Where a column starts is not in the
 * signal: call sbx_fmhell_rx_slip() until the picture reads. The first
 * couple of columns after the signal appears may be wrong. Where the radio
 * has a squelch, pass it to sbx_fmhell_rx_allow(): the receiver's own test
 * (two levels about a shift apart) is weak against FM noise.
 *
 * PC-tested only; nothing on air. Integers and pointers only. */
#ifndef SHACKBOX_FMHELL_H
#define SHACKBOX_FMHELL_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

int  sbx_fmhell_rx_init(int shift_hz, int reverse);   /* shift 20..1000; 0, or -1 */
void sbx_fmhell_rx_start(void);                       /* dv_mode rx_start */
int  sbx_fmhell_rx_speed(int speed);                  /* 0 Feld, 1 Slow Hell; restarts; 0, or -1 */
void sbx_fmhell_rx_slip(void);
void sbx_fmhell_rx_allow(int open);                   /* the radio's squelch */
void sbx_fmhell_rx_samples(const int16_t *x, int n);  /* dv_mode rx_samples */
int  sbx_fmhell_rx_read(uint8_t *out, int max_cols);  /* 7 bytes a column; returns columns */
int  sbx_fmhell_rx_signal(void);
int  sbx_fmhell_rx_lost(void);                        /* columns dropped, ring of 20 full */

int  sbx_fmhell_tx_config(int shift_hz, int centre_hz); /* 0, or -1 */
int  sbx_fmhell_tx_polarity(int ink_low);             /* 0, or -1 while sending */
int  sbx_fmhell_tx_speed(int speed);                  /* 0 Feld, 1 Slow; 0, or -1 (also while sending) */
int  sbx_fmhell_tx_send(const char *text);            /* bytes taken (queue is 128) */
int  sbx_fmhell_tx_queued(void);
void sbx_fmhell_tx_start(void);                       /* dv_mode tx_start */
int  sbx_fmhell_tx_sample(int16_t mic, int16_t *out3);/* 1 while sending */
void sbx_fmhell_tx_stop(void);

#ifdef __cplusplus
}
#endif
#endif
