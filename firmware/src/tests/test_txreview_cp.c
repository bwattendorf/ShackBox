/* Adversarial transmit-safety probe (cloud/b4-rc-txreview, 2026-12-25):
 * the code plug channel gate meeting the operator's own keying and a
 * transmit frequency moved off the channel (SPLIT / dTX). It confirms,
 * on tx_guard_may_key() directly, that:
 *   - a receive-only code plug channel refuses EVERY source, the
 *     operator's own mic PTT and the KEY jack (BK-IN) included, even on a
 *     valid in-band frequency (the cp gate is before PTT Lock and VOX);
 *   - a transmit code plug channel refuses a key-up whose transmit
 *     frequency is not the channel's (as SPLIT or dTX would move it):
 *     TXG_CP_NOT, before the band plan;
 *   - Transmit OFF still wins over a code plug refusal (TXG_TX_OFF is
 *     reported first, for every source);
 *   - the operator's own VFO (no channel) still keys in band.
 * A new test that PASSES: it documents the intersection, it does not
 * change any behaviour. Built and run by hand in the review; see
 * docs/cloud/b4-rc-txreview.md. */
#include "host.h"
#include "lib.h"
#include "../drivers/tx_guard.c"

#define MHZ(x) ((uint32_t)((x) * 1000000.0 + 0.5))

/* a fresh start with Transmit ON, Max TX Power 100 %, the US plan */
static void start_on(void)
{
    tx_guard_init();
    tx_guard_set_enabled(1);
    tx_guard_set_max_power(100);
}

/* put the radio ON code plug channel @c (as cp_tune.c does once tuned):
 * cp.on = *c and the dial on it, so tx_guard_cp_why sees "on it" */
static void on_channel(const struct tx_guard_cp_ch *c)
{
    tx_guard_cp_put(c);
    tx_guard_set_dial(c->hz);
}

int main(void)
{
    static const int ops[] = { TXG_SRC_MIC, TXG_SRC_BT, TXG_SRC_KEY, TXG_SRC_ASKED };
    const int n_ops = (int)(sizeof ops / sizeof ops[0]);

    /* baseline: the operator's own VFO, in band, keys (voice: in 20 m's
       phone segment, tx_guard_seg_why, #266) */
    start_on();
    CHECK(tx_guard_may_key(TXG_SRC_MIC, MHZ(146.52), RADIO_FM, 0) == TXG_OK);
    CHECK(tx_guard_may_key(TXG_SRC_MIC, MHZ(14.200), RADIO_USB, 0) == TXG_OK);

    /* a RECEIVE-ONLY code plug channel on a valid in-band frequency:
       every source refused TXG_CP_RX_ONLY, the operator's own included */
    {
        struct tx_guard_cp_ch rx = { 0 };
        rx.hz = MHZ(146.52);
        rx.tx_hz = MHZ(146.52);
        rx.mode = RADIO_FM;
        rx.rx_only = 1;
        rx.rule = TXG_CP_ALWAYS;
        rx.cc = TXG_CP_CC_NONE;
        for (int i = 0; i < n_ops; i++) {
            start_on();
            on_channel(&rx);
            CHECK(tx_guard_may_key(ops[i], MHZ(146.52), RADIO_FM, 0) == TXG_CP_RX_ONLY);
        }
        /* even set PTT Lock off / on: the cp refusal comes first, so the
           answer is the channel's, never TXG_PTT_LOCK */
        start_on();
        on_channel(&rx);
        tx_guard_set_ptt_lock(1);
        CHECK(tx_guard_may_key(TXG_SRC_MIC, MHZ(146.52), RADIO_FM, 0) == TXG_CP_RX_ONLY);

        /* Transmit OFF still wins over the channel's refusal */
        start_on();
        on_channel(&rx);
        tx_guard_set_enabled(0);
        CHECK(tx_guard_may_key(TXG_SRC_MIC, MHZ(146.52), RADIO_FM, 0) == TXG_TX_OFF);
    }

    /* a TRANSMIT code plug channel (USB, so the FM/DV tone id is not in
       play): a key-up at a transmit frequency that is NOT the channel's
       (as SPLIT or dTX would move it) is refused TXG_CP_NOT, before the
       band plan; at the channel's own tx_hz it keys */
    {
        struct tx_guard_cp_ch tx = { 0 };
        tx.hz = MHZ(14.200);
        tx.tx_hz = MHZ(14.200);
        tx.mode = RADIO_USB;
        tx.rx_only = 0;
        tx.rule = TXG_CP_ALWAYS;
        tx.cc = TXG_CP_CC_NONE;

        start_on();
        on_channel(&tx);
        /* on the channel's tx frequency: keys */
        CHECK(tx_guard_may_key(TXG_SRC_MIC, MHZ(14.200), RADIO_USB, 0) == TXG_OK);
        /* SPLIT/dTX moved the transmit frequency up 100 kHz, still in the
           20 m band: refused because it is not the channel's */
        CHECK(tx_guard_may_key(TXG_SRC_MIC, MHZ(14.300), RADIO_USB, 0) == TXG_CP_NOT);
        /* a different mode than the channel's: also TXG_CP_NOT */
        CHECK(tx_guard_may_key(TXG_SRC_MIC, MHZ(14.200), RADIO_LSB, 0) == TXG_CP_NOT);
    }

    /* while a channel pick is being carried out (cp_pick, not yet tuned):
       every key-up refused TXG_CP_WAIT, whoever keys */
    {
        start_on();
        tx_guard_cp_pick();
        for (int i = 0; i < n_ops; i++)
            CHECK(tx_guard_may_key(ops[i], MHZ(146.52), RADIO_FM, 0) == TXG_CP_WAIT);
    }

    return check_done("test_txreview_cp");
}
