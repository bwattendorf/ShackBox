/* MSK144 for ShackBox (shackbox-modes, crates/msk144 and
 * crates/shackbox-ffi/src/msk144_if.rs): a meteor-scatter receiver for
 * strong pings. Receive only: there is no transmit half.
 *
 * The signal is from the published description (S. Franke K9AN and
 * J. Taylor K1JT, "The MSK144 Protocol for Meteor-Scatter Communication",
 * QEX September/October 2017); the sync word, the 77-bit message (FT8's
 * form) and its 13-bit CRC are facts from JJ1BBY's MSK144 receiver (MIT).
 * No WSJT-X or other GPL source was read. See docs/PROVENANCE.md.
 *
 * Decodes real signals: checked on two recordings from the WSJT project's
 * samples, on a PC, not on a radio. The parity bits are not used (how they
 * are made is not published), so no errors are corrected: strong pings
 * only, and the short "Sh" messages are not read.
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
    char     text[32];       /* NUL-terminated */
    int32_t  start_sample;   /* first frame start, samples into the slot */
    int16_t  freq_off_hz;    /* audio offset from 1500 Hz, Hz */
    int16_t  frames;         /* frames averaged */
    int16_t  snr_db;         /* in 2500 Hz, a rough estimate */
};

/* Set the frequency-offset search about 1500 Hz, Hz (min <= 0 <= max,
 * step >= 1). The default is -100..100 in 20 Hz steps. */
void sbx_msk144_set_search(int min_hz, int max_hz, int step_hz);

/* Decode a slot of 12 kHz signed 16-bit mono audio; writes up to `max`
 * (capped at 4) messages into `out`, returns how many were found. */
int sbx_msk144_decode(const int16_t *samples, int n, struct sbx_msk144_decode *out, int max);

#ifdef __cplusplus
}
#endif

#endif
