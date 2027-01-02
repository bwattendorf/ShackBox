/* The US plan's segments by emission (drivers/tx_guard.c tx_guard_seg_why,
 * issue #266): voice, pictures and data each only where 47 CFR 97.305(c)
 * allows them, told by who keys and never by the sideband. The rows below
 * are typed from the rule by hand, one for each of its rows (ecfr.gov, read
 * 2027-01-01), apart from tx_guard.c's table, so a wrong entry there fails
 * here.
 *
 * Built three ways (Makefile): this file with drivers/mod_in.c (SET >
 * Function > MOD Input); test_tx_seg_nomod.c without it, as most programs
 * that hold tx_guard.c are; test_tx_seg_7075.c with
 * TX_GUARD_40M_PHONE_7075 1. */
#define TX_GUARD_SEG_TEST 1             /* seg_asleep: the rule as it was before #266, to compare with */
#include <stdio.h>
#include "host.h"
#include "lib.h"
#include "../drivers/tx_guard.c"

#ifndef TX_SEG_NO_MOD_IN
/* what drivers/mod_in.c asks of the radio */
struct radio_state radio;
struct radio_tx_state radio_tx;
void (*volatile radio_net_ptt)(int edge);
int usb_civ_ready(void) { return 1; }
int usb_civ_dtr(void) { return 1; }
#endif

#define MHZ(x) ((uint32_t)((x) * 1000000.0 + 0.5))

/* a fresh start with Transmit ON, the PTT and the key at rest, a hand on
 * the radio (as tests/test_tx_guard.c), MOD Input at MIC */
static void fresh(void)
{
    tx_guard_init();
    tx_guard_set_enabled(1);
    tx_guard_set_max_power(100);
    tx_guard_ptt(0);
    for (int i = 0; i < TXG_KEY_OPEN_POLLS; i++)
        tx_guard_key(0);
    tx_guard_operator();
    tx_guard_clock(0);
#ifndef TX_SEG_NO_MOD_IN
    mod_in_load(0);
#endif
}

/* key_why's answer, looked at only; @old 1: with the segment rule asleep,
 * the rule as it was */
static int look(int src, uint32_t hz, int mode, int digital, int old)
{
    int state, why;

    seg_asleep = old;
    why = key_why(src, hz, mode, digital, 0, &state);
    seg_asleep = 0;
    return why;
}

/* ---- the rule, typed by hand: 97.305(c)'s rows for 160 m to 70 cm, kHz.
 * V: phone and image (named together in every one of these rows); D: RTTY
 * and data. 80 m and 75 m are "entire band" rows: 97.301 has 3.500-3.600
 * and 3.600-4.000 MHz. CW is allowed everywhere (97.305(a)). 6 m under
 * 50.1 and 2 m under 144.1 MHz are in no row: CW alone. */
#define V 1
#define D 2
static const struct { uint32_t lo, hi; int may; } law[] = {
    { 1800, 2000, V | D },                              /* 160 m: (c)(2)(iii), (iv) */
    { 3500, 3600, D },                                  /* 80 m: (c)(3)(i) */
    { 3600, 4000, V },                                  /* 75 m: (ii) */
    { 7000, 7100, D },                                  /* 40 m: (iv) */
#if TX_GUARD_40M_PHONE_7075
    { 7075, 7100, V },                                  /* (v): west of 130 W or south of 20 N only, (f)(11) */
#endif
    { 7100, 7125, D },                                  /* (vi) */
    { 7125, 7300, V },                                  /* (vii) */
    { 10100, 10150, D },                                /* 30 m: (viii) */
    { 14000, 14150, D },                                /* 20 m: (ix) */
    { 14150, 14350, V },                                /* (x) */
    { 18068, 18110, D },                                /* 17 m: (xi) */
    { 18110, 18168, V },                                /* (xii) */
    { 21000, 21200, D },                                /* 15 m: (xiii) */
    { 21200, 21450, V },                                /* (xiv) */
    { 24890, 24930, D },                                /* 12 m: (xv) */
    { 24930, 24990, V },                                /* (xvi) */
    { 28000, 28300, D },                                /* 10 m: (xvii) */
    { 28300, 28500, V },                                /* (xviii) */
    { 28500, 29000, V },                                /* (xix) */
    { 29000, 29700, V },                                /* (xx) */
    { 50100, 51000, V | D },                            /* 6 m: (c)(4)(i) */
    { 51000, 54000, V | D },                            /* (ii) */
    { 144100, 148000, V | D },                          /* 2 m: (iii) */
    { 420000, 450000, V | D },                          /* 70 cm: (c)(5)(i) */
};
#define N_LAW ((int)(sizeof law / sizeof law[0]))

/* 1: every Hz of @lo..@hi lies in a row of the rule that allows @kind (rows
 * that meet carry an emission across their common edge) */
static int covered(uint32_t lo, uint32_t hi, int kind)
{
    for (uint32_t at = lo;;) {
        uint32_t far = 0;

        for (int i = 0; i < N_LAW; i++)
            if (law[i].may & kind && law[i].lo * 1000 <= at && law[i].hi * 1000 >= at && law[i].hi * 1000 > far)
                far = law[i].hi * 1000;
        if (far >= hi)
            return 1;
        if (far <= at)
            return 0;
        at = far;
    }
}

/* what the rule says of a key-up that sends @kinds (V, D, or either one of
 * them: V | D) at @hz in @mode: TXG_OK or the refusal. @why: the refusal's
 * name for a kind that has no place there */
static int by_law(int kinds, int why, uint32_t hz, int mode, int digital)
{
    int32_t lo, hi;
    uint32_t elo, ehi;

    if (tx_guard_emission(mode, digital, hz, &lo, &hi))
        return TXG_OK;
    elo = hz - (uint32_t)-lo;
    ehi = hz + (uint32_t)hi;
    if ((kinds & V && covered(elo, ehi, V)) || (kinds & D && covered(elo, ehi, D)))
        return TXG_OK;
    if ((elo < 50100000 && ehi > 50000000) || (elo < 144100000 && ehi > 144000000))
        return TXG_SEG_CW;
    return why;
}

/* ---- where the tests look: every edge of the rule and of the band plan,
 * a keyed carrier's, SSB's, wide SSB's, AM's and FM's width each side of it
 * to the Hz; and a coarse walk over everything the radio tunes */
static uint32_t probe[4096];
static int n_probe;

static void put(uint32_t hz)
{
    if (n_probe < (int)(sizeof probe / sizeof probe[0]))
        probe[n_probe++] = hz;
}

static void probes(void)
{
    static const uint32_t off[] = { 0, 1, 999, 1000, 1001, 2999, 3000, 3001, 4999, 5000, 5001,
                                    5499, 5500, 5501, 7999, 8000, 8001 };
    static const uint32_t more[] = { 472000, 479000, 7075000, 50000000, 70000000, 70500000, 144000000, 430000000 };

    n_probe = 0;
    for (int i = 0; i < N_LAW + (int)(sizeof more / sizeof more[0]); i++)
        for (int e = 0; e < (i < N_LAW ? 2 : 1); e++) {
            uint32_t edge = i >= N_LAW ? more[i - N_LAW] : (e ? law[i].hi : law[i].lo) * 1000;

            for (unsigned k = 0; k < sizeof off / sizeof off[0]; k++) {
                put(edge - off[k]);
                put(edge + off[k]);
            }
        }
    for (uint32_t hz = 400000; hz < 30100000; hz += 97000)
        put(hz);
    for (uint32_t hz = 49900000; hz < 54200000; hz += 211000)
        put(hz);
    for (uint32_t hz = 143900000; hz < 148200000; hz += 173000)
        put(hz);
    for (uint32_t hz = 419000000; hz < 451000000; hz += 997000)
        put(hz);
    put(27000000);
    put(100000000);
    put(300000000);
    put(500000000);
    CHECK(n_probe > 1000 && n_probe < (int)(sizeof probe / sizeof probe[0]));
}

/* ---- the bug as it was found (#266): the microphone's PTT in USB at
 * 14.0589 and 7.074 MHz keyed. Refused now, with words that say why; FT8
 * on the same dial, also USB, is data and goes on as before */
