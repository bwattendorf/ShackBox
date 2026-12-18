/* JT9 for ShackBox (shackbox-modes, crates/jt9 and
 * crates/shackbox-ffi/src/jt9_if.rs): receive, symbol encoding and
 * transmit samples.
 *
 * JT9 (K1JT): 85 symbols of 0.576 s (49 s) in a one-minute period; 16
 * sync symbols at the sync tone, 69 data symbols at tones 1..8 above it,
 * 1.736 Hz apart (9-FSK, 15.6 Hz wide). The same 72-bit messages as JT65
 * (sbx_jt65_check tells how a text will be read back), K = 32 rate 1/2
 * convolutional code, Fano decoder; no CRC: decodes are kept only when the
 * signal carries their tones.
 *
 * Receive: sbx_rxmode_claim(SBX_RXMODE_JT9) first (the receiver, about
 * 800 kB, is in the shared work area); at each UTC minute sbx_jt9_start(),
 * then push 12 kHz signed 16-bit mono audio; after 55 s sbx_jt9_finish()
 * from a low-priority task (about 0.15 s a minute on a PC; NOT measured
 * on the ARM) and read the decodes, which stay readable after the area is
 * released. A window of 1778 Hz is searched at a time. Decoded real JT9
 * signals from a recording on a PC; not tried on a radio, and the audio
 * feed it needs is not wired.
 *
 * Transmit: samples only, nothing here keys a radio; anything that keys
 * must go through the transmit switch, the power cap and the watchdog.
 * Integers and pointers only; one task. */
#ifndef SHACKBOX_JT9_H
#define SHACKBOX_JT9_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define SBX_JT9_SYMBOLS 85
#define SBX_JT9_MAX_DECODES 16
#define SBX_JT9_TX_SAMPLES 1175040   /* frequency samples (24 kHz) in a transmission */

struct sbx_jt9_decode {
    char     text[24];      /* NUL-terminated */
    int32_t  freq_dhz;      /* sync tone, audio Hz * 10 */
    int16_t  snr_db;        /* in 2500 Hz (estimate) */
    int16_t  dt_cs;         /* start vs 1 s into the minute, hundredths of a second */
};

int      sbx_jt9_start(int fmin_hz, int fmax_hz);  /* 0, or -1: JT9 does not hold the area */
int      sbx_jt9_range(int *lo_hz, int *hi_hz);    /* 0, or -1 */
int      sbx_jt9_set_steps(int n);                 /* Fano steps per candidate (200000); 0 or -1 */
void     sbx_jt9_push(const int16_t *samples, uint32_t n);
uint32_t sbx_jt9_seconds(void);
int      sbx_jt9_finish(void);                     /* decodes, or -1 */
int      sbx_jt9_decode(int i, struct sbx_jt9_decode *out);   /* 0, or -1 */

int      sbx_jt9_encode(const char *text, uint8_t out[SBX_JT9_SYMBOLS]);  /* 0 sync, 1..8 data; 0 or -1 */

/* Transmit samples (no keying): 0 or -1 bad text (audio: -2 bad rate, a
 * multiple of 12000 up to 96000). next: samples written, 0 when over. */
int      sbx_jt9_tx_start(const char *text, int offset_hz);
int      sbx_jt9_tx_next(int16_t *out, int n);
int      sbx_jt9_tx_busy(void);
int      sbx_jt9_tx_symbols(void);
void     sbx_jt9_tx_abort(void);
int      sbx_jt9_audio_start(const char *text, int rate_hz, int base_dhz, int amplitude);
int      sbx_jt9_audio_next(int16_t *out, int n);

#ifdef __cplusplus
}
#endif
#endif
