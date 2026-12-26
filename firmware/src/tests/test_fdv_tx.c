/* FreeDV transmit (VA3BPF's #71, modes/fdv.c): ShackBox's bench lock in
 * tx_guard.c. In FreeDV the operator's PTT keys the SHARC's USB modulator
 * with codec2's modem audio; until Bruce's bench check every keying in
 * FreeDV is refused (GEN_TX_BENCH_FDV 0, the console's "gen_tx unlock
 * freedv" for the bench), whoever keys; Transmit OFF is said first; once
 * unlocked FreeDV is held as USB is (its emission, the band plan) and to
 * Max TX Power like every mode (the drive has no mode in it).
 * tools/test_tx_paths.py checks that radio.c cuts a transmission in
 * FreeDV once it is locked again, and that only gen_tx.c unlocks it;
 * test_gen_tx the console's unlock (USB only). */
#include <stddef.h>
#include <stdio.h>
#include "host.h"
#include "lib.h"
#include "../drivers/tx_guard.c"

#define MHZ(x) ((uint32_t)((x) * 1000000.0 + 0.5))
#define HZ_20M MHZ(14.236)                 /* 20 m's FreeDV calling frequency */

/* a fresh start: Transmit as asked, the PTT lock off, nothing else in the way */
static void fresh(int on)
{
    char t[64];

    tx_guard_init();
    tx_guard_operator();                /* a hand on the radio since the start (tx_guard.h) */
    tx_guard_set_ptt_lock(0);
    if (on)
        tx_guard_set_enabled(1);
    while (tx_guard_note(t, sizeof t))
        ;
}

/* the operator's own keying: the PTTs, the console's "tx on", the paddle */
static const int operators[] = { TXG_SRC_MIC, TXG_SRC_BT, TXG_SRC_ASKED, TXG_SRC_KEY };
#define N_OPERATORS (int)(sizeof operators / sizeof operators[0])

static void locked_at_start(void)
{
    CHECK_EQ(GEN_TX_BENCH_FDV, 0);
    fresh(1);
    CHECK_EQ(tx_guard_fdv_locked(), 1);
    tx_guard_set_fdv_open(1);
    CHECK_EQ(tx_guard_fdv_locked(), 0);
    tx_guard_init();                    /* not saved: locked again */
    tx_guard_operator();                /* (a hand) */
    CHECK_EQ(tx_guard_fdv_locked(), 1);
}

/* Transmit OFF: said first, for every source, locked or not */
static void refused_while_off(void)
{
    for (int open = 0; open < 2; open++)
        for (int s = -1; s <= TXG_SRC_N; s++)
            for (int d = 0; d < 2; d++) {
                fresh(0);
                tx_guard_set_fdv_open(open);
                CHECK_EQ(tx_guard_may_key(s, HZ_20M, RADIO_FDV, d), TXG_TX_OFF);
            }
}

/* Transmit ON, locked: every source refused in FreeDV, TXG_LOCKED, where
 * USB on the same frequency is allowed to the operator: the lock alone */
static void refused_while_locked(void)
{
    for (int s = -1; s <= TXG_SRC_N; s++)
        for (int d = 0; d < 2; d++) {
            fresh(1);
            CHECK_EQ(tx_guard_may_key(s, HZ_20M, RADIO_FDV, d), TXG_LOCKED);
        }
    for (int i = 0; i < N_OPERATORS; i++) {
        fresh(1);
        CHECK_EQ(tx_guard_may_key(operators[i], HZ_20M, RADIO_USB, 0), TXG_OK);
        CHECK_EQ(tx_guard_may_key(operators[i], HZ_20M, RADIO_FDV, 0), TXG_LOCKED);
    }
    /* the other modes untouched by FreeDV's lock */
    for (int m = 0; m < RADIO_MODES; m++) {
        fresh(1);
        if (m != RADIO_FDV)
            CHECK(tx_guard_may_key(TXG_SRC_MIC, HZ_20M, m, 0) != TXG_LOCKED);
    }
}

/* unlocked: FreeDV answered as USB is, on every frequency (its emission
 * is USB's), and locked again from anywhere */
