/* drivers/txfreq.c: where a key-up transmits, dTX (XIT) and SPLIT
 * (issue #119). The arithmetic and its limits, the sources and modes that
 * honour it, SPLIT kept to the receiver's band, and the TRANSMIT frequency
 * tx_guard is asked about: an emission that dTX or SPLIT puts over a band
 * edge is refused, its mode's bandwidth included, +-1 Hz either side of
 * the edge. Edges written out from 47 CFR 97.301 (14.000-14.350,
 * 144-148 MHz), widths from tx_guard_emission (not repeated here). Also
 * the settings bytes: an older file reads OFF. tx_guard.c is linked as the
 * radio has it. */
#include <stddef.h>
#include "host.h"
#include "lib.h"
#include "radio.h"
#include "settings.h"
#include "tx_guard.h"
#include "../drivers/txfreq.c"

#define MHZ(x) ((uint32_t)((x) * 1000000.0 + 0.5))

static void fresh(void)
{
    tx_guard_init();                    /* the US plan, Transmit OFF */
    txfreq_init();
}

/* the frequency a key-up by @src transmits on, TXF_OK expected */
static uint32_t tx_of(int src, int mode, uint32_t shown, int dtx)
{
    uint32_t tx = 1;

    CHECK_EQ(txfreq_plan(src, mode, shown, shown, dtx, &tx), TXF_OK);
    return tx;
}

static void off_is_simplex(void)
{
    fresh();
    CHECK_EQ(txfreq_dtx(), 0);
    CHECK_EQ(txfreq_split(), 0);
    CHECK_EQ(txfreq_split_hz(), 0u);
    /* nothing on: the frequency shown, whatever the shared offset (RIT
       moves only the receiver) */
    CHECK_EQ(tx_of(TXG_SRC_MIC, RADIO_USB, MHZ(14.2), 1500), MHZ(14.2));
    CHECK_EQ(tx_of(TXG_SRC_MIC, RADIO_USB, MHZ(14.2), -9990), MHZ(14.2));
    /* the base (duplex's offset frequency) passes through untouched */
    {
        uint32_t tx = 0;

        CHECK_EQ(txfreq_plan(TXG_SRC_MIC, RADIO_FM, MHZ(146.94), MHZ(146.34), 0, &tx), TXF_OK);
        CHECK_EQ(tx, MHZ(146.34));
    }
}

static void dtx_math(void)
{
    fresh();
    txfreq_set_dtx(1);
    CHECK_EQ(txfreq_dtx(), 1);
    CHECK_EQ(tx_of(TXG_SRC_MIC, RADIO_USB, MHZ(14.2), 1500), MHZ(14.2) + 1500);
    CHECK_EQ(tx_of(TXG_SRC_MIC, RADIO_USB, MHZ(14.2), -1500), MHZ(14.2) - 1500);
    CHECK_EQ(tx_of(TXG_SRC_MIC, RADIO_USB, MHZ(14.2), 0), MHZ(14.2));
    /* +-9.99 kHz at most, as RIT; more is held to it */
    CHECK_EQ(TXF_DTX_MAX, RADIO_RIT_MAX);
    CHECK_EQ(tx_of(TXG_SRC_MIC, RADIO_CW, MHZ(7.03), TXF_DTX_MAX), MHZ(7.03) + TXF_DTX_MAX);
    CHECK_EQ(tx_of(TXG_SRC_MIC, RADIO_CW, MHZ(7.03), TXF_DTX_MAX + 1), MHZ(7.03) + TXF_DTX_MAX);
    CHECK_EQ(tx_of(TXG_SRC_MIC, RADIO_CW, MHZ(7.03), -TXF_DTX_MAX - 1), MHZ(7.03) - TXF_DTX_MAX);
    /* on the base: duplex's input frequency plus dTX */
    {
        uint32_t tx = 0;

        CHECK_EQ(txfreq_plan(TXG_SRC_MIC, RADIO_FM, MHZ(146.94), MHZ(146.34), 2500, &tx), TXF_OK);
        CHECK_EQ(tx, MHZ(146.34) + 2500);
    }
    /* every mode that transmits */
    for (int m = 0; m < RADIO_MODES; m++) {
        uint32_t tx = 0;

        CHECK_EQ(txfreq_plan(TXG_SRC_MIC, m, MHZ(28.4), MHZ(28.4), 100, &tx), TXF_OK);
        CHECK_EQ(tx, m == RADIO_WFM ? MHZ(28.4) : MHZ(28.4) + 100);
    }
    /* no wrap below 0 Hz or past 32 bits: refused, the base kept */
    {
        uint32_t tx = 0;

        CHECK_EQ(txfreq_plan(TXG_SRC_MIC, RADIO_USB, 1000, 1000, -1001, &tx), TXF_WRAP);
        CHECK_EQ(tx, 1000u);
        CHECK_EQ(txfreq_plan(TXG_SRC_MIC, RADIO_USB, 1000, 1000, -1000, &tx), TXF_OK);
        CHECK_EQ(tx, 0u);
        CHECK_EQ(txfreq_plan(TXG_SRC_MIC, RADIO_USB, 0xFFFFFFF0u, 0xFFFFFFF0u, 16, &tx), TXF_WRAP);
        CHECK_EQ(tx, 0xFFFFFFF0u);
        CHECK_EQ(txfreq_plan(TXG_SRC_MIC, RADIO_USB, 0xFFFFFFF0u, 0xFFFFFFF0u, 15, &tx), TXF_OK);
        CHECK_EQ(tx, 0xFFFFFFFFu);
    }
    txfreq_set_dtx(0);
    CHECK_EQ(tx_of(TXG_SRC_MIC, RADIO_USB, MHZ(14.2), 1500), MHZ(14.2));
}

