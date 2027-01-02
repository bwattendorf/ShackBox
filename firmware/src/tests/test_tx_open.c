/* What the release candidate ships (Bruce, 2026-12-25: every transmit
 * feature on, 100 %; JT9's, built after it and never benched, stays locked): built with the switches as their headers have them
 * (the other tests build with all of them 0, Makefile TX_SWITCHES). Every
 * kind but JT9 starts open; Transmit OFF at power-on still refuses all of them,
 * a touch is still needed to arm, and the console can still lock each. */
#define TX_OPEN_TEST
#pragma GCC diagnostic ignored "-Wunused-function"
#pragma GCC diagnostic ignored "-Wunused-variable"
#include "test_gen_tx.c"
#include "dv_tx.h"
#include "dv_send.h"
#include "hotspot_tx.h"
#include "nt.h"

int main(void)
{
    /* before anything ran: as the radio starts */
    for (int k = 0; k < GEN_TX_KINDS; k++)
        CHECK_EQ(gen_tx_locked(k), k == GEN_TX_JT9);
    CHECK_EQ(gen_tx_locked(-1), 1);
    CHECK_EQ(gen_tx_locked(GEN_TX_KINDS), 1);
    CHECK_EQ(DV_TX_BENCH_DMR & DV_TX_BENCH_YSF & DV_TX_BENCH_P25 & DV_TX_BENCH_NXDN & DV_TX_BENCH_M17, 1);
    CHECK_EQ(DV_SEND_BENCH_MEM & DV_SEND_BENCH_REPLY, 1);
    CHECK_EQ(DV_SEND_BENCH_PIC, 0);     /* since the release candidate: not on the air yet */
    CHECK_EQ(HS_TX_LOCKED, 0);
    CHECK_EQ(NT_TALK_OPEN, 1);
    CHECK_EQ(TX_AUDIO_ARM_ENABLED, 1);
    CHECK_EQ(TX_GUARD_MAX_POWER_DEFAULT, 100);
    CHECK_EQ(TX_GUARD_POWER_MAX_PCT, 100);
    /* what stays: Transmit OFF at power-on, for every kind and the PTT */
    tx_guard_init();
    CHECK_EQ(tx_guard_enabled(), 0);
    CHECK_EQ(tx_guard_fdv_locked(), 0);
    CHECK_EQ(tx_guard_may_key(TXG_SRC_MIC, HZ_14, RADIO_FDV, 0), TXG_TX_OFF);
    for (int k = 0; k < GEN_TX_KINDS; k++) {
        tx_guard_operator();
        CHECK_EQ(gen_tx_arm(k), TXG_TX_OFF);
        CHECK_EQ(gen_tx_armed(k), 0);
    }
    /* the console locks each one again, from anywhere; opens it by USB only */
    reset();
    for (int k = 0; k < GEN_TX_KINDS; k++) {
        CHECK_EQ(gen_tx_unlock(k, 0, 0), 0);
        CHECK_EQ(gen_tx_locked(k), 1);
        tx_guard_operator();
        CHECK_EQ(gen_tx_arm(k), TXG_LOCKED);
        CHECK_EQ(gen_tx_unlock(k, 1, 0), -1);
        CHECK_EQ(gen_tx_locked(k), 1);
        CHECK_EQ(gen_tx_unlock(k, 1, 1), 0);
        CHECK_EQ(gen_tx_locked(k), 0);
    }
    CHECK_EQ(asks, 0);
    return check_done("test_tx_open");
}
