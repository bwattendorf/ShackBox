/* Olivia transmit (olivia_tx.c): a typed line from the OLIVIA page's TX
 * key, on the shared transmit path (gen_tx.h, its FREQ carrier), with
 * shackbox-modes' Olivia transmitter (shackbox_olivia.h sbx_olivia_tx_*,
 * its frequency output sbx_olivia_tx_freq).
 *
 * NOT BENCH-TESTED. Locked by GEN_TX_BENCH_OLIVIA (gen_tx.h) until the
 * bench check in docs/TX_STATUS.md; "gen_tx unlock olivia" on the USB
 * console unlocks it for that check (not saved).
 *
 * What it sends: Olivia's symbols (the page's tones and bandwidth, the
 * band centred on the page's centre) as ONE constant-envelope tone at a
 * time, gliding from tone to tone: our own waveform for the digital
 * modes' modulator, not the usual Olivia audio (its overlapping shaped
 * bursts are not one frequency). Our receiver reads it; it is NOT checked
 * against any other Olivia program. USB only, HF only, the whole band
 * inside OLIVIA_TX_LOW_HZ..OLIVIA_TX_HIGH_HZ.
 *
 * How it sends: the line's OK (the operator's touch) arms Olivia
 * (gen_tx_arm) and starts at once (gen_tx_start: USB, HF, the band plan;
 * TXG_SRC_OLIVIA's limits, OLIVIA_TX_ASK_S at most: 48 characters in the
 * slowest mode, 8/250, take about 33 s). The voc task loads the
 * transmitter once keyed (it has the VFP; the gui task has not) and sends
 * the line, then the transmitter is let go. One OK, one line; Olivia is
 * disarmed after it. STOP, closing the page and Transmit OFF end it at
 * once. */
#ifndef OLIVIA_TX_H
#define OLIVIA_TX_H

#include <stdint.h>

#define OLIVIA_TX_TEXT    49            /* a line's bytes, its NUL counted */
#define OLIVIA_TX_ASK_S   40            /* the line in 8/250 and its fade, with margin */
#define OLIVIA_TX_HF_TOP  30000000u     /* HF only */
#define OLIVIA_TX_LOW_HZ  300           /* the band inside 300..2700 Hz */
#define OLIVIA_TX_HIGH_HZ 2700
#define OLIVIA_TX_RATE    24000         /* the FREQ carrier's samples a second */
#define OLIVIA_TX_LEVEL   16384         /* the library's level (the audio's; FREQ has none) */

/* 0: mode @mode_i (olivia_rx.h olivia_modes) centred at @centre_hz fits
 * inside OLIVIA_TX_LOW_HZ..OLIVIA_TX_HIGH_HZ; -1 not */
int olivia_tx_fits(int mode_i, int centre_hz);

/* The gui task, the line's OK: send @text (printable ASCII) in mode
 * @mode_i centred at @centre_hz, at @hz in @radio_mode. TXG_OK: armed and
 * asked for (radio.c may still refuse: tx_guard's note says why); else
 * why not, nothing kept, armed or asked:
 *   TXG_TX_OFF      SET > Function > Transmit OFF (checked first)
 *   TXG_NO_MODE     the radio not in USB
 *   TXG_OUT_OF_BAND not HF, or outside the band plan
 *   TXG_LOCKED      the bench switch (olivia_tx_locked()); the band
 *                   outside 300..2700 Hz (olivia_tx_fits); empty, too
 *                   long or not printable
 *   GEN_TX_BUSY     a transmission on or waiting
 *   TXG_NO_OPERATOR the panel not touched just now */
int olivia_tx_send(const char *text, int mode_i, int centre_hz, uint32_t hz, int radio_mode);
void olivia_tx_poll(void);              /* the gui task, often: disarmed once the line is over */
void olivia_tx_stop(void);              /* STOP, the page closed: gen_tx ends it at its next poll */
int olivia_tx_on_air(void);             /* started, until gen_tx has let go */
int olivia_tx_refused(void);            /* the last line: the library refused its settings */
int olivia_tx_locked(void);             /* the bench switch: locked */

#endif