/* the operator's keying honours it; the unattended sources never move.
 * VOX (#118) is the operator's speech at the mic, so it moves as the mic
 * PTT does (integration 2026-12-23) */
static void sources(void)
{
    static const int moved[] = {
        TXG_SRC_MIC, TXG_SRC_BT, TXG_SRC_ASKED, TXG_SRC_KEY, TXG_SRC_VOX, TXG_SRC_WEB, TXG_SRC_CW, TXG_SRC_VMEM,
        TXG_SRC_DTMF, TXG_SRC_DVMEM, TXG_SRC_RTTY, TXG_SRC_PSK, TXG_SRC_HELL, TXG_SRC_FELD,
        TXG_SRC_OLIVIA, TXG_SRC_SSTV, TXG_SRC_FT8, TXG_SRC_FT4, TXG_SRC_JT65, TXG_SRC_USBAUDIO,
        TXG_SRC_JS8, TXG_SRC_DVPIC, TXG_SRC_JT9,
    };
    static const int kept[] = {
        TXG_SRC_AUTO, TXG_SRC_WSPR, TXG_SRC_BEACON, TXG_SRC_DIGI, TXG_SRC_BBS, TXG_SRC_SWEEP,
        TXG_SRC_SWEEP_ID, TXG_SRC_TBEACON, TXG_SRC_DVREPLY, TXG_SRC_ARDOP, TXG_SRC_XARA,
        TXG_SRC_HOTSPOT, TXG_SRC_TUNE, -1, TXG_SRC_N, 1000,
    };
    int n = 0;

    fresh();
    txfreq_set_dtx(1);
    CHECK(txfreq_set_split_hz(MHZ(14.25)) == 0);
    for (unsigned i = 0; i < sizeof moved / sizeof moved[0]; i++) {
        CHECK(txfreq_src_ok(moved[i]));
        CHECK_EQ(tx_of(moved[i], RADIO_USB, MHZ(14.2), 700), MHZ(14.2) + 700);
    }
    for (unsigned i = 0; i < sizeof kept / sizeof kept[0]; i++) {
        CHECK(!txfreq_src_ok(kept[i]));
        CHECK_EQ(tx_of(kept[i], RADIO_USB, MHZ(14.2), 700), MHZ(14.2));
    }
    txfreq_set_split(1);
    for (unsigned i = 0; i < sizeof kept / sizeof kept[0]; i++)
        CHECK_EQ(tx_of(kept[i], RADIO_USB, MHZ(14.2), 700), MHZ(14.2));
    /* every source is one list or the other */
    for (int s = 0; s < TXG_SRC_N; s++) {
        int in = 0;

        for (unsigned i = 0; i < sizeof moved / sizeof moved[0]; i++)
            in += moved[i] == s;
        for (unsigned i = 0; i < sizeof kept / sizeof kept[0]; i++)
            in += kept[i] == s;
        CHECK_EQ(in, 1);
        n += in;
    }
    CHECK_EQ(n, TXG_SRC_N);
}

