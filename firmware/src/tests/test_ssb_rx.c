/* ssb_rx: DSB and ISB as SSB's choices (drivers/ssb_rx.c,
 * docs/DSB_ISB.md): what may be chosen when, the words radio.c sends for
 * them, the screen's names, and tx_guard's rules that go with them: ISB
 * receive only (TXG_RX_ONLY: every source refused in LSB and USB while
 * ISB is chosen, the other modes not; allowed again once back to SSB);
 * DSB transmits DSB-SC (#115, dsp/tx.c), the voice sources only
 * (TXG_DSB_DATA for the data modes), its emission counted both sides of
 * the carrier (+-3 kHz) on every band. */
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
    tx_guard_operator();                /* a hand on the radio since the start (tx_guard.h) */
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
    tx_guard_operator();                /* (a hand) */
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

/* tx_guard: every source refused in LSB and USB while ISB is chosen,
 * with TXG_RX_ONLY; the other modes as before; allowed again in SSB.
 * DSB: the voice sources allowed as in SSB, the data ones refused
 * (TXG_DSB_DATA). Transmit ON, the region known, PTT Lock off: nothing
 * else refuses. */
/* a fresh tx_guard (Transmit ON, PTT Lock off) with @how chosen, then
 * one request: an automatic source asked twice in a row meets its own
 * gap (TXG_TOO_SOON), so an allowed one is asked from fresh each time */
static int fresh_key(int how, int src, uint32_t hz, int mode, int digital)
{
    tx_guard_init();
    tx_guard_operator();                /* (a hand) */
    ssb_rx_init();
    tx_guard_set_enabled(1);
    tx_guard_set_ptt_lock(0);
    if (ssb_rx_set(how, -1, 1))
        return -1;
    return tx_guard_may_key(src, hz, mode, digital);
}

