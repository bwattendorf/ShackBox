/* 60 m in Canada's plan (#299; drivers/tx_guard.h TX_GUARD_60M_CHECKED has
 * the rule and its sources). This file is built twice: here as it will be
 * once the bench check is passed (TX_GUARD_60M_CHECKED 1), and by
 * test_tx_60m_locked.c as the release is, locked. The rule is typed by hand
 * below from RBR-4's Schedule I and C21, apart from tx_guard.c's table. */
#include <stdio.h>
#include "../drivers/tx_guard.c"
#include "host.h"
#include "../drivers/txfreq.h"

static const int regions[] = { TXG_REGION_US, TXG_REGION_UK, TXG_REGION_EU, TXG_REGION_NARROW, TXG_REGION_JP };

static void fresh(int r)
{
    tx_guard_init();
    txfreq_init();
    tx_guard_set_region(r, 1);
    CHECK_EQ(tx_guard_region(), r);
    tx_guard_set_enabled(1);
    tx_guard_set_max_power(100);
    tx_guard_set_ssb_edges(300, 2700);
    tx_guard_operator();
}

/* what Canada's rule lets @src send at dial @hz, Hz: telephony J3E, data
 * and CW, the whole signal in 5351.5-5366.5 kHz or within 1.4 kHz of a
 * channel's centre */
static int by_hand(int src, int64_t hz, int mode, int digital, int tbw_ok)
{
    static const int64_t centre[] = { 5332000, 5348000, 5373000, 5405000 };
    int64_t lo, hi;
    int cw = (mode == RADIO_CW || mode == RADIO_CWR) && !digital;

    if (!cw && mode != RADIO_USB && mode != RADIO_LSB)
        return 0;
    if (!cw && (src == TXG_SRC_SSTV || src == TXG_SRC_HELL || src == TXG_SRC_FELD || src == TXG_SRC_RTTY || src == TXG_SRC_DVPIC))
        return 0;
    if (!cw && !digital && !tbw_ok)
        return 0;
    if (cw) {
        for (int i = 0; i < 4; i++)
            if (hz >= centre[i] - 10 && hz <= centre[i] + 10)
                return 1;
        return hz - 1000 >= 5351500 && hz + 1000 <= 5366500;
    }
    lo = digital ? 0 : 170;
    hi = !digital ? 2830 : src == TXG_SRC_WSPR ? 1700 : 2800;
    if (mode == RADIO_LSB) {
        int64_t t = lo;

        lo = -hi;
        hi = -t;
    }
    for (int i = 0; i < 4; i++)
        if (hz + lo >= centre[i] - 1400 && hz + hi <= centre[i] + 1400)
            return 1;
    return hz >= 5351500 && hz <= 5366500 && hz + lo >= 5351500 && hz + hi <= 5366500;
}

/* as a key-up asks, its state apart: the place, then what is sent */
static int look(int src, uint32_t hz, int mode, int digital)
{
    int why = tx_guard_freq_src(src, hz, mode, digital);

    return why != TXG_OK ? why : tx_guard_seg_why(src, hz, mode, digital);
}

/* every source, mode and way of sending, every 50 Hz and round each edge:
 * what may go out is the rule's, and while locked nothing at all */
static void grid(void)
{
    static const int width[][2] = { { 300, 2700 }, { 500, 2500 }, { 100, 2900 }, { 100, 2500 }, { 500, 2900 }, { 100, 4000 }, { 0, 0 } };
    long yes = 0, bad = 0;

    for (unsigned w = 0; w < sizeof width / sizeof width[0]; w++) {
        fresh(TXG_REGION_CA);
        tx_guard_set_ssb_edges(width[w][0], width[w][1]);
        for (uint32_t hz = 5240000; hz <= 5460000; hz += hz % 50 == 1 ? 48 : 1) {
            if (hz % 50 > 1 && hz % 50 < 49)
                continue;
            for (int s = -1; s < TXG_SRC_N; s++)
                for (int m = 0; m < RADIO_MODES; m++)
                    for (int d = 0; d < 2; d++) {
                        int want = by_hand(s, hz, m, d, w < 2), why = look(s, hz, m, d);

                        yes += want;
                        if (TX_GUARD_60M_CHECKED ? (why == TXG_OK) != want : why == TXG_OK || (want && why != TXG_BENCH_60M))
                            if (bad++ < 5)
                                printf("%u Hz, mode %d, digital %d, source %d: %s\n", (unsigned)hz, m, d, s, tx_guard_why_text(why));
                    }
        }
    }
    CHECK_EQ(bad, 0);
    CHECK(yes > 10000);
}

