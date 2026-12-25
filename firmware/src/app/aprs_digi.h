/* The APRS digipeater on the APRS page (#13, Bruce 2026-12-18: APRS
 * digipeater through tx_guard). It repeats a heard AX.25 UI frame on the
 * same channel by the usual new-N paradigm (WIDEn-N), through the
 * library's digipeater (shackbox_digi.h, crates/aprs/src/digi.rs) and the
 * one shared, guarded transmit path (gen_tx.h: GEN_TX_DIGI / TXG_SRC_DIGI).
 *
 * NOT BENCH-TESTED. Locked by GEN_TX_BENCH_DIGI (gen_tx.h) until the bench
 * check in docs/TX_STATUS.md (a second radio decoding the repeat,
 * deviation and spectrum); "gen_tx unlock digi" on the USB console unlocks
 * it for that check (not saved).
 *
 * It is a station under automatic control, so it is kept narrow:
 *   - OFF by default and at every power-on; the operator turns it on from
 *     the APRS page's TX popup (DIGI: Off / Fill-in / Wide). A touch there
 *     is what arms GEN_TX_DIGI, like every gen_tx mode;
 *   - it keys only inside the library's allowed band (6 m and up by
 *     default; an unknown frequency is not allowed) AND only in FM, so
 *     tx_guard's band plan and FM emission check it too;
 *   - it repeats only when the channel is free and the frame is not a
 *     duplicate (the library), each key-up through tx_guard (Transmit ON,
 *     Max TX Power, the SWR trip, the time-out timer, TXG_SRC_DIGI's limits:
 *     5 s keyed, 30 an hour, and the automatic-transmit watchdog);
 *   - the automatic-transmit watchdog holds it like every automatic source:
 *     it stops keying after Auto TX minutes without an operator touch.
 *     There is no 97.221 unattended exception here (that is Bruce's
 *     decision, as for the BBS's AUTO);
 *   - it stops when the operator turns it off, the page closes, Transmit
 *     is switched off, or another automatic transmit is armed (one gen_tx
 *     arming slot: starting a beacon stops the digipeater and the other
 *     way round).
 *
 * The library work (sbx_digi_*) and the keying (gen_tx_start) run ONLY in
 * aprs_rx.c's aprs_task (the VFP task), through aprs_digi_vfp(): the
 * library is hard-float, and gen_tx_start may be called from a mode's own
 * task. The gui task only sets the mode and reads plain-int state. */
#ifndef APRS_DIGI_H
#define APRS_DIGI_H

enum { APRS_DIGI_OFF, APRS_DIGI_FILLIN, APRS_DIGI_WIDE };

/* the operator's choice now (APRS_DIGI_*) */
int aprs_digi_mode(void);
/* the DIGI key (the gui task): @mode one of APRS_DIGI_*. APRS_DIGI_OFF
 * turns it off (TXG_OK). On needs Transmit ON, a call (SET > My Station)
 * and a touch just now: TXG_OK armed, else why not (TXG_TX_OFF, TXG_LOCKED
 * the bench lock or no call, TXG_NO_OPERATOR), nothing armed. */
int aprs_digi_set(int mode);
void aprs_digi_off(void);               /* the page closed, or DIGI Off */
int aprs_digi_on(void);                 /* running (armed and chosen) */
/* a line for the page while on (mode and the repeat count), or 0 */
int aprs_digi_status(char *out, int size);
/* the digipeater's work: call ONLY from aprs_rx.c's aprs_task (VFP). A
 * no-op unless the digipeater is on. */
void aprs_digi_vfp(void);

#endif
