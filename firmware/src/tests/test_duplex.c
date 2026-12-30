/* drivers/duplex.c: FM/DV repeater duplex. The offset arithmetic, the
 * Auto Repeater's table at every edge (+-1 Hz), who and which modes honour
 * it, the transmit frequency tx_guard is asked about (an output in the band
 * whose input is not: refused), the receive frequency a key-up goes back
 * to, REV, and the settings bytes (an older file: SIMPLEX). The edges and
 * offsets below are written out from the US band plan (ARRL), not taken
 * from the table under test. tx_guard.c is linked as the radio has it. */
#include <stddef.h>
#include "host.h"
#include "lib.h"
#include "radio.h"
#include "settings.h"
#include "tx_guard.h"
#include "../drivers/duplex.c"

#define MHZ(x) ((uint32_t)((x) * 1000000.0 + 0.5))
#define KHZ(x) ((uint32_t)((x) * 1000.0 + 0.5))

static void fresh(void)
{
    tx_guard_init();                    /* the US plan, Transmit OFF */
    duplex_init();
}

static void names(void)
{
    CHECK(host_same(duplex_name(DUP_SIMPLEX), "SIMPLEX"));
    CHECK(host_same(duplex_name(DUP_MINUS), "DUP-"));
    CHECK(host_same(duplex_name(DUP_PLUS), "DUP+"));
    CHECK(host_same(duplex_name(7), "?"));
    CHECK_EQ(duplex_of_name("simplex"), DUP_SIMPLEX);
    CHECK_EQ(duplex_of_name("OFF"), DUP_SIMPLEX);
    CHECK_EQ(duplex_of_name("-"), DUP_MINUS);
    CHECK_EQ(duplex_of_name("dup-"), DUP_MINUS);
    CHECK_EQ(duplex_of_name("+"), DUP_PLUS);
    CHECK_EQ(duplex_of_name("Dup+"), DUP_PLUS);
    CHECK_EQ(duplex_of_name("sideways"), -1);
}

/* the bands and their defaults: 10 m 100 kHz, 6 m 1 MHz, 2 m 600 kHz,
 * 70 cm 5 MHz (ARRL band plans) */
static void bands(void)
{
    CHECK_EQ(duplex_band(MHZ(27.999999)), -1);
    CHECK_EQ(duplex_band(MHZ(28.0)), DUP_BAND_10M);
    CHECK_EQ(duplex_band(MHZ(29.62)), DUP_BAND_10M);
    CHECK_EQ(duplex_band(MHZ(29.7)), DUP_BAND_10M);
    CHECK_EQ(duplex_band(MHZ(29.700001)), -1);
    CHECK_EQ(duplex_band(MHZ(49.999999)), -1);
    CHECK_EQ(duplex_band(MHZ(52.525)), DUP_BAND_6M);
    CHECK_EQ(duplex_band(MHZ(54.000001)), -1);
    CHECK_EQ(duplex_band(MHZ(143.999999)), -1);
    CHECK_EQ(duplex_band(MHZ(146.94)), DUP_BAND_2M);
    CHECK_EQ(duplex_band(MHZ(148.0)), DUP_BAND_2M);
    CHECK_EQ(duplex_band(MHZ(148.000001)), -1);
    CHECK_EQ(duplex_band(MHZ(419.999999)), -1);
    CHECK_EQ(duplex_band(MHZ(444.0)), DUP_BAND_70CM);
    CHECK_EQ(duplex_band(MHZ(450.000001)), -1);
    CHECK_EQ(duplex_band(MHZ(14.2)), -1);
    CHECK_EQ(duplex_offset_default(DUP_BAND_10M), KHZ(100));
    CHECK_EQ(duplex_offset_default(DUP_BAND_6M), MHZ(1.0));
    CHECK_EQ(duplex_offset_default(DUP_BAND_2M), KHZ(600));
    CHECK_EQ(duplex_offset_default(DUP_BAND_70CM), MHZ(5.0));
    CHECK_EQ(duplex_offset_default(-1), 0);
    CHECK_EQ(duplex_offset_default(DUP_BANDS), 0);
    for (int b = 0; b < DUP_BANDS; b++) {
        CHECK(duplex_offset_default(b) <= duplex_offset_max(b));
        CHECK(duplex_offset_max(b) % DUP_OFFSET_STEP == 0);
        CHECK(duplex_offset_max(b) / 1000 <= 65535);       /* kept as kHz in 16 bits */
        CHECK(!host_same(duplex_band_name(b), "?"));
    }
}

/* offsets: set within the band's range in whole kHz, refused otherwise,
 * nothing changed; 0 is the default again */
static void offsets(void)
{
    fresh();
    CHECK_EQ(duplex_offset(DUP_BAND_2M), KHZ(600));
    CHECK_EQ(duplex_set_offset(DUP_BAND_2M, MHZ(1.0)), 0);
    CHECK_EQ(duplex_offset(DUP_BAND_2M), MHZ(1.0));
    CHECK_EQ(duplex_offset(DUP_BAND_70CM), MHZ(5.0));     /* each band its own */
    CHECK_EQ(duplex_set_offset(DUP_BAND_2M, KHZ(600) + 1), -1);    /* not whole kHz */
    CHECK_EQ(duplex_set_offset(DUP_BAND_2M, duplex_offset_max(DUP_BAND_2M) + 1000), -1);
    CHECK_EQ(duplex_set_offset(DUP_BAND_2M, 999), -1);
    CHECK_EQ(duplex_set_offset(-1, KHZ(600)), -1);
    CHECK_EQ(duplex_set_offset(DUP_BANDS, KHZ(600)), -1);
    CHECK_EQ(duplex_offset(DUP_BAND_2M), MHZ(1.0));       /* the refusals changed nothing */
    CHECK_EQ(duplex_set_offset(DUP_BAND_2M, duplex_offset_max(DUP_BAND_2M)), 0);
    CHECK_EQ(duplex_offset(DUP_BAND_2M), duplex_offset_max(DUP_BAND_2M));
    CHECK_EQ(duplex_set_offset(DUP_BAND_2M, 0), 0);
    CHECK_EQ(duplex_offset(DUP_BAND_2M), KHZ(600));
    CHECK_EQ(duplex_offset(-1), 0);
}