static void split(void)
{
    uint32_t tx = 0;

    fresh();
    txfreq_set_split(1);
    CHECK_EQ(txfreq_split(), 1);
    /* nothing set: refused, never the shown frequency by surprise */
    CHECK_EQ(txfreq_plan(TXG_SRC_MIC, RADIO_USB, MHZ(14.195), MHZ(14.195), 0, &tx), TXF_SPLIT_UNSET);
    CHECK_EQ(tx, MHZ(14.195));
    /* the other VFO's frequency */
    CHECK_EQ(txfreq_set_split_hz(MHZ(14.225)), 0);
    CHECK_EQ(tx_of(TXG_SRC_MIC, RADIO_USB, MHZ(14.195), 0), MHZ(14.225));
    /* dTX on top of it */
    txfreq_set_dtx(1);
    CHECK_EQ(tx_of(TXG_SRC_MIC, RADIO_USB, MHZ(14.195), -300), MHZ(14.225) - 300);
    txfreq_set_dtx(0);
    /* SPLIT replaces duplex's base */
    CHECK_EQ(txfreq_set_split_hz(MHZ(146.52)), 0);
    CHECK_EQ(txfreq_plan(TXG_SRC_MIC, RADIO_FM, MHZ(146.94), MHZ(146.34), 0, &tx), TXF_OK);
    CHECK_EQ(tx, MHZ(146.52));
    /* another band: refused (no cross-band split) */
    CHECK_EQ(txfreq_set_split_hz(MHZ(7.15)), 0);
    CHECK_EQ(txfreq_plan(TXG_SRC_MIC, RADIO_USB, MHZ(14.195), MHZ(14.195), 0, &tx), TXF_SPLIT_BAND);
    CHECK_EQ(tx, MHZ(14.195));
    /* the receiver outside every band: refused */
    CHECK_EQ(txfreq_set_split_hz(MHZ(14.2)), 0);
    CHECK_EQ(txfreq_plan(TXG_SRC_MIC, RADIO_USB, MHZ(15.0), MHZ(15.0), 0, &tx), TXF_SPLIT_BAND);
    /* the split frequency's own limits: refused, nothing changed */
    CHECK_EQ(txfreq_set_split_hz(0), -1);
    CHECK_EQ(txfreq_set_split_hz(TXF_SPLIT_HZ_MAX + 1), -1);
    CHECK_EQ(txfreq_split_hz(), MHZ(14.2));
    CHECK_EQ(txfreq_set_split_hz(TXF_SPLIT_HZ_MAX), 0);
    /* turning on: kept in the same band, else from the shown frequency */
    txfreq_init();
    txfreq_split_from(MHZ(14.195));
    CHECK_EQ(txfreq_split_hz(), MHZ(14.195));
    CHECK_EQ(txfreq_set_split_hz(MHZ(14.21)), 0);
    txfreq_split_from(MHZ(14.195));
    CHECK_EQ(txfreq_split_hz(), MHZ(14.21));
    txfreq_split_from(MHZ(7.1));
    CHECK_EQ(txfreq_split_hz(), MHZ(7.1));
    CHECK(txfreq_why_text(TXF_SPLIT_BAND)[0] != '?');
    CHECK(txfreq_why_text(TXF_SPLIT_UNSET)[0] != '?');
    CHECK(txfreq_why_text(TXF_WRAP)[0] != '?');
    CHECK(host_same(txfreq_why_text(TXF_N), "?"));
}

