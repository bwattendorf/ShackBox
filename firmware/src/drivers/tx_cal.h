/* The transmitter's calibration math, with no hardware (tx_cal.c), so the
 * host tests reach it: the Po meter from the radio's own Po table, read
 * by radio.c from the EEPROM (CAL_PO). */
#ifndef TX_CAL_H
#define TX_CAL_H

#include <stdint.h>

/* A Po table point at or under this FORL was not calibrated: stock's own
 * floor for FORL (tx_guard.h TX_GUARD_FORL_MIN). On this radio the HF and
 * 50 MHz tables hold 0 at 0.1 W, VHF and UHF 1 [HW, EEPROM 2026-12-16]. */
#define TX_CAL_PO_FLOOR 20

/* Po in mW from @forl on a group's Po table @t: seven FORL readings at 0,
 * 0.1, 0.5, 1, 2.5, 5 and 10 W. Straight lines between the calibrated
 * points; a point at or under TX_CAL_PO_FLOOR, or not above the one
 * before it, is skipped. Under the first calibrated point the power goes
 * as FORL to the power 1.5 from 0 (the detector's curve on the bench,
 * see tx_cal.c); over the last, the last line carried on. -1 with no
 * table (@t 0, its 10 W point 0, or no point calibrated). */
int tx_cal_po_mw(const uint16_t *t, int forl);

/* The drive table for band record @band: the group's factory table @t (8
 * points: MIN 1 5 10 25 50 100 % and TUNE, radio.c CAL_POWER) with the
 * bench's corrections for that band (tx_cal.c), into @out; @out, or 0 for
 * @t 0. A correction only ever lowers a point: never above @t's, never
 * under the point before it, and made only where the bench measured the
 * factory's drive over its power on that band. Neither the build's cap
 * (TX_GUARD_POWER_MAX_PCT) nor Max TX Power changes: tx_guard takes its
 * ceiling from this table, so a lowered point can only lower it. */
const uint8_t *tx_cal_drive_table(int band, const uint8_t *t, uint8_t out[8]);

#endif
