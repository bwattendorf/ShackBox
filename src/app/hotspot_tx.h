/* The hotspot's transmit lock (TRANSMIT LOCKED).
 *
 * A call from the network put on the air to the handheld would be an
 * unattended automatic transmission: tx_guard.h's TXG_SRC_HOTSPOT, under
 * every rule an automatic source has (Transmit OFF by default, 1 % power
 * by default, the band plan, the time-out, the SWR trip, 2 min a call, 10
 * calls with nobody heard on RF, 60 an hour). Who may key an unattended
 * hotspot (automatic control) is the operator's question, not answered
 * here: until it is, the bench lock stays shut.
 *
 * GEN_TX_BENCH_HOTSPOT 0: shut. hs_core.h's hs_route_net then never sends
 * a network call to the air (HSW_TX_LOCKED), whatever the settings say;
 * nothing in the hotspot calls radio_tx_ask. The transmit path itself
 * (gen_tx, on the tx-all / tx-dv branches) is not on this branch: when it
 * merges, the hotspot's key-up goes through it with TXG_SRC_HOTSPOT.
 *
 * Receive is not locked: the network to the speaker, and a call heard on
 * RF to the network (not a transmission on the air; it needs the hotspot
 * on and RELAY on). tests/test_hs_core.c checks the lock is shut. */
#ifndef HOTSPOT_TX_H
#define HOTSPOT_TX_H

#define GEN_TX_BENCH_HOTSPOT 0          /* 1 only on a bench build, by hand */
#define HS_TX_LOCKED (GEN_TX_BENCH_HOTSPOT != 1)

/* hs_cfg's tx_unlocked */
static inline int hotspot_tx_unlocked(void)
{
    return GEN_TX_BENCH_HOTSPOT == 1;
}

#endif