/* the Auto Repeater's table, each edge +-1 Hz, [lo, hi) */
static void auto_table(void)
{
    static const struct { double lo, hi; int dir; } us[] = {
        { 145.1, 145.5, DUP_MINUS }, { 146.0, 146.4, DUP_PLUS }, { 146.6, 147.0, DUP_MINUS },
        { 147.0, 147.4, DUP_PLUS }, { 442.0, 445.0, DUP_PLUS }, { 447.0, 450.0, DUP_MINUS },
    };
    int r = TXG_REGION_US;

    CHECK_EQ(duplex_n_auto_us, (int)(sizeof us / sizeof us[0]));
    for (int i = 0; i < (int)(sizeof us / sizeof us[0]); i++) {
        uint32_t lo = MHZ(us[i].lo), hi = MHZ(us[i].hi);

        CHECK_EQ(duplex_auto_dir(lo, r), us[i].dir);
        CHECK_EQ(duplex_auto_dir(lo + 1, r), us[i].dir);
        CHECK_EQ(duplex_auto_dir(hi - 1, r), us[i].dir);
        CHECK_EQ(duplex_auto_dir((lo + hi) / 2, r), us[i].dir);
    }
    /* below each range and above it: simplex, unless the next range starts there */
    CHECK_EQ(duplex_auto_dir(MHZ(145.1) - 1, r), DUP_SIMPLEX);
    CHECK_EQ(duplex_auto_dir(MHZ(145.5), r), DUP_SIMPLEX);
    CHECK_EQ(duplex_auto_dir(MHZ(146.0) - 1, r), DUP_SIMPLEX);
    CHECK_EQ(duplex_auto_dir(MHZ(146.4), r), DUP_SIMPLEX);
    CHECK_EQ(duplex_auto_dir(MHZ(146.52), r), DUP_SIMPLEX);         /* the national simplex frequency */
    CHECK_EQ(duplex_auto_dir(MHZ(146.6) - 1, r), DUP_SIMPLEX);
    CHECK_EQ(duplex_auto_dir(MHZ(147.0) - 1, r), DUP_MINUS);        /* 146.99999 */
    CHECK_EQ(duplex_auto_dir(MHZ(147.0), r), DUP_PLUS);             /* 147.000: the next range's */
    CHECK_EQ(duplex_auto_dir(MHZ(147.4), r), DUP_SIMPLEX);
    CHECK_EQ(duplex_auto_dir(MHZ(147.42), r), DUP_SIMPLEX);
    CHECK_EQ(duplex_auto_dir(MHZ(442.0) - 1, r), DUP_SIMPLEX);
    CHECK_EQ(duplex_auto_dir(MHZ(445.0), r), DUP_SIMPLEX);
    CHECK_EQ(duplex_auto_dir(MHZ(446.0), r), DUP_SIMPLEX);          /* the 70 cm simplex calling frequency */
    CHECK_EQ(duplex_auto_dir(MHZ(447.0) - 1, r), DUP_SIMPLEX);
    CHECK_EQ(duplex_auto_dir(MHZ(450.0), r), DUP_SIMPLEX);
    CHECK_EQ(duplex_auto_dir(MHZ(144.39), r), DUP_SIMPLEX);         /* APRS */
    CHECK_EQ(duplex_auto_dir(MHZ(29.62), r), DUP_SIMPLEX);          /* no 10 m or 6 m ranges */
    CHECK_EQ(duplex_auto_dir(MHZ(52.525), r), DUP_SIMPLEX);
    /* only the US plan has a table */
    for (int g = 0; g < TXG_REGION_N; g++)
        if (g != TXG_REGION_US) {
            CHECK_EQ(duplex_auto_dir(MHZ(146.94), g), DUP_SIMPLEX);
            CHECK_EQ(duplex_auto_dir(MHZ(444.0), g), DUP_SIMPLEX);
        }
    CHECK_EQ(duplex_auto_dir(MHZ(146.94), -1), DUP_SIMPLEX);
    CHECK_EQ(duplex_auto_dir(MHZ(146.94), TXG_REGION_N), DUP_SIMPLEX);
}

/* the Auto Repeater's setting: ON by default on the US plan only */
static void auto_setting(void)
{
    fresh();
    CHECK_EQ(duplex_auto_setting(), DUP_AUTO_DEFAULT);
    CHECK(duplex_auto_on());                             /* tx_guard_init: the US plan */
    CHECK_EQ(tx_guard_set_region(TXG_REGION_NARROW, 0), 0);    /* narrowing: from anywhere */
    CHECK(!duplex_auto_on());                            /* the default elsewhere: OFF */
    duplex_set_auto(DUP_AUTO_ON);
    CHECK(duplex_auto_on());                             /* ON, but no table there */
    CHECK_EQ(duplex_dir_at(RADIO_FM, MHZ(146.94), 0), DUP_SIMPLEX);
    fresh();
    duplex_set_auto(DUP_AUTO_OFF);
    CHECK(!duplex_auto_on());
    duplex_set_auto(9);                                  /* not a setting: the default */
    CHECK_EQ(duplex_auto_setting(), DUP_AUTO_DEFAULT);
}

/* the direction in force: the DUP setting first, then (FM, Auto ON) the
 * table, else simplex; only FM and the DV modes, only the repeater bands */
