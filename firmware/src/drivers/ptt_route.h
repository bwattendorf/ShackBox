/* Where a PTT edge goes (drivers/radio.c tx_poll): the transmitter, or
 * Network Terminal mode (app/nt.h), which talks to the network over Wi-Fi
 * and NEVER keys. docs/NET_TERMINAL.md.
 *
 * @edge: ptt_poll()'s, 1 pressed, 0 let go, -1 none. @net_on: Terminal
 * mode has the PTT (radio_net_ptt set). @by_ptt: a transmission the PTT
 * started is on the air (pressed before Terminal took the PTT): its release
 * still ends it, as always.
 *
 * PTTR_NET: the edge is Terminal's alone; radio.c must not take it as a
 * key-up (no want = 1, no tx_guard_may_key, no by_ptt). tests/test_nt_core.c
 * checks every case; tools/test_tx_paths.py that tx_poll asks this before
 * the PTT's key-up. */
#ifndef PTT_ROUTE_H
#define PTT_ROUTE_H

enum { PTTR_NONE, PTTR_RF, PTTR_NET };

static inline int ptt_route(int edge, int net_on, int by_ptt)
{
    if (edge < 0)
        return PTTR_NONE;
    if (net_on && !by_ptt)
        return PTTR_NET;
    return PTTR_RF;
}

#endif