/* no other plan has any of it, and nothing above or below it is opened */
static void other_plans(void)
{
    long open = 0;

    for (unsigned r = 0; r < sizeof regions / sizeof regions[0]; r++) {
        fresh(regions[r]);
        for (uint32_t hz = 4010000; hz < 6990000; hz += hz >= 5300000 && hz < 5420000 ? 100 : 5000)
            for (int s = -1; s < TXG_SRC_N; s++)
                for (int m = 0; m < RADIO_MODES; m++)
                    for (int d = 0; d < 2; d++)
                        open += look(s, hz, m, d) == TXG_OK;
        CHECK(!tx_guard_plan_60m(5357000));
        CHECK_EQ(tx_guard_band_of(5351500, 5366500), -1);
        CHECK_EQ(tx_guard_freq(5360000, RADIO_USB, 0), TXG_OUT_OF_BAND);
    }
    CHECK_EQ(open, 0);
}

/* a plan is made wider by hand only: Canada's is now wider than the US
 * plan, and the US plan is not inside it */
static void plans(void)
{
    for (int r = 0; r < TXG_REGION_N; r++) {
        if (r == TXG_REGION_CA)
            continue;
        CHECK(!tx_guard_plan_within(TXG_REGION_CA, r));
        /* into Canada's: as before 60 m (the UK's has 4 m, the US plan 630 m and 97.221) */
        CHECK_EQ(tx_guard_plan_within(r, TXG_REGION_CA), r == TXG_REGION_EU || r == TXG_REGION_NARROW || r == TXG_REGION_JP);
    }
    fresh(TXG_REGION_US);
    CHECK_EQ(tx_guard_region_why(TXG_REGION_CA, 0), TXG_RGN_LINK);
    CHECK_EQ(tx_guard_region_why(TXG_REGION_CA, 1), TXG_RGN_TX_ON);
    CHECK_EQ(tx_guard_set_region(TXG_REGION_CA, 0), -1);
    CHECK_EQ(tx_guard_choose_region(TXG_REGION_CA), -1);        /* Transmit ON */
    tx_guard_set_enabled(0);
    CHECK_EQ(tx_guard_set_region(TXG_REGION_CA, 0), -1);        /* a touch of the row, a phone, Wi-Fi */
    CHECK_EQ(tx_guard_choose_region(TXG_REGION_CA), 0);         /* the owner's hand, asked: a US radio too */
    CHECK_EQ(tx_guard_region(), TXG_REGION_CA);
    tx_guard_init();
    tx_guard_set_radio_plan(TXG_REGION_EU);                     /* not on a radio of another known code */
    CHECK_EQ(tx_guard_region_offer(TXG_REGION_CA), -1);
}