static void the_bug(void)
{
    char t[64];

    fresh();
    CHECK_EQ(tx_guard_region(), TXG_REGION_US);
    CHECK_EQ(tx_guard_class(), TXG_CLASS_NONE);
    while (tx_guard_note(t, sizeof t))
        ;
    CHECK_EQ(tx_guard_may_key(TXG_SRC_MIC, 14058900, RADIO_USB, 0), TXG_SEG_VOICE);
    CHECK(tx_guard_note(t, sizeof t));
    CHECK_STR(t, "TX refused:\nvoice is not allowed here: CW or data only");
    CHECK_EQ(tx_guard_may_key(TXG_SRC_MIC, 7074000, RADIO_USB, 0), TXG_SEG_VOICE);
    CHECK_EQ(tx_guard_may_key(TXG_SRC_MIC, 7074000, RADIO_LSB, 0), TXG_SEG_VOICE);
    CHECK_EQ(tx_guard_may_key(TXG_SRC_BT, 14074000, RADIO_USB, 0), TXG_SEG_VOICE);
    /* the screen's TX mark says the same of the hand mic */
    CHECK_EQ(tx_guard_ptt_why(14058900, RADIO_USB, 0, 0), TXG_SEG_VOICE);
    CHECK_EQ(tx_guard_ptt_why(14200000, RADIO_USB, 0, 0), TXG_OK);
    /* counted as the microphone's refusals, for a page that asks */
    {
        int why = 0;

        CHECK_EQ(tx_guard_refusals(TXG_SRC_MIC, &why), 3);
        CHECK_EQ(why, TXG_SEG_VOICE);
    }
    /* voice where phone is: as before */
    CHECK_EQ(tx_guard_may_key(TXG_SRC_MIC, 14200000, RADIO_USB, 0), TXG_OK);
    CHECK_EQ(tx_guard_may_key(TXG_SRC_MIC, 7200000, RADIO_LSB, 0), TXG_OK);
    CHECK_EQ(tx_guard_may_key(TXG_SRC_MIC, 3900000, RADIO_AM, 0), TXG_OK);
    CHECK_EQ(tx_guard_may_key(TXG_SRC_MIC, 29600000, RADIO_FM, 0), TXG_OK);
    CHECK_EQ(tx_guard_may_key(TXG_SRC_MIC, 146520000, RADIO_FM, 0), TXG_OK);
    /* FT8 in USB on those dials: data, allowed; not in the phone segment */
    CHECK_EQ(tx_guard_may_key(TXG_SRC_FT8, 14074000, RADIO_USB, 1), TXG_OK);
    fresh();
    CHECK_EQ(tx_guard_may_key(TXG_SRC_FT8, 7074000, RADIO_USB, 1), TXG_OK);
    fresh();
    CHECK_EQ(tx_guard_may_key(TXG_SRC_FT8, 14200000, RADIO_USB, 1), TXG_SEG_DATA);
    CHECK(tx_guard_note(t, sizeof t));
    CHECK_STR(t, "TX refused:\ndata is not allowed here: CW or voice only");
    /* the key, anywhere in the band */
    CHECK_EQ(tx_guard_may_key(TXG_SRC_KEY, 14058900, RADIO_CW, 0), TXG_OK);
    CHECK_EQ(tx_guard_may_key(TXG_SRC_KEY, 14200000, RADIO_CW, 0), TXG_OK);
    CHECK_EQ(tx_guard_may_key(TXG_SRC_MIC, 14200000, RADIO_CW, 0), TXG_OK);
    /* the four refusals' words: short enough for the note, each its own */
    CHECK_STR(tx_guard_why_text(TXG_SEG_VOICE), "voice is not allowed here: CW or data only");
    CHECK_STR(tx_guard_why_text(TXG_SEG_IMAGE), "pictures are not allowed here: CW or data only");
    CHECK_STR(tx_guard_why_text(TXG_SEG_DATA), "data is not allowed here: CW or voice only");
    CHECK_STR(tx_guard_why_text(TXG_SEG_CW), "only CW is allowed here");
    for (int w = TXG_SEG_VOICE; w <= TXG_SEG_CW; w++)
        CHECK(strlen("TX refused:\n") + strlen(tx_guard_why_text(w)) < sizeof note.text);
    CHECK_EQ(TXG_SEG_CW + 1, TXG_BENCH_60M);    /* added at the end, 60 m's after them: no older number moved */
    CHECK_EQ(TXG_60M_WIDE + 1, TXG_WHY_N);
}

