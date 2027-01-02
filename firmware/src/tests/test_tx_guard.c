/* tx_guard.c: the transmit safeguards' decisions. The band edges below are
 * written out from 47 CFR 97.301 (eCFR 2026-12-01), not taken from the
 * table under test, so a wrong table entry fails here. */
#include <stdio.h>
#include "host.h"
#include "lib.h"
#include "../drivers/tx_guard.c"

/* The tests here were written for transmit allowed: each fresh start
 * also turns SET > Function > Transmit ON and Max TX Power to 100 %, so
 * the build's ceiling (TX_GUARD_POWER_MAX_PCT) is the one in force, and
 * touches the radio (until 2026-12-26 the power-on counted as that).
 * test_tx_enable.c checks the switch OFF and the default (100 %) themselves. */
static void init_transmit_on(void)
{
    tx_guard_init();
    tx_guard_set_enabled(1);
    tx_guard_set_max_power(100);
    tx_guard_ptt(0);                    /* radio.c's first polls: the PTT and the key at rest */
    for (int i = 0; i < TXG_KEY_OPEN_POLLS; i++)    /* the key seen open, let go (tx_guard.h) */
        tx_guard_key(0);
    tx_guard_operator();                /* a hand on the radio since the start (test_tx_start.c: without) */
}
#define tx_guard_init init_transmit_on

#define MHZ(x) ((uint32_t)((x) * 1000000.0 + 0.5))

static int ok(uint32_t hz, int mode)
{
    return tx_guard_freq(hz, mode, 0) == TXG_OK;
}

/* the US allocations the plan must hold, edge to edge */
static const struct { uint32_t lo, hi; } law[] = {
    { 1800000, 2000000 }, { 3500000, 4000000 }, { 7000000, 7300000 },
    { 10100000, 10150000 }, { 14000000, 14350000 }, { 18068000, 18168000 },
    { 21000000, 21450000 }, { 24890000, 24990000 }, { 28000000, 29700000 },
    { 50000000, 54000000 }, { 144000000, 148000000 }, { 430000000, 450000000 },
};

static void edges(void)
{
    int n = (int)(sizeof law / sizeof law[0]);

    CHECK_EQ(tx_guard_n_bands, n);
    for (int i = 0; i < n; i++) {
        /* a keyed carrier (CW, +-1000 Hz): inside by its width, not 1 Hz more */
        CHECK(ok(law[i].lo + 1000, RADIO_CW));
        CHECK(!ok(law[i].lo + 999, RADIO_CW));
        CHECK(ok(law[i].hi - 1000, RADIO_CW));
        CHECK(!ok(law[i].hi - 999, RADIO_CW));
        /* the allocation itself, and 1 Hz past each edge */
        CHECK(tx_guard_band_of(law[i].lo, law[i].hi) >= 0);
        CHECK_EQ(tx_guard_band_of(law[i].lo - 1, law[i].lo + 10), -1);
        CHECK_EQ(tx_guard_band_of(law[i].hi - 10, law[i].hi + 1), -1);
        /* the middle, in each transmitting mode; WFM and RTTY-R are receive
           only, so refused everywhere (RTTY-R: RTTY on the upper sideband,
           a receive mode, no tx_guard emission) */
        for (int m = RADIO_LSB; m < RADIO_MODES; m++)
            if (m != RADIO_WFM && m != RADIO_RTTYR)
                CHECK(ok(law[i].lo / 2 + law[i].hi / 2, m));
        CHECK_EQ(tx_guard_freq(law[i].lo / 2 + law[i].hi / 2, RADIO_RTTYR, 0), TXG_NO_MODE);
    }
}

static void sidebands(void)
{
    /* V/UHF, where the IF's sideband is known (dsp/tx.c): USB above, LSB below */
    CHECK(ok(MHZ(144.000), RADIO_USB));
    CHECK(!ok(MHZ(144.000), RADIO_LSB));
    CHECK(ok(MHZ(144.003), RADIO_LSB));
    CHECK(!ok(MHZ(144.0029), RADIO_LSB));
    CHECK(ok(MHZ(147.997), RADIO_USB));
    CHECK(!ok(MHZ(147.9971), RADIO_USB));
    CHECK(ok(MHZ(148.000), RADIO_LSB));
    CHECK(!ok(MHZ(148.000), RADIO_USB));
    CHECK(ok(MHZ(430.000), RADIO_USB));
    CHECK(!ok(MHZ(430.000), RADIO_LSB));
    CHECK(!ok(MHZ(449.999), RADIO_USB));
    /* HF: not checked, so both sides must fit, whichever is asked */
    CHECK(!TX_GUARD_HF_SIDEBAND_CHECKED);
    CHECK(!ok(MHZ(7.0002), RADIO_LSB));
    CHECK(!ok(MHZ(7.0002), RADIO_USB));
    CHECK(ok(MHZ(7.003), RADIO_LSB));
    CHECK(ok(MHZ(7.003), RADIO_USB));
    CHECK(!ok(MHZ(14.3499), RADIO_USB));
    CHECK(!ok(MHZ(14.3480), RADIO_USB));
    CHECK(ok(MHZ(14.347), RADIO_USB));
    CHECK(ok(MHZ(14.200), RADIO_USB));
    CHECK(!ok(MHZ(14.400), RADIO_USB));
    CHECK(!ok(MHZ(28.000), RADIO_USB));
    CHECK(ok(MHZ(29.697), RADIO_LSB));
    /* 6 m is above 30 MHz: its sideband is the V/UHF one */
    CHECK(ok(MHZ(50.000), RADIO_USB));
    CHECK(!ok(MHZ(50.000), RADIO_LSB));
}

static void modes(void)
{
    /* FM +-8 kHz */
    CHECK(ok(MHZ(146.520), RADIO_FM));
    CHECK(ok(MHZ(147.992), RADIO_FM));
    CHECK(!ok(MHZ(147.995), RADIO_FM));
    CHECK(!ok(MHZ(144.005), RADIO_FM));
    CHECK(!ok(MHZ(144.005), RADIO_DMR));
    CHECK(ok(MHZ(438.500), RADIO_DV));
    CHECK(ok(MHZ(433.000), RADIO_M17));
    CHECK(!ok(MHZ(449.995), RADIO_FM));
    /* AM +-5 kHz */
    CHECK(ok(MHZ(29.000), RADIO_AM));
    CHECK(!ok(MHZ(29.697), RADIO_AM));
    /* WFM never, in a band or not */
    CHECK_EQ(tx_guard_freq(MHZ(146.520), RADIO_WFM, 0), TXG_NO_MODE);
    CHECK_EQ(tx_guard_freq(MHZ(98.100), RADIO_WFM, 0), TXG_NO_MODE);
    CHECK_EQ(tx_guard_freq(MHZ(146.520), RADIO_MODES, 0), TXG_NO_MODE);
    CHECK_EQ(tx_guard_freq(MHZ(146.520), -1, 0), TXG_NO_MODE);
    /* the digital modulator (FT8) as SSB */
    CHECK_EQ(tx_guard_freq(MHZ(14.074), RADIO_USB, 1), TXG_OK);
    CHECK_EQ(tx_guard_freq(MHZ(50.313), RADIO_USB, 1), TXG_OK);
    CHECK_EQ(tx_guard_freq(MHZ(144.174), RADIO_USB, 1), TXG_OK);
    CHECK_EQ(tx_guard_freq(MHZ(147.998), RADIO_USB, 1), TXG_OUT_OF_BAND);
    CHECK_EQ(tx_guard_freq(MHZ(147.998), RADIO_FM, 1), TXG_OUT_OF_BAND);
    CHECK_EQ(tx_guard_freq(MHZ(14.074), RADIO_WFM, 1), TXG_NO_MODE);
    /* the digital modulator in FM (APRS's AFSK as deviation): FM's
     * emission, both sides of the carrier, not SSB's */
    {
        int32_t lo = 0, hi = 0;

        CHECK_EQ(tx_guard_emission(RADIO_FM, 1, MHZ(144.390), &lo, &hi), 0);
        CHECK_EQ(lo, -8000);
        CHECK_EQ(hi, 8000);
    }
    CHECK_EQ(tx_guard_freq(MHZ(144.390), RADIO_FM, 1), TXG_OK);
    CHECK_EQ(tx_guard_freq(MHZ(147.995), RADIO_FM, 1), TXG_OUT_OF_BAND);
    CHECK_EQ(tx_guard_freq(MHZ(144.005), RADIO_FM, 1), TXG_OUT_OF_BAND);
    CHECK_EQ(tx_guard_freq(MHZ(29.697), RADIO_FM, 1), TXG_OUT_OF_BAND);
}

/* From 470 MHz up (the 800 MHz receive-only option, drivers/rx800.h) and
 * in the US cellular segments: nothing transmits, in any mode, in any
 * region's plan. No plan reaches that high today, so this holds even
 * without tx_guard_freq's rx800_tx_refused (tested in test_rx800): it
 * guards against a plan ever reaching up there. */
static void rx800_tx(void)
{
    static const int regions[] = { TXG_REGION_US, TXG_REGION_JP, TXG_REGION_UK, TXG_REGION_EU, TXG_REGION_NARROW,
                                   TXG_REGION_CA };

    for (unsigned r = 0; r < sizeof regions / sizeof regions[0]; r++) {
        init_transmit_on();
        tx_guard_set_region(regions[r], 1);
        /* across the whole extended range, every 1 MHz, and both edges */
        for (uint32_t hz = MHZ(470.0); hz <= MHZ(900.0); hz += MHZ(1.0))
            for (int mode = 0; mode < RADIO_MODES; mode++)
                for (int digital = 0; digital < 2; digital++)
                    CHECK(tx_guard_freq(hz, mode, digital) != TXG_OK);
        /* the four cellular edges and just inside them */
        {
            static const uint32_t cell[] = {
                824000000u, 824000001u, 849000000u, 848999999u,
                869000000u, 869000001u, 894000000u, 893999999u,
                836500000u, 881500000u,
            };

            for (unsigned i = 0; i < sizeof cell / sizeof cell[0]; i++)
                for (int mode = 0; mode < RADIO_MODES; mode++)
                    for (int digital = 0; digital < 2; digital++)
                        CHECK_EQ(tx_guard_freq(cell[i], mode, digital) == TXG_OK, 0);
        }
    }
    init_transmit_on();
}

static void not_amateur(void)
{
    /* the ones the audit names */
    CHECK_EQ(tx_guard_freq(MHZ(121.5), RADIO_AM, 0), TXG_OUT_OF_BAND);     /* aviation emergency */
    /* the airband: no allocation holds any of it, and MENU > LISTEN >
     * ACARS's channels (apps/acars/acars_msg.c) are refused in every mode, the
     * digital modulator's too: the receive-only page could not transmit
     * there even if something keyed */
    CHECK_EQ(tx_guard_band_of(MHZ(108.0), MHZ(137.0)), -1);
    for (uint32_t hz = MHZ(108.0); hz <= MHZ(137.0); hz += MHZ(0.5))
        CHECK_EQ(tx_guard_band_of(hz, hz), -1);
    {
        static const uint32_t acars[] = { 131550000, 131725000, 130025000, 129125000, 130450000, 131125000 };

        for (unsigned i = 0; i < sizeof acars / sizeof acars[0]; i++)
            for (int mode = 0; mode < RADIO_MODES; mode++)
                for (int digital = 0; digital < 2; digital++)
                    CHECK(tx_guard_freq(acars[i], mode, digital) != TXG_OK);
    }
    CHECK_EQ(tx_guard_freq(MHZ(156.8), RADIO_FM, 0), TXG_OUT_OF_BAND);     /* marine 16 */
    CHECK_EQ(tx_guard_freq(MHZ(406.025), RADIO_FM, 0), TXG_OUT_OF_BAND);   /* EPIRB */
    CHECK_EQ(tx_guard_freq(MHZ(1.0), RADIO_AM, 0), TXG_OUT_OF_BAND);       /* AM broadcast */
    CHECK_EQ(tx_guard_freq(MHZ(151.0), RADIO_FM, 0), TXG_OUT_OF_BAND);
    CHECK_EQ(tx_guard_freq(MHZ(162.55), RADIO_FM, 0), TXG_OUT_OF_BAND);
    CHECK_EQ(tx_guard_freq(4630000, RADIO_USB, 0), TXG_OUT_OF_BAND);       /* Alaska emergency */
    CHECK_EQ(tx_guard_freq(MHZ(11.175), RADIO_USB, 0), TXG_OUT_OF_BAND);
    CHECK_EQ(tx_guard_freq(MHZ(27.185), RADIO_AM, 0), TXG_OUT_OF_BAND);    /* CB 19 */
    CHECK_EQ(tx_guard_freq(MHZ(70.200), RADIO_FM, 0), TXG_OUT_OF_BAND);    /* 4 m: not US */
    CHECK_EQ(tx_guard_freq(MHZ(223.5), RADIO_FM, 0), TXG_OUT_OF_BAND);     /* 1.25 m: not this radio */
    /* 60 m: refused, every channel (97.303(h)) and the segment */
    CHECK_EQ(tx_guard_freq(5330500, RADIO_USB, 0), TXG_OUT_OF_BAND);
    CHECK_EQ(tx_guard_freq(5346500, RADIO_USB, 0), TXG_OUT_OF_BAND);
    CHECK_EQ(tx_guard_freq(5357000, RADIO_USB, 0), TXG_OUT_OF_BAND);
    CHECK_EQ(tx_guard_freq(5371500, RADIO_CW, 0), TXG_OUT_OF_BAND);
    CHECK_EQ(tx_guard_freq(5403500, RADIO_USB, 0), TXG_OUT_OF_BAND);
    CHECK_EQ(tx_guard_freq(5360000, RADIO_USB, 0), TXG_OUT_OF_BAND);
    /* 420-430 MHz: north of Line A not allowed; left out by default */
    CHECK(!TX_GUARD_70CM_FROM_420);
    CHECK_EQ(tx_guard_freq(MHZ(425.0), RADIO_FM, 0), TXG_OUT_OF_BAND);
    /* the receive coverage the PA has bias on: 108-200 and 400-470 MHz,
     * every 5 kHz in FM; only 144-148 (with FM's width) and 430-450 pass */
    {
        int bad = 0, good = 0;

        for (uint32_t hz = 108000000; hz <= 200000000; hz += 5000) {
            int in = hz >= 144008000 && hz <= 147992000;

            if (ok(hz, RADIO_FM) != in)
                bad++;
            good += in;
        }
        for (uint32_t hz = 400000000; hz <= 470000000; hz += 5000) {
            int in = hz >= 430008000 && hz <= 449992000;

            if (ok(hz, RADIO_FM) != in)
                bad++;
            good += in;
        }
        CHECK_EQ(bad, 0);
        CHECK(good > 4000);
    }
    /* all of HF coverage, every 1 kHz in CW: inside the HF allocations only */
    {
        int bad = 0;

        for (uint32_t hz = 30000; hz <= 30000000; hz += 1000) {
            int in = 0;

            for (int i = 0; i < 9; i++)
                if (hz >= law[i].lo + 1000 && hz <= law[i].hi - 1000)
                    in = 1;
            if (ok(hz, RADIO_CW) != in)
                bad++;
        }
        CHECK_EQ(bad, 0);
    }
    /* no wrap at the ends of 32 bits */
    CHECK_EQ(tx_guard_freq(0, RADIO_FM, 0), TXG_OUT_OF_BAND);
    CHECK_EQ(tx_guard_freq(500, RADIO_LSB, 0), TXG_OUT_OF_BAND);
    CHECK_EQ(tx_guard_freq(0xFFFFFFFFu, RADIO_FM, 0), TXG_OUT_OF_BAND);
    CHECK_EQ(tx_guard_band_of(5, 4), -1);
}

static void keying(void)
{
    char t[64];

    tx_guard_init();
    tx_guard_set_ptt_lock(0);
    CHECK(!tx_guard_note(t, sizeof t));
    CHECK_EQ(tx_guard_may_key(TXG_SRC_MIC, MHZ(146.52), RADIO_FM, 0), TXG_OK);
    CHECK(!tx_guard_note(t, sizeof t));                 /* nothing to say */
    CHECK_EQ(tx_guard_may_key(TXG_SRC_MIC, MHZ(151.0), RADIO_FM, 0), TXG_OUT_OF_BAND);
    CHECK(tx_guard_note(t, sizeof t));
    CHECK_STR(t, "TX refused:\noutside the amateur band");
    CHECK(!tx_guard_note(t, sizeof t));                 /* once */
    CHECK_EQ(tx_guard_may_key(TXG_SRC_BT, MHZ(156.8), RADIO_FM, 0), TXG_OUT_OF_BAND);
    CHECK_EQ(tx_guard_may_key(TXG_SRC_ASKED, MHZ(121.5), RADIO_AM, 0), TXG_OUT_OF_BAND);
    CHECK_EQ(tx_guard_may_key(TXG_SRC_ASKED, MHZ(146.52), RADIO_WFM, 0), TXG_NO_MODE);
    CHECK(tx_guard_note(t, sizeof t));
    CHECK_STR(t, "TX refused:\nno transmit in this mode");
    CHECK_EQ(tx_guard_feature("AUTO TUNE"), TXG_LOCKED);
    CHECK(tx_guard_note(t, sizeof t));
    CHECK_STR(t, "AUTO TUNE:\nlocked until bench-checked");
    CHECK_STR(tx_guard_why_text(-1), "?");
    CHECK_STR(tx_guard_why_text(TXG_WHY_N), "?");
}

/* made-up drive tables (MIN 1 5 10 25 50 100 TUNE), not any radio's */
static const uint8_t table_a[8] = { 0x20, 0x20, 0x34, 0x48, 0x68, 0x90, 0xC4, 0xC4 };
static const uint8_t table_b[8] = { 0x10, 0x18, 0x30, 0x40, 0x70, 0xA0, 0xE0, 0xF0 };
static const uint8_t table_odd[8] = { 0x10, 0x60, 0x30, 0x40, 0x50, 0x60, 0x70, 0x70 };   /* not rising */

static void power(void)
{
    const uint8_t *tables[] = { table_a, table_b, table_odd };

    tx_guard_init();
    /* the release build's cap: the 100 % point (Bruce, 2026-12-24: full
       power for v0.6.0; it was the 10 % point). The clamp below is checked
       at the operator's 10 % (the old cap's point) and 1 %, and at 100 % */
    CHECK_EQ(TX_GUARD_POWER_MAX_PCT, 100);
    CHECK_EQ(tx_guard_power(-5), 0);
    CHECK_EQ(tx_guard_power(5), 5);
    CHECK_EQ(tx_guard_power(100), TX_GUARD_POWER_MAX_PCT);
    CHECK_EQ(tx_guard_power(300), TX_GUARD_POWER_MAX_PCT);
    CHECK_EQ(tx_guard_set_max_power(10), 0);
    CHECK_EQ(tx_guard_ceiling(), 10);
    CHECK_EQ(tx_guard_power(5), 5);
    CHECK_EQ(tx_guard_power(100), 10);

    /* the table's own points, and straight lines between them */
    CHECK_EQ(tx_guard_drive_of(table_a, 0), 0x20);
    CHECK_EQ(tx_guard_drive_of(table_a, 10), 0x48);
    CHECK_EQ(tx_guard_drive_of(table_a, 100), 0xC4);
    CHECK_EQ(tx_guard_drive_of(table_a, 75), (0x90 + 0xC4) / 2);
    CHECK_EQ(tx_guard_drive_of(0, 50), 0);

    for (int k = 0; k < 9; k++) {
        static const int at[3] = { 10, 1, 100 };
        const uint8_t *t = tables[k % 3];
        int c = at[k / 3];
        uint8_t cap;
        int over = 0;

        CHECK_EQ(tx_guard_set_max_power(c), 0);
        CHECK_EQ(tx_guard_ceiling(), c);
        cap = tx_guard_drive_of(t, c);
        if (c < 100)
            CHECK(cap < t[6] || t == table_odd);
        else
            CHECK_EQ(cap, t[6]);
        /* every RF POWER, every drive by hand: never above the ceiling */
        for (int pct = -10; pct <= 110; pct++)
            if (tx_guard_drive_target(t, pct, -1) > cap)
                over++;
        for (int hand = 0; hand <= 0x1FF; hand++)
            if (tx_guard_drive_target(t, 50, hand) > cap)
                over++;
        CHECK_EQ(over, 0);
        CHECK_EQ(tx_guard_drive_target(t, 100, -1), cap);
        CHECK_EQ(tx_guard_drive_target(t, 0, -1), t[0] < cap ? t[0] : cap);
        CHECK_EQ(tx_guard_drive_target(t, 50, 0xFF), cap);
        CHECK_EQ(tx_guard_drive_target(t, 50, 0x05), 0x05);       /* lower by hand: as asked */
    }
    /* in table_odd the 1 % point is above the 10 % one: still held there */
    CHECK_EQ(tx_guard_set_max_power(10), 0);
    CHECK_EQ(tx_guard_drive_target(table_odd, 1, -1), 0x40);
    CHECK_EQ(tx_guard_drive_target(0, 100, 0xFF), 0);             /* no table, no drive */

    /* the ramp: TX_GUARD_SLEW_UP steps a call up, at once down, never past
       the target. One step a call took 1.5 to 1.8 s to full power at every
       key-up (the bench, 2026-12-25) */
    {
        uint8_t d = table_a[0], to = tx_guard_drive_target(table_a, 100, -1);
        int calls = 0, past = 0;

        while (d != to && calls < 1000) {
            uint8_t n = tx_guard_slew(d, to);

            if (n > to || n <= d || (n != d + TX_GUARD_SLEW_UP && n != to))
                past++;
            d = n;
            calls++;
        }
        CHECK_EQ(past, 0);
        CHECK_EQ(calls, (to - table_a[0] + TX_GUARD_SLEW_UP - 1) / TX_GUARD_SLEW_UP);
        /* the most there can be, 0 to FF at a poll of 10 ms: about half a second */
        for (d = 0, calls = 0; d != 0xFF && calls < 1000; calls++)
            d = tx_guard_slew(d, 0xFF);
        CHECK(calls <= 52);
        /* every pair: never past the target, never a wrap, down at once */
        for (int a = 0; a < 256; a++)
            for (int b = 0; b < 256; b++) {
                int n = tx_guard_slew((uint8_t)a, (uint8_t)b), s = tx_guard_climb((uint8_t)a, (uint8_t)b, 1);

                if (b <= a ? n != b || s != b : n <= a || n > b || n - a > TX_GUARD_SLEW_UP || s != a + 1)
                    past++;
            }
        CHECK_EQ(past, 0);                  /* and one step a call when slow */
        CHECK_EQ(tx_guard_slew(to, table_a[0]), table_a[0]);
        CHECK_EQ(tx_guard_slew(0xFF, 0xFF), 0xFF);
        CHECK_EQ(tx_guard_slew(0, 0), 0);
    }

    /* the PA's protection (tx_guard_protect; radio.c tx_protect) */
    {
        struct tx_guard_protect p = { 0, 0 };
        const int on = TX_GUARD_FORL_MIN + 1;
        uint8_t d = 0x20;
        int n;

        /* a good antenna: TX_GUARD_SLEW_UP steps with RF, to the target and no further */
        CHECK_EQ(tx_guard_protect(&p, d, 0xC8, 0, 0, 1000, on), d + TX_GUARD_SLEW_UP);
        CHECK_EQ(p.why, TXG_PROTECT_OK);
        CHECK_EQ(tx_guard_protect(&p, 0xC7, 0xC8, 0, 0, 1000, on), 0xC8);
        CHECK_EQ(tx_guard_protect(&p, 0xC8, 0xC8, 0, 0, 1000, on), 0xC8);
        CHECK_EQ(p.lowered, 0);
        /* no RF yet (SSB before the first word): one step, so a word 0.3 s
           after the PTT does not meet the full drive */
        for (n = 0; n < 30; n++)
            d = tx_guard_protect(&p, d, 0xC8, 0, 0, 400, TX_GUARD_FORL_MIN);
        CHECK_EQ(d, 0x20 + 30);
        CHECK_EQ(tx_guard_protect(&p, d, 0xC8, 0, 0, 1000, on), d + TX_GUARD_SLEW_UP);   /* RF: quick again */
        /* between the limits it stays; over the first an eighth down, over the second halved */
        CHECK_EQ(tx_guard_protect(&p, 0x80, 0xC8, 500, TXG_PROTECT_BACK_MW, 1000, on), 0x80);
        CHECK_EQ(tx_guard_protect(&p, 0x80, 0xC8, 500, TXG_PROTECT_REFL_MW, 1000, on), 0x80);
        CHECK_EQ(p.lowered, 0);
        CHECK_EQ(tx_guard_protect(&p, 0x80, 0xC8, 500, TXG_PROTECT_REFL_MW + 1, 1000, on), 0x70);
        CHECK_EQ(p.why, TXG_PROTECT_SWR);
        CHECK_EQ(p.lowered, 1);
        CHECK_EQ(tx_guard_protect(&p, 0x80, 0xC8, 900, TXG_PROTECT_HARD_MW + 1, 1000, on), 0x40);
        /* cut back once: one step a poll for the rest of the transmission */
        CHECK_EQ(tx_guard_protect(&p, 0x40, 0xC8, 0, 0, 1000, on), 0x41);
        /* the next key-up is quick again */
        memset(&p, 0, sizeof p);
        CHECK_EQ(tx_guard_protect(&p, 0x40, 0xC8, 0, 0, 1000, on), 0x40 + TX_GUARD_SLEW_UP);
        /* the current: the same way down, with or without an SWR calibration */
        CHECK_EQ(tx_guard_protect(&p, 0x80, 0xC8, -1, -1, TXG_PROTECT_FOLD_MA, on), 0x70);
        CHECK_EQ(p.why, TXG_PROTECT_CURRENT);
        CHECK_EQ(p.lowered, 1);
        CHECK_EQ(tx_guard_protect(&p, 1, 0xC8, -1, -1, TXG_PROTECT_FOLD_MA, on), 0);
        CHECK_EQ(tx_guard_protect(&p, 0, 0xC8, -1, -1, TXG_PROTECT_FOLD_MA, on), 0);     /* no wrap */
        /* no Po table: by |G| */
        memset(&p, 0, sizeof p);
        CHECK_EQ(tx_guard_protect(&p, 0x80, 0xC8, TXG_PROTECT_FOLD_G, -1, 1000, on), 0x70);
        CHECK_EQ(tx_guard_protect(&p, 0x80, 0xC8, TXG_PROTECT_BACK_G, -1, 1000, on), 0x80);
        /* a lower target (RF POWER, or the SWR fold to MIN) is taken at once, and remembered */
        memset(&p, 0, sizeof p);
        CHECK_EQ(tx_guard_protect(&p, 0x80, 0x20, 0, 0, 1000, on), 0x20);
        CHECK_EQ(tx_guard_protect(&p, 0x20, 0x80, 0, 0, 1000, on), 0x21);
    }

    /* REFL at the end of its 10 bits (70 cm at full power into an open: it
       would read 1023 and work out as SWR 2.3): over 5:1, and off */
    CHECK_EQ(tx_guard_gamma_refl(403, 1023), 1023);
    CHECK_EQ(tx_guard_gamma_refl(0, TX_GUARD_REFL_FULL), 1023);
    CHECK(tx_guard_gamma_refl(403, 1023) > tx_guard_gamma_of(TX_GUARD_TRIP_SWR10));
    /* under it, as measured: 2:1 at 10 W reads 925 there, 11 W 970 */
    CHECK_EQ(tx_guard_gamma_refl(341, 925), 341);
    CHECK_EQ(tx_guard_gamma_refl(341, 970), 341);
    CHECK_EQ(tx_guard_gamma_refl(0, 0), 0);
    CHECK_EQ(tx_guard_gamma_refl(403, TX_GUARD_REFL_FULL - 1), 403);
    /* no calibration stays none (tx_guard_swr holds the power at MIN) */
    CHECK_EQ(tx_guard_gamma_refl(-1, 1023), -1);

    /* the bias: the radio's own; by hand held near it; none where none */
    CHECK_EQ(tx_guard_bias(0xB0, -1), 0xB0);
    CHECK_EQ(tx_guard_bias(0xB0, 0x20), 0x20);
    CHECK_EQ(tx_guard_bias(0xB0, 0xFF), 0xB0 + TX_GUARD_BIAS_MARGIN);
    CHECK_EQ(tx_guard_bias(0xB0, 0xB0 + TX_GUARD_BIAS_MARGIN), 0xB0 + TX_GUARD_BIAS_MARGIN);
    CHECK_EQ(tx_guard_bias(0xF8, 0xFF), 0xFF);
    CHECK_EQ(tx_guard_bias(0, 0xC0), 0);
    CHECK_EQ(tx_guard_bias(0, -1), 0);

    /* expert mode: off at the start, on only from the local console */
    CHECK(!tx_guard_expert());
    CHECK_EQ(tx_guard_set_expert(1, 0), -1);
    CHECK(!tx_guard_expert());
    CHECK_EQ(tx_guard_set_expert(1, 1), 0);
    CHECK(tx_guard_expert());
    CHECK_EQ(tx_guard_set_expert(0, 0), 0);                     /* off from anywhere */
    CHECK(!tx_guard_expert());
    tx_guard_set_expert(1, 1);
    tx_guard_init();
    CHECK(!tx_guard_expert());
}

/* |G| x 1023 for an SWR, worked here from (s - 1) / (s + 1) */
#define G(s10) (1023 * ((s10) - 10) / ((s10) + 10))
#define FORL 200                        /* a fair reading, well over the floor */

/* @n passes of @g at @forl: how many of each event */
static void passes(int g, int forl, int n, int *fold, int *trip)
{
    for (int i = 0; i < n; i++) {
        int a = tx_guard_swr(g, forl);

        *fold += a == TXG_SWR_FOLD;
        *trip += a == TXG_SWR_TRIP;
    }
}

static void swr(void)
{
    int fold = 0, trip = 0;
    char t[64];

    tx_guard_init();
    tx_guard_set_ptt_lock(0);
    /* the thresholds against SWR worked out independently: 3:1 is |G| 1/2,
     * 5:1 is 2/3 */
    CHECK_EQ(tx_guard_gamma_of(TX_GUARD_FOLD_SWR10), 1023 / 2);
    CHECK_EQ(tx_guard_gamma_of(TX_GUARD_TRIP_SWR10), 1023 * 2 / 3);
    CHECK_EQ(tx_guard_gamma_of(10), 0);
    CHECK_EQ(tx_guard_gamma_of(5), 0);

    /* not keyed: nothing counts */
    passes(1023, FORL, 10, &fold, &trip);
    CHECK_EQ(fold + trip, 0);
    CHECK_EQ(tx_guard_latched(), TXG_OK);

    /* a matched load, and 2:1: nothing, for a long time */
    tx_guard_keyed(1);
    passes(0, FORL, 500, &fold, &trip);
    passes(G(20), FORL, 500, &fold, &trip);
    passes(G(29), FORL, 500, &fold, &trip);
    CHECK_EQ(fold + trip, 0);
    CHECK(!tx_guard_folded());

    /* 3:1 spikes shorter than the fold time, between good readings: nothing */
    for (int i = 0; i < 50; i++) {
        passes(G(35), FORL, TX_GUARD_FOLD_PASSES - 1, &fold, &trip);
        passes(G(15), FORL, 1, &fold, &trip);
    }
    /* 5:1 spikes, one pass each: nothing either */
    for (int i = 0; i < 50; i++) {
        passes(G(80), FORL, TX_GUARD_TRIP_PASSES - 1, &fold, &trip);
        passes(G(12), FORL, 1, &fold, &trip);
    }
    CHECK_EQ(fold + trip, 0);
    CHECK(!tx_guard_folded());

    /* sustained 4:1: folds back once, after exactly the fold passes, and
     * stays folded (drive at MIN) when it comes good again */
    passes(G(40), FORL, TX_GUARD_FOLD_PASSES - 1, &fold, &trip);
    CHECK_EQ(fold, 0);
    passes(G(40), FORL, 1, &fold, &trip);
    CHECK_EQ(fold, 1);
    CHECK(tx_guard_folded());
    CHECK(tx_guard_note(t, sizeof t));
    CHECK_STR(t, "TX power folded back:\nSWR above 3:1");
    CHECK_EQ(tx_guard_drive_target(table_a, 100, -1), table_a[0]);
    CHECK_EQ(tx_guard_drive_target(table_a, 100, 0xFF), table_a[0]);
    passes(G(40), FORL, 200, &fold, &trip);
    passes(G(11), FORL, 200, &fold, &trip);
    CHECK_EQ(fold, 1);
    CHECK_EQ(trip, 0);
    CHECK(tx_guard_folded());
    CHECK_EQ(tx_guard_latched(), TXG_OK);       /* folding is no latch */
    tx_guard_keyed(0);

    /* the next transmission starts with full drive again */
    tx_guard_keyed(1);
    CHECK(!tx_guard_folded());
    CHECK(tx_guard_drive_target(table_a, 100, -1) > table_a[0]);

    /* an open (|G| full): off after the trip passes, latched */
    fold = trip = 0;
    passes(1023, FORL, TX_GUARD_TRIP_PASSES - 1, &fold, &trip);
    CHECK_EQ(trip, 0);
    passes(1023, FORL, 1, &fold, &trip);
    CHECK_EQ(trip, 1);
    CHECK(tx_guard_folded());
    CHECK_EQ(tx_guard_latched(), TXG_HIGH_SWR);
    CHECK(tx_guard_note(t, sizeof t));
    CHECK_STR(t, "TX off:\nhigh SWR (latched)");
    passes(1023, FORL, 20, &fold, &trip);
    CHECK_EQ(trip, 1);                          /* once */

    /* latched: no keying, from any source, anywhere */
    CHECK_EQ(tx_guard_clear(), -1);             /* still keyed */
    tx_guard_keyed(0);
    tx_guard_ptt(1);
    CHECK_EQ(tx_guard_may_key(TXG_SRC_MIC, MHZ(146.52), RADIO_FM, 0), TXG_HIGH_SWR);
    CHECK_EQ(tx_guard_may_key(TXG_SRC_ASKED, MHZ(146.52), RADIO_FM, 0), TXG_HIGH_SWR);
    CHECK(tx_guard_note(t, sizeof t));
    CHECK_STR(t, "TX refused:\nhigh SWR (latched)");
    CHECK_EQ(tx_guard_clear(), -1);             /* the PTT still held */
    CHECK_EQ(tx_guard_latched(), TXG_HIGH_SWR);
    tx_guard_ptt(0);
    CHECK_EQ(tx_guard_latched(), TXG_HIGH_SWR); /* letting go alone does not clear it */
    CHECK_EQ(tx_guard_may_key(TXG_SRC_MIC, MHZ(146.52), RADIO_FM, 0), TXG_HIGH_SWR);
    CHECK_EQ(tx_guard_clear(), 0);
    CHECK_EQ(tx_guard_latched(), TXG_OK);
    CHECK_EQ(tx_guard_may_key(TXG_SRC_MIC, MHZ(146.52), RADIO_FM, 0), TXG_OK);

    /* a 5:1 reading at or under the FORL floor never counts */
    tx_guard_keyed(1);
    fold = trip = 0;
    passes(1023, TX_GUARD_FORL_MIN, 100, &fold, &trip);
    passes(1023, 0, 100, &fold, &trip);
    CHECK_EQ(fold + trip, 0);
    /* ... and breaks a run: high, floor, high is not two in a row */
    for (int i = 0; i < 50; i++) {
        passes(1023, FORL, TX_GUARD_TRIP_PASSES - 1, &fold, &trip);
        passes(1023, TX_GUARD_FORL_MIN, 1, &fold, &trip);
    }
    CHECK_EQ(fold + trip, 0);
    /* recovery inside the run: 4:1, 4:1, good, 4:1, 4:1, good ... never folds */
    for (int i = 0; i < 50; i++) {
        passes(G(40), FORL, TX_GUARD_FOLD_PASSES - 1, &fold, &trip);
        passes(0, FORL, 1, &fold, &trip);
    }
    CHECK_EQ(fold + trip, 0);
    tx_guard_keyed(0);

    /* no SWR calibration on the band: MIN from the first pass, no latch */
    tx_guard_keyed(1);
    fold = trip = 0;
    passes(-1, FORL, 1, &fold, &trip);
    CHECK_EQ(fold, 1);
    CHECK(tx_guard_folded());
    passes(-1, FORL, 100, &fold, &trip);
    CHECK_EQ(fold, 1);
    CHECK_EQ(trip, 0);
    CHECK_EQ(tx_guard_latched(), TXG_OK);
    CHECK(tx_guard_note(t, sizeof t));
    CHECK_STR(t, "TX power held at MIN:\nno SWR calibration");
    tx_guard_keyed(0);
}

static void heartbeat(void)
{
    char t[64];
    int fired = 0;

    tx_guard_init();
    tx_guard_set_ptt_lock(0);
    /* receiving: no beats for ever is fine */
    for (int i = 0; i < 1000; i++)
        fired += tx_guard_watch();
    CHECK_EQ(fired, 0);

    /* keyed and beating every poll (10 ms; the watch every 100 ms) */
    tx_guard_keyed(1);
    for (int i = 0; i < 1000; i++) {
        tx_guard_beat();
        if (i % 10 == 9)
            fired += tx_guard_watch();
    }
    CHECK_EQ(fired, 0);
    /* a slow beat, one every other watch: still alive */
    CHECK(TX_GUARD_WATCH_TICKS > 2);
    for (int i = 0; i < 100; i++) {
        tx_guard_beat();
        fired += tx_guard_watch();
        fired += tx_guard_watch();
    }
    CHECK_EQ(fired, 0);

    /* the beat stops: the next watch still sees the last beat; then off on
     * exactly the WATCH_TICKS-th watch with nothing new, once */
    tx_guard_beat();
    fired += tx_guard_watch();
    for (int i = 0; i < TX_GUARD_WATCH_TICKS - 1; i++)
        fired += tx_guard_watch();
    CHECK_EQ(fired, 0);
    CHECK_EQ(tx_guard_latched(), TXG_OK);
    fired += tx_guard_watch();
    CHECK_EQ(fired, 1);
    CHECK_EQ(tx_guard_latched(), TXG_FAULT);
    for (int i = 0; i < 20; i++)
        fired += tx_guard_watch();
    CHECK_EQ(fired, 1);
    CHECK(tx_guard_note(t, sizeof t));
    CHECK_STR(t, "TX off:\ntransmit fault (latched)");

    /* latched: nothing keys until cleared, with the transmitter off */
    CHECK_EQ(tx_guard_clear(), -1);
    tx_guard_keyed(0);
    CHECK_EQ(tx_guard_may_key(TXG_SRC_ASKED, MHZ(146.52), RADIO_FM, 0), TXG_FAULT);
    CHECK_EQ(tx_guard_may_key(TXG_SRC_MIC, MHZ(146.52), RADIO_FM, 0), TXG_FAULT);
    CHECK_EQ(tx_guard_clear(), 0);
    CHECK_EQ(tx_guard_may_key(TXG_SRC_ASKED, MHZ(146.52), RADIO_FM, 0), TXG_OK);

    /* key-up counts as a beat: a watch right after keying does not fire
     * on the beats it has not seen yet */
    for (int i = 0; i < 5; i++)
        tx_guard_watch();                   /* receiving: the watch idles */
    tx_guard_keyed(1);
    fired = 0;
    for (int i = 0; i < TX_GUARD_WATCH_TICKS - 1; i++)
        fired += tx_guard_watch();
    CHECK_EQ(fired, 0);
    tx_guard_keyed(0);
}