static void refusal(void)
{
    static const int srcs[] = { TXG_SRC_MIC, TXG_SRC_BT, TXG_SRC_ASKED, TXG_SRC_AUTO, TXG_SRC_FT8,
                                TXG_SRC_WSPR, TXG_SRC_BEACON, TXG_SRC_DIGI, TXG_SRC_BBS, TXG_SRC_CW,
                                TXG_SRC_WEB, TXG_SRC_RTTY, TXG_SRC_PSK, TXG_SRC_HELL,
                                TXG_SRC_TBEACON, TXG_SRC_FT4, TXG_SRC_SSTV, TXG_SRC_JT65, TXG_SRC_OLIVIA,
                                TXG_SRC_DVMEM, TXG_SRC_DVREPLY, TXG_SRC_FELD, TXG_SRC_DTMF, TXG_SRC_VMEM, TXG_SRC_ARDOP, TXG_SRC_JT9 };
    /* 160 m: the US plan has voice, pictures and data alike there, so
       every source may key in SSB (tx_guard_seg_why, #266) */
    uint32_t hz = MHZ(1.900);

    for (int how = SSBRX_DSB; how <= SSBRX_ISB; how++) {
        for (unsigned i = 0; i < sizeof srcs / sizeof srcs[0]; i++)
            for (int digital = 0; digital < 2; digital++) {
                /* ISB: refused; DSB: voice as SSB, the data modes refused */
                int want = how == SSBRX_ISB ? TXG_RX_ONLY : digital ? TXG_DSB_DATA : TXG_OK;

                tx_guard_init();
                tx_guard_operator();    /* (a hand) */
                ssb_rx_init();
                tx_guard_set_enabled(1);
                tx_guard_set_ptt_lock(0);
                /* SSB: allowed (the same call, so the refusal below is DSB's or ISB's) */
                CHECK_EQ(tx_guard_may_key(srcs[i], hz, RADIO_USB, digital), TXG_OK);
                tx_guard_init();
                tx_guard_operator();    /* (a hand) */
                tx_guard_set_enabled(1);
                tx_guard_set_ptt_lock(0);
                CHECK_EQ(ssb_rx_set(how, -1, 1), 0);
                if (how == SSBRX_ISB) {
                    CHECK(tx_guard_rx_only());
                    CHECK(!tx_guard_dsb());
                    CHECK(tx_guard_rx_only_mode(RADIO_USB));
                    CHECK(tx_guard_rx_only_mode(RADIO_LSB));
                } else {
                    CHECK(!tx_guard_rx_only());
                    CHECK(tx_guard_dsb());
                    CHECK(!tx_guard_rx_only_mode(RADIO_USB));
                    CHECK(!tx_guard_rx_only_mode(RADIO_LSB));
                }
                CHECK(!tx_guard_rx_only_mode(RADIO_FM));
                CHECK(!tx_guard_dsb_mode(RADIO_FM));
                CHECK_EQ(tx_guard_may_key(srcs[i], hz, RADIO_USB, digital), want);
                CHECK_EQ(fresh_key(how, srcs[i], hz, RADIO_LSB, digital), want);
                /* even if our SHARC program went away meanwhile (stock's
                 * demodulates SSB then, but the choice stands) */
                CHECK_EQ(fresh_key(how, srcs[i], hz, RADIO_USB, digital), want);
            }
    }
    /* the other modes: as before (CW, AM and FM on their bands) */
    tx_guard_init();
    tx_guard_operator();                /* (a hand) */
    tx_guard_set_enabled(1);
    tx_guard_set_ptt_lock(0);
    CHECK_EQ(ssb_rx_set(SSBRX_ISB, -1, 1), 0);
    CHECK_EQ(tx_guard_may_key(TXG_SRC_MIC, MHZ(14.050), RADIO_CW, 0), TXG_OK);
    CHECK_EQ(tx_guard_may_key(TXG_SRC_MIC, MHZ(29.000), RADIO_AM, 0), TXG_OK);
    CHECK_EQ(tx_guard_may_key(TXG_SRC_MIC, MHZ(146.520), RADIO_FM, 0), TXG_OK);
    CHECK_EQ(ssb_rx_set(SSBRX_DSB, -1, 1), 0);
    CHECK_EQ(tx_guard_may_key(TXG_SRC_FT8, MHZ(14.074), RADIO_CW, 1), TXG_OK);  /* not LSB/USB: as before */
    CHECK_EQ(tx_guard_may_key(TXG_SRC_MIC, MHZ(14.050), RADIO_CW, 0), TXG_OK);
    CHECK_EQ(tx_guard_may_key(TXG_SRC_MIC, MHZ(29.000), RADIO_AM, 0), TXG_OK);
    CHECK_EQ(tx_guard_may_key(TXG_SRC_MIC, MHZ(146.520), RADIO_FM, 0), TXG_OK);
    /* Transmit OFF still says so first */
    tx_guard_set_enabled(0);
    CHECK_EQ(tx_guard_may_key(TXG_SRC_MIC, hz, RADIO_USB, 0), TXG_TX_OFF);
    tx_guard_set_enabled(1);
    CHECK_EQ(tx_guard_may_key(TXG_SRC_FT8, hz, RADIO_USB, 1), TXG_DSB_DATA);
    CHECK_STR(tx_guard_why_text(TXG_DSB_DATA), "DSB/ISB: voice only (data in SSB)");
    CHECK_EQ(ssb_rx_set(SSBRX_ISB, -1, 1), 0);
    /* the note on the screen says why */
    {
        char t[64];

        while (tx_guard_note(t, sizeof t))
            ;
        CHECK_EQ(tx_guard_may_key(TXG_SRC_MIC, hz, RADIO_USB, 0), TXG_RX_ONLY);
        CHECK(tx_guard_note(t, sizeof t));
        CHECK_STR(t, "TX refused:\nmode is receive only (ISB)");
    }
    /* back to SSB: allowed again */
    CHECK_EQ(ssb_rx_set(SSBRX_SSB, -1, 1), 0);
    CHECK(!tx_guard_rx_only());
    CHECK(!tx_guard_dsb());
    CHECK_EQ(tx_guard_may_key(TXG_SRC_MIC, hz, RADIO_USB, 0), TXG_OK);
    CHECK_STR(tx_guard_why_text(TXG_RX_ONLY), "mode is receive only (ISB)");
    /* DSB to ISB and back: each one's rule, never neither */
    CHECK_EQ(ssb_rx_set(SSBRX_DSB, -1, 1), 0);
    CHECK_EQ(ssb_rx_set(SSBRX_ISB, -1, 1), 0);
    CHECK(tx_guard_rx_only() && !tx_guard_dsb());
    CHECK_EQ(ssb_rx_set(SSBRX_DSB, -1, 1), 0);
    CHECK(!tx_guard_rx_only() && tx_guard_dsb());
    /* power-on: not refused, not DSB */
    tx_guard_init();
    tx_guard_operator();                /* (a hand) */
    CHECK(!tx_guard_rx_only());
    CHECK(!tx_guard_dsb());
}

