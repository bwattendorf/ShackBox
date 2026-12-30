/* The hotspot's transmit lock (TRANSMIT LOCKED).
 *
 * A call from the network put on the air to the handheld is an automatic
 * transmission: tx_guard.h's TXG_SRC_HOTSPOT, under every rule an
 * automatic source has (Transmit OFF by default, Max TX Power, the
 * band plan, the time-out, the SWR trip, 2 min a call, 10 calls with
 * nobody heard on RF, 60 an hour). Bruce (2026-12-18, 2026-12-21): after
 * the bench check it may key unattended with those limits
 * (tx_guard_hotspot_unattended); until that check the bench lock stays
 * shut.
 *
 * GEN_TX_BENCH_HOTSPOT 0: shut, unless the USB console's "hotspot unlock"
 * (tx_guard_console_ok; never saved, shut at every start) opened it for
 * the bench. Shut, hs_core.h's hs_route_net never sends a network call to
 * the air (HSW_TX_LOCKED) and app/hs_air.c never asks; a transmission on
 * the air ends when it shuts. Set 1 only after the bench check in
 * docs/HOTSPOT_FULL.md has passed on the radio (dummy load, 1 %, a second
 * radio decoding). The key-up goes only through radio_tx_ask(..,
 * TXG_SRC_HOTSPOT) (app/hs_air.c), so tx_guard holds as for every path.
 *
 * Receive is not locked: the network to the speaker, and a call heard on
 * RF to the network (not a transmission on the air; it needs the hotspot
 * on and RELAY on). hotspot_tx_unlocked(), hotspot_tx_unlock() below.
 * tests/test_hs_core.c and test_hs_air.c check the lock. */
#ifndef HOTSPOT_TX_H
#define HOTSPOT_TX_H

#ifndef GEN_TX_BENCH_HOTSPOT
#define GEN_TX_BENCH_HOTSPOT 1          /* open since the release candidate (Bruce, 2026-12-25) */
#endif
#define HS_TX_LOCKED (GEN_TX_BENCH_HOTSPOT != 1)

/* FM OUT (hs_fm_out.h: TX MODE FM, the network's voice in plain FM): its own
 * lock on top of the one above. 0 LOCKED until its bench check (docs/HOTSPOT.md
 * "FM": dummy load or attenuator, 1 %, a receiver hearing the voice and the
 * call sign, and the tinySA's look at the carrier); then the USB console's
 * "hotspot fmunlock" opens it (never saved), "hotspot fmlock" shuts it. */
#ifndef HS_FM_OUT_BENCHED
#define HS_FM_OUT_BENCHED 0
#endif
int hotspot_fm_unlocked(void);
int hotspot_fm_unlock(int on, int allowed);     /* as hotspot_tx_unlock */

/* The bench lock (app/hs_air.c): GEN_TX_BENCH_HOTSPOT, or the USB
 * console's "hotspot unlock" (never saved: shut at every start) */
int hotspot_tx_unlocked(void);
/* @on 1 unlocks, only with @allowed (tx_guard_console_ok: the USB
 * console); 0 shuts from anywhere. 0, or -1 refused */
int hotspot_tx_unlock(int on, int allowed);

#endif