static void dir_at(void)
{
    int a = -1;

    fresh();
    CHECK_EQ(duplex_dir_at(RADIO_FM, MHZ(146.94), &a), DUP_MINUS);
    CHECK_EQ(a, 1);
    CHECK_EQ(duplex_dir_at(RADIO_FM, MHZ(146.52), &a), DUP_SIMPLEX);
    CHECK_EQ(a, 0);
    CHECK_EQ(duplex_dir_at(RADIO_FM, MHZ(147.06), &a), DUP_PLUS);
    CHECK_EQ(duplex_dir_at(RADIO_DV, MHZ(146.94), &a), DUP_SIMPLEX);   /* the table: FM only */
    CHECK_EQ(duplex_dir_at(RADIO_USB, MHZ(146.94), &a), DUP_SIMPLEX);
    duplex_set(DUP_PLUS);                                /* the operator's DUP+ over the table */
    CHECK_EQ(duplex_dir_at(RADIO_FM, MHZ(146.94), &a), DUP_PLUS);
    CHECK_EQ(a, 0);
    CHECK_EQ(duplex_dir_at(RADIO_FM, MHZ(146.52), &a), DUP_PLUS);
    CHECK_EQ(duplex_dir_at(RADIO_DV, MHZ(145.33), &a), DUP_PLUS);
    CHECK_EQ(duplex_dir_at(RADIO_DMR, MHZ(442.5), &a), DUP_PLUS);
    for (int m = 0; m < RADIO_MODES; m++)                /* the modes: FM and DV only */
        CHECK_EQ(duplex_dir_at(m, MHZ(146.94), 0) == DUP_PLUS, m == RADIO_FM || RADIO_MODE_DV(m));
    CHECK_EQ(duplex_dir_at(RADIO_FM, MHZ(14.2), &a), DUP_SIMPLEX);     /* not a repeater band */
    CHECK_EQ(duplex_dir_at(RADIO_FM, MHZ(222.0), &a), DUP_SIMPLEX);
    duplex_set(DUP_SIMPLEX);
    duplex_set_auto(DUP_AUTO_OFF);
    CHECK_EQ(duplex_dir_at(RADIO_FM, MHZ(146.94), &a), DUP_SIMPLEX);
    CHECK_EQ(a, 0);
    duplex_set(5);                                       /* not a direction: SIMPLEX */
    CHECK_EQ(duplex_get(), DUP_SIMPLEX);
}

/* who honours it: the operator's voice and DTMF; never a data or automatic
 * source. VOX (#118) is the operator's voice at the mic (integration
 * 2026-12-23): through the repeater as the mic PTT */
static void sources(void)
{
    static const int yes[] = { TXG_SRC_MIC, TXG_SRC_BT, TXG_SRC_VOX, TXG_SRC_ASKED, TXG_SRC_WEB, TXG_SRC_DTMF,
                               TXG_SRC_VMEM, TXG_SRC_DVMEM, TXG_SRC_DVREPLY, TXG_SRC_DVPIC };

    for (int s = -2; s <= TXG_SRC_N; s++) {
        int want = 0;

        for (int i = 0; i < (int)(sizeof yes / sizeof yes[0]); i++)
            want |= s == yes[i];
        CHECK_EQ(duplex_src_ok(s), want);
    }
    /* by name, the ones that must stay simplex */
    CHECK(!duplex_src_ok(TXG_SRC_HOTSPOT));
    CHECK(!duplex_src_ok(TXG_SRC_BEACON));
    CHECK(!duplex_src_ok(TXG_SRC_TBEACON));
    CHECK(!duplex_src_ok(TXG_SRC_DIGI));
    CHECK(!duplex_src_ok(TXG_SRC_BBS));
    CHECK(!duplex_src_ok(TXG_SRC_ARDOP));
    CHECK(!duplex_src_ok(TXG_SRC_USBAUDIO));
    CHECK(!duplex_src_ok(TXG_SRC_FT8));
    CHECK(!duplex_src_ok(TXG_SRC_AUTO));
    CHECK(!duplex_src_ok(TXG_SRC_KEY));
    CHECK(!duplex_src_ok(TXG_SRC_CW));
    /* VOX's key-up planned as the mic's: 146.940 with the Auto Repeater,
     * DUP- 600 kHz on 146.340, RX kept */
    {
        struct duplex_tx m, v;

        fresh();
        duplex_plan(TXG_SRC_MIC, RADIO_FM, MHZ(146.94), MHZ(146.94), &m);
        duplex_plan(TXG_SRC_VOX, RADIO_FM, MHZ(146.94), MHZ(146.94), &v);
        CHECK_EQ(v.dir, DUP_MINUS);
        CHECK_EQ(v.tx_hz, MHZ(146.34));
        CHECK_EQ(v.tx_hz, m.tx_hz);
        CHECK_EQ(v.rx_hz, m.rx_hz);
        CHECK_EQ(v.ok, 1);
    }
}

