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

#endif