static void lock_test(void)
{
    char t[64];

    tx_guard_init();
    /* Bruce 2026-12-19: PTT Lock OFF by default; Transmit OFF remains the master switch */
    CHECK(!tx_guard_ptt_lock());                /* off at power-on */
    {
        int was = tx_guard_enabled();

        tx_guard_set_enabled(0);                /* Transmit OFF: the mic and BT PTT still key nothing */
        CHECK_EQ(tx_guard_may_key(TXG_SRC_MIC, MHZ(146.52), RADIO_FM, 0), TXG_TX_OFF);
        CHECK_EQ(tx_guard_may_key(TXG_SRC_BT, MHZ(146.52), RADIO_FM, 0), TXG_TX_OFF);
        tx_guard_set_enabled(1);
        CHECK_EQ(tx_guard_may_key(TXG_SRC_MIC, MHZ(146.52), RADIO_FM, 0), TXG_OK);
        tx_guard_set_enabled(was);
    }
    /* set ON, it still refuses the PTTs */
    tx_guard_set_ptt_lock(1);
    CHECK_EQ(tx_guard_may_key(TXG_SRC_MIC, MHZ(146.52), RADIO_FM, 0), TXG_PTT_LOCK);
    CHECK(tx_guard_note(t, sizeof t));
    CHECK_STR(t, "TX refused:\nPTT Lock is on");
    CHECK_EQ(tx_guard_may_key(TXG_SRC_BT, MHZ(146.52), RADIO_FM, 0), TXG_PTT_LOCK);
    /* not a PTT: the band plan alone */
    CHECK_EQ(tx_guard_may_key(TXG_SRC_ASKED, MHZ(146.52), RADIO_FM, 0), TXG_OK);
    CHECK_EQ(tx_guard_may_key(TXG_SRC_ASKED, MHZ(151.0), RADIO_FM, 0), TXG_OUT_OF_BAND);
    tx_guard_set_ptt_lock(0);
    CHECK_EQ(tx_guard_may_key(TXG_SRC_MIC, MHZ(146.52), RADIO_FM, 0), TXG_OK);
    CHECK_EQ(tx_guard_may_key(TXG_SRC_BT, MHZ(146.52), RADIO_FM, 0), TXG_OK);
    CHECK_EQ(tx_guard_may_key(TXG_SRC_MIC, MHZ(151.0), RADIO_FM, 0), TXG_OUT_OF_BAND);
    tx_guard_set_ptt_lock(1);
    tx_guard_init();                            /* the next power-on: off again */
    CHECK(!tx_guard_ptt_lock());                /* Bruce 2026-12-19: PTT Lock OFF by default */
}

/* @ms in polls of 10 ms; the first poll that answered TXG_TIME_OUT, in ms
 * (0: none) */
static uint32_t run_for(uint32_t ms)
{
    uint32_t at = 0;

    for (uint32_t t = 10; t <= ms; t += 10)
        if (tx_guard_elapse(10) == TXG_TIME_OUT && !at)
            at = t;
    return at;
}

static void time_out(void)
{
    char t[64];

    tx_guard_init();
    tx_guard_set_ptt_lock(0);
    CHECK_EQ(tx_guard_tot_min(), 3);            /* stock's default */
    tx_guard_set_tot(0);
    CHECK_EQ(tx_guard_tot_min(), 3);
    tx_guard_set_tot(45);
    CHECK_EQ(tx_guard_tot_min(), 30);
    tx_guard_set_tot(-2);
    CHECK_EQ(tx_guard_tot_min(), 3);

    /* not keyed: time does not count */
    CHECK_EQ(run_for(10 * 60000), 0);

    /* each length: off at exactly its minutes, not before */
    for (int m = 1; m <= 30; m += m < 5 ? 1 : 5) {
        tx_guard_set_tot(m);
        tx_guard_ptt(1);
        tx_guard_keyed(1);
        CHECK_EQ(run_for((uint32_t)m * 60000 + 5000), (uint32_t)m * 60000);
        CHECK_EQ(tx_guard_latched(), TXG_TIME_OUT);
        tx_guard_keyed(0);
        /* still held: no keying, from the PTT or anything else */
        tx_guard_ptt(1);
        CHECK_EQ(tx_guard_may_key(TXG_SRC_MIC, MHZ(146.52), RADIO_FM, 0), TXG_TIME_OUT);
        CHECK_EQ(tx_guard_may_key(TXG_SRC_ASKED, MHZ(146.52), RADIO_FM, 0), TXG_TIME_OUT);
        /* let go: free again, with no key or console needed */
        tx_guard_ptt(0);
        CHECK_EQ(tx_guard_latched(), TXG_OK);
        CHECK_EQ(tx_guard_may_key(TXG_SRC_MIC, MHZ(146.52), RADIO_FM, 0), TXG_OK);
    }
    CHECK(tx_guard_note(t, sizeof t));
    CHECK_STR(t, "TX refused:\ntime-out timer");

    /* the count starts again at each key-up: short ones never add up */
    tx_guard_set_tot(1);
    for (int i = 0; i < 10; i++) {
        tx_guard_keyed(1);
        CHECK_EQ(run_for(50000), 0);
        tx_guard_keyed(0);
    }
    CHECK_EQ(tx_guard_latched(), TXG_OK);
    /* a letting-go while still keyed (the tail) does not clear it early */
    tx_guard_keyed(1);
    tx_guard_ptt(1);
    CHECK_EQ(run_for(61000), 60000);
    tx_guard_ptt(0);
    CHECK_EQ(tx_guard_latched(), TXG_TIME_OUT);
    tx_guard_keyed(0);
    tx_guard_ptt(0);
    CHECK_EQ(tx_guard_latched(), TXG_OK);
    /* big steps: no wrap */
    tx_guard_set_tot(30);
    tx_guard_keyed(1);
    CHECK_EQ(tx_guard_elapse(0xFFFFFFF0u), TXG_TIME_OUT);
    CHECK_EQ(tx_guard_elapse(0x100), TXG_TIME_OUT);
    tx_guard_keyed(0);
    tx_guard_ptt(0);
    tx_guard_init();
    CHECK_EQ(tx_guard_tot_min(), 3);
}

static void temperature(void)
{
    char t[64];

    tx_guard_init();
    tx_guard_set_ptt_lock(0);
    /* warming up from cold: level by level, power-down at 531, off at 598 */
    for (int c = 100; c < TX_GUARD_TEMP_DOWN; c++)
        tx_guard_temp(c);
    CHECK(!tx_guard_hot());
    CHECK_EQ(tx_guard_drive_target(table_a, 100, -1), tx_guard_drive_of(table_a, TX_GUARD_POWER_MAX_PCT));
    CHECK_EQ(tx_guard_temp(TX_GUARD_TEMP_DOWN), 2);
    CHECK(!tx_guard_hot());
    CHECK_EQ(tx_guard_drive_target(table_a, 100, -1), table_a[0]);
    CHECK_EQ(tx_guard_may_key(TXG_SRC_MIC, MHZ(146.52), RADIO_FM, 0), TXG_OK);
    CHECK_EQ(tx_guard_temp(TX_GUARD_TEMP_STOP - 1), 2);
    CHECK(!tx_guard_hot());
    CHECK_EQ(tx_guard_temp(TX_GUARD_TEMP_STOP), 3);
    CHECK(tx_guard_hot());
    CHECK_EQ(tx_guard_may_key(TXG_SRC_MIC, MHZ(146.52), RADIO_FM, 0), TXG_HOT);
    CHECK_EQ(tx_guard_may_key(TXG_SRC_ASKED, MHZ(146.52), RADIO_FM, 0), TXG_HOT);
    CHECK(tx_guard_note(t, sizeof t));
    CHECK_STR(t, "TX refused:\nPA temperature");
    /* cooling: still inhibited down to 371, clear below it */
    for (int c = TX_GUARD_TEMP_STOP; c >= TX_GUARD_TEMP_CLEAR; c--)
        tx_guard_temp(c);
    CHECK(tx_guard_hot());
    CHECK_EQ(tx_guard_drive_target(table_a, 100, -1), table_a[0]);
    CHECK_EQ(tx_guard_temp(TX_GUARD_TEMP_CLEAR - 1), 0);
    CHECK(!tx_guard_hot());
    CHECK_EQ(tx_guard_may_key(TXG_SRC_MIC, MHZ(146.52), RADIO_FM, 0), TXG_OK);
    CHECK(tx_guard_drive_target(table_a, 100, -1) > table_a[0]);
    /* power-down alone: kept through level 1, gone below it */
    tx_guard_temp(550);
    tx_guard_temp(400);
    CHECK_EQ(tx_guard_drive_target(table_a, 100, -1), table_a[0]);
    tx_guard_temp(300);
    CHECK(tx_guard_drive_target(table_a, 100, -1) > table_a[0]);
    /* the clear button does not clear heat */
    tx_guard_temp(700);
    CHECK_EQ(tx_guard_clear(), 0);
    CHECK(tx_guard_hot());
    tx_guard_temp(300);
    /* the sensor open or shorted: inhibited until it reads again */
    CHECK_EQ(tx_guard_temp(TX_GUARD_TEMP_OPEN), -1);
    CHECK(tx_guard_hot());
    CHECK_EQ(tx_guard_temp(300), 0);
    CHECK(!tx_guard_hot());
    CHECK_EQ(tx_guard_temp(TX_GUARD_TEMP_SHORT), -1);
    CHECK(tx_guard_hot());
    CHECK_EQ(tx_guard_temp(TX_GUARD_TEMP_SHORT + 1), 0);
    CHECK(!tx_guard_hot());
    CHECK_EQ(tx_guard_temp(1023), -1);
    CHECK_EQ(tx_guard_temp(0), -1);
    tx_guard_init();
    CHECK(!tx_guard_hot());
}

/* @n samples of the interrupt's check: how many trips */
static int fast(int g, int forl, int n)
{
    int trips = 0;

    for (int i = 0; i < n; i++)
        trips += tx_guard_swr_fast(g, forl);
    return trips;
}

/* The SWR trip in the watchdog's interrupt (radio.c radio_tx_swr_fast,
 * every TX_GUARD_FAST_MS): it acts on its own samples alone, so it trips
 * with the radio task starved (no beat, no tx_guard_swr pass at all) */
/* REFL at the end of its scale: longer, so a poll can halve the drive and
   the true SWR be read, but not without end */
static int fast_full(int full, int g, int n)
{
    int trips = 0;

    while (n-- > 0)
        trips += tx_guard_swr_fast_at(g, 400, full);
    return trips;
}

static void swr_fast_full(void)
{
    const int trip = tx_guard_gamma_of(TX_GUARD_TRIP_SWR10), n = TX_GUARD_FAST_SAMPLES, m = TX_GUARD_FAST_FULL;
    const int part = tx_guard_gamma_of(25);     /* a full REFL's |G| as measured: too low */

    CHECK(m > n && m * TX_GUARD_FAST_MS <= 20);
    tx_guard_init();
    tx_guard_set_ptt_lock(0);
    tx_guard_keyed(1);
    /* full, then the halved drive shows 2.5:1: no trip, and the count starts again */
    CHECK_EQ(fast_full(1, part, m - 1), 0);
    CHECK_EQ(fast_full(0, tx_guard_gamma_of(25), 1), 0);
    CHECK_EQ(fast_full(1, part, m - 1), 0);
    CHECK_EQ(tx_guard_latched(), TXG_OK);
    /* full, then the halved drive shows over 5:1: off at that sample */
    CHECK_EQ(fast_full(0, trip + 1, 1), 1);
    CHECK_EQ(tx_guard_latched(), TXG_HIGH_SWR);
    tx_guard_keyed(0);
    /* full and it stays so: off, once */
    tx_guard_init();
    tx_guard_set_ptt_lock(0);
    tx_guard_keyed(1);
    CHECK_EQ(fast_full(1, part, m - 1), 0);
    CHECK_EQ(fast_full(1, part, 50), 1);
    CHECK_EQ(tx_guard_latched(), TXG_HIGH_SWR);
    tx_guard_keyed(0);
    /* full, and over 5:1 even as measured (medium power): no longer than ever */
    tx_guard_init();
    tx_guard_set_ptt_lock(0);
    tx_guard_keyed(1);
    CHECK_EQ(fast_full(1, trip + 1, n - 1), 0);
    CHECK_EQ(fast_full(1, trip + 1, 1), 1);
    CHECK_EQ(tx_guard_latched(), TXG_HIGH_SWR);
    tx_guard_keyed(0);
}

static void swr_fast(void)
{
    char t[64];

    tx_guard_init();
    tx_guard_set_ptt_lock(0);
    /* the time it takes: 10 ms of samples over 5:1 */
    CHECK_EQ(TX_GUARD_FAST_MS * TX_GUARD_FAST_SAMPLES, 10);
    CHECK(100 % TX_GUARD_FAST_MS == 0);         /* the watchdog's 0.1 s in whole samples */

    /* not keyed: nothing, however bad */
    CHECK_EQ(fast(1023, FORL, 100), 0);
    CHECK(!tx_guard_keyed_now());
    CHECK_EQ(tx_guard_latched(), TXG_OK);

    tx_guard_keyed(1);
    CHECK(tx_guard_keyed_now());
    /* matched, 3:1, exactly 5:1: never */
    CHECK_EQ(fast(0, FORL, 1000), 0);
    CHECK_EQ(fast(G(30), FORL, 1000), 0);
    CHECK_EQ(fast(tx_guard_gamma_of(TX_GUARD_TRIP_SWR10), FORL, 1000), 0);
    /* no calibration: the task holds it at MIN; no trip from here */
    CHECK_EQ(fast(-1, FORL, 1000), 0);
    /* over 5:1 but at or under the FORL floor: too little to tell */
    CHECK_EQ(fast(1023, TX_GUARD_FORL_MIN, 1000), 0);
    /* spikes one sample short, broken by a good one or by a low FORL */
    for (int i = 0; i < 50; i++) {
        CHECK_EQ(fast(G(60), FORL, TX_GUARD_FAST_SAMPLES - 1), 0);
        CHECK_EQ(fast(G(20), FORL, 1), 0);
        CHECK_EQ(fast(G(60), FORL, TX_GUARD_FAST_SAMPLES - 1), 0);
        CHECK_EQ(fast(1023, TX_GUARD_FORL_MIN, 1), 0);
    }
    CHECK_EQ(tx_guard_latched(), TXG_OK);
    /* the radio task stops (a hung screen starves it): no beat, no
     * tx_guard_swr; the interrupt alone trips on the SAMPLES-th sample */
    CHECK_EQ(fast(G(60), FORL, TX_GUARD_FAST_SAMPLES - 1), 0);
    CHECK_EQ(fast(G(60), FORL, 1), 1);
    CHECK_EQ(tx_guard_latched(), TXG_HIGH_SWR);
    CHECK(tx_guard_folded());
    CHECK(tx_guard_note(t, sizeof t));
    CHECK_STR(t, "TX off:\nhigh SWR (latched)");
    /* once: the caller forces it off once */
    CHECK_EQ(fast(1023, FORL, 100), 0);
    /* the task's own check does not trip it again */
    CHECK_EQ(tx_guard_swr(1023, FORL) + tx_guard_swr(1023, FORL), 0);

    /* latched until the operator clears it, with the transmitter off and
     * the PTT let go; nothing keys meanwhile, whoever asks */
    CHECK_EQ(tx_guard_clear(), -1);
    tx_guard_keyed(0);
    tx_guard_ptt(1);
    CHECK_EQ(tx_guard_clear(), -1);
    tx_guard_ptt(0);
    CHECK_EQ(tx_guard_latched(), TXG_HIGH_SWR);     /* letting go alone does not clear it */
    CHECK_EQ(tx_guard_may_key(TXG_SRC_MIC, MHZ(146.52), RADIO_FM, 0), TXG_HIGH_SWR);
    CHECK_EQ(tx_guard_may_key(TXG_SRC_ASKED, MHZ(146.52), RADIO_FM, 0), TXG_HIGH_SWR);
    CHECK_EQ(tx_guard_clear(), 0);
    CHECK_EQ(tx_guard_latched(), TXG_OK);
    CHECK_EQ(tx_guard_may_key(TXG_SRC_MIC, MHZ(146.52), RADIO_FM, 0), TXG_OK);

    /* a new transmission starts its count at 0: the last one's run does
     * not carry over */
    tx_guard_keyed(1);
    CHECK_EQ(fast(G(60), FORL, TX_GUARD_FAST_SAMPLES - 1), 0);
    tx_guard_keyed(0);
    tx_guard_keyed(1);
    CHECK_EQ(fast(G(60), FORL, TX_GUARD_FAST_SAMPLES - 1), 0);
    CHECK_EQ(tx_guard_latched(), TXG_OK);
    tx_guard_keyed(0);
    tx_guard_init();
}

#define FT8_HZ MHZ(14.074)
#define FT8_OK() (tx_guard_may_key(TXG_SRC_FT8, FT8_HZ, RADIO_USB, 1) == TXG_OK)

/* No touch is ever asked for, neither after a start nor to go on (Bruce,
 * 2026-12-29): no automatic source, nor the operator's own, is refused for
 * want of one, however long; Transmit OFF still refuses them all */
static void no_touch_needed(void)
{
    for (int s = 0; s < TXG_SRC_N; s++) {
        if (s == TXG_SRC_SWEEP || s == TXG_SRC_SWEEP_ID)        /* inside a sweep only */
            continue;
#undef tx_guard_init
        tx_guard_init();                                        /* power-on: nobody touched it */
#define tx_guard_init init_transmit_on
        for (int k = 0; k < 10; k++) {                          /* the lines read open, as at any start */
            tx_guard_ptt(0);
            tx_guard_key(0);
        }
        CHECK_EQ(tx_guard_may_key(s, MHZ(145.010), RADIO_FM, 0), TXG_TX_OFF);
        tx_guard_set_ptt_lock(0);
        tx_guard_set_enabled(1);
        if (s == TXG_SRC_TUNE)                                  /* inside a tune only */
            CHECK_EQ(tx_guard_tune_begin(20), TXG_OK);
        CHECK_EQ(tx_guard_hand(), 0);
        CHECK_EQ(tx_guard_may_key(s, MHZ(145.010), RADIO_FM, 0), TXG_OK);
        for (int h = 0; h < 48; h++)
            tx_guard_clock(3600000u);
        CHECK_EQ(tx_guard_hand(), 0);
        CHECK_EQ(tx_guard_may_key(s, MHZ(145.010), RADIO_FM, 0), TXG_OK);
        tx_guard_set_enabled(0);
        CHECK_EQ(tx_guard_may_key(s, MHZ(145.010), RADIO_FM, 0), TXG_TX_OFF);
    }
    /* a day of CQ with no answer and no touch at all: FT8 in every other
     * slot, FT4 in every other cycle, never refused */
    for (int f4 = 0; f4 < 2; f4++) {
        int src = f4 ? TXG_SRC_FT4 : TXG_SRC_FT8, bad = 0;

        tx_guard_init();
        tx_guard_set_enabled(1);
        for (int i = 0; i < (f4 ? 5760 : 2880); i++) {
            bad += tx_guard_may_key(src, FT8_HZ, RADIO_USB, 1) != TXG_OK;
            tx_guard_clock(f4 ? 15000 : 30000);
        }
        CHECK_EQ(bad, 0);
        tx_guard_set_enabled(0);
        CHECK_EQ(tx_guard_may_key(src, FT8_HZ, RADIO_USB, 1), TXG_TX_OFF);
    }
    /* the kinds: the PTTs and the console are the operator's, the rest
     * automatic */
    CHECK(!TXG_SRC_AUTOMATIC(TXG_SRC_MIC));
    CHECK(!TXG_SRC_AUTOMATIC(TXG_SRC_BT));
    CHECK(!TXG_SRC_AUTOMATIC(TXG_SRC_ASKED));
    CHECK(!TXG_SRC_AUTOMATIC(TXG_SRC_KEY));     /* BK-IN, the paddle (upstream's keyer) */
    CHECK(!TXG_SRC_AUTOMATIC(TXG_SRC_VOX));     /* VOX: the operator's speech (#118) */
    CHECK_EQ(TXG_SRC_VOX + 1, TXG_SRC_AUTO);    /* the operator's all before the automatic ones */
    for (int s = TXG_SRC_AUTO; s < TXG_SRC_N; s++)
        CHECK(TXG_SRC_AUTOMATIC(s));
    CHECK(TXG_SRC_AUTOMATIC(TXG_SRC_N + 3));    /* not known: automatic */
    CHECK(TXG_SRC_AUTOMATIC(-1));
    tx_guard_init();
}

/* key up for @src (granted), and @ms of 10 ms polls: the first poll that
 * answered TXG_TIME_OUT, ms (0 none); keyed off again after */
static uint32_t key_for(int src, uint32_t ms)
{
    uint32_t at;

    tx_guard_keyed(1);
    at = run_for(ms);
    tx_guard_keyed(0);
    tx_guard_ptt(0);
    (void)src;
    return at;
}

/* The longest key-down, held in tx_guard whoever keys: the time-out
 * timer for the PTTs, a shorter limit of each automatic kind's own */
static void key_caps(void)
{
    tx_guard_init();
    tx_guard_set_ptt_lock(0);
    /* the table: the PTTs the TOT alone; the console 31 s (radio.c asks
     * 30 at most); every automatic kind its own, none over 2 minutes */
    CHECK_EQ(tx_guard_rules[TXG_SRC_MIC].key_s, 0);
    CHECK_EQ(tx_guard_rules[TXG_SRC_BT].key_s, 0);
    CHECK_EQ(tx_guard_rules[TXG_SRC_ASKED].key_s, 31);
    CHECK_EQ(tx_guard_rules[TXG_SRC_KEY].key_s, 0);     /* the paddle: the TOT alone, as the PTTs */
    for (int s = TXG_SRC_AUTO; s < TXG_SRC_N; s++) {
        CHECK(TXG_SRC_AUTOMATIC(s));
        CHECK(tx_guard_rules[s].key_s > 0);
        CHECK(tx_guard_rules[s].key_s <= 120);
    }
    CHECK(!TXG_SRC_AUTOMATIC(TXG_SRC_MIC));
    CHECK(!TXG_SRC_AUTOMATIC(TXG_SRC_BT));
    CHECK(!TXG_SRC_AUTOMATIC(TXG_SRC_ASKED));
    /* FT8's 79 symbols are 12.64 s, keyed 0.4 s in, and radio.c's 14 s with
     * an 0.8 s tail: all inside its 16 */
    CHECK_EQ(tx_guard_rules[TXG_SRC_FT8].key_s, 16);
    CHECK(14000 + 800 < tx_guard_rules[TXG_SRC_FT8].key_s * 1000);
    /* WSPR's 162 symbols are 110.6 s */
    CHECK(110600 < tx_guard_rules[TXG_SRC_WSPR].key_s * 1000);

    /* each kind cut at exactly its own limit, the TOT (3 min) far off */
    for (int s = TXG_SRC_ASKED; s < TXG_SRC_N; s++) {
        uint32_t cap = tx_guard_rules[s].key_s * 1000u;

        tx_guard_operator();
        tx_guard_clock(0);
        if (s == TXG_SRC_SWEEP || s == TXG_SRC_SWEEP_ID)
            CHECK_EQ(tx_guard_sweep_begin(), TXG_OK);   /* the sweep's: inside a sweep only */
        if (s == TXG_SRC_TUNE)
            CHECK_EQ(tx_guard_tune_begin(20), TXG_OK);  /* a tuner's: inside a tune only */
        /* VOX keys voice only (TXG_VOX_MODE): the same frequency, as speech.
           On 160 m, where the US plan has voice, pictures and data alike
           (tx_guard_seg_why, #266): every kind may key there */
        CHECK_EQ(tx_guard_may_key(s, MHZ(1.9), RADIO_USB, s != TXG_SRC_VOX), TXG_OK);
        CHECK_EQ(key_for(s, cap + 5000), cap);
        tx_guard_sweep_end();
        tx_guard_clock(1000000);                /* past every kind's gap */
        tx_guard_operator();                    /* and re-armed for the next */
    }
    /* the PTT: the TOT alone */
    CHECK_EQ(tx_guard_may_key(TXG_SRC_MIC, MHZ(146.52), RADIO_FM, 0), TXG_OK);
    CHECK_EQ(key_for(TXG_SRC_MIC, 200000), 180000);
    /* a TOT set under a kind's limit wins: WSPR with a 1-minute TOT. The
     * time-out above holds everything until the PTT was open for a second
     * (since 2026-12-26; this went straight on before) */
    tx_guard_set_tot(1);
    tx_guard_operator();
    tx_guard_clock(0);
    CHECK_EQ(tx_guard_may_key(TXG_SRC_WSPR, MHZ(14.0956), RADIO_USB, 1), TXG_TIME_OUT);
    tx_guard_clock(TX_GUARD_TOT_REST_MS - 1);
    CHECK_EQ(tx_guard_may_key(TXG_SRC_WSPR, MHZ(14.0956), RADIO_USB, 1), TXG_TIME_OUT);
    tx_guard_clock(1);
    CHECK_EQ(tx_guard_may_key(TXG_SRC_WSPR, MHZ(14.0956), RADIO_USB, 1), TXG_OK);
    CHECK_EQ(key_for(TXG_SRC_WSPR, 130000), 60000);
    tx_guard_set_tot(3);
    /* a refusal does not change whose the next key-up is: the last one
     * granted stays (radio.c keys only after TXG_OK) */
    tx_guard_clock(1000000);
    tx_guard_operator();
    CHECK_EQ(tx_guard_may_key(TXG_SRC_FT8, MHZ(14.074), RADIO_USB, 1), TXG_OK);
    CHECK_EQ(tx_guard_may_key(TXG_SRC_MIC, MHZ(151.0), RADIO_FM, 0), TXG_OUT_OF_BAND);
    CHECK_EQ(key_for(TXG_SRC_FT8, 20000), 16000);
    /* an automatic one that ran to its limit was cut; after the rest it, and
     * every other, may key again with no touch */
    CHECK_EQ(tx_guard_may_key(TXG_SRC_BEACON, MHZ(144.39), RADIO_FM, 0), TXG_TIME_OUT);
    tx_guard_clock(20000);
    CHECK_EQ(tx_guard_latched(), TXG_OK);
    CHECK_EQ(tx_guard_may_key(TXG_SRC_BEACON, MHZ(144.39), RADIO_FM, 0), TXG_OK);
    CHECK_EQ(tx_guard_may_key(TXG_SRC_ASKED, MHZ(146.52), RADIO_FM, 0), TXG_OK);
    CHECK_EQ(key_for(TXG_SRC_ASKED, 1000), 0);
    CHECK_EQ(tx_guard_may_key(TXG_SRC_FT8, MHZ(14.074), RADIO_USB, 1), TXG_OK);
    /* one that ends in time stops nothing */
    CHECK_EQ(key_for(TXG_SRC_FT8, 15990), 0);
    tx_guard_clock(20000);
    CHECK_EQ(tx_guard_may_key(TXG_SRC_FT8, MHZ(14.074), RADIO_USB, 1), TXG_OK);
    CHECK_EQ(key_for(TXG_SRC_FT8, 12640), 0);
    /* a kind out of range is the strictest automatic one */
    tx_guard_clock(1000000);
    tx_guard_operator();
    CHECK_EQ(tx_guard_may_key(TXG_SRC_N + 3, MHZ(14.074), RADIO_USB, 1), TXG_OK);
    CHECK_EQ(key_for(TXG_SRC_AUTO, 20000), tx_guard_rules[TXG_SRC_AUTO].key_s * 1000u);
    tx_guard_init();
}

/* a request from automatic source @s on 20 m FT8 (the band plan the same
 * for every source) */
static int ask(int s)
{
    return tx_guard_may_key(s, FT8_HZ, RADIO_USB, 1);
}

/* (a) each automatic source's hourly budget and its gap, kept apart from every other source's */
static void auto_limits(void)
{
    char t[64];

    tx_guard_init();
    tx_guard_set_ptt_lock(0);
    /* the table: the operator's own have none of these; every automatic
     * kind an hourly budget */
    for (int s = TXG_SRC_MIC; s <= TXG_SRC_VOX; s++) {
        CHECK_EQ(tx_guard_rules[s].per_hour, 0);
        CHECK_EQ(tx_guard_rules[s].gap_s, 0);
    }
    for (int s = TXG_SRC_AUTO; s < TXG_SRC_N; s++) {
        CHECK(tx_guard_rules[s].per_hour > 0);
        CHECK(tx_guard_rules[s].per_hour <= (s == TXG_SRC_FT8 ? 130 : s == TXG_SRC_FT4 ? 250 :
                                                s == TXG_SRC_CW || s == TXG_SRC_RTTY ? 240 : 60));
    }
    CHECK_EQ(tx_guard_rules[TXG_SRC_WSPR].gap_s, 230);
    /* the limits in force: 60 an hour at most for
     * every automatic source, with THREE named exceptions (Bruce,
     * 2026-12-18; int16): ARDOP frames while an ARQ session the operator
     * started by a touch runs, 240 an hour; PC TX while a CAT session the
     * operator started by a touch runs, 240 an hour; XARA
     * frames while a XARA session the operator started by a touch runs,
     * 240 an hour. Checked with no session, each alone and every
     * combination: nothing else moves, and one's session is not another's. */
    for (int sess = 0; sess < 8; sess++) {
        int ard = sess & 1, pc = (sess >> 1) & 1, xa = (sess >> 2) & 1;

        tx_guard_ardop_session(0);
        tx_guard_pctx_session(0);
        tx_guard_xara_session(0);
        tx_guard_operator();
        if (ard)
            CHECK_EQ(tx_guard_ardop_session(1), TXG_OK);
        if (pc)
            CHECK_EQ(tx_guard_pctx_session(1), TXG_OK);
        if (xa)
            CHECK_EQ(tx_guard_xara_session(1), TXG_OK);
        CHECK_EQ(tx_guard_ardop_in_session(), ard);
        CHECK_EQ(tx_guard_pctx_in_session(), pc);
        CHECK_EQ(tx_guard_xara_in_session(), xa);
        for (int s = TXG_SRC_AUTO; s < TXG_SRC_N; s++) {
            if ((ard && s == TXG_SRC_ARDOP) || (xa && s == TXG_SRC_XARA)) {
                CHECK_EQ(tx_guard_per_hour(s), TX_GUARD_ARDOP_SESSION_PER_HOUR);
                CHECK_EQ(TX_GUARD_ARDOP_SESSION_PER_HOUR, 240);
                CHECK_EQ(tx_guard_rules[s].key_s, 9);   /* 9 s a frame still */
            } else if (pc && s == TXG_SRC_USBAUDIO) {
                CHECK_EQ(tx_guard_per_hour(s), TX_GUARD_PCTX_SESSION_PER_HOUR);
                CHECK_EQ(TX_GUARD_PCTX_SESSION_PER_HOUR, 240);
                CHECK_EQ(tx_guard_rules[s].key_s, 31);  /* 31 s a frame still */
            } else {
                CHECK_EQ(tx_guard_per_hour(s), tx_guard_rules[s].per_hour);
            }
        }
        CHECK_EQ(tx_guard_per_hour(-1), tx_guard_rules[TXG_SRC_AUTO].per_hour);
        CHECK_EQ(tx_guard_per_hour(TXG_SRC_N), tx_guard_rules[TXG_SRC_AUTO].per_hour);
    }
    tx_guard_ardop_session(0);
    tx_guard_pctx_session(0);
    tx_guard_xara_session(0);
    CHECK_EQ(tx_guard_per_hour(TXG_SRC_ARDOP), 60);
    CHECK_EQ(tx_guard_per_hour(TXG_SRC_USBAUDIO), 60);
    CHECK_EQ(tx_guard_per_hour(TXG_SRC_XARA), 60);
    CHECK_EQ(TX_GUARD_XARA_SESSION_PER_HOUR, 240);
    /* the hotspot (hs_tx.h): automatic, 2 min a call, 10 with no call heard on RF, 60 an hour */
    CHECK(TXG_SRC_AUTOMATIC(TXG_SRC_HOTSPOT));
    CHECK_EQ(tx_guard_rules[TXG_SRC_HOTSPOT].key_s, 120);
    CHECK_EQ(tx_guard_rules[TXG_SRC_HOTSPOT].per_hour, 60);

    /* PSK: 30 lines in the hour with no reply and no touch, then its budget */
    for (int i = 0; i < 30; i++) {
        tx_guard_clock(15000);
        CHECK_EQ(ask(TXG_SRC_PSK), TXG_OK);
    }
    tx_guard_clock(15000);
    CHECK_EQ(ask(TXG_SRC_PSK), TXG_BUDGET);
    CHECK_EQ(tx_guard_latched(), TXG_OK);
    /* the others are counted on their own, the operator's not at all */
    CHECK_EQ(ask(TXG_SRC_WSPR), TXG_OK);
    CHECK_EQ(tx_guard_may_key(TXG_SRC_MIC, MHZ(146.52), RADIO_FM, 0), TXG_OK);
    CHECK_EQ(tx_guard_may_key(TXG_SRC_ASKED, MHZ(146.52), RADIO_FM, 0), TXG_OK);
    /* neither a reply nor a touch, nor nonsense, moves the budget */
    tx_guard_auto_reply(TXG_SRC_PSK);
    tx_guard_auto_reply(TXG_SRC_MIC);
    tx_guard_auto_reply(-1);
    tx_guard_auto_reply(TXG_SRC_N + 5);
    tx_guard_operator();
    CHECK_EQ(ask(TXG_SRC_PSK), TXG_BUDGET);
    /* refused for the band plan: not counted */
    tx_guard_operator();
    for (int i = 0; i < 10; i++) {
        tx_guard_clock(15000);
        CHECK_EQ(tx_guard_may_key(TXG_SRC_FT8, MHZ(14.4), RADIO_USB, 1), TXG_OUT_OF_BAND);
    }
    CHECK_EQ(ask(TXG_SRC_FT8), TXG_OK);

    /* the gap: FT8's 14 s, from key-up to key-up */
    tx_guard_operator();
    tx_guard_clock(13999);
    CHECK_EQ(ask(TXG_SRC_FT8), TXG_TOO_SOON);
    CHECK(tx_guard_note(t, sizeof t));
    CHECK_STR(t, "TX refused:\ntoo soon after the last");
    tx_guard_clock(1);
    CHECK_EQ(ask(TXG_SRC_FT8), TXG_OK);

    /* APRS beacon: 30 an hour, the window from the first key-up */
    tx_guard_init();
    tx_guard_set_ptt_lock(0);
    CHECK_EQ(tx_guard_rules[TXG_SRC_BEACON].per_hour, 30);
    CHECK_EQ(tx_guard_rules[TXG_SRC_BEACON].gap_s, 60);
    CHECK_EQ(ask(TXG_SRC_BEACON), TXG_OK);          /* the hour starts here */
    for (int i = 1; i < 30; i++) {
        tx_guard_clock(60000);
        tx_guard_operator();
        CHECK_EQ(ask(TXG_SRC_BEACON), TXG_OK);
    }
    tx_guard_clock(60000);
    tx_guard_operator();
    CHECK_EQ(ask(TXG_SRC_BEACON), TXG_BUDGET);
    CHECK(tx_guard_note(t, sizeof t));
    CHECK_STR(t, "TX refused:\nhourly transmit budget used");
    /* until the hour is over: 1800 s gone, 1800 s to go */
    tx_guard_clock(1799999);
    tx_guard_operator();
    CHECK_EQ(ask(TXG_SRC_BEACON), TXG_BUDGET);
    tx_guard_clock(1);
    CHECK_EQ(ask(TXG_SRC_BEACON), TXG_OK);
    /* 20 beacons with no touch, 60 s apart (that one just now the first) */
    for (int i = 1; i < 20; i++) {
        tx_guard_clock(60000);
        CHECK_EQ(ask(TXG_SRC_BEACON), TXG_OK);
    }

    /* WSPR: 230 s apart, 6 an hour, no touch needed */
    tx_guard_init();
    CHECK_EQ(ask(TXG_SRC_WSPR), TXG_OK);
    tx_guard_clock(229999);
    CHECK_EQ(ask(TXG_SRC_WSPR), TXG_TOO_SOON);
    tx_guard_clock(1);
    CHECK_EQ(ask(TXG_SRC_WSPR), TXG_OK);
    for (int i = 2; i < 5; i++) {
        tx_guard_clock(230000);
        CHECK_EQ(ask(TXG_SRC_WSPR), TXG_OK);
    }
    tx_guard_clock(230000);
    CHECK_EQ(ask(TXG_SRC_WSPR), TXG_OK);            /* the 6th in the hour */
    tx_guard_clock(230000);
    tx_guard_operator();
    CHECK_EQ(ask(TXG_SRC_WSPR), TXG_BUDGET);
    /* the digipeater: its budget alone */
    tx_guard_init();
    for (int i = 0; i < 30; i++) {
        tx_guard_clock(1000);
        CHECK_EQ(ask(TXG_SRC_DIGI), TXG_OK);
    }
    tx_guard_clock(1000);
    CHECK_EQ(ask(TXG_SRC_DIGI), TXG_BUDGET);

    /* an unknown source counts as TXG_SRC_AUTO, with it */
    tx_guard_init();
    CHECK_EQ(ask(TXG_SRC_N + 3), TXG_OK);
    tx_guard_clock(59999);
    CHECK_EQ(ask(TXG_SRC_AUTO), TXG_TOO_SOON);
    CHECK_EQ(ask(-7), TXG_TOO_SOON);
    tx_guard_clock(1);
    CHECK_EQ(ask(TXG_SRC_AUTO), TXG_OK);
    tx_guard_clock(60000);
    CHECK_EQ(ask(-7), TXG_OK);
    tx_guard_clock(60000);
    CHECK_EQ(ask(TXG_SRC_AUTO), TXG_OK);
    tx_guard_init();
}

