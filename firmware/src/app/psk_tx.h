/* PSK31 / PSK63 transmit (psk_tx.c): a typed line from the PSK page's TX
 * key, on the shared transmit path (gen_tx.h) as AUDIO, with
 * shackbox-modes' modulator (shackbox_psk.h sbx_psk_tx_*: BPSK, Varicode,
 * cosine-shaped reversals).
 *
 * NOT BENCH-TESTED, and it cannot transmit in this build: PSK's amplitude
 * goes through zero, so it needs the ARM's sound as the transmit audio
 * (the SHARC's source 4), which is compiled off (radio.h
 * TX_AUDIO_ARM_ENABLED 0) until src/dsp/TX_AUDIO.md's bench checks pass;
 * gen_tx refuses every AUDIO start until then. After that it is still
 * locked by GEN_TX_BENCH_PSK (gen_tx.h) until its own bench check
 * (docs/TX_STATUS.md: spectrum, IMD, decode).
 *
 * How it sends: the line's OK (the operator's touch) arms PSK
 * (gen_tx_arm), loads the modulator (12 kHz, the page's mode and carrier
 * Hz, peak PSK_TX_LEVEL) with the text and a line end, and starts at once
 * (gen_tx_start: USB or LSB, TXG_SRC_PSK's limits). gen_tx sends
 * GEN_TX_LEAD_MS of silence, the modulator's fade-in and about 1.5 s of
 * reversals, the text, its carrier tail and fade-out, then its own tail,
 * and lets go. One OK, one line; PSK is disarmed after it. */
#ifndef PSK_TX_H
#define PSK_TX_H

#include <stdint.h>

#define PSK_TX_TEXT  49                 /* a line's bytes, its NUL counted: 48 is ~25 s of PSK31 at worst */
#define PSK_TX_ASK_S 30                 /* the most radio.c gives a request */
#define PSK_TX_LEVEL 29000              /* the modulator's peak: about -1 dBFS (TX_AUDIO.md) */
#define PSK_TX_LEAD_MS 100              /* silence first: the T/R relays and the SHARC's fade-in */
#define PSK_TX_TAIL_MS 50

/* The gui task, the line's OK: send @text (printable ASCII; the rest
 * dropped by the modulator) in @mode (0 PSK31, 1 PSK63) with the carrier
 * at @audio_hz (200..3000), at @hz in @radio_mode. TXG_OK: started (radio.c
 * may still refuse: psk_tx_status says so); else why not, nothing
 * queued or asked: TXG_TX_OFF (first), TXG_LOCKED (the bench switch; the
 * ARM's sound compiled off; empty, too long or a bad setting; something
 * else transmitting), TXG_NO_OPERATOR, TXG_NO_MODE (not USB or LSB),
 * TXG_OUT_OF_BAND. */
int psk_tx_send(const char *text, int mode, int audio_hz, uint32_t hz, int radio_mode);
void psk_tx_poll(void);                 /* the gui task, often while the page is open */
void psk_tx_stop(void);                 /* the page closed */
int psk_tx_on_air(void);                /* started, until gen_tx has let go */

#endif
