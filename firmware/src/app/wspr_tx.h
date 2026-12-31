/* WSPR transmit (wspr_tx.c): one WSPR transmission per press of the WSPR
 * page's TX key, or one every 10, 20 or 30 minutes (#234, below), on the shared transmit path (gen_tx.h, its FREQ
 * carrier) with shackbox-modes' transmitter (shackbox_wspr.h).
 *
 * NOT BENCH-TESTED. Locked by GEN_TX_BENCH_WSPR (gen_tx.h) until the
 * bench check in docs/TX_STATUS.md; "gen_tx unlock wspr" on the USB
 * console unlocks it for that check (not saved).
 *
 * How it sends: the press arms WSPR (gen_tx_arm: Transmit ON, unlocked,
 * a touch on the panel just now), loads the message (our call and 4-
 * character grid, the FT8 settings' or the GPS's grid; the power from
 * Max TX Power, wspr_tx_dbm_of) and waits for the next even minute by
 * the GPS's UTC. WSPR_TX_KEY_MS into it, gen_tx_start() asks for the
 * transmission (TXG_SRC_WSPR: 120 s key-down, 5 tries, 6 an hour, 230 s
 * apart), USB only. The 162 symbols (110.6 s) go out as four tones
 * 1.46 Hz apart at the dial + the offset (WSPR_TX_HZ_DEF), and the
 * transmitter is let go. Then WSPR is disarmed: the next transmission
 * needs another press. Pressed again while waiting or sending: stopped.
 *
 * Every @every minutes (the press's own choice, never saved): it stays
 * armed and sends again that long after the last start, each time asked
 * for as above, so every check and limit holds (6 an hour is every 10
 * minutes). It ends, with a note: TX pressed, the page closed, Transmit
 * OFF, another mode armed, the radio tuned elsewhere, a transmission cut
 * (SWR, TOT), a latched safeguard, or a start the guard refuses for good.
 * A slot missed (busy, no UTC time, a refusal that may pass) is skipped.
 *
 * Who calls what: the gui task (the WSPR page) requests, polls, cancels;
 * the transmission's start and end are gen_tx's. */
#ifndef WSPR_TX_H
#define WSPR_TX_H

#include <stdint.h>

#define WSPR_TX_ASK_S   116             /* 110.6 s of symbols from ~0.9 s in, and the margin (<= 120) */
#define WSPR_TX_KEY_MS  800             /* into the even minute: the symbols start about 1 s in */
#define WSPR_TX_LATE_MS 2000            /* later than this: wait for the next even minute */
/* the repeat: 0 locked (every press sends once) until its check into a
 * dummy load (docs/TX_STATUS.md); a bench build sets it to 1 */
#ifndef WSPR_TX_EVERY_BENCHED
#define WSPR_TX_EVERY_BENCHED 0
#endif
#define WSPR_TX_EVERY_MIN 10            /* the repeat: 10, 20 or 30 minutes */
#define WSPR_TX_EVERY_MAX 30
#define WSPR_TX_HZ_DEF  1500            /* the offset: the tones' audio Hz (WSPR's 1400..1600) */

/* The power to report, dBm: Max TX Power's @pct of the radio's
 * calibrated 10 W (the drive table's points: 1 % 0.1 W, 10 % 1 W), as
 * the highest WSPR level (0, 3, 7, 10 ... 60) at or under it. Nominal:
 * the radio's real output is not measured. 1 % gives 20 (0.1 W). */
int wspr_tx_dbm_of(int pct);
/* ms from @utc_ms (UTC ms of the day) to the next start (an even
 * minute + WSPR_TX_KEY_MS); 0 inside [KEY_MS, LATE_MS) of an even minute */
int32_t wspr_tx_wait_ms(int32_t utc_ms);

/* 1 if WSPR's transmitter takes @call and @grid as a message (a type 1
 * message: a standard call of up to 6 characters with a digit third once
 * a leading space is put before a call whose digit is second, letters or
 * spaces after it; a 4-character grid AA00..RR99), 0 not. The press
 * checks it so the gui task never calls the library (it has no VFP);
 * tests/test_wspr_tx.c compares it with the library's own answer. */
int wspr_tx_message_ok(const char *call, const char *grid);

/* The TX key. Idle: arm, load the message, wait for the even minute;
 * TXG_OK, or why not (nothing armed, the note says why): TXG_TX_OFF,
 * TXG_LOCKED (the bench switch; no call or grid, or ones WSPR does not
 * take; no UTC time),
 * TXG_NO_OPERATOR. Waiting or sending: stopped (TXG_OK). */
int wspr_tx_request(int every);         /* 0 once, else WSPR_TX_EVERY_*: minutes; anything else: once */
void wspr_tx_cancel(void);              /* the page closed: stopped, disarmed */
void wspr_tx_poll(void);                /* the gui task, often while the page is open */
int wspr_tx_busy(void);                 /* waiting for the minute or sending */
/* a line for the page while busy, or for 15 s after the last thing that
 * happened: 1 and @out; 0 nothing to say */
int wspr_tx_status(char *out, int size);

#endif
