/* 630 m transmit (drivers/tx_guard.h TX_GUARD_630M_*): refused in every
 * mode and from every source unless SET > Function > 630 m Transmit is on;
 * on, only the US plan, only wholly inside 472-479 kHz, only the
 * operator's keying and WSPR, 1 % there and only there. */
#include "../drivers/tx_guard.c"
#include "host.h"

static const int modes[] = { RADIO_LSB, RADIO_USB, RADIO_CW, RADIO_CWR, RADIO_RTTY, RADIO_AM, RADIO_FM };

static void fresh(int r, int on)
{
    tx_guard_init();
    CHECK_EQ(tx_guard_630m(), 0);                   /* off at every start */
    tx_guard_set_enabled(0);
    CHECK_EQ(tx_guard_set_region(r, 1), 0);
    tx_guard_set_max_power(100);
    tx_guard_set_enabled(1);
    tx_guard_set_ptt_lock(0);
    tx_guard_operator();
    tx_guard_set_630m(on);
}

/* the places that may key from 100 kHz to 1.8 MHz, all inside and lawful */
static int open_count(void)
{
    int n = 0;

    for (uint32_t hz = 100000; hz < 1799000; hz += hz > 460000 && hz < 490000 ? 100 : 5000)
        for (unsigned m = 0; m < sizeof modes / sizeof modes[0]; m++)
            for (int src = -1; src <= TXG_SRC_N; src++)
                for (int d = 0; d < 2; d++) {
                    int32_t lo, hi;

                    tx_guard_operator();
                    if (tx_guard_may_key(src, hz, modes[m], d) != TXG_OK)
                        continue;
                    n++;
                    CHECK_EQ(tx_guard_emission(modes[m], d, hz, &lo, &hi), 0);
                    CHECK(!d || src == TXG_SRC_WSPR);       /* no other digital mode */
                    if (d && (modes[m] == RADIO_USB || modes[m] == RADIO_LSB))
                        hi = 1700, lo = -1700;              /* WSPR's tones, either sideband */
                    CHECK((int64_t)hz + lo >= 472000 && (int64_t)hz + hi <= 479000);
                    CHECK(!TXG_SRC_AUTOMATIC(src) || src == TXG_SRC_WSPR);
                    CHECK(tx_guard_ceiling_now() <= 1);
                }
    return n;
}