/* the key-up's frequencies: TX = shown -/+ offset; RX kept for the unkey */
static void plan(void)
{
    struct duplex_tx t;

    fresh();
    /* 146.940 with the Auto Repeater: DUP-, 600 kHz: on 146.340 */
    duplex_plan(TXG_SRC_MIC, RADIO_FM, MHZ(146.94), MHZ(146.94), &t);
    CHECK_EQ(t.dir, DUP_MINUS);
    CHECK_EQ(t.from_auto, 1);
    CHECK_EQ(t.offset, KHZ(600));
    CHECK_EQ(t.tx_hz, MHZ(146.34));
    CHECK_EQ(t.rx_hz, MHZ(146.94));
    CHECK(t.ok);
    /* RIT: the receiver elsewhere; TX from the frequency shown, RX kept */
    duplex_plan(TXG_SRC_MIC, RADIO_FM, MHZ(146.94), MHZ(146.94) + 500, &t);
    CHECK_EQ(t.tx_hz, MHZ(146.34));
    CHECK_EQ(t.rx_hz, MHZ(146.94) + 500);
    /* 147.060 DUP+ */
    duplex_plan(TXG_SRC_ASKED, RADIO_FM, MHZ(147.06), MHZ(147.06), &t);
    CHECK_EQ(t.dir, DUP_PLUS);
    CHECK_EQ(t.tx_hz, MHZ(147.66));
    /* 444.100 DUP+ 5 MHz, 447.500 DUP- */
    duplex_plan(TXG_SRC_WEB, RADIO_FM, MHZ(444.1), MHZ(444.1), &t);
    CHECK_EQ(t.tx_hz, MHZ(449.1));
    duplex_plan(TXG_SRC_MIC, RADIO_FM, MHZ(447.5), MHZ(447.5), &t);
    CHECK_EQ(t.tx_hz, MHZ(442.5));
    /* a data source on the same frequency: simplex, nothing retuned */
    duplex_plan(TXG_SRC_BEACON, RADIO_FM, MHZ(146.94), MHZ(146.94), &t);
    CHECK_EQ(t.dir, DUP_SIMPLEX);
    CHECK_EQ(t.tx_hz, MHZ(146.94));
    CHECK_EQ(t.offset, 0);
    CHECK(t.ok);
    duplex_plan(TXG_SRC_HOTSPOT, RADIO_DV, MHZ(145.33), MHZ(145.33), &t);
    CHECK_EQ(t.tx_hz, MHZ(145.33));
    /* simplex: TX on the frequency shown (as before duplex), RX as given */
    duplex_plan(TXG_SRC_MIC, RADIO_FM, MHZ(146.52), MHZ(146.52) + 200, &t);
    CHECK_EQ(t.dir, DUP_SIMPLEX);
    CHECK_EQ(t.tx_hz, MHZ(146.52));
    CHECK_EQ(t.rx_hz, MHZ(146.52) + 200);
    /* the operator's DUP-, 10 m: 29.620 -> 29.520 (100 kHz) */
    duplex_set(DUP_MINUS);
    duplex_plan(TXG_SRC_MIC, RADIO_FM, MHZ(29.62), MHZ(29.62), &t);
    CHECK_EQ(t.tx_hz, MHZ(29.52));
    CHECK_EQ(t.from_auto, 0);
    /* 6 m with its offset set to 500 kHz: 53.010 -> 52.510 */
    CHECK_EQ(duplex_set_offset(DUP_BAND_6M, KHZ(500)), 0);
    duplex_plan(TXG_SRC_MIC, RADIO_FM, MHZ(53.01), MHZ(53.01), &t);
    CHECK_EQ(t.tx_hz, MHZ(52.51));
    /* a DV mode with DUP-: D-STAR 145.330 -> 144.730 */
    duplex_plan(TXG_SRC_MIC, RADIO_DV, MHZ(145.33), MHZ(145.33), &t);
    CHECK_EQ(t.tx_hz, MHZ(144.73));
    /* SSB with DUP- set: simplex */
    duplex_plan(TXG_SRC_MIC, RADIO_USB, MHZ(144.2), MHZ(144.2), &t);
    CHECK_EQ(t.dir, DUP_SIMPLEX);
    CHECK_EQ(t.tx_hz, MHZ(144.2));
}

/* SAFETY: the transmit frequency is what tx_guard judges. 147.990 DUP+
 * (600 kHz) receives in the band and would transmit on 148.590: refused,
 * though the receive frequency alone would pass; 146.940 DUP- is allowed
 * there and the plan's own edges hold (148.000 for FM's width). */
static void guard_on_tx(void)
{
    struct duplex_tx t;

    fresh();
    tx_guard_set_enabled(1);
    duplex_set(DUP_PLUS);
    duplex_plan(TXG_SRC_MIC, RADIO_FM, MHZ(147.99), MHZ(147.99), &t);
    CHECK_EQ(t.tx_hz, MHZ(148.59));
    CHECK_EQ(tx_guard_freq(MHZ(147.99), RADIO_FM, 0), TXG_OK);           /* the receive frequency would pass */
    CHECK_EQ(tx_guard_freq(t.tx_hz, RADIO_FM, 0), TXG_OUT_OF_BAND);
    CHECK_EQ(tx_guard_may_key(TXG_SRC_MIC, t.tx_hz, RADIO_FM, 0), TXG_OUT_OF_BAND);
    /* 147.390 DUP+ -> 147.990: allowed; 147.395 + 600 = 147.995: FM's
     * emission over 148.000, refused */
    duplex_plan(TXG_SRC_MIC, RADIO_FM, MHZ(147.39), MHZ(147.39), &t);
    CHECK_EQ(tx_guard_freq(t.tx_hz, RADIO_FM, 0), TXG_OK);
    duplex_plan(TXG_SRC_MIC, RADIO_FM, MHZ(147.999), MHZ(147.999), &t);
    CHECK_EQ(tx_guard_freq(t.tx_hz, RADIO_FM, 0), TXG_OUT_OF_BAND);
    /* DUP- from the bottom of 2 m: 144.300 -> 143.700, refused */
    duplex_set(DUP_MINUS);
    duplex_plan(TXG_SRC_MIC, RADIO_FM, MHZ(144.3), MHZ(144.3), &t);
    CHECK_EQ(t.tx_hz, MHZ(143.7));
    CHECK_EQ(tx_guard_may_key(TXG_SRC_MIC, t.tx_hz, RADIO_FM, 0), TXG_OUT_OF_BAND);
    /* 70 cm DUP- from 432.0 (5 MHz): 427.0, below the 430 MHz plan */
    duplex_plan(TXG_SRC_MIC, RADIO_FM, MHZ(432.0), MHZ(432.0), &t);
    CHECK_EQ(tx_guard_may_key(TXG_SRC_MIC, t.tx_hz, RADIO_FM, 0), TXG_OUT_OF_BAND);
    /* allowed one: 146.940 DUP- */
    duplex_plan(TXG_SRC_MIC, RADIO_FM, MHZ(146.94), MHZ(146.94), &t);
    CHECK_EQ(tx_guard_may_key(TXG_SRC_MIC, t.tx_hz, RADIO_FM, 0), TXG_OK);
    tx_guard_keyed(1);
    tx_guard_keyed(0);
    /* Transmit OFF still refuses first, for the duplex frequency too */
    tx_guard_set_enabled(0);
    CHECK_EQ(tx_guard_may_key(TXG_SRC_MIC, t.tx_hz, RADIO_FM, 0), TXG_TX_OFF);
    /* the narrowest plan (2 m 144-146): 146.940 DUP- receives outside it
     * and would transmit on 146.340, also outside: refused; 145.700 DUP-
     * (the UK/EU repeater outputs) -> 145.100 inside */
    fresh();
    tx_guard_set_enabled(1);
    CHECK_EQ(tx_guard_set_region(TXG_REGION_NARROW, 0), 0);
    duplex_set(DUP_MINUS);
    duplex_plan(TXG_SRC_MIC, RADIO_FM, MHZ(146.94), MHZ(146.94), &t);
    CHECK_EQ(tx_guard_may_key(TXG_SRC_MIC, t.tx_hz, RADIO_FM, 0), TXG_OUT_OF_BAND);
    duplex_plan(TXG_SRC_MIC, RADIO_FM, MHZ(145.7), MHZ(145.7), &t);
    CHECK_EQ(t.tx_hz, MHZ(145.1));
    CHECK_EQ(tx_guard_freq(t.tx_hz, RADIO_FM, 0), TXG_OK);
}