/* the dials the tester and RAC name */
static void dials(void)
{
    static const struct { uint32_t hz; int mode, digital, src, want; } t[] = {
        { 5357000, RADIO_USB, 1, TXG_SRC_FT8, 1 },              /* FT8 */
        { 5360000, RADIO_USB, 0, TXG_SRC_MIC, 1 },              /* voice */
        { 5351500, RADIO_USB, 0, TXG_SRC_MIC, 1 },              /* RAC: USB from here ... */
        { 5351499, RADIO_USB, 0, TXG_SRC_MIC, 0 },
        { 5363670, RADIO_USB, 0, TXG_SRC_MIC, 1 },              /* ... to 5363.7, less our filter's slope */
        { 5363671, RADIO_USB, 0, TXG_SRC_MIC, 0 },
        { 5363700, RADIO_USB, 1, TXG_SRC_FT8, 1 },
        { 5366500, RADIO_USB, 0, TXG_SRC_MIC, 0 },              /* in the band, the voice out of it */
        { 5363701, RADIO_USB, 1, TXG_SRC_FT8, 0 },
        { 5364700, RADIO_USB, 1, TXG_SRC_WSPR, 1 },             /* WSPR's, up to 5366.4 */
        { 5364700, RADIO_USB, 1, TXG_SRC_FT8, 0 },
        { 5354330, RADIO_LSB, 0, TXG_SRC_MIC, 1 },              /* LSB: under the dial */
        { 5354329, RADIO_LSB, 0, TXG_SRC_MIC, 0 },
        { 5366500, RADIO_LSB, 0, TXG_SRC_MIC, 1 },
        { 5366501, RADIO_LSB, 0, TXG_SRC_MIC, 0 },
        { 5352500, RADIO_CW, 0, TXG_SRC_KEY, 1 },
        { 5352499, RADIO_CW, 0, TXG_SRC_KEY, 0 },
        { 5365500, RADIO_CWR, 0, TXG_SRC_KEY, 1 },
        { 5365501, RADIO_CWR, 0, TXG_SRC_KEY, 0 },
        { 5330500, RADIO_USB, 0, TXG_SRC_MIC, 1 },              /* the channels: 1.5 kHz under their centre */
        { 5346500, RADIO_USB, 0, TXG_SRC_MIC, 1 },
        { 5371500, RADIO_USB, 0, TXG_SRC_MIC, 1 },
        { 5403500, RADIO_USB, 0, TXG_SRC_MIC, 1 },
        { 5332000, RADIO_USB, 0, TXG_SRC_MIC, 0 },              /* the centre on the dial: the voice beside it */
        { 5330429, RADIO_USB, 0, TXG_SRC_MIC, 0 },
        { 5330571, RADIO_USB, 0, TXG_SRC_MIC, 0 },
        { 5332000, RADIO_CW, 0, TXG_SRC_KEY, 1 },
        { 5348000, RADIO_CW, 0, TXG_SRC_KEY, 1 },
        { 5373000, RADIO_CW, 0, TXG_SRC_KEY, 1 },
        { 5405000, RADIO_CW, 0, TXG_SRC_KEY, 1 },
        { 5332011, RADIO_CW, 0, TXG_SRC_KEY, 0 },
        { 5358500, RADIO_CW, 0, TXG_SRC_KEY, 1 },               /* the old fifth channel: in the segment */
        { 5368000, RADIO_CW, 0, TXG_SRC_KEY, 0 },               /* between: not Canada's */
        { 5340000, RADIO_USB, 0, TXG_SRC_MIC, 0 },
    };

    for (unsigned i = 0; i < sizeof t / sizeof t[0]; i++) {
        int why;

        fresh(TXG_REGION_CA);
        why = tx_guard_may_key(t[i].src, t[i].hz, t[i].mode, t[i].digital);
        if (why != (!t[i].want ? TXG_OUT_OF_BAND : TX_GUARD_60M_CHECKED ? TXG_OK : TXG_BENCH_60M))
            printf("dial %u: %s\n", (unsigned)t[i].hz, tx_guard_why_text(why));
        CHECK_EQ(why, !t[i].want ? TXG_OUT_OF_BAND : TX_GUARD_60M_CHECKED ? TXG_OK : TXG_BENCH_60M);
        if (t[i].src == TXG_SRC_MIC)            /* the TX mark says the same */
            CHECK_EQ(tx_guard_ptt_why(t[i].hz, t[i].mode, t[i].digital, 0), why);
    }
}

