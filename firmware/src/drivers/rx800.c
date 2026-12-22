/* The 800 MHz receive-only option's state and tune gate: see rx800.h.
 * No hardware here, so it runs under the host tests (tests/test_rx800.c);
 * the harmonic sub-CPU tune itself is in drivers/radio.c. */
#include "rx800.h"

/* OFF at power-on. A plain int, written by one task (the gui task, from
 * SET > Function) and read by the RSPI3 task (radio_can_tune) and the
 * transmit guard; a single aligned word, as fpga/tx_guard flags elsewhere. */
static volatile int enabled;

int rx800_enabled(void)
{
    return enabled;
}

void rx800_set_enabled(int on)
{
    enabled = on ? 1 : 0;
}

int rx800_on_of(int saved)
{
    return saved == RX800_ON;
}

void rx800_load(int saved)
{
    enabled = rx800_on_of(saved);
}

int rx800_saved(void)
{
    return enabled ? RX800_ON : 0;
}

int rx800_tune_ok(uint32_t hz, int in_band)
{
    if (rx800_cellular(hz))             /* the hard block, before anything else */
        return 0;
    if (in_band)                        /* the normal band table, unchanged */
        return 1;
    /* the extended range: only when the operator has turned it on, and
     * only by the harmonic method (the direct path never locks, so a
     * frequency the harmonic cannot reach is simply not tunable) */
    return enabled && rx800_extended(hz);
}