/* an offset that would wrap: no transmit (ok 0), never a wrapped frequency */
static void no_wrap(void)
{
    struct duplex_tx t;

    fresh();
    duplex_set(DUP_MINUS);
    CHECK_EQ(duplex_set_offset(DUP_BAND_70CM, duplex_offset_max(DUP_BAND_70CM)), 0);
    duplex_plan(TXG_SRC_MIC, RADIO_FM, MHZ(420.0), MHZ(420.0), &t);
    CHECK(t.ok);
    CHECK_EQ(t.tx_hz, MHZ(420.0) - duplex_offset_max(DUP_BAND_70CM));
    /* the plan only ever moves by the offset: never further than that */
    for (int d = DUP_MINUS; d <= DUP_PLUS; d++) {
        duplex_set(d);
        for (uint32_t hz = MHZ(144.0); hz <= MHZ(148.0); hz += KHZ(250)) {
            duplex_plan(TXG_SRC_MIC, RADIO_FM, hz, hz, &t);
            CHECK(t.ok);
            CHECK_EQ(d == DUP_MINUS ? hz - t.tx_hz : t.tx_hz - hz, t.offset);
            CHECK_EQ(t.offset, KHZ(600));
        }
    }
}

/* REV: listen on the input; transmit then goes to the output */
static void reverse(void)
{
    uint32_t to = 0;
    int dir = -1;

    fresh();
    CHECK_EQ(duplex_reverse(RADIO_FM, MHZ(146.94), &to, &dir), 0);     /* the table's DUP- */
    CHECK_EQ(to, MHZ(146.34));
    CHECK_EQ(dir, DUP_PLUS);
    duplex_set(dir);
    CHECK_EQ(duplex_reverse(RADIO_FM, to, &to, &dir), 0);              /* and back */
    CHECK_EQ(to, MHZ(146.94));
    CHECK_EQ(dir, DUP_MINUS);
    duplex_set(DUP_SIMPLEX);
    CHECK_EQ(duplex_reverse(RADIO_FM, MHZ(146.52), &to, &dir), -1);    /* simplex: nothing to swap */
    CHECK_EQ(duplex_reverse(RADIO_USB, MHZ(146.94), &to, &dir), -1);
    duplex_set(DUP_MINUS);
    CHECK_EQ(duplex_reverse(RADIO_FM, MHZ(144.3), &to, &dir), -1);     /* the input outside 2 m */
}

/* the settings bytes: an older file (all 0) is SIMPLEX with the defaults;
 * only the exact values set DUP-/DUP+ and the Auto Repeater; an offset
 * outside its band's range reads as the default; saved and read back */
/* one frequency's own offset (SET > Function > Duplex Offset, ONCE HERE) */
static void once(void)
{
    struct duplex_tx t;
    struct settings s;
    uint32_t to, out = MHZ(146.94);
    int dir;

    fresh();
    duplex_set(DUP_MINUS);
    CHECK_EQ(duplex_once(out, KHZ(1000)), 0);
    duplex_plan(TXG_SRC_MIC, RADIO_FM, out, out, &t);
    CHECK_EQ(t.tx_hz, MHZ(145.94));
    CHECK_EQ(t.rx_hz, out);
    /* every other frequency has the band's */
    duplex_plan(TXG_SRC_MIC, RADIO_FM, out + 10, out + 10, &t);
    CHECK_EQ(t.tx_hz, out + 10 - KHZ(600));
    duplex_plan(TXG_SRC_MIC, RADIO_FM, out - 10, out - 10, &t);
    CHECK_EQ(t.tx_hz, out - 10 - KHZ(600));
    CHECK_EQ(duplex_offset(DUP_BAND_2M), KHZ(600));
    /* REV to the input: a key-up there is on the output, exactly; and back */
    CHECK_EQ(duplex_reverse(RADIO_FM, out, &to, &dir), 0);
    CHECK_EQ(to, MHZ(145.94));
    CHECK_EQ(dir, DUP_PLUS);
    duplex_set_reverse(RADIO_FM, to, dir);
    duplex_plan(TXG_SRC_MIC, RADIO_FM, to, to, &t);
    CHECK_EQ(t.tx_hz, out);
    CHECK_EQ(duplex_reverse(RADIO_FM, to, &to, &dir), 0);
    CHECK_EQ(to, out);
    duplex_set_reverse(RADIO_FM, to, dir);
    duplex_plan(TXG_SRC_MIC, RADIO_FM, out, out, &t);
    CHECK_EQ(t.tx_hz, MHZ(145.94));
    /* REV of another repeater leaves it where it is */
    duplex_set_reverse(RADIO_FM, MHZ(146.16), DUP_PLUS);
    CHECK_EQ(duplex_offset_at(out), KHZ(1000));
    CHECK_EQ(duplex_offset_at(MHZ(146.16)), KHZ(600));
    /* never saved */
    memset(&s, 0, sizeof s);
    duplex_store(&s);
    for (int b = 0; b < DUP_BANDS; b++)
        CHECK_EQ(s.dup_offset_khz[b], 0);
    duplex_load(&s);
    CHECK_EQ(duplex_offset_at(out), KHZ(600));
    /* refused as a saved one is, and nothing changes */
    CHECK_EQ(duplex_once(out, KHZ(1000)), 0);
    CHECK_EQ(duplex_once(out, 500), -1);
    CHECK_EQ(duplex_once(out, KHZ(4001)), -1);
    CHECK_EQ(duplex_once(MHZ(14.074), KHZ(100)), -1);
    CHECK_EQ(duplex_offset_at(out), KHZ(1000));
    /* another band's word leaves it; this band's, or 0, ends it */
    CHECK_EQ(duplex_set_offset(DUP_BAND_70CM, KHZ(7600)), 0);
    CHECK_EQ(duplex_offset_at(out), KHZ(1000));
    CHECK_EQ(duplex_set_offset(DUP_BAND_2M, KHZ(600)), 0);
    CHECK_EQ(duplex_offset_at(out), KHZ(600));
    CHECK_EQ(duplex_once(out, KHZ(1000)), 0);
    CHECK_EQ(duplex_once(out, 0), 0);
    CHECK_EQ(duplex_offset_at(out), KHZ(600));
    CHECK_EQ(duplex_once(out, KHZ(1000)), 0);
    duplex_init();
    CHECK_EQ(duplex_offset_at(out), KHZ(600));
}