static void console_words(void)
{
    static const char *const keyed[] = { "on", "ON", "unlock", "sub", "subcmd", "flash",
                                         "drive", "bias", "level", "power", "ref" };
    static const char *const free_words[] = { "off", "lock", "guard", "st", "clear",
                                              "tot", "expert", "readings", "call", "grid" };

    for (unsigned i = 0; i < sizeof keyed / sizeof keyed[0]; i++) {
        CHECK(!tx_guard_console_ok(keyed[i], 0));       /* refused off USB */
        CHECK(tx_guard_console_ok(keyed[i], 1));        /* fine on USB */
    }
    for (unsigned i = 0; i < sizeof free_words / sizeof free_words[0]; i++)
        CHECK(tx_guard_console_ok(free_words[i], 0));   /* stopping and reading: any link */
    CHECK(tx_guard_console_ok("onx", 0));
    CHECK(tx_guard_console_ok(0, 0));
}

/* Japan's amateur allocations the IC-705 covers, edge to edge, written out
 * from the MIC's use classification (令和5年総務省告示第80号, last amended
 * 令和7年7月17日 告示第259号; MIC chart main_content/001040318.pdf) and
 * the JARL band plan in force from 2025-07-17 (bandplan20250717.pdf), not
 * from the table under test. The two agree on every edge here. */
static const struct { uint32_t lo, hi; } law_jp[] = {
    { 1800000, 1875000 }, { 1907500, 1912500 },                         /* 1.9 MHz */
    { 3500000, 3580000 }, { 3599000, 3612000 }, { 3662000, 3687000 },   /* 3.5 MHz */
    { 3702000, 3716000 }, { 3745000, 3770000 }, { 3791000, 3805000 },   /* 3.8 MHz */
    { 7000000, 7200000 }, { 10100000, 10150000 }, { 14000000, 14350000 },
    { 18068000, 18168000 }, { 21000000, 21450000 }, { 24890000, 24990000 },
    { 28000000, 29700000 }, { 50000000, 54000000 }, { 144000000, 146000000 },
    { 430000000, 440000000 },
};
#define N_JP ((int)(sizeof law_jp / sizeof law_jp[0]))

/* Japan's plan chosen: its edges, its gaps, and what only the US has */
static void jp_edges(void)
{
    CHECK_EQ(tx_guard_set_region(TXG_REGION_JP, 0), 0);
    CHECK_EQ(tx_guard_region(), TXG_REGION_JP);
    CHECK_EQ(tx_guard_n_bands_jp, N_JP);
    for (int i = 0; i < N_JP; i++) {
        /* a keyed carrier (CW, +-1000 Hz): inside by its width, not 1 Hz more */
        CHECK(ok(law_jp[i].lo + 1000, RADIO_CW));
        CHECK(!ok(law_jp[i].lo + 999, RADIO_CW));
        CHECK(ok(law_jp[i].hi - 1000, RADIO_CW));
        CHECK(!ok(law_jp[i].hi - 999, RADIO_CW));
        /* the allocation itself, and 1 Hz past each edge */
        CHECK(tx_guard_band_of(law_jp[i].lo, law_jp[i].hi) >= 0);
        CHECK_EQ(tx_guard_band_of(law_jp[i].lo - 1, law_jp[i].lo + 10), -1);
        CHECK_EQ(tx_guard_band_of(law_jp[i].hi - 10, law_jp[i].hi + 1), -1);
        /* the middle, in each transmitting mode whose emission fits */
        for (int m = RADIO_LSB; m < RADIO_MODES; m++) {
            int32_t lo, hi;
            uint32_t mid = law_jp[i].lo / 2 + law_jp[i].hi / 2;

            if (tx_guard_emission(m, 0, mid, &lo, &hi))
                continue;
            CHECK_EQ(ok(mid, m), mid - law_jp[i].lo >= (uint32_t)-lo && law_jp[i].hi - mid >= (uint32_t)hi);
        }
        /* a gap to the next segment is not inside anything */
        if (i + 1 < N_JP && law_jp[i + 1].lo > law_jp[i].hi + 2000)
            CHECK(!ok(law_jp[i].hi / 2 + law_jp[i + 1].lo / 2, RADIO_CW));
    }
    /* 1.9 MHz's 1907.5-1912.5 segment (5 kHz): CW, not SSB while the HF
     * sideband is unchecked (both sides: 6 kHz) */
    CHECK(ok(1910000, RADIO_CW));
    CHECK(!ok(1910000, RADIO_USB));
    CHECK_EQ(tx_guard_freq(1910000, RADIO_USB, 1), TXG_OUT_OF_BAND);
    /* what the US plan has and Japan's does not */
    CHECK(!ok(1950000, RADIO_CW));                  /* 160 m above 1875 kHz */
    CHECK(!ok(1890000, RADIO_CW));                  /* between Japan's two 1.9 MHz parts */
    CHECK(!ok(3590000, RADIO_CW));
    CHECK(!ok(3640000, RADIO_CW));
    CHECK(!ok(3695000, RADIO_CW));
    CHECK(!ok(3730000, RADIO_CW));
    CHECK(!ok(3780000, RADIO_CW));
    CHECK(!ok(3900000, RADIO_USB));                 /* US 75 m phone */
    CHECK(!ok(7250000, RADIO_LSB));                 /* US 40 m above 7.2 */
    CHECK(!ok(MHZ(146.520), RADIO_FM));             /* US 2 m simplex */
    CHECK(!ok(MHZ(147.000), RADIO_FM));
    CHECK(!ok(MHZ(146.001), RADIO_CW));
    CHECK(!ok(MHZ(445.000), RADIO_FM));             /* US 70 cm above 440 */
    CHECK(!ok(MHZ(440.0005), RADIO_CW));
    /* 4630 kHz: the emergency frequency, not an amateur allocation in
     * the use classification: refused, as in the US plan */
    CHECK_EQ(tx_guard_freq(4630000, RADIO_CW, 0), TXG_OUT_OF_BAND);
    /* Japan's usual ones pass: calling and FT8 frequencies */
    CHECK(ok(MHZ(145.000), RADIO_FM));
    CHECK(ok(MHZ(433.000), RADIO_FM));
    CHECK(ok(MHZ(438.500), RADIO_DV));
    CHECK(ok(MHZ(51.000), RADIO_FM));
    CHECK_EQ(tx_guard_freq(MHZ(7.041), RADIO_USB, 1), TXG_OK);
    CHECK_EQ(tx_guard_freq(MHZ(50.313), RADIO_USB, 1), TXG_OK);
    CHECK(ok(MHZ(145.995), RADIO_LSB));             /* V/UHF: LSB below the carrier */
    CHECK(!ok(MHZ(145.998), RADIO_USB));
    /* the same in tx_guard_may_key, the radio task's question */
    tx_guard_init();
    tx_guard_set_ptt_lock(0);
    CHECK_EQ(tx_guard_set_region(TXG_REGION_JP, 0), 0);
    CHECK_EQ(tx_guard_may_key(TXG_SRC_MIC, MHZ(146.520), RADIO_FM, 0), TXG_OUT_OF_BAND);
    CHECK_EQ(tx_guard_may_key(TXG_SRC_MIC, MHZ(145.000), RADIO_FM, 0), TXG_OK);
    tx_guard_init();
}

static void regions(void)
{
    tx_guard_init();
    /* power-on: the US plan, as before regions; an E radio unchanged */
    CHECK_EQ(tx_guard_region(), TXG_REGION_US);
    CHECK(!tx_guard_radio_jp());
    CHECK(ok(MHZ(146.520), RADIO_FM));
    CHECK(!strcmp(tx_guard_region_name(TXG_REGION_US), "us"));
    CHECK(!strcmp(tx_guard_region_name(TXG_REGION_JP), "jp"));
    CHECK(!strcmp(tx_guard_region_name(TXG_REGION_N), "?"));
    CHECK(!strcmp(tx_guard_region_name(-1), "?"));
    /* asking changes nothing; the answer is what setting would get */
    CHECK_EQ(tx_guard_region_may(TXG_REGION_JP, 0), 0);
    CHECK_EQ(tx_guard_region_may(TXG_REGION_US, 0), 0);
    CHECK_EQ(tx_guard_region(), TXG_REGION_US);
    /* narrowing to Japan's plan: from any link */
    CHECK_EQ(tx_guard_set_region(TXG_REGION_JP, 0), 0);
    CHECK_EQ(tx_guard_region(), TXG_REGION_JP);
    CHECK(!ok(MHZ(146.520), RADIO_FM));
    /* widening back: the USB console only, as anything that unlocks, and
     * only with Transmit OFF (2026-12-20: Transmit is ON here) */
    CHECK_EQ(tx_guard_region_may(TXG_REGION_US, 0), -1);
    CHECK_EQ(tx_guard_region_may(TXG_REGION_US, 1), -1);
    CHECK_EQ(tx_guard_set_region(TXG_REGION_US, 1), -1);
    /* ... and which rule refused, for the console's answer (#277: it named
     * both and a tester could not tell which to change) */
    CHECK_EQ(tx_guard_region_why(TXG_REGION_US, 1), TXG_RGN_TX_ON);
    CHECK_EQ(tx_guard_region_why(TXG_REGION_US, 0), TXG_RGN_LINK);
    CHECK_EQ(tx_guard_region_why(TXG_REGION_JP, 0), TXG_RGN_OK);
    tx_guard_set_enabled(0);
    CHECK_EQ(tx_guard_region_why(TXG_REGION_US, 1), TXG_RGN_OK);
    CHECK_EQ(tx_guard_region_why(TXG_REGION_US, 0), TXG_RGN_LINK);
    CHECK_EQ(tx_guard_region_why(TXG_REGION_N, 1), TXG_RGN_NAME);
    CHECK_EQ(tx_guard_region_why(-1, 1), TXG_RGN_NAME);
    CHECK_EQ(tx_guard_region(), TXG_REGION_JP);
    CHECK_EQ(tx_guard_region_may(TXG_REGION_US, 1), 0);
    CHECK_EQ(tx_guard_region_may(TXG_REGION_JP, 0), 0);
    CHECK_EQ(tx_guard_region(), TXG_REGION_JP);
    CHECK_EQ(tx_guard_set_region(TXG_REGION_US, 0), -1);
    CHECK_EQ(tx_guard_region(), TXG_REGION_JP);
    CHECK_EQ(tx_guard_set_region(TXG_REGION_US, 1), 0);
    CHECK_EQ(tx_guard_region(), TXG_REGION_US);
    CHECK(ok(MHZ(146.520), RADIO_FM));
    /* no such region: refused, the plan as it was */
    CHECK_EQ(tx_guard_set_region(TXG_REGION_N, 1), -1);
    CHECK_EQ(tx_guard_set_region(-1, 1), -1);
    CHECK_EQ(tx_guard_set_region(99, 1), -1);
    CHECK_EQ(tx_guard_region_may(TXG_REGION_N, 1), -1);
    CHECK_EQ(tx_guard_region_may(-1, 1), -1);
    CHECK_EQ(tx_guard_region(), TXG_REGION_US);
    /* the US plan's edges, every one, after a trip to Japan's and back */
    tx_guard_set_region(TXG_REGION_JP, 1);
    tx_guard_set_region(TXG_REGION_US, 1);
    edges();
    /* the console's "region" word: any link (the widening is held here) */
    CHECK(tx_guard_console_ok("region", 0));
    /* A Japanese (J) radio: JP and nothing else until power-off, whoever
     * asks; for the radio's own detection (none yet) to call at start */
    tx_guard_set_radio_jp();
    CHECK(tx_guard_radio_jp());
    CHECK_EQ(tx_guard_region(), TXG_REGION_JP);
    CHECK_EQ(tx_guard_set_region(TXG_REGION_US, 1), -1);
    CHECK_EQ(tx_guard_region_may(TXG_REGION_US, 1), -1);
    CHECK_EQ(tx_guard_region_may(TXG_REGION_US, 0), -1);
    CHECK_EQ(tx_guard_region_may(TXG_REGION_JP, 0), 0);
    CHECK_EQ(tx_guard_region(), TXG_REGION_JP);
    CHECK_EQ(tx_guard_set_region(TXG_REGION_JP, 1), 0);
    CHECK(!ok(MHZ(146.520), RADIO_FM));
    CHECK(!ok(MHZ(7.250), RADIO_CW));
    /* the tests' fresh start is power-on: TX_GUARD_RADIO_JP 0 here */
    CHECK(!TX_GUARD_RADIO_JP);
    tx_guard_init();
    CHECK(!tx_guard_radio_jp());
    CHECK_EQ(tx_guard_region(), TXG_REGION_US);
}

/* every source on a frequency each plan allows, in a mode that transmits:
 * how many were refused for the region hold */
static int held_everywhere(void)
{
    static const struct { uint32_t hz; int mode; } where[] = {
        { 7100000, RADIO_CW }, { 14074000, RADIO_USB }, { 50300000, RADIO_USB },
        { 145000000, RADIO_FM }, { 435000000, RADIO_FM },
    };
    int n = 0;

    for (int s = -1; s <= TXG_SRC_N; s++)       /* an unknown source each side too */
        for (int i = 0; i < (int)(sizeof where / sizeof where[0]); i++) {
            n += tx_guard_may_key(s, where[i].hz, where[i].mode, 0) == TXG_REGION;
            n += tx_guard_may_key(s, where[i].hz, where[i].mode, 1) == TXG_REGION;
        }
    return n;
}

#define HELD_ALL ((TXG_SRC_N + 2) * 5 * 2)

/* the region hold (app/radio_region.c sets it): every keying refused */
static void region_hold(void)
{
    char t[64];

    tx_guard_init();
    CHECK_EQ(tx_guard_held(), TXG_HOLD_NONE);   /* power-on: none (the app sets it) */
    tx_guard_set_ptt_lock(0);
    CHECK_EQ(held_everywhere(), 0);
    /* waiting for the region: everything refused, the note says why */
    tx_guard_init();
    tx_guard_set_ptt_lock(0);
    tx_guard_hold(TXG_HOLD_WAIT);
    CHECK_EQ(tx_guard_held(), TXG_HOLD_WAIT);
    while (tx_guard_note(t, sizeof t))
        ;
    CHECK_EQ(tx_guard_may_key(TXG_SRC_MIC, MHZ(146.52), RADIO_FM, 0), TXG_REGION);
    CHECK(tx_guard_note(t, sizeof t));
    CHECK_STR(t, "TX refused:\nradio region not known");
    CHECK_EQ(held_everywhere(), HELD_ALL);
    /* the PTT lock on as well: still the hold's answer, the stronger */
    tx_guard_set_ptt_lock(1);
    CHECK_EQ(tx_guard_may_key(TXG_SRC_MIC, MHZ(146.52), RADIO_FM, 0), TXG_REGION);
    tx_guard_set_ptt_lock(0);
    /* known: released, transmit as before */
    tx_guard_hold(TXG_HOLD_NONE);
    CHECK_EQ(tx_guard_held(), TXG_HOLD_NONE);
    CHECK_EQ(tx_guard_may_key(TXG_SRC_MIC, MHZ(146.52), RADIO_FM, 0), TXG_OK);
    /* not told: stuck until power-off, whatever asks */
    tx_guard_hold(TXG_HOLD_WAIT);
    tx_guard_hold(TXG_HOLD_STUCK);
    tx_guard_hold(TXG_HOLD_NONE);
    CHECK_EQ(tx_guard_held(), TXG_HOLD_STUCK);
    tx_guard_hold(TXG_HOLD_WAIT);
    CHECK_EQ(tx_guard_held(), TXG_HOLD_STUCK);
    CHECK_EQ(tx_guard_clear(), 0);
    CHECK_EQ(tx_guard_held(), TXG_HOLD_STUCK);
    CHECK_EQ(tx_guard_set_region(TXG_REGION_US, 1), 0);
    CHECK_EQ(tx_guard_set_region(TXG_REGION_JP, 1), 0);
    CHECK_EQ(held_everywhere(), HELD_ALL);
    CHECK(tx_guard_latched() == TXG_OK);        /* not a latch: "tx clear" has nothing to do */
    /* a hold not known: the stuck one */
    tx_guard_init();
    tx_guard_hold(7);
    CHECK_EQ(tx_guard_held(), TXG_HOLD_STUCK);
    tx_guard_hold(TXG_HOLD_NONE);
    CHECK_EQ(tx_guard_held(), TXG_HOLD_STUCK);
    tx_guard_init();
    tx_guard_hold(-1);
    CHECK_EQ(tx_guard_held(), TXG_HOLD_STUCK);
    /* the next power-on: none */
    tx_guard_init();
    CHECK_EQ(tx_guard_held(), TXG_HOLD_NONE);
    CHECK_STR(tx_guard_why_text(TXG_REGION), "radio region not known");
}

/* every source, as held_everywhere: how many were refused for @why */
static int refused_everywhere(int why)
{
    static const struct { uint32_t hz; int mode; } where[] = {
        { 7100000, RADIO_CW }, { 14074000, RADIO_USB }, { 50300000, RADIO_USB },
        { 145000000, RADIO_FM }, { 435000000, RADIO_FM },
    };
    int n = 0;

    for (int s = -1; s <= TXG_SRC_N; s++)
        for (int i = 0; i < (int)(sizeof where / sizeof where[0]); i++) {
            n += tx_guard_may_key(s, where[i].hz, where[i].mode, 0) == why;
            n += tx_guard_may_key(s, where[i].hz, where[i].mode, 1) == why;
        }
    return n;
}

/* Open705's test FPGA (app/fpga_choice.h): every keying refused while the
 * radio runs on it, until the operator allows it; asked again at every
 * start and every time the radio goes onto it */
static void test_fpga_hold(void)
{
    char t[64];

    /* power-on: stock's, nothing refused for it */
    tx_guard_init();
    tx_guard_set_ptt_lock(0);
    CHECK_EQ(tx_guard_test_fpga_state(), TXG_FPGA_STOCK);
    CHECK_EQ(refused_everywhere(TXG_TEST_FPGA), 0);
    CHECK_EQ(tx_guard_may_key(TXG_SRC_MIC, MHZ(146.52), RADIO_FM, 0), TXG_OK);
    /* nothing to allow on stock's */
    CHECK_EQ(tx_guard_test_fpga_allow(1), -1);
    CHECK_EQ(tx_guard_test_fpga_state(), TXG_FPGA_STOCK);
    tx_guard_test_fpga(0);              /* main.c: started on stock's */
    CHECK_EQ(refused_everywhere(TXG_TEST_FPGA), 0);

    /* started on ours: everything refused, the note says why */
    tx_guard_test_fpga(1);
    CHECK_EQ(tx_guard_test_fpga_state(), TXG_FPGA_REFUSED);
    while (tx_guard_note(t, sizeof t))
        ;
    CHECK_EQ(tx_guard_may_key(TXG_SRC_MIC, MHZ(146.52), RADIO_FM, 0), TXG_TEST_FPGA);
    CHECK(tx_guard_note(t, sizeof t));
    CHECK_STR(t, "TX refused:\ntest FPGA, not allowed yet");
    CHECK_EQ(refused_everywhere(TXG_TEST_FPGA), HELD_ALL);
    /* not a latch: "tx clear" and TX Protection leave it */
    CHECK(tx_guard_latched() == TXG_OK);
    CHECK_EQ(tx_guard_clear(), 0);
    CHECK_EQ(tx_guard_test_fpga_state(), TXG_FPGA_REFUSED);
    CHECK_EQ(refused_everywhere(TXG_TEST_FPGA), HELD_ALL);
    /* the PTT lock on too: still refused (either way nothing keys) */
    tx_guard_set_ptt_lock(1);
    CHECK(tx_guard_may_key(TXG_SRC_MIC, MHZ(146.52), RADIO_FM, 0) != TXG_OK);
    tx_guard_set_ptt_lock(0);
    /* the region hold is still the stronger answer */
    tx_guard_hold(TXG_HOLD_WAIT);
    CHECK_EQ(tx_guard_may_key(TXG_SRC_MIC, MHZ(146.52), RADIO_FM, 0), TXG_REGION);
    tx_guard_hold(TXG_HOLD_NONE);
    /* not with the PTT held */
    tx_guard_ptt(1);
    CHECK_EQ(tx_guard_test_fpga_allow(1), -1);
    CHECK_EQ(tx_guard_test_fpga_state(), TXG_FPGA_REFUSED);
    tx_guard_ptt(0);

    /* the operator allows it: the other safeguards still hold */
    CHECK_EQ(tx_guard_test_fpga_allow(1), 0);
    CHECK_EQ(tx_guard_test_fpga_state(), TXG_FPGA_ALLOWED);
    CHECK_EQ(refused_everywhere(TXG_TEST_FPGA), 0);
    CHECK_EQ(tx_guard_may_key(TXG_SRC_MIC, MHZ(146.52), RADIO_FM, 0), TXG_OK);
    CHECK_EQ(tx_guard_may_key(TXG_SRC_MIC, MHZ(152.0), RADIO_FM, 0), TXG_OUT_OF_BAND);
    tx_guard_set_ptt_lock(1);
    CHECK_EQ(tx_guard_may_key(TXG_SRC_MIC, MHZ(146.52), RADIO_FM, 0), TXG_PTT_LOCK);
    tx_guard_set_ptt_lock(0);
    CHECK_EQ(tx_guard_power(100), TX_GUARD_POWER_MAX_PCT);     /* the ceiling as before */
    /* and refuses again */
    CHECK_EQ(tx_guard_test_fpga_allow(0), 0);
    CHECK_EQ(tx_guard_test_fpga_state(), TXG_FPGA_REFUSED);
    CHECK_EQ(tx_guard_may_key(TXG_SRC_ASKED, MHZ(146.52), RADIO_FM, 0), TXG_TEST_FPGA);

    /* allowed, then onto it again ("fpga sharc"): asked again */
    CHECK_EQ(tx_guard_test_fpga_allow(1), 0);
    tx_guard_test_fpga(1);
    CHECK_EQ(tx_guard_test_fpga_state(), TXG_FPGA_REFUSED);
    /* allowed, back to stock's ("fpga stock") and onto ours: asked again */
    CHECK_EQ(tx_guard_test_fpga_allow(1), 0);
    tx_guard_test_fpga(0);
    CHECK_EQ(tx_guard_test_fpga_state(), TXG_FPGA_STOCK);
    CHECK_EQ(refused_everywhere(TXG_TEST_FPGA), 0);
    tx_guard_test_fpga(1);
    CHECK_EQ(tx_guard_test_fpga_state(), TXG_FPGA_REFUSED);

    /* allowed, then the next start (tx_guard_init is power-on; main.c
     * says ours again): refused */
    CHECK_EQ(tx_guard_test_fpga_allow(1), 0);
    tx_guard_init();
    CHECK_EQ(tx_guard_test_fpga_state(), TXG_FPGA_STOCK);
    tx_guard_set_ptt_lock(0);
    tx_guard_test_fpga(1);
    CHECK_EQ(tx_guard_test_fpga_state(), TXG_FPGA_REFUSED);
    CHECK_EQ(refused_everywhere(TXG_TEST_FPGA), HELD_ALL);
    CHECK_STR(tx_guard_why_text(TXG_TEST_FPGA), "test FPGA, not allowed yet");
    tx_guard_init();
}

/* ISB (drivers/ssb_rx.h): receive only. While it is chosen every source
 * is refused in LSB and USB, on every band, as voice or as a digital
 * mode's carrier, with TXG_RX_ONLY; CW, AM and FM as before; the stronger
 * refusals still say theirs; back to SSB, allowed again. (DSB transmits
 * since #115: its rules are tests/test_ssb_rx.c's) */
static void rx_only_modes(void)
{
    static const struct { uint32_t hz; int mode; } ssb[] = {
        { 3800000, RADIO_LSB }, { 7200000, RADIO_LSB }, { 14200000, RADIO_USB },
        { 14074000, RADIO_USB }, { 28400000, RADIO_USB }, { 50200000, RADIO_USB },
        { 144200000, RADIO_USB }, { 432100000, RADIO_USB }, { 14200000, RADIO_LSB },
    };
    int n_ssb = (int)(sizeof ssb / sizeof ssb[0]), n, refused;
    char t[64];

    tx_guard_init();
    tx_guard_set_ptt_lock(0);
    CHECK(!tx_guard_rx_only());         /* power-on: SSB */
    CHECK_EQ(refused_everywhere(TXG_RX_ONLY), 0);
    /* (the hand mic at FT8's dial is voice in a data segment: refused for
       that since #266, tests/test_tx_seg.c) */
    for (int i = 0; i < n_ssb; i++)
        CHECK_EQ(tx_guard_may_key(TXG_SRC_MIC, ssb[i].hz, ssb[i].mode, 0),
                 ssb[i].hz == 14074000 ? TXG_SEG_VOICE : TXG_OK);
    CHECK_EQ(tx_guard_may_key(TXG_SRC_MIC, 14074000, RADIO_USB, 1), TXG_OK);   /* FT8's dial: as a digital mode's carrier */

    tx_guard_set_rx_only(1);
    CHECK(tx_guard_rx_only());
    CHECK(tx_guard_rx_only_mode(RADIO_LSB) && tx_guard_rx_only_mode(RADIO_USB));
    for (int m = 0; m < RADIO_MODES; m++)
        if (m != RADIO_LSB && m != RADIO_USB)
            CHECK(!tx_guard_rx_only_mode(m));
    n = refused = 0;
    for (int s = -1; s <= TXG_SRC_N; s++)       /* an unknown source each side too */
        for (int i = 0; i < n_ssb; i++)
            for (int d = 0; d < 2; d++) {
                n++;
                refused += tx_guard_may_key(s, ssb[i].hz, ssb[i].mode, d) == TXG_RX_ONLY;
            }
    CHECK_EQ(refused, n);
    /* refused_everywhere's places: its two USB ones, and not CW or FM */
    CHECK_EQ(refused_everywhere(TXG_RX_ONLY), (TXG_SRC_N + 2) * 2 * 2);
    CHECK_EQ(tx_guard_may_key(TXG_SRC_MIC, MHZ(7.030), RADIO_CW, 0), TXG_OK);
    CHECK_EQ(tx_guard_may_key(TXG_SRC_MIC, MHZ(29.0), RADIO_AM, 0), TXG_OK);
    CHECK_EQ(tx_guard_may_key(TXG_SRC_MIC, MHZ(146.52), RADIO_FM, 0), TXG_OK);
    /* the note says why */
    while (tx_guard_note(t, sizeof t))
        ;
    CHECK_EQ(tx_guard_may_key(TXG_SRC_BT, MHZ(14.2), RADIO_USB, 0), TXG_RX_ONLY);
    CHECK(tx_guard_note(t, sizeof t));
    CHECK_STR(t, "TX refused:\nmode is receive only (ISB)");
    CHECK_STR(tx_guard_why_text(TXG_RX_ONLY), "mode is receive only (ISB)");
    /* not a latch: "tx clear" leaves it */
    CHECK(tx_guard_latched() == TXG_OK);
    CHECK_EQ(tx_guard_clear(), 0);
    CHECK_EQ(tx_guard_may_key(TXG_SRC_ASKED, MHZ(14.2), RADIO_USB, 0), TXG_RX_ONLY);
    /* the stronger refusals first: Transmit OFF, the region hold, the test FPGA */
    tx_guard_set_enabled(0);
    CHECK_EQ(tx_guard_may_key(TXG_SRC_MIC, MHZ(14.2), RADIO_USB, 0), TXG_TX_OFF);
    tx_guard_set_enabled(1);
    tx_guard_hold(TXG_HOLD_WAIT);
    CHECK_EQ(tx_guard_may_key(TXG_SRC_MIC, MHZ(14.2), RADIO_USB, 0), TXG_REGION);
    tx_guard_hold(TXG_HOLD_NONE);
    tx_guard_test_fpga(1);
    CHECK_EQ(tx_guard_may_key(TXG_SRC_MIC, MHZ(14.2), RADIO_USB, 0), TXG_TEST_FPGA);
    tx_guard_test_fpga(0);
    /* and before the band plan: out of band in USB still says receive only */
    CHECK_EQ(tx_guard_may_key(TXG_SRC_MIC, MHZ(15.0), RADIO_USB, 0), TXG_RX_ONLY);
    /* SSB again: allowed */
    tx_guard_set_rx_only(0);
    CHECK(!tx_guard_rx_only() && !tx_guard_rx_only_mode(RADIO_USB));
    for (int i = 0; i < n_ssb; i++)
        CHECK_EQ(tx_guard_may_key(TXG_SRC_MIC, ssb[i].hz, ssb[i].mode, 0),
                 ssb[i].hz == 14074000 ? TXG_SEG_VOICE : TXG_OK);
    CHECK_EQ(tx_guard_may_key(TXG_SRC_MIC, 14074000, RADIO_USB, 1), TXG_OK);   /* FT8's dial: as a digital mode's carrier */
    /* gone at the next start (not saved) */
    tx_guard_set_rx_only(1);
    tx_guard_init();
    CHECK(!tx_guard_rx_only());
}

/* A receive-only page (POCSAG, AIS, dPMR) has the receiver: every keying
 * refused, TXG_RX_PAGE, in every mode and from every source; after the
 * stronger refusals; allowed again when the page lets go; gone at a start */
static void rx_page_hold(void)
{
    static const struct { uint32_t hz; int mode; } where[] = {
        { 7030000, RADIO_CW }, { 14074000, RADIO_USB }, { 3800000, RADIO_LSB }, { 29000000, RADIO_AM },
        { 146520000, RADIO_FM }, { 439987500, RADIO_FM }, { 439987500, RADIO_DMR },
        { 446006250, RADIO_NXDN48 }, { 144800000, RADIO_FM },
    };
    int n_where = (int)(sizeof where / sizeof where[0]), n, refused;
    char t[64];

    tx_guard_init();
    tx_guard_set_ptt_lock(0);
    tx_guard_set_enabled(1);
    CHECK(!tx_guard_rx_page());         /* power-on: no page */
    CHECK_EQ(refused_everywhere(TXG_RX_PAGE), 0);
    CHECK_EQ(tx_guard_may_key(TXG_SRC_MIC, MHZ(146.52), RADIO_FM, 0), TXG_OK);

    tx_guard_set_rx_page(1);
    CHECK(tx_guard_rx_page());
    n = refused = 0;
    for (int s = -1; s <= TXG_SRC_N; s++)       /* an unknown source each side too */
        for (int i = 0; i < n_where; i++)
            for (int d = 0; d < 2; d++) {
                int why = tx_guard_may_key(s, where[i].hz, where[i].mode, d);

                n++;
                refused += why != TXG_OK;
                /* never let through; the page's reason unless a band or mode refusal came first */
                CHECK(why != TXG_OK);
            }
    CHECK_EQ(refused, n);
    CHECK_EQ(refused_everywhere(TXG_OK), 0);
    CHECK_EQ(tx_guard_may_key(TXG_SRC_MIC, MHZ(146.52), RADIO_FM, 0), TXG_RX_PAGE);
    CHECK_EQ(tx_guard_may_key(TXG_SRC_FT8, MHZ(14.074), RADIO_USB, 1), TXG_RX_PAGE);
    CHECK_EQ(tx_guard_may_key(TXG_SRC_ASKED, MHZ(7.030), RADIO_CW, 0), TXG_RX_PAGE);
    /* the note says why */
    while (tx_guard_note(t, sizeof t))
        ;
    CHECK_EQ(tx_guard_may_key(TXG_SRC_BT, MHZ(146.52), RADIO_FM, 0), TXG_RX_PAGE);
    CHECK(tx_guard_note(t, sizeof t));
    CHECK_STR(t, "TX refused:\na receive-only page is open");
    CHECK_STR(tx_guard_why_text(TXG_RX_PAGE), "a receive-only page is open");
    /* not a latch: "tx clear" leaves it */
    CHECK(tx_guard_latched() == TXG_OK);
    CHECK_EQ(tx_guard_clear(), 0);
    CHECK_EQ(tx_guard_may_key(TXG_SRC_MIC, MHZ(146.52), RADIO_FM, 0), TXG_RX_PAGE);
    /* the stronger refusals first */
    tx_guard_set_enabled(0);
    CHECK_EQ(tx_guard_may_key(TXG_SRC_MIC, MHZ(146.52), RADIO_FM, 0), TXG_TX_OFF);
    tx_guard_set_enabled(1);
    tx_guard_set_rx_only(1);
    CHECK_EQ(tx_guard_may_key(TXG_SRC_MIC, MHZ(14.2), RADIO_USB, 0), TXG_RX_ONLY);
    CHECK_EQ(tx_guard_may_key(TXG_SRC_MIC, MHZ(146.52), RADIO_FM, 0), TXG_RX_PAGE);
    tx_guard_set_rx_only(0);
    /* and before the band plan: out of band still says the page */
    CHECK_EQ(tx_guard_may_key(TXG_SRC_MIC, MHZ(162.025), RADIO_FM, 0), TXG_RX_PAGE);
    /* the page closed: allowed again */
    tx_guard_set_rx_page(0);
    CHECK(!tx_guard_rx_page());
    CHECK_EQ(tx_guard_may_key(TXG_SRC_MIC, MHZ(146.52), RADIO_FM, 0), TXG_OK);
    CHECK_EQ(refused_everywhere(TXG_RX_PAGE), 0);
    /* gone at the next start (not saved) */
    tx_guard_set_rx_page(1);
    tx_guard_init();
    CHECK(!tx_guard_rx_page());
}

/* tx_guard_touched_within (gen_tx.c's arming): a touch counts at once,
 * before the radio task's clock has taken it, and for @ms after; input
 * that never calls tx_guard_operator (the console's) never counts */
static void touched_within(void)
{
    tx_guard_init();
    tx_guard_clock(0);
    tx_guard_clock(5000);               /* the first touch, 5 s ago */
    CHECK(!tx_guard_touched_within(3000));
    CHECK(tx_guard_touched_within(5000));
    tx_guard_operator();                /* a key: the clock has not taken it yet */
    CHECK(tx_guard_touched_within(0));
    tx_guard_clock(2999);
    CHECK(tx_guard_touched_within(3000));
    tx_guard_clock(2);
    CHECK(!tx_guard_touched_within(3000));
    tx_guard_clock(0xFFFFFFF0u);        /* saturates, never wraps to "just now" */
    tx_guard_clock(0x100u);
    CHECK(!tx_guard_touched_within(3000));
}

/* tx_guard_ask_max (radio.c's cap on a request): 30 s for every source
 * but WSPR, whose 162 symbols (110.6 s) need the room its key-down limit
 * already gives; never past that limit, and unknown sources 30 s */
/* PSK (app/psk_tx.c): its own limits, automatic (held as the program
 * keying), a line at a time like RTTY */
static void psk_source(void)
{
    const struct tx_guard_rule *r = &tx_guard_rules[TXG_SRC_PSK];

    CHECK(TXG_SRC_PSK > TXG_SRC_RTTY && TXG_SRC_PSK < TXG_SRC_N);
    CHECK(TXG_SRC_AUTOMATIC(TXG_SRC_PSK));
    CHECK_EQ(r->key_s, 31);             /* radio.c asks 30 at most */
    CHECK(r->per_hour > 0 && r->per_hour <= 30);
    CHECK_EQ(tx_guard_ask_max(TXG_SRC_PSK), 30);
}

/* FSK Hell (app/hell_tx.c): its own limits, automatic, a line at a time
 * like RTTY and PSK */
static void hell_source(void)
{
    const struct tx_guard_rule *r = &tx_guard_rules[TXG_SRC_HELL];

    CHECK(TXG_SRC_HELL > TXG_SRC_PSK && TXG_SRC_HELL < TXG_SRC_N);
    CHECK(TXG_SRC_AUTOMATIC(TXG_SRC_HELL));
    CHECK_EQ(r->key_s, 31);             /* radio.c asks 30 at most */
    CHECK(r->per_hour > 0 && r->per_hour <= 30);
    CHECK(r->gap_s > 0);
    CHECK_EQ(tx_guard_ask_max(TXG_SRC_HELL), 30);
}

/* The antenna sweep (app/sweep_tx.c): its two sources automatic and
 * refused outside a sweep; a sweep counted once against its hour and its
 * gap (from its end); its steps held to 1 s each and to the sweep's air
 * time, its ID once; the 5 % ceiling for the sweep's own keying alone;
 * an SWR trip cleared by it only if the sweep's own keying set it */
