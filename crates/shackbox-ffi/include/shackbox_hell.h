/* Feld Hell (Hellschreiber) for ShackBox (shackbox-modes, crates/hell and
 * crates/shackbox-ffi/src/hell_if.rs).
 *
 * Hell sends text as a picture: 7 pixels a column, 7 columns a character,
 * 122.5 pixels a second, one audio tone keyed on and off. Receive gives
 * columns of seven grey pixels (top first, 0 off .. 255 on) for a screen to
 * draw, scrolling; there is no text. Where a column starts is not in the
 * signal: call sbx_hell_rx_slip() until the picture reads. The first couple
 * of columns after the tone appears may be wrong.
 *
 * Transmit makes 24 kHz AUDIO (Open705's mode transmit path takes frequency,
 * so there is no dv_mode here; it needs an SSB audio transmit path). Not
 * tested on a radio; the SSB audio tap for receive is not in the ShackBox firmware yet.
 * Integers and pointers only. */
#ifndef SHACKBOX_HELL_H
#define SHACKBOX_HELL_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

int  sbx_hell_rx_init(int rate_hz, int tone_hz);   /* 8000/12000/24000/48000; 0, or -1 */
/* speed: 0 Feld Hell (122.5 pixels/s, the default), 1 Slow Hell (14/s) */
int  sbx_hell_rx_init_speed(int rate_hz, int tone_hz, int speed); /* 0, or -1 */
void sbx_hell_rx_slip(void);
void sbx_hell_rx_push(const int16_t *x, int n);
int  sbx_hell_rx_read(uint8_t *out, int max_cols); /* 7 bytes a column; returns columns */
int  sbx_hell_rx_signal(void);
int  sbx_hell_rx_lost(void);                       /* columns dropped, ring of 20 full */

int  sbx_hell_tx_config(int tone_hz);              /* 0, or -1 */
int  sbx_hell_tx_speed(int speed);                 /* 0 Feld, 1 Slow; 0, or -1 (also while sending) */
int  sbx_hell_tx_send(const char *text);           /* bytes taken (queue is 128) */
int  sbx_hell_tx_queued(void);
void sbx_hell_tx_start(void);                      /* sends the queue, then ends */
int  sbx_hell_tx_audio(int16_t *out, int n);       /* samples written; 0 when finished */
void sbx_hell_tx_stop(void);

#ifdef __cplusplus
}
#endif
#endif
