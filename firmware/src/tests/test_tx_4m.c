/* 4 m transmit as it will be once the bench check is passed (this test
 * alone is built with TX_GUARD_4M_CHECKED 1; drivers/tx_guard.h): refused
 * from every source unless SET > Function > 4 m Transmit was turned on for
 * the very plan in force, the UK's or Europe's; then only wholly inside
 * 70.000-70.500 MHz. The release's build, locked: test_tx_guard.c. */
#include "../drivers/tx_guard.c"
#include "host.h"

static const int modes[] = { RADIO_LSB, RADIO_USB, RADIO_CW, RADIO_CWR, RADIO_RTTY, RADIO_AM, RADIO_FM, RADIO_DV };
static const int codes[] = { 0, 1, 7, 255, TXG_4M_SAVED_UK, TXG_4M_SAVED_EU };

static void plan(int r)
{
    int on = tx_guard_enabled();

    tx_guard_set_enabled(0);
    CHECK_EQ(tx_guard_set_region(r, 1), 0);
    tx_guard_set_enabled(on);
}

static void fresh(int r, int code)
{
    tx_guard_init();
    CHECK_EQ(tx_guard_4m(), 0);                     /* off at every start */
    tx_guard_set_enabled(1);
    plan(r);
    tx_guard_set_max_power(100);
    tx_guard_set_ptt_lock(0);
    tx_guard_operator();
    tx_guard_set_4m(code);
}

/* the places that may key between 54 and 144 MHz, all inside 4 m */
static int open_count(void)
{
    int n = 0;

    for (uint32_t hz = 54100000; hz < 143900000; hz += hz > 69900000 && hz < 70600000 ? 500 : 100000)
        for (unsigned m = 0; m < sizeof modes / sizeof modes[0]; m++)
            for (int src = -1; src <= TXG_SRC_N; src++) {
                int32_t lo, hi;

                tx_guard_operator();
                if (tx_guard_may_key(src, hz, modes[m], 0) != TXG_OK)
                    continue;
                n++;
                CHECK_EQ(tx_guard_emission(modes[m], 0, hz, &lo, &hi), 0);
                CHECK((int64_t)hz + lo >= 70000000 && (int64_t)hz + hi <= 70500000);
            }
    return n;
}

int main(void)
{
    CHECK_EQ(TX_GUARD_4M_CHECKED, 1);
    for (int r = 0; r < TXG_REGION_N; r++)
        for (unsigned c = 0; r != TXG_REGION_JP && c < sizeof codes / sizeof codes[0]; c++) {
            int want = (r == TXG_REGION_UK && codes[c] == TXG_4M_SAVED_UK) ||
                       (r == TXG_REGION_EU && codes[c] == TXG_4M_SAVED_EU);

            fresh(r, codes[c]);
            CHECK_EQ(tx_guard_4m(), want);
            CHECK_EQ(open_count() > 0, want);
        }
    /* the code for the plan in force: none in the US, the narrowest */
    fresh(TXG_REGION_US, 0);
    CHECK_EQ(tx_guard_4m_code(), 0);
    CHECK_EQ(tx_guard_freq(70200000, RADIO_CW, 0), TXG_OUT_OF_BAND);
    plan(TXG_REGION_NARROW);
    CHECK_EQ(tx_guard_4m_code(), 0);
    plan(TXG_REGION_EU);
    CHECK_EQ(tx_guard_4m_code(), TXG_4M_SAVED_EU);
    CHECK_EQ(tx_guard_may_key(TXG_SRC_KEY, 70200000, RADIO_CW, 0), TXG_4M);
    CHECK_STR(tx_guard_why_text(TXG_4M), "4 m transmit is off (SET > Function)");

    /* turned on for one plan: another plan, from any link, does not open it */
    tx_guard_set_4m(tx_guard_4m_code());
    CHECK_EQ(tx_guard_may_key(TXG_SRC_KEY, 70200000, RADIO_CW, 0), TXG_OK);
    plan(TXG_REGION_UK);
    CHECK_EQ(tx_guard_4m(), 0);
    CHECK_EQ(tx_guard_freq(70200000, RADIO_CW, 0), TXG_4M);
    plan(TXG_REGION_US);
    CHECK_EQ(tx_guard_freq(70200000, RADIO_CW, 0), TXG_OUT_OF_BAND);
    plan(TXG_REGION_EU);
    CHECK_EQ(tx_guard_freq(70200000, RADIO_CW, 0), TXG_OK);         /* back on its own */

    /* the edges, by the emission */
    CHECK_EQ(tx_guard_freq(70000000, RADIO_CW, 0), TXG_OUT_OF_BAND);
    CHECK_EQ(tx_guard_freq(70002000, RADIO_CW, 0), TXG_OK);
    CHECK_EQ(tx_guard_freq(70500000, RADIO_CW, 0), TXG_OUT_OF_BAND);
    CHECK_EQ(tx_guard_freq(70495000, RADIO_FM, 0), TXG_OUT_OF_BAND);

    /* turned off while on the air: radio.c asks and cuts it */
    tx_guard_set_4m(0);
    CHECK_EQ(tx_guard_freq(70200000, RADIO_CW, 0), TXG_4M);
    /* Transmit OFF comes first; the other bands never notice */
    tx_guard_set_4m(TXG_4M_SAVED_EU);
    CHECK_EQ(tx_guard_freq(14050000, RADIO_CW, 0), TXG_OK);
    CHECK_EQ(tx_guard_ceiling_at(70200000, RADIO_CW, 0), tx_guard_ceiling());
    tx_guard_set_enabled(0);
    CHECK_EQ(tx_guard_may_key(TXG_SRC_KEY, 70200000, RADIO_CW, 0), TXG_TX_OFF);
    /* a J radio: never */
    tx_guard_init();
    tx_guard_set_radio_jp();
    tx_guard_set_4m(TXG_4M_SAVED_EU);
    CHECK_EQ(tx_guard_4m() | tx_guard_4m_code(), 0);
    CHECK_EQ(tx_guard_freq(70200000, RADIO_CW, 0), TXG_OUT_OF_BAND);
    return check_done("test_tx_4m");
}