/* ---- every edge of the rule, by each emission's own width */
static void edges(void)
{
    /* data below, phone and image above */
    static const uint32_t split[] = { 3600000, 7125000, 14150000, 18110000, 21200000, 24930000, 28300000 };
    /* CW alone below, everything above */
    static const uint32_t cw_top[] = { 50100000, 144100000 };
    static const struct { int mode, digital, src; } voice[] = {
        { RADIO_USB, 0, TXG_SRC_MIC }, { RADIO_LSB, 0, TXG_SRC_MIC }, { RADIO_AM, 0, TXG_SRC_MIC },
        { RADIO_FM, 0, TXG_SRC_MIC }, { RADIO_DV, 0, TXG_SRC_MIC }, { RADIO_FDV, 0, TXG_SRC_BT },
        { RADIO_USB, 0, TXG_SRC_VMEM }, { RADIO_FM, 1, TXG_SRC_DTMF },
    }, data[] = {
        { RADIO_USB, 1, TXG_SRC_FT8 }, { RADIO_LSB, 1, TXG_SRC_RTTY }, { RADIO_USB, 0, TXG_SRC_PSK },
        { RADIO_FM, 1, TXG_SRC_BBS }, { RADIO_RTTY, 0, TXG_SRC_MIC },
    };
    int32_t lo, hi;

    fresh();
    for (unsigned i = 0; i < sizeof split / sizeof split[0]; i++) {
        uint32_t e = split[i];

        for (unsigned k = 0; k < sizeof voice / sizeof voice[0]; k++) {
            int s = voice[k].src, m = voice[k].mode, d = voice[k].digital;

            /* the lowest dial whose whole emission is above the edge, and 1 Hz under it */
            CHECK_EQ(tx_guard_emission(m, d, e, &lo, &hi), 0);
            CHECK_EQ(tx_guard_seg_why(s, e + (uint32_t)-lo, m, d), TXG_OK);
            CHECK_EQ(tx_guard_seg_why(s, e + (uint32_t)-lo - 1, m, d), TXG_SEG_VOICE);
            CHECK_EQ(tx_guard_seg_why(s, e - (uint32_t)hi, m, d), TXG_SEG_VOICE);     /* all of it below */
        }
        for (unsigned k = 0; k < sizeof data / sizeof data[0]; k++) {
            int s = data[k].src, m = data[k].mode, d = data[k].digital;

            /* the highest dial whose whole emission is below the edge, and 1 Hz over it */
            CHECK_EQ(tx_guard_emission(m, d, e, &lo, &hi), 0);
            CHECK_EQ(tx_guard_seg_why(s, e - (uint32_t)hi, m, d), TXG_OK);
            CHECK_EQ(tx_guard_seg_why(s, e - (uint32_t)hi + 1, m, d), TXG_SEG_DATA);
            CHECK_EQ(tx_guard_seg_why(s, e + (uint32_t)-lo, m, d), TXG_SEG_DATA);     /* all of it above */
        }
        /* a picture: as voice, in its own words */
        CHECK_EQ(tx_guard_emission(RADIO_USB, 1, e, &lo, &hi), 0);
        CHECK_EQ(tx_guard_seg_why(TXG_SRC_SSTV, e + (uint32_t)-lo, RADIO_USB, 1), TXG_OK);
        CHECK_EQ(tx_guard_seg_why(TXG_SRC_SSTV, e + (uint32_t)-lo - 1, RADIO_USB, 1), TXG_SEG_IMAGE);
        /* Hell, data or image: each side of the edge, not across it */
        CHECK_EQ(tx_guard_seg_why(TXG_SRC_HELL, e + (uint32_t)-lo, RADIO_USB, 1), TXG_OK);
        CHECK_EQ(tx_guard_seg_why(TXG_SRC_HELL, e - (uint32_t)hi, RADIO_USB, 1), TXG_OK);
        CHECK_EQ(tx_guard_seg_why(TXG_SRC_HELL, e - (uint32_t)hi + 1, RADIO_USB, 1), TXG_SEG_DATA);
        /* CW on the edge and each side; what is not known, too */
        for (int o = -1500; o <= 1500; o += 500) {
            CHECK_EQ(tx_guard_seg_why(TXG_SRC_KEY, e + o, RADIO_CW, 0), TXG_OK);
            CHECK_EQ(tx_guard_seg_why(TXG_SRC_CW, e + o, RADIO_CWR, 0), TXG_OK);
            CHECK_EQ(tx_guard_seg_why(TXG_SRC_USBAUDIO, e + o, RADIO_USB, 0), TXG_OK);
        }
        /* the shipped widths, written out: SSB 3 kHz, on HF both sides of
           the dial until the sideband is checked (tx_guard.h); AM 5, FM 8 */
        if (!TX_GUARD_HF_SIDEBAND_CHECKED) {
            CHECK_EQ(tx_guard_seg_why(TXG_SRC_MIC, e + 3000, RADIO_USB, 0), TXG_OK);
            CHECK_EQ(tx_guard_seg_why(TXG_SRC_MIC, e + 2999, RADIO_USB, 0), TXG_SEG_VOICE);
            CHECK_EQ(tx_guard_seg_why(TXG_SRC_MIC, e + 3000, RADIO_LSB, 0), TXG_OK);
            CHECK_EQ(tx_guard_seg_why(TXG_SRC_MIC, e + 2999, RADIO_LSB, 0), TXG_SEG_VOICE);
            CHECK_EQ(tx_guard_seg_why(TXG_SRC_FT8, e - 3000, RADIO_USB, 1), TXG_OK);
            CHECK_EQ(tx_guard_seg_why(TXG_SRC_FT8, e - 2999, RADIO_USB, 1), TXG_SEG_DATA);
        }
        CHECK_EQ(tx_guard_seg_why(TXG_SRC_MIC, e + 5000, RADIO_AM, 0), TXG_OK);
        CHECK_EQ(tx_guard_seg_why(TXG_SRC_MIC, e + 4999, RADIO_AM, 0), TXG_SEG_VOICE);
        CHECK_EQ(tx_guard_seg_why(TXG_SRC_MIC, e + 8000, RADIO_FM, 0), TXG_OK);
        CHECK_EQ(tx_guard_seg_why(TXG_SRC_MIC, e + 7999, RADIO_FM, 0), TXG_SEG_VOICE);
        CHECK_EQ(tx_guard_seg_why(TXG_SRC_MIC, e - 1000, RADIO_RTTY, 0), TXG_OK);
        CHECK_EQ(tx_guard_seg_why(TXG_SRC_MIC, e - 999, RADIO_RTTY, 0), TXG_SEG_DATA);
    }
    /* A D-STAR picture, and the voice that the PTT adds while it goes out
       (radio.c, "voice with the picture": asked nowhere else): phone and
       image, so where the microphone's D-STAR voice may go and nowhere
       else. It was let into the data segments too: found by the review
       of #266 */
    {
        static const uint32_t data_only[] = { 3550000u, 7050000u, 10120000u, 14100000u,
                                              18100000u, 21100000u, 24900000u, 28200000u };
        static const uint32_t phone[] = { 3900000u, 7200000u, 14250000u, 28400000u,
                                          29250000u, 51000000u, 145670000u, 446000000u };

        for (unsigned i = 0; i < sizeof data_only / sizeof data_only[0]; i++) {
            CHECK_EQ(tx_guard_seg_why(TXG_SRC_DVPIC, data_only[i], RADIO_DV, 0), TXG_SEG_IMAGE);
            CHECK_EQ(tx_guard_seg_why(TXG_SRC_MIC, data_only[i], RADIO_DV, 0), TXG_SEG_VOICE);
        }
        for (unsigned i = 0; i < sizeof phone / sizeof phone[0]; i++) {
            CHECK_EQ(tx_guard_seg_why(TXG_SRC_DVPIC, phone[i], RADIO_DV, 0), TXG_OK);
            CHECK_EQ(tx_guard_seg_why(TXG_SRC_MIC, phone[i], RADIO_DV, 0), TXG_OK);
        }
    }
    /* 6 m and 2 m: CW alone under 50.1 and 144.1 MHz. V/UHF: USB above the
       dial, LSB below it */
    for (unsigned i = 0; i < sizeof cw_top / sizeof cw_top[0]; i++) {
        uint32_t e = cw_top[i];

        CHECK_EQ(tx_guard_seg_why(TXG_SRC_MIC, e, RADIO_USB, 0), TXG_OK);
        CHECK_EQ(tx_guard_seg_why(TXG_SRC_MIC, e - 1, RADIO_USB, 0), TXG_SEG_CW);
        CHECK_EQ(tx_guard_seg_why(TXG_SRC_MIC, e + 3000, RADIO_LSB, 0), TXG_OK);
        CHECK_EQ(tx_guard_seg_why(TXG_SRC_MIC, e + 2999, RADIO_LSB, 0), TXG_SEG_CW);
        CHECK_EQ(tx_guard_seg_why(TXG_SRC_MIC, e + 8000, RADIO_FM, 0), TXG_OK);
        CHECK_EQ(tx_guard_seg_why(TXG_SRC_MIC, e + 7999, RADIO_FM, 0), TXG_SEG_CW);
        CHECK_EQ(tx_guard_seg_why(TXG_SRC_MIC, e + 8000, RADIO_DMR, 0), TXG_OK);
        CHECK_EQ(tx_guard_seg_why(TXG_SRC_MIC, e + 7999, RADIO_DMR, 0), TXG_SEG_CW);
        CHECK_EQ(tx_guard_seg_why(TXG_SRC_FT8, e, RADIO_USB, 1), TXG_OK);
        CHECK_EQ(tx_guard_seg_why(TXG_SRC_FT8, e - 1, RADIO_USB, 1), TXG_SEG_CW);
        CHECK_EQ(tx_guard_seg_why(TXG_SRC_BBS, e + 8000, RADIO_FM, 1), TXG_OK);
        CHECK_EQ(tx_guard_seg_why(TXG_SRC_BBS, e + 7999, RADIO_FM, 1), TXG_SEG_CW);
        CHECK_EQ(tx_guard_seg_why(TXG_SRC_SSTV, e - 50000, RADIO_USB, 1), TXG_SEG_CW);
        CHECK_EQ(tx_guard_seg_why(TXG_SRC_HELL, e - 50000, RADIO_USB, 1), TXG_SEG_CW);
        CHECK_EQ(tx_guard_seg_why(TXG_SRC_DVPIC, e - 50000, RADIO_DV, 0), TXG_SEG_CW);
        CHECK_EQ(tx_guard_seg_why(TXG_SRC_DVPIC, e + 8000, RADIO_DV, 0), TXG_OK);
        for (uint32_t hz = e - 99000; hz <= e + 1000; hz += 1000) {
            CHECK_EQ(tx_guard_may_key(TXG_SRC_KEY, hz, RADIO_CW, 0), TXG_OK);
            CHECK_EQ(tx_guard_seg_why(TXG_SRC_USBAUDIO, hz, RADIO_USB, 0), TXG_OK);
        }
        CHECK_EQ(tx_guard_may_key(TXG_SRC_MIC, e - 50000, RADIO_USB, 0), TXG_SEG_CW);
        CHECK_EQ(tx_guard_may_key(TXG_SRC_MIC, e + 100000, RADIO_USB, 0), TXG_OK);
    }
    /* the whole of these for everything: 160 m, 6 m from 50.1, 2 m from
       144.1, 70 cm; 30 m has no phone at all */
    for (uint32_t hz = 1803000; hz <= 1997000; hz += 1000) {
        CHECK_EQ(tx_guard_may_key(TXG_SRC_MIC, hz, RADIO_LSB, 0), TXG_OK);
        CHECK_EQ(tx_guard_seg_why(TXG_SRC_FT8, hz, RADIO_USB, 1), TXG_OK);
        CHECK_EQ(tx_guard_seg_why(TXG_SRC_SSTV, hz, RADIO_USB, 1), TXG_OK);
    }
    for (uint32_t hz = 430010000; hz <= 449990000; hz += 10000) {
        CHECK_EQ(tx_guard_may_key(TXG_SRC_MIC, hz, RADIO_FM, 0), TXG_OK);
        CHECK_EQ(tx_guard_seg_why(TXG_SRC_BBS, hz, RADIO_FM, 1), TXG_OK);
    }
    for (uint32_t hz = 10103000; hz <= 10147000; hz += 500) {
        CHECK_EQ(tx_guard_may_key(TXG_SRC_MIC, hz, RADIO_USB, 0), TXG_SEG_VOICE);
        CHECK_EQ(tx_guard_seg_why(TXG_SRC_SSTV, hz, RADIO_USB, 1), TXG_SEG_IMAGE);
        CHECK_EQ(tx_guard_seg_why(TXG_SRC_FT8, hz, RADIO_USB, 1), TXG_OK);
    }
    /* 40 m, 7.075-7.100 MHz: phone and image only for the stations 97.307(f)(11)
       names; the radio cannot know, so only a build that says so allows them */
    for (uint32_t hz = 7078000; hz <= 7097000; hz += 500) {
        CHECK_EQ(tx_guard_seg_why(TXG_SRC_MIC, hz, RADIO_LSB, 0), TX_GUARD_40M_PHONE_7075 ? TXG_OK : TXG_SEG_VOICE);
        CHECK_EQ(tx_guard_seg_why(TXG_SRC_SSTV, hz, RADIO_USB, 1), TX_GUARD_40M_PHONE_7075 ? TXG_OK : TXG_SEG_IMAGE);
        CHECK_EQ(tx_guard_seg_why(TXG_SRC_FT8, hz, RADIO_USB, 1), TXG_OK);
    }
    CHECK_EQ(tx_guard_seg_why(TXG_SRC_MIC, 7077999, RADIO_LSB, 0), TXG_SEG_VOICE);
    CHECK_EQ(tx_guard_seg_why(TXG_SRC_MIC, 7097001, RADIO_LSB, 0), TXG_SEG_VOICE);
    CHECK_EQ(tx_guard_seg_why(TXG_SRC_MIC, 7110000, RADIO_LSB, 0), TXG_SEG_VOICE);
    /* outside the band: the band plan's own answer first, as before */
    CHECK_EQ(tx_guard_may_key(TXG_SRC_MIC, 14350000, RADIO_USB, 0), TXG_OUT_OF_BAND);
    CHECK_EQ(tx_guard_may_key(TXG_SRC_MIC, 13999000, RADIO_USB, 0), TXG_OUT_OF_BAND);
    CHECK_EQ(tx_guard_may_key(TXG_SRC_FT8, 14349000, RADIO_USB, 1), TXG_OUT_OF_BAND);
}

/* ---- the whole rule against tx_guard.c's table: each kind at every place
 * the probes look, and to the Hz around every edge */
