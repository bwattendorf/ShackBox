/* Where a key-up transmits, for the host tests that hold app/gen_tx.c
 * without drivers/radio.c, duplex.c and txfreq.c: on the dial, as with
 * dTX, SPLIT and DUP off; or, with test_split_hz set, on that frequency,
 * as with SPLIT on (the operator's sources). The real ones together with
 * gen_tx.c: tests/test_gen_tx_split.c. After radio.h and the test's own
 * struct radio_state radio. */
#ifndef TX_AT_DIAL_H
#define TX_AT_DIAL_H

#include "duplex.h"
#include "radio_band.h"

static uint32_t test_split_hz;

int radio_tx_freq(int src, uint32_t *hz, struct duplex_tx *dup)
{
    (void)src;
    (void)dup;                          /* as its caller set it: simplex */
    *hz = test_split_hz ? test_split_hz : radio.hz;
    return 0;                           /* TXF_OK */
}

int txfreq_tx_mode(int mode, uint32_t rx, uint32_t tx)
{
    (void)rx;
    (void)tx;
    return mode;
}

int radio_band_of(uint32_t hz)
{
    (void)hz;
    return radio.band;
}

#endif
