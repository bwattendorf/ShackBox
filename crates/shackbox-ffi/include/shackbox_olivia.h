/* Olivia MFSK for ShackBox (shackbox-modes, crates/olivia and
 * crates/shackbox-ffi/src/olivia_if.rs).
 *
 * Modes are given as tones (2, 4, 8, 16, 32, 64) and bandwidth in Hz
 * (125, 250, 500, 1000, 2000); common ones are 8/500, 16/500, 32/1000,
 * 8/250, 4/250 and 16/1000. Very slow and very fast pairs are refused
 * (64/250, 32/125, 4/1000, ...; see crates/olivia).
 *
 * Receive: push 12 kHz signed 16-bit mono audio with the band centred near
 * centre_hz; signals up to two tone spacings off are found (the offset is
 * reported). A block (64 symbols) is printed only when it is clearly
 * better than noise gives, so noise prints nothing. Transmit: queue text
 * and take audio samples (for an SSB audio transmit path) or the
 * transmitter's frequency (sbx_olivia_tx_freq, for the digital FREQ path).
 * It keys nothing and must go through the transmit switch, power cap and
 * watchdog.
 *
 * Tested on synthetic audio against itself only; NOT checked against any
 * other Olivia program or station, and nothing on air.
 * The receiver (74 kB) is in the receivers' shared work area
 * (shackbox_rxmode.h): sbx_rxmode_claim(SBX_RXMODE_OLIVIA) before
 * sbx_olivia_rx_init, sbx_rxmode_release(SBX_RXMODE_OLIVIA) when the page
 * closes. While Olivia does not hold it the rx calls do nothing (rx_init
 * -1, the others 0). Each claim gives a new receiver. The transmitter is
 * its own small static (under 1 kB), apart from the receiver: the tx calls
 * need no claim, and a program that only sends links none of the
 * receiver. Integers and pointers only; one task. */
#ifndef SHACKBOX_OLIVIA_H
#define SHACKBOX_OLIVIA_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

struct sbx_olivia_counts {
    uint32_t blocks;        /* blocks printed */
    uint32_t chars;         /* characters in them (NUL idle too) */
    uint32_t misses;        /* expected blocks too weak while locked */
    uint32_t lost;          /* characters dropped: the 256-byte ring full */
};

int  sbx_olivia_rx_init(int tones, int bandwidth_hz, int centre_hz); /* 0, or -1 (also: area not held) */
/* Sync threshold 50..150 (default 90) and squelch 30..sync (default 54),
 * tenths of a standard deviation over noise; lower prints weaker signals
 * and more junk. Kept for later rx_init calls. 0, or -1 out of range. */
int  sbx_olivia_rx_thresholds(int sync_tenths, int squelch_tenths);
void sbx_olivia_rx_push(const int16_t *x, int n);                    /* 12 kHz */
int  sbx_olivia_rx_read(char *out, int cap);       /* printable ASCII and LF */
int  sbx_olivia_rx_locked(void);                   /* 1: locked on a signal */
int  sbx_olivia_rx_quality(void);                  /* 0..100, noise ~33 */
int  sbx_olivia_rx_offset_dhz(void);               /* offset, tenths of a Hz */
void sbx_olivia_rx_counts(struct sbx_olivia_counts *out);

int  sbx_olivia_tx_config(int tones, int bandwidth_hz, int rate_hz,
                          int centre_hz, int level);  /* 0, or -1 */
int  sbx_olivia_tx_send(const char *text);  /* bytes taken (256 queue), -1 not configured */
int  sbx_olivia_tx_queued(void);            /* CR LF counts two */
void sbx_olivia_tx_start(void);             /* NUL blocks while the queue is empty */
void sbx_olivia_tx_finish(void);            /* after the queue: pad the block, fade */
void sbx_olivia_tx_stop(void);              /* at once, queue dropped */
int  sbx_olivia_tx_active(void);
int  sbx_olivia_tx_audio(int16_t *out, int n); /* samples written; < n only at the end */
/* As tx_audio, but the transmitter's frequency for the digital FREQ path
 * (Q15 of 4000 Hz): one constant-envelope tone at a time, the same symbols
 * at the same times as the audio, gliding (raised cosine, half a symbol)
 * from tone to tone; not the audio's waveform (its overlapping bursts and
 * +-90 degree phase steps cannot be one frequency). Needs tx_config with
 * rate_hz 24000 and the band's top at most 3900 Hz, else 0. Use this or
 * tx_audio, not both. Read by our receiver only; NOT checked against
 * another Olivia program, NOT bench tested. */
int  sbx_olivia_tx_freq(int16_t *out, int n);  /* samples written; < n only at the end */

#ifdef __cplusplus
}
#endif
#endif