static void sweep_source(void)
{
    static const uint8_t t[8] = { 0x10, 0x18, 0x30, 0x48, 0x70, 0xA0, 0xE0, 0xE8 };
    uint8_t asked_full;
    uint32_t ms;

    CHECK(TXG_SRC_SWEEP > TXG_SRC_HELL && TXG_SRC_SWEEP_ID < TXG_SRC_N);
    CHECK(TXG_SRC_AUTOMATIC(TXG_SRC_SWEEP));
    CHECK(TXG_SRC_AUTOMATIC(TXG_SRC_SWEEP_ID));
    CHECK_EQ(tx_guard_rules[TXG_SRC_SWEEP].key_s, 1);
    CHECK(tx_guard_rules[TXG_SRC_SWEEP_ID].key_s >= 15);
    CHECK(tx_guard_rules[TXG_SRC_SWEEP].per_hour > 0 && tx_guard_rules[TXG_SRC_SWEEP].per_hour <= 6);
    CHECK(tx_guard_rules[TXG_SRC_SWEEP].gap_s >= 60);
    CHECK_EQ(TX_GUARD_SWEEP_MAX_PCT, 5);
    CHECK_EQ(tx_guard_sweep_ceiling(), TX_GUARD_SWEEP_MAX_PCT < TX_GUARD_POWER_MAX_PCT ?
                                       TX_GUARD_SWEEP_MAX_PCT : TX_GUARD_POWER_MAX_PCT);

    /* Transmit OFF: no sweep, and its sources refused first as every other */
    tx_guard_init();
    tx_guard_set_enabled(0);
    tx_guard_set_ptt_lock(0);
    CHECK_EQ(tx_guard_sweep_begin(), TXG_TX_OFF);
    CHECK(!tx_guard_sweep_open());
    CHECK_EQ(tx_guard_may_key(TXG_SRC_SWEEP, MHZ(14.15), RADIO_CW, 0), TXG_TX_OFF);
    init_transmit_on();
    tx_guard_set_ptt_lock(0);
    tx_guard_set_max_power(1);
    /* no sweep open: refused */
    CHECK_EQ(tx_guard_may_key(TXG_SRC_SWEEP, MHZ(14.15), RADIO_CW, 0), TXG_LOCKED);
    CHECK_EQ(tx_guard_may_key(TXG_SRC_SWEEP_ID, MHZ(14.15), RADIO_CW, 0), TXG_LOCKED);
    /* open: one at a time, not while keyed */
    tx_guard_keyed(1);
    CHECK_EQ(tx_guard_sweep_begin(), TXG_LOCKED);
    tx_guard_keyed(0);
    CHECK_EQ(tx_guard_sweep_begin(), TXG_OK);
    CHECK(tx_guard_sweep_open());
    CHECK_EQ(tx_guard_sweep_begin(), TXG_LOCKED);
    /* the steps: many key-ups, the sweep counted once */
    for (int i = 0; i < 40; i++)
        CHECK_EQ(tx_guard_may_key(TXG_SRC_SWEEP, MHZ(14.15), RADIO_CW, 0), TXG_OK);
    CHECK_EQ(au.hour_n[TXG_SRC_SWEEP], 1);
    /* the band plan still: never a step outside */
    CHECK_EQ(tx_guard_may_key(TXG_SRC_SWEEP, MHZ(13.999), RADIO_CW, 0), TXG_OUT_OF_BAND);
    CHECK_EQ(tx_guard_may_key(TXG_SRC_SWEEP, MHZ(14.3505), RADIO_CW, 0), TXG_OUT_OF_BAND);
    CHECK_EQ(tx_guard_may_key(TXG_SRC_SWEEP, MHZ(5.3515), RADIO_CW, 0), TXG_OUT_OF_BAND);
    /* a step: 1 s at most, cut there; the rest go on after the pause */
    CHECK_EQ(tx_guard_may_key(TXG_SRC_SWEEP, MHZ(14.15), RADIO_CW, 0), TXG_OK);
    tx_guard_keyed(1);
    for (ms = 10; tx_guard_elapse(10) == TXG_OK && ms < 5000; ms += 10)
        ;
    CHECK_EQ(ms, 1000);
    tx_guard_keyed(0);
    tx_guard_ptt(0);
    tx_guard_clock(TX_GUARD_TOT_REST_MS);
    /* the power: the sweep's own keying 5 %, everyone else's Max TX Power */
    asked_full = tx_guard_drive_target(t, 100, -1);
    CHECK_EQ(asked_full, tx_guard_drive_of(t, 1));
    CHECK_EQ(tx_guard_may_key(TXG_SRC_SWEEP, MHZ(14.15), RADIO_CW, 0), TXG_OK);
    tx_guard_keyed(1);
    CHECK(tx_guard_sweep_keyed());
    CHECK_EQ(tx_guard_sweep_drive(t), tx_guard_drive_of(t, tx_guard_sweep_ceiling()));
    CHECK_EQ(tx_guard_drive_target(t, 100, -1), asked_full);    /* untouched */
    CHECK_EQ(tx_guard_ceiling(), 1);
    tx_guard_keyed(0);
    CHECK(!tx_guard_sweep_keyed());
    CHECK_EQ(tx_guard_sweep_drive(t), t[0]);
    CHECK_EQ(tx_guard_may_key(TXG_SRC_ASKED, MHZ(14.15), RADIO_CW, 0), TXG_OK);
    tx_guard_keyed(1);
    CHECK(!tx_guard_sweep_keyed());
    CHECK_EQ(tx_guard_sweep_drive(t), t[0]);
    CHECK_EQ(tx_guard_drive_target(t, 100, -1), asked_full);
    CHECK_EQ(tx_guard_drive_target(t, 100, 0xFF), asked_full);
    tx_guard_keyed(0);
    CHECK_EQ(tx_guard_sweep_drive(0), 0);
    /* an SWR trip of the sweep's own: cleared by it, off and let go */
    CHECK_EQ(tx_guard_may_key(TXG_SRC_SWEEP, MHZ(14.15), RADIO_CW, 0), TXG_OK);
    tx_guard_keyed(1);
    for (int i = 0; i < TX_GUARD_TRIP_PASSES; i++)
        tx_guard_swr(tx_guard_gamma_of(80), 400);
    CHECK_EQ(tx_guard_latched(), TXG_HIGH_SWR);
    CHECK_EQ(tx_guard_sweep_clear_swr(), -1);  /* still keyed */
    tx_guard_keyed(0);
    tx_guard_ptt(1);
    CHECK_EQ(tx_guard_sweep_clear_swr(), -1);  /* the PTT held */
    tx_guard_ptt(0);
    CHECK_EQ(tx_guard_sweep_clear_swr(), 0);
    CHECK_EQ(tx_guard_latched(), TXG_OK);
    CHECK_EQ(tx_guard_sweep_clear_swr(), 0);   /* nothing latched */
    /* the interrupt's trip too */
    CHECK_EQ(tx_guard_may_key(TXG_SRC_SWEEP, MHZ(14.15), RADIO_CW, 0), TXG_OK);
    tx_guard_keyed(1);
    for (int i = 0; i < TX_GUARD_FAST_SAMPLES; i++)
        tx_guard_swr_fast(tx_guard_gamma_of(80), 400);
    tx_guard_keyed(0);
    CHECK_EQ(tx_guard_latched(), TXG_HIGH_SWR);
    CHECK_EQ(tx_guard_sweep_clear_swr(), 0);
    CHECK_EQ(tx_guard_latched(), TXG_OK);
    /* anyone else's trip, inside the sweep: stays latched */
    CHECK_EQ(tx_guard_may_key(TXG_SRC_ASKED, MHZ(14.15), RADIO_CW, 0), TXG_OK);
    tx_guard_keyed(1);
    for (int i = 0; i < TX_GUARD_TRIP_PASSES; i++)
        tx_guard_swr(tx_guard_gamma_of(80), 400);
    tx_guard_keyed(0);
    CHECK_EQ(tx_guard_sweep_clear_swr(), -1);
    CHECK_EQ(tx_guard_latched(), TXG_HIGH_SWR);
    CHECK_EQ(tx_guard_clear(), 0);
    /* the watchdog's fault latched: the sweep's trip not cleared either */
    CHECK_EQ(tx_guard_may_key(TXG_SRC_SWEEP, MHZ(14.15), RADIO_CW, 0), TXG_OK);
    tx_guard_keyed(1);
    for (int i = 0; i < TX_GUARD_TRIP_PASSES; i++)
        tx_guard_swr(tx_guard_gamma_of(80), 400);
    for (int i = 0; i < 2 * TX_GUARD_WATCH_TICKS && !tx_guard_watch(); i++)
        ;
    tx_guard_keyed(0);
    CHECK_EQ(tx_guard_sweep_clear_swr(), -1);
    CHECK_EQ(tx_guard_latched(), TXG_FAULT);
    CHECK_EQ(tx_guard_clear(), 0);
    /* the ID: once a sweep */
    CHECK_EQ(tx_guard_may_key(TXG_SRC_SWEEP_ID, MHZ(14.15), RADIO_CW, 0), TXG_OK);
    CHECK_EQ(tx_guard_may_key(TXG_SRC_SWEEP_ID, MHZ(14.15), RADIO_CW, 0), TXG_LOCKED);
    /* closed: its sources refused, its trip no longer its to clear */
    tx_guard_sweep_end();
    CHECK(!tx_guard_sweep_open());
    CHECK_EQ(tx_guard_may_key(TXG_SRC_SWEEP, MHZ(14.15), RADIO_CW, 0), TXG_LOCKED);
    CHECK_EQ(tx_guard_sweep_clear_swr(), -1);
    /* the rest, from its end; then the hour's sweeps */
    CHECK_EQ(tx_guard_sweep_begin(), TXG_TOO_SOON);
    tx_guard_clock(tx_guard_rules[TXG_SRC_SWEEP].gap_s * 1000u - 10);
    CHECK_EQ(tx_guard_sweep_begin(), TXG_TOO_SOON);
    tx_guard_clock(10);
    for (int i = 1; i < tx_guard_rules[TXG_SRC_SWEEP].per_hour; i++) {
        tx_guard_operator();
        CHECK_EQ(tx_guard_sweep_begin(), TXG_OK);
        tx_guard_sweep_end();
        tx_guard_clock(tx_guard_rules[TXG_SRC_SWEEP].gap_s * 1000u);
    }
    tx_guard_operator();
    CHECK_EQ(tx_guard_sweep_begin(), TXG_BUDGET);
    tx_guard_clock(3600000);
    tx_guard_operator();
    CHECK_EQ(tx_guard_sweep_begin(), TXG_OK);
    tx_guard_sweep_end();
    tx_guard_init();
}

/* FT4 (app/ft8_tx.c): its own limits, automatic; 105 symbols of 48 ms
 * (5.04 s) in a 7.5 s cycle, in every other cycle at most */
static void ft4_source(void)
{
    const struct tx_guard_rule *r = &tx_guard_rules[TXG_SRC_FT4];

    CHECK(TXG_SRC_FT4 > TXG_SRC_HELL && TXG_SRC_FT4 < TXG_SRC_N);
    CHECK(TXG_SRC_AUTOMATIC(TXG_SRC_FT4));
    CHECK(r->key_s * 1000 > 5040 + 800);        /* the symbols and radio.c's tail */
    CHECK(r->key_s * 1000 < 2 * 7500);          /* never into our next turn */
    CHECK(r->per_hour >= 240 && r->per_hour <= 250);    /* every other cycle all hour, no more */
    CHECK(r->gap_s >= 7 && r->gap_s < 15);      /* a cycle free between, and the next turn still ours */
    CHECK_EQ(tx_guard_ask_max(TXG_SRC_FT4), 30);
}

/* SSTV send (app/sstv_tx.c): one picture a press, up to Martin M1's 115.2 s:
 * its own ask cap above radio.c's 30 s, as WSPR's, and few an hour */
static void sstv_source(void)
{
    const struct tx_guard_rule *r = &tx_guard_rules[TXG_SRC_SSTV];

    CHECK(TXG_SRC_SSTV > TXG_SRC_FT4 && TXG_SRC_SSTV < TXG_SRC_N);
    CHECK(TXG_SRC_AUTOMATIC(TXG_SRC_SSTV));
    CHECK(r->key_s * 1000 > 115200 + 800 && r->key_s <= 120);  /* Martin M1 whole, radio.c's tail; 2 min at most */
    CHECK(r->per_hour > 0 && r->per_hour <= 10);
    CHECK(r->gap_s >= 1 && r->gap_s <= 5);      /* a press a picture: no long wait (Bruce, 2026-12-30; it was 4 min) */
    CHECK(r->per_hour * r->key_s <= 3600 / 3);  /* a third of the hour at most */

    /* the page just opened, a press: sent; one more 5 s after it; the
     * hour's budget still ends them */
    tx_guard_init();
    tx_guard_set_enabled(1);
    for (int i = 0; i < r->per_hour; i++) {
        tx_guard_clock(5000);
        tx_guard_operator();
        CHECK_EQ(tx_guard_may_key(TXG_SRC_SSTV, 14230000u, RADIO_USB, 0), TXG_OK);
        tx_guard_keyed(1);
        tx_guard_keyed(0);
    }
    tx_guard_clock(5000);
    tx_guard_operator();
    CHECK_EQ(tx_guard_may_key(TXG_SRC_SSTV, 14230000u, RADIO_USB, 0), TXG_BUDGET);
    tx_guard_init();
}

/* JT65 (app/ft8_tx.c): its own limits, automatic; 126 symbols of
 * 4096/11025 s (46.8 s) from 1 s into the minute, every other minute at
 * most: its own ask cap above radio.c's 30 s, inside the minute */
static void jt65_source(void)
{
    const struct tx_guard_rule *r = &tx_guard_rules[TXG_SRC_JT65];

    CHECK(TXG_SRC_JT65 > TXG_SRC_SSTV && TXG_SRC_JT65 < TXG_SRC_N);
    CHECK(TXG_SRC_AUTOMATIC(TXG_SRC_JT65));
    CHECK(r->key_s * 1000 > 46811 + 800);       /* the symbols and radio.c's tail */
    CHECK(r->key_s * 1000 < 60000 - 1000);      /* inside our minute */
    CHECK(r->per_hour > 0 && r->per_hour <= 30);        /* every other minute at most */
    CHECK(r->gap_s >= 60 && r->gap_s < 120);    /* a minute free between, and the next turn still ours */
    CHECK(tx_guard_ask_max(TXG_SRC_JT65) * 1000 > 46811 + 900);
    CHECK(tx_guard_ask_max(TXG_SRC_JT65) <= r->key_s);
}

/* JT9 (apps/weak/jt9_tx.c): as JT65's, 85 symbols of 0.576 s (48.96 s) */
static void jt9_source(void)
{
    const struct tx_guard_rule *r = &tx_guard_rules[TXG_SRC_JT9];

    CHECK(TXG_SRC_AUTOMATIC(TXG_SRC_JT9));
    CHECK(r->key_s * 1000 > 48960 + 900 + 800); /* the symbols, the keying and radio.c's tail */
    CHECK(r->key_s * 1000 < 60000 - 1400);      /* inside our minute, keyed at its latest */
    CHECK(r->per_hour > 0 && r->per_hour <= 30);        /* every other minute at most */
    CHECK(r->gap_s >= 60 && r->gap_s < 120);
    CHECK(tx_guard_ask_max(TXG_SRC_JT9) <= r->key_s);
}

/* Olivia (app/olivia_tx.c): its own limits, automatic like FSK Hell's
 * lines; a 48-character line in 8/250 (16 blocks of 64 symbols at 31.25 a
 * second, 32.8 s, and the fade) needs an ask over radio.c's 30 s */
static void olivia_source(void)
{
    const struct tx_guard_rule *r = &tx_guard_rules[TXG_SRC_OLIVIA];

    CHECK(TXG_SRC_OLIVIA > TXG_SRC_JT65 && TXG_SRC_OLIVIA < TXG_SRC_N);
    CHECK(TXG_SRC_AUTOMATIC(TXG_SRC_OLIVIA));
    CHECK(r->key_s * 1000 > 32768 + 2000);
    CHECK(r->key_s <= 45);
    CHECK(r->per_hour > 0 && r->per_hour <= 30);
    CHECK(r->gap_s >= 3);
    CHECK(tx_guard_ask_max(TXG_SRC_OLIVIA) * 1000 > 32768 + 2000);
    CHECK(tx_guard_ask_max(TXG_SRC_OLIVIA) <= r->key_s);
}

/* JS8 (app/js8_tx.c): its own limits, automatic (frames at slot starts
 * after one touch); Slow's frame (79 symbols of 0.32 s, 25.3 s, from 0.5 s
 * into its slot) inside radio.c's 30 s ask; 4 frames a message on a touch,
 * and Turbo's 6 s slots past its gap */
static void js8_source(void)
{
    const struct tx_guard_rule *r = &tx_guard_rules[TXG_SRC_JS8];

    CHECK(TXG_SRC_JS8 > TXG_SRC_OLIVIA && TXG_SRC_JS8 < TXG_SRC_N);
    CHECK(TXG_SRC_AUTOMATIC(TXG_SRC_JS8));
    CHECK(r->key_s * 1000 > 25280 + 500);
    CHECK(r->key_s <= 30);
    CHECK(r->per_hour > 0 && r->per_hour <= 60);
    CHECK(r->gap_s >= 3 && r->gap_s < 6);
    CHECK_EQ(tx_guard_ask_max(TXG_SRC_JS8), 30);
}

/* D-STAR's DV memory send and automatic reply (app/dv_send.c): their own
 * limits, automatic (the watchdog's operator clock holds them) */
static void dv_sources(void)
{
    const struct tx_guard_rule *m = &tx_guard_rules[TXG_SRC_DVMEM], *r = &tx_guard_rules[TXG_SRC_DVREPLY];

    CHECK(TXG_SRC_DVMEM > TXG_SRC_HELL && TXG_SRC_DVREPLY > TXG_SRC_DVMEM && TXG_SRC_DVREPLY < TXG_SRC_N);
    CHECK(TXG_SRC_AUTOMATIC(TXG_SRC_DVMEM));
    CHECK(TXG_SRC_AUTOMATIC(TXG_SRC_DVREPLY));
    CHECK(m->key_s > 20 && m->key_s <= 30);     /* a 20 s memory and its frames, no more */
    CHECK(m->per_hour > 0 && m->gap_s > 0);
    CHECK(r->key_s > 0 && r->key_s <= 5);       /* a reply is short */
    CHECK(r->per_hour > 0 && r->per_hour <= 10);
    CHECK(r->gap_s >= 30);
    CHECK_EQ(tx_guard_ask_max(TXG_SRC_DVMEM), 30);
    CHECK_EQ(tx_guard_ask_max(TXG_SRC_DVREPLY), 30);
}

/* a D-STAR picture (app/dv_send.c): its own source, two minutes at most; a
 * touch each (dv_send.c), so one after the other as a stock radio sends them,
 * but never on and on with nobody there */
static void picture_source(void)
{
    const struct tx_guard_rule *r = &tx_guard_rules[TXG_SRC_DVPIC];

    CHECK(TXG_SRC_DVPIC > TXG_SRC_VOX && TXG_SRC_DVPIC < TXG_SRC_N);
    CHECK(TXG_SRC_AUTOMATIC(TXG_SRC_DVPIC));
    CHECK(r->key_s > 115 && r->key_s <= 120);
    CHECK(r->per_hour > 0 && r->per_hour <= 60);
    CHECK_EQ(tx_guard_ask_max(TXG_SRC_DVPIC), r->key_s);
    CHECK_EQ(tx_guard_ask_s(TXG_SRC_DVPIC, 500), r->key_s);
    tx_guard_init();
    tx_guard_set_enabled(1);
    tx_guard_operator();
    for (int i = 0; i < r->per_hour; i++) {     /* no wait between them */
        CHECK_EQ(tx_guard_may_key(TXG_SRC_DVPIC, 145500000u, RADIO_DV, 0), TXG_OK);
        tx_guard_keyed(1);
        tx_guard_keyed(0);
    }
    CHECK_EQ(tx_guard_may_key(TXG_SRC_DVPIC, 145500000u, RADIO_DV, 0), TXG_BUDGET);     /* the hour's all used */
    tx_guard_init();
}

/* @src keyed, @held the PTT, for @ms in 10 ms polls: how long it lasted */
static uint32_t lasts(int src, int pressed, int let_go_ms, uint32_t ms)
{
    uint32_t t;

    tx_guard_init();
    tx_guard_set_enabled(1);
    tx_guard_ptt(0);
    tx_guard_operator();
    CHECK_EQ(tx_guard_may_key(src, 145500000u, RADIO_DV, 0), TXG_OK);
    tx_guard_keyed(1);
    for (t = 0; t < ms; t += 10) {
        int held = pressed && t < (uint32_t)let_go_ms;

        tx_guard_ptt(held);
        tx_guard_talk(held);
        if (tx_guard_elapse(10) != TXG_OK)
            break;
    }
    return t + 10;
}

/* voice with a picture (tx_guard_talk): the PTT held lets it go past its
 * own two minutes, to three at most; no other source, no lock, no PTT that
 * is not held */
static void picture_talk(void)
{
    uint32_t own = tx_guard_rules[TXG_SRC_DVPIC].key_s * 1000u;
    uint32_t most = TX_GUARD_PIC_TALK_S * 1000u;

    CHECK(TX_GUARD_PIC_TALK_S <= 180);
    CHECK(TX_GUARD_PIC_TAIL_MS <= 5000);
    CHECK_EQ(lasts(TXG_SRC_DVPIC, 0, 0, 400000), own);
    CHECK_EQ(lasts(TXG_SRC_DVPIC, 1, 400000, 400000), most);
    CHECK_EQ(lasts(TXG_SRC_DVPIC, 1, 30000, 400000), own);     /* let go early: its own again */
    CHECK_EQ(lasts(TXG_SRC_DVPIC, 1, 150000, 400000), 150000 + TX_GUARD_PIC_TAIL_MS);
    CHECK_EQ(lasts(TXG_SRC_DVPIC, 1, (int)most - 1000, 400000), most);  /* the tail not past it either */
    CHECK_EQ(lasts(TXG_SRC_DVREPLY, 1, 400000, 400000), tx_guard_rules[TXG_SRC_DVREPLY].key_s * 1000u);
    CHECK_EQ(tx_guard_talking(), 0);
    /* the time-out timer still the lower of the two */
    tx_guard_init();
    tx_guard_set_enabled(1);
    tx_guard_ptt(0);
    tx_guard_operator();
    tx_guard_set_tot(1);
    CHECK_EQ(tx_guard_left_ms(), 0);
    CHECK_EQ(tx_guard_may_key(TXG_SRC_DVPIC, 145500000u, RADIO_DV, 0), TXG_OK);
    tx_guard_keyed(1);
    tx_guard_talk(1);                           /* the PTT not held */
    CHECK_EQ(tx_guard_talking(), 0);
    tx_guard_ptt(1);
    tx_guard_talk(1);
    CHECK_EQ(tx_guard_talking(), 1);
    CHECK_EQ(tx_guard_left_ms(), 60000);
    CHECK_EQ(tx_guard_elapse(59990), TXG_OK);
    CHECK_EQ(tx_guard_left_ms(), 10);
    CHECK_EQ(tx_guard_elapse(10), TXG_TIME_OUT);
    CHECK_EQ(tx_guard_left_ms(), 0);
    tx_guard_keyed(0);
    CHECK_EQ(tx_guard_talking(), 0);
    /* PTT Lock; held since the start; nothing kept for the next one */
    tx_guard_init();
    tx_guard_set_enabled(1);
    tx_guard_ptt(0);
    tx_guard_operator();
    CHECK_EQ(tx_guard_may_key(TXG_SRC_DVPIC, 145500000u, RADIO_DV, 0), TXG_OK);
    tx_guard_keyed(1);
    tx_guard_ptt(1);
    tx_guard_set_ptt_lock(1);
    tx_guard_talk(1);
    CHECK_EQ(tx_guard_talking(), 0);
    tx_guard_set_ptt_lock(0);
    tx_guard_talk(1);
    CHECK_EQ(tx_guard_talking(), 1);
    tx_guard_elapse(150000);
    tx_guard_keyed(0);
    tx_guard_ptt(0);
    tx_guard_operator();
    CHECK_EQ(tx_guard_may_key(TXG_SRC_DVPIC, 145500000u, RADIO_DV, 0), TXG_OK);
    tx_guard_keyed(1);
    CHECK_EQ(tx_guard_talking(), 0);
    CHECK_EQ(tx_guard_left_ms(), own);
    tx_guard_init();
    tx_guard_set_enabled(1);
    st.ptt_told = 0;                            /* as at power-on */
    tx_guard_ptt(1);                            /* held when first told: nobody pressed it */
    tx_guard_operator();
    CHECK_EQ(tx_guard_may_key(TXG_SRC_DVPIC, 145500000u, RADIO_DV, 0), TXG_OK);
    tx_guard_keyed(1);
    tx_guard_talk(1);
    CHECK_EQ(tx_guard_talking(), 0);
    tx_guard_init();
}

/* whose transmission is keyed: as granted, -1 while not keyed */
static void keyed_src(void)
{
    tx_guard_init();
    tx_guard_set_enabled(1);
    CHECK_EQ(tx_guard_keyed_src(), -1);
    tx_guard_operator();
    CHECK_EQ(tx_guard_may_key(TXG_SRC_DVREPLY, 145500000u, RADIO_DV, 0), TXG_OK);
    CHECK_EQ(tx_guard_keyed_src(), -1);         /* granted, not keyed yet */
    tx_guard_keyed(1);
    CHECK_EQ(tx_guard_keyed_src(), TXG_SRC_DVREPLY);
    tx_guard_keyed(0);
    CHECK_EQ(tx_guard_keyed_src(), -1);
    tx_guard_set_ptt_lock(0);                   /* on at every start */
    CHECK_EQ(tx_guard_may_key(TXG_SRC_MIC, 145500000u, RADIO_DV, 0), TXG_OK);
    tx_guard_keyed(1);
    CHECK_EQ(tx_guard_keyed_src(), TXG_SRC_MIC);
    tx_guard_keyed(0);
    tx_guard_init();
}

/* Feld Hell (app/feld_tx.c): its own limits, automatic, a line at a
 * time like RTTY, PSK and FSK Hell; its own source, so its counts are not
 * FSK Hell's */
static void feld_source(void)
{
    const struct tx_guard_rule *r = &tx_guard_rules[TXG_SRC_FELD];

    CHECK(TXG_SRC_FELD > TXG_SRC_HELL && TXG_SRC_FELD < TXG_SRC_N);
    CHECK(TXG_SRC_AUTOMATIC(TXG_SRC_FELD));
    CHECK_EQ(r->key_s, 31);             /* radio.c asks 30 at most */
    CHECK(r->per_hour > 0 && r->per_hour <= 30);
    CHECK(r->gap_s > 0);
    CHECK_EQ(tx_guard_ask_max(TXG_SRC_FELD), 30);
}

/* DTMF send (app/dtmf_tx.c): its own limits, automatic (the program
 * keys it), one code a SEND: its key-down just over the slowest, longest
 * code, and no more */
static void dtmf_source(void)
{
    const struct tx_guard_rule *r = &tx_guard_rules[TXG_SRC_DTMF];

    CHECK(TXG_SRC_DTMF > TXG_SRC_FELD && TXG_SRC_DTMF < TXG_SRC_N);
    CHECK(TXG_SRC_AUTOMATIC(TXG_SRC_DTMF));
    CHECK(r->key_s >= 25 && r->key_s < TX_GUARD_ASK_MAX_S);    /* 24.4 s at most; under the console's 31 */
    CHECK(r->per_hour > 0 && r->per_hour <= 30);
    CHECK(r->gap_s > 0);
    CHECK_EQ(tx_guard_ask_max(TXG_SRC_DTMF), 30);
}

/* voice memory SEND (app/vmem_send.c): its own limits, automatic (the
 * program keys it), one clip a SEND: its key-down just over the longest
 * clip, and no more */
static void vmem_source(void)
{
    const struct tx_guard_rule *r = &tx_guard_rules[TXG_SRC_VMEM];

    CHECK(TXG_SRC_VMEM > TXG_SRC_DTMF && TXG_SRC_VMEM < TXG_SRC_N);
    CHECK(TXG_SRC_AUTOMATIC(TXG_SRC_VMEM));
    CHECK(r->key_s >= 21 && r->key_s < TX_GUARD_ASK_MAX_S);    /* VMEM_SECONDS 20 and its edges */
    CHECK(r->per_hour > 0 && r->per_hour <= 60);
    CHECK(r->gap_s > 0);
    CHECK_EQ(tx_guard_ask_max(TXG_SRC_VMEM), 30);
}

/* ARDOP (app/ardop_tx.c): its own limits, automatic (the session keys
 * each frame), many short frames: a key-down just over the longest frame,
 * a busy hour */
static void ardop_source(void)
{
    const struct tx_guard_rule *r = &tx_guard_rules[TXG_SRC_ARDOP];

    CHECK(TXG_SRC_ARDOP > TXG_SRC_VMEM && TXG_SRC_ARDOP < TXG_SRC_N);
    CHECK(TXG_SRC_AUTOMATIC(TXG_SRC_ARDOP));
    CHECK(r->key_s >= 7 && r->key_s <= 10);     /* the longest frame, 6 s, and its edges */
    CHECK(r->per_hour > 0 && r->per_hour <= 60);  /* as every automatic source, outside a session */
    CHECK(r->gap_s > 0);
    CHECK_EQ(tx_guard_ask_max(TXG_SRC_ARDOP), 30);
}

/* the frame at TXG_SRC_ARDOP's gap after the last, a touch first when
 * @touch */
static int ardop_frame(int touch)
{
    tx_guard_clock(tx_guard_rules[TXG_SRC_ARDOP].gap_s * 1000u);
    if (touch)
        tx_guard_operator();
    return tx_guard_may_key(TXG_SRC_ARDOP, MHZ(14.105), RADIO_USB, 1);
}

/* ARDOP's one exception (tx_guard.h): 240 frames an hour, only in an ARQ
 * session the operator started by a touch; 60 otherwise */
static void ardop_session(void)
{
    int n, tries, hour;

    /* no session: 60, then the budget */
    tx_guard_init();
    for (n = 0; n < 300 && ardop_frame(1) == TXG_OK; n++)
        ;
    CHECK_EQ(n, 60);
    CHECK_EQ(ardop_frame(1), TXG_BUDGET);
    tx_guard_auto_used(TXG_SRC_ARDOP, &tries, &hour);
    CHECK_EQ(hour, 60);
    CHECK_EQ(tries, 0);                 /* the touch before the refused one */

    /* a session needs Transmit ON and a hand on the panel just now */
    tx_guard_init();
    tx_guard_set_enabled(0);
    tx_guard_operator();
    CHECK_EQ(tx_guard_ardop_session(1), TXG_TX_OFF);
    CHECK(!tx_guard_ardop_in_session());
    tx_guard_set_enabled(1);
    tx_guard_clock(TX_GUARD_ARDOP_TOUCH_MS + 10);
    CHECK_EQ(tx_guard_ardop_session(1), TXG_NO_OPERATOR);
    CHECK(!tx_guard_ardop_in_session());
    CHECK_EQ(tx_guard_per_hour(TXG_SRC_ARDOP), 60);

    /* in the operator's session: 240 frames an hour, then the budget */
    tx_guard_operator();
    CHECK_EQ(tx_guard_ardop_session(1), TXG_OK);
    for (n = 0; n < 300 && ardop_frame(1) == TXG_OK; n++)
        ;
    CHECK_EQ(n, 240);
    CHECK_EQ(ardop_frame(1), TXG_BUDGET);
    /* each still cut at 9 s */
    tx_guard_init();
    tx_guard_operator();
    CHECK_EQ(tx_guard_ardop_session(1), TXG_OK);
    CHECK_EQ(ardop_frame(1), TXG_OK);
    tx_guard_keyed(1);
    CHECK_EQ(tx_guard_elapse(8999), TXG_OK);
    CHECK_EQ(tx_guard_elapse(2), TXG_TIME_OUT);
    tx_guard_keyed(0);
    /* nothing heard and no touch: the hour's budget alone (ardop's own ARQ
     * time-out, 120 s with nothing heard, ends the session: crates/ardop) */
    tx_guard_init();
    tx_guard_operator();
    CHECK_EQ(tx_guard_ardop_session(1), TXG_OK);
    for (n = 0; n < 300 && ardop_frame(0) == TXG_OK; n++)
        ;
    CHECK_EQ(n, 240);
    CHECK_EQ(ardop_frame(0), TXG_BUDGET);

    /* the session over: 60 again, the frames already sent counted */
    tx_guard_init();
    tx_guard_operator();
    CHECK_EQ(tx_guard_ardop_session(1), TXG_OK);
    for (n = 0; n < 100; n++)
        CHECK_EQ(ardop_frame(1), TXG_OK);
    CHECK_EQ(tx_guard_ardop_session(0), TXG_OK);
    CHECK(!tx_guard_ardop_in_session());
    CHECK_EQ(ardop_frame(1), TXG_BUDGET);
    /* ended by Transmit OFF (and not back by itself when ON again) */
    tx_guard_init();
    tx_guard_operator();
    CHECK_EQ(tx_guard_ardop_session(1), TXG_OK);
    tx_guard_set_enabled(0);
    tx_guard_set_enabled(1);
    CHECK(!tx_guard_ardop_in_session());
    /* ended by itself: no ARDOP key-up for TX_GUARD_ARDOP_SESSION_IDLE_MS */
    tx_guard_init();
    tx_guard_operator();
    CHECK_EQ(tx_guard_ardop_session(1), TXG_OK);
    tx_guard_clock(TX_GUARD_ARDOP_SESSION_IDLE_MS / 2);
    tx_guard_operator();
    CHECK_EQ(ardop_frame(1), TXG_OK);
    tx_guard_clock(TX_GUARD_ARDOP_SESSION_IDLE_MS - 1000);
    CHECK(tx_guard_ardop_in_session());  /* the key-up kept it alive */
    tx_guard_clock(1000);
    CHECK(!tx_guard_ardop_in_session());
    /* the session's limit is ARDOP's alone: PSK in a session still 30 */
    tx_guard_init();
    tx_guard_operator();
    CHECK_EQ(tx_guard_ardop_session(1), TXG_OK);
    for (n = 0; n < 100; n++) {
        tx_guard_clock(tx_guard_rules[TXG_SRC_PSK].gap_s * 1000u);
        tx_guard_operator();
        if (tx_guard_may_key(TXG_SRC_PSK, FT8_HZ, RADIO_USB, 1) != TXG_OK)
            break;
    }
    CHECK_EQ(n, 30);
    /* the read-only counts: the operator's own sources and nonsense, 0 */
    tx_guard_auto_used(TXG_SRC_MIC, &tries, &hour);
    CHECK_EQ(tries + hour, 0);
    tx_guard_auto_used(TXG_SRC_N, &tries, &hour);
    CHECK_EQ(tries + hour, 0);
    tx_guard_auto_used(-1, 0, 0);
    tx_guard_init();
}

/* the PC TX frame (CAT PTT) at TXG_SRC_USBAUDIO's gap plus @gap_ms, a
 * touch first when @touch */
static int pctx_frame(int touch, uint32_t gap_ms)
{
    tx_guard_clock(tx_guard_rules[TXG_SRC_USBAUDIO].gap_s * 1000u + gap_ms);
    if (touch)
        tx_guard_operator();
    return tx_guard_may_key(TXG_SRC_USBAUDIO, MHZ(14.105), RADIO_USB, 1);
}

/* PC TX's exception (tx_guard.h): 240 key-ups an hour, only
 * in a CAT session the operator started by a touch; 60
 * otherwise. Frames 14 s apart: 240 fit in the hour (56 minutes), the
 * operator-idle stop is held off by a touch every 8.4 minutes (it still
 * holds) */
static int pctx_hour(int touch_each, int n_max)
{
    int n;

    for (n = 0; n < n_max; n++) {
        if (pctx_frame(touch_each, 13000) != TXG_OK)
            break;
    }
    return n;
}

static void pctx_session(void)
{
    int n, tries, hour;

    CHECK(TXG_SRC_AUTOMATIC(TXG_SRC_USBAUDIO));
    CHECK_EQ(tx_guard_rules[TXG_SRC_USBAUDIO].key_s, 31);
    CHECK_EQ(tx_guard_rules[TXG_SRC_USBAUDIO].per_hour, 60);
    CHECK_EQ(tx_guard_rules[TXG_SRC_USBAUDIO].gap_s, 1);

    /* no session, touched each or not: 60, then the budget */
    for (int touch = 0; touch < 2; touch++) {
        tx_guard_init();
        CHECK_EQ(pctx_hour(touch, 300), 60);
        CHECK_EQ(pctx_frame(touch, 0), TXG_BUDGET);
    }

    /* a session needs Transmit ON and a hand on the panel just now */
    tx_guard_init();
    tx_guard_set_enabled(0);
    tx_guard_operator();
    CHECK_EQ(tx_guard_pctx_session(1), TXG_TX_OFF);
    CHECK(!tx_guard_pctx_in_session());
    tx_guard_set_enabled(1);
    tx_guard_clock(TX_GUARD_PCTX_TOUCH_MS + 10);
    CHECK_EQ(tx_guard_pctx_session(1), TXG_NO_OPERATOR);
    CHECK(!tx_guard_pctx_in_session());
    CHECK_EQ(tx_guard_per_hour(TXG_SRC_USBAUDIO), 60);

    /* in the session, no touch a frame: 240 in the hour, the 241st refused */
    tx_guard_operator();
    CHECK_EQ(tx_guard_pctx_session(1), TXG_OK);
    CHECK_EQ(pctx_hour(0, 300), 240);
    CHECK_EQ(pctx_frame(0, 0), TXG_BUDGET);
    tx_guard_auto_used(TXG_SRC_USBAUDIO, &tries, &hour);
    CHECK_EQ(hour, 240);
    /* each still cut at 31 s */
    tx_guard_init();
    tx_guard_operator();
    CHECK_EQ(tx_guard_pctx_session(1), TXG_OK);
    CHECK_EQ(pctx_frame(0, 0), TXG_OK);
    tx_guard_keyed(1);
    CHECK_EQ(tx_guard_elapse(30999), TXG_OK);
    CHECK_EQ(tx_guard_elapse(2), TXG_TIME_OUT);
    tx_guard_keyed(0);
    /* the gap holds in a session */
    tx_guard_init();
    tx_guard_operator();
    CHECK_EQ(tx_guard_pctx_session(1), TXG_OK);
    CHECK_EQ(pctx_frame(0, 0), TXG_OK);
    CHECK_EQ(tx_guard_may_key(TXG_SRC_USBAUDIO, MHZ(14.105), RADIO_USB, 1), TXG_TOO_SOON);
    /* and the band plan */
    tx_guard_init();
    tx_guard_operator();
    CHECK_EQ(tx_guard_pctx_session(1), TXG_OK);
    CHECK_EQ(tx_guard_may_key(TXG_SRC_USBAUDIO, MHZ(14.400), RADIO_USB, 1), TXG_OUT_OF_BAND);

    /* the session over (CAT OFF): 60 again, frames counted */
    tx_guard_init();
    tx_guard_operator();
    CHECK_EQ(tx_guard_pctx_session(1), TXG_OK);
    for (n = 0; n < 100; n++)
        CHECK_EQ(pctx_frame(0, 0), TXG_OK);
    CHECK_EQ(tx_guard_pctx_session(0), TXG_OK);
    CHECK(!tx_guard_pctx_in_session());
    CHECK_EQ(pctx_frame(1, 0), TXG_BUDGET);
    /* ended by Transmit OFF (and not back by itself when ON again) */
    tx_guard_init();
    tx_guard_operator();
    CHECK_EQ(tx_guard_pctx_session(1), TXG_OK);
    tx_guard_set_enabled(0);
    tx_guard_set_enabled(1);
    CHECK(!tx_guard_pctx_in_session());
    /* ended by itself: no PC TX key-up for TX_GUARD_PCTX_SESSION_IDLE_MS */
    tx_guard_init();
    tx_guard_operator();
    CHECK_EQ(tx_guard_pctx_session(1), TXG_OK);
    tx_guard_clock(TX_GUARD_PCTX_SESSION_IDLE_MS / 2);
    tx_guard_operator();
    CHECK_EQ(pctx_frame(0, 0), TXG_OK);
    tx_guard_clock(TX_GUARD_PCTX_SESSION_IDLE_MS - 1000);
    CHECK(tx_guard_pctx_in_session());  /* the key-up kept it alive */
    tx_guard_clock(1000);
    CHECK(!tx_guard_pctx_in_session());
    /* the session is PC TX's alone: ARDOP and PSK in it keep their limits */
    tx_guard_init();
    tx_guard_operator();
    CHECK_EQ(tx_guard_pctx_session(1), TXG_OK);
    for (n = 0; n < 100 && ardop_frame(1) == TXG_OK; n++)
        ;
    CHECK_EQ(n, 60);
    tx_guard_init();
    tx_guard_operator();
    CHECK_EQ(tx_guard_pctx_session(1), TXG_OK);
    for (n = 0; n < 50; n++) {
        tx_guard_clock(tx_guard_rules[TXG_SRC_PSK].gap_s * 1000u);
        if (tx_guard_may_key(TXG_SRC_PSK, FT8_HZ, RADIO_USB, 1) != TXG_OK)
            break;
    }
    CHECK_EQ(n, tx_guard_rules[TXG_SRC_PSK].per_hour);
    /* and ARDOP's session does not lift PC TX's limits */
    tx_guard_init();
    tx_guard_operator();
    CHECK_EQ(tx_guard_ardop_session(1), TXG_OK);
    for (n = 0; n < 100 && pctx_frame(0, 0) == TXG_OK; n++)
        ;
    CHECK_EQ(n, 60);
    tx_guard_init();
}