static void unlocked_as_usb(void)
{
    int32_t lo, hi, ulo, uhi;
    int same = 0, n = 0, ok = 0;

    CHECK_EQ(tx_guard_emission(RADIO_FDV, 0, HZ_20M, &lo, &hi), 0);
    CHECK_EQ(tx_guard_emission(RADIO_USB, 0, HZ_20M, &ulo, &uhi), 0);
    CHECK_EQ(lo, ulo);
    CHECK_EQ(hi, uhi);
    for (uint32_t hz = MHZ(1.7); hz <= MHZ(54.5); hz += 25000)
        for (int i = 0; i < N_OPERATORS; i++) {
            int a, b;

            fresh(1);
            tx_guard_set_fdv_open(1);
            a = tx_guard_may_key(operators[i], hz, RADIO_FDV, 0);
            fresh(1);
            b = tx_guard_may_key(operators[i], hz, RADIO_USB, 0);
            n++;
            same += a == b;
            ok += a == TXG_OK;
        }
    CHECK_EQ(same, n);
    CHECK(ok > 0 && ok < n);            /* some inside the bands, some outside */
    fresh(1);
    tx_guard_set_fdv_open(1);
    CHECK_EQ(tx_guard_may_key(TXG_SRC_MIC, HZ_20M, RADIO_FDV, 0), TXG_OK);
    CHECK_EQ(tx_guard_may_key(TXG_SRC_MIC, MHZ(27.185), RADIO_FDV, 0), TXG_OUT_OF_BAND);
    tx_guard_set_fdv_open(0);
    CHECK_EQ(tx_guard_may_key(TXG_SRC_MIC, HZ_20M, RADIO_FDV, 0), TXG_LOCKED);
    tx_guard_set_fdv_open(1);
    tx_guard_set_enabled(0);            /* Transmit OFF wins over the unlock */
    CHECK_EQ(tx_guard_may_key(TXG_SRC_MIC, HZ_20M, RADIO_FDV, 0), TXG_TX_OFF);
}

/* Max TX Power: the drive is the same ceiling in every mode (no mode in
 * it), so FreeDV unlocked is held to the operator's Max TX Power, RF
 * POWER and a by-hand drive alike */
static void clamped_by_the_cap(void)
{
    static const uint8_t t[8] = { 0x08, 0x10, 0x20, 0x30, 0x48, 0x70, 0xA0, 0x60 };

    fresh(1);
    tx_guard_set_fdv_open(1);
    CHECK_EQ(tx_guard_may_key(TXG_SRC_MIC, HZ_20M, RADIO_FDV, 0), TXG_OK);
    /* the default, 100 % (Bruce, 2026-12-24): the table's 100 % point at most */
    CHECK_EQ(tx_guard_max_power(), 100);
    CHECK_EQ(tx_guard_ceiling(), 100);
    for (int pct = 0; pct <= 300; pct++)
        CHECK(tx_guard_drive_target(t, pct, -1) <= tx_guard_drive_of(t, 100));
    CHECK(tx_guard_drive_target(t, 100, 0x1FF) <= tx_guard_drive_of(t, 100));
    /* the operator's 1 % */
    CHECK_EQ(tx_guard_set_max_power(1), 0);
    CHECK_EQ(tx_guard_max_power(), 1);
    CHECK_EQ(tx_guard_ceiling(), 1);
    CHECK_EQ(tx_guard_power(100), 1);
    for (int pct = 0; pct <= 100; pct++)
        CHECK(tx_guard_drive_target(t, pct, -1) <= tx_guard_drive_of(t, 1));
    CHECK(tx_guard_drive_target(t, 100, 0xFF) <= tx_guard_drive_of(t, 1));
    CHECK(tx_guard_drive_of(t, 100) > tx_guard_drive_of(t, 1));   /* the table would go higher */
    CHECK_EQ(tx_guard_set_max_power(25), 0);
    CHECK(tx_guard_ceiling() <= 25);
    for (int pct = 0; pct <= 100; pct++)
        CHECK(tx_guard_drive_target(t, pct, -1) <= tx_guard_drive_of(t, tx_guard_ceiling()));
}

int main(void)
{
    locked_at_start();
    refused_while_off();
    refused_while_locked();
    unlocked_as_usb();
    clamped_by_the_cap();
    return check_done("test_fdv_tx");
}
