/* ssb_rx: DSB and ISB as SSB's receive-only choices (drivers/ssb_rx.c,
 * docs/DSB_ISB.md): what may be chosen when, the words radio.c sends for
 * them, the screen's names, and tx_guard's refusal that goes with them
 * (TXG_RX_ONLY: every source refused in LSB and USB while DSB or ISB is
 * chosen, the other modes not; allowed again once back to SSB). */
#include "host.h"
#include "lib.h"
#include "../drivers/tx_guard.c"
#include "../drivers/ssb_rx.c"
#include "../drivers/passband.c"

#define MHZ(x) ((uint32_t)((x) * 1000000.0 + 0.5))

/* stock's USB and LSB 22 words (radio.c), with SSB's TX bandwidth byte */
#define USB_CODE 0x22000013u
#define LSB_CODE 0x22010113u

static void choosing(void)
{
    tx_guard_init();
    ssb_rx_init();
    CHECK_EQ(ssb_rx_how(), SSBRX_SSB);
    CHECK_EQ(ssb_rx_listen(), SSBRX_BOTH);
    /* nothing out of range */
    CHECK_EQ(ssb_rx_set(SSBRX_N, -1, 1), -1);
    CHECK_EQ(ssb_rx_set(-2, -1, 1), -1);
    CHECK_EQ(ssb_rx_set(SSBRX_ISB, SSBRX_LISTEN_N, 1), -1);
    CHECK_EQ(ssb_rx_how(), SSBRX_SSB);
    /* not without our SHARC program; SSB always */
    CHECK_EQ(ssb_rx_set(SSBRX_DSB, -1, 0), -1);
    CHECK_EQ(ssb_rx_set(SSBRX_ISB, SSBRX_UPPER, 0), -1);
    CHECK_EQ(ssb_rx_how(), SSBRX_SSB);
    CHECK_EQ(ssb_rx_set(SSBRX_SSB, -1, 0), 0);
    /* with it */
    CHECK_EQ(ssb_rx_set(SSBRX_DSB, -1, 1), 0);
    CHECK_EQ(ssb_rx_how(), SSBRX_DSB);
    CHECK_EQ(ssb_rx_set(SSBRX_ISB, SSBRX_LOWER, 1), 0);
    CHECK_EQ(ssb_rx_how(), SSBRX_ISB);
    CHECK_EQ(ssb_rx_listen(), SSBRX_LOWER);
    CHECK_EQ(ssb_rx_set(SSBRX_ISB, -1, 1), 0);  /* -1: the listen as it is */
    CHECK_EQ(ssb_rx_listen(), SSBRX_LOWER);
    /* not while the transmitter is keyed (it never is in DSB/ISB: the
     * refusal; this is the way into them from SSB while keyed) */
    CHECK_EQ(ssb_rx_set(SSBRX_SSB, -1, 1), 0);
    tx_guard_keyed(1);
    CHECK_EQ(ssb_rx_set(SSBRX_DSB, -1, 1), -1);
    CHECK_EQ(ssb_rx_how(), SSBRX_SSB);
    CHECK_EQ(ssb_rx_set(SSBRX_SSB, -1, 1), 0);  /* no change: taken */
    tx_guard_keyed(0);
    CHECK_EQ(ssb_rx_set(SSBRX_DSB, -1, 1), 0);
    ssb_rx_init();
    CHECK_EQ(ssb_rx_how(), SSBRX_SSB);
}