static void ask_caps(void)
{
    for (int s = -2; s <= TXG_SRC_N + 1; s++) {
        int c = tx_guard_ask_max(s);

        if (s == TXG_SRC_WSPR) {
            CHECK(c * 1000 > 110600 + 1000);
            CHECK(c <= tx_guard_rules[TXG_SRC_WSPR].key_s);
        } else if (s == TXG_SRC_SSTV) {
            CHECK(c * 1000 > 115200 + 800);
            CHECK(c <= tx_guard_rules[TXG_SRC_SSTV].key_s);
        } else if (s == TXG_SRC_JT65) {
            CHECK(c * 1000 > 46811 + 900);
            CHECK(c <= tx_guard_rules[TXG_SRC_JT65].key_s);
        } else if (s == TXG_SRC_JT9) {
            CHECK(c * 1000 > 48960 + 900);
            CHECK(c <= tx_guard_rules[TXG_SRC_JT9].key_s);
        } else if (s == TXG_SRC_OLIVIA) {
            CHECK(c * 1000 > 32768 + 2000);
            CHECK(c <= tx_guard_rules[TXG_SRC_OLIVIA].key_s);
        } else if (s == TXG_SRC_DVPIC) {
            CHECK_EQ(c, 120);           /* a picture of 115 s at most */
            CHECK(c <= tx_guard_rules[TXG_SRC_DVPIC].key_s);
        } else if (s == TXG_SRC_HOTSPOT) {
            CHECK_EQ(c, 120);           /* a network call: its 2 min, never past it */
            CHECK(c <= tx_guard_rules[TXG_SRC_HOTSPOT].key_s);
        } else {
            CHECK_EQ(c, 30);
        }
    }
}

/* key-ups of the BBS granted on @hz in @mode until a refusal, each
 * answered, 3 s apart; *@why the refusal */
static int bbs_keyups(uint32_t hz, int mode, int *why)
{
    int n = 0;

    while (n < 300) {
        tx_guard_clock(3000);
        tx_guard_auto_reply(TXG_SRC_BBS);
        *why = tx_guard_may_key(TXG_SRC_BBS, hz, mode, 1);
        if (*why != TXG_OK)
            break;
        n++;
    }
    return n;
}

/* The BBS's hour (Bruce, 2026-12-28): 120 key-ups under AUTO inside the
 * 97.221 segments in FM, 30 everywhere else; one count for both; its
 * gap as before; no other source gains by it. */
static void bbs_auto_hour(void)
{
    const uint32_t bbs_hz = MHZ(145.010);
    int why;

    CHECK_EQ(TX_GUARD_BBS_AUTO_PER_HOUR, 120);
    CHECK_EQ(tx_guard_rules[TXG_SRC_BBS].per_hour, 30);
    /* the operator's own connection (the flag off): 30 */
    tx_guard_init();
    tx_guard_set_enabled(1);
    tx_guard_operator();
    CHECK_EQ(bbs_keyups(bbs_hz, RADIO_FM, &why), 30);
    CHECK_EQ(why, TXG_BUDGET);
    tx_guard_bbs_auto(1);                               /* then AUTO: the rest of 120, not 120 more */
    CHECK_EQ(bbs_keyups(bbs_hz, RADIO_FM, &why), 90);
    CHECK_EQ(why, TXG_BUDGET);
    tx_guard_operator();                                /* a touch does not reset it */
    CHECK_EQ(bbs_keyups(bbs_hz, RADIO_FM, &why), 0);
    CHECK_EQ(why, TXG_BUDGET);
    tx_guard_clock(3600000u);                           /* the hour over */
    CHECK_EQ(bbs_keyups(bbs_hz, RADIO_FM, &why), 120);
    CHECK_EQ(why, TXG_BUDGET);
    /* AUTO off after more than 30: the operator's own waits */
    tx_guard_init();
    tx_guard_set_enabled(1);
    tx_guard_operator();
    tx_guard_bbs_auto(1);
    for (int i = 0; i < 40; i++) {
        tx_guard_clock(3000);
        tx_guard_auto_reply(TXG_SRC_BBS);
        CHECK_EQ(tx_guard_may_key(TXG_SRC_BBS, bbs_hz, RADIO_FM, 1), TXG_OK);
    }
    tx_guard_clock(3000);
    CHECK_EQ(tx_guard_may_key(TXG_SRC_BBS, MHZ(144.39), RADIO_FM, 1), TXG_BUDGET);  /* outside: 30 */
    CHECK_EQ(tx_guard_may_key(TXG_SRC_BBS, MHZ(144.1), RADIO_USB, 1), TXG_BUDGET);  /* not FM: 30 */
    tx_guard_bbs_auto(0);
    CHECK_EQ(tx_guard_may_key(TXG_SRC_BBS, bbs_hz, RADIO_FM, 1), TXG_BUDGET);
    tx_guard_bbs_auto(1);
    CHECK_EQ(tx_guard_may_key(TXG_SRC_BBS, bbs_hz, RADIO_FM, 1), TXG_OK);
    CHECK_EQ(tx_guard_may_key(TXG_SRC_BBS, bbs_hz, RADIO_FM, 1), TXG_TOO_SOON);     /* its gap */
    /* no answer: the hour goes on (AX.25's own N2 ends a dead link) */
    for (int i = 0; i < 6; i++) {
        tx_guard_clock(3000);
        CHECK_EQ(tx_guard_may_key(TXG_SRC_BBS, bbs_hz, RADIO_FM, 1), TXG_OK);
    }
    /* every source's own number unchanged with the flag on */
    for (int s = TXG_SRC_AUTO; s < TXG_SRC_N; s++)
        CHECK_EQ(tx_guard_per_hour(s), tx_guard_rules[s].per_hour);
    /* and another source of 240 an hour stops at 240 with the flag on */
    for (int i = 0; i < 241; i++) {
        tx_guard_clock(3000);
        tx_guard_auto_reply(TXG_SRC_RTTY);
        CHECK_EQ(tx_guard_may_key(TXG_SRC_RTTY, MHZ(14.085), RADIO_USB, 1), i < 240 ? TXG_OK : TXG_BUDGET);
    }
    tx_guard_bbs_auto(0);
    tx_guard_init();
}

/* The unattended hotspot (Bruce, 2026-12-18; app/hs_air.h): the flag is
 * what the page says; it changes no check. With it on or off: Transmit OFF,
 * 60 an hour, 2 min a call, the power cap, and no touch asked for. */
static void hotspot_unattended(void)
{
    const uint32_t hz = MHZ(438.5);
    int n;

    tx_guard_init();
    tx_guard_set_enabled(1);
    tx_guard_set_ptt_lock(0);
    CHECK_EQ(tx_guard_hotspot_unattended_on(), 0);      /* off at every start */
    tx_guard_hotspot_unattended(1);
    CHECK_EQ(tx_guard_hotspot_unattended_on(), 1);
    tx_guard_init();
    CHECK_EQ(tx_guard_hotspot_unattended_on(), 0);
    tx_guard_hotspot_unattended(2);                     /* exactly 1 */
    CHECK_EQ(tx_guard_hotspot_unattended_on(), 0);
    /* touched: it keys (the bench, attended) */
    CHECK_EQ(tx_guard_may_key(TXG_SRC_HOTSPOT, hz, RADIO_DMR, 0), TXG_OK);
    tx_guard_hotspot_unattended(1);
    /* Transmit OFF first, always */
    tx_guard_set_enabled(0);
    CHECK_EQ(tx_guard_may_key(TXG_SRC_HOTSPOT, hz, RADIO_DMR, 0), TXG_TX_OFF);
    tx_guard_set_enabled(1);
    /* the cellular bands: never */
    CHECK(tx_guard_may_key(TXG_SRC_HOTSPOT, MHZ(870.0), RADIO_DMR, 0) != TXG_OK);
    CHECK(tx_guard_may_key(TXG_SRC_HOTSPOT, MHZ(830.0), RADIO_DMR, 0) != TXG_OK);
    /* 60 an hour (1 so far), no call heard on RF: 59 more, then the budget */
    for (n = 1; n < 60; n++)
        CHECK_EQ(tx_guard_may_key(TXG_SRC_HOTSPOT, hz, RADIO_DMR, 0), TXG_OK);
    CHECK_EQ(tx_guard_may_key(TXG_SRC_HOTSPOT, hz, RADIO_DMR, 0), TXG_BUDGET);
    /* the power cap holds whoever keys */
    tx_guard_set_max_power(1);
    CHECK_EQ(tx_guard_power(100), 1);
    tx_guard_set_max_power(100);
    /* an hour on: keys again; a call held past 2 min is a time-out, a cut;
       after the rest it keys again, no touch */
    tx_guard_clock(3600000);
    tx_guard_auto_reply(TXG_SRC_HOTSPOT);
    CHECK_EQ(tx_guard_may_key(TXG_SRC_HOTSPOT, hz, RADIO_DMR, 0), TXG_OK);
    tx_guard_keyed(1);
    CHECK_EQ(tx_guard_keyed_src(), TXG_SRC_HOTSPOT);
    CHECK_EQ(tx_guard_elapse(119000), TXG_OK);
    CHECK_EQ(tx_guard_elapse(1000), TXG_TIME_OUT);
    tx_guard_keyed(0);
    tx_guard_ptt(0);                    /* radio.c each poll: the latch let go */
    tx_guard_clock(60000);
    CHECK_EQ(tx_guard_may_key(TXG_SRC_HOTSPOT, hz, RADIO_DMR, 0), TXG_OK);
    tx_guard_init();
}

/* the frame at TXG_SRC_XARA's gap after the last, a touch first when
 * @touch */
static int xara_frame(int touch)
{
    tx_guard_clock(tx_guard_rules[TXG_SRC_XARA].gap_s * 1000u);
    if (touch)
        tx_guard_operator();
    return tx_guard_may_key(TXG_SRC_XARA, MHZ(14.105), RADIO_USB, 1);
}

/* XARA (XARA.BIN, apps/xara/xara_tx.c): ARDOP's rule and its own session
 * exception (tx_guard.h): 240 an hour only in a session the operator
 * started by a touch, 60 otherwise; 9 s a frame; ARDOP's session is not
 * XARA's */
static void xara_session(void)
{
    const struct tx_guard_rule *r = &tx_guard_rules[TXG_SRC_XARA];
    int n;

    CHECK(TXG_SRC_AUTOMATIC(TXG_SRC_XARA));
    CHECK_EQ(r->key_s, 9);
    CHECK_EQ(r->per_hour, 60);
    CHECK_EQ(r->gap_s, 1);
    CHECK_EQ(tx_guard_ask_max(TXG_SRC_XARA), 30);
    /* no session: 60 */
    tx_guard_init();
    for (n = 0; n < 300 && xara_frame(1) == TXG_OK; n++)
        ;
    CHECK_EQ(n, 60);
    CHECK_EQ(xara_frame(1), TXG_BUDGET);
    /* ARDOP's session does nothing for XARA */
    tx_guard_init();
    tx_guard_operator();
    CHECK_EQ(tx_guard_ardop_session(1), TXG_OK);
    for (n = 0; n < 300 && xara_frame(1) == TXG_OK; n++)
        ;
    CHECK_EQ(n, 60);
    /* a session needs Transmit ON and a touch just now */
    tx_guard_init();
    tx_guard_set_enabled(0);
    tx_guard_operator();
    CHECK_EQ(tx_guard_xara_session(1), TXG_TX_OFF);
    CHECK(!tx_guard_xara_in_session());
    tx_guard_set_enabled(1);
    tx_guard_clock(TX_GUARD_XARA_TOUCH_MS + 10);
    CHECK_EQ(tx_guard_xara_session(1), TXG_NO_OPERATOR);
    CHECK(!tx_guard_xara_in_session());
    /* in the session: 240, then the budget */
    tx_guard_operator();
    CHECK_EQ(tx_guard_xara_session(1), TXG_OK);
    CHECK(!tx_guard_ardop_in_session());
    for (n = 0; n < 300 && xara_frame(1) == TXG_OK; n++)
        ;
    CHECK_EQ(n, 240);
    CHECK_EQ(xara_frame(1), TXG_BUDGET);
    /* each still cut at 9 s */
    tx_guard_init();
    tx_guard_operator();
    CHECK_EQ(tx_guard_xara_session(1), TXG_OK);
    CHECK_EQ(xara_frame(1), TXG_OK);
    tx_guard_keyed(1);
    CHECK_EQ(tx_guard_elapse(8999), TXG_OK);
    CHECK_EQ(tx_guard_elapse(2), TXG_TIME_OUT);
    tx_guard_keyed(0);
    /* nothing heard, no touch: the budget (xara-arq's own retries end it) */
    tx_guard_init();
    tx_guard_operator();
    CHECK_EQ(tx_guard_xara_session(1), TXG_OK);
    for (n = 0; n < 300 && xara_frame(0) == TXG_OK; n++)
        ;
    CHECK_EQ(n, 240);
    CHECK_EQ(xara_frame(0), TXG_BUDGET);
    /* the session over: 60 again, counted */
    tx_guard_init();
    tx_guard_operator();
    CHECK_EQ(tx_guard_xara_session(1), TXG_OK);
    for (n = 0; n < 100; n++)
        CHECK_EQ(xara_frame(1), TXG_OK);
    CHECK_EQ(tx_guard_xara_session(0), TXG_OK);
    CHECK_EQ(xara_frame(1), TXG_BUDGET);
    /* ended by Transmit OFF, and by itself with no frame for 10 minutes */
    tx_guard_init();
    tx_guard_operator();
    CHECK_EQ(tx_guard_xara_session(1), TXG_OK);
    tx_guard_set_enabled(0);
    tx_guard_set_enabled(1);
    CHECK(!tx_guard_xara_in_session());
    tx_guard_operator();
    CHECK_EQ(tx_guard_xara_session(1), TXG_OK);
    tx_guard_clock(TX_GUARD_XARA_SESSION_IDLE_MS);
    CHECK(!tx_guard_xara_in_session());
}

/* The session exceptions are exactly three, each named, each its own
 * source, each 240 an hour and only in a session the operator began by a
 * touch (int16's decision): ARDOP, PC TX via CAT, XARA. A fourth, or one
 * renamed or moved to another source, fails here. */
static void named_exceptions(void)
{
    static const char *const names[] = { "ARDOP", "PC TX via CAT", "XARA" };
    static const int srcs[] = { TXG_SRC_ARDOP, TXG_SRC_USBAUDIO, TXG_SRC_XARA };
    int with = 0;

    CHECK_EQ(TXG_EXC_N, 3);
    for (int i = 0; i < TXG_EXC_N; i++) {
        CHECK_STR(tx_guard_exceptions[i].name, names[i]);
        CHECK_EQ(tx_guard_exceptions[i].src, srcs[i]);
        CHECK_EQ(tx_guard_exceptions[i].per_hour, 240);
        CHECK(TXG_SRC_AUTOMATIC(tx_guard_exceptions[i].src));
        CHECK(tx_guard_exceptions[i].touch_ms > 0 && tx_guard_exceptions[i].touch_ms <= 3000);
        CHECK(tx_guard_exceptions[i].idle_ms > 0 && tx_guard_exceptions[i].idle_ms <= 600000u);
        CHECK_EQ(tx_guard_exception_of(srcs[i]), i);
    }
    for (int s = -1; s <= TXG_SRC_N; s++)
        with += tx_guard_exception_of(s) >= 0;
    CHECK_EQ(with, 3);                  /* no other source has one */
    /* none of them without its session, even touched and Transmit ON */
    tx_guard_init();
    tx_guard_set_enabled(1);
    tx_guard_operator();
    for (int i = 0; i < TXG_EXC_N; i++) {
        CHECK_EQ(tx_guard_per_hour(srcs[i]), tx_guard_rules[srcs[i]].per_hour);
        CHECK(tx_guard_per_hour(srcs[i]) <= 60);
    }
    /* nor begun without a touch just now */
    tx_guard_clock(3010);
    CHECK_EQ(tx_guard_ardop_session(1), TXG_NO_OPERATOR);
    CHECK_EQ(tx_guard_pctx_session(1), TXG_NO_OPERATOR);
    CHECK_EQ(tx_guard_xara_session(1), TXG_NO_OPERATOR);
    for (int i = 0; i < TXG_EXC_N; i++)
        CHECK_EQ(tx_guard_per_hour(srcs[i]), tx_guard_rules[srcs[i]].per_hour);
    tx_guard_init();
}

/* -------------------------------------------- the UK, EU and narrowest plans
 *
 * Written out from their sources (tx_guard.h), not from the tables under
 * test: the UK's from Ofcom's Full licence, Schedule 1 Table C (OFW611,
 * 2024-02-21) with the stock UK plan 2; Europe's common from ERC Report
 * 25's ECA table with the stock European plans 0 and 2 (#225); the narrowest
 * computed below from the US, UK and EU lists here and the stock plan 4. */
struct span {
    uint32_t lo, hi;
};
static const struct span law_uk[] = {
    { 1810000, 2000000 }, { 3500000, 3800000 }, { 7000000, 7200000 },
    { 10100000, 10150000 }, { 14000000, 14350000 }, { 18068000, 18168000 },
    { 21000000, 21450000 }, { 24890000, 24990000 }, { 28000000, 29700000 },
    { 50000000, 52000000 }, { 70000000, 70500000 },           /* 4 m: locked, four_metres() */
    { 144000000, 146000000 },
    { 430000000, 431000000 }, { 432000000, 440000000 },       /* not 431-432 (Charing Cross) */
};
static const struct span law_eu[] = {
    { 1810000, 1850000 }, { 3500000, 3800000 }, { 7000000, 7200000 },
    { 10100000, 10150000 }, { 14000000, 14350000 }, { 18068000, 18168000 },
    { 21000000, 21450000 }, { 24890000, 24990000 }, { 28000000, 29700000 },
    { 50000000, 52000000 }, { 144000000, 146000000 }, { 430000000, 440000000 },
};
#define N_SPANS(a) ((int)(sizeof a / sizeof a[0]))

/* The stock IC-705's own transmit plans (docs/cloud/civ-safety.md, from
 * sq6emm's FREQUENCY_RANGES.md): HF from 10 MHz up the same in all five */
static const struct span stock_hf[] = {
    { 10100000, 10150000 }, { 14000000, 14350000 }, { 18068000, 18168000 },
    { 21000000, 21450000 }, { 24890000, 24990000 }, { 28000000, 29700000 },
};
static const struct span stock[5][8] = {
    /* 0 Europe */
    { { 1800000, 2000000 }, { 3500000, 4000000 }, { 5255000, 5405000 }, { 7000000, 7300000 },
      { 50000000, 54000000 }, { 144000000, 146000000 }, { 430000000, 440000000 }, { 0, 0 } },
    /* 1 USA */
    { { 1800000, 2000000 }, { 3500000, 4000000 }, { 5255000, 5405000 }, { 7000000, 7300000 },
      { 50000000, 54000000 }, { 144000000, 148000000 }, { 430000000, 450000000 }, { 0, 0 } },
    /* 2 UK / Europe with 4 m */
    { { 1810000, 2000000 }, { 3500000, 3800000 }, { 5255000, 5405000 }, { 7000000, 7200000 },
      { 50000000, 52000000 }, { 70000000, 70500000 }, { 144000000, 146000000 }, { 430000000, 440000000 } },
    /* 3 UK */
    { { 1810000, 1850000 }, { 3500000, 3800000 }, { 5255000, 5405000 }, { 7000000, 7200000 },
      { 50000000, 52000000 }, { 70150000, 70250000 }, { 144000000, 146000000 }, { 430000000, 440000000 } },
    /* 4 restrictive (Region 1) */
    { { 1800000, 1825000 }, { 3500000, 3540000 }, { 7000000, 7100000 }, { 50000000, 54000000 },
      { 144000000, 147000000 }, { 430000000, 440000000 }, { 0, 0 }, { 0, 0 } },
};

static int in_stock(int plan, uint32_t lo, uint32_t hi)
{
    for (int i = 0; i < N_SPANS(stock_hf); i++)
        if (lo >= stock_hf[i].lo && hi <= stock_hf[i].hi)
            return 1;
    for (int i = 0; i < 8; i++)
        if (stock[plan][i].hi && lo >= stock[plan][i].lo && hi <= stock[plan][i].hi)
            return 1;
    return 0;
}

/* @a AND @b into @out (sorted, inclusive edges; a point-wide overlap is
 * not a band): how many */
static int intersect(const struct span *a, int na, const struct span *b, int nb, struct span *out)
{
    int n = 0;

    for (int i = 0; i < na; i++)
        for (int j = 0; j < nb; j++) {
            uint32_t lo = a[i].lo > b[j].lo ? a[i].lo : b[j].lo;
            uint32_t hi = a[i].hi < b[j].hi ? a[i].hi : b[j].hi;

            if (lo < hi)
                out[n++] = (struct span){ lo, hi };
        }
    return n;
}

/* @r chosen (from the USB console, Transmit OFF): its edges +-1 Hz, a
 * keyed carrier's width inside each, the middle in every mode that fits */
static void plan_edges(int r, const struct span *law, int n)
{
    int nb;

    tx_guard_init();
    tx_guard_set_enabled(0);
    CHECK_EQ(tx_guard_set_region(r, 1), 0);
    CHECK_EQ(tx_guard_region(), r);
    CHECK(tx_guard_plan(r, &nb) != 0);
    CHECK_EQ(nb, n);
    /* 4 m's edges through the bench path while locked (four_metres() has
       the lock itself); every other band as before */
    if (!TX_GUARD_4M_CHECKED)
        CHECK_EQ(tx_guard_bench4m(1, 1), 0);
    for (int i = 0; i < n; i++) {
        int m60 = law[i].lo > 5250000 && law[i].hi < 5450000;

        /* 60 m has a rule of its own (test_tx_60m.c: every edge, mode and
           source), and is locked: here the edges, and that nothing keys */
        CHECK_EQ(ok(law[i].lo + 1000, RADIO_CW), !m60);
        CHECK(!ok(law[i].lo + 999, RADIO_CW));
        CHECK_EQ(ok(law[i].hi - 1000, RADIO_CW), !m60);
        CHECK(!ok(law[i].hi - 999, RADIO_CW));
        CHECK(tx_guard_band_of(law[i].lo, law[i].hi) >= 0);
        CHECK(tx_guard_band_of(law[i].lo, law[i].lo) >= 0);
        CHECK(tx_guard_band_of(law[i].hi, law[i].hi) >= 0);
        CHECK_EQ(tx_guard_band_of(law[i].lo - 1, law[i].lo - 1), -1);
        CHECK_EQ(tx_guard_band_of(law[i].hi + 1, law[i].hi + 1), -1);
        CHECK_EQ(tx_guard_band_of(law[i].lo - 1, law[i].lo + 10), -1);
        CHECK_EQ(tx_guard_band_of(law[i].hi - 10, law[i].hi + 1), -1);
        for (int m = RADIO_LSB; m < RADIO_MODES; m++) {
            int32_t lo, hi;
            uint32_t mid = law[i].lo / 2 + law[i].hi / 2;

            if (tx_guard_emission(m, 0, mid, &lo, &hi))
                continue;
            CHECK_EQ(ok(mid, m), !m60 && mid - law[i].lo >= (uint32_t)-lo && law[i].hi - mid >= (uint32_t)hi);
        }
    }
    tx_guard_init();
}

/* Canada's, typed from RBR-4 Issue 3's Schedule I (kHz there below 1.8 MHz,
 * MHz above) by hand, apart from tx_guard.c's: 1.25 m not in it. 60 m's
 * channels are 2.8 kHz round their centre, 5332, 5348, 5373, 5405 kHz */
static const struct span law_ca[] = {
    { 1800000, 2000000 },     { 3500000, 4000000 },
    { 5330600, 5333400 },     { 5346600, 5349400 },     { 5351500, 5366500 },     { 5371600, 5374400 },
    { 5403600, 5406400 },     { 7000000, 7300000 },     { 10100000, 10150000 },
    { 14000000, 14350000 },   { 18068000, 18168000 },   { 21000000, 21450000 },   { 24890000, 24990000 },
    { 28000000, 29700000 },   { 50000000, 54000000 },   { 144000000, 148000000 }, { 430000000, 450000000 },
};

/* #225: a Canadian radio on the narrowest plan is refused 146.52; on
 * Canada's it is not, and it gets nothing that is US law only: no 630 m, no
 * automatic control, no 1.25 m (and no 60 m: locked, #299); to the US plan
 * only as any widening, and since 60 m from it too: neither is in the other */
static void canada(void)
{
    tx_guard_init();
    tx_guard_set_enabled(0);
    tx_guard_set_radio_plan(TXG_REGION_NARROW);
    CHECK(!ok(146520000, RADIO_FM));
    CHECK_EQ(tx_guard_set_region(TXG_REGION_CA, 0), -1);        /* wider: not from the screen */
    CHECK_EQ(tx_guard_set_region(TXG_REGION_CA, 1), 0);
    CHECK(ok(146520000, RADIO_FM) && ok(445000000, RADIO_FM) && ok(3900000, RADIO_CW) && ok(1805000, RADIO_CW));
    CHECK(!ok(5358500, RADIO_USB) && !ok(5332000, RADIO_USB) && !ok(223500000, RADIO_FM) && !ok(475000, RADIO_CW));
    CHECK(!ok(429900000, RADIO_FM) && !ok(148100000, RADIO_FM) && !ok(70200000, RADIO_FM));
    tx_guard_set_enabled(1);
    CHECK_EQ(tx_guard_auto_digital(145050000, RADIO_FM), TXG_AUTO_REGION);
    CHECK(!tx_guard_plan_within(TXG_REGION_US, TXG_REGION_CA));
    CHECK(!tx_guard_plan_within(TXG_REGION_CA, TXG_REGION_US));
    CHECK_EQ(tx_guard_set_region(TXG_REGION_US, 0), -1);        /* 630 m and 97.221 come with it */
    CHECK_EQ(tx_guard_set_region(TXG_REGION_US, 1), -1);
    CHECK_EQ(tx_guard_region(), TXG_REGION_CA);
    tx_guard_init();
}

/* #225: the owner's own country from the screen, only with Transmit OFF,
 * never on a J radio, never past the plan of a radio whose code is known */
static void owners_country(void)
{
    static const int may[] = { TXG_REGION_US, TXG_REGION_CA, TXG_REGION_UK, TXG_REGION_EU };

    tx_guard_init();
    tx_guard_set_enabled(0);
    tx_guard_set_radio_plan(TXG_REGION_NARROW);
    for (unsigned i = 0; i < sizeof may / sizeof may[0]; i++) {     /* from any one to any other */
        CHECK_EQ(tx_guard_region_offer(may[i]), 0);
        CHECK_EQ(tx_guard_choose_region(may[i]), 0);
        CHECK_EQ(tx_guard_region(), may[i]);
        CHECK_EQ(tx_guard_enabled(), 0);                            /* it turns nothing on */
    }
    CHECK_EQ(tx_guard_choose_region(TXG_REGION_CA), 0);
    CHECK_EQ(tx_guard_choose_region(TXG_REGION_JP), -1);            /* not a choice, nor none at all */
    CHECK_EQ(tx_guard_choose_region(TXG_REGION_NARROW), -1);
    CHECK_EQ(tx_guard_choose_region(TXG_REGION_N), -1);
    CHECK_EQ(tx_guard_choose_region(-1), -1);
    CHECK_EQ(tx_guard_region(), TXG_REGION_CA);
    /* the choice at the next start, as any other */
    CHECK_EQ(tx_guard_region_of_saved(tx_guard_region_saved(TXG_REGION_CA)), TXG_REGION_CA);

    tx_guard_set_enabled(1);                                        /* Transmit ON: nothing */
    CHECK(ok(146520000, RADIO_FM));
    CHECK_EQ(tx_guard_region_offer(TXG_REGION_US), -1);
    CHECK_EQ(tx_guard_choose_region(TXG_REGION_US), -1);
    CHECK_EQ(tx_guard_region(), TXG_REGION_CA);
    tx_guard_set_enabled(0);

    tx_guard_hold(TXG_HOLD_WAIT);                                   /* the code not read yet */
    CHECK_EQ(tx_guard_choose_region(TXG_REGION_US), -1);
    tx_guard_hold(TXG_HOLD_NONE);
    tx_guard_set_radio_plan(TXG_REGION_US);                         /* the code known (VE3SCP's radio) */
    CHECK_EQ(tx_guard_set_region(TXG_REGION_NARROW, 0), 0);         /* stepped down by touches ... */
    CHECK_EQ(tx_guard_set_region(TXG_REGION_CA, 0), -1);
    CHECK_EQ(tx_guard_choose_region(TXG_REGION_CA), 0);             /* ... and out of it again, by hand */
    CHECK_EQ(tx_guard_region(), TXG_REGION_CA);
    CHECK_EQ(tx_guard_choose_region(TXG_REGION_US), 0);
    CHECK_EQ(tx_guard_region(), TXG_REGION_US);
    CHECK_EQ(tx_guard_choose_region(TXG_REGION_UK), -1);            /* 4 m: past a US radio's plan */
    for (int own = 0; own < TXG_REGION_N; own++) {                  /* any known code: never past its own */
        if (own == TXG_REGION_JP || own == TXG_REGION_NARROW)
            continue;
        tx_guard_set_radio_plan(own);
        for (int r = 0; r < TXG_REGION_N; r++)
            if (!tx_guard_region_offer(r))
                CHECK(r == own || tx_guard_plan_within(r, own) ||
                      (own == TXG_REGION_US && r == TXG_REGION_CA));    /* wider by 60 m alone (#299) */
        CHECK_EQ(tx_guard_region_offer(own), 0);                    /* its own is always there */
    }
    tx_guard_set_radio_plan(TXG_REGION_NARROW);
    tx_guard_set_radio_jp();                                        /* a J radio: Japan's, whatever is asked */
    CHECK_EQ(tx_guard_region_offer(TXG_REGION_US), -1);
    CHECK_EQ(tx_guard_choose_region(TXG_REGION_US), -1);
    CHECK_EQ(tx_guard_region(), TXG_REGION_JP);
    tx_guard_init();
    tx_guard_hold(TXG_HOLD_STUCK);                                  /* the region not told: nothing either */
    tx_guard_set_radio_plan(TXG_REGION_NARROW);
    tx_guard_set_enabled(0);
    CHECK_EQ(tx_guard_choose_region(TXG_REGION_US), -1);
    tx_guard_init();
}

/* 47 CFR 97.301 for ITU Region 2, typed from the rule by hand, a class at a
 * time (kHz), apart from tx_guard.c's table */
static void us_classes(void)
{
    static const uint32_t khz[TXG_CLASS_N][14][2] = {
        [TXG_CLASS_TECH] = { { 3525, 3600 }, { 7025, 7125 }, { 21025, 21200 }, { 28000, 28500 },
                             { 50000, 54000 }, { 144000, 148000 }, { 430000, 450000 } },
        [TXG_CLASS_GENERAL] = { { 1800, 2000 }, { 3525, 3600 }, { 3800, 4000 }, { 7025, 7125 }, { 7175, 7300 },
                                { 10100, 10150 }, { 14025, 14150 }, { 14225, 14350 }, { 18068, 18168 },
                                { 21025, 21200 }, { 21275, 21450 }, { 24890, 24990 }, { 28000, 29700 }, { 50000, 54000 } },
        [TXG_CLASS_ADVANCED] = { { 1800, 2000 }, { 3525, 3600 }, { 3700, 4000 }, { 7025, 7300 },
                                 { 10100, 10150 }, { 14025, 14150 }, { 14175, 14350 }, { 18068, 18168 },
                                 { 21025, 21200 }, { 21225, 21450 }, { 24890, 24990 }, { 28000, 29700 }, { 50000, 54000 } },
        [TXG_CLASS_EXTRA] = { { 1800, 2000 }, { 3500, 4000 }, { 7000, 7300 }, { 10100, 10150 }, { 14000, 14350 },
                              { 18068, 18168 }, { 21000, 21450 }, { 24890, 24990 }, { 28000, 29700 }, { 50000, 54000 } },
    };

    tx_guard_init();
    CHECK_EQ(tx_guard_class(), TXG_CLASS_NONE);
    /* CW every 500 Hz over HF and 6 m: the class's segments, both edges of
     * the carrier's width; never more than with no class */
    for (int c = 0; c < TXG_CLASS_N; c++)
        for (uint32_t hz = 1790000; hz < 54100000; hz += hz < 30000000 ? 500 : 5000) {
            int in = 0, plan;

            tx_guard_set_class(TXG_CLASS_NONE);
            plan = ok(hz, RADIO_CW);
            tx_guard_set_class(c);
            for (int i = 0; i < 14; i++)
                in |= khz[c][i][1] && hz - 1000 >= khz[c][i][0] * 1000 && hz + 1000 <= khz[c][i][1] * 1000;
            CHECK_EQ(ok(hz, RADIO_CW), c == TXG_CLASS_NONE ? plan : in);
            CHECK(plan || !ok(hz, RADIO_CW));
            if (plan && !in && c)
                CHECK_EQ(tx_guard_freq(hz, RADIO_CW, 0), TXG_CLASS);
        }
    /* a Technician: CW only on 80, 40, 15 m; data under 28.3; SSB above it; all from 6 m up */
    tx_guard_set_class(TXG_CLASS_TECH);
    CHECK_EQ(tx_guard_freq(7074000, RADIO_USB, 1), TXG_CLASS);
    CHECK_EQ(tx_guard_freq(3573000, RADIO_USB, 1), TXG_CLASS);
    CHECK_EQ(tx_guard_freq(21074000, RADIO_USB, 1), TXG_CLASS);
    CHECK_EQ(tx_guard_freq(7040000, RADIO_RTTY, 0), TXG_CLASS);
    CHECK_EQ(tx_guard_freq(14074000, RADIO_USB, 1), TXG_CLASS);
    CHECK_EQ(tx_guard_freq(10120000, RADIO_CW, 0), TXG_CLASS);
    CHECK_EQ(tx_guard_freq(1840000, RADIO_CW, 0), TXG_CLASS);
    CHECK_EQ(tx_guard_freq(28074000, RADIO_USB, 1), TXG_OK);
    CHECK_EQ(tx_guard_freq(28080000, RADIO_RTTY, 0), TXG_OK);
    CHECK_EQ(tx_guard_freq(28200000, RADIO_USB, 0), TXG_CLASS);
    CHECK_EQ(tx_guard_freq(28300000, RADIO_CW, 0), TXG_OK);
    CHECK_EQ(tx_guard_freq(28400000, RADIO_USB, 0), TXG_OK);
    CHECK_EQ(tx_guard_freq(28400000, RADIO_USB, 1), TXG_CLASS);
    CHECK_EQ(tx_guard_freq(28400000, RADIO_AM, 0), TXG_CLASS);
    CHECK_EQ(tx_guard_freq(28400000, RADIO_FM, 0), TXG_CLASS);
    CHECK_EQ(tx_guard_freq(28499000, RADIO_USB, 0), TXG_CLASS);    /* past 28.5 */
    CHECK_EQ(tx_guard_freq(29600000, RADIO_FM, 0), TXG_CLASS);
    CHECK_EQ(tx_guard_freq(50313000, RADIO_USB, 1), TXG_OK);
    CHECK_EQ(tx_guard_freq(146520000, RADIO_FM, 0), TXG_OK);
    CHECK_EQ(tx_guard_freq(446000000, RADIO_FM, 0), TXG_OK);
    CHECK_EQ(tx_guard_may_key(TXG_SRC_KEY, 14030000, RADIO_CW, 0) == TXG_OK, 0);
    /* a General's own: the FT8 of every band, not the Extra's phone */
    tx_guard_set_class(TXG_CLASS_GENERAL);
    CHECK_EQ(tx_guard_freq(14074000, RADIO_USB, 1), TXG_OK);
    CHECK_EQ(tx_guard_freq(7074000, RADIO_USB, 1), TXG_OK);
    CHECK_EQ(tx_guard_freq(14200000, RADIO_USB, 0), TXG_CLASS);
    CHECK_EQ(tx_guard_freq(14250000, RADIO_USB, 0), TXG_OK);
    CHECK_EQ(tx_guard_freq(7150000, RADIO_LSB, 0), TXG_CLASS);
    CHECK_EQ(tx_guard_freq(7200000, RADIO_LSB, 0), TXG_OK);
    CHECK_EQ(tx_guard_freq(27000000, RADIO_USB, 0), TXG_OUT_OF_BAND);
    /* the US plan's only */
    tx_guard_set_enabled(0);
    CHECK_EQ(tx_guard_set_region(TXG_REGION_CA, 1), 0);
    CHECK_EQ(tx_guard_freq(14200000, RADIO_USB, 0), TXG_OK);
    /* nothing else is a class */
    tx_guard_set_class(TXG_CLASS_N);
    CHECK_EQ(tx_guard_class(), TXG_CLASS_NONE);
    tx_guard_set_class(-1);
    CHECK_EQ(tx_guard_class(), TXG_CLASS_NONE);
    tx_guard_set_class(TXG_CLASS_TECH);
    tx_guard_init();
    CHECK_EQ(tx_guard_class(), TXG_CLASS_NONE);
}

