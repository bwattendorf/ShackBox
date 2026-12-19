/* Feld Hell transmit (feld_tx.c): a typed line from the HELL page's TX
 * key, in FELD mode, on the shared transmit path (gen_tx.h) as AUDIO, with
 * shackbox-modes' Feld Hell transmitter (shackbox_hell.h sbx_hell_tx_*: a
 * tone keyed on and off, 122.5 pixels a second, 2.5 characters a second,
 * the keying smoothed by a one-pole envelope of about 1.5 ms).
 *
 * NOT BENCH-TESTED, and it cannot transmit in this build: Feld Hell is an
 * on-off keyed tone, its amplitude goes through zero, so it needs the
 * ARM's sound as the transmit audio (the SHARC's source 4), which is
 * compiled off (radio.h TX_AUDIO_ARM_ENABLED 0) until src/dsp/TX_AUDIO.md's
 * bench checks pass; gen_tx refuses every AUDIO start until then. After
 * that it is still locked by GEN_TX_BENCH_FELD (gen_tx.h) until its own
 * bench check (docs/TX_STATUS.md: spectrum, keying, a second receiver).
 * FSK Hell (FM Hell) is a different transmitter, on FREQ: not here.
 *
 * The library gives 24 kHz; gen_tx takes 12 kHz: each pair of samples is
 * averaged (a two-tap filter, its null at 12 kHz; -0.07 dB at 1 kHz; a
 * keyed tone under 3 kHz with smoothed edges has little up there to
 * fold: test_feld_tx measures it) and raised from the library's 8000 peak to FELD_TX_LEVEL.
 *
 * How it sends: the line's OK (the operator's touch) arms Feld Hell
 * (gen_tx_arm), loads the transmitter (the page's tone) with the text, and
 * starts at once (gen_tx_start: USB or LSB, TXG_SRC_FELD's limits). gen_tx
 * sends FELD_TX_LEAD_MS of silence, the text, the library's blank tail,
 * then FELD_TX_TAIL_MS, and lets go. One OK, one line; disarmed after. */
#ifndef FELD_TX_H
#define FELD_TX_H

#include <stdint.h>

#define FELD_TX_TEXT    49              /* a line's bytes, its NUL counted: 48 is ~20 s */
#define FELD_TX_ASK_S   30              /* the most radio.c gives a request */
#define FELD_TX_LEVEL   29000           /* the peak: about -1 dBFS (TX_AUDIO.md) */
#define FELD_TX_LIB_PEAK 8000           /* the library's own peak (crates/hell modulator AMPLITUDE) */
#define FELD_TX_LEAD_MS 100             /* silence first: the T/R relays and the SHARC's fade-in */
#define FELD_TX_TAIL_MS 50
#define FELD_TX_TONE_MIN 300            /* the library's tone range, Hz */
#define FELD_TX_TONE_MAX 3000

/* The gui task, the line's OK: send @text (the library's font; others
 * dropped, lower case as upper) with the tone at @tone_hz, at @hz in
 * @radio_mode. TXG_OK: started (radio.c may still refuse: feld_tx_on_air
 * goes back to 0 and gen_tx_result says so); else why not, nothing queued
 * or asked: TXG_TX_OFF (first), TXG_LOCKED (the bench switch; the ARM's
 * sound compiled off; empty, too long or a tone out of range; a line
 * already sending; something else transmitting), TXG_NO_OPERATOR,
 * TXG_NO_MODE (not USB or LSB), TXG_OUT_OF_BAND. */
int feld_tx_send(const char *text, int tone_hz, uint32_t hz, int radio_mode);
void feld_tx_poll(void);                /* the gui task, often while the page is open */
void feld_tx_stop(void);                /* the page closed */
int feld_tx_on_air(void);               /* started, until gen_tx has let go */
int feld_tx_locked(void);               /* its bench switch (or the console) still locks it */

#endif
