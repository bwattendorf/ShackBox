/* The IC-9700's transmit band tables, one a region: designed, tested on
 * the PC, in no build for a radio (tests/test_ic9700_bands.c,
 * tools/test_port_ic9700.py). A programmer's reading of the published
 * rules, not legal advice.
 *
 * Every table is what the region's rules allow AND what Icom's own version
 * for the region transmits on.
 *
 * Before a port uses them, drivers/tx_guard.c has to take all five tables
 * from the board: today only the US and Japanese ones come from there, and
 * its UK, European and narrow tables are the IC-705's. */
#ifndef IC9700_TX_BANDS_H
#define IC9700_TX_BANDS_H

#include "tx_guard.h"

/* the table of a region (TXG_REGION_*), as tx_guard_plan; 0 and *@n 0 for
 * anything else */
const struct tx_guard_band *ic9700_tx_plan(int region, int *n);

/* Icom's versions by their sales area (Basic Manual p. 11-1; Japan's from
 * dealers), for the tests: a table must never go past its version */
enum ic9700_version { IC9700_USA, IC9700_EUR, IC9700_ITR, IC9700_TPE, IC9700_KOR, IC9700_JPN, IC9700_VERSIONS };
const struct tx_guard_band *ic9700_stock_plan(enum ic9700_version v, int *n);

/* 1 if @lo..@hi (Hz) is inside one entry of a table */
int ic9700_tx_inside(const struct tx_guard_band *b, int n, uint32_t lo, uint32_t hi);

#endif
