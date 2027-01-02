/* SSTV. Mode codes: 1 Martin M1, 2 Martin M2, 3 Scottie S1, 4 Scottie S2,
 * 5 Scottie DX, 6 Robot 36, 7 Robot 72, 8 PD90, 9 PD120, 10 PD180.
 * Sizes: 320 x 256, except Robot (320 x 240) and PD120/PD180 (640 x 496):
 * ask sbx_sstv_width() / sbx_sstv_height(). Receive starts with only Martin
 * M1 and M2 enabled (as before these modes were added); sbx_sstv_rx_modes()
 * lets the others in.
 *
 * Receive: 12 kHz audio in (sbx_audio_add(12000, ...) feeds it), a
 * callback per line out. Pixels are R, G, B bytes, width x 3 bytes a line.
 * Integers and pointers only. One task; callbacks must not call back in.
 *
 * Timings and VIS codes are from the Dayton Paper (J. L. Barber N7CXI); none of
 * it has been checked against another SSTV program or a real recording. The receiver needs about 50 ms
 * of audio after the last line to finish it.
 */
/* SDK: private */
/* Transmit: audio samples out (an audio mode, so it needs the audio transmit
 * path), the picture pulled line by line. */
/* SDK: public */
#ifndef SHACKBOX_SSTV_H
#define SHACKBOX_SSTV_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* A picture goes on through a fade: its lines keep their time, drawn from
 * what is heard (noise), and it is there again when the signal is. One whose
 * VIS was not heard is joined late, by the length and spacing of its syncs:
 * its line 0 is then the first line received.
 *
 * start(mode): a picture begins. line(y, rgb): line y (0..height-1) is in,
 * width x 3 bytes, valid during the call only; lines come in order (Robot 36
 * and PD hand over two at a time). end(lost): 0 = its
 * length is over; 1 = the signal went and never came back, or a new picture
 * (its start comes next) cut this one short. */
void sbx_sstv_rx_set(void (*start)(int mode),
                      void (*line)(int y, const uint8_t *rgb),
                      void (*end)(int lost));
void sbx_sstv_rx_reset(void);
int  sbx_sstv_rx_busy(void);
void sbx_sstv_rx_push(const int16_t *x, uint32_t n);
/* Modes that may start a received picture: bit (code - 1) for each. At start
 * 0x3 (M1, M2). Returns the mask now in force; 0x3ff is every mode. */
uint32_t sbx_sstv_rx_modes(uint32_t mask);

/* SDK: private */
/* picture(y, rgb) must fill rgb[0 .. width x 3) with line y. Returns 1 if
 * started. */
int      sbx_sstv_tx_start(int mode, uint32_t rate, void (*picture)(int y, uint8_t *rgb));
/* Up to n samples; 0 when finished. */
uint32_t sbx_sstv_tx_read(int16_t *out, uint32_t n);
/* As sbx_sstv_tx_read, but frequency samples for Open705's transmit path
 * (start at rate 24000): Q15 of 4000 Hz, the tone the audio would have
 * (1100..2300 Hz). SSTV is constant-envelope FM, so this needs no SSB
 * audio path. Use this or sbx_sstv_tx_read for a picture, not both.
 * Samples only: whether they go out is the firmware's transmit check. */
uint32_t sbx_sstv_tx_read_freq(int16_t *out, uint32_t n);
/* SDK: public */

/* Receive in memory the caller gives (from its heap while the SSTV page is
 * open, say) instead of this library's static state: a program that
 * receives only through these links none of the sbx_sstv_rx_* state (about
 * 31 kB of RAM). Same receiver, same callbacks, one per area.
 *   size: bytes needed for a receiver taking `modes` (bits as in
 *     sbx_sstv_rx_modes): about 14 kB when they are all among M1, M2, S1,
 *     S2, Robot 36 and 72, about 31 kB with Scottie DX or a PD mode.
 *   init: make one in mem (len bytes, any alignment), taking `modes`, no
 *     callbacks; 0, -1 mem is NULL, -2 len under size(modes).
 *   modes: as sbx_sstv_rx_modes; leaves out modes the area's size does not
 *     take (a 14 kB area never takes Scottie DX or PD).
 *   signal: of the picture coming in (or the last one): 1 its signal is
 *     gone now, 2 it went and came back, 4 joined late, 8 a picture is on
 *     and its last two syncs or more were not found. Not from a callback.
 *   done: mark the area unused before freeing it.
 * With a mem not made by init (or after done) every call does nothing and
 * returns 0. */
uint32_t sbx_sstv_rxw_size(uint32_t modes);
int      sbx_sstv_rxw_init(void *mem, uint32_t len, uint32_t modes);
uint32_t sbx_sstv_rxw_modes(void *mem, uint32_t mask);
void     sbx_sstv_rxw_set(void *mem, void (*start)(int mode),
                          void (*line)(int y, const uint8_t *rgb),
                          void (*end)(int lost));
void     sbx_sstv_rxw_reset(void *mem);
int      sbx_sstv_rxw_busy(void *mem);
void     sbx_sstv_rxw_push(void *mem, const int16_t *x, uint32_t n);
uint32_t sbx_sstv_rxw_signal(void *mem);
void     sbx_sstv_rxw_done(void *mem);

/* Seconds a whole picture takes; 0 for an unknown mode. */
uint32_t sbx_sstv_seconds(int mode);
/* Pixels a line and lines a picture; 0 for an unknown mode. */
uint32_t sbx_sstv_width(int mode);
uint32_t sbx_sstv_height(int mode);

#ifdef __cplusplus
}
#endif

#endif