/* ISB's lock (ISB_TX_BENCHED 0): locked at every start, no word for the
 * SHARC; unlocked it has DSB's rules (both sides counted, voice only) */
static void isb_lock(void)
{
    int32_t lo, hi;

    CHECK_EQ(fresh_key(SSBRX_ISB, TXG_SRC_MIC, MHZ(14.2), RADIO_USB, 0), TXG_RX_ONLY);
    CHECK_EQ(ISB_TX_BENCHED, 0);
    CHECK(ssb_rx_isb_locked());
    CHECK_EQ(ssb_rx_set_other(1), 0);
    CHECK_EQ(ssb_rx_isb_bits(RADIO_USB, 1), 0);
    CHECK_EQ(ssb_rx_isb_unlock(1), 0);
    CHECK(!tx_guard_rx_only() && tx_guard_dsb());
    CHECK_EQ(ssb_rx_isb_bits(RADIO_USB, 1), 0x28);
    CHECK_EQ(ssb_rx_isb_bits(RADIO_LSB, 1), 0x38);
    CHECK_EQ(ssb_rx_isb_bits(RADIO_LSB, 0), 0);         /* stock's SHARC program */
    CHECK_EQ(ssb_rx_isb_bits(RADIO_CW, 1), 0);
    CHECK_EQ(ssb_rx_touch(SSBRX_ROW_OTHER, 1), 0);
    CHECK_EQ(ssb_rx_isb_bits(RADIO_USB, 1), 0x20);
    CHECK_EQ(tx_guard_may_key(TXG_SRC_MIC, MHZ(14.2), RADIO_USB, 0), TXG_OK);
    CHECK_EQ(tx_guard_may_key(TXG_SRC_FT8, MHZ(14.2), RADIO_USB, 1), TXG_DSB_DATA);
    CHECK_EQ(tx_guard_emission(RADIO_USB, 0, MHZ(144.2), &lo, &hi), 0);
    CHECK_EQ(lo, -3000);
    CHECK_EQ(hi, 3000);
    CHECK_EQ(tx_guard_may_key(TXG_SRC_MIC, MHZ(144.0010), RADIO_USB, 0), TXG_OUT_OF_BAND);
    /* nothing changes while keyed */
    tx_guard_keyed(1);
    CHECK_EQ(ssb_rx_isb_unlock(0), -1);
    CHECK_EQ(ssb_rx_set_other(1), -1);
    CHECK(!ssb_rx_isb_locked() && !ssb_rx_other());
    tx_guard_keyed(0);
    /* SSB and DSB: no ISB word, unlocked or not; locked again: refused at once */
    CHECK_EQ(ssb_rx_set(SSBRX_DSB, -1, 1), 0);
    CHECK_EQ(ssb_rx_isb_bits(RADIO_USB, 1), 0);
    CHECK_EQ(ssb_rx_set(SSBRX_SSB, -1, 1), 0);
    CHECK_EQ(ssb_rx_isb_bits(RADIO_USB, 1), 0);
    CHECK_EQ(ssb_rx_set(SSBRX_ISB, -1, 1), 0);
    CHECK_EQ(ssb_rx_isb_unlock(0), 0);
    CHECK(tx_guard_rx_only() && !tx_guard_dsb());
    CHECK_EQ(ssb_rx_isb_bits(RADIO_USB, 1), 0);
    ssb_rx_isb_unlock(1);
    ssb_rx_init();
    CHECK(ssb_rx_isb_locked() && !tx_guard_rx_only() && !tx_guard_dsb());
}

