/* Busy Channel Lockout (tx_guard.c, issue #121): OFF by default and for
 * every saved byte but TXG_BCL_SAVED_ON; on, a key-up in FM or a digital
 * voice mode is refused while the channel is busy, with its reason on the
 * screen. It only refuses: for every source, every mode and both busy
 * states, the answer with it on is the answer with it off, except that a
 * yes in FM/DV while busy becomes TXG_BUSY. Transmit OFF still comes
 * first; it never turns transmit on, never latches, never cuts a key-up
 * already going. tx_guard.c is #included as test_tx_guard.c does. */
#include "host.h"
#include "lib.h"
#include "../drivers/tx_guard.c"

#define MHZ(x) ((uint32_t)((x) * 1000000.0 + 0.5))

static void fresh(int transmit_on)
{
    tx_guard_init();
    tx_guard_operator();                /* a hand on the radio since the start (tx_guard.h) */
    tx_guard_set_enabled(transmit_on);
    tx_guard_set_bcl(0);
    tx_guard_set_busy(0);
}

static int fm_dv(int mode)
{
    return mode == RADIO_FM || RADIO_MODE_DV(mode);
}

static void defaults(void)
{
    fresh(1);
    CHECK_EQ(tx_guard_bcl(), 0);
    tx_guard_set_busy(1);
    CHECK_EQ(tx_guard_busy(), 1);
    CHECK_EQ(tx_guard_may_key(TXG_SRC_MIC, MHZ(146.52), RADIO_FM, 0), TXG_OK);   /* OFF: busy changes nothing */
    for (int b = 0; b < 256; b++)
        CHECK_EQ(tx_guard_bcl_of((uint8_t)b), b == TXG_BCL_SAVED_ON);
    CHECK_STR(tx_guard_why_text(TXG_BUSY), "busy channel");
}

static void refuses(void)
{
    char t[64];

    fresh(1);
    tx_guard_set_bcl(1);
    CHECK_EQ(tx_guard_bcl(), 1);
    tx_guard_set_busy(0);
    CHECK_EQ(tx_guard_may_key(TXG_SRC_MIC, MHZ(146.52), RADIO_FM, 0), TXG_OK);   /* quiet: keys */
    tx_guard_set_busy(1);
    CHECK_EQ(tx_guard_may_key(TXG_SRC_MIC, MHZ(146.52), RADIO_FM, 0), TXG_BUSY);
    CHECK(tx_guard_note(t, sizeof t));
    CHECK_STR(t, "TX refused:\nbusy channel");
    CHECK_EQ(tx_guard_may_key(TXG_SRC_BT, MHZ(446.0), RADIO_DV, 0), TXG_BUSY);
    CHECK_EQ(tx_guard_may_key(TXG_SRC_ASKED, MHZ(146.52), RADIO_DMR, 1), TXG_BUSY);
    /* not FM or DV: busy is the squelch's, not a lockout */
    CHECK_EQ(tx_guard_may_key(TXG_SRC_MIC, MHZ(14.2), RADIO_USB, 0), TXG_OK);
    CHECK_EQ(tx_guard_may_key(TXG_SRC_MIC, MHZ(29.0), RADIO_AM, 0), TXG_OK);
    CHECK_EQ(tx_guard_may_key(TXG_SRC_KEY, MHZ(14.05), RADIO_CW, 0), TXG_OK);
    /* quiet again: keys again (nothing latched) */
    tx_guard_set_busy(0);
    CHECK_EQ(tx_guard_may_key(TXG_SRC_MIC, MHZ(146.52), RADIO_FM, 0), TXG_OK);
    CHECK_EQ(tx_guard_latched(), TXG_OK);
}

/* Transmit OFF first; a refusal keeps its own reason; it never makes a yes */
static void only_refuses(void)
{
    static const uint32_t at[] = { MHZ(146.52), MHZ(446.0), MHZ(52.525), MHZ(14.2), MHZ(151.0), MHZ(162.55) };

    fresh(0);
    tx_guard_set_bcl(1);
    tx_guard_set_busy(1);
    CHECK_EQ(tx_guard_may_key(TXG_SRC_MIC, MHZ(146.52), RADIO_FM, 0), TXG_TX_OFF);
    CHECK_EQ(tx_guard_enabled(), 0);    /* the lockout turns nothing on */
    for (int src = 0; src < TXG_SRC_N; src++)
        for (int mode = 0; mode <= RADIO_NXDN96; mode++)
            for (unsigned f = 0; f < sizeof at / sizeof at[0]; f++) {
                int off, on;

                /* each from a fresh start: a yes counts for automatic sources */
                fresh(1);
                tx_guard_set_busy(1);
                off = tx_guard_may_key(src, at[f], mode, 0);
                fresh(1);
                tx_guard_set_bcl(1);
                tx_guard_set_busy(1);
                on = tx_guard_may_key(src, at[f], mode, 0);
                if (off == TXG_OK && fm_dv(mode))
                    CHECK_EQ(on, TXG_BUSY);
                else
                    CHECK_EQ(on, off);
                fresh(1);
                tx_guard_set_bcl(1);    /* quiet: as if off */
                CHECK_EQ(tx_guard_may_key(src, at[f], mode, 0), off);
            }
}

/* a key-up going is never cut: only the key-up asks */
static void keyed(void)
{
    fresh(1);
    tx_guard_set_bcl(1);
    CHECK_EQ(tx_guard_may_key(TXG_SRC_MIC, MHZ(146.52), RADIO_FM, 0), TXG_OK);
    tx_guard_keyed(1);
    tx_guard_set_busy(1);               /* our own signal, or another station's, while keyed */
    CHECK_EQ(tx_guard_freq(MHZ(146.52), RADIO_FM, 0), TXG_OK);  /* radio.c's keyed check */
    CHECK_EQ(tx_guard_latched(), TXG_OK);
    CHECK_EQ(tx_guard_watch(), 0);
    tx_guard_keyed(0);
    CHECK_EQ(tx_guard_latched(), TXG_OK);
    tx_guard_init();                    /* the next start: OFF until the settings say */
    CHECK_EQ(tx_guard_bcl(), 0);
    CHECK_EQ(tx_guard_busy(), 0);
}

int main(void)
{
    defaults();
    refuses();
    only_refuses();
    keyed();
    return check_done("test_bcl");
}