static void regional_plans(void)
{
    struct span us[N_SPANS(law)], us_uk[64], common[64], p4[14], narrow[64];
    int n_us_uk, n_common, n_p4 = 0, n_narrow;

    /* the narrowest is US AND UK AND EU AND the stock plan 4, exactly: a
     * wider EU plan must not widen a radio nobody knows (#225) */
    for (int i = 0; i < N_SPANS(law); i++)
        us[i] = (struct span){ law[i].lo, law[i].hi };
    n_us_uk = intersect(us, N_SPANS(law), law_uk, N_SPANS(law_uk), us_uk);
    n_common = intersect(us_uk, n_us_uk, law_eu, N_SPANS(law_eu), common);
    for (int i = 0; i < 3; i++)                 /* plan 4: 160, 80, 40 m, HF, then from 6 m up */
        p4[n_p4++] = stock[4][i];
    for (int i = 0; i < N_SPANS(stock_hf); i++)
        p4[n_p4++] = stock_hf[i];
    for (int i = 3; stock[4][i].hi; i++)
        p4[n_p4++] = stock[4][i];
    n_narrow = intersect(common, n_common, p4, n_p4, narrow);
    CHECK_EQ(tx_guard_n_bands_narrow, n_narrow);
    for (int i = 0; i < n_narrow && i < tx_guard_n_bands_narrow; i++) {
        CHECK_EQ(tx_guard_bands_narrow[i].lo, narrow[i].lo);
        CHECK_EQ(tx_guard_bands_narrow[i].hi, narrow[i].hi);
    }
    /* every plan's edges */
    plan_edges(TXG_REGION_UK, law_uk, N_SPANS(law_uk));
    plan_edges(TXG_REGION_EU, law_eu, N_SPANS(law_eu));
    plan_edges(TXG_REGION_NARROW, narrow, n_narrow);
    plan_edges(TXG_REGION_US, us, N_SPANS(law));
    plan_edges(TXG_REGION_CA, law_ca, N_SPANS(law_ca));
    for (int i = 0; i < tx_guard_n_bands_ca; i++)       /* and inside the stock plan of North America */
        if (tx_guard_bands_ca[i].lo != 5403600)
            CHECK(in_stock(1, tx_guard_bands_ca[i].lo, tx_guard_bands_ca[i].hi));
    CHECK(in_stock(1, 5403500, 5405000));       /* 5405's channel: its USB dial and its CW carrier, the stock edge */
    /* each plan inside its region's stock plans: the radio never transmits
     * where its own stock firmware would not */
    for (int i = 0; i < tx_guard_n_bands; i++)
        CHECK(in_stock(1, tx_guard_bands[i].lo, tx_guard_bands[i].hi));
    for (int i = 0; i < tx_guard_n_bands_uk; i++)
        CHECK(in_stock(2, tx_guard_bands_uk[i].lo, tx_guard_bands_uk[i].hi));
    for (int p = 0; p < 3; p += 2)      /* plans 0 and 2 */
        for (int i = 0; i < tx_guard_n_bands_eu; i++)
            CHECK(in_stock(p, tx_guard_bands_eu[i].lo, tx_guard_bands_eu[i].hi));
    for (int p = 0; p < 5; p++)         /* every one, plan 3 (UK) included */
        for (int i = 0; i < tx_guard_n_bands_narrow; i++)
            CHECK(in_stock(p, tx_guard_bands_narrow[i].lo, tx_guard_bands_narrow[i].hi));
    /* what the US plan has and the others refuse, on the stock E plans'
     * edges the cloud's cross-check found (CLAUDE.md's HIGH fix) */
    {
        static const struct { uint32_t hz; int mode; int uk, eu; } where[] = {
            { 1805000, RADIO_CW, 0, 0 },    { 1830000, RADIO_CW, 1, 1 },    { 1900000, RADIO_CW, 1, 0 },
            { 3600000, RADIO_CW, 1, 1 },    { 3900000, RADIO_CW, 0, 0 },    { 7150000, RADIO_CW, 1, 1 },
            { 7250000, RADIO_CW, 0, 0 },    { 52500000, RADIO_CW, 0, 0 },   { 51500000, RADIO_CW, 1, 1 },
            { 146520000, RADIO_FM, 0, 0 },  { 145500000, RADIO_FM, 1, 1 },  { 431500000, RADIO_FM, 0, 1 },
            { 445000000, RADIO_FM, 0, 0 },  { 439000000, RADIO_FM, 1, 1 },  { 5330500, RADIO_USB, 0, 0 },
            { 70200000, RADIO_FM, 0, 0 },   /* 4 m: the UK's, but locked */
        };
        for (int i = 0; i < (int)(sizeof where / sizeof where[0]); i++) {
            tx_guard_init();
            tx_guard_set_enabled(0);
            tx_guard_set_region(TXG_REGION_UK, 1);
            CHECK_EQ(ok(where[i].hz, where[i].mode), where[i].uk);
            tx_guard_set_region(TXG_REGION_EU, 1);
            CHECK_EQ(ok(where[i].hz, where[i].mode), where[i].eu);
            tx_guard_set_region(TXG_REGION_NARROW, 1);
            CHECK_EQ(ok(where[i].hz, where[i].mode),
                     where[i].uk && where[i].eu && in_stock(4, where[i].hz, where[i].hz));
        }
        tx_guard_init();
    }
    /* names, both ways */
    for (int r = 0; r < TXG_REGION_N; r++)
        CHECK_EQ(tx_guard_region_of_name(tx_guard_region_name(r)), r);
    CHECK_STR(tx_guard_region_name(TXG_REGION_UK), "uk");
    CHECK_STR(tx_guard_region_name(TXG_REGION_EU), "eu");
    CHECK_STR(tx_guard_region_name(TXG_REGION_NARROW), "narrow");
    CHECK_EQ(tx_guard_region_of_name("UK"), TXG_REGION_UK);
    CHECK_EQ(tx_guard_region_of_name("europe"), -1);
    CHECK_EQ(tx_guard_region_of_name(""), -1);
    CHECK_EQ(tx_guard_region_of_name(0), -1);
    CHECK(tx_guard_plan(TXG_REGION_N, &n_narrow) == 0 && n_narrow == 0);
    CHECK(tx_guard_plan(-1, &n_narrow) == 0);
}

/* which plan lies inside which; the rules for choosing them follow it */
static void plan_rules(void)
{
    /* inside: the narrowest inside every plan, Japan's included */
    for (int r = 0; r < TXG_REGION_N; r++) {
        CHECK(tx_guard_plan_within(r, r));
        CHECK(tx_guard_plan_within(TXG_REGION_NARROW, r));
    }
    CHECK(tx_guard_plan_within(TXG_REGION_JP, TXG_REGION_US));
    CHECK(tx_guard_plan_within(TXG_REGION_EU, TXG_REGION_US));
    CHECK(!tx_guard_plan_within(TXG_REGION_EU, TXG_REGION_JP));     /* Japan's 80 m is in pieces */
    CHECK(!tx_guard_plan_within(TXG_REGION_EU, TXG_REGION_UK));     /* 431-432 MHz */
    CHECK(!tx_guard_plan_within(TXG_REGION_UK, TXG_REGION_EU));
    CHECK(!tx_guard_plan_within(TXG_REGION_UK, TXG_REGION_JP));
    for (int r = 0; r < TXG_REGION_N; r++)
        if (r != TXG_REGION_US)
            CHECK(!tx_guard_plan_within(TXG_REGION_US, r));
    CHECK(!tx_guard_plan_within(TXG_REGION_N, TXG_REGION_US));
    CHECK(!tx_guard_plan_within(TXG_REGION_US, -1));

    /* from every plan to every plan: narrowing from any link at any time;
     * anything else only from the USB console with Transmit OFF */
    for (int a = 0; a < TXG_REGION_N; a++)
        for (int b = 0; b < TXG_REGION_N; b++) {
            int narrows = tx_guard_plan_within(b, a);

            for (int on = 0; on < 2; on++)
                for (int local = 0; local < 2; local++) {
                    int want = narrows || (local && !on) ? 0 : -1;

                    tx_guard_init();
                    tx_guard_set_enabled(0);
                    CHECK_EQ(tx_guard_set_region(a, 1), 0);
                    tx_guard_set_enabled(on);
                    CHECK_EQ(tx_guard_region_may(b, local), want);
                    CHECK_EQ(tx_guard_region(), a);         /* asking changes nothing */
                    CHECK_EQ(tx_guard_set_region(b, local), want);
                    CHECK_EQ(tx_guard_region(), want ? a : b);
                }
        }
    /* the screen's case: US to UK is sideways (no 4 m in the US plan once
     * it has one) or narrower; UK back to US only from the console */
    tx_guard_init();
    CHECK_EQ(tx_guard_set_region(TXG_REGION_NARROW, 0), 0);
    CHECK_EQ(tx_guard_set_region(TXG_REGION_US, 0), -1);
    CHECK_EQ(tx_guard_set_region(TXG_REGION_UK, 0), -1);
    CHECK_EQ(tx_guard_set_region(TXG_REGION_US, 1), -1);    /* Transmit ON here */
    tx_guard_set_enabled(0);
    CHECK_EQ(tx_guard_set_region(TXG_REGION_US, 1), 0);
    /* a J radio: Japan's only, whoever asks, narrower or not */
    tx_guard_init();
    tx_guard_set_enabled(0);
    tx_guard_set_radio_jp();
    for (int r = 0; r < TXG_REGION_N; r++)
        for (int local = 0; local < 2; local++)
            CHECK_EQ(tx_guard_set_region(r, local), r == TXG_REGION_JP ? 0 : -1);
    CHECK_EQ(tx_guard_region(), TXG_REGION_JP);
    tx_guard_init();
}

/* the radio's own plan, the operator's saved choice, and the settings byte */
static void plan_choice(void)
{
    /* the byte, both ways; 0 and anything unknown: no choice */
    for (int r = 0; r < TXG_REGION_N; r++) {
        CHECK(tx_guard_region_saved(r) != TXG_SAVED_NONE);
        CHECK_EQ(tx_guard_region_of_saved(tx_guard_region_saved(r)), r);
    }
    CHECK_EQ(tx_guard_region_saved(TXG_REGION_JP), 1);     /* as files before plans */
    CHECK_EQ(tx_guard_region_saved(-1), TXG_SAVED_NONE);
    CHECK_EQ(tx_guard_region_saved(TXG_REGION_N), TXG_SAVED_NONE);
    for (int b = 0; b < 256; b++)
        CHECK_EQ(tx_guard_region_of_saved(b) >= 0, b >= 1 && b <= 6);

    /* the radio's code's plan; Japan's is not one (a J radio is told apart) */
    tx_guard_init();
    tx_guard_set_radio_plan(TXG_REGION_NARROW);
    CHECK_EQ(tx_guard_region(), TXG_REGION_NARROW);
    CHECK_EQ(tx_guard_radio_plan(), TXG_REGION_NARROW);
    tx_guard_set_radio_plan(TXG_REGION_US);
    CHECK_EQ(tx_guard_region(), TXG_REGION_US);
    tx_guard_set_radio_plan(TXG_REGION_JP);
    CHECK_EQ(tx_guard_region(), TXG_REGION_NARROW);
    tx_guard_set_radio_plan(-1);
    CHECK_EQ(tx_guard_region(), TXG_REGION_NARROW);
    tx_guard_set_radio_plan(TXG_REGION_N);
    CHECK_EQ(tx_guard_region(), TXG_REGION_NARROW);

    /* an old settings file (no plan byte, or byte 313 = 0, which meant the
     * US plan): no choice, so the radio's code's plan, never the US one
     * for a radio whose code says otherwise; in either order */
    for (int order = 0; order < 2; order++) {
        tx_guard_init();
        if (order) {
            tx_guard_load_region(0);
            tx_guard_set_radio_plan(TXG_REGION_NARROW);
        } else {
            tx_guard_set_radio_plan(TXG_REGION_NARROW);
            tx_guard_load_region(0);
        }
        CHECK_EQ(tx_guard_region(), TXG_REGION_NARROW);
        CHECK(!ok(MHZ(146.520), RADIO_FM));
        CHECK(!ok(MHZ(7.250), RADIO_CW));
        CHECK(ok(MHZ(145.500), RADIO_FM));
    }
    /* a damaged byte: no choice either */
    tx_guard_init();
    tx_guard_set_radio_plan(TXG_REGION_NARROW);
    tx_guard_load_region(0xA5);
    CHECK_EQ(tx_guard_region(), TXG_REGION_NARROW);
    /* a saved choice: the operator's, over the radio's, in either order
     * (it was made from the USB console, or narrowed to) */
    for (int r = 0; r < TXG_REGION_N; r++)
        for (int order = 0; order < 2; order++) {
            tx_guard_init();
            if (order) {
                tx_guard_load_region(tx_guard_region_saved(r));
                tx_guard_set_radio_plan(TXG_REGION_NARROW);
            } else {
                tx_guard_set_radio_plan(TXG_REGION_NARROW);
                tx_guard_load_region(tx_guard_region_saved(r));
            }
            CHECK_EQ(tx_guard_region(), r);
            CHECK_EQ(tx_guard_radio_plan(), TXG_REGION_NARROW);
        }
    /* set, saved, read back at the next start: the same plan */
    for (int r = 0; r < TXG_REGION_N; r++) {
        int byte;

        tx_guard_init();
        tx_guard_set_enabled(0);
        tx_guard_set_radio_plan(TXG_REGION_NARROW);
        CHECK_EQ(tx_guard_set_region(r, 1), 0);
        byte = tx_guard_region_saved(tx_guard_region());
        tx_guard_init();                /* the next start */
        tx_guard_set_radio_plan(TXG_REGION_NARROW);
        tx_guard_load_region(byte);
        CHECK_EQ(tx_guard_region(), r);
    }
    /* a J radio keeps Japan's, whatever was saved */
    tx_guard_init();
    tx_guard_load_region(TXG_SAVED_US);
    tx_guard_set_radio_jp();
    CHECK_EQ(tx_guard_region(), TXG_REGION_JP);
    tx_guard_load_region(TXG_SAVED_UK);
    CHECK_EQ(tx_guard_region(), TXG_REGION_JP);
    tx_guard_init();
    /* automatic control (97.221) is US law: refused in every other plan */
    for (int r = 0; r < TXG_REGION_N; r++) {
        tx_guard_init();
        tx_guard_set_enabled(0);
        tx_guard_set_region(r, 1);
        CHECK_EQ(tx_guard_auto_digital(MHZ(145.010), RADIO_FM) == TXG_AUTO_OK, r == TXG_REGION_US);
    }
    tx_guard_init();
}

/* ---------------------------------------------------------------- 4 m
 *
 * 70.000-70.500 MHz (Ofcom OFW611 Table C; not a US band): only in the UK
 * plan, and locked there until bench-checked; the bench path from the USB
 * console only, Transmit OFF to start it, the operator's own keying, at
 * most 1 %, never saved. */
static void plan_now(int r)
{
    tx_guard_init();
    tx_guard_set_enabled(0);
    CHECK_EQ(tx_guard_set_region(r, 1), 0);
    tx_guard_set_enabled(1);
}

static void four_metres(void)
{
    char t[64];

    /* the edges, the emission's own Hz: 69.999999 / 70.000 / 70.500 / 70.500001 */
    CHECK(!tx_guard_in_4m(69999999, 69999999));
    CHECK(tx_guard_in_4m(70000000, 70000000));
    CHECK(tx_guard_in_4m(70500000, 70500000));
    CHECK(!tx_guard_in_4m(70500001, 70500001));
    CHECK(tx_guard_in_4m(70000000, 70500000));
    CHECK(!tx_guard_in_4m(69999999, 70000001));
    CHECK(!tx_guard_in_4m(70499999, 70500001));
    CHECK(!tx_guard_in_4m(70200000, 70100000));
    CHECK(!TX_GUARD_4M_CHECKED);        /* the build: locked */
    /* the UK table has it (so US -> UK is not a narrowing) */
    plan_now(TXG_REGION_UK);
    CHECK(tx_guard_band_of(70000000, 70500000) >= 0);
    CHECK(!tx_guard_plan_within(TXG_REGION_UK, TXG_REGION_US));
    for (int r = 0; r < TXG_REGION_N; r++)
        if (r != TXG_REGION_UK) {
            int n;
            const struct tx_guard_band *b = tx_guard_plan(r, &n);

            for (int i = 0; i < n; i++)
                CHECK(b[i].hi < 70000000 || b[i].lo > 70500000);    /* no 4 m elsewhere */
        }

    /* locked: every plan refuses it, the UK's and Europe's saying why; every mode, every source */
    for (int r = 0; r < TXG_REGION_N; r++) {
        int want = r == TXG_REGION_UK || r == TXG_REGION_EU ? TXG_BENCH_4M : TXG_OUT_OF_BAND;

        plan_now(r);
        tx_guard_set_4m(tx_guard_4m_code());        /* its switch ON opens nothing while locked */
        tx_guard_set_ptt_lock(0);
        CHECK_EQ(tx_guard_freq(MHZ(70.200), RADIO_CW, 0), want);
        CHECK_EQ(tx_guard_freq(MHZ(70.001), RADIO_CW, 0), want);   /* 70.000-70.002 */
        CHECK_EQ(tx_guard_freq(MHZ(70.499), RADIO_CW, 0), want);   /* 70.498-70.500 */
        CHECK_EQ(tx_guard_freq(MHZ(70.000), RADIO_CW, 0), TXG_OUT_OF_BAND);    /* 69.999 MHz in it */
        CHECK_EQ(tx_guard_freq(MHZ(70.500), RADIO_CW, 0), TXG_OUT_OF_BAND);    /* 70.501 */
        CHECK_EQ(tx_guard_freq(MHZ(70.450), RADIO_FM, 0), want);
        for (int s = -1; s <= TXG_SRC_N; s++)
            CHECK(tx_guard_may_key(s, MHZ(70.200), RADIO_CW, 0) != TXG_OK);
        CHECK_EQ(tx_guard_may_key(TXG_SRC_MIC, MHZ(70.200), RADIO_USB, 0), want);
    }
    plan_now(TXG_REGION_UK);
    while (tx_guard_note(t, sizeof t))
        ;
    CHECK_EQ(tx_guard_may_key(TXG_SRC_MIC, MHZ(70.200), RADIO_FM, 0), TXG_BENCH_4M);
    CHECK(tx_guard_note(t, sizeof t));
    CHECK_STR(t, "TX refused:\n4 m: not bench-checked yet");
    CHECK_STR(tx_guard_why_text(TXG_BENCH_4M), "4 m: not bench-checked yet");

    /* the bench path: refused off the USB console, with Transmit ON, on a J radio */
    tx_guard_init();                    /* Transmit ON here */
    CHECK(!tx_guard_console_ok("bench4m", 0));
    CHECK(tx_guard_console_ok("bench4m", 1));
    CHECK_EQ(tx_guard_bench4m(1, 1), -1);       /* Transmit ON */
    tx_guard_set_enabled(0);
    CHECK_EQ(tx_guard_bench4m(1, 0), -1);       /* not the USB console */
    CHECK(!tx_guard_bench4m_on());
    CHECK_EQ(tx_guard_bench4m(1, 1), 0);
    CHECK(tx_guard_bench4m_on());
    /* on: 4 m keys in every plan (the US one included), the operator's own
     * sources only, at most 1 %, the edges as before */
    for (int r = 0; r < TXG_REGION_N; r++) {
        tx_guard_set_enabled(0);
        CHECK_EQ(tx_guard_set_region(r, 1), 0);
        tx_guard_set_enabled(1);
        tx_guard_set_ptt_lock(0);
        tx_guard_set_max_power(100);
        CHECK_EQ(tx_guard_ceiling(), 1);
        CHECK_EQ(tx_guard_sweep_ceiling(), 1);
        CHECK_EQ(tx_guard_freq(MHZ(70.200), RADIO_CW, 0), TXG_OK);
        CHECK_EQ(tx_guard_freq(MHZ(70.001), RADIO_CW, 0), TXG_OK);
        CHECK_EQ(tx_guard_freq(MHZ(70.499), RADIO_CW, 0), TXG_OK);
        CHECK_EQ(tx_guard_freq(MHZ(70.000), RADIO_CW, 0), TXG_OUT_OF_BAND);
        CHECK_EQ(tx_guard_freq(MHZ(70.500), RADIO_CW, 0), TXG_OUT_OF_BAND);
        CHECK_EQ(tx_guard_freq(MHZ(70.600), RADIO_CW, 0), TXG_OUT_OF_BAND);
        CHECK_EQ(tx_guard_may_key(TXG_SRC_ASKED, MHZ(70.200), RADIO_CW, 0), TXG_OK);
        CHECK_EQ(tx_guard_may_key(TXG_SRC_MIC, MHZ(70.200), RADIO_FM, 0), TXG_OK);
        CHECK_EQ(tx_guard_may_key(TXG_SRC_KEY, MHZ(70.200), RADIO_CW, 0), TXG_OK);
        for (int s = TXG_SRC_AUTO; s < TXG_SRC_N; s++)
            CHECK_EQ(tx_guard_may_key(s, MHZ(70.200), RADIO_CW, 0) == TXG_OK, 0);
        CHECK_EQ(tx_guard_may_key(TXG_SRC_FT8, MHZ(70.200), RADIO_USB, 1), TXG_BENCH_4M);
        /* every other safeguard still holds: Transmit OFF */
        tx_guard_set_enabled(0);
        CHECK_EQ(tx_guard_may_key(TXG_SRC_ASKED, MHZ(70.200), RADIO_CW, 0), TXG_TX_OFF);
    }
    /* the plan's other bands are as the plan says, at 1 % */
    tx_guard_set_enabled(0);
    tx_guard_set_region(TXG_REGION_US, 1);
    CHECK(ok(MHZ(146.520), RADIO_FM));
    CHECK_EQ(tx_guard_ceiling(), 1);
    /* off from any link; the ceiling back to Max TX Power's */
    CHECK_EQ(tx_guard_bench4m(0, 0), 0);
    CHECK(!tx_guard_bench4m_on());
    CHECK_EQ(tx_guard_ceiling(), TX_GUARD_POWER_MAX_PCT);
    CHECK_EQ(tx_guard_freq(MHZ(70.200), RADIO_CW, 0), TXG_OUT_OF_BAND);
    /* cleared at restart (never saved) */
    tx_guard_set_enabled(0);
    CHECK_EQ(tx_guard_bench4m(1, 1), 0);
    tx_guard_init();
    CHECK(!tx_guard_bench4m_on());
    CHECK_EQ(tx_guard_freq(MHZ(70.200), RADIO_CW, 0), TXG_OUT_OF_BAND);
    /* a J radio: never */
    tx_guard_init();
    tx_guard_set_enabled(0);
    tx_guard_set_radio_jp();
    CHECK_EQ(tx_guard_bench4m(1, 1), -1);
    CHECK(!tx_guard_bench4m_on());
    tx_guard_init();
}

/* tx_guard_ask_s: the seconds a request is granted, radio.c's cap
 * (tx_guard_ask_max); the console's "tx on 31" answered "transmitting,
 * 31 s" while radio.c keyed 30 (found by reading, 2026-12-19) */
static void ask_seconds(void)
{
    CHECK_EQ(tx_guard_ask_s(TXG_SRC_ASKED, 2), 2);
    CHECK_EQ(tx_guard_ask_s(TXG_SRC_ASKED, 30), 30);
    CHECK_EQ(tx_guard_ask_s(TXG_SRC_ASKED, 31), 30);
    CHECK_EQ(tx_guard_ask_s(TXG_SRC_ASKED, 1000000), 30);
    for (int s = 0; s < TXG_SRC_N; s++)
        for (int sec = 1; sec <= 400; sec++) {
            int got = tx_guard_ask_s(s, sec);

            CHECK(got == (sec < tx_guard_ask_max(s) ? sec : tx_guard_ask_max(s)));
        }
}

/* The hotspot's own ceiling (Bruce, 2026-12-26): 1 % while it is the one
 * keyed, Max TX Power at 100 % or not; every other source as before, and
 * the operator's own ceiling (the knobs, the pages) never touched by it */
static void hotspot_power(void)
{
    static const uint8_t *const tables[3] = { table_a, table_b, table_odd };
    const uint32_t hz = MHZ(438.5);

    CHECK_EQ(TX_GUARD_HOTSPOT_PCT, 1);
    for (int max = 1; max <= 100; max += max == 1 ? 9 : 10) {
        tx_guard_init();
        tx_guard_set_enabled(1);
        tx_guard_set_ptt_lock(0);
        CHECK_EQ(tx_guard_set_max_power(max), 0);
        CHECK_EQ(tx_guard_ceiling_now(), max);
        CHECK_EQ(tx_guard_may_key(TXG_SRC_HOTSPOT, hz, RADIO_DMR, 0), TXG_OK);
        CHECK_EQ(tx_guard_ceiling_now(), max);          /* granted, not keyed: nothing yet */
        uint32_t n = tx_guard_keyups();
        tx_guard_keyed(1);                              /* radio.c: before the first drive */
        CHECK_EQ(tx_guard_keyups(), n + 1);
        CHECK_EQ(tx_guard_ceiling_now(), 1);
        CHECK_EQ(tx_guard_ceiling(), max);              /* the knobs' */
        CHECK_EQ(tx_guard_power(100), max);
        for (int k = 0; k < 3; k++) {
            const uint8_t *t = tables[k];

            for (int pct = 0; pct <= 100; pct++)
                CHECK(tx_guard_drive_target(t, pct, -1) <= t[1]);
            if (t != table_odd)         /* not rising: lower than its 1 % is right too */
                CHECK_EQ(tx_guard_drive_target(t, 100, -1), t[1]);
            CHECK(tx_guard_drive_target(t, 100, 0xFF) <= t[1]);     /* a drive by hand too */
        }
        tx_guard_ptt(1);                                /* a PTT meanwhile does not lift it */
        CHECK_EQ(tx_guard_ceiling_now(), 1);
        CHECK_EQ(tx_guard_may_key(TXG_SRC_MIC, hz, RADIO_DMR, 0), TXG_OK);
        CHECK_EQ(tx_guard_ceiling_now(), 1);            /* asked, the hotspot still the one keyed */
        CHECK_EQ(tx_guard_drive_target(table_b, 100, -1), table_b[1]);
        for (int h = 1; h <= 100; h++) {                /* set higher: up to it, never over Max TX Power */
            CHECK_EQ(tx_guard_set_hotspot_power(h), 0);
            CHECK_EQ(tx_guard_ceiling_now(), h < max ? h : max);
            CHECK(tx_guard_drive_target(table_b, 100, 0xFF) <= tx_guard_drive_of(table_b, h < max ? h : max));
        }
        CHECK_EQ(tx_guard_set_hotspot_power(5), 0);
        CHECK_EQ(tx_guard_set_hotspot_power(0), -1);    /* bad: as it was */
        CHECK_EQ(tx_guard_set_hotspot_power(101), -1);
        CHECK_EQ(tx_guard_set_hotspot_power(-1), -1);
        CHECK_EQ(tx_guard_hotspot_power(), 5);
        tx_guard_keyed(0);
        tx_guard_ptt(0);
        CHECK_EQ(tx_guard_ceiling_now(), max);          /* over: the operator's again */
        CHECK_EQ(tx_guard_may_key(TXG_SRC_MIC, hz, RADIO_FM, 0), TXG_OK);
        tx_guard_keyed(1);
        CHECK_EQ(tx_guard_ceiling_now(), max);
        CHECK_EQ(tx_guard_drive_target(table_b, 100, -1), tx_guard_drive_of(table_b, max));
        tx_guard_keyed(0);
        tx_guard_init();
        CHECK_EQ(tx_guard_hotspot_power(), 1);          /* every start: 1 % until the settings */
    }
    for (int b = -1; b < 256; b++)
        CHECK_EQ(tx_guard_hotspot_power_of(b), b >= 1 && b <= 100 ? b : 1);
}

/* the screen's TX mark (tx_guard_ptt_why): in every state the answer
 * tx_guard_may_key gives the hand mic's PTT, and nothing changed by asking */
static int mark_said;                   /* TXG_*s seen, a bit each */

static void mark_same(int line)
{
    static const uint32_t hz[] = { MHZ(3.8), MHZ(7.1), MHZ(14.25), MHZ(28.5), MHZ(70.2), MHZ(146.52), MHZ(155.1), MHZ(300),
                                   MHZ(446), MHZ(460), 0 };
    char t[80];
    int n0, w0, n1, w1;

    for (unsigned i = 0; i < sizeof hz / sizeof hz[0]; i++)
        for (int mode = 0; mode <= RADIO_FDV; mode++)
            for (int digital = 0; digital < 2; digital++) {
                int a, b;

                while (tx_guard_note(t, sizeof t))
                    ;
                n0 = (int)tx_guard_refusals(TXG_SRC_MIC, &w0);
                a = tx_guard_ptt_why(hz[i], mode, digital, 0);
                n1 = (int)tx_guard_refusals(TXG_SRC_MIC, &w1);
                CHECK(n0 == n1 && w0 == w1 && !tx_guard_note(t, sizeof t));
                b = tx_guard_may_key(TXG_SRC_MIC, hz[i], mode, digital);
                if (a != b)
                    CHECK_EQ(line, 0);          /* the state it was asked in */
                CHECK_EQ(a, b);
                if (a < 31)
                    mark_said |= 1 << a;
            }
}

static void ptt_mark(void)
{
    struct tx_guard_cp_ch c = { .hz = MHZ(146.52), .tx_hz = MHZ(146.52), .id = 77, .mode = RADIO_FM, .back = RADIO_FM + 1 };

    tx_guard_init();                    /* as at power-on: Transmit OFF */
    tx_guard_set_enabled(0);
    CHECK_EQ(tx_guard_ptt_why(MHZ(146.52), RADIO_FM, 0, 0), TXG_TX_OFF);
    mark_same(__LINE__);
    CHECK_EQ(mark_said, 1 << TXG_TX_OFF);
    init_transmit_on();
    tx_guard_set_ptt_lock(0);
    CHECK_EQ(tx_guard_ptt_why(MHZ(146.52), RADIO_FM, 0, 0), TXG_OK);
    CHECK_EQ(tx_guard_ptt_why(MHZ(155.1), RADIO_FM, 0, 0), TXG_OUT_OF_BAND);
    mark_same(__LINE__);
    tx_guard_set_ptt_lock(1);
    CHECK_EQ(tx_guard_ptt_why(MHZ(146.52), RADIO_FM, 0, 0), TXG_PTT_LOCK);
    mark_same(__LINE__);
    tx_guard_set_ptt_lock(0);
    tx_guard_set_rx_page(1);
    CHECK_EQ(tx_guard_ptt_why(MHZ(146.52), RADIO_FM, 0, 0), TXG_RX_PAGE);
    mark_same(__LINE__);
    tx_guard_set_rx_page(0);
    tx_guard_set_rx_only(1);
    CHECK_EQ(tx_guard_ptt_why(MHZ(14.25), RADIO_USB, 0, 0), TXG_RX_ONLY);
    mark_same(__LINE__);
    tx_guard_set_rx_only(0);
    tx_guard_set_dsb(1);
    mark_same(__LINE__);
    tx_guard_set_dsb(0);
    tx_guard_set_bcl(1);
    tx_guard_set_busy(1);
    CHECK_EQ(tx_guard_ptt_why(MHZ(146.52), RADIO_FM, 0, 0), TXG_BUSY);
    CHECK_EQ(tx_guard_ptt_why(MHZ(14.25), RADIO_USB, 0, 0), TXG_OK);
    mark_same(__LINE__);
    tx_guard_set_busy(0);
    tx_guard_set_bcl(0);
    for (int open = 0; open < 2; open++) {
        tx_guard_set_fdv_open(open);
        mark_same(__LINE__);
    }
    tx_guard_set_fdv_open(GEN_TX_BENCH_FDV);
    /* a code plug channel: on it, receive only, by its rule, what is sent; being set */
    tx_guard_set_dial(c.hz);
    tx_guard_cp_put(&c);
    tx_guard_cp_sends(c.id);
    CHECK_EQ(tx_guard_ptt_why(c.tx_hz, RADIO_FM, 0, c.id), TXG_OK);
    CHECK_EQ(tx_guard_ptt_why(c.tx_hz, RADIO_FM, 0, 5), TXG_CP_NOT);    /* another tone */
    CHECK_EQ(tx_guard_ptt_why(c.tx_hz, RADIO_FM, 0, 0), TXG_CP_NOT);
    CHECK_EQ(tx_guard_may_key(TXG_SRC_MIC, c.tx_hz, RADIO_FM, 0), TXG_OK);      /* the radio task's own is as it was */
    tx_guard_cp_sends(0);               /* not told yet: the mark knows, asked with it */
    CHECK_EQ(tx_guard_ptt_why(c.tx_hz, RADIO_FM, 0, c.id), TXG_OK);
    CHECK_EQ(tx_guard_may_key(TXG_SRC_MIC, c.tx_hz, RADIO_FM, 0), TXG_CP_NOT);
    mark_same(__LINE__);
    c.rule = TXG_CP_FREE;
    tx_guard_cp_put(&c);
    for (int air = TXG_AIR_FREE; air <= TXG_AIR_BUSY; air++) {
        tx_guard_set_air(air, air);
        CHECK_EQ(tx_guard_ptt_why(c.tx_hz, RADIO_FM, 0, c.id) == TXG_OK, air == TXG_AIR_FREE);
        mark_same(__LINE__);
    }
    c.rx_only = 1;
    tx_guard_cp_put(&c);
    CHECK_EQ(tx_guard_ptt_why(c.hz, RADIO_FM, 0, c.id), TXG_CP_RX_ONLY);
    mark_same(__LINE__);
    tx_guard_cp_pick();
    CHECK_EQ(tx_guard_ptt_why(c.hz, RADIO_FM, 0, c.id), TXG_CP_WAIT);
    mark_same(__LINE__);
    /* waiting for the region; not told by the radio (stuck till power-off) */
    init_transmit_on();
    tx_guard_set_ptt_lock(0);
    tx_guard_hold(TXG_HOLD_WAIT);
    CHECK_EQ(tx_guard_ptt_why(MHZ(146.52), RADIO_FM, 0, 0), TXG_REGION);
    mark_same(__LINE__);
    /* an online update at work; before the test FPGA's refusal */
    init_transmit_on();
    tx_guard_set_ptt_lock(0);
    tx_guard_card_work(1);
    CHECK_EQ(tx_guard_ptt_why(MHZ(146.52), RADIO_FM, 0, 0), TXG_CARD_WORK);
    mark_same(__LINE__);
    tx_guard_test_fpga(1);
    CHECK_EQ(tx_guard_ptt_why(MHZ(146.52), RADIO_FM, 0, 0), TXG_CARD_WORK);
    mark_same(__LINE__);
    tx_guard_card_work(0);
    /* the PTT held since the start, till it is let go; the key's own hold is
       not the PTT's; no touch since the start: the PTT may key all the same */
    init_transmit_on();
    tx_guard_set_ptt_lock(0);
    st.ptt_told = 0;                    /* as at power-on */
    tx_guard_ptt(1);
    CHECK_EQ(tx_guard_ptt_why(MHZ(146.52), RADIO_FM, 0, 0), TXG_HELD_START);
    mark_same(__LINE__);
    tx_guard_ptt(0);
    CHECK_EQ(tx_guard_ptt_why(MHZ(146.52), RADIO_FM, 0, 0), TXG_OK);
    st.key_told = st.key_open = 0;
    tx_guard_key(1);
    au.hand = 0;
    CHECK_EQ(tx_guard_ptt_why(MHZ(146.52), RADIO_FM, 0, 0), TXG_OK);
    mark_same(__LINE__);
    /* the test FPGA not allowed; the time-out till the PTT is let go; a fault */
    init_transmit_on();
    tx_guard_set_ptt_lock(0);
    tx_guard_test_fpga(1);
    CHECK_EQ(tx_guard_ptt_why(MHZ(146.52), RADIO_FM, 0, 0), TXG_TEST_FPGA);
    mark_same(__LINE__);
    init_transmit_on();
    tx_guard_set_ptt_lock(0);
    tx_guard_set_tot(1);
    tx_guard_ptt(1);
    tx_guard_keyed(1);
    run_for(65000);
    tx_guard_keyed(0);
    CHECK_EQ(tx_guard_ptt_why(MHZ(146.52), RADIO_FM, 0, 0), TXG_TIME_OUT);
    mark_same(__LINE__);
    tx_guard_ptt(0);
    CHECK_EQ(tx_guard_ptt_why(MHZ(146.52), RADIO_FM, 0, 0), TXG_OK);
    tx_guard_keyed(1);
    for (int i = 0; i < TX_GUARD_WATCH_TICKS + 2; i++)
        tx_guard_watch();
    CHECK_EQ(tx_guard_ptt_why(MHZ(146.52), RADIO_FM, 0, 0), TXG_FAULT);
    mark_same(__LINE__);
    for (int w = 0; w < 31; w++)        /* each was met */
        if (w == TXG_OK || w == TXG_TX_OFF || w == TXG_OUT_OF_BAND || w == TXG_NO_MODE || w == TXG_LOCKED || w == TXG_REGION ||
            w == TXG_PTT_LOCK || w == TXG_RX_ONLY || w == TXG_RX_PAGE || w == TXG_DSB_DATA || w == TXG_BUSY ||
            w == TXG_CP_RX_ONLY || w == TXG_CP_WAIT || w == TXG_CP_NOT || w == TXG_CARD_WORK || w == TXG_HELD_START || w == TXG_TEST_FPGA || w == TXG_TIME_OUT || w == TXG_FAULT)
            CHECK(mark_said >> w & 1);
    tx_guard_init();
}

/* ---- the PA's temperature as fed, the supply, the flapping PTT (stock's
 * transmit protections, docs/IDEAS.md; 2026-12-26) */

static uint32_t rd_n;                   /* reports so far */
static uint32_t rd(int counts)          /* one more, of @counts */
{
    rd_n = rd_n >= 0xFFFF ? 1 : rd_n + 1;
    return rd_n << 16 | (uint32_t)counts;
}

/* the radio cool, read, on DC at @vdl with this radio-like calibration */
static const uint8_t cal_v[4] = { 130, 118, 66, 59 };   /* 13.0 V, 11.8, 6.6, 5.9: made up */
static const uint8_t drv[8] = { 0x24, 0x24, 0x3a, 0x4c, 0x6e, 0x92, 0xc8, 0xc8 };
static unsigned pw_polls;
static uint32_t vdl_last;

static void supply(uint32_t ms, int vdl, int power)
{
    vdl_last = rd(vdl);
    tx_guard_supply_feed(ms, vdl_last, 0, power, ++pw_polls, 0);
}

static void healthy(void)
{
    tx_guard_init();
    tx_guard_set_ptt_lock(0);
    CHECK_EQ(tx_guard_supply_cal(cal_v), 1);
    tx_guard_temp_feed(10, rd(96), 0);
    supply(10, 700, TXG_PWR_DC);
    CHECK_EQ(tx_guard_ceiling(), 100);
}

static const int every_source[] = {
    TXG_SRC_MIC, TXG_SRC_BT, TXG_SRC_ASKED, TXG_SRC_KEY, TXG_SRC_VOX, TXG_SRC_AUTO, TXG_SRC_FT8, TXG_SRC_WSPR,
    TXG_SRC_BEACON, TXG_SRC_DIGI, TXG_SRC_BBS, TXG_SRC_CW, TXG_SRC_WEB, TXG_SRC_RTTY, TXG_SRC_PSK, TXG_SRC_HELL,
    TXG_SRC_SWEEP, TXG_SRC_SWEEP_ID, TXG_SRC_TBEACON, TXG_SRC_FT4, TXG_SRC_SSTV, TXG_SRC_JT65, TXG_SRC_OLIVIA,
    TXG_SRC_DVMEM, TXG_SRC_DVREPLY, TXG_SRC_FELD, TXG_SRC_DTMF, TXG_SRC_VMEM, TXG_SRC_ARDOP, TXG_SRC_USBAUDIO,
    TXG_SRC_XARA, TXG_SRC_HOTSPOT, TXG_SRC_JS8, TXG_SRC_DVPIC, TXG_SRC_TUNE, TXG_SRC_JT9,
};
#define N_EVERY (int)(sizeof every_source / sizeof every_source[0])