/* DSB's emission: the TBW's 300..2700 Hz either side of the carrier,
 * counted as +-3 kHz (SSB_W) on every band, so a DSB carrier within
 * 3 kHz of a band edge is refused where USB or LSB alone may still go
 * on V/UHF (one side counted there). On HF tx_guard already counts SSB
 * both sides (TX_GUARD_HF_SIDEBAND_CHECKED 0), so DSB's edges there are
 * SSB's. US plan: 6 m 50.000-54.000, 2 m 144.000-148.000 MHz. */
static void dsb_edges(void)
{
    int32_t lo, hi;

    tx_guard_init();
    tx_guard_operator();                /* (a hand) */
    ssb_rx_init();
    tx_guard_set_enabled(1);
    tx_guard_set_ptt_lock(0);
    /* SSB on 2 m and 6 m: USB from the bottom edge, LSB up to the top.
       That is the band plan's answer (tx_guard_freq). Under 144.1 and
       50.1 MHz the US plan has CW alone (tx_guard_seg_why, #266), so the
       microphone's own key-up at a bottom edge is asked on 70 cm
       (430-450 MHz) */
    CHECK_EQ(tx_guard_freq(MHZ(144.0010), RADIO_USB, 0), TXG_OK);
    CHECK_EQ(tx_guard_may_key(TXG_SRC_MIC, MHZ(144.0010), RADIO_USB, 0), TXG_SEG_CW);
    CHECK_EQ(tx_guard_may_key(TXG_SRC_MIC, MHZ(430.0010), RADIO_USB, 0), TXG_OK);
    CHECK_EQ(tx_guard_may_key(TXG_SRC_MIC, MHZ(147.9990), RADIO_LSB, 0), TXG_OK);
    CHECK_EQ(tx_guard_freq(MHZ(50.0010), RADIO_USB, 0), TXG_OK);
    CHECK_EQ(tx_guard_may_key(TXG_SRC_MIC, MHZ(50.0010), RADIO_USB, 0), TXG_SEG_CW);
    /* and the microphone's own key-up on 6 m and 2 m, from where voice starts */
    CHECK_EQ(tx_guard_may_key(TXG_SRC_MIC, MHZ(50.1000), RADIO_USB, 0), TXG_OK);
    CHECK_EQ(tx_guard_may_key(TXG_SRC_MIC, MHZ(144.1000), RADIO_USB, 0), TXG_OK);
    CHECK_EQ(ssb_rx_set(SSBRX_DSB, -1, 1), 0);
    for (int m = RADIO_LSB; m <= RADIO_USB; m++) {
        CHECK_EQ(tx_guard_emission(m, 0, MHZ(144.2), &lo, &hi), 0);
        CHECK_EQ(lo, -3000);
        CHECK_EQ(hi, 3000);
        CHECK_EQ(tx_guard_emission(m, 0, MHZ(14.2), &lo, &hi), 0);
        CHECK_EQ(lo, -3000);
        CHECK_EQ(hi, 3000);
        /* 2 m: within 3 kHz of either edge refused, from 3 kHz allowed */
        CHECK_EQ(tx_guard_may_key(TXG_SRC_MIC, MHZ(144.0010), m, 0), TXG_OUT_OF_BAND);
        CHECK_EQ(tx_guard_may_key(TXG_SRC_MIC, 144002999u, m, 0), TXG_OUT_OF_BAND);
        CHECK_EQ(tx_guard_freq(144003000u, m, 0), TXG_OK);
        CHECK_EQ(tx_guard_may_key(TXG_SRC_MIC, 144003000u, m, 0), TXG_SEG_CW);    /* in the band; CW alone there */
        CHECK_EQ(tx_guard_may_key(TXG_SRC_MIC, MHZ(430.0010), m, 0), TXG_OUT_OF_BAND);
        CHECK_EQ(tx_guard_may_key(TXG_SRC_MIC, 430002999u, m, 0), TXG_OUT_OF_BAND);
        CHECK_EQ(tx_guard_may_key(TXG_SRC_MIC, 430003000u, m, 0), TXG_OK);
        CHECK_EQ(tx_guard_may_key(TXG_SRC_MIC, 147997000u, m, 0), TXG_OK);
        CHECK_EQ(tx_guard_may_key(TXG_SRC_MIC, 147997001u, m, 0), TXG_OUT_OF_BAND);
        CHECK_EQ(tx_guard_may_key(TXG_SRC_MIC, MHZ(147.9990), m, 0), TXG_OUT_OF_BAND);
        /* 6 m and 20 m the same */
        CHECK_EQ(tx_guard_may_key(TXG_SRC_MIC, MHZ(50.0010), m, 0), TXG_OUT_OF_BAND);
        CHECK_EQ(tx_guard_freq(MHZ(50.0030), m, 0), TXG_OK);
        CHECK_EQ(tx_guard_may_key(TXG_SRC_MIC, MHZ(50.0030), m, 0), TXG_SEG_CW);
        CHECK_EQ(tx_guard_may_key(TXG_SRC_MIC, 50102999u, m, 0), TXG_SEG_CW);      /* DSB: 3 kHz each side */
        CHECK_EQ(tx_guard_may_key(TXG_SRC_MIC, 50103000u, m, 0), TXG_OK);
        CHECK_EQ(tx_guard_may_key(TXG_SRC_MIC, 144103000u, m, 0), TXG_OK);
        CHECK_EQ(tx_guard_may_key(TXG_SRC_MIC, MHZ(14.0029), m, 0), TXG_OUT_OF_BAND);
        CHECK_EQ(tx_guard_may_key(TXG_SRC_MIC, MHZ(14.3471), m, 0), TXG_OUT_OF_BAND);
        CHECK_EQ(tx_guard_may_key(TXG_SRC_MIC, MHZ(14.3470), m, 0), TXG_OK);
        /* the radio task's check while keyed agrees (tx_guard_freq) */
        CHECK_EQ(tx_guard_freq(MHZ(144.0010), m, 0), TXG_OUT_OF_BAND);
        CHECK_EQ(tx_guard_freq(MHZ(144.2), m, 0), TXG_OK);
    }
    /* back to SSB: one side again on V/UHF */
    CHECK_EQ(ssb_rx_set(SSBRX_SSB, -1, 1), 0);
    CHECK_EQ(tx_guard_freq(MHZ(144.0010), RADIO_USB, 0), TXG_OK);
    CHECK_EQ(tx_guard_may_key(TXG_SRC_MIC, MHZ(430.0010), RADIO_USB, 0), TXG_OK);
    CHECK_EQ(tx_guard_emission(RADIO_USB, 0, MHZ(144.2), &lo, &hi), 0);
    CHECK_EQ(lo, 0);
    /* DSB chosen without our SHARC program is refused, so it never counts */
    CHECK_EQ(ssb_rx_set(SSBRX_DSB, -1, 0), -1);
    CHECK(!tx_guard_dsb());
}