int main(void)
{
    static const uint8_t cal[7] = { 10, 20, 40, 60, 100, 150, 200 };
    uint8_t one;

    for (int r = 0; r < TXG_REGION_N; r++) {
        if (r == TXG_REGION_JP)
            continue;                               /* a J radio's own, never chosen */
        fresh(r, 0);
        CHECK_EQ(open_count(), 0);
        fresh(r, 1);
        CHECK(r == TXG_REGION_US ? open_count() > 0 : open_count() == 0);
    }
    fresh(TXG_REGION_US, 0);
    CHECK_EQ(tx_guard_may_key(TXG_SRC_KEY, 475000, RADIO_CW, 0), TXG_630M);
    CHECK_STR(tx_guard_why_text(TXG_630M), "630 m transmit is off (SET > Function)");
    tx_guard_set_630m(7);                           /* a bad word is OFF */
    CHECK_EQ(tx_guard_630m(), 0);
    tx_guard_set_630m(1);
    CHECK_EQ(tx_guard_may_key(TXG_SRC_KEY, 475000, RADIO_CW, 0), TXG_OK);
    CHECK_EQ(tx_guard_freq(474200, RADIO_USB, 1), TXG_OK);         /* WSPR's dial there */
    CHECK_EQ(tx_guard_may_key(TXG_SRC_WSPR, 474200, RADIO_USB, 1), TXG_OK);
    CHECK_EQ(tx_guard_may_key(TXG_SRC_MIC, 474200, RADIO_USB, 0), TXG_OUT_OF_BAND);  /* speech: 3 kHz either side */
    CHECK_EQ(tx_guard_freq(473600, RADIO_USB, 1), TXG_OUT_OF_BAND);
    CHECK_EQ(tx_guard_freq(472010, RADIO_CW, 0), TXG_OUT_OF_BAND); /* over the edge */
    CHECK_EQ(tx_guard_may_key(TXG_SRC_FT8, 474200, RADIO_USB, 1), TXG_630M);
    CHECK_EQ(tx_guard_may_key(TXG_SRC_JT9, 474200, RADIO_USB, 1), TXG_630M);        /* docs/TX_630M.md: a proposal */
    CHECK_EQ(tx_guard_may_key(TXG_SRC_HOTSPOT, 474200, RADIO_USB, 1) != TXG_OK, 1);
    /* the power: 1 % there whatever is asked, by hand too; the other bands as ever */
    one = tx_guard_drive_of(cal, 1);
    tx_guard_operator();
    CHECK_EQ(tx_guard_may_key(TXG_SRC_KEY, 475000, RADIO_CW, 0), TXG_OK);
    CHECK(tx_guard_drive_target(cal, 100, -1) <= one);
    CHECK(tx_guard_drive_target(cal, 100, 255) <= one);
    tx_guard_keyed(1);                              /* asked for elsewhere while keyed: the cap stays */
    tx_guard_may_key(TXG_SRC_KEY, 14050000, RADIO_CW, 0);
    CHECK_EQ(tx_guard_ceiling_now(), 1);
    tx_guard_set_630m(0);                           /* turned off meanwhile: radio.c cuts it */
    CHECK_EQ(tx_guard_freq(475000, RADIO_CW, 0), TXG_630M);
    tx_guard_keyed(0);
    tx_guard_operator();
    CHECK_EQ(tx_guard_may_key(TXG_SRC_KEY, 14050000, RADIO_CW, 0), TXG_OK);
    CHECK_EQ(tx_guard_ceiling_now(), tx_guard_ceiling());
    CHECK(tx_guard_ceiling() > 1);
    CHECK_EQ(tx_guard_ceiling_at(474200, RADIO_USB, 1), 1);
    CHECK_EQ(tx_guard_ceiling_at(14095600, RADIO_USB, 1), tx_guard_ceiling());
    /* the bench check raises 630 m's own cap alone, from the USB console
       with Transmit OFF; it opens nothing */
    CHECK_EQ(tx_guard_bench630m(50, 1), -1);        /* Transmit ON */
    tx_guard_set_enabled(0);
    CHECK_EQ(tx_guard_bench630m(50, 0), -1);        /* not the USB console */
    CHECK_EQ(tx_guard_bench630m(101, 1), -1);
    CHECK_EQ(tx_guard_bench630m(-1, 1), -1);
    CHECK_EQ(tx_guard_bench630m_on(), 0);
    CHECK_EQ(tx_guard_ceiling_at(474200, RADIO_USB, 1), 1);
    CHECK_EQ(tx_guard_bench630m(50, 1), 0);
    tx_guard_set_enabled(1);
    CHECK_EQ(tx_guard_ceiling_at(475000, RADIO_CW, 0), 50);
    CHECK_EQ(tx_guard_ceiling_at(14095600, RADIO_USB, 1), 100);
    tx_guard_operator();
    CHECK_EQ(tx_guard_may_key(TXG_SRC_KEY, 475000, RADIO_CW, 0), TXG_630M);     /* the setting is OFF */
    tx_guard_set_630m(1);
    CHECK_EQ(tx_guard_may_key(TXG_SRC_ARDOP, 475000, RADIO_USB, 1), TXG_630M);
    tx_guard_operator();
    CHECK_EQ(tx_guard_may_key(TXG_SRC_KEY, 475000, RADIO_CW, 0), TXG_OK);
    CHECK_EQ(tx_guard_ceiling_now(), 50);
    tx_guard_set_max_power(10);                     /* Max TX Power still holds */
    CHECK_EQ(tx_guard_ceiling_now(), 10);
    tx_guard_set_max_power(100);
    CHECK_EQ(tx_guard_bench630m(0, 0), 0);          /* off: from anywhere, and while ON */
    CHECK_EQ(tx_guard_ceiling_now(), 1);
    tx_guard_set_enabled(0);
    CHECK_EQ(tx_guard_bench630m(50, 1), 0);
    tx_guard_init();
    CHECK_EQ(tx_guard_bench630m_on(), 0);           /* never kept */
    fresh(TXG_REGION_US, 1);
    /* Transmit OFF still comes first */
    tx_guard_set_630m(1);
    tx_guard_set_enabled(0);
    CHECK_EQ(tx_guard_may_key(TXG_SRC_KEY, 475000, RADIO_CW, 0), TXG_TX_OFF);
    return check_done("test_tx_630");
}