static void words(void)
{
    tx_guard_init();
    ssb_rx_init();
    /* SSB: the words as they were, in every mode */
    for (int m = 0; m < RADIO_MODES; m++) {
        CHECK_EQ(ssb_rx_active(m, 1), 0);
        CHECK_EQ(ssb_rx_code_word(m, 1, USB_CODE), USB_CODE);
        CHECK_EQ(ssb_rx_passband_word(m, 1), 0);
        CHECK(ssb_rx_name(m, 1) == 0);
    }
    /* DSB: in LSB and USB only, with our program only */
    CHECK_EQ(ssb_rx_set(SSBRX_DSB, -1, 1), 0);
    for (int m = 0; m < RADIO_MODES; m++) {
        int ssb = m == RADIO_LSB || m == RADIO_USB;

        CHECK_EQ(ssb_rx_active(m, 1), ssb);
        CHECK_EQ(ssb_rx_active(m, 0), 0);
        CHECK_EQ(ssb_rx_passband_word(m, 1), ssb ? SSBRX_WORD_DSB : 0u);
        CHECK_EQ(ssb_rx_passband_word(m, 0), 0);
        CHECK_EQ(ssb_rx_code_word(m, 0, LSB_CODE), LSB_CODE);
    }
    CHECK_EQ(ssb_rx_code_word(RADIO_USB, 1, USB_CODE), 0x22303013u);
    CHECK_EQ(ssb_rx_code_word(RADIO_LSB, 1, LSB_CODE), 0x22303013u);
    CHECK_EQ(ssb_rx_code_word(RADIO_USB, 1, 0x22000019u), 0x22303019u);     /* the TBW byte kept */
    CHECK_EQ(ssb_rx_code_word(RADIO_AM, 1, 0x220A0A13u), 0x220A0A13u);
    CHECK_STR(ssb_rx_name(RADIO_USB, 1), "DSB");
    CHECK(ssb_rx_name(RADIO_USB, 0) == 0);
    CHECK(ssb_rx_name(RADIO_CW, 1) == 0);
    /* ISB: the code says which side is heard */
    CHECK_EQ(ssb_rx_set(SSBRX_ISB, SSBRX_BOTH, 1), 0);
    CHECK_EQ(ssb_rx_code_word(RADIO_USB, 1, USB_CODE), 0x22313113u);
    CHECK_EQ(ssb_rx_passband_word(RADIO_LSB, 1), SSBRX_WORD_ISB);
    CHECK_STR(ssb_rx_name(RADIO_LSB, 1), "ISB");
    CHECK_EQ(ssb_rx_set(SSBRX_ISB, SSBRX_UPPER, 1), 0);
    CHECK_EQ(ssb_rx_code_word(RADIO_LSB, 1, LSB_CODE), 0x22323213u);
    CHECK_STR(ssb_rx_name(RADIO_USB, 1), "ISB-U");
    CHECK_EQ(ssb_rx_set(SSBRX_ISB, SSBRX_LOWER, 1), 0);
    CHECK_EQ(ssb_rx_code_word(RADIO_USB, 1, USB_CODE), 0x22333313u);
    CHECK_STR(ssb_rx_name(RADIO_USB, 1), "ISB-L");
    ssb_rx_init();
}

/* the passbands the words carry, read back as the SHARC reads them
 * (passband.h): DSB -3000 .. +3000 Hz, ISB 300 .. 3000 Hz */
static void passbands(void)
{
    int lo, hi;

    CHECK(passband_edges(SSBRX_WORD_DSB, &lo, &hi));
    CHECK_EQ(lo, -3000);
    CHECK_EQ(hi, 3000);
    CHECK(passband_edges(SSBRX_WORD_ISB, &lo, &hi));
    CHECK_EQ(lo, 300);
    CHECK_EQ(hi, 3000);
}

/* tx_guard: every source refused in LSB and USB while DSB or ISB is
 * chosen, with TXG_RX_ONLY; the other modes as before; allowed again in
 * SSB. Transmit ON, the region known, PTT Lock off: nothing else refuses. */
static void refusal(void)
{
    static const int srcs[] = { TXG_SRC_MIC, TXG_SRC_BT, TXG_SRC_ASKED, TXG_SRC_AUTO, TXG_SRC_FT8,
                                TXG_SRC_WSPR, TXG_SRC_BEACON, TXG_SRC_DIGI, TXG_SRC_BBS, TXG_SRC_CW,
                                TXG_SRC_WEB, TXG_SRC_RTTY, TXG_SRC_PSK, TXG_SRC_HELL,
                                TXG_SRC_TBEACON, TXG_SRC_FT4, TXG_SRC_SSTV, TXG_SRC_JT65, TXG_SRC_OLIVIA,
                                TXG_SRC_DVMEM, TXG_SRC_DVREPLY, TXG_SRC_FELD, TXG_SRC_DTMF, TXG_SRC_VMEM, TXG_SRC_ARDOP };
    uint32_t hz = MHZ(14.200);

    for (int how = SSBRX_DSB; how <= SSBRX_ISB; how++) {
        for (unsigned i = 0; i < sizeof srcs / sizeof srcs[0]; i++)
            for (int digital = 0; digital < 2; digital++) {
                tx_guard_init();
                ssb_rx_init();
                tx_guard_set_enabled(1);
                tx_guard_set_ptt_lock(0);
                /* SSB: allowed (the same call, so the refusal below is DSB's or ISB's) */
                CHECK_EQ(tx_guard_may_key(srcs[i], hz, RADIO_USB, digital), TXG_OK);
                tx_guard_init();
                tx_guard_set_enabled(1);
                tx_guard_set_ptt_lock(0);
                CHECK_EQ(ssb_rx_set(how, -1, 1), 0);
                CHECK(tx_guard_rx_only());
                CHECK_EQ(tx_guard_may_key(srcs[i], hz, RADIO_USB, digital), TXG_RX_ONLY);
                CHECK_EQ(tx_guard_may_key(srcs[i], hz, RADIO_LSB, digital), TXG_RX_ONLY);
                CHECK(tx_guard_rx_only_mode(RADIO_USB));
                CHECK(tx_guard_rx_only_mode(RADIO_LSB));
                CHECK(!tx_guard_rx_only_mode(RADIO_FM));
                /* even if our SHARC program went away meanwhile (stock's
                 * demodulates SSB then, but the choice stands) */
                CHECK_EQ(tx_guard_may_key(srcs[i], hz, RADIO_USB, digital), TXG_RX_ONLY);
            }
    }
    /* the other modes: as before (CW, AM and FM on their bands) */
    tx_guard_init();
    tx_guard_set_enabled(1);
    tx_guard_set_ptt_lock(0);
    CHECK_EQ(ssb_rx_set(SSBRX_DSB, -1, 1), 0);
    CHECK_EQ(tx_guard_may_key(TXG_SRC_MIC, MHZ(14.050), RADIO_CW, 0), TXG_OK);
    CHECK_EQ(tx_guard_may_key(TXG_SRC_MIC, MHZ(29.000), RADIO_AM, 0), TXG_OK);
    CHECK_EQ(tx_guard_may_key(TXG_SRC_MIC, MHZ(146.520), RADIO_FM, 0), TXG_OK);
    /* Transmit OFF still says so first */
    tx_guard_set_enabled(0);
    CHECK_EQ(tx_guard_may_key(TXG_SRC_MIC, hz, RADIO_USB, 0), TXG_TX_OFF);
    tx_guard_set_enabled(1);
    /* the note on the screen says why */
    {
        char t[64];

        while (tx_guard_note(t, sizeof t))
            ;
        CHECK_EQ(tx_guard_may_key(TXG_SRC_MIC, hz, RADIO_USB, 0), TXG_RX_ONLY);
        CHECK(tx_guard_note(t, sizeof t));
        CHECK_STR(t, "TX refused:\nmode is receive only (DSB/ISB)");
    }
    /* back to SSB: allowed again */
    CHECK_EQ(ssb_rx_set(SSBRX_SSB, -1, 1), 0);
    CHECK(!tx_guard_rx_only());
    CHECK_EQ(tx_guard_may_key(TXG_SRC_MIC, hz, RADIO_USB, 0), TXG_OK);
    CHECK_STR(tx_guard_why_text(TXG_RX_ONLY), "mode is receive only (DSB/ISB)");
    /* power-on: not refused */
    tx_guard_init();
    CHECK(!tx_guard_rx_only());
}

