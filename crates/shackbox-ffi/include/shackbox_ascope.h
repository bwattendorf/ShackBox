/* Audio scope for ShackBox (shackbox-modes, crates/ascope and
 * crates/shackbox-ffi/src/ascope_if.rs): the receive audio's spectrum
 * as lines of 0..255 levels, for a spectrum display and a waterfall
 * (stock IC-705 parity). Push the audio feed (signed 16-bit mono, 8000 to
 * 48000 Hz); a 1024-point FFT (Hann, half overlap) after decimation to
 * the span; each column the strongest bin it covers, in dB; optional
 * averaging. Levels are relative (the feed is after the radio's AGC).
 * About 19.5 kB of static memory. Tested on synthetic audio only.
 * Integers and pointers only; one task. */
#ifndef SHACKBOX_ASCOPE_H
#define SHACKBOX_ASCOPE_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* 0, or -1 if refused. */
int  sbx_ascope_init(int rate_hz, int span_hz, int width, int top_db, int range_db, int avg);
void sbx_ascope_push(const int16_t *x, int n);
/* Values copied (width), or 0 if no new line since the last call. */
int  sbx_ascope_read_line(uint8_t *out, int cap);
int  sbx_ascope_column_hz(int col);

#ifdef __cplusplus
}
#endif

#endif