static void saved(void)
{
    struct settings s;

    fresh();
    memset(&s, 0, sizeof s);                             /* a file from before duplex */
    duplex_set(DUP_PLUS);
    duplex_set_auto(DUP_AUTO_OFF);
    CHECK_EQ(duplex_set_offset(DUP_BAND_2M, MHZ(1.0)), 0);
    duplex_load(&s);
    CHECK_EQ(duplex_get(), DUP_SIMPLEX);
    CHECK_EQ(duplex_auto_setting(), DUP_AUTO_DEFAULT);
    for (int b = 0; b < DUP_BANDS; b++)
        CHECK_EQ(duplex_offset(b), duplex_offset_default(b));
    /* another branch's bytes there (1, 2, 0xFF): never DUP-/DUP+ */
    for (int v = 0; v < 256; v++) {
        s.dup_dir = (uint8_t)v;
        s.dup_auto = (uint8_t)v;
        duplex_load(&s);
        CHECK_EQ(duplex_get(), v == DUP_SAVED_MINUS ? DUP_MINUS : v == DUP_SAVED_PLUS ? DUP_PLUS : DUP_SIMPLEX);
        CHECK_EQ(duplex_auto_setting(), v == DUP_AUTO_SAVED_OFF ? DUP_AUTO_OFF :
                                        v == DUP_AUTO_SAVED_ON ? DUP_AUTO_ON : DUP_AUTO_DEFAULT);
    }
    /* offsets: too large, as the default */
    s.dup_offset_khz[DUP_BAND_2M] = 0xFFFF;
    s.dup_offset_khz[DUP_BAND_70CM] = 7600;
    duplex_load(&s);
    CHECK_EQ(duplex_offset(DUP_BAND_2M), KHZ(600));
    CHECK_EQ(duplex_offset(DUP_BAND_70CM), MHZ(7.6));
    /* round trip */
    fresh();
    duplex_set(DUP_MINUS);
    duplex_set_auto(DUP_AUTO_OFF);
    CHECK_EQ(duplex_set_offset(DUP_BAND_10M, KHZ(100)), 0);
    CHECK_EQ(duplex_set_offset(DUP_BAND_6M, KHZ(500)), 0);
    CHECK_EQ(duplex_set_offset(DUP_BAND_2M, MHZ(1.6)), 0);
    memset(&s, 0x33, sizeof s);
    s.tx_enable = 0;
    duplex_store(&s);
    CHECK_EQ(s.dup_dir, DUP_SAVED_MINUS);
    CHECK_EQ(s.dup_auto, DUP_AUTO_SAVED_OFF);
    CHECK_EQ(s.dup_offset_khz[DUP_BAND_2M], 1600);
    CHECK_EQ(s.dup_offset_khz[DUP_BAND_70CM], 0);       /* not set: the default, as 0 */
    CHECK_EQ(s.pad886[0] | s.pad886[1], 0);
    CHECK_EQ(s.tx_enable, 0);                           /* nothing else touched */
    CHECK_EQ(s.heard, 0x33);
    duplex_init();
    duplex_load(&s);
    CHECK_EQ(duplex_get(), DUP_MINUS);
    CHECK_EQ(duplex_auto_setting(), DUP_AUTO_OFF);
    CHECK_EQ(duplex_offset(DUP_BAND_6M), KHZ(500));
    CHECK_EQ(duplex_offset(DUP_BAND_2M), MHZ(1.6));
    CHECK_EQ(duplex_offset(DUP_BAND_70CM), MHZ(5.0));
    duplex_set(DUP_PLUS);
    duplex_set_auto(DUP_AUTO_ON);
    duplex_store(&s);
    CHECK_EQ(s.dup_dir, DUP_SAVED_PLUS);
    CHECK_EQ(s.dup_auto, DUP_AUTO_SAVED_ON);
    duplex_set(DUP_SIMPLEX);
    duplex_set_auto(DUP_AUTO_DEFAULT);
    duplex_store(&s);
    CHECK_EQ(s.dup_dir, 0);
    CHECK_EQ(s.dup_auto, 0);
    /* the bytes where docs/SETTINGS_MAP.md says */
    CHECK_EQ((int)offsetof(struct settings, dup_dir), 876);
    CHECK_EQ((int)offsetof(struct settings, dup_auto), 877);
    CHECK_EQ((int)offsetof(struct settings, dup_offset_khz), 878);
    CHECK_EQ((int)sizeof s.dup_offset_khz, 2 * DUP_BANDS);
    CHECK_EQ((int)offsetof(struct settings, pad886), 886);
}