/* the QUICK MENU's touches: SSB RX steps SSB, DSB, ISB; ISB Listen
 * steps Both, USB, LSB; not without our program (SSB RX), not while keyed */
static void touches(void)
{
    tx_guard_init();
    ssb_rx_init();
    CHECK_EQ(ssb_rx_touch(SSBRX_ROW_RX, 0), -1);         /* stock's program: no DSB */
    CHECK_EQ(ssb_rx_how(), SSBRX_SSB);
    CHECK_EQ(ssb_rx_touch(SSBRX_ROW_RX, 1), 0);
    CHECK_EQ(ssb_rx_how(), SSBRX_DSB);
    CHECK(tx_guard_rx_only());
    CHECK_EQ(ssb_rx_touch(SSBRX_ROW_RX, 1), 0);
    CHECK_EQ(ssb_rx_how(), SSBRX_ISB);
    CHECK_EQ(ssb_rx_listen(), SSBRX_BOTH);
    CHECK_EQ(ssb_rx_touch(SSBRX_ROW_LISTEN, 1), 0);
    CHECK_EQ(ssb_rx_listen(), SSBRX_UPPER);
    CHECK_EQ(ssb_rx_touch(SSBRX_ROW_LISTEN, 1), 0);
    CHECK_EQ(ssb_rx_listen(), SSBRX_LOWER);
    CHECK_EQ(ssb_rx_touch(SSBRX_ROW_LISTEN, 1), 0);
    CHECK_EQ(ssb_rx_listen(), SSBRX_BOTH);
    CHECK_EQ(ssb_rx_how(), SSBRX_ISB);
    CHECK_EQ(ssb_rx_touch(SSBRX_ROW_RX, 1), 0);
    CHECK_EQ(ssb_rx_how(), SSBRX_SSB);
    CHECK(!tx_guard_rx_only());
    /* ISB Listen in SSB: kept for ISB, SSB stays (and transmit allowed) */
    CHECK_EQ(ssb_rx_touch(SSBRX_ROW_LISTEN, 0), 0);
    CHECK_EQ(ssb_rx_how(), SSBRX_SSB);
    CHECK_EQ(ssb_rx_listen(), SSBRX_UPPER);
    CHECK(!tx_guard_rx_only());
    /* keyed: nothing */
    tx_guard_keyed(1);
    CHECK_EQ(ssb_rx_touch(SSBRX_ROW_RX, 1), -1);
    CHECK_EQ(ssb_rx_touch(SSBRX_ROW_LISTEN, 1), -1);
    CHECK_EQ(ssb_rx_how(), SSBRX_SSB);
    CHECK_EQ(ssb_rx_listen(), SSBRX_UPPER);
    tx_guard_keyed(0);
    CHECK_EQ(ssb_rx_touch(SSBRX_ROWS, 1), -1);
    CHECK_EQ(ssb_rx_touch(-1, 1), -1);
    ssb_rx_init();
}

int main(void)
{
    choosing();
    touches();
    words();
    passbands();
    refusal();
    return check_done("test_ssb_rx");
}
