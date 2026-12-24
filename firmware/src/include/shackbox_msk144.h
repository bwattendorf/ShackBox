/* MSK144 for ShackBox (shackbox-modes, crates/msk144 and
 * crates/shackbox-ffi/src/msk144_if.rs): meteor-scatter transmit samples
 * and a ping-finding receiver.
 *
 * Written from the published protocol description (S. Franke K9AN and
 * J. Taylor K1JT, "The MSK144 Protocol for Meteor-Scatter Communication",
 * QEX September/October 2017), not from WSJT-X or any other GPL source.
 * Physical layer per the paper: continuous-phase MSK (offset-QPSK,
 * half-sine 1 ms pulses) at 2000 baud, 1500 Hz carrier (tones 1000 and
 * 2000 Hz), the 144-bit frame {S8, D48, S8, D80} sent as a sequence of
 * identical frames; a 72-bit message, an 8-bit CRC and a (128,80) LDPC
 * code; the receiver finds short pings in a slot and coherently averages
 * up to seven frames.
 *
 * NOT bit-compatible with WSJT-X: the paper does not publish the LDPC
 * matrix or the S8 sync word (they are in WSJT-X, which was not read), so
 * the matrix and sync word here are our own, built to the paper's stated
 * shape. The crate's own encoder and decoder round-trip; nothing here was
 * tested against a real MSK144 signal. See docs/PROVENANCE.md.
 *
 * Transmit: samples only, nothing here keys a radio; anything that keys
 * must go through the transmit switch, the power cap and the watchdog.
 * Integers and pointers only; one task. */
#ifndef SHACKBOX_MSK144_H
#define SHACKBOX_MSK144_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define SBX_MSK144_MAX_DECODES 4
#define SBX_MSK144_FRAME_SAMPLES 864   /* one frame at 12 kHz (72 ms) */

struct sbx_msk144_decode {
    char     text[24];       /* NUL-terminated */
    int32_t  start_sample;   /* first frame start, samples into the slot */
    int16_t  freq_off_hz;    /* audio offset from 1500 Hz, Hz */
    int16_t  frames;         /* frames coherently averaged */
    int16_t  snr_db;         /* rough estimate */
};

/* Samples needed for n_frames frames (size the transmit buffer with this). */
int sbx_msk144_tx_len(int n_frames);

/* Build n_frames identical frames of `text` into `out` (room for `cap`
 * samples), 12 kHz signed 16-bit mono, peak amplitude `amp` (0..32767).
 * Returns the samples written, -1 on bad text, -2 if the buffer is small. */
int sbx_msk144_tx(const char *text, int n_frames, int amp, int16_t *out, int cap);

/* Set the frequency-offset search about 1500 Hz, Hz (min <= 0 <= max,
 * step >= 1). The default is -100..100 in 10 Hz steps. */
void sbx_msk144_set_search(int min_hz, int max_hz, int step_hz);

/* Decode a slot of 12 kHz signed 16-bit mono audio; writes up to `max`
 * (capped at 4) messages into `out`, returns how many were found. */
int sbx_msk144_decode(const int16_t *samples, int n, struct sbx_msk144_decode *out, int max);

#ifdef __cplusplus
}
#endif

#endif
