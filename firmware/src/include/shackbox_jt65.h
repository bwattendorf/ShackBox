/* JT65 for ShackBox (shackbox-modes, crates/jt65 and
 * crates/shackbox-ffi/src/jt65_if.rs): receive, symbol encoding and
 * transmit samples.
 *
 * JT65 (K1JT): 126 symbols of 4096/11025 s (46.8 s), starting 1 s into
 * a UTC minute; 63 sync symbols at the sync tone, 63 data symbols at tones
 * 2..65 above it, 2.6917 Hz apart for JT65A (x2 B, x4 C). Messages: two
 * calls and a grid or report (CQ, QRZ, DE, CQ nnn; -01..-30, R-01..R-30,
 * RO, RRR, 73), or 13 characters of free text "0-9A-Z +-./?".
 * Reed-Solomon (63,12); no CRC: decodes are accepted only when the signal
 * carries every tone of the codeword.
 *
 * Receive: sbx_rxmode_claim(SBX_RXMODE_JT65) first (shackbox_rxmode.h;
 * the receiver, about 900 kB, is in the shared work area); at each UTC
 * minute sbx_jt65_start(), then push 12 kHz signed 16-bit mono audio; after
 * 52 s call sbx_jt65_finish() from a low-priority task (about 0.1-1.5 s on
 * a PC per minute; NOT measured on the ARM) and read the decodes, which
 * stay readable after the area is released. Starts from 0 to 5.2 s into
 * the minute are found. Decoded real JT65A (HF) and JT65B (EME) recordings
 * on a PC; not tried on a radio, and the audio feed it needs is not wired.
 *
 * Transmit: samples only, nothing here keys a radio. Frequency samples for
 * Open705's 24 kHz path (Q15 of 4000 Hz), or audio at any rate. Anything
 * that keys must go through the transmit switch, the power cap and the
 * watchdog; nothing has been checked on the bench.
 *
 * Integers and pointers only; one task. */
#ifndef SHACKBOX_JT65_H
#define SHACKBOX_JT65_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define SBX_JT65_A 0
#define SBX_JT65_B 1
#define SBX_JT65_C 2
#define SBX_JT65_SYMBOLS 126
#define SBX_JT65_MAX_DECODES 16
#define SBX_JT65_TX_SAMPLES 1123474   /* frequency samples (24 kHz) in a transmission */

struct sbx_jt65_decode {
    char     text[24];      /* NUL-terminated */
    int32_t  freq_dhz;      /* sync tone, audio Hz * 10 */
    int16_t  snr_db;        /* in 2500 Hz (estimate) */
    int16_t  dt_cs;         /* start vs 1 s into the minute, hundredths of a second */
    uint8_t  erasures;      /* erasures in the decoding that succeeded */
    uint8_t  changed;       /* hard decisions the decoder changed */
    uint16_t reserved;
};

/* Receive. start: 0; -1 JT65 does not hold the work area; -2 bad sub-mode.
 * The sync tone is searched from fmin_hz to fmax_hz; the top is lowered so
 * every tone stays inside the 2412 Hz kept (sbx_jt65_range tells). */
int      sbx_jt65_start(int submode, int fmin_hz, int fmax_hz);
int      sbx_jt65_range(int *lo_hz, int *hi_hz);   /* 0, or -1 */
int      sbx_jt65_set_trials(int n);               /* erasure patterns per candidate (3000); 0 or -1 */
void     sbx_jt65_push(const int16_t *samples, uint32_t n);
uint32_t sbx_jt65_seconds(void);                   /* audio taken this minute */
int      sbx_jt65_finish(void);                    /* decodes, or -1 */
int      sbx_jt65_decode(int i, struct sbx_jt65_decode *out);   /* 0, or -1 */

/* Messages. check: how the text will be read back, into out (cap bytes,
 * NUL-terminated): 1 standard message, 0 free text, -1 cannot be sent.
 * encode: the 126 tone numbers (0 sync, 2..65 data): 0, or -1. */
int      sbx_jt65_check(const char *text, char *out, int cap);
int      sbx_jt65_encode(const char *text, uint8_t out[SBX_JT65_SYMBOLS]);

/* Transmit samples (no keying). tx_start: sync tone offset_hz from the dial
 * (+-3000): 0; -1 bad text; -2 bad sub-mode. tx_next/audio_next: samples
 * written, 0 when the transmission is over. */
int      sbx_jt65_tx_start(const char *text, int submode, int offset_hz);
int      sbx_jt65_tx_next(int16_t *out, int n);
int      sbx_jt65_tx_busy(void);
int      sbx_jt65_tx_symbols(void);                /* 0..126 sent */
void     sbx_jt65_tx_abort(void);
int      sbx_jt65_audio_start(const char *text, int submode, int rate_hz, int base_dhz, int amplitude);
int      sbx_jt65_audio_next(int16_t *out, int n);
uint32_t sbx_jt65_seconds_to_start(uint32_t unix_seconds);

#ifdef __cplusplus
}
#endif
#endif