/* wide SSB (#165): the microphone's SSB counted 500 Hz past its high
 * edge; the data modes, FreeDV and DSB as ever; never narrower while keyed */
static void wide_edges(void)
{
    int32_t lo, hi;

    tx_guard_init();
    tx_guard_operator();                /* (a hand) */
    ssb_rx_init();
    tx_guard_set_enabled(1);
    tx_guard_set_ptt_lock(0);
    CHECK_EQ(tx_guard_ssb_wide(), 0);
    CHECK_EQ(tx_guard_may_key(TXG_SRC_MIC, MHZ(147.9965), RADIO_USB, 0), TXG_OK);
    for (int w = 4000; w <= 5000; w += 1000) {
        int e = w + 500;

        tx_guard_set_ssb_wide(w);
        CHECK_EQ(tx_guard_ssb_wide(), w);
        CHECK_EQ(tx_guard_emission(RADIO_USB, 0, MHZ(144.2), &lo, &hi), 0);
        CHECK_EQ(lo, 0);
        CHECK_EQ(hi, e);
        CHECK_EQ(tx_guard_emission(RADIO_LSB, 0, MHZ(144.2), &lo, &hi), 0);
        CHECK_EQ(lo, -e);
        CHECK_EQ(hi, 0);
        CHECK_EQ(tx_guard_emission(RADIO_LSB, 0, MHZ(7.2), &lo, &hi), 0);
        CHECK_EQ(lo, -e);
        CHECK_EQ(hi, e);
        CHECK_EQ(tx_guard_may_key(TXG_SRC_MIC, 148000000u - (uint32_t)e, RADIO_USB, 0), TXG_OK);
        CHECK_EQ(tx_guard_may_key(TXG_SRC_MIC, 148000001u - (uint32_t)e, RADIO_USB, 0), TXG_OUT_OF_BAND);
        CHECK_EQ(tx_guard_may_key(TXG_SRC_MIC, 14350001u - (uint32_t)e, RADIO_USB, 0), TXG_OUT_OF_BAND);
        /* a data mode and FreeDV: 3 kHz as before */
        CHECK_EQ(tx_guard_emission(RADIO_USB, 1, MHZ(144.2), &lo, &hi), 0);
        CHECK_EQ(hi, 3000);
        CHECK_EQ(tx_guard_emission(RADIO_FDV, 0, MHZ(144.2), &lo, &hi), 0);
        CHECK_EQ(hi, 3000);
        /* DSB: never sent wide */
        CHECK_EQ(ssb_rx_set(SSBRX_DSB, -1, 1), 0);
        CHECK_EQ(tx_guard_emission(RADIO_USB, 0, MHZ(144.2), &lo, &hi), 0);
        CHECK_EQ(lo, -3000);
        CHECK_EQ(hi, 3000);
        CHECK_EQ(ssb_rx_set(SSBRX_SSB, -1, 1), 0);
    }
    /* keyed: may grow, not shrink */
    tx_guard_set_ssb_wide(4000);
    CHECK_EQ(tx_guard_may_key(TXG_SRC_MIC, MHZ(144.2), RADIO_USB, 0), TXG_OK);
    tx_guard_keyed(1);
    tx_guard_set_ssb_wide(5000);
    CHECK_EQ(tx_guard_ssb_wide(), 5000);
    tx_guard_set_ssb_wide(0);
    CHECK_EQ(tx_guard_ssb_wide(), 5000);
    tx_guard_keyed(0);
    tx_guard_set_ssb_wide(4500);        /* no such width: not wide */
    CHECK_EQ(tx_guard_ssb_wide(), 0);
    CHECK_EQ(tx_guard_emission(RADIO_USB, 0, MHZ(144.2), &lo, &hi), 0);
    CHECK_EQ(hi, 3000);
}

/* the QUICK MENU's touches: SSB RX steps SSB, DSB, ISB; ISB Listen
 * steps Both, USB, LSB; not without our program (SSB RX), not while keyed */
static void touches(void)
{
    tx_guard_init();
    tx_guard_operator();                /* (a hand) */
    ssb_rx_init();
    CHECK_EQ(ssb_rx_touch(SSBRX_ROW_RX, 0), -1);         /* stock's program: no DSB */
    CHECK_EQ(ssb_rx_how(), SSBRX_SSB);
    CHECK_EQ(ssb_rx_touch(SSBRX_ROW_RX, 1), 0);
    CHECK_EQ(ssb_rx_how(), SSBRX_DSB);
    CHECK(!tx_guard_rx_only());          /* DSB transmits (#115) */
    CHECK(tx_guard_dsb());
    CHECK_EQ(ssb_rx_touch(SSBRX_ROW_RX, 1), 0);
    CHECK_EQ(ssb_rx_how(), SSBRX_ISB);
    CHECK(tx_guard_rx_only());
    CHECK(!tx_guard_dsb());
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
    isb_lock();
    dsb_edges();
    wide_edges();
    return check_done("test_ssb_rx");
}