/* cross-band split: 2 m and 70 cm only, and only when set */
static void cross(void)
{
    uint32_t tx = 0, dn = MHZ(435.5), up = MHZ(145.9);

    fresh();
    txfreq_set_split(1);
    CHECK_EQ(txfreq_xband(), TXF_XB_OFF);
    CHECK_EQ(txfreq_set_split_hz(up), 0);
    CHECK_EQ(txfreq_plan(TXG_SRC_MIC, RADIO_USB, dn, dn, 0, &tx), TXF_SPLIT_BAND);
    CHECK_EQ(tx, dn);
    for (int how = TXF_XB_ON; how < TXF_XB_N; how++) {
        txfreq_set_xband(how);
        CHECK_EQ(tx_of(TXG_SRC_MIC, RADIO_USB, dn, 0), up);
        txfreq_split_from(dn);                          /* kept */
        CHECK_EQ(txfreq_split_hz(), up);
        CHECK_EQ(txfreq_set_split_hz(dn), 0);           /* the other way round */
        CHECK_EQ(tx_of(TXG_SRC_MIC, RADIO_USB, up, 0), dn);
        /* never with HF or 6 m, nor outside the plan */
        CHECK_EQ(txfreq_plan(TXG_SRC_MIC, RADIO_USB, MHZ(14.2), MHZ(14.2), 0, &tx), TXF_SPLIT_BAND);
        CHECK_EQ(txfreq_plan(TXG_SRC_MIC, RADIO_USB, MHZ(50.2), MHZ(50.2), 0, &tx), TXF_SPLIT_BAND);
        CHECK_EQ(txfreq_plan(TXG_SRC_MIC, RADIO_FM, MHZ(155.0), MHZ(155.0), 0, &tx), TXF_SPLIT_BAND);
        CHECK_EQ(txfreq_set_split_hz(MHZ(14.2)), 0);
        CHECK_EQ(txfreq_plan(TXG_SRC_MIC, RADIO_USB, dn, dn, 0, &tx), TXF_SPLIT_BAND);
        CHECK_EQ(txfreq_set_split_hz(MHZ(155.0)), 0);
        CHECK_EQ(txfreq_plan(TXG_SRC_MIC, RADIO_FM, dn, dn, 0, &tx), TXF_SPLIT_BAND);
        CHECK_EQ(txfreq_set_split_hz(up), 0);
        /* the unattended sources: the frequency shown, as ever */
        CHECK_EQ(txfreq_plan(TXG_SRC_HOTSPOT, RADIO_FM, dn, dn, 0, &tx), TXF_OK);
        CHECK_EQ(tx, dn);
    }
    /* TRACK: along with the dial, not by a jump, not over the edge */
    CHECK_EQ(txfreq_track(dn, dn + 1500), 1);
    CHECK_EQ(txfreq_split_hz(), up + 1500);
    CHECK_EQ(txfreq_track(dn, dn - 1500), 1);
    CHECK_EQ(txfreq_split_hz(), up);
    CHECK_EQ(txfreq_track(dn, dn), 0);
    CHECK_EQ(txfreq_track(dn, dn + TXF_TRACK_MAX + 1), 0);
    CHECK_EQ(txfreq_track(dn, up), 0);                  /* another band */
    CHECK_EQ(txfreq_set_split_hz(MHZ(144.0) + 100), 0);
    CHECK_EQ(txfreq_track(dn, dn - 200), 0);
    CHECK_EQ(txfreq_split_hz(), MHZ(144.0) + 100);
    CHECK_EQ(txfreq_set_split_hz(MHZ(435.6)), 0);       /* a split in one band stays */
    CHECK_EQ(txfreq_track(dn, dn + 100), 0);
    CHECK_EQ(txfreq_set_split_hz(up), 0);
    txfreq_set_split(0);
    CHECK_EQ(txfreq_track(dn, dn + 100), 0);
    txfreq_set_split(1);
    txfreq_set_xband(TXF_XB_ON);
    CHECK_EQ(txfreq_track(dn, dn + 100), 0);
    CHECK_EQ(txfreq_split_hz(), up);
    /* saved: exactly the two bytes */
    for (int v = 0; v < 256; v++) {
        struct settings s = { 0 };

        s.split_xband = (uint8_t)v;
        txfreq_load(&s);
        CHECK_EQ(txfreq_xband(), v == 0x5A ? TXF_XB_ON : v == 0x5B ? TXF_XB_TRACK : TXF_XB_OFF);
        txfreq_store(&s);
        CHECK_EQ(s.split_xband, v == 0x5A || v == 0x5B ? v : 0);
    }
    txfreq_set_xband(TXF_XB_N);
    CHECK_EQ(txfreq_xband(), TXF_XB_OFF);
    txfreq_init();
}