/* every source, where its signal fits: the kinds the rule does not name are
 * refused, each with its reason; the reasons fit the screen's note */
static void kinds(void)
{
    static const int other[] = { RADIO_AM, RADIO_FM, RADIO_RTTY, RADIO_DV, RADIO_DMR, RADIO_FDV };

    for (int s = 0; s < TXG_SRC_N; s++) {
        int no = s == TXG_SRC_SSTV || s == TXG_SRC_HELL || s == TXG_SRC_FELD || s == TXG_SRC_RTTY || s == TXG_SRC_DVPIC;

        fresh(TXG_REGION_CA);
        CHECK_EQ(look(s, 5357000, RADIO_USB, 1), !TX_GUARD_60M_CHECKED ? TXG_BENCH_60M : no ? TXG_60M_MODE : TXG_OK);
        CHECK_EQ(look(s, 5357000, RADIO_CW, 0), TX_GUARD_60M_CHECKED ? TXG_OK : TXG_BENCH_60M);
    }
    fresh(TXG_REGION_CA);
    for (unsigned i = 0; i < sizeof other / sizeof other[0]; i++)
        CHECK_EQ(tx_guard_freq(5359000, other[i], 0), TX_GUARD_60M_CHECKED ? TXG_60M_MODE : TXG_BENCH_60M);
    tx_guard_set_dsb(1);
    CHECK_EQ(tx_guard_freq(5359000, RADIO_USB, 0), TX_GUARD_60M_CHECKED ? TXG_60M_MODE : TXG_BENCH_60M);
    tx_guard_set_dsb(0);
    tx_guard_set_ssb_edges(100, 2900);
    CHECK_EQ(tx_guard_freq(5359000, RADIO_USB, 0), TX_GUARD_60M_CHECKED ? TXG_60M_WIDE : TXG_BENCH_60M);
    CHECK_EQ(tx_guard_freq(14200000, RADIO_USB, 0), TXG_OK);    /* 60 m's alone */
    CHECK_STR(tx_guard_why_text(TXG_BENCH_60M), "60 m: not bench-checked yet");
    CHECK_STR(tx_guard_why_text(TXG_60M_MODE), "60 m: only SSB voice, CW and data");
    CHECK_STR(tx_guard_why_text(TXG_60M_WIDE), "60 m: 2.8 kHz at most: TBW MID or NAR");
}

/* SPLIT and dTX: the transmit frequency is judged, wherever the receiver is;
 * 60 m is one band, its channels and other countries' parts with it */
static void split(void)
{
    uint32_t tx;

    fresh(TXG_REGION_CA);
    txfreq_set_split(1);
    txfreq_set_split_hz(5360000);
    CHECK_EQ(txfreq_plan(TXG_SRC_MIC, RADIO_USB, 5357000, 5357000, 0, &tx), TXF_OK);
    CHECK_EQ(tx, 5360000u);
    CHECK_EQ(txfreq_plan(TXG_SRC_MIC, RADIO_USB, 5395000, 5395000, 0, &tx), TXF_OK);    /* heard out of the plan */
    CHECK_EQ(look(TXG_SRC_MIC, tx, RADIO_USB, 0), TX_GUARD_60M_CHECKED ? TXG_OK : TXG_BENCH_60M);
    txfreq_set_split_hz(5330500);                                                       /* a channel */
    CHECK_EQ(txfreq_plan(TXG_SRC_MIC, RADIO_USB, 5357000, 5357000, 0, &tx), TXF_OK);
    CHECK_EQ(look(TXG_SRC_MIC, tx, RADIO_USB, 0), TX_GUARD_60M_CHECKED ? TXG_OK : TXG_BENCH_60M);
    txfreq_set_split_hz(5395000);                                                       /* sent out of it: refused */
    CHECK_EQ(txfreq_plan(TXG_SRC_MIC, RADIO_USB, 5357000, 5357000, 0, &tx), TXF_OK);
    CHECK_EQ(look(TXG_SRC_MIC, tx, RADIO_USB, 0), TXG_OUT_OF_BAND);
    CHECK_EQ(txfreq_plan(TXG_SRC_MIC, RADIO_USB, 7100000, 7100000, 0, &tx), TXF_SPLIT_BAND);    /* not from 40 m */
    txfreq_set_split_hz(7100000);
    CHECK_EQ(txfreq_plan(TXG_SRC_MIC, RADIO_USB, 5357000, 5357000, 0, &tx), TXF_SPLIT_BAND);
    txfreq_set_split(0);
    txfreq_set_dtx(1);                                                                  /* dTX over the top */
    CHECK_EQ(txfreq_plan(TXG_SRC_MIC, RADIO_USB, 5363670, 5363670, 10, &tx), TXF_OK);
    CHECK_EQ(look(TXG_SRC_MIC, tx, RADIO_USB, 0), TXG_OUT_OF_BAND);
    fresh(TXG_REGION_US);
    CHECK(!tx_guard_same_band(5357000, 5360000));
}