/* @n reports of @c, 100 ms apart */
static void temps(int n, int c)
{
    while (n-- > 0)
        tx_guard_temp_feed(100, rd(c), 0);
}

/* every source refused with @why, and the mic's mark the same */
static void all_refused(int why, int line)
{
    for (int i = 0; i < N_EVERY; i++) {
        int got = tx_guard_may_key(every_source[i], MHZ(146.52), RADIO_FM, 0);

        if (got != why)
            printf("  line %d: source %d answered %d, not %d\n", line, every_source[i], got, why);
        CHECK_EQ(got, why);
    }
    CHECK_EQ(tx_guard_ptt_why(MHZ(146.52), RADIO_FM, 0, 0), why);
    CHECK_EQ(tx_guard_ptt_why(MHZ(14.2), RADIO_USB, 0, 0), why);
}

static int mic(void)
{
    int why = tx_guard_may_key(TXG_SRC_MIC, MHZ(146.52), RADIO_FM, 0);

    CHECK_EQ(tx_guard_ptt_why(MHZ(146.52), RADIO_FM, 0, 0), why);   /* the screen's mark agrees */
    return why;
}

/* the program ending (drivers/tx_leave.h): refused, every source; an
 * update's end does not take it back, nor this the update's */
static void leaving_refuses(void)
{
    healthy();
    CHECK_EQ(tx_guard_leaving(), 0);
    CHECK_EQ(mic(), TXG_OK);
    tx_guard_leave(1);
    CHECK_EQ(tx_guard_leaving(), 1);
    CHECK_EQ(tx_guard_card_working(), 1);
    all_refused(TXG_CARD_WORK, __LINE__);
    CHECK(tx_guard_enabled());
    tx_guard_card_work(1);
    tx_guard_card_work(0);
    CHECK_EQ(mic(), TXG_CARD_WORK);
    tx_guard_card_work(1);
    tx_guard_leave(0);
    CHECK_EQ(tx_guard_card_working(), 1);
    CHECK_EQ(mic(), TXG_CARD_WORK);
    tx_guard_card_work(0);
    CHECK_EQ(mic(), TXG_OK);
    tx_guard_leave(1);
    tx_guard_init();
    CHECK_EQ(tx_guard_leaving(), 0);
}

static void temp_stale(void)
{
    struct tx_guard_thermal t;
    char n[64];

    CHECK_EQ(N_EVERY, TXG_SRC_N);
    /* power-on: no reading, no transmit, from anything; 1023 is none yet */
    tx_guard_init();
    CHECK_EQ(mic(), TXG_OK);            /* not fed at all: the older tests' world */
    tx_guard_temp_feed(10, 0, 0);
    all_refused(TXG_TEMP_STALE, __LINE__);
    CHECK(tx_guard_note(n, sizeof n));
    CHECK_STR(n, "TX refused:\nPA temperature not read");
    for (int i = 0; i < 1000; i++)
        tx_guard_temp_feed(10, 0, 0);
    CHECK_EQ(mic(), TXG_TEMP_STALE);
    tx_guard_temp_feed(10, rd(1023), 0);
    CHECK_EQ(mic(), TXG_TEMP_STALE);
    CHECK(!tx_guard_hot());             /* no sample yet: no sensor fault said */
    tx_guard_thermal(&t);
    CHECK_EQ(t.counts, -1);
    /* the first good one: at once */
    tx_guard_temp_feed(10, rd(96), 0);
    CHECK_EQ(mic(), TXG_OK);
    CHECK_EQ(tx_guard_drive_target(drv, 100, -1), 0xc8);
    /* the same value again and again, each a new report: never stale (twice
       a second, as in receive; ten times, as in transmit) */
    for (int i = 0; i < 12000; i++) {
        tx_guard_temp_feed(10, i % (i < 6000 ? 50 : 10) ? rd_n << 16 | 96 : rd(96), 0);
        CHECK_EQ(tx_guard_latched(), TXG_OK);
    }
    CHECK_EQ(tx_guard_drive_target(drv, 100, -1), 0xc8);
    /* the count's wrap is a new one too */
    rd_n = 0xFFFE;
    for (int i = 0; i < 4; i++) {
        tx_guard_temp_feed(1500, rd(96), 0);
        tx_guard_thermal(&t);
        CHECK_EQ(t.age_ms, 0);
    }
    /* the same count: old, whatever its value says. 2 s MIN, 5 s none */
    tx_guard_keyed(1);
    for (int ms = 10; ms <= 6000; ms += 10) {
        tx_guard_temp_feed(10, rd_n << 16 | 96, 0);
        CHECK_EQ(tx_guard_latched(), ms >= 5000 ? TXG_TEMP_STALE : TXG_OK);
        CHECK_EQ(tx_guard_drive_target(drv, 100, -1), ms >= 2000 ? drv[0] : 0xc8);
        CHECK_EQ(tx_guard_drive_target(drv, 100, 0xFF), ms >= 2000 ? drv[0] : 0xc8);
    }
    CHECK(tx_guard_note(n, sizeof n));
    CHECK_STR(n, "TX inhibited:\nPA temperature not read");
    tx_guard_keyed(0);
    CHECK_EQ(tx_guard_clear(), 0);
    all_refused(TXG_TEMP_STALE, __LINE__);      /* "tx clear" does not make it read */
    /* back after three new ones, not one */
    tx_guard_temp_feed(10, rd(96), 0);
    CHECK_EQ(mic(), TXG_TEMP_STALE);
    tx_guard_temp_feed(10, rd(96), 0);
    CHECK_EQ(mic(), TXG_TEMP_STALE);
    tx_guard_temp_feed(10, rd(96), 0);
    CHECK_EQ(mic(), TXG_OK);
    CHECK_EQ(tx_guard_drive_target(drv, 100, -1), 0xc8);
    /* one every 2.5 s: at MIN and stays there, no flapping */
    tx_guard_temp_feed(2500, rd_n << 16 | 96, 0);
    for (int i = 0; i < 20; i++) {
        tx_guard_temp_feed(10, rd(96), 0);
        CHECK_EQ(tx_guard_drive_target(drv, 100, -1), drv[0]);
        for (int k = 0; k < 250; k++)
            tx_guard_temp_feed(10, rd_n << 16 | 96, 0);
        CHECK_EQ(tx_guard_drive_target(drv, 100, -1), drv[0]);
    }
    /* the radio task away for long, the reading new meanwhile: not old */
    healthy();
    tx_guard_temp_feed(60000, rd(96), 0);
    CHECK_EQ(mic(), TXG_OK);
    CHECK_EQ(tx_guard_drive_target(drv, 100, -1), 0xc8);
    /* and not new: old at once */
    tx_guard_temp_feed(60000, rd_n << 16 | 96, 0);
    CHECK_EQ(mic(), TXG_TEMP_STALE);
}

static void temp_fed(void)
{
    struct tx_guard_thermal t;
    char n[64];
    int down = 0, stop = 0, cool = 3;

    /* up and down twice, one count a report, against stock's own rules; the
       way back at the third report under 371 */
    healthy();
    for (int leg = 0; leg < 4; leg++)
        for (int i = 0; i <= 900; i++) {
            int c = 7 + (leg & 1 ? 900 - i : i);

            tx_guard_temp_feed(100, rd(c), 0);
            cool = c < 371 ? cool + 1 : 0;
            if (cool >= 3)
                down = stop = 0;
            if (c >= 531)
                down = 1;
            if (c >= 598)
                stop = 1;
            tx_guard_thermal(&t);
            CHECK_EQ(t.counts, c);
            CHECK_EQ(t.down, down);
            CHECK_EQ(t.stop, stop);
            CHECK_EQ(tx_guard_latched(), stop ? TXG_HOT : TXG_OK);
            CHECK_EQ(tx_guard_drive_target(drv, 100, -1), down ? drv[0] : 0xc8);
            CHECK_EQ(tx_guard_drive_target(drv, 100, 0xFF), down ? drv[0] : 0xc8);
        }
    /* hot in a transmission: the latch radio.c cuts on; no key, no clear,
       no time ends it, only under 371 */
    healthy();
    CHECK_EQ(mic(), TXG_OK);
    tx_guard_keyed(1);
    tx_guard_temp_feed(100, rd(560), 0);
    CHECK_EQ(tx_guard_latched(), TXG_OK);
    CHECK(tx_guard_note(n, sizeof n));
    CHECK_STR(n, "TX power held at MIN:\nPA temperature");
    CHECK_EQ(tx_guard_slew(0xc8, tx_guard_drive_target(drv, 100, -1)), drv[0]);     /* down at once */
    tx_guard_temp_feed(100, rd(598), 0);
    CHECK_EQ(tx_guard_latched(), TXG_HOT);
    CHECK(tx_guard_note(n, sizeof n));
    CHECK_STR(n, "TX inhibited:\nPA temperature");
    tx_guard_keyed(0);
    tx_guard_ptt(0);
    CHECK_EQ(tx_guard_clear(), 0);
    all_refused(TXG_HOT, __LINE__);
    tx_guard_temp_feed(100, rd(371), 0);
    all_refused(TXG_HOT, __LINE__);
    temps(2, 370);
    all_refused(TXG_HOT, __LINE__);
    temps(1, 370);
    CHECK_EQ(mic(), TXG_OK);
    /* the sensor: open, shorted, gone after it was there */
    for (int c = 0; c < 1024; c++) {
        healthy();
        temps(3, c);
        CHECK_EQ(tx_guard_latched(), c <= 6 || c >= 983 ? TXG_TEMP_SENSOR : c >= 598 ? TXG_HOT : TXG_OK);
    }
    all_refused(TXG_TEMP_SENSOR, __LINE__);
    CHECK_STR(tx_guard_why_text(TXG_TEMP_SENSOR), "PA temperature sensor");
    temps(2, 300);
    all_refused(TXG_TEMP_SENSOR, __LINE__);
    temps(1, 300);
    CHECK_EQ(mic(), TXG_OK);
    /* folded back and hot together: one ending does not end the other */
    healthy();
    CHECK_EQ(mic(), TXG_OK);
    tx_guard_keyed(1);
    for (int i = 0; i < TX_GUARD_FOLD_PASSES; i++)
        tx_guard_swr(tx_guard_gamma_of(40), 500);
    CHECK(tx_guard_folded());
    tx_guard_temp_feed(100, rd(540), 0);
    temps(3, 100);
    CHECK(!st.temp_down);
    CHECK_EQ(tx_guard_drive_target(drv, 100, -1), drv[0]);
    tx_guard_keyed(0);
    tx_guard_temp_feed(100, rd(540), 0);
    tx_guard_keyed(1);
    CHECK_EQ(tx_guard_drive_target(drv, 100, -1), drv[0]);
    tx_guard_keyed(0);
}

/* "tx temp N": the hotter of the two only, USB only, gone at a start */
static void temp_forced(void)
{
    struct tx_guard_thermal t;

    healthy();
    CHECK_EQ(tx_guard_temp_force(600, 0), -1);
    CHECK_EQ(tx_guard_temp_force(1024, 1), -1);
    CHECK_EQ(tx_guard_temp_force(-2, 1), -1);
    CHECK_EQ(tx_guard_console_ok("temp", 0), 0);
    CHECK_EQ(tx_guard_console_ok("temp", 1), 1);
    tx_guard_temp_feed(10, rd_n << 16 | 96, 0);
    CHECK_EQ(mic(), TXG_OK);
    /* never looser: every sensor value with a set of forced ones */
    for (int real = 0; real < 1024; real++)
        for (int f = 0; f < 1024; f += 31) {
            int l0, d0;

            healthy();
            tx_guard_temp_feed(10, rd(real), 0);
            l0 = tx_guard_latched(), d0 = tx_guard_drive_target(drv, 100, -1);
            CHECK_EQ(tx_guard_temp_force(f, 1), 0);
            tx_guard_temp_feed(10, rd_n << 16 | (uint32_t)real, 0);
            CHECK(l0 == TXG_OK || tx_guard_latched() != TXG_OK);        /* refused stays refused */
            CHECK(tx_guard_drive_target(drv, 100, -1) <= d0);
            tx_guard_thermal(&t);
            CHECK_EQ(t.real, real);
            CHECK_EQ(t.counts, real <= 6 || real >= 983 || real > f ? real : f);
        }
    /* at the next poll, without a new reading; ended, the sensor's again */
    healthy();
    CHECK_EQ(tx_guard_temp_force(598, 1), 0);
    tx_guard_temp_feed(10, 0x10000u * rd_n | 96, 0);
    all_refused(TXG_HOT, __LINE__);
    CHECK_EQ(tx_guard_temp_force(-1, 1), 0);
    tx_guard_temp_feed(10, 0x10000u * rd_n | 96, 0);
    CHECK_EQ(mic(), TXG_HOT);           /* the sensor's own next three end it */
    temps(3, 96);
    CHECK_EQ(mic(), TXG_OK);
    CHECK_EQ(tx_guard_temp_force(598, 1), 0);   /* the same after a long cool time */
    tx_guard_temp_feed(10, 0x10000u * rd_n | 96, 0);
    CHECK_EQ(tx_guard_temp_force(-1, 1), 0);
    tx_guard_temp_feed(10, 0x10000u * rd_n | 96, 0);
    CHECK_EQ(mic(), TXG_HOT);
    temps(2, 96);
    CHECK_EQ(mic(), TXG_HOT);
    temps(1, 96);
    CHECK_EQ(mic(), TXG_OK);
    /* it is no reading: old stays old */
    CHECK_EQ(tx_guard_temp_force(100, 1), 0);
    tx_guard_temp_feed(5000, 0x10000u * rd_n | 96, 0);
    CHECK_EQ(mic(), TXG_TEMP_STALE);
    healthy();                          /* a start: gone */
    tx_guard_thermal(&t);
    CHECK_EQ(t.forced, -1);
}

static void supply_curve(void)
{
    /* the conversion [FW 0x200625A8], worked out by hand: 13.0 V 667 */
    static const struct { int v, asked, drive; } at[] = {
        { 291, 200, 0 }, { 0, 200, 0 }, { 292, 200, 110 }, { 310, 200, 128 }, { 310, 100, 100 },
        { 328, 200, 146 }, { 500, 200, 146 }, { 603, 200, 146 }, { 603, 120, 120 },
        { 604, 200, 173 }, { 635, 200, 186 }, { 667, 200, 200 }, { 900, 200, 200 },
        { 604, 120, 120 }, { 635, 160, 146 + 3 }, { 667, 160, 160 },
    };
    struct tx_guard_supply s;

    CHECK_EQ(tx_guard_vdl_of(130), 667);
    CHECK_EQ(tx_guard_vdl_of(118), 603);
    CHECK_EQ(tx_guard_vdl_of(66), 328);
    CHECK_EQ(tx_guard_vdl_of(59), 291);
    CHECK_EQ(tx_guard_vdl_mv(674) / 100, 131);          /* Bruce's radio: 13.1 V, 12.5, 12.5 */
    CHECK_EQ(tx_guard_vdl_mv(642) / 100, 125);
    CHECK_EQ(tx_guard_vdl_mv(-1), -1);
    CHECK_EQ(tx_guard_supply_drive(drv, 200), 200);     /* not fed: not held */
    for (unsigned i = 0; i < sizeof at / sizeof at[0]; i++) {
        healthy();
        supply(10, at[i].v, TXG_PWR_DC);
        CHECK_EQ(tx_guard_supply_drive(drv, (uint8_t)at[i].asked), at[i].drive);
    }
    /* never above what was asked, never lower for more volts */
    for (int d = 0; d < 256; d += 5) {
        int last = 0;

        healthy();
        tx_guard_supply_feed(10, rd(0), 0, TXG_PWR_DC, ++pw_polls, 0);
        for (int v = 0; v < 1020; v++) {
            int c;

            tx_guard_init();
            tx_guard_supply_cal(cal_v);
            supply(10, v, TXG_PWR_DC);
            c = tx_guard_supply_drive(drv, (uint8_t)d);
            CHECK(c <= d && c >= last);
            last = c;
        }
        CHECK_EQ(last, d);
    }
    /* the filter: down at once, up only past 20 counts */
    healthy();
    supply(10, 640, TXG_PWR_DC);
    tx_guard_supply(&s);
    CHECK_EQ(s.level, 640);
    supply(10, 660, TXG_PWR_DC);
    tx_guard_supply(&s);
    CHECK_EQ(s.level, 640);
    for (int v = 640; v <= 660; v++) {  /* up to 20 more: as it was, not lower */
        supply(10, v, TXG_PWR_DC);
        tx_guard_supply(&s);
        CHECK_EQ(s.level, 640);
    }
    supply(10, 661, TXG_PWR_DC);
    tx_guard_supply(&s);
    CHECK_EQ(s.level, 641);
    supply(10, 600, TXG_PWR_DC);
    tx_guard_supply(&s);
    CHECK_EQ(s.level, 600);
    /* thresholds not read, or not believable: 5 W, never more */
    {
        static const uint8_t bad[][4] = {
            { 0xFF, 0xFF, 0xFF, 0xFF }, { 0, 0, 0, 0 }, { 118, 130, 66, 59 }, { 130, 118, 59, 66 },
            { 130, 118, 120, 59 }, { 130, 130, 66, 59 }, { 151, 118, 66, 59 }, { 130, 118, 66, 49 }, { 130, 118, 66, 66 },
        };

        for (int i = -1; i < (int)(sizeof bad / sizeof bad[0]); i++) {
            healthy();
            CHECK_EQ(tx_guard_supply_cal(i < 0 ? 0 : bad[i]), 0);
            supply(10, 700, TXG_PWR_DC);
            CHECK_EQ(tx_guard_ceiling(), 50);
            CHECK_EQ(tx_guard_drive_target(drv, 100, -1), 0x92);
            CHECK_EQ(tx_guard_drive_target(drv, 100, 0xFF), 0x92);
            CHECK_EQ(mic(), TXG_OK);
        }
    }
    /* too low to transmit: refused; cut after three readings, drive 0 at once */
    healthy();
    supply(10, 291, TXG_PWR_BATTERY);
    all_refused(TXG_SUPPLY, __LINE__);
    CHECK_EQ(tx_guard_clear(), 0);
    CHECK_EQ(mic(), TXG_SUPPLY);
    supply(10, 311, TXG_PWR_BATTERY);   /* the filter holds it */
    CHECK_EQ(mic(), TXG_SUPPLY);
    supply(10, 1023, TXG_PWR_BATTERY);  /* and no sample does not clear it */
    CHECK_EQ(mic(), TXG_SUPPLY);
    supply(10, 330, TXG_PWR_BATTERY);
    CHECK_EQ(mic(), TXG_OK);
    tx_guard_keyed(1);
    supply(10, 280, TXG_PWR_BATTERY);
    CHECK_EQ(tx_guard_latched(), TXG_OK);
    CHECK_EQ(tx_guard_drive_target(drv, 100, -1), 0);
    supply(10, 280, TXG_PWR_BATTERY);
    CHECK_EQ(tx_guard_latched(), TXG_OK);
    supply(10, 280, TXG_PWR_BATTERY);
    CHECK_EQ(tx_guard_latched(), TXG_SUPPLY);
    tx_guard_keyed(0);
}

/* TX Delay: the steps, stock's band groups by the transmit frequency, and
 * nothing but 0 or 10..30 ms from any value */
static void tx_delay(void)
{
    static const struct { uint32_t hz; int g; } at[] = {
        { 1800000, TXG_DLY_HF }, { 14200000, TXG_DLY_HF }, { 29700000, TXG_DLY_HF }, { 50000000, TXG_DLY_50 },
        { 54000000, TXG_DLY_50 }, { 70000000, TXG_DLY_70 }, { 70500000, TXG_DLY_70 }, { 144000000, TXG_DLY_144 },
        { 148000000, TXG_DLY_144 }, { 420000000, TXG_DLY_430 }, { 450000000, TXG_DLY_430 }, { 0, TXG_DLY_HF },
        { 0xFFFFFFFFu, TXG_DLY_430 },
    };
    static const int ms[] = { 0, 10, 15, 20, 25, 30 };
    static const char *const name[] = { "HF", "50", "70", "144", "430" };

    for (int s = -300; s <= 300; s++)
        CHECK_EQ(tx_guard_delay_ms_of(s), s >= 0 && s <= 5 ? ms[s] : 0);
    CHECK_EQ(ms[5], TX_GUARD_DELAY_MAX_MS);
    for (int g = 0; g < TXG_DLY_N; g++) {
        CHECK_EQ(tx_guard_delay_step(g), 0);        /* off until set */
        CHECK_STR(tx_guard_delay_name(g), name[g]);
    }
    for (unsigned i = 0; i < sizeof at / sizeof at[0]; i++) {
        CHECK_EQ(tx_guard_delay_group(at[i].hz), at[i].g);
        CHECK_EQ(tx_guard_delay_ms(at[i].hz), 0);
    }
    for (int g = 0; g < TXG_DLY_N; g++)
        tx_guard_set_delay(g, g + 1);
    for (unsigned i = 0; i < sizeof at / sizeof at[0]; i++)
        CHECK_EQ(tx_guard_delay_ms(at[i].hz), ms[at[i].g + 1]);
    for (int g = 0; g < TXG_DLY_N; g++)
        for (int s = -300; s <= 300; s++) {
            tx_guard_set_delay(g, s);
            CHECK_EQ(tx_guard_delay_step(g), s >= 0 && s <= 5 ? s : 0);
        }
    tx_guard_set_delay(-1, 3);
    tx_guard_set_delay(TXG_DLY_N, 3);
    for (int g = -1; g <= TXG_DLY_N; g++)
        CHECK_EQ(tx_guard_delay_step(g), 0);
    CHECK_STR(tx_guard_delay_name(-1), "?");
    CHECK_STR(tx_guard_delay_name(TXG_DLY_N), "?");
}

/* the supply too high (15.9 V, VDL 821): MIN at the first reading, refused
 * and cut at the third, back after three running under 801 */
/* the supply's own latch, whatever else is latched (no temperature is fed
 * at a bare start) */
static int st_supply_why(void)
{
    struct tx_guard_supply s;

    tx_guard_supply(&s);
    return s.high < TX_GUARD_HIGH_N ? 0 : ps.wait ? TXG_SUPPLY_WAIT : TXG_SUPPLY_HIGH;
}

static void supply_too_high(void)
{
    static const int power[] = { TXG_PWR_DC, TXG_PWR_BATTERY, TXG_PWR_USB, -1 };
    struct tx_guard_supply s;
    char n[80];

    CHECK_EQ(TX_GUARD_VDL_HIGH, 821);   /* the first count that is 15.9 V, rounded, on the scale the low side has */
    CHECK_EQ((tx_guard_vdl_mv(TX_GUARD_VDL_HIGH) + 5) / 10, 1590);
    CHECK_EQ((tx_guard_vdl_mv(TX_GUARD_VDL_HIGH - 1) + 5) / 10, 1588);
    CHECK_EQ((tx_guard_vdl_mv(TX_GUARD_VDL_HIGH_BACK) + 5) / 10, 1552);
    /* every reading, whatever the source, the thresholds read or not */
    for (int cal = 0; cal < 2; cal++)
        for (int p = 0; p < 4; p++)
            for (int v = 0; v < 1024; v++) {
                healthy();
                if (!cal)
                    tx_guard_supply_cal(0);
                supply(10, 700, power[p]);
                for (int k = 1; k <= 5; k++) {
                    supply(10, v, power[p]);
                    tx_guard_supply(&s);
                    CHECK_EQ(s.high, v < 821 ? 0 : k < 3 ? k : 3);
                    if (v >= 821) {
                        CHECK(tx_guard_drive_target(drv, 100, -1) <= drv[0]);
                        CHECK(tx_guard_drive_target(drv, 100, 0xFF) <= drv[0]);
                        CHECK_EQ(tx_guard_latched(), k < 3 ? TXG_OK : TXG_SUPPLY_HIGH);
                    } else {
                        CHECK(tx_guard_latched() != TXG_SUPPLY_HIGH);
                    }
                }
            }
    /* refused, whoever asks; "tx clear" does not end it; every reading of
       801 and over starts the way back again */
    healthy();
    tx_guard_note(n, sizeof n);
    for (int k = 0; k < 3; k++)
        supply(500, 830, TXG_PWR_DC);
    CHECK_EQ(tx_guard_note(n, sizeof n), 0);    /* receiving: nothing was cut, so nothing is said until somebody keys */
    all_refused(TXG_SUPPLY_HIGH, __LINE__);
    CHECK_STR(tx_guard_why_text(TXG_SUPPLY_HIGH), "supply voltage too high");
    CHECK_EQ(tx_guard_clear(), 0);
    CHECK_EQ(mic(), TXG_SUPPLY_HIGH);
    for (int k = 0; k < 20; k++) {
        supply(500, k % 3 == 2 ? 799 + k : 800, TXG_PWR_DC);
        CHECK_EQ(mic(), TXG_SUPPLY_HIGH);
        CHECK_EQ(tx_guard_drive_target(drv, 100, -1), drv[0]);
    }
    supply(500, 810, TXG_PWR_DC);
    supply(500, 800, TXG_PWR_DC);
    supply(500, 800, TXG_PWR_DC);
    CHECK_EQ(mic(), TXG_SUPPLY_HIGH);
    for (int k = 0; k < 100; k++)       /* polls without a new reading count nothing */
        tx_guard_supply_feed(10, vdl_last, 0, TXG_PWR_DC, pw_polls, 0);
    CHECK_EQ(mic(), TXG_SUPPLY_HIGH);
    supply(500, 800, TXG_PWR_DC);
    CHECK_EQ(mic(), TXG_OK);
    CHECK_EQ(tx_guard_drive_target(drv, 100, -1), drv[6]);
    /* and it does not come back with one reading more */
    supply(500, 821, TXG_PWR_DC);
    CHECK_EQ(mic(), TXG_OK);
    /* from the start, before any reading: the sub-CPU's "no sample yet".
       Refused and at MIN as a high one is, poll for poll; only the words
       differ. The first real reading, high: too high it is */
    for (int real = 0; real < 1023; real += 11) {
        init_transmit_on();
        tx_guard_set_ptt_lock(0);
        for (int k = 1; k <= 6; k++) {
            supply(100, 1023, TXG_PWR_DC);
            tx_guard_supply(&s);
            CHECK_EQ(s.high, k < 3 ? k : 3);
        }
        CHECK_EQ(st_supply_why(), TXG_SUPPLY_WAIT);
        tx_guard_temp_feed(10, rd(96), 0);      /* the PA cool and read: the supply alone refuses */
        CHECK_EQ(tx_guard_latched(), TXG_SUPPLY_WAIT);
        if (!real)
            all_refused(TXG_SUPPLY_WAIT, __LINE__);
        CHECK_EQ(mic(), TXG_SUPPLY_WAIT);
        CHECK_EQ(s.wait, 1);
        CHECK_STR(tx_guard_why_text(TXG_SUPPLY_WAIT), "supply voltage not read yet");
        CHECK_EQ(tx_guard_drive_target(drv, 100, -1), drv[0]);
        for (int k = 1; k <= 3; k++) {
            supply(100, real, TXG_PWR_DC);
            CHECK_EQ(st_supply_why(), real >= 821 ? TXG_SUPPLY_HIGH : real > 800 || k < 3 ? TXG_SUPPLY_WAIT : 0);
        }
        for (int k = 0; k < 3; k++)
            supply(100, 700, TXG_PWR_DC);
        CHECK_EQ(st_supply_why(), 0);
        for (int k = 0; k < 3; k++)     /* the end of the scale later on: too high */
            supply(100, 1023, TXG_PWR_DC);
        CHECK_EQ(st_supply_why(), TXG_SUPPLY_HIGH);
        tx_guard_supply(&s);
        CHECK_EQ(s.wait, 0);
    }
    /* one false one: MIN until three good ones, under 821 is good then */
    healthy();
    CHECK_EQ(mic(), TXG_OK);
    tx_guard_keyed(1);
    supply(100, 1023, TXG_PWR_DC);
    CHECK_EQ(tx_guard_latched(), TXG_OK);
    CHECK_EQ(tx_guard_drive_target(drv, 100, -1), drv[0]);
    for (int k = 0; k < 3; k++) {
        CHECK_EQ(tx_guard_drive_target(drv, 100, 0xFF), drv[0]);
        supply(100, 815, TXG_PWR_DC);
        CHECK_EQ(tx_guard_latched(), TXG_OK);
    }
    CHECK_EQ(tx_guard_drive_target(drv, 100, -1), drv[6]);
    /* three, not running, are a supply that is too high; two then three good are not */
    supply(100, 822, TXG_PWR_DC);
    supply(100, 700, TXG_PWR_DC);
    supply(100, 822, TXG_PWR_DC);
    supply(100, 700, TXG_PWR_DC);
    supply(100, 700, TXG_PWR_DC);
    CHECK_EQ(tx_guard_latched(), TXG_OK);
    tx_guard_note(n, sizeof n);
    supply(100, 822, TXG_PWR_DC);
    CHECK_EQ(tx_guard_latched(), TXG_SUPPLY_HIGH);
    CHECK_EQ(tx_guard_note(n, sizeof n), 1);
    CHECK_STR(n, "TX off:\nsupply voltage too high");
    tx_guard_keyed(0);
    CHECK_EQ(mic(), TXG_SUPPLY_HIGH);
    /* rising in a transmission: MIN at 0.1 s, cut at 0.3 s */
    healthy();
    CHECK_EQ(mic(), TXG_OK);
    tx_guard_keyed(1);
    supply(100, 821, TXG_PWR_DC);
    CHECK_EQ(tx_guard_drive_target(drv, 100, -1), drv[0]);
    supply(100, 821, TXG_PWR_DC);
    CHECK_EQ(tx_guard_latched(), TXG_OK);
    supply(100, 821, TXG_PWR_DC);
    CHECK_EQ(tx_guard_latched(), TXG_SUPPLY_HIGH);
    tx_guard_keyed(0);
    /* the bench's made-up one: the USB console only; higher only; no more
       power from it */
    for (int real = 280; real < 1024; real += 5)
        for (int f = 0; f < 1024; f += 7) {
            int d0, c0;

            healthy();
            for (int k = 0; k < 3; k++)
                supply(100, real, TXG_PWR_DC);
            d0 = tx_guard_drive_target(drv, 100, -1), c0 = tx_guard_ceiling();
            healthy();
            CHECK_EQ(tx_guard_supply_force(f, 1), 0);
            for (int k = 0; k < 3; k++)
                supply(100, real, TXG_PWR_DC);
            CHECK(tx_guard_drive_target(drv, 100, -1) <= d0);
            CHECK_EQ(tx_guard_ceiling(), c0);
            if (real > 292)
                CHECK_EQ(tx_guard_latched(), real >= 821 || f >= 821 ? TXG_SUPPLY_HIGH : TXG_OK);
        }
    healthy();
    CHECK_EQ(tx_guard_supply_force(900, 0), -1);
    CHECK_EQ(tx_guard_supply_force(1024, 1), -1);
    CHECK_EQ(tx_guard_supply_force(-2, 1), -1);
    tx_guard_supply(&s);
    CHECK_EQ(s.forced, -1);
    CHECK_EQ(tx_guard_supply_force(900, 1), 0);
    tx_guard_supply(&s);
    CHECK_EQ(s.forced, 900);
    for (int k = 0; k < 3; k++)
        supply(100, 700, TXG_PWR_DC);
    CHECK_EQ(mic(), TXG_SUPPLY_HIGH);
    CHECK_EQ(tx_guard_supply_force(-1, 1), 0);
    for (int k = 0; k < 3; k++)
        supply(100, 700, TXG_PWR_DC);
    CHECK_EQ(mic(), TXG_OK);
    CHECK_EQ(tx_guard_supply_force(900, 1), 0);
    tx_guard_init();
    tx_guard_supply(&s);
    CHECK_EQ(s.forced, -1);
    CHECK_EQ(tx_guard_console_ok("volt", 0), 0);
    CHECK_EQ(tx_guard_console_ok("volt", 1), 1);
}

static void power_source(void)
{
    static const int off_dc[] = { TXG_PWR_BATTERY, TXG_PWR_USB, -1 };
    struct tx_guard_supply s;
    int d;

    CHECK_EQ(tx_guard_drive_of(drv, TX_GUARD_BATT_MAX_PCT), drv[5]);    /* the table's 5 W point */
    /* not DC: 5 W, whoever asks, by hand too; DC: all of it */
    for (int i = 0; i < 3; i++) {
        tx_guard_init();
        tx_guard_supply_cal(cal_v);
        supply(10, 700, off_dc[i]);
        CHECK_EQ(tx_guard_ceiling(), 50);
        CHECK_EQ(tx_guard_ceiling_now(), 50);
        CHECK_EQ(tx_guard_power(100), 50);
        CHECK_EQ(tx_guard_drive_target(drv, 100, -1), 0x92);
        CHECK_EQ(tx_guard_drive_target(drv, 100, 0xFF), 0x92);
        CHECK_EQ(tx_guard_drive_target(drv, 10, -1), 0x4c);
    }
    healthy();
    CHECK_EQ(tx_guard_drive_target(drv, 100, -1), 0xc8);
    /* DC says the charger, but its voltage says a battery, or nothing */
    supply(10, 603, TXG_PWR_DC);
    CHECK_EQ(tx_guard_ceiling(), 50);
    healthy();
    supply(10, 1020, TXG_PWR_DC);
    CHECK_EQ(tx_guard_ceiling(), 50);
    healthy();
    for (int i = 0; i < 199; i++)
        tx_guard_supply_feed(10, vdl_last, 0, TXG_PWR_DC, ++pw_polls, 0);
    CHECK_EQ(tx_guard_ceiling(), 100);
    tx_guard_supply_feed(10, vdl_last, 0, TXG_PWR_DC, ++pw_polls, 0);
    CHECK_EQ(tx_guard_ceiling(), 50);   /* VDL not new for 2 s */
    /* the charger silent (-1), or its last word not new: 3 s, then no DC */
    for (int silent = 0; silent < 2; silent++) {
        healthy();
        for (int i = 0; i < 299; i++)
            tx_guard_supply_feed(10, rd(700), 0, silent ? -1 : TXG_PWR_DC, pw_polls, 0);
        CHECK_EQ(tx_guard_ceiling(), 100);
        tx_guard_supply_feed(10, rd(700), 0, silent ? -1 : TXG_PWR_DC, pw_polls, 0);
        CHECK_EQ(tx_guard_ceiling(), 50);
        supply(10, 700, TXG_PWR_DC);
        CHECK_EQ(tx_guard_ceiling(), 100);
    }
    /* DC pulled in a transmission: down at once, and DC back raises nothing
       before the next key-up, by the charger's word and by the voltage */
    for (int how = 0; how < 3; how++) {
        healthy();
        CHECK_EQ(mic(), TXG_OK);
        tx_guard_keyed(1);
        supply(10, 700, TXG_PWR_DC);
        d = tx_guard_slew(0xc8, tx_guard_drive_target(drv, 100, -1));
        CHECK_EQ(d, 0xc8);
        supply(10, how == 0 ? 700 : 420, how == 1 ? TXG_PWR_DC : TXG_PWR_BATTERY);
        d = tx_guard_slew((uint8_t)d, tx_guard_drive_target(drv, 100, -1));
        CHECK_EQ(d, 0x92);              /* 5 W in one poll */
        if (how == 1) {                 /* the voltage alone: for good at its second */
            supply(10, 420, TXG_PWR_DC);
            d = tx_guard_slew((uint8_t)d, tx_guard_drive_target(drv, 100, -1));
            CHECK_EQ(d, 0x92);
        }
        for (int i = 0; i < 100; i++) {
            supply(10, 700, TXG_PWR_DC);
            d = tx_guard_slew((uint8_t)d, tx_guard_drive_target(drv, 100, -1));
            CHECK_EQ(d, 0x92);
            CHECK_EQ(tx_guard_ceiling(), 50);
        }
        tx_guard_supply(&s);
        CHECK(!s.dc && s.kept);
        CHECK_STR(tx_guard_ceiling_text(), "external DC was lost in this transmission");
        tx_guard_keyed(0);
        CHECK_EQ(mic(), TXG_OK);
        tx_guard_keyed(1);
        CHECK_EQ(tx_guard_ceiling(), 100);
        tx_guard_keyed(0);
    }
    /* a transmission begun on the battery: DC plugged in raises nothing */
    healthy();
    supply(10, 420, TXG_PWR_BATTERY);
    tx_guard_keyed(1);
    supply(10, 420, TXG_PWR_BATTERY);
    supply(10, 700, TXG_PWR_DC);
    CHECK_EQ(tx_guard_ceiling(), 50);
    tx_guard_keyed(0);
    /* the two settings, and what is lower still */
    healthy();
    for (int p = -1; p <= 256; p++)
        CHECK_EQ(tx_guard_max_power_batt_of(p), p >= 1 && p <= 50 ? p : 50);
    CHECK_EQ(tx_guard_max_power_batt(), 50);
    CHECK_EQ(tx_guard_set_max_power_batt(0), -1);
    CHECK_EQ(tx_guard_set_max_power_batt(51), -1);
    CHECK_EQ(tx_guard_max_power_batt(), 50);
    for (int dc = 1; dc <= 100; dc++)
        for (int b = 1; b <= 50; b++) {
            int low = dc < b ? dc : b;

            CHECK_EQ(tx_guard_set_max_power(dc), 0);
            CHECK_EQ(tx_guard_set_max_power_batt(b), 0);
            supply(10, 700, TXG_PWR_DC);
            CHECK_EQ(tx_guard_ceiling(), dc);           /* the battery's says nothing on DC */
            supply(10, 420, TXG_PWR_BATTERY);
            CHECK_EQ(tx_guard_ceiling(), low);          /* and never above the DC one's */
        }
    /* the hotspot's 1 % under both */
    healthy();
    supply(10, 420, TXG_PWR_BATTERY);
    CHECK_EQ(tx_guard_may_key(TXG_SRC_HOTSPOT, MHZ(446.0), RADIO_DMR, 0), TXG_OK);
    tx_guard_keyed(1);
    CHECK_EQ(tx_guard_ceiling_now(), 1);
    tx_guard_keyed(0);
    CHECK_EQ(tx_guard_set_hotspot_power(100), 0);
    tx_guard_clock(3600000);
    tx_guard_operator();
    CHECK_EQ(tx_guard_may_key(TXG_SRC_HOTSPOT, MHZ(446.0), RADIO_DMR, 0), TXG_OK);
    tx_guard_keyed(1);
    CHECK_EQ(tx_guard_ceiling_now(), 50);
    tx_guard_keyed(0);
    /* why, in words */
    healthy();
    CHECK_STR(tx_guard_ceiling_text(), "Max TX Power");
    supply(10, 420, TXG_PWR_BATTERY);
    CHECK_STR(tx_guard_ceiling_text(), "on the battery");
    supply(10, 420, TXG_PWR_USB);
    CHECK_STR(tx_guard_ceiling_text(), "USB power counts as the battery");
    supply(10, 600, TXG_PWR_DC);
    CHECK_STR(tx_guard_ceiling_text(), "the DC supply's voltage is low: as on the battery");
    supply(10, 1023, TXG_PWR_DC);
    CHECK_STR(tx_guard_ceiling_text(), "the supply's voltage is not known: as on the battery");
    tx_guard_supply_feed(3000, rd(700), 0, -1, pw_polls, 0);
    CHECK_STR(tx_guard_ceiling_text(), "power source not known: as on the battery");
    supply(10, 420, TXG_PWR_BATTERY);
    tx_guard_set_max_power(10);
    CHECK_STR(tx_guard_ceiling_text(), "Max TX Power");
    tx_guard_init();
}