/* a code plug channel's own shift (tx_guard_cp_put) */
static uint32_t mic_tx(uint32_t hz)
{
    struct duplex_tx t;

    duplex_plan(TXG_SRC_MIC, RADIO_FM, hz, hz, &t);
    return t.tx_hz;
}

static void channel(uint32_t hz, uint32_t tx_hz)
{
    const struct tx_guard_cp_ch c = { .hz = hz, .tx_hz = tx_hz, .mode = RADIO_FM };

    tx_guard_cp_put(&c);
}

static void channel_own(void)
{
    struct settings s;
    uint32_t to = 0;
    int d = -1;

    fresh();
    /* -1 MHz on 146.800 alone, the band's 600 kHz everywhere else; no DUP
     * set; in its own mode only */
    channel(MHZ(146.80), MHZ(145.80));
    CHECK_EQ(duplex_get(), DUP_SIMPLEX);
    CHECK_EQ(mic_tx(MHZ(146.80)), MHZ(145.80));
    CHECK_EQ(duplex_dir_at(RADIO_FM, MHZ(146.80), &d), DUP_MINUS);
    CHECK_EQ(d, 0);                                     /* not the Auto Repeater's */
    CHECK_EQ(duplex_dir_at(RADIO_USB, MHZ(146.80), 0), DUP_SIMPLEX);
    CHECK_EQ(duplex_dir_at(RADIO_DV, MHZ(146.80), 0), DUP_SIMPLEX);
    CHECK_EQ(duplex_dir_at(RADIO_USB, MHZ(146.94), 0), DUP_SIMPLEX);
    CHECK_EQ(mic_tx(MHZ(146.94)), MHZ(146.34));
    CHECK_EQ(mic_tx(MHZ(146.80) - 10), MHZ(146.20) - 10);       /* one step off it: the VFO's */
    CHECK_EQ(mic_tx(MHZ(146.80) + 10), MHZ(146.20) + 10);
    duplex_set(DUP_MINUS);                              /* its own direction by hand: its offset */
    CHECK_EQ(mic_tx(MHZ(146.80)), MHZ(145.80));
    CHECK_EQ(mic_tx(MHZ(145.80)), MHZ(145.20));         /* DUP- on the input by hand: the band's */
    duplex_set(DUP_PLUS);                               /* the other: the operator's (tx_guard refuses it there) */
    CHECK_EQ(mic_tx(MHZ(146.80)), MHZ(147.40));
    CHECK_EQ(duplex_by_hand(), 0);
    duplex_set(DUP_SIMPLEX);                            /* SIMPLEX by hand: talk around */
    CHECK_EQ(mic_tx(MHZ(146.80)), MHZ(146.80));
    CHECK_EQ(duplex_get(), DUP_SIMPLEX);
    CHECK_EQ(duplex_by_hand(), 1);
    duplex_store(&s);                                   /* in no file: a restart has the channel's shift */
    CHECK_EQ(s.dup_dir, 0);
    duplex_load(&s);
    CHECK_EQ(duplex_by_hand(), 0);
    CHECK_EQ(mic_tx(MHZ(146.80)), MHZ(145.80));
    duplex_set(DUP_SIMPLEX);
    duplex_clear();
    CHECK_EQ(mic_tx(MHZ(146.80)), MHZ(145.80));
    CHECK_EQ(mic_tx(MHZ(146.97)), MHZ(146.37));         /* off the channel: the Auto Repeater's, as ever */
    CHECK_EQ(mic_tx(MHZ(145.80)), MHZ(145.80));         /* its input: simplex */
    /* REV: tuning leaves a channel, so none there */
    to = 5;
    d = 7;
    CHECK_EQ(duplex_reverse(RADIO_FM, MHZ(146.80), &to, &d), -1);
    CHECK_EQ(to, 5u);
    CHECK_EQ(d, 7);
    /* the operator's own bytes never the channel's */
    memset(&s, 0, sizeof s);
    duplex_store(&s);
    CHECK_EQ(s.dup_dir | s.dup_offset_khz[DUP_BAND_2M], 0);
    /* the band's offset set by hand: the other frequencies', never the channel's */
    CHECK_EQ(duplex_set_offset(DUP_BAND_2M, KHZ(700)), 0);
    CHECK_EQ(mic_tx(MHZ(146.80)), MHZ(145.80));
    CHECK_EQ(mic_tx(MHZ(146.70)), MHZ(146.00));
    /* a simplex channel in the Auto Repeater's range: no shift there, the
     * Auto Repeater ON by hand too; the channel before it: the VFO's */
    fresh();
    CHECK_EQ(mic_tx(MHZ(146.94)), MHZ(146.34));
    channel(MHZ(146.94), MHZ(146.94));
    CHECK_EQ(duplex_auto_on(), 1);
    CHECK_EQ(mic_tx(MHZ(146.94)), MHZ(146.94));
    CHECK_EQ(mic_tx(MHZ(146.97)), MHZ(146.37));
    CHECK_EQ(mic_tx(MHZ(146.80)), MHZ(146.20));
    duplex_set_auto(DUP_AUTO_ON);
    CHECK_EQ(mic_tx(MHZ(146.94)), MHZ(146.94));
    /* the same output picked again with another input: that one */
    channel(MHZ(146.80), MHZ(146.10));
    CHECK_EQ(mic_tx(MHZ(146.80)), MHZ(146.10));
    CHECK_EQ(duplex_offset_at(0), 0u);
    /* off it, on its own frequency: the operator's */
    channel(0, 0);
    CHECK_EQ(mic_tx(MHZ(146.80)), MHZ(146.20));
    CHECK_EQ(duplex_reverse(RADIO_FM, MHZ(146.80), &to, &d), 0);
    CHECK_EQ(to, MHZ(146.20));
    /* REV off a channel: the Auto Repeater's direction back is not left set */
    CHECK_EQ(duplex_reverse(RADIO_FM, MHZ(146.97), &to, &d), 0);
    duplex_set_reverse(RADIO_FM, to, d);
    CHECK_EQ(to, MHZ(146.37));
    CHECK_EQ(mic_tx(to), MHZ(146.97));
    CHECK_EQ(duplex_reverse(RADIO_FM, to, &to, &d), 0);
    CHECK_EQ(to, MHZ(146.97));
    duplex_set_reverse(RADIO_FM, to, d);
    CHECK_EQ(duplex_get(), DUP_SIMPLEX);
    fresh();
}

