/* DTMF send (dtmf_tx.c): a DTMF memory's code from the DTMF page's SEND
 * key, in FM, on the shared transmit path (gen_tx.h) as FREQ: the two
 * tones (and a CTCSS tone, if asked) made here as the FM transmitter's
 * deviation, as a microphone's tones would be after the radio's
 * pre-emphasis. FREQ carries it because in FM the frequency IS the
 * modulation: the sum of the tones is a constant-envelope FM signal, so
 * none of the ARM's transmit audio (TX_AUDIO_ARM_ENABLED, compiled off)
 * is needed.
 *
 * NOT BENCH-TESTED. Locked by GEN_TX_BENCH_DTMF (gen_tx.h) until its
 * bench check (docs/TX_STATUS.md: deviation, the tones, a decoder).
 *
 * The tones: ITU-T Q.23 (the 4 x 4 frequencies: rows 697, 770, 852,
 * 941 Hz, columns 1209, 1336, 1477, 1633 Hz). Timing: each digit's tone
 * pair for the page's SPEED (100..500 ms), then as long a pause; ITU-T
 * Q.24's shortest tone and pause (40 ms each, the strictest of the
 * administrations it lists) are well inside it. Each tone burst rises and
 * falls over DTMF_TX_RAMP_MS (raised cosine) so it does not splatter.
 * Levels: the pair's peak deviation DTMF_TX_DEV_HZ; each tone's
 * deviation in proportion to its frequency (the 6 dB an octave a
 * receiver's de-emphasis takes off again, so the tones come out of a
 * repeater's receiver at the same level), the column tone a further
 * DTMF_TX_TWIST_DB higher (the usual "high group louder" twist, inside
 * what Q.24's administrations accept). A CTCSS tone (0.1 Hz units, as
 * the repeater directory keeps it) adds DTMF_TX_CTCSS_DEV_HZ under it for
 * the whole transmission, lead and tail included.
 *
 * Only FM: DTMF is for repeaters and links on FM. SSB would need the
 * two tones as audio (the AUDIO carrier and TX_AUDIO.md's checks) and has
 * no user here: not built.
 *
 * How it sends: SEND (the operator's touch) arms DTMF (gen_tx_arm), keeps
 * the code, and starts at once (gen_tx_start: FM, TXG_SRC_DTMF's
 * limits). Once keyed the voc task sends DTMF_TX_LEAD_MS of carrier (the
 * repeater's receiver and tone decoder opening), the digits, then
 * DTMF_TX_TAIL_MS, and gen_tx lets go. One SEND, one code; disarmed
 * after. */
#ifndef DTMF_TX_H
#define DTMF_TX_H

#include <stdint.h>

#define DTMF_TX_CODE      25            /* a code's bytes, its NUL counted: dtmf.h DTMF_LEN + 1 */
#define DTMF_TX_ASK_S     26            /* 24 digits at 500 ms + 500 ms, the lead and tail: 24.4 s */
#define DTMF_TX_SPEED_MIN 40            /* ms: ITU-T Q.24's shortest tone (and pause) */
#define DTMF_TX_SPEED_MAX 500           /* ms: the page's slowest */
#define DTMF_TX_LEAD_MS   300           /* carrier first */
#define DTMF_TX_TAIL_MS   100
#define DTMF_TX_RAMP_MS   5             /* each burst's rise and fall */
#define DTMF_TX_DEV_HZ    3000          /* the pair's peak deviation */
#define DTMF_TX_TWIST_DB  2             /* the column (high) tone this much over the row tone */
#define DTMF_TX_CTCSS_DEV_HZ 500        /* a CTCSS tone's deviation */
#define DTMF_TX_CTCSS_MIN 670           /* 67.0 Hz .. */
#define DTMF_TX_CTCSS_MAX 2541          /* .. 254.1 Hz, 0.1 Hz units */

/* The gui task, SEND: @code (0-9, A-D, *, #, 24 at most) at @speed_ms
 * (each tone and each pause), with a CTCSS tone of @ctcss_dhz (0.1 Hz;
 * 0 none), at @hz in @radio_mode. TXG_OK: started (radio.c may still
 * refuse: dtmf_tx_on_air goes back to 0, gen_tx_result says so); else why
 * not, nothing asked: TXG_TX_OFF (first), TXG_LOCKED (the bench switch; a
 * bad code, speed or tone; a code already sending; something else
 * transmitting), TXG_NO_OPERATOR, TXG_NO_MODE (not FM),
 * TXG_OUT_OF_BAND. */
int dtmf_tx_send(const char *code, int speed_ms, int ctcss_dhz, uint32_t hz, int radio_mode);
void dtmf_tx_poll(void);                /* the gui task, often while the page is open */
void dtmf_tx_stop(void);                /* the page closed */
int dtmf_tx_on_air(void);               /* started, until gen_tx has let go */
int dtmf_tx_locked(void);               /* its bench switch (or the console) still locks it */

/* @digit's tones, Hz (Q.23): 1, or 0 for anything that is not a digit */
int dtmf_tx_pair(int digit, int *row_hz, int *col_hz);

#endif