static void table_is_the_rule(void)
{
    static const struct { int src, mode, digital, kinds, why; } kind[] = {
        { TXG_SRC_MIC, RADIO_USB, 0, V, TXG_SEG_VOICE }, { TXG_SRC_MIC, RADIO_LSB, 0, V, TXG_SEG_VOICE },
        { TXG_SRC_MIC, RADIO_AM, 0, V, TXG_SEG_VOICE }, { TXG_SRC_BT, RADIO_FM, 0, V, TXG_SEG_VOICE },
        { TXG_SRC_VOX, RADIO_USB, 0, V, TXG_SEG_VOICE }, { TXG_SRC_MIC, RADIO_DV, 0, V, TXG_SEG_VOICE },
        { TXG_SRC_MIC, RADIO_FDV, 0, V, TXG_SEG_VOICE }, { TXG_SRC_WEB, RADIO_USB, 0, V, TXG_SEG_VOICE },
        { TXG_SRC_VMEM, RADIO_LSB, 0, V, TXG_SEG_VOICE }, { TXG_SRC_HOTSPOT, RADIO_DMR, 0, V, TXG_SEG_VOICE },
        { TXG_SRC_DVMEM, RADIO_DV, 0, V, TXG_SEG_VOICE }, { TXG_SRC_DTMF, RADIO_FM, 1, V, TXG_SEG_VOICE },
        { TXG_SRC_SSTV, RADIO_USB, 1, V, TXG_SEG_IMAGE },
        { TXG_SRC_FT8, RADIO_USB, 1, D, TXG_SEG_DATA }, { TXG_SRC_WSPR, RADIO_USB, 1, D, TXG_SEG_DATA },
        { TXG_SRC_PSK, RADIO_USB, 0, D, TXG_SEG_DATA }, { TXG_SRC_RTTY, RADIO_LSB, 1, D, TXG_SEG_DATA },
        { TXG_SRC_BBS, RADIO_FM, 1, D, TXG_SEG_DATA }, { TXG_SRC_MIC, RADIO_RTTY, 0, D, TXG_SEG_DATA },
        { TXG_SRC_ARDOP, RADIO_USB, 0, D, TXG_SEG_DATA }, { TXG_SRC_JS8, RADIO_USB, 1, D, TXG_SEG_DATA },
        { TXG_SRC_JT9, RADIO_USB, 1, D, TXG_SEG_DATA },
        { TXG_SRC_HELL, RADIO_USB, 1, V | D, TXG_SEG_DATA }, { TXG_SRC_FELD, RADIO_LSB, 0, V | D, TXG_SEG_DATA },
    };
    int in_band = 0, refused = 0;

    fresh();
    for (unsigned k = 0; k < sizeof kind / sizeof kind[0]; k++) {
        int s = kind[k].src, m = kind[k].mode, d = kind[k].digital;

        for (int i = 0; i < n_probe; i++) {
            int plan = tx_guard_freq(probe[i], m, d), want = by_law(kind[k].kinds, kind[k].why, probe[i], m, d);
            int was = look(s, probe[i], m, d, 1);

            if (plan != TXG_OK) {       /* the band plan's to refuse: its answer stays */
                CHECK_EQ(look(s, probe[i], m, d, 0), was);
                continue;
            }
            in_band++;
            refused += want != TXG_OK;
            CHECK_EQ(tx_guard_seg_why(s, probe[i], m, d), want);
            /* the key-up: an older refusal first (FreeDV's lock in the tests' build), else the rule's */
            CHECK_EQ(look(s, probe[i], m, d, 0), was != TXG_OK ? was : want);
        }
    }
    CHECK(in_band > 5000 && refused > 1000 && refused < in_band);
    /* to the Hz, 9 kHz each side of every edge of the rule */
    for (int i = 0; i < N_LAW; i++)
        for (int e = 0; e < 2; e++) {
            uint32_t edge = (e ? law[i].hi : law[i].lo) * 1000;

            for (uint32_t hz = edge - 9000; hz <= edge + 9000; hz++) {
                if (tx_guard_freq(hz, RADIO_USB, 0) != TXG_OK)
                    continue;
                CHECK_EQ(tx_guard_seg_why(TXG_SRC_MIC, hz, RADIO_USB, 0), by_law(V, TXG_SEG_VOICE, hz, RADIO_USB, 0));
                CHECK_EQ(tx_guard_seg_why(TXG_SRC_FT8, hz, RADIO_USB, 1), by_law(D, TXG_SEG_DATA, hz, RADIO_USB, 1));
                CHECK_EQ(tx_guard_seg_why(TXG_SRC_SSTV, hz, RADIO_USB, 1), by_law(V, TXG_SEG_IMAGE, hz, RADIO_USB, 1));
            }
        }
    /* the table itself: rising, and every band of the US plan covered end
       to end (a band with a hole would be judged only in part) */
    for (unsigned i = 0; i < sizeof us_segs / sizeof us_segs[0]; i++)
        CHECK(us_segs[i].lo < us_segs[i].hi && (!i || us_segs[i].lo >= us_segs[i - 1].lo));
    for (int b = 0; b < tx_guard_n_bands; b++) {
        uint32_t at = tx_guard_bands[b].lo;

        for (unsigned i = 0; i < sizeof us_segs / sizeof us_segs[0]; i++)
            if (us_segs[i].lo <= at && us_segs[i].hi > at)
                at = us_segs[i].hi;
        CHECK(at >= tx_guard_bands[b].hi);
    }
}

/* ---- what each source sends: typed by hand, one line a source */
enum { S_NONE, S_CW, S_VOICE, S_IMAGE, S_DATA, S_DATA_OR_IMAGE, S_VOICE_WITH_IMAGE, S_UNKNOWN };

static void sources(void)
{
    static const uint8_t what[TXG_SRC_N] = {
        [TXG_SRC_MIC] = S_VOICE, [TXG_SRC_BT] = S_VOICE, [TXG_SRC_VOX] = S_VOICE, [TXG_SRC_WEB] = S_VOICE,
        [TXG_SRC_VMEM] = S_VOICE, [TXG_SRC_DTMF] = S_VOICE, [TXG_SRC_DVMEM] = S_VOICE, [TXG_SRC_DVREPLY] = S_VOICE,
        [TXG_SRC_HOTSPOT] = S_VOICE,
        [TXG_SRC_SSTV] = S_IMAGE,
        [TXG_SRC_FT8] = S_DATA, [TXG_SRC_FT4] = S_DATA, [TXG_SRC_JT65] = S_DATA, [TXG_SRC_WSPR] = S_DATA,
        [TXG_SRC_JT9] = S_DATA,
        [TXG_SRC_JS8] = S_DATA, [TXG_SRC_RTTY] = S_DATA, [TXG_SRC_PSK] = S_DATA, [TXG_SRC_OLIVIA] = S_DATA,
        [TXG_SRC_ARDOP] = S_DATA, [TXG_SRC_XARA] = S_DATA, [TXG_SRC_BEACON] = S_DATA, [TXG_SRC_TBEACON] = S_DATA,
        [TXG_SRC_DIGI] = S_DATA, [TXG_SRC_BBS] = S_DATA,
        [TXG_SRC_HELL] = S_DATA_OR_IMAGE, [TXG_SRC_FELD] = S_DATA_OR_IMAGE,
        [TXG_SRC_DVPIC] = S_VOICE_WITH_IMAGE,   /* a D-STAR picture, and the voice the PTT adds to it */
        [TXG_SRC_KEY] = S_CW, [TXG_SRC_CW] = S_CW, [TXG_SRC_SWEEP] = S_CW, [TXG_SRC_SWEEP_ID] = S_CW,
        [TXG_SRC_TUNE] = S_CW,
        [TXG_SRC_ASKED] = S_UNKNOWN, [TXG_SRC_AUTO] = S_UNKNOWN, [TXG_SRC_USBAUDIO] = S_UNKNOWN,
    };
    /* in 20 m's data segment, in its phone segment, and under 50.1 MHz */
    static const uint32_t at[3] = { 14100000, 14250000, 50050000 };
    static const int want[][3] = {
        [S_CW] = { TXG_OK, TXG_OK, TXG_OK },
        [S_VOICE] = { TXG_SEG_VOICE, TXG_OK, TXG_SEG_CW },
        [S_IMAGE] = { TXG_SEG_IMAGE, TXG_OK, TXG_SEG_CW },
        [S_DATA] = { TXG_OK, TXG_SEG_DATA, TXG_SEG_CW },
        [S_DATA_OR_IMAGE] = { TXG_OK, TXG_OK, TXG_SEG_CW },
        [S_VOICE_WITH_IMAGE] = { TXG_SEG_IMAGE, TXG_OK, TXG_SEG_CW },
        [S_UNKNOWN] = { TXG_OK, TXG_OK, TXG_OK },
    };

    for (int s = 0; s < TXG_SRC_N; s++) {
        CHECK(what[s] != S_NONE);       /* a new source: say here what it sends */
        CHECK(src_sends[s] != 0);       /* ... and in tx_guard.c */
        for (int p = 0; p < 3; p++) {
            /* the real key-up, each from a fresh start (an automatic source's
               own limits start over); the sweep's and the tuner's inside theirs */
            fresh();
            if (s == TXG_SRC_SWEEP || s == TXG_SRC_SWEEP_ID)
                CHECK_EQ(tx_guard_sweep_begin(), TXG_OK);
            if (s == TXG_SRC_TUNE)
                CHECK_EQ(tx_guard_tune_begin(20), TXG_OK);
            CHECK_EQ(tx_guard_may_key(s, at[p], RADIO_USB, 0), want[what[s]][p]);
            /* in CW whoever keys sends CW; in RTTY, RTTY's mark */
            CHECK_EQ(tx_guard_seg_why(s, at[p], RADIO_CW, 0), TXG_OK);
            CHECK_EQ(tx_guard_seg_why(s, at[p], RADIO_CWR, 1), TXG_OK);
            CHECK_EQ(tx_guard_seg_why(s, at[p], RADIO_RTTY, 0), want[S_DATA][p]);
        }
    }
    /* a source with no number: not known, not judged */
    fresh();
    for (int p = 0; p < 3; p++) {
        CHECK_EQ(tx_guard_seg_why(-1, at[p], RADIO_USB, 0), TXG_OK);
        CHECK_EQ(tx_guard_seg_why(TXG_SRC_N, at[p], RADIO_USB, 0), TXG_OK);
        CHECK_EQ(tx_guard_seg_why(200, at[p], RADIO_AM, 0), TXG_OK);
    }
    /* a PTT while the digital modes' modulator has the transmitter: what
       goes out is not its sound; DTMF is tones of its own */
    CHECK_EQ(tx_guard_seg_why(TXG_SRC_MIC, 14100000, RADIO_USB, 1), TXG_OK);
    CHECK_EQ(tx_guard_seg_why(TXG_SRC_BT, 14100000, RADIO_USB, 1), TXG_OK);
    CHECK_EQ(tx_guard_seg_why(TXG_SRC_WEB, 14100000, RADIO_USB, 1), TXG_OK);
    CHECK_EQ(tx_guard_seg_why(TXG_SRC_DTMF, 28200000, RADIO_FM, 1), TXG_SEG_VOICE);
    CHECK_EQ(tx_guard_seg_why(TXG_SRC_VMEM, 14100000, RADIO_USB, 1), TXG_SEG_VOICE);
}