/* tx_guard asked about the transmit frequency: the emission's edge on the
 * band's edge passes, 1 Hz over is refused, though the receive frequency
 * shown would pass */
static void edges(void)
{
    static const int modes[] = { RADIO_USB, RADIO_LSB, RADIO_CW, RADIO_AM, RADIO_FM };
    /* 160 m: the US plan has voice at both ends of it (20 m's bottom is
       for CW and data: tx_guard_seg_why, #266) */
    const uint32_t top = MHZ(2.0), bottom = MHZ(1.8);

    fresh();
    tx_guard_set_enabled(1);
    txfreq_set_dtx(1);
    for (unsigned i = 0; i < sizeof modes / sizeof modes[0]; i++) {
        int m = modes[i];
        int32_t lo, hi;
        uint32_t shown, tx;

        CHECK_EQ(tx_guard_emission(m, 0, MHZ(1.9), &lo, &hi), 0);
        /* dTX up to the top: the receive frequency 5 kHz below the last
           good transmit frequency */
        shown = top - (uint32_t)hi - 5000;
        CHECK_EQ(tx_guard_may_key(TXG_SRC_MIC, shown, m, 0), TXG_OK);
        tx = tx_of(TXG_SRC_MIC, m, shown, 5000);
        CHECK_EQ(tx + (uint32_t)hi, top);
        CHECK_EQ(tx_guard_may_key(TXG_SRC_MIC, tx, m, 0), TXG_OK);
        tx = tx_of(TXG_SRC_MIC, m, shown, 5001);
        CHECK_EQ(tx_guard_may_key(TXG_SRC_MIC, tx, m, 0), TXG_OUT_OF_BAND);
        CHECK_EQ(tx_guard_freq(tx, m, 0), TXG_OUT_OF_BAND);
        /* and down to the bottom */
        shown = bottom + (uint32_t)-lo + 5000;
        tx = tx_of(TXG_SRC_MIC, m, shown, -5000);
        CHECK_EQ(tx - (uint32_t)-lo, bottom);
        CHECK_EQ(tx_guard_may_key(TXG_SRC_MIC, tx, m, 0), TXG_OK);
        tx = tx_of(TXG_SRC_MIC, m, shown, -5001);
        CHECK_EQ(tx_guard_may_key(TXG_SRC_MIC, tx, m, 0), TXG_OUT_OF_BAND);
    }
    txfreq_set_dtx(0);
    /* SPLIT inside the band, to the edge and 1 Hz past it */
    txfreq_set_split(1);
    {
        int32_t lo, hi;

        CHECK_EQ(tx_guard_emission(RADIO_FM, 0, MHZ(146.0), &lo, &hi), 0);
        CHECK_EQ(txfreq_set_split_hz(MHZ(148.0) - (uint32_t)hi), 0);
        CHECK_EQ(tx_guard_may_key(TXG_SRC_MIC, tx_of(TXG_SRC_MIC, RADIO_FM, MHZ(146.52), 0), RADIO_FM, 0), TXG_OK);
        CHECK_EQ(txfreq_set_split_hz(MHZ(148.0) - (uint32_t)hi + 1), 0);
        CHECK_EQ(tx_guard_may_key(TXG_SRC_MIC, tx_of(TXG_SRC_MIC, RADIO_FM, MHZ(146.52), 0), RADIO_FM, 0),
                 TXG_OUT_OF_BAND);
    }
    /* Transmit OFF still first, whatever the frequency */
    tx_guard_set_enabled(0);
    CHECK_EQ(tx_guard_may_key(TXG_SRC_MIC, MHZ(146.52), RADIO_FM, 0), TXG_TX_OFF);
}