/* the TX bandwidth in force: not told, too wide, and under a transmission */
static void width(void)
{
    fresh(TXG_REGION_CA);
    if (!TX_GUARD_60M_CHECKED)
        return;
    CHECK_EQ(tx_guard_may_key(TXG_SRC_MIC, 5360000, RADIO_USB, 0), TXG_OK);
    tx_guard_keyed(1);
    tx_guard_set_ssb_edges(500, 2500);                          /* narrower while keyed: its width stays */
    CHECK_EQ(tx_guard_freq_src(tx_guard_keyed_src(), 5360000, RADIO_USB, 0), TXG_OK);
    tx_guard_set_ssb_edges(100, 2900);
    CHECK_EQ(tx_guard_freq_src(tx_guard_keyed_src(), 5360000, RADIO_USB, 0), TXG_60M_WIDE);     /* cut */
    tx_guard_set_ssb_edges(300, 2700);
    CHECK_EQ(tx_guard_freq_src(tx_guard_keyed_src(), 5360000, RADIO_USB, 0), TXG_60M_WIDE);
    tx_guard_keyed(0);
    tx_guard_set_ssb_edges(300, 2700);
    CHECK_EQ(tx_guard_freq(5360000, RADIO_USB, 0), TXG_OK);
    tx_guard_init();
    tx_guard_set_region(TXG_REGION_CA, 1);
    CHECK_EQ(tx_guard_freq(5360000, RADIO_USB, 0), TXG_60M_WIDE);       /* not told since the start */
    CHECK_EQ(tx_guard_freq(5357000, RADIO_USB, 1), TXG_OK);             /* no matter to FT8 and CW */
    CHECK_EQ(tx_guard_freq(5357000, RADIO_CW, 0), TXG_OK);
}

/* the bench path: from the USB console with Transmit OFF, in any plan but a
 * J radio's; the operator's own keying, the rule's places, its ceiling */
