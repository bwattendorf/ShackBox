/* PSK31, PSK63 and PSK125 (BPSK with G3PLX Varicode, ITU-R M.2034) for
 * ShackBox (shackbox-modes, crates/psk and
 * crates/shackbox-ffi/src/psk_if.rs).
 *
 * Receive: push SSB audio (8000, 12000, 16000, 24000 or 48000 Hz, signed
 * 16-bit mono) with the signal near centre_hz; the AFC follows it up to
 * about 50 Hz away (60 Hz at most), and the squelch prints nothing on
 * noise. Tested on synthetic audio only.
 * Integers and pointers only; one task. */
/* SDK: private */
/* Transmit: queue text and take audio samples; a 0 bit is a phase
 * reversal with cosine amplitude shaping. The transmit side is AUDIO
 * ONLY: it keys nothing, and must go through the transmit switch, power
 * cap and watchdog. Nothing on air. */
/* SDK: public */
#ifndef SHACKBOX_PSK_H
#define SHACKBOX_PSK_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define SBX_PSK31  0
#define SBX_PSK63  1
#define SBX_PSK125 2

struct sbx_psk_counts {
    uint32_t symbols;       /* symbols decided */
    uint32_t chars;         /* characters decoded (CR and controls too) */
    uint32_t bad_codes;     /* Varicode patterns not in the table */
    uint32_t slips;         /* symbols added or dropped by the timing */
    uint32_t lost;          /* characters dropped: the 256-byte ring full */
};

int  sbx_psk_rx_init(int mode, int rate_hz, int centre_hz);  /* 0, or -1 */
int  sbx_psk_rx_retune(int centre_hz);                       /* 0, or -1 */
void sbx_psk_rx_set_squelch(int percent);                    /* 0..100, default 45 */
void sbx_psk_rx_push(const int16_t *x, int n);
int  sbx_psk_rx_read(char *out, int cap);                    /* printable ASCII and LF */
int  sbx_psk_rx_open(void);                                  /* 1: squelch open */
int  sbx_psk_rx_quality(void);                               /* 0..100 */
int  sbx_psk_rx_afc_dhz(void);                               /* AFC, tenths of a Hz */
void sbx_psk_rx_counts(struct sbx_psk_counts *out);

/* SDK: private */
int  sbx_psk_tx_config(int mode, int rate_hz, int freq_hz, int level); /* 0, or -1 */
int  sbx_psk_tx_send(const char *text);     /* bytes queued (256 max), -1 not configured */
int  sbx_psk_tx_queued(void);
void sbx_psk_tx_start(void);                /* fade in, ~1.5 s of reversals, then text */
void sbx_psk_tx_finish(void);               /* after the queue: carrier tail, fade out */
void sbx_psk_tx_stop(void);                 /* at once, queue dropped */
int  sbx_psk_tx_active(void);
int  sbx_psk_tx_audio(int16_t *out, int n); /* samples written; < n only at the end */
/* SDK: public */

#ifdef __cplusplus
}
#endif
#endif