/* the power-on state */
static void power_on(void)
{
    duplex_set(DUP_PLUS);
    duplex_set_auto(DUP_AUTO_OFF);
    duplex_set_offset(DUP_BAND_2M, MHZ(1.0));
    duplex_init();
    CHECK_EQ(duplex_get(), DUP_SIMPLEX);
    CHECK_EQ(duplex_auto_setting(), DUP_AUTO_DEFAULT);
    CHECK_EQ(duplex_offset(DUP_BAND_2M), KHZ(600));
}

/* the console's "dup" words (ui_cmd.c, the USB console only): each
 * changes only what it names, a bad word or number changes nothing */
static int run(const char *a0, const char *a1, const char *a2)
{
    char b0[16], b1[16], b2[16];
    char *argv[3] = { b0, b1, b2 };
    int argc = 0;

    if (a0)
        strcpy(b0, a0), argc = 1;
    if (a1)
        strcpy(b1, a1), argc = 2;
    if (a2)
        strcpy(b2, a2), argc = 3;
    return duplex_cmd(argc, argv);
}

static void console(void)
{
    fresh();
    CHECK_EQ(run(0, 0, 0), DUP_CMD_SHOW);
    CHECK_EQ(run("+", 0, 0), DUP_CMD_SET);
    CHECK_EQ(duplex_get(), DUP_PLUS);
    CHECK_EQ(run("minus", 0, 0), DUP_CMD_SET);
    CHECK_EQ(duplex_get(), DUP_MINUS);
    CHECK_EQ(run("simplex", 0, 0), DUP_CMD_SET);
    CHECK_EQ(duplex_get(), DUP_SIMPLEX);
    CHECK_EQ(run("sideways", 0, 0), DUP_CMD_USAGE);
    CHECK_EQ(run("+", "x", 0), DUP_CMD_USAGE);      /* nothing after a direction */
    CHECK_EQ(duplex_get(), DUP_SIMPLEX);

    /* offset BAND kHz: 0 the default; outside 1..max or not whole kHz refused */
    CHECK_EQ(run("offset", "2m", "500"), DUP_CMD_SET);
    CHECK_EQ(duplex_offset(DUP_BAND_2M), KHZ(500));
    CHECK_EQ(duplex_offset(DUP_BAND_70CM), MHZ(5));
    CHECK_EQ(run("offset", "70cm", "7600"), DUP_CMD_SET);
    CHECK_EQ(duplex_offset(DUP_BAND_70CM), KHZ(7600));
    CHECK_EQ(run("offset", "10M", "100"), DUP_CMD_SET);
    CHECK_EQ(run("offset", "6m", "1700"), DUP_CMD_SET);
    CHECK_EQ(duplex_offset(DUP_BAND_6M), KHZ(1700));
    CHECK_EQ(run("offset", "2m", "4001"), DUP_CMD_REFUSED);         /* over 4 MHz */
    CHECK_EQ(run("offset", "2m", "4000"), DUP_CMD_SET);
    CHECK_EQ(duplex_offset(DUP_BAND_2M), KHZ(4000));
    CHECK_EQ(run("offset", "2m", "0"), DUP_CMD_SET);                /* back to 600 kHz */
    CHECK_EQ(duplex_offset(DUP_BAND_2M), KHZ(600));
    CHECK_EQ(run("offset", "2m", "-600"), DUP_CMD_REFUSED);
    CHECK_EQ(run("offset", "2m", "6x0"), DUP_CMD_REFUSED);
    CHECK_EQ(run("offset", "2m", ""), DUP_CMD_REFUSED);
    CHECK_EQ(run("offset", "2m", "99999999999"), DUP_CMD_REFUSED);  /* no wrap to a small number */
    CHECK_EQ(run("offset", "10m", "1701"), DUP_CMD_REFUSED);
    CHECK_EQ(run("offset", "70cm", "10001"), DUP_CMD_REFUSED);
    CHECK_EQ(run("offset", "1.25m", "1600"), DUP_CMD_REFUSED);      /* no such band here */
    CHECK_EQ(run("offset", "2m", 0), DUP_CMD_USAGE);
    CHECK_EQ(duplex_offset(DUP_BAND_2M), KHZ(600));                 /* the refusals changed nothing */
    CHECK_EQ(duplex_offset(DUP_BAND_10M), KHZ(100));

    /* auto on|off|default */
    CHECK_EQ(run("auto", "off", 0), DUP_CMD_SET);
    CHECK_EQ(duplex_auto_setting(), DUP_AUTO_OFF);
    CHECK_EQ(run("auto", "ON", 0), DUP_CMD_SET);
    CHECK_EQ(duplex_auto_setting(), DUP_AUTO_ON);
    CHECK_EQ(run("auto", "default", 0), DUP_CMD_SET);
    CHECK_EQ(duplex_auto_setting(), DUP_AUTO_DEFAULT);
    CHECK_EQ(run("auto", "maybe", 0), DUP_CMD_USAGE);
    CHECK_EQ(run("auto", 0, 0), DUP_CMD_USAGE);
    CHECK_EQ(duplex_auto_setting(), DUP_AUTO_DEFAULT);

    /* none of it touches Transmit */
    CHECK(!tx_guard_enabled());
}

int main(void)
{
    names();
    bands();
    offsets();
    auto_table();
    auto_setting();
    dir_at();
    sources();
    plan();
    guard_on_tx();
    no_wrap();
    reverse();
    once();
    saved();
    power_on();
    channel_own();
    console();
    return check_done("test_duplex");
}