static void bench(void)
{
    fresh(TXG_REGION_US);
    CHECK_EQ(tx_guard_bench60m(1, 1), -1);                      /* Transmit ON */
    tx_guard_set_enabled(0);
    CHECK_EQ(tx_guard_bench60m(1, 0), -1);                      /* not the USB console */
    CHECK(!tx_guard_console_ok("bench60m", 0) && tx_guard_console_ok("bench60m", 1));
    CHECK_EQ(tx_guard_bench60m(101, 1), -1);
    CHECK_EQ(tx_guard_bench60m(-1, 1), -1);
    CHECK_EQ(tx_guard_bench60m_on(), 0);
    CHECK_EQ(tx_guard_bench60m(1, 1), 0);
    CHECK_EQ(tx_guard_may_key(TXG_SRC_ASKED, 5359000, RADIO_CW, 0), TXG_TX_OFF);        /* it turns nothing on */
    tx_guard_set_enabled(1);
    CHECK_EQ(tx_guard_ceiling(), 1);
    CHECK_STR(tx_guard_ceiling_text(), "the 60 m bench check");
    for (int s = 0; s < TXG_SRC_N; s++) {
        tx_guard_operator();
        if (TXG_SRC_AUTOMATIC(s))
            CHECK(tx_guard_may_key(s, 5359000, RADIO_CW, 0) != TXG_OK || TX_GUARD_60M_CHECKED);
        else                            /* VOX: a voice mode's alone, as everywhere */
            CHECK_EQ(tx_guard_may_key(s, 5359000, s == TXG_SRC_VOX ? RADIO_USB : RADIO_CW, 0), TXG_OK);
    }
    if (!TX_GUARD_60M_CHECKED)
        CHECK_EQ(tx_guard_may_key(TXG_SRC_FT8, 5357000, RADIO_USB, 1), TXG_BENCH_60M);
    CHECK_EQ(tx_guard_may_key(TXG_SRC_ASKED, 5330500, RADIO_USB, 0), TXG_OK);           /* no more than the rule */
    CHECK_EQ(tx_guard_may_key(TXG_SRC_ASKED, 5340000, RADIO_CW, 0), TXG_OUT_OF_BAND);
    CHECK_EQ(tx_guard_may_key(TXG_SRC_ASKED, 5359000, RADIO_AM, 0), TXG_60M_MODE);
    CHECK_EQ(tx_guard_may_key(TXG_SRC_ASKED, 6000000, RADIO_CW, 0), TXG_OUT_OF_BAND);
    tx_guard_set_enabled(0);
    CHECK_EQ(tx_guard_bench60m(50, 1), 0);
    CHECK_EQ(tx_guard_ceiling_at(5359000, RADIO_CW, 0), tx_guard_ceiling());
    CHECK(tx_guard_ceiling() <= 50);
    tx_guard_set_max_power(5);
    CHECK_EQ(tx_guard_ceiling(), 5);                            /* never over Max TX Power */
    tx_guard_set_enabled(1);
    CHECK_EQ(tx_guard_bench60m(0, 0), 0);
    CHECK_EQ(tx_guard_may_key(TXG_SRC_ASKED, 5359000, RADIO_CW, 0), TXG_OUT_OF_BAND);
    tx_guard_set_enabled(0);
    CHECK_EQ(tx_guard_bench60m(1, 1), 0);
    tx_guard_init();
    CHECK_EQ(tx_guard_bench60m_on(), 0);                        /* off at every start */
    tx_guard_set_radio_jp();
    CHECK_EQ(tx_guard_bench60m(1, 1), -1);
    tx_guard_init();
}

/* while keyed: the picture a page began is cut, a key-up allowed is not */
static void keyed(void)
{
    fresh(TXG_REGION_CA);
    if (!TX_GUARD_60M_CHECKED)
        return;
    CHECK_EQ(tx_guard_may_key(TXG_SRC_FT8, 5357000, RADIO_USB, 1), TXG_OK);
    tx_guard_keyed(1);
    CHECK_EQ(tx_guard_keyed_seg(5357000, RADIO_USB, 1), TXG_OK);
    tx_guard_keyed(0);
    tx_guard_operator();
    CHECK_EQ(tx_guard_may_key(TXG_SRC_SSTV, 14230000, RADIO_USB, 1), TXG_OK);
    tx_guard_keyed(1);
    CHECK_EQ(tx_guard_keyed_seg(5357000, RADIO_USB, 1), TXG_60M_MODE);
    tx_guard_keyed(0);
}

int main(void)
{
#ifdef TX_60M_LOCKED
    CHECK_EQ(TX_GUARD_60M_CHECKED, 0);
#else
    CHECK_EQ(TX_GUARD_60M_CHECKED, 1);
#endif
    grid();
    other_plans();
    plans();
    dials();
    kinds();
    split();
    width();
    bench();
    keyed();
    return check_done("test_tx_60m");
}