/* the time-out timer ends every source, at the TOT or its own shorter limit */
static void tot_every_source(void)
{
    for (int tot = 1; tot <= 30; tot += tot < 3 ? 2 : 27)       /* 1, 3, 30 */
        for (int i = 0; i < N_EVERY; i++) {
            int src = every_source[i], own = tx_guard_rules[src].key_s;
            uint32_t want = (uint32_t)tot * 60000u;

            healthy();
            tx_guard_set_tot(tot);
            if (src == TXG_SRC_SWEEP || src == TXG_SRC_SWEEP_ID)
                CHECK_EQ(tx_guard_sweep_begin(), TXG_OK);
            if (src == TXG_SRC_TUNE)
                CHECK_EQ(tx_guard_tune_begin(20), TXG_OK);
            CHECK_EQ(tx_guard_may_key(src, MHZ(146.52), RADIO_FM, 0), TXG_OK);
            tx_guard_keyed(1);
            if (own && own * 1000u < want)
                want = own * 1000u;
            CHECK_EQ(run_for(want + 1000), want);
            CHECK_EQ(tx_guard_latched(), TXG_TIME_OUT);
            tx_guard_keyed(0);
            all_refused(TXG_TIME_OUT, __LINE__);
        }
    for (int b = -1; b <= 256; b++)     /* the saved byte: never off, never longer for a damaged one */
        CHECK_EQ(tx_guard_tot_of(b), b >= 1 && b <= 30 ? b : 3);
}

/* a poll of @ms with the PTT @held, as radio.c's order: the PTT, the clock,
 * the key-up if allowed; the timer. 1 while on the air */
static int ptt_step(uint32_t ms, int held)
{
    tx_guard_ptt(held);
    tx_guard_clock(ms);
    if (!st.keyed && held && tx_guard_may_key(TXG_SRC_MIC, MHZ(146.52), RADIO_FM, 0) == TXG_OK)
        tx_guard_keyed(1);
    if (st.keyed && (!held || tx_guard_elapse(ms) == TXG_TIME_OUT))
        tx_guard_keyed(0);
    return st.keyed;
}

static void tot_flapping(void)
{
    uint32_t air = 0, longest = 0;

    /* closed 5 s, open 0.3 s, for 20 minutes, TOT 1 minute: on the air a
       minute, then nothing while it goes on */
    healthy();
    tx_guard_set_tot(1);
    for (uint32_t t = 0; t < 20 * 60000u; t += 10)
        air += ptt_step(10, t % 5300 < 5000) ? 10 : 0;
    CHECK(air > 55000 && air <= 60000);
    /* let go for a second: it may again */
    for (int i = 0; i < 99; i++)
        ptt_step(10, 0);
    CHECK_EQ(tx_guard_latched(), TXG_TIME_OUT);
    ptt_step(10, 0);
    CHECK_EQ(tx_guard_latched(), TXG_OK);
    CHECK_EQ(ptt_step(10, 1), 1);
    /* one glitch of 20 ms after a time-out, the PTT still held: nothing */
    healthy();
    tx_guard_set_tot(1);
    for (int i = 0; i < 6100; i++)
        ptt_step(10, 1);
    CHECK_EQ(tx_guard_latched(), TXG_TIME_OUT);
    ptt_step(10, 0);
    ptt_step(10, 0);
    for (int i = 0; i < 1000; i++)
        CHECK_EQ(ptt_step(10, 1), 0);
    /* real overs, a second or more between: each its own minute */
    healthy();
    tx_guard_set_tot(1);
    for (int over = 0; over < 10; over++) {
        uint32_t on = 0;

        for (int i = 0; i < 5900; i++)
            on += ptt_step(10, 1) ? 10 : 0;
        longest = on > longest ? on : longest;
        CHECK_EQ(on, 59000);
        for (int i = 0; i < 101; i++)
            ptt_step(10, 0);
        CHECK_EQ(tx_guard_latched(), TXG_OK);
    }
}

/* one odd reading neither frees a hot radio nor locks a warm one */
static void temp_threes(void)
{
    struct tx_guard_thermal t;

    /* too hot, one or two cool ones between hot ones: still off */
    healthy();
    temps(1, 598);
    for (int i = 0; i < 50; i++) {
        temps(1 + (i & 1), 90);
        all_refused(TXG_HOT, __LINE__);
        temps(1, 400);
    }
    temps(2, 90);
    CHECK_EQ(mic(), TXG_HOT);
    for (int i = 0; i < 100; i++)       /* the same report again is no other */
        tx_guard_temp_feed(10, rd_n << 16 | 90, 0);
    CHECK_EQ(mic(), TXG_HOT);
    temps(1, 90);
    CHECK_EQ(mic(), TXG_OK);
    CHECK_EQ(tx_guard_drive_target(drv, 100, -1), 0xc8);
    /* powered down, the same */
    temps(1, 531);
    temps(2, 90);
    CHECK_EQ(tx_guard_drive_target(drv, 100, -1), drv[0]);
    temps(1, 90);
    CHECK_EQ(tx_guard_drive_target(drv, 100, -1), 0xc8);
    /* a warm radio, one or two readings no good sensor gives: MIN at the
       first, never off, and back at the third good one, not under 371 */
    for (int odd = 0; odd < 1024; odd += odd < 6 ? 1 : odd == 6 ? 977 : 8)
        for (int n = 1; n <= 2; n++) {
            healthy();
            temps(5, 400);
            CHECK_EQ(mic(), TXG_OK);
            tx_guard_keyed(1);
            CHECK_EQ(tx_guard_drive_target(drv, 100, -1), 0xc8);
            for (int i = 0; i < n; i++) {
                temps(1, odd);
                CHECK_EQ(tx_guard_latched(), TXG_OK);
                CHECK_EQ(tx_guard_drive_target(drv, 100, -1), drv[0]);
                CHECK_EQ(tx_guard_drive_target(drv, 100, 0xFF), drv[0]);
            }
            temps(2, 400);
            CHECK_EQ(tx_guard_drive_target(drv, 100, -1), drv[0]);
            temps(1, 400);
            CHECK_EQ(tx_guard_latched(), TXG_OK);
            CHECK_EQ(tx_guard_drive_target(drv, 100, -1), 0xc8);
            tx_guard_keyed(0);
        }
    /* the third: off, 0.3 s after the sensor went; and by itself back on
       three good ones, warm as it is */
    healthy();
    temps(5, 400);
    tx_guard_keyed(1);
    temps(2, 1023);
    CHECK_EQ(tx_guard_latched(), TXG_OK);
    temps(1, 1023);
    CHECK_EQ(tx_guard_latched(), TXG_TEMP_SENSOR);
    CHECK(tx_guard_hot());
    tx_guard_thermal(&t);
    CHECK(t.stop && t.bad && !t.down);
    tx_guard_keyed(0);
    temps(2, 400);
    all_refused(TXG_TEMP_SENSOR, __LINE__);
    temps(1, 400);
    CHECK_EQ(mic(), TXG_OK);
    CHECK_EQ(tx_guard_drive_target(drv, 100, -1), 0xc8);
    /* the heat is what the reading then says */
    temps(3, 0);
    temps(3, 610);
    CHECK_EQ(mic(), TXG_HOT);
    /* and what it was before the sensor went is not forgotten */
    temps(3, 1000);
    CHECK_EQ(mic(), TXG_TEMP_SENSOR);
    temps(3, 400);
    CHECK_EQ(mic(), TXG_HOT);
    temps(3, 300);
    CHECK_EQ(mic(), TXG_OK);
    /* a loose contact, bad every other time: MIN all the while, then off */
    healthy();
    for (int i = 0; i < 40; i++) {
        temps(1, i & 1 ? 100 : 1010);
        CHECK_EQ(tx_guard_drive_target(drv, 100, -1), drv[0]);
        CHECK_EQ(tx_guard_latched(), i < 4 ? TXG_OK : TXG_TEMP_SENSOR);
    }
    /* a reading of nothing between the cool ones: they start again */
    healthy();
    temps(1, 598);
    tx_guard_thermal(&t);
    CHECK(t.stop && t.down);            /* off is powered down too */
    temps(2, 90);
    temps(1, 0);
    temps(2, 90);
    CHECK_EQ(mic(), TXG_HOT);
    temps(1, 90);
    CHECK_EQ(mic(), TXG_OK);
    /* the sweep's drive: the same holds */
    healthy();
    CHECK_EQ(tx_guard_sweep_begin(), TXG_OK);
    CHECK_EQ(tx_guard_may_key(TXG_SRC_SWEEP, MHZ(14.05), RADIO_CW, 0), TXG_OK);
    tx_guard_keyed(1);
    CHECK_EQ(tx_guard_sweep_drive(drv), drv[2]);
    temps(1, 531);
    CHECK_EQ(tx_guard_sweep_drive(drv), drv[0]);
    temps(3, 90);
    CHECK_EQ(tx_guard_sweep_drive(drv), drv[2]);
    temps(1, 1023);
    CHECK_EQ(tx_guard_sweep_drive(drv), drv[0]);
    temps(3, 90);
    tx_guard_temp_feed(2000, rd_n << 16 | 90, 0);
    CHECK_EQ(tx_guard_sweep_drive(drv), drv[0]);
    temps(3, 90);
    supply(10, 291, TXG_PWR_BATTERY);
    CHECK_EQ(tx_guard_sweep_drive(drv), 0);
    tx_guard_keyed(0);
    tx_guard_sweep_end();
    /* bad from the start: at once */
    tx_guard_init();
    tx_guard_temp_feed(10, rd(990), 0);
    CHECK_EQ(mic(), TXG_TEMP_SENSOR);
    temps(2, 96);
    CHECK_EQ(mic(), TXG_TEMP_SENSOR);
    temps(1, 96);
    CHECK_EQ(mic(), TXG_OK);
}

/* a start (a card app's too) forgets the heat: warm then is taken as level 2 */
static void temp_start(void)
{
    for (int c = 7; c < 983; c++) {
        tx_guard_init();
        tx_guard_set_ptt_lock(0);
        tx_guard_supply_cal(cal_v);
        supply(10, 700, TXG_PWR_DC);
        tx_guard_temp_feed(10, rd(c), 0);
        CHECK_EQ(tx_guard_latched(), c >= 598 ? TXG_HOT : TXG_OK);
        CHECK_EQ(tx_guard_drive_target(drv, 100, -1), c >= 371 ? drv[0] : 0xc8);
        temps(10, c);
        CHECK_EQ(tx_guard_drive_target(drv, 100, -1), c >= 371 ? drv[0] : 0xc8);
        temps(3, 370);
        CHECK_EQ(tx_guard_latched(), TXG_OK);
        CHECK_EQ(tx_guard_drive_target(drv, 100, -1), 0xc8);
        temps(1, 400);                  /* warm later: as it was */
        CHECK_EQ(tx_guard_drive_target(drv, 100, -1), 0xc8);
    }
}

/* a report is as old as it is, not as new as the look that finds it */
static void true_ages(void)
{
    struct tx_guard_thermal t;
    struct tx_guard_supply s;

    /* the radio task away 9 s, one report 0.1 s into it, then silence */
    healthy();
    tx_guard_temp_feed(9000, rd(96), 8900);
    tx_guard_thermal(&t);
    CHECK_EQ(t.age_ms, 8900);
    all_refused(TXG_TEMP_STALE, __LINE__);
    temps(2, 96);
    CHECK_EQ(mic(), TXG_TEMP_STALE);
    temps(1, 96);
    CHECK_EQ(mic(), TXG_OK);
    healthy();
    tx_guard_temp_feed(3000, rd(96), 2000);
    CHECK_EQ(mic(), TXG_OK);
    CHECK_EQ(tx_guard_drive_target(drv, 100, -1), drv[0]);
    tx_guard_temp_feed(2990, rd_n << 16 | 96, 0);
    CHECK_EQ(mic(), TXG_OK);
    tx_guard_temp_feed(10, rd_n << 16 | 96, 0);         /* 5 s in all */
    CHECK_EQ(mic(), TXG_TEMP_STALE);
    healthy();
    tx_guard_temp_feed(9000, rd(96), 1999);     /* a late one: fresh enough */
    CHECK_EQ(tx_guard_drive_target(drv, 100, -1), 0xc8);
    /* the supply and the charger's word, the same */
    healthy();
    tx_guard_supply_feed(9000, rd(700), 1999, TXG_PWR_DC, ++pw_polls, 2999);
    CHECK_EQ(tx_guard_ceiling(), 100);
    healthy();
    tx_guard_supply_feed(9000, rd(700), 2000, TXG_PWR_DC, ++pw_polls, 0);
    CHECK_EQ(tx_guard_ceiling(), 50);
    tx_guard_supply(&s);
    CHECK_EQ(s.level, -1);
    healthy();
    tx_guard_supply_feed(9000, rd(700), 0, TXG_PWR_DC, ++pw_polls, 3000);
    CHECK_EQ(tx_guard_ceiling(), 50);
}

/* a battery nearly flat: gives way each time the drive comes up. Three
 * times in a transmission, no more */
static void supply_pumps(void)
{
    int ups = 0, d = 0x24, was = 0;

    healthy();
    supply(10, 330, TXG_PWR_BATTERY);
    CHECK_EQ(mic(), TXG_OK);
    tx_guard_keyed(1);
    for (int i = 0; i < 200 && tx_guard_latched() == TXG_OK; i++) {
        int t;

        supply(100, d > 0x60 ? 285 : 330, TXG_PWR_BATTERY);     /* 100 ms a report, ten polls of drive between */
        t = tx_guard_drive_target(drv, 100, -1);
        for (int k = 0; k < 10; k++)
            d = tx_guard_slew((uint8_t)d, (uint8_t)t);
        ups += d > 0x60 && !was;
        was = d > 0x60;
    }
    CHECK_EQ(tx_guard_latched(), TXG_SUPPLY);
    CHECK(ups >= 2 && ups <= 3);
    supply(100, 420, TXG_PWR_BATTERY);          /* back up: this one stays over */
    CHECK_EQ(tx_guard_latched(), TXG_SUPPLY);
    tx_guard_keyed(0);
    supply(100, 420, TXG_PWR_BATTERY);
    CHECK_EQ(mic(), TXG_OK);
    /* counted afresh for each transmission */
    for (int over = 0; over < 20; over++) {
        tx_guard_keyed(1);
        for (int i = 0; i < 2; i++) {
            supply(100, 280, TXG_PWR_BATTERY);
            CHECK_EQ(tx_guard_drive_target(drv, 100, -1), 0);
            supply(100, 420, TXG_PWR_BATTERY);
            CHECK_EQ(tx_guard_latched(), TXG_OK);
        }
        tx_guard_keyed(0);
    }
    /* a DC supply that sags with speech and comes back: never cut, whole
       to 5 W to whole again as long as it stays DC's */
    healthy();
    tx_guard_keyed(1);
    for (int i = 0; i < 2000; i++) {
        supply(100, i & 1 ? 700 : 610 + i % 50, TXG_PWR_DC);
        CHECK_EQ(tx_guard_latched(), TXG_OK);
        CHECK_EQ(tx_guard_ceiling(), 100);
        CHECK(tx_guard_drive_target(drv, 100, -1) >= 0x92);
    }
    tx_guard_keyed(0);
}

/* one low VDL lowers at once and holds nothing; two, a loss */
static void supply_once(void)
{
    static const int odd[] = { 0, 280, 420, 603, 1020, 1023 };

    for (unsigned i = 0; i < sizeof odd / sizeof odd[0]; i++) {
        healthy();
        CHECK_EQ(mic(), TXG_OK);
        tx_guard_keyed(1);
        supply(100, odd[i], TXG_PWR_DC);
        CHECK_EQ(tx_guard_ceiling(), 50);       /* at once */
        CHECK(tx_guard_drive_target(drv, 100, -1) <= 0x92);
        supply(100, 700, TXG_PWR_DC);
        CHECK_EQ(tx_guard_ceiling(), 100);
        for (int k = 0; k < 1700; k++)          /* and the rest of a long over */
            supply(100, 700, TXG_PWR_DC);
        CHECK_EQ(tx_guard_ceiling(), 100);
        CHECK_EQ(tx_guard_drive_target(drv, 100, -1), 0xc8);
        supply(100, odd[i], TXG_PWR_DC);        /* the second, however long after */
        supply(100, 700, TXG_PWR_DC);
        CHECK_EQ(tx_guard_ceiling(), 50);
        tx_guard_keyed(0);
        tx_guard_keyed(1);
        CHECK_EQ(tx_guard_ceiling(), 100);
        tx_guard_keyed(0);
    }
    /* one in each of many overs: none held */
    healthy();
    for (int over = 0; over < 5; over++) {
        tx_guard_keyed(1);
        supply(100, 420, TXG_PWR_DC);
        supply(100, 700, TXG_PWR_DC);
        CHECK_EQ(tx_guard_ceiling(), 100);
        tx_guard_keyed(0);
    }
    /* begun with DC's voltage not there: the battery's to its end, and not
       longer (the screen's too) */
    supply(100, 420, TXG_PWR_DC);
    tx_guard_keyed(1);
    tx_guard_supply_feed(10, vdl_last, 0, TXG_PWR_DC, ++pw_polls, 0);
    supply(100, 700, TXG_PWR_DC);
    CHECK_EQ(tx_guard_ceiling(), 50);
    tx_guard_keyed(0);
    CHECK_EQ(tx_guard_ceiling(), 100);
    /* DC from a charger that was never read: not believed */
    tx_guard_init();
    tx_guard_supply_cal(cal_v);
    tx_guard_supply_feed(10, rd(700), 0, TXG_PWR_DC, 0, 0);
    CHECK_EQ(tx_guard_ceiling(), 50);
    /* the charger's own word, and no word: at once and for good, as before */
    for (int p = -1; p <= TXG_PWR_USB; p++) {
        healthy();
        tx_guard_keyed(1);
        if (p < 0)
            tx_guard_supply_feed(3000, rd(700), 0, -1, pw_polls, 0);
        else
            supply(100, 700, p);
        CHECK_EQ(tx_guard_ceiling(), 50);
        supply(100, 700, TXG_PWR_DC);
        CHECK_EQ(tx_guard_ceiling(), 50);
        tx_guard_keyed(0);
    }
    /* a VDL that stops coming, the same */
    healthy();
    tx_guard_keyed(1);
    tx_guard_supply_feed(2000, vdl_last, 0, TXG_PWR_DC, ++pw_polls, 0);
    supply(100, 700, TXG_PWR_DC);
    CHECK_EQ(tx_guard_ceiling(), 50);
    tx_guard_keyed(0);
    /* every fall is followed at once, however small */
    healthy();
    for (int v = 660; v > 292; v--) {
        struct tx_guard_supply s;

        supply(100, v, TXG_PWR_DC);
        tx_guard_supply(&s);
        CHECK_EQ(s.level, v);
    }
}

/* an over of Morse at @wpm sent @src's way for @min minutes as radio.c keys
 * it: down keys, up holds @hold_ms (the BK-IN delay, or VOX's). A pause of
 * @think ms more every 20 s. 1: cut by the time-out */
static int morse_over(int src, int wpm, int hold_ms, int think, int min)
{
    static const char *const code[26] = {
        ".-", "-...", "-.-.", "-..", ".", "..-.", "--.", "....", "..", ".---", "-.-", ".-..", "--",
        "-.", "---", ".--.", "--.-", ".-.", "...", "-", "..-", "...-", ".--", "-..-", "-.--", "--..",
    };
    const char *text = "THE WX HERE IS FINE ES THE RIG IS A SMALL ONE HW CPY OM ";
    int dot = 1200 / wpm, hold = 0, mode = src == TXG_SRC_KEY ? RADIO_CW : RADIO_USB;
    /* the key in 20 m's CW, VOX's speech in its phone segment (tx_guard_seg_why, #266) */
    uint32_t t = 0, thought = 0, hz = src == TXG_SRC_KEY ? MHZ(14.05) : MHZ(14.25);

    healthy();
    for (int i = 0; i < 60; i++)
        tx_guard_key(0);
    for (const char *c = text; t < (uint32_t)min * 60000u; c = c[1] ? c + 1 : text) {
        const char *e = *c == ' ' ? "" : code[*c - 'A'];
        int gap = *c == ' ' ? 4 * dot : 2 * dot;

        if (*c == ' ' && t - thought >= 20000) {
            thought = t;
            gap += think;
        }
        for (;; e++) {                  /* an element and its dot of silence; then the letter's or word's gap */
            int down = !*e ? 0 : *e == '.' ? dot : 3 * dot, up = !*e ? gap : dot;

            for (int i = 0; i < down + up; i += 10, t += 10) {
                hold = i < down ? hold_ms : hold - 10;
                tx_guard_ptt(0);
                tx_guard_key(src == TXG_SRC_KEY && i < down);
                tx_guard_clock(10);
                if (!st.keyed && i < down && tx_guard_may_key(src, hz, mode, 0) == TXG_OK)
                    tx_guard_keyed(1);
                if (st.keyed && tx_guard_elapse(10) == TXG_TIME_OUT)
                    return 1;
                if (st.keyed && hold <= 0)
                    tx_guard_keyed(0);
            }
            if (!*e)
                break;
        }
    }
    tx_guard_keyed(0);
    return 0;
}

/* one transmission of another source in a PTT's gap, @ms long */
static void between(int src, uint32_t ms)
{
    CHECK_EQ(tx_guard_may_key(src, MHZ(146.52), RADIO_FM, 0), TXG_OK);
    tx_guard_keyed(1);
    for (uint32_t t = 0; t < ms; t += 10) {
        tx_guard_ptt(0);
        tx_guard_clock(10);
        CHECK_EQ(tx_guard_elapse(10), TXG_OK);
    }
    tx_guard_keyed(0);
}

/* the PTT's time is the PTT's: another source keyed in its gap neither
 * starts it again nor adds to it; a second of rest does start it again */
static void tot_mixed(void)
{
    static const int other[] = { TXG_SRC_VOX, TXG_SRC_KEY, TXG_SRC_FT8, TXG_SRC_HOTSPOT, TXG_SRC_ASKED, TXG_SRC_WSPR };

    for (unsigned i = 0; i < sizeof other / sizeof other[0]; i++)
        for (int every = 1; every <= 100; every += 99) {    /* in each gap; in one of 100 */
            uint32_t air = 0;
            int gaps = 0, automatic = TXG_SRC_AUTOMATIC(other[i]);

            /* closed 0.5 s, open 0.3 s, for an hour */
            healthy();
            for (int k = 0; k < 60; k++)
                tx_guard_key(0);
            for (uint32_t t = 0; t < 3600000u; t += 800) {
                for (int k = 0; k < 50; k++)
                    air += ptt_step(10, 1) ? 10 : 0;
                for (int k = 0; k < 10; k++)
                    ptt_step(10, 0);
                /* an automatic one: once, in the middle (it has its own pauses) */
                if (tx_guard_latched() == TXG_OK && (automatic ? gaps == 150 : gaps % every == 0))
                    between(other[i], automatic ? 13000 : 100);
                gaps++;
                for (int k = 0; k < 20; k++)
                    ptt_step(10, 0);
            }
            CHECK(air > 175000 && air <= 180000);
            CHECK_EQ(tx_guard_latched(), TXG_TIME_OUT);
        }
    /* 100 s by the PTT, the other's 13 s, the PTT again: 80 s are left it;
       after a second's rest anywhere between, all of its time */
    for (unsigned i = 0; i < sizeof other / sizeof other[0]; i++)
        for (int rest = 0; rest < 3; rest++) {
            uint32_t on = 0;

            healthy();
            for (int k = 0; k < 60; k++)
                tx_guard_key(0);
            for (int k = 0; k < 10000; k++)
                ptt_step(10, 1);
            for (int k = 0; k < (rest == 1 ? 101 : 50); k++)
                ptt_step(10, 0);
            between(other[i], 13000);
            for (int k = 0; k < (rest == 2 ? 101 : 50); k++)
                ptt_step(10, 0);
            while (ptt_step(10, 1) && on < 400000)
                on += 10;
            if (rest)
                CHECK_EQ(on, 179990);
            else
                CHECK(on >= 79900 && on <= 80000);
        }
    tx_guard_init();
}

/* the time-out ends one long transmission, not a normal over with its
 * pauses (the reviewer's CW at 20 WPM, 7.5 dots of BK-IN delay) */
static void tot_real_overs(void)
{
    static const int wpm[] = { 12, 15, 20, 25, 30 };

    for (unsigned i = 0; i < sizeof wpm / sizeof wpm[0]; i++)
        for (int think = 0; think <= 1500; think += 300) {
            int dot = 1200 / wpm[i];

            if (think + 7 * dot > 75 * dot / 10 + 20)   /* else it never lets go: one transmission */
                CHECK_EQ(morse_over(TXG_SRC_KEY, wpm[i], 75 * dot / 10, think, 15), 0);
            CHECK_EQ(morse_over(TXG_SRC_KEY, wpm[i], 2 * dot, think, 15), 0);
            CHECK_EQ(morse_over(TXG_SRC_VOX, wpm[i], 200, think, 15), 0);       /* VOX: its default delay */
        }
    CHECK_EQ(morse_over(TXG_SRC_KEY, 20, 480, 0, 15), 1);       /* never let go: cut, as it was */
    CHECK_EQ(morse_over(TXG_SRC_VOX, 20, 2000, 0, 15), 1);
    /* a long QSO by the mic: overs of 5 s to 2 min 50, pauses of 1 s and more */
    healthy();
    for (int over = 0; over < 60; over++) {
        uint32_t len = 5000 + (uint32_t)over * 7919 % 165000, gap = 1010 + (uint32_t)over * 1237 % 30000;

        for (uint32_t t = 0; t < len; t += 10)
            CHECK_EQ(ptt_step(10, 1), 1);
        for (uint32_t t = 0; t < gap; t += 10)
            CHECK_EQ(ptt_step(10, 0), 0);
    }
    /* the PTT at once after another's transmission: all of its time */
    static const int first[] = { TXG_SRC_WSPR, TXG_SRC_FT8, TXG_SRC_HOTSPOT, TXG_SRC_ASKED, TXG_SRC_KEY, TXG_SRC_VOX };

    for (unsigned i = 0; i < sizeof first / sizeof first[0]; i++) {
        uint32_t on = 0;

        healthy();
        CHECK_EQ(tx_guard_may_key(first[i], MHZ(146.52), RADIO_FM, 0), TXG_OK);
        tx_guard_keyed(1);
        for (int k = 0; k < 1000; k++) {
            tx_guard_clock(10);
            tx_guard_elapse(10);
        }
        tx_guard_keyed(0);
        for (int k = 0; k < 50; k++)
            ptt_step(10, 0);
        while (ptt_step(10, 1) && on < 400000)
            on += 10;
        CHECK_EQ(on, 179990);           /* 3 minutes, the last poll the cut's */
    }
    /* and the key's or VOX's at once after the PTT's */
    for (int src = TXG_SRC_KEY; src <= TXG_SRC_VOX; src++) {
        healthy();
        for (int i = 0; i < 60; i++)
            tx_guard_key(0);
        for (int k = 0; k < 10000; k++)
            ptt_step(10, 1);
        ptt_step(10, 0);
        CHECK_EQ(tx_guard_may_key(src, MHZ(146.52), RADIO_FM, 0), TXG_OK);
        tx_guard_keyed(1);
        CHECK_EQ(run_for(200000), 180000);
        tx_guard_keyed(0);
    }
    /* the mic's then Bluetooth's: one hand, one time */
    healthy();
    for (int k = 0; k < 10000; k++)
        ptt_step(10, 1);
    ptt_step(10, 0);
    CHECK_EQ(tx_guard_may_key(TXG_SRC_BT, MHZ(146.52), RADIO_FM, 0), TXG_OK);
    tx_guard_keyed(1);
    {
        uint32_t at = run_for(200000);

        CHECK(at > 79000 && at <= 80010);
    }
    tx_guard_keyed(0);
    tx_guard_init();
}

/* DMR away from the frequency shown is a repeater's input: refused, every
 * source, both ways; simplex, dTX and the other modes are as they were */
static void dmr_repeater(void)
{
    const uint32_t at = MHZ(442.5);
    static const int64_t off[] = { 5000000, -5000000, 100000, -100000, 10000, -10000 };

    init_transmit_on();
    tx_guard_set_ptt_lock(0);
    tx_guard_set_dial(at);
    CHECK_EQ(tx_guard_ptt_why(at, RADIO_DMR, 0, 0), TXG_OK);
    CHECK_EQ(tx_guard_ptt_why(at + 9990, RADIO_DMR, 0, 0), TXG_OK);     /* dTX's most */
    CHECK_EQ(tx_guard_ptt_why(at - 9990, RADIO_DMR, 0, 0), TXG_OK);
    for (unsigned i = 0; i < sizeof off / sizeof off[0]; i++) {
        uint32_t tx = (uint32_t)(at + off[i]);

        CHECK_EQ(tx_guard_ptt_why(tx, RADIO_DMR, 0, 0), TXG_DMR_RPT);
        CHECK_EQ(tx_guard_may_key(TXG_SRC_MIC, tx, RADIO_DMR, 0), TXG_DMR_RPT);
        CHECK_EQ(tx_guard_may_key(TXG_SRC_ASKED, tx, RADIO_DMR, 0), TXG_DMR_RPT);
        for (int src = 0; src < TXG_SRC_N; src++)
            CHECK(tx_guard_may_key(src, tx, RADIO_DMR, 0) != TXG_OK);
        /* in our own timeslot alone (tx_guard_dmr_slot): the operator's PTT, nobody else */
        tx_guard_dmr_slot(1);
        for (int src = 0; src < TXG_SRC_N; src++)
            CHECK((tx_guard_may_key(src, tx, RADIO_DMR, 0) == TXG_OK) == (src == TXG_SRC_MIC || src == TXG_SRC_BT));
        tx_guard_set_enabled(0);
        CHECK_EQ(tx_guard_may_key(TXG_SRC_MIC, tx, RADIO_DMR, 0), TXG_TX_OFF);
        tx_guard_set_enabled(1);
        CHECK(tx_guard_may_key(TXG_SRC_MIC, MHZ(470.0), RADIO_DMR, 0) != TXG_OK);
        tx_guard_dmr_slot(0);
        CHECK_EQ(tx_guard_may_key(TXG_SRC_MIC, tx, RADIO_DMR, 0), TXG_DMR_RPT);
        CHECK_EQ(tx_guard_ptt_why(tx, RADIO_FM, 0, 0), TXG_OK);
        CHECK_EQ(tx_guard_ptt_why(tx, RADIO_DV, 0, 0), TXG_OK);
        CHECK_EQ(tx_guard_ptt_why(tx, RADIO_YSF, 0, 0), TXG_OK);
    }
    CHECK(tx_guard_ptt_why(MHZ(470.0), RADIO_DMR, 0, 0) == TXG_OUT_OF_BAND);
    tx_guard_set_dial(0);
}

/* an antenna tuner's carrier (tx_guard_tune_begin) */
static void tune_on(int pct)
{
    init_transmit_on();
    tx_guard_set_ptt_lock(0);
    tx_guard_set_max_power(100);
    CHECK_EQ(tx_guard_tune_begin(pct), TXG_OK);
    CHECK_EQ(tx_guard_may_key(TXG_SRC_TUNE, MHZ(14.15), RADIO_CW, 0), TXG_OK);
    CHECK(!tx_guard_tune_keyed());
    tx_guard_keyed(1);
    CHECK(tx_guard_tune_keyed());
}

static void tune_carrier(void)
{
    int bad = tx_guard_gamma_of(100), n = 0;

    CHECK_EQ(TX_GUARD_TUNE_MAX_PCT, 30);
    CHECK_EQ(tx_guard_rules[TXG_SRC_TUNE].key_s, 20);
    /* refused: Transmit OFF, no tune open, the power, a sweep, keyed, twice */
    tx_guard_init();
    tx_guard_set_enabled(0);
    CHECK_EQ(tx_guard_tune_begin(20), TXG_TX_OFF);
    init_transmit_on();
    tx_guard_set_ptt_lock(0);
    tx_guard_set_max_power(100);
    CHECK_EQ(tx_guard_may_key(TXG_SRC_TUNE, MHZ(14.15), RADIO_CW, 0), TXG_LOCKED);
    CHECK_EQ(tx_guard_tune_begin(0), TXG_LOCKED);
    CHECK_EQ(tx_guard_tune_begin(TX_GUARD_TUNE_MAX_PCT + 1), TXG_LOCKED);
    CHECK_EQ(tx_guard_sweep_begin(), TXG_OK);
    CHECK_EQ(tx_guard_tune_begin(20), TXG_LOCKED);
    tx_guard_sweep_end();
    tx_guard_keyed(1);
    CHECK_EQ(tx_guard_tune_begin(20), TXG_LOCKED);
    tx_guard_keyed(0);
    CHECK_EQ(tx_guard_tune_begin(20), TXG_OK);
    CHECK_EQ(tx_guard_tune_begin(20), TXG_LOCKED);
    CHECK_EQ(tx_guard_may_key(TXG_SRC_TUNE, MHZ(13.9), RADIO_CW, 0), TXG_OUT_OF_BAND);
    tx_guard_tune_end();
    CHECK_EQ(tx_guard_may_key(TXG_SRC_TUNE, MHZ(14.15), RADIO_CW, 0), TXG_LOCKED);

    /* its power: @pct, or the lower ceiling; everyone else's as ever */
    tune_on(20);
    CHECK_EQ(tx_guard_ceiling_now(), tx_guard_ceiling() < 20 ? tx_guard_ceiling() : 20);
    tx_guard_set_max_power(5);
    CHECK_EQ(tx_guard_ceiling_now(), 5);
    tx_guard_set_max_power(100);
    /* SWR 10:1: neither folds nor trips, by the loop or the interrupt */
    for (int k = 0; k < 2000; k++) {
        CHECK_EQ(tx_guard_swr(bad, 200), TXG_SWR_OK);
        CHECK_EQ(tx_guard_swr_fast_at(bad, 200, 0), 0);
    }
    CHECK_EQ(tx_guard_folded(), 0);
    CHECK_EQ(tx_guard_latched(), TXG_OK);
    /* its end in the middle closes nothing; the key-up's end does */
    tx_guard_tune_end();
    CHECK(tx_guard_tune_keyed());
    tx_guard_keyed(0);
    CHECK(!tx_guard_tune_keyed());
    tx_guard_clock(1000000);
    CHECK_EQ(tx_guard_may_key(TXG_SRC_TUNE, MHZ(14.15), RADIO_CW, 0), TXG_LOCKED);

    /* REFL at full scale still trips, and no calibration still holds MIN */
    tune_on(20);
    while (!tx_guard_swr_fast_at(1023, 200, 1) && n < 100)
        n++;
    CHECK_EQ(n, TX_GUARD_FAST_FULL - 1);
    CHECK_EQ(tx_guard_latched(), TXG_HIGH_SWR);
    tx_guard_keyed(0);
    tune_on(20);
    CHECK_EQ(tx_guard_swr(-1, 200), TXG_SWR_FOLD);
    tx_guard_keyed(0);

    /* any other source trips as before, a tune left open or not */
    for (int open = 0; open < 2; open++) {
        init_transmit_on();
        tx_guard_set_ptt_lock(0);
        if (open)
            CHECK_EQ(tx_guard_tune_begin(20), TXG_OK);
        CHECK_EQ(tx_guard_may_key(TXG_SRC_ASKED, MHZ(14.15), RADIO_CW, 0), TXG_OK);
        tx_guard_keyed(1);
        CHECK(!tx_guard_tune_keyed());
        for (n = 0; n < 50 && tx_guard_swr(bad, 200) != TXG_SWR_TRIP; n++)
            ;
        CHECK_EQ(n, TX_GUARD_TRIP_PASSES - 1);
        tx_guard_keyed(0);
    }
    tx_guard_init();
    CHECK(!tx_guard_tune_keyed());
}

int main(void)
{
    tune_carrier();
    temp_threes();
    temp_start();
    true_ages();
    supply_pumps();
    supply_once();
    tot_real_overs();
    tot_mixed();
    supply_too_high();
    tx_delay();
    leaving_refuses();
    temp_stale();
    temp_fed();
    temp_forced();
    supply_curve();
    power_source();
    tot_every_source();
    tot_flapping();
    hotspot_power();
    ask_seconds();
    psk_source();
    hell_source();
    sweep_source();
    ft4_source();
    sstv_source();
    jt65_source();
    jt9_source();
    olivia_source();
    js8_source();
    dv_sources();
    picture_source();
    picture_talk();
    keyed_src();
    feld_source();
    dtmf_source();
    vmem_source();
    ardop_source();
    ardop_session();
    pctx_session();
    xara_session();
    named_exceptions();
    ask_caps();
    touched_within();
    rx_only_modes();
    rx_page_hold();
    console_words();
    region_hold();
    test_fpga_hold();
    edges();
    jp_edges();
    regions();
    regional_plans();
    us_classes();
    canada();
    owners_country();
    plan_rules();
    plan_choice();
    four_metres();
    rx800_tx();
    sidebands();
    modes();
    not_amateur();
    keying();
    power();
    swr();
    heartbeat();
    lock_test();
    time_out();
    temperature();
    swr_fast();
    swr_fast_full();
    no_touch_needed();
    key_caps();
    auto_limits();
    bbs_auto_hour();
    hotspot_unattended();
    ptt_mark();
    dmr_repeater();
    return check_done("test_tx_guard");
}