/* ---- SET > Function > MOD Input (drivers/mod_in.h): at USB the hand
 * microphone's PTT sends the PC's sound in SSB, AM and FM, speech or a data
 * program: not judged. Everything else as before */
static void mod_input(void)
{
    fresh();
#ifdef TX_SEG_NO_MOD_IN
    CHECK(mod_in_ptt_src == 0);         /* no such setting in this program: the microphone */
    CHECK_EQ(tx_guard_may_key(TXG_SRC_MIC, 14074000, RADIO_USB, 0), TXG_SEG_VOICE);
#else
    CHECK(mod_in_ptt_src != 0);
    CHECK_EQ(tx_guard_may_key(TXG_SRC_MIC, 14074000, RADIO_USB, 0), TXG_SEG_VOICE);
    mod_in_set(1);
    CHECK(mod_in_usb() && !mod_in_locked());
    CHECK_EQ(tx_guard_may_key(TXG_SRC_MIC, 14074000, RADIO_USB, 0), TXG_OK);
    CHECK_EQ(tx_guard_may_key(TXG_SRC_MIC, 7074000, RADIO_LSB, 0), TXG_OK);
    CHECK_EQ(tx_guard_may_key(TXG_SRC_MIC, 14074000, RADIO_AM, 0), TXG_OK);
    CHECK_EQ(tx_guard_may_key(TXG_SRC_MIC, 28200000, RADIO_FM, 0), TXG_OK);
    CHECK_EQ(tx_guard_may_key(TXG_SRC_MIC, 14200000, RADIO_USB, 0), TXG_OK);
    CHECK_EQ(tx_guard_may_key(TXG_SRC_MIC, 50050000, RADIO_USB, 0), TXG_OK);
    CHECK_EQ(tx_guard_ptt_why(14074000, RADIO_USB, 0, 0), TXG_OK);      /* the TX mark too */
    /* still inside the band, and the class */
    CHECK_EQ(tx_guard_may_key(TXG_SRC_MIC, 14350000, RADIO_USB, 0), TXG_OUT_OF_BAND);
    tx_guard_set_class(TXG_CLASS_GENERAL);
    CHECK_EQ(tx_guard_may_key(TXG_SRC_MIC, 14200000, RADIO_USB, 0), TXG_CLASS);
    CHECK_EQ(tx_guard_may_key(TXG_SRC_MIC, 14074000, RADIO_USB, 0), TXG_OK);
    tx_guard_set_class(TXG_CLASS_NONE);
    /* the headset's PTT sends the headset, VOX and the digital voice modes
       the microphone, whatever is set (mod_in.h) */
    CHECK_EQ(tx_guard_may_key(TXG_SRC_BT, 14074000, RADIO_USB, 0), TXG_SEG_VOICE);
    CHECK_EQ(tx_guard_may_key(TXG_SRC_VOX, 14074000, RADIO_USB, 0), TXG_SEG_VOICE);
    CHECK_EQ(tx_guard_seg_why(TXG_SRC_MIC, 28200000, RADIO_DV, 0), TXG_SEG_VOICE);
    CHECK_EQ(tx_guard_seg_why(TXG_SRC_MIC, 28200000, RADIO_DMR, 0), TXG_SEG_VOICE);
    CHECK_EQ(tx_guard_seg_why(TXG_SRC_MIC, 14074000, RADIO_FDV, 0), TXG_SEG_VOICE);
    /* USB chosen but locked: the PTT sends the microphone */
    mod_in_unlock(0);
    CHECK_EQ(tx_guard_may_key(TXG_SRC_MIC, 14074000, RADIO_USB, 0), TXG_SEG_VOICE);
    mod_in_unlock(1);
    CHECK_EQ(tx_guard_may_key(TXG_SRC_MIC, 14074000, RADIO_USB, 0), TXG_OK);
    /* back at MIC: voice again */
    mod_in_set(0);
    CHECK_EQ(tx_guard_may_key(TXG_SRC_MIC, 14074000, RADIO_USB, 0), TXG_SEG_VOICE);
    CHECK_EQ(tx_guard_ptt_why(14074000, RADIO_USB, 0, 0), TXG_SEG_VOICE);
#endif
    /* PC TX, by its key or by CAT, and the console's "tx on": not judged */
    fresh();
    CHECK_EQ(tx_guard_seg_why(TXG_SRC_USBAUDIO, 14074000, RADIO_USB, 0), TXG_OK);
    CHECK_EQ(tx_guard_seg_why(TXG_SRC_USBAUDIO, 14200000, RADIO_USB, 0), TXG_OK);
    CHECK_EQ(tx_guard_may_key(TXG_SRC_ASKED, 14074000, RADIO_USB, 0), TXG_OK);
    CHECK_EQ(tx_guard_may_key(TXG_SRC_ASKED, 14200000, RADIO_USB, 0), TXG_OK);
}

/* ---- by licence class: 97.301(b)-(e) for Region 2 with 97.305(c), typed
 * by hand a class at a time (kHz): where its voice may go, and its data */