/* the settings bytes: only 0x5A is ON; the split frequency's limits */
static void saved(void)
{
    static struct settings s;

    fresh();
    memset(&s, 0, sizeof s);            /* an older file, or a reset */
    txfreq_load(&s);
    CHECK_EQ(txfreq_dtx(), 0);
    CHECK_EQ(txfreq_split(), 0);
    CHECK_EQ(txfreq_split_hz(), 0u);
    for (int v = 0; v < 256; v++) {
        s.dtx_on = (uint8_t)v;
        s.split_on = (uint8_t)v;
        txfreq_load(&s);
        CHECK_EQ(txfreq_dtx(), v == TXF_SAVED_ON);
        CHECK_EQ(txfreq_split(), v == TXF_SAVED_ON);
    }
    s.split_hz = TXF_SPLIT_HZ_MAX + 1;
    txfreq_load(&s);
    CHECK_EQ(txfreq_split_hz(), 0u);
    s.split_hz = 0xFFFFFFFFu;
    txfreq_load(&s);
    CHECK_EQ(txfreq_split_hz(), 0u);
    /* round trip */
    fresh();
    txfreq_set_dtx(1);
    txfreq_set_split(1);
    CHECK_EQ(txfreq_set_split_hz(MHZ(21.3)), 0);
    memset(&s, 0, sizeof s);
    txfreq_store(&s);
    CHECK_EQ(s.dtx_on, TXF_SAVED_ON);
    CHECK_EQ(s.split_on, TXF_SAVED_ON);
    CHECK_EQ(s.split_hz, MHZ(21.3));
    CHECK_EQ(s.tx_enable | s.bcl_on, 0);        /* nothing else written */
    txfreq_init();
    txfreq_load(&s);
    CHECK_EQ(txfreq_dtx(), 1);
    CHECK_EQ(txfreq_split(), 1);
    CHECK_EQ(txfreq_split_hz(), MHZ(21.3));
    txfreq_set_dtx(0);
    txfreq_set_split(0);
    txfreq_store(&s);
    CHECK_EQ(s.dtx_on | s.split_on, 0);
    CHECK_EQ(tx_guard_enabled(), 0);    /* loading never turns transmit on */
}

/* an inverting satellite: heard in USB, sent to in LSB, across the bands only */
static void other_sideband(void)
{
    fresh();
    txfreq_set_xband(TXF_XB_ON);
    CHECK_EQ(txfreq_tx_mode(RADIO_USB, 435640000, 145965000), RADIO_USB);
    txfreq_set_split_mode(RADIO_LSB);
    CHECK_EQ(txfreq_tx_mode(RADIO_USB, 435640000, 145965000), RADIO_USB);       /* SPLIT off */
    txfreq_set_split(1);
    CHECK_EQ(txfreq_tx_mode(RADIO_USB, 435640000, 145965000), RADIO_LSB);
    CHECK_EQ(txfreq_tx_mode(RADIO_USB, 145900000, 145965000), RADIO_USB);       /* one band */
    CHECK_EQ(txfreq_tx_mode(RADIO_FM, 435640000, 145965000), RADIO_FM);
    CHECK_EQ(txfreq_tx_mode(RADIO_CW, 435640000, 145965000), RADIO_CW);
    txfreq_set_xband(TXF_XB_OFF);
    CHECK_EQ(txfreq_tx_mode(RADIO_USB, 435640000, 145965000), RADIO_USB);
    txfreq_set_xband(TXF_XB_ON);
    txfreq_set_split_mode(RADIO_FM);            /* a sideband or nothing */
    CHECK_EQ(txfreq_tx_mode(RADIO_USB, 435640000, 145965000), RADIO_USB);
    txfreq_set_split_mode(RADIO_LSB);
    txfreq_set_split(0);                        /* forgotten with SPLIT */
    txfreq_set_split(1);
    CHECK_EQ(txfreq_tx_mode(RADIO_USB, 435640000, 145965000), RADIO_USB);
}

int main(void)
{
    other_sideband();
    cross();
    off_is_simplex();
    dtx_math();
    sources();
    split();
    edges();
    saved();
    return check_done("test_txfreq");
}
