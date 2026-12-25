/* APRS beacon (aprs_tx.c): ONE position beacon per press of the APRS
 * page's BEACON key, on the shared transmit path (gen_tx.h, its FREQ
 * carrier) in FM, with shackbox-modes' AFSK modulator (shackbox_aprs.h:
 * Bell 202, 1200 Bd, HDLC and AX.25 UI frames).
 *
 * NOT BENCH-TESTED. Locked by GEN_TX_BENCH_APRS (gen_tx.h) until the
 * bench check in docs/TX_STATUS.md (deviation, spectrum, decode); "gen_tx
 * unlock aprs" on the USB console unlocks it for that check (not saved).
 *
 * How it sends: the SHARC's digital modulator (gen_tx's FREQ: the 74
 * word) puts the carrier at the dial plus the ARM's frequency. In FM the
 * library gives that frequency as the AFSK audio itself, 1200 and 2200 Hz
 * tones swinging the carrier APRS_TX_DEV_HZ either way: AFSK as FM
 * deviation, with no microphone path, limiter or pre-emphasis in the way
 * (the tones go out flat, as a TNC on a data port sends them). FM only;
 * tx_guard takes FM's emission (+-8 kHz) for the band plan.
 *
 * The press arms APRS (gen_tx_arm: Transmit ON, unlocked, a touch on the
 * panel just now), takes our call (the FT8 settings' call, APRS_TX_SSID
 * added unless it has one) and the GPS's position (a fix needed: no
 * position, no beacon), and starts at once: gen_tx_start in FM, the band
 * plan, TXG_SRC_BEACON's limits (5 s key-down, 10 without a touch, 30 an
 * hour, 60 s apart) and APRS_TX_ASK_S. The voc task loads the frame once
 * keyed (it has the VFP; the gui task has not): APRS_TX_DELAY_FLAGS of
 * flags, the UI frame to APRS_TX_DEST via APRS_TX_PATH with "=" position,
 * symbol APRS_TX_SYMBOL and comment APRS_TX_COMMENT, then the transmitter
 * is let go. One press, one beacon: APRS is disarmed after it.
 *
 * The timed beacon (aprs_timer.h; Bruce, 2026-12-18): the page's TIMER
 * key and N minutes typed (5..60) start it, a touch arming GEN_TX_TBEACON
 * (its own lock, GEN_TX_BENCH_TBEACON, and its own limits,
 * TXG_SRC_TBEACON). The same beacon at once, then every N minutes, until
 * TIMER again, the page closed, Transmit OFF, the dial or the mode moved,
 * another mode armed, a beacon refused or cut by tx_guard (its limits,
 * the automatic-transmit watchdog: no touch for Auto TX minutes), or the
 * radio busy too long. Never again by itself after it stops. There is no
 * smart beaconing, no message and no digipeating here. */
#ifndef APRS_TX_H
#define APRS_TX_H

#include <stdint.h>

#define APRS_TX_ASK_S       4           /* a beacon is about 0.7 s; TXG_SRC_BEACON's key-down is 5 */
#define APRS_TX_DEV_HZ      3000        /* the tones' peak deviation */
#define APRS_TX_DELAY_FLAGS 30          /* 200 ms of flags first (TXDELAY) */
#define APRS_TX_SSID        7           /* "-7": a handheld (the APRS SSID convention) */
#define APRS_TX_PATH        "WIDE1-1,WIDE2-1"
#define APRS_TX_TABLE       '/'         /* the symbol: "/[" a person (APRS 1.0.1, appendix 2) */
#define APRS_TX_CODE        '['
#define APRS_TX_COMMENT     "ShackBox"
#define APRS_TX_CALL        10          /* "K1ABC-7" and its NUL */

/* Our APRS call from @call (the FT8 settings'): upper case, APRS_TX_SSID
 * added when it has no "-n" of its own. 0 and @out, or -1: not an AX.25
 * call (1..6 letters and digits, an SSID 0..15) */
int aprs_tx_call(const char *call, char *out);
/* the same with @def_ssid (0..15; else APRS_TX_SSID) for a call with no
 * "-n": the SSID "aprs set ssid" chose (dig_cfg2.h); 0 adds none */
int aprs_tx_call_ssid(const char *call, int def_ssid, char *out);

/* The BEACON key (the gui task). TXG_OK: armed and asked for (radio.c may
 * still refuse; the status line says so); else why not, nothing armed or
 * asked (the status line says why):
 *   TXG_TX_OFF      SET > Function > Transmit OFF (checked first)
 *   TXG_LOCKED      the bench switch; no call; no GPS position; a
 *                   transmission on or waiting; the radio not ready
 *   TXG_NO_OPERATOR the panel not touched just now
 *   TXG_NO_MODE     the radio not in FM
 *   TXG_OUT_OF_BAND outside the band plan (FM's width) */
int aprs_tx_beacon(void);
void aprs_tx_poll(void);                /* the gui task, often: what became of it, disarmed */
void aprs_tx_stop(void);                /* the page closed: gen_tx ends it at its next poll */
int aprs_tx_on_air(void);               /* started, until gen_tx has let go */
/* a line for the page while sending, or for 15 s after the last thing
 * that happened: 1 and @out; 0 nothing to say */
int aprs_tx_status(char *out, int size);

/* The TIMER key (the gui task), with the minutes typed: TXG_OK started
 * (the first beacon at once) or why not, as aprs_tx_beacon (also
 * TXG_LOCKED: a beacon on now). Stopped by aprs_tx_timer_stop (TIMER
 * again), aprs_tx_stop (the page closed) and the rest (aprs_timer.h) */
int aprs_tx_timer_start(int minutes);
void aprs_tx_timer_stop(void);
int aprs_tx_timer_on(void);             /* the timed beacon running */
int aprs_tx_timer_minutes(void);        /* the last minutes started with (10 at first) */

/* SmartBeaconing (#13, the APRS TX popup's SMART key): the position beacon
 * sent when the GPS movement says to (fast = often, slow/parked = rarely, a
 * sharp turn at once), through the same arming slot as the timed beacon (one
 * at a time) but TXG_SRC_BEACON's limits. TXG_OK started, else why not, as
 * aprs_tx_beacon (TXG_TX_OFF, TXG_LOCKED the bench lock or no call, TXG_NO_MODE
 * not FM, GEN_TX_BUSY). Stopped by aprs_tx_smart_stop, aprs_tx_stop (the page
 * closed), Transmit OFF, the dial or mode moved, or a beacon refused or cut.
 * OFF at every power-on; never starts by itself. Bench-locked until Bruce's
 * check (GEN_TX_BENCH_TBEACON). */
int aprs_tx_smart_start(void);
#define aprs_tx_smart_stop aprs_tx_timer_stop   /* one slot: the same stop */
int aprs_tx_smart_on(void);             /* SmartBeaconing running */

/* SmartBeaconing's movement decision, which uses the hard-float library
 * (sbx_sb_*): call it ONLY from the aprs task (aprs_rx.c's aprs_task, which
 * has the VFP), never the gui task. It sets an internal flag the gui task's
 * poll reads. A no-op unless SmartBeaconing is running. */
void aprs_smart_vfp(void);

#endif