static void classes(void)
{
    static const uint32_t phone[TXG_CLASS_N][12][2] = {
        [TXG_CLASS_NONE] = { { 1800, 2000 }, { 3600, 4000 }, { 7125, 7300 }, { 14150, 14350 }, { 18110, 18168 },
                             { 21200, 21450 }, { 24930, 24990 }, { 28300, 29700 }, { 50100, 54000 },
#if TX_GUARD_40M_PHONE_7075
                             { 7075, 7100 },
#endif
        },
        [TXG_CLASS_TECH] = { { 28300, 28500 }, { 50100, 54000 } },
        [TXG_CLASS_GENERAL] = { { 1800, 2000 }, { 3800, 4000 }, { 7175, 7300 }, { 14225, 14350 }, { 18110, 18168 },
                                { 21275, 21450 }, { 24930, 24990 }, { 28300, 29700 }, { 50100, 54000 },
#if TX_GUARD_40M_PHONE_7075
                                { 7075, 7100 },
#endif
        },
        [TXG_CLASS_ADVANCED] = { { 1800, 2000 }, { 3700, 4000 }, { 7125, 7300 }, { 14175, 14350 }, { 18110, 18168 },
                                 { 21225, 21450 }, { 24930, 24990 }, { 28300, 29700 }, { 50100, 54000 },
#if TX_GUARD_40M_PHONE_7075
                                 { 7075, 7100 },
#endif
        },
        [TXG_CLASS_EXTRA] = { { 1800, 2000 }, { 3600, 4000 }, { 7125, 7300 }, { 14150, 14350 }, { 18110, 18168 },
                              { 21200, 21450 }, { 24930, 24990 }, { 28300, 29700 }, { 50100, 54000 },
#if TX_GUARD_40M_PHONE_7075
                              { 7075, 7100 },
#endif
        },
    }, data[TXG_CLASS_N][12][2] = {
        [TXG_CLASS_NONE] = { { 1800, 2000 }, { 3500, 3600 }, { 7000, 7125 }, { 10100, 10150 }, { 14000, 14150 },
                             { 18068, 18110 }, { 21000, 21200 }, { 24890, 24930 }, { 28000, 28300 }, { 50100, 54000 } },
        [TXG_CLASS_TECH] = { { 28000, 28300 }, { 50100, 54000 } },
        [TXG_CLASS_GENERAL] = { { 1800, 2000 }, { 3525, 3600 }, { 7025, 7125 }, { 10100, 10150 }, { 14025, 14150 },
                                { 18068, 18110 }, { 21025, 21200 }, { 24890, 24930 }, { 28000, 28300 },
                                { 50100, 54000 } },
        [TXG_CLASS_ADVANCED] = { { 1800, 2000 }, { 3525, 3600 }, { 7025, 7125 }, { 10100, 10150 }, { 14025, 14150 },
                                 { 18068, 18110 }, { 21025, 21200 }, { 24890, 24930 }, { 28000, 28300 },
                                 { 50100, 54000 } },
        [TXG_CLASS_EXTRA] = { { 1800, 2000 }, { 3500, 3600 }, { 7000, 7125 }, { 10100, 10150 }, { 14000, 14150 },
                              { 18068, 18110 }, { 21000, 21200 }, { 24890, 24930 }, { 28000, 28300 }, { 50100, 54000 } },
    };
    int32_t lo, hi;

    fresh();
    for (int c = 0; c < TXG_CLASS_N; c++) {
        int n_voice = 0, n_data = 0;

        tx_guard_set_class(c);
        for (uint32_t hz = 1790000; hz < 54100000; hz += hz < 30000000 ? 500 : 5000) {
            int v = 0, d = 0;

            CHECK_EQ(tx_guard_emission(RADIO_USB, 0, hz, &lo, &hi), 0);
            for (int i = 0; i < 12; i++) {
                v |= phone[c][i][1] && hz - (uint32_t)-lo >= phone[c][i][0] * 1000
                     && hz + (uint32_t)hi <= phone[c][i][1] * 1000;
                d |= data[c][i][1] && hz - (uint32_t)-lo >= data[c][i][0] * 1000
                     && hz + (uint32_t)hi <= data[c][i][1] * 1000;
            }
            n_voice += v;
            n_data += d;
            CHECK_EQ(look(TXG_SRC_MIC, hz, RADIO_USB, 0, 0) == TXG_OK, v);
            CHECK_EQ(look(TXG_SRC_FT8, hz, RADIO_USB, 1, 0) == TXG_OK, d);
            /* CW: the class's own segments, whatever the rule says of voice */
            CHECK_EQ(look(TXG_SRC_KEY, hz, RADIO_CW, 0, 0), look(TXG_SRC_KEY, hz, RADIO_CW, 0, 1));
        }
        CHECK(n_voice > 100 && n_data > 100);
    }
    /* which refusal: the class's first, then the segment's */
    tx_guard_set_class(TXG_CLASS_GENERAL);
    CHECK_EQ(tx_guard_may_key(TXG_SRC_MIC, 14200000, RADIO_USB, 0), TXG_CLASS);
    CHECK_EQ(tx_guard_may_key(TXG_SRC_MIC, 14100000, RADIO_USB, 0), TXG_SEG_VOICE);
    CHECK_EQ(tx_guard_may_key(TXG_SRC_MIC, 14250000, RADIO_USB, 0), TXG_OK);
    CHECK_EQ(tx_guard_may_key(TXG_SRC_MIC, 7150000, RADIO_LSB, 0), TXG_CLASS);
    CHECK_EQ(tx_guard_may_key(TXG_SRC_MIC, 7100000, RADIO_LSB, 0), TXG_SEG_VOICE);
    CHECK_EQ(tx_guard_may_key(TXG_SRC_MIC, 7200000, RADIO_LSB, 0), TXG_OK);
    tx_guard_set_class(TXG_CLASS_TECH);
    CHECK_EQ(tx_guard_may_key(TXG_SRC_MIC, 28400000, RADIO_USB, 0), TXG_OK);
    CHECK_EQ(tx_guard_may_key(TXG_SRC_MIC, 28200000, RADIO_USB, 0), TXG_CLASS);
    CHECK_EQ(tx_guard_may_key(TXG_SRC_MIC, 7050000, RADIO_LSB, 0), TXG_CLASS);
    CHECK_EQ(tx_guard_may_key(TXG_SRC_SSTV, 28400000, RADIO_USB, 1), TXG_CLASS);    /* J3E only: 97.307(f)(10) */
    tx_guard_set_class(TXG_CLASS_NONE);
}

/* ---- the licence class asks what the source sends (issue #281). PSK, Feld
 * Hell, ARDOP and XARA send data as sound in LSB or USB; the class check
 * took them for voice, so a Technician's were refused in 28.0-28.3 MHz,
 * where 97.301(e) and 97.305(c) have data for that class */
static const int sound_data[] = { TXG_SRC_PSK, TXG_SRC_FELD, TXG_SRC_ARDOP, TXG_SRC_XARA };
#define N_SOUND_DATA (int)(sizeof sound_data / sizeof sound_data[0])

static int sends_sound_data(int src)
{
    for (int i = 0; i < N_SOUND_DATA; i++)
        if (sound_data[i] == src)
            return 1;
    return 0;
}

/* one real key-up by a Technician, from a fresh start */
static int tech_key(int src, uint32_t hz, int mode, int digital)
{
    fresh();
    tx_guard_set_class(TXG_CLASS_TECH);
    return tx_guard_may_key(src, hz, mode, digital);
}

static void tech_data_on_10m(void)
{
    /* a Technician's data nowhere else below 50 MHz: CW alone, or nothing */
    static const uint32_t no[] = { 1838000, 3580000, 7045000, 7070000, 10140000, 14070000, 18100000, 21070000,
                                   24920000, 28310000, 28350000, 28400000, 28490000, 28600000, 29500000 };
    /* whose sound is voice, a picture, or not known */
    static const int others[] = { -1, TXG_SRC_MIC, TXG_SRC_BT, TXG_SRC_VOX, TXG_SRC_WEB, TXG_SRC_ASKED, TXG_SRC_AUTO,
                                  TXG_SRC_USBAUDIO, TXG_SRC_VMEM, TXG_SRC_DTMF, TXG_SRC_SSTV, TXG_SRC_DVMEM,
                                  TXG_SRC_DVREPLY, TXG_SRC_DVPIC, TXG_SRC_HOTSPOT, TXG_SRC_N };

    for (int i = 0; i < N_SOUND_DATA; i++)
        for (int m = 0; m < 2; m++) {
            int s = sound_data[i], mode = m ? RADIO_LSB : RADIO_USB;

            CHECK_EQ(tech_key(s, 28120000, mode, 0), TXG_OK);
            /* the whole 3 kHz inside, on both sides of the dial below 30 MHz */
            CHECK_EQ(tech_key(s, 28003000, mode, 0), TXG_OK);
            CHECK_EQ(tech_key(s, 28002999, mode, 0), TXG_OUT_OF_BAND);
            CHECK_EQ(tech_key(s, 28297000, mode, 0), TXG_OK);
            CHECK_EQ(tech_key(s, 28297001, mode, 0), TXG_CLASS);
            /* above 28.3 too: until #281 Feld Hell keyed in 28.3-28.5, a
               picture by 97.305(c) and voice by the class check */
            for (unsigned k = 0; k < sizeof no / sizeof no[0]; k++)
                CHECK_EQ(tech_key(s, no[k], mode, 0), TXG_CLASS);
            CHECK_EQ(tech_key(s, 50290000, mode, 0), TXG_OK);
            CHECK_EQ(tech_key(s, 144200000, mode, 0), TXG_OK);
            /* DSB: not SSB, as before */
            fresh();
            tx_guard_set_class(TXG_CLASS_TECH);
            tx_guard_set_dsb(1);
            CHECK_EQ(tx_guard_may_key(s, 28120000, mode, 0), TXG_CLASS);
        }
    for (unsigned k = 0; k < sizeof others / sizeof others[0]; k++) {
        CHECK_EQ(tech_key(others[k], 28120000, RADIO_USB, 0), TXG_CLASS);
        CHECK_EQ(tech_key(others[k], 28120000, RADIO_LSB, 0), TXG_CLASS);
    }
    CHECK_EQ(tech_key(TXG_SRC_MIC, 28400000, RADIO_USB, 0), TXG_OK);    /* voice: as before */
    CHECK_EQ(tech_key(TXG_SRC_FT8, 28120000, RADIO_USB, 1), TXG_OK);
#ifndef TX_SEG_NO_MOD_IN
    /* MOD Input at USB: the PC's sound, not known, so by the mode */
    fresh();
    tx_guard_set_class(TXG_CLASS_TECH);
    mod_in_set(1);
    CHECK_EQ(tx_guard_may_key(TXG_SRC_MIC, 28120000, RADIO_USB, 0), TXG_CLASS);
#endif
}

/* one place for one source: the answer with the source against the answer
 * without it (tx_guard_freq, the class check by the mode alone, as it
 * was). @w: the emission's width each side of the dial; 0: nothing may
 * differ. Counts what is allowed now ([0]) and refused now ([1]) */
static int same_but(int s, uint32_t hz, int m, int d, uint32_t w, long *n)
{
    int was = tx_guard_freq(hz, m, d), now = tx_guard_freq_src(s, hz, m, d), want = was;

    if (w && sends_sound_data(s) && !d && (m == RADIO_LSB || m == RADIO_USB)) {
        if (was == TXG_CLASS && hz - w >= 28000000 && hz + w <= 28300000)
            want = TXG_OK;              /* #281 */
        else if (was == TXG_OK && hz - w >= 28300000 && hz + w <= 28500000)
            want = TXG_CLASS;           /* data where the class has CW and voice alone */
    }
    n[0] += now == TXG_OK && was != TXG_OK;
    n[1] += now != TXG_OK && was == TXG_OK;
    /* and no key-up without the place's yes, nor one the segments refuse */
    if (look(s, hz, m, d, 0) == TXG_OK && (want != TXG_OK || tx_guard_seg_why(s, hz, m, d) != TXG_OK))
        return 0;
    return now == want;
}

static void class_by_source(void)
{
    long n[2] = { 0, 0 }, none[2] = { 0, 0 };

    /* every class, source, mode and modulator, at every place the probes
       look and along 10 m; the Technician with DSB, wide SSB and 630 m too */
    for (int c = 0; c < TXG_CLASS_N; c++)
        for (int v = 0; v < (c == TXG_CLASS_TECH ? 3 : 1); v++) {
            uint32_t w = c != TXG_CLASS_TECH || v == 1 ? 0 : v == 2 ? 5500 : 3000;

            fresh();
            tx_guard_set_class(c);
            if (v == 1)
                tx_guard_set_dsb(1);
            if (v == 2) {
                tx_guard_set_ssb_wide(5000);
                tx_guard_set_630m(1);
            }
            for (int s = -1; s <= TXG_SRC_N; s++) {
                long bad = 0;

                for (int m = 0; m < RADIO_MODES; m++)
                    for (int d = 0; d < 2; d++) {
                        for (int i = 0; i < n_probe; i++)
                            bad += !same_but(s, probe[i], m, d, w, w ? n : none);
                        for (uint32_t hz = 27990000; hz <= 28510000; hz += 250)
                            bad += !same_but(s, hz, m, d, w, w ? n : none);
                    }
                CHECK_EQ(bad, 0);
            }
        }
    CHECK(n[0] > 5000 && n[1] > 1000);
    CHECK_EQ(none[0], 0);
    CHECK_EQ(none[1], 0);
    /* to the Hz at the Technician's three edges on 10 m */
    fresh();
    tx_guard_set_class(TXG_CLASS_TECH);
    for (int s = -1; s <= TXG_SRC_N; s++) {
        long bad = 0;

        for (int e = 0; e < 3; e++) {
            uint32_t edge = e == 0 ? 28000000 : e == 1 ? 28300000 : 28500000;

            for (uint32_t hz = edge - 9000; hz <= edge + 9000; hz++)
                bad += !same_but(s, hz, RADIO_USB, 0, 3000, n) + !same_but(s, hz, RADIO_LSB, 0, 3000, n);
        }
        CHECK_EQ(bad, 0);
    }
    /* the class is US law: with any other plan, on a J radio and with a
       transverter on, the source changes nothing */
    for (int r = 0; r < 7; r++) {
        static const int plan[] = { TXG_REGION_CA, TXG_REGION_UK, TXG_REGION_EU, TXG_REGION_NARROW, TXG_REGION_JP };
        long bad = 0;

        fresh();
        if (r < 5) {
            tx_guard_set_enabled(0);
            CHECK_EQ(tx_guard_set_region(plan[r], 1), 0);
            tx_guard_set_enabled(1);
        } else if (r == 5) {
            tx_guard_set_radio_jp();
        } else {
            tx_guard_xvert(TXG_XV_ON, 28000000, 29700000, 5);
        }
        tx_guard_set_class(TXG_CLASS_TECH);
        for (int s = -1; s <= TXG_SRC_N; s++)
            for (int m = 0; m < RADIO_MODES; m++)
                for (int d = 0; d < 2; d++)
                    for (int i = 0; i < n_probe; i++)   /* 60 m in Canada's plan has WSPR's own width: test_tx_60m.c */
                        bad += !tx_guard_plan_60m(probe[i]) && !same_but(s, probe[i], m, d, 0, none);
        CHECK_EQ(bad, 0);
    }
    CHECK_EQ(none[0], 0);
    CHECK_EQ(none[1], 0);
}

/* ---- it only refuses: whatever the rule now lets key, keyed before. Every
 * source (two with no number too), every mode, both modulators, at every
 * place the probes look; with each class, DSB, wide SSB, 630 m on and MOD
 * Input at USB. The rule asleep is the code as it was: key_why asks the
 * rule in one place, after the band plan and the class said yes (and
 * tools/test_tx_paths.py holds it there). So that this does not rest on
 * that place alone, the band plan and the class are asked apart as well
 * (tx_guard_freq_src; class_by_source holds it to the class check as it
 * was): no yes without theirs */
static void tell(int c, int v, int s, int m, int d, uint32_t hz, int was, int now)
{
    printf("class %d variant %d src %d mode %d digital %d %lu Hz: was %d (%s), now %d (%s)\n", c, v, s, m, d,
           (unsigned long)hz, was, tx_guard_why_text(was), now, tx_guard_why_text(now));
}

static void only_refuses(void)
{
    long total = 0, tighter = 0, still = 0;

    for (int c = 0; c < TXG_CLASS_N; c++)
        for (int v = 0; v < 4; v++) {
            if (v && c != TXG_CLASS_NONE && c != TXG_CLASS_GENERAL)
                continue;               /* the variants: with no class and with one */
            fresh();
            tx_guard_set_class(c);
            if (v == 1)
                tx_guard_set_dsb(1);
            if (v == 2) {
                tx_guard_set_ssb_wide(5000);
                tx_guard_set_630m(1);
            }
#ifndef TX_SEG_NO_MOD_IN
            if (v == 3)
                mod_in_set(1);
#endif
            for (int s = -1; s <= TXG_SRC_N; s++) {
                long bad = 0;

                for (int m = 0; m < RADIO_MODES; m++)
                    for (int d = 0; d < 2; d++)
                        for (int i = 0; i < n_probe; i++) {
                            int was = look(s, probe[i], m, d, 1), now = look(s, probe[i], m, d, 0);
                            int fine = now == was || (was == TXG_OK && now >= TXG_SEG_VOICE && now <= TXG_SEG_CW);

                            if (now == TXG_OK && tx_guard_freq_src(s, probe[i], m, d) != TXG_OK)
                                fine = 0;
                            total++;
                            tighter += was == TXG_OK && now != TXG_OK;
                            still += now == TXG_OK;
                            if (!fine && bad++ < 5)
                                tell(c, v, s, m, d, probe[i], was, now);
                        }
                CHECK_EQ(bad, 0);
            }
        }
    CHECK(total > 10000000 && tighter > 100000 && still > 100000);
    /* and the real key-up, for the operator's own sources (nothing of
       theirs is counted): the same */
    fresh();
    for (int s = TXG_SRC_MIC; s <= TXG_SRC_VOX; s++)
        for (int m = 0; m < RADIO_MODES; m++)
            for (int i = 0; i < n_probe; i++) {
                int was, now;

                seg_asleep = 1;
                was = tx_guard_may_key(s, probe[i], m, 0);
                seg_asleep = 0;
                now = tx_guard_may_key(s, probe[i], m, 0);
                CHECK(now == was || (was == TXG_OK && now >= TXG_SEG_VOICE && now <= TXG_SEG_CW));
            }
}

/* ---- the US plan only: with any other plan, on a J radio, with a
 * transverter on, and on 630 m, every answer is the one it was. Canada's
 * 60 m alone has a rule of its own, asleep or not (test_tx_60m.c) */
static long as_before(void)
{
    long n = 0, differ = 0, judged = 0;

    for (int s = -1; s <= TXG_SRC_N; s++)
        for (int m = 0; m < RADIO_MODES; m++)
            for (int d = 0; d < 2; d++)
                for (int i = 0; i < n_probe; i++) {
                    int now = look(s, probe[i], m, d, 0);

                    n++;
                    differ += now != look(s, probe[i], m, d, 1);
                    differ += now == TXG_OK && tx_guard_freq(probe[i], m, d) != TXG_OK;
                    judged += !tx_guard_plan_60m(probe[i]) && tx_guard_seg_why(s, probe[i], m, d) != TXG_OK;
                }
    CHECK_EQ(differ, 0);
    CHECK_EQ(judged, 0);
    return n;
}

static void us_plan_only(void)
{
    static const int others[] = { TXG_REGION_CA, TXG_REGION_UK, TXG_REGION_EU, TXG_REGION_NARROW, TXG_REGION_JP };

    for (unsigned r = 0; r < sizeof others / sizeof others[0]; r++) {
        fresh();
        tx_guard_set_enabled(0);
        CHECK_EQ(tx_guard_set_region(others[r], 1), 0);
        tx_guard_set_enabled(1);
        CHECK_EQ(tx_guard_region(), others[r]);
        CHECK(as_before() > 100000);
        /* a class left set from a US plan changes nothing there either */
        tx_guard_set_class(TXG_CLASS_GENERAL);
        as_before();
    }
    /* what the US plan refuses, Canada's (the same band edges) lets key as before */
    fresh();
    tx_guard_set_enabled(0);
    CHECK_EQ(tx_guard_set_region(TXG_REGION_CA, 1), 0);
    tx_guard_set_enabled(1);
    CHECK_EQ(tx_guard_may_key(TXG_SRC_MIC, 14074000, RADIO_USB, 0), TXG_OK);
    CHECK_EQ(tx_guard_may_key(TXG_SRC_FT8, 14200000, RADIO_USB, 1), TXG_OK);
    CHECK_EQ(tx_guard_may_key(TXG_SRC_MIC, 50050000, RADIO_USB, 0), TXG_OK);
    /* a J radio */
    fresh();
    tx_guard_set_radio_jp();
    CHECK_EQ(tx_guard_region(), TXG_REGION_JP);
    as_before();
    CHECK_EQ(tx_guard_may_key(TXG_SRC_MIC, 7074000, RADIO_LSB, 0), TXG_OK);
    /* a transverter on: the band on the air is not the radio's */
    fresh();
    tx_guard_xvert(TXG_XV_ON, 28000000, 29700000, 5);
    CHECK_EQ(tx_guard_xvert_how(), TXG_XV_ON);
    as_before();
    CHECK_EQ(tx_guard_may_key(TXG_SRC_MIC, 28100000, RADIO_USB, 0), TXG_OK);
    /* 630 m, turned on: the operator's voice and WSPR as they were (not in
       the rule's table here: tx_guard_set_630m's own rules) */
    fresh();
    tx_guard_set_630m(1);
    for (uint32_t hz = 470000; hz <= 481000; hz += 100)
        for (int s = -1; s <= TXG_SRC_N; s++)
            for (int m = 0; m < RADIO_MODES; m++)
                for (int d = 0; d < 2; d++)
                    CHECK_EQ(look(s, hz, m, d, 0), look(s, hz, m, d, 1));
    CHECK_EQ(tx_guard_may_key(TXG_SRC_MIC, 475500, RADIO_USB, 0), TXG_OK);
    CHECK_EQ(tx_guard_may_key(TXG_SRC_WSPR, 474200, RADIO_USB, 1), TXG_OK);
    /* the US plan again: judged again */
    fresh();
    CHECK_EQ(tx_guard_may_key(TXG_SRC_MIC, 14074000, RADIO_USB, 0), TXG_SEG_VOICE);
}

/* ---- while keyed (#283): radio.c tx_poll asks tx_guard_freq_src, then
 * tx_guard_keyed_seg, each poll. Every key-up that is allowed stays allowed
 * while nothing changes, whoever keys, in every mode and class, over every
 * probe; and a plan that became the US one under a transmission is seen. */
static int still_keyed(int src, uint32_t hz, int mode, int digital)
{
    int why = tx_guard_freq_src(src, hz, mode, digital);

    return why != TXG_OK ? why : tx_guard_keyed_seg(hz, mode, digital);
}

static void keyed_as_granted(void)
{
    static const int plans[] = { TXG_REGION_US, TXG_REGION_CA, TXG_REGION_UK, TXG_REGION_EU, TXG_REGION_NARROW, TXG_REGION_JP };
    long keyed = 0, cut = 0, seen = 0, missed = 0;

    for (unsigned p = 0; p < sizeof plans / sizeof plans[0]; p++)
        for (int c = 0; c < (plans[p] == TXG_REGION_US ? TXG_CLASS_N : 1); c++)
            for (int v = 0; v < 6; v++) {
                if (v && c != TXG_CLASS_NONE && c != TXG_CLASS_GENERAL)
                    continue;           /* as only_refuses */
                if (plans[p] != TXG_REGION_US && v && v != 3)
                    continue;           /* the rule sleeps there: as it is, and with MOD Input */
                fresh();
                if (plans[p] == TXG_REGION_JP)
                    tx_guard_set_radio_jp();
                else if (plans[p] != TXG_REGION_US) {
                    tx_guard_set_enabled(0);
                    CHECK_EQ(tx_guard_set_region(plans[p], 1), 0);
                    tx_guard_set_enabled(1);
                }
                tx_guard_set_class(c);
                tx_guard_set_dsb(v == 1);
                if (v == 2) {
                    tx_guard_set_ssb_wide(5000);
                    tx_guard_set_630m(1);
                }
                if (v == 4)
                    tx_guard_xvert(TXG_XV_ON, 28000000, 29700000, 5);
                if (v == 5)
                    tx_guard_set_ssb_wide(4000);
#ifndef TX_SEG_NO_MOD_IN
                mod_in_set(v == 3);
#endif
                for (int s = 0; s < TXG_SRC_N; s++)
                    for (int m = 0; m < RADIO_MODES; m++)
                        for (int d = 0; d < 2; d++)
                            for (int i = 0; i < n_probe; i++) {
                                int why = look(s, probe[i], m, d, 0), now;

                                if (why != TXG_OK)
                                    continue;
                                grant(s, m, d);         /* tx_guard_may_key's yes */
                                tx_guard_keyed(1);
                                keyed++;
                                now = still_keyed(tx_guard_keyed_src(), probe[i], m, d);
                                if (now != TXG_OK && cut++ < 5)
                                    tell(c, v, s, m, d, probe[i], why, now);
#ifndef TX_SEG_NO_MOD_IN
                                /* MOD Input moved meanwhile, either way: the sound on the air is the same one */
                                mod_in_set(v != 3);
                                now = still_keyed(s, probe[i], m, d);
                                mod_in_set(v == 3);
                                if (now != TXG_OK && cut++ < 5)
                                    tell(c, v, s, m, d, probe[i], why, now);
#endif
                                /* the plan made the US one under it, which the settings refuse (below): what the
                                   US plan would have refused for its segment is refused now */
                                if (plans[p] == TXG_REGION_CA && !v) {
                                    chosen = TXG_REGION_US;
                                    region_update();
                                    why = look(s, probe[i], m, d, 0);
                                    now = still_keyed(s, probe[i], m, d);
                                    if (why >= TXG_SEG_VOICE && why <= TXG_SEG_CW) {
                                        seen++;
                                        missed += now != why;
                                    }
                                    chosen = TXG_REGION_CA;
                                    region_update();
                                }
                                tx_guard_keyed(0);
                            }
            }
    printf("keyed %ld: %ld cut with nothing changed; the US plan put under %ld, %ld missed\n", keyed, cut, seen, missed);
    CHECK_EQ(cut, 0);
    CHECK_EQ(missed, 0);
    CHECK(keyed > 1000000 && seen > 1000);
}

/* the same by the real calls, and where a plan change is stopped first */
static void keyed_by_hand(void)
{
    /* nothing keyed: nothing to say */
    fresh();
    CHECK_EQ(tx_guard_keyed_seg(MHZ(14.074), RADIO_USB, 0), TXG_OK);
    /* keyed by voice in the voice part; its place asked about in the data part: no */
    CHECK_EQ(tx_guard_may_key(TXG_SRC_MIC, MHZ(14.200), RADIO_USB, 0), TXG_OK);
    tx_guard_keyed(1);
    CHECK_EQ(tx_guard_keyed_seg(MHZ(14.200), RADIO_USB, 0), TXG_OK);
    CHECK_EQ(tx_guard_keyed_seg(MHZ(14.074), RADIO_USB, 0), TXG_SEG_VOICE);
    /* the source is the one that keyed, whoever is granted meanwhile */
    CHECK_EQ(tx_guard_may_key(TXG_SRC_ASKED, MHZ(14.200), RADIO_USB, 0), TXG_OK);
    CHECK_EQ(tx_guard_keyed_seg(MHZ(14.074), RADIO_USB, 0), TXG_SEG_VOICE);
    tx_guard_keyed(0);
    /* the console's "tx on": not known, never judged */
    CHECK_EQ(tx_guard_may_key(TXG_SRC_ASKED, MHZ(14.074), RADIO_USB, 0), TXG_OK);
    tx_guard_keyed(1);
    CHECK_EQ(tx_guard_keyed_seg(MHZ(14.074), RADIO_USB, 0), TXG_OK);
    tx_guard_keyed(0);
#ifndef TX_SEG_NO_MOD_IN
    /* the PC's sound by the hand mic's PTT, MOD Input put back at MIC while it sends */
    fresh();
    mod_in_set(1);
    CHECK_EQ(tx_guard_may_key(TXG_SRC_MIC, MHZ(14.074), RADIO_USB, 0), TXG_OK);
    tx_guard_keyed(1);
    mod_in_set(0);
    CHECK_EQ(tx_guard_seg_why(TXG_SRC_MIC, MHZ(14.074), RADIO_USB, 0), TXG_SEG_VOICE);  /* a new press */
    CHECK_EQ(tx_guard_keyed_seg(MHZ(14.074), RADIO_USB, 0), TXG_OK);                    /* this one goes on */
    tx_guard_keyed(0);
    CHECK_EQ(tx_guard_may_key(TXG_SRC_MIC, MHZ(14.074), RADIO_USB, 0), TXG_SEG_VOICE);
#endif
    /* Canada's plan, voice at 14.074: to the US plan only with Transmit OFF, which ends it */
    fresh();
    tx_guard_set_enabled(0);
    CHECK_EQ(tx_guard_set_region(TXG_REGION_CA, 1), 0);
    tx_guard_set_enabled(1);
    CHECK_EQ(tx_guard_may_key(TXG_SRC_MIC, MHZ(14.074), RADIO_USB, 0), TXG_OK);
    tx_guard_keyed(1);
    CHECK(tx_guard_set_region(TXG_REGION_US, 1) != 0);
    CHECK(tx_guard_choose_region(TXG_REGION_US) != 0);
    CHECK_EQ(tx_guard_region(), TXG_REGION_CA);
    CHECK_EQ(tx_guard_keyed_seg(MHZ(14.074), RADIO_USB, 0), TXG_OK);
    tx_guard_keyed(0);
}

int main(void)
{
    probes();
    the_bug();
    edges();
    table_is_the_rule();
    sources();
    mod_input();
    classes();
    tech_data_on_10m();
    class_by_source();
    only_refuses();
    us_plan_only();
    keyed_as_granted();
    keyed_by_hand();
#ifdef TX_SEG_NO_MOD_IN
    return check_done("test_tx_seg_nomod");
#elif TX_GUARD_40M_PHONE_7075
    return check_done("test_tx_seg_7075");
#else
    return check_done("test_tx_seg");
#endif
}
