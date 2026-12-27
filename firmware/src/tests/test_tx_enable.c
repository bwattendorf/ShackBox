/* SET > Function > Transmit and Max TX Power (Bruce, 2026-12-16): the
 * master switch and the power ceiling in tx_guard.c, and the settings'
 * bytes through app/tx_enable.c. Every keying source is refused while
 * Transmit is OFF, with the reason on the screen; each is allowed when
 * it is ON and still held by the other safeguards; no RF POWER, by-hand
 * drive or table goes above the ceiling. tools/test_tx_paths.py checks
 * that radio.c and the console go through these. */
#include <stddef.h>
#include <stdio.h>
#include "host.h"
#include "lib.h"
#include "../drivers/tx_guard.c"
#include "../app/tx_enable.c"
#include "../drivers/alc_peak.c"
/* the hand-over's own code (lib/handover.c) and its file-name check
 * (lib/app_image.c); no image is checked here */
const char *check_head(const uint8_t *file, uint32_t size, uint32_t limit) { return "not here"; }
#include "../lib/app_image.c"
#include "../lib/handover.c"

#define MHZ(x) ((uint32_t)((x) * 1000000.0 + 0.5))

/* every source there is, and two numbers that are none */
static const int sources[] = {
    TXG_SRC_MIC, TXG_SRC_BT, TXG_SRC_ASKED, TXG_SRC_KEY, TXG_SRC_VOX, TXG_SRC_AUTO, TXG_SRC_FT8, TXG_SRC_WSPR,
    TXG_SRC_BEACON, TXG_SRC_DIGI, TXG_SRC_BBS, TXG_SRC_CW, TXG_SRC_WEB, TXG_SRC_RTTY, TXG_SRC_PSK, TXG_SRC_HELL, TXG_SRC_FT4, TXG_SRC_SSTV, TXG_SRC_JT65, TXG_SRC_OLIVIA, TXG_SRC_DVMEM, TXG_SRC_DVREPLY,
    TXG_SRC_FELD, TXG_SRC_DTMF, TXG_SRC_VMEM, TXG_SRC_ARDOP, TXG_SRC_USBAUDIO, TXG_SRC_XARA, TXG_SRC_N, -1,
};
#define N_SOURCES (int)(sizeof sources / sizeof sources[0])
static const char *const source_names[] = {
    "mic PTT", "BT PTT", "console tx on", "BK-IN paddle", "VOX", "automatic", "FT8", "WSPR",
    "APRS beacon", "digipeater", "BBS", "CW", "web PTT", "RTTY", "PSK", "FSK Hell", "FT4", "SSTV", "JT65", "Olivia", "DV memory", "DV reply",
    "Feld Hell", "DTMF", "VMEM", "ARDOP", "USB audio", "XARA", "unknown", "negative",
};

/* power-on (the firmware calls no tx_guard_init: the statics' values).
 * Transmit OFF; Max TX Power 100 % and the build's ceiling 100 % (Bruce,
 * 2026-12-24: full power for the v0.6.0 release, "it is 10 watts and the
 * radio is able to handle it"; it was 1 % and a 10 % cap before) */
static void power_on(void)
{
    CHECK_EQ(tx_guard_enabled(), 0);
    CHECK_EQ(tx_guard_max_power(), 100);
    CHECK_EQ(tx_guard_ceiling(), 100);
    CHECK_EQ(tx_guard_raw_ok(1), 0);
    CHECK_EQ(tx_guard_may_key(TXG_SRC_ASKED, MHZ(146.52), RADIO_FM, 0), TXG_TX_OFF);
}

/* a fresh start with the PTT lock off, nothing else in the way */
static void fresh(int on)
{
    char t[64];

    tx_guard_init();
    tx_guard_set_ptt_lock(0);
    tx_guard_operator();                /* a hand on the radio since the start (test_tx_start.c: without) */
    if (on)
        tx_guard_set_enabled(1);
    while (tx_guard_note(t, sizeof t))
        ;
}

static void refused_while_off(void)
{
    char t[64];

    for (int i = 0; i < N_SOURCES; i++) {
        fresh(0);
        if (tx_guard_may_key(sources[i], MHZ(146.52), RADIO_FM, 0) != TXG_TX_OFF)
            printf("  %s keyed with Transmit OFF\n", source_names[i]);
        CHECK_EQ(tx_guard_may_key(sources[i], MHZ(146.52), RADIO_FM, 0), TXG_TX_OFF);
        CHECK(tx_guard_note(t, sizeof t));
        CHECK_STR(t, "TX refused:\ntransmit is off (SET > Function)");
        /* HF, digital (FT8's way), CW, every mode: the same */
        CHECK_EQ(tx_guard_may_key(sources[i], MHZ(14.074), RADIO_USB, 1), TXG_TX_OFF);
        CHECK_EQ(tx_guard_may_key(sources[i], MHZ(7.030), RADIO_CW, 0), TXG_TX_OFF);
        CHECK_EQ(tx_guard_may_key(sources[i], MHZ(144.39), RADIO_FM, 1), TXG_TX_OFF);
        /* out of band too: OFF is the answer, before the band plan */
        CHECK_EQ(tx_guard_may_key(sources[i], MHZ(100.0), RADIO_FM, 0), TXG_TX_OFF);
    }
    /* OFF is said before every other refusal: the hold, the PTT lock, a latch */
    fresh(0);
    tx_guard_hold(TXG_HOLD_WAIT);
    tx_guard_set_ptt_lock(1);
    CHECK_EQ(tx_guard_may_key(TXG_SRC_MIC, MHZ(146.52), RADIO_FM, 0), TXG_TX_OFF);
    CHECK_EQ(tx_guard_may_key(TXG_SRC_FT8, MHZ(14.074), RADIO_USB, 1), TXG_TX_OFF);
    /* a refusal counts nothing: no key-up granted (the automatic budget untouched) */
    fresh(0);
    for (int k = 0; k < 100; k++)
        CHECK_EQ(tx_guard_may_key(TXG_SRC_FT8, MHZ(14.074), RADIO_USB, 1), TXG_TX_OFF);
    CHECK_EQ(au.hour_n[TXG_SRC_FT8], 0);
    CHECK_STR(tx_guard_why_text(TXG_TX_OFF), "transmit is off (SET > Function)");
}

static void allowed_when_on(void)
{
    for (int i = 0; i < N_SOURCES; i++) {
        fresh(1);
        if (tx_guard_may_key(sources[i], MHZ(146.52), RADIO_FM, 0) != TXG_OK)
            printf("  %s refused with Transmit ON\n", source_names[i]);
        fresh(1);
        CHECK_EQ(tx_guard_may_key(sources[i], MHZ(146.52), RADIO_FM, 0), TXG_OK);
    }
    /* still held by everything else: */
    fresh(1);                                   /* the band plan */
    CHECK_EQ(tx_guard_may_key(TXG_SRC_ASKED, MHZ(100.0), RADIO_FM, 0), TXG_OUT_OF_BAND);
    fresh(1);                                   /* the region hold */
    tx_guard_hold(TXG_HOLD_WAIT);
    CHECK_EQ(tx_guard_may_key(TXG_SRC_ASKED, MHZ(146.52), RADIO_FM, 0), TXG_REGION);
    fresh(1);                                   /* the PTT lock, for the PTTs */
    tx_guard_set_ptt_lock(1);
    CHECK_EQ(tx_guard_may_key(TXG_SRC_MIC, MHZ(146.52), RADIO_FM, 0), TXG_PTT_LOCK);
    CHECK_EQ(tx_guard_may_key(TXG_SRC_BT, MHZ(146.52), RADIO_FM, 0), TXG_PTT_LOCK);
    fresh(1);                                   /* the SWR trip, latched */
    tx_guard_may_key(TXG_SRC_ASKED, MHZ(146.52), RADIO_FM, 0);
    tx_guard_keyed(1);
    for (int k = 0; k < TX_GUARD_TRIP_PASSES; k++)
        tx_guard_swr(tx_guard_gamma_of(80), 500);
    tx_guard_keyed(0);
    CHECK_EQ(tx_guard_may_key(TXG_SRC_ASKED, MHZ(146.52), RADIO_FM, 0), TXG_HIGH_SWR);
    fresh(1);                                   /* the SWR trip outside the tasks */
    tx_guard_may_key(TXG_SRC_ASKED, MHZ(146.52), RADIO_FM, 0);
    tx_guard_keyed(1);
    for (int k = 0; k < TX_GUARD_FAST_SAMPLES; k++)
        tx_guard_swr_fast(tx_guard_gamma_of(80), 500);
    tx_guard_keyed(0);
    CHECK_EQ(tx_guard_may_key(TXG_SRC_ASKED, MHZ(146.52), RADIO_FM, 0), TXG_HIGH_SWR);
    fresh(1);                                   /* the heartbeat's watchdog */
    tx_guard_may_key(TXG_SRC_ASKED, MHZ(146.52), RADIO_FM, 0);
    tx_guard_keyed(1);
    for (int k = 0; k < TX_GUARD_WATCH_TICKS + 1; k++)
        tx_guard_watch();
    tx_guard_keyed(0);
    CHECK_EQ(tx_guard_may_key(TXG_SRC_ASKED, MHZ(146.52), RADIO_FM, 0), TXG_FAULT);
    fresh(1);                                   /* the time-out timer */
    tx_guard_may_key(TXG_SRC_MIC, MHZ(146.52), RADIO_FM, 0);
    tx_guard_keyed(1);
    tx_guard_ptt(1);
    CHECK_EQ(tx_guard_elapse((uint32_t)tx_guard_tot_min() * 60000u), TXG_TIME_OUT);
    tx_guard_keyed(0);
    CHECK_EQ(tx_guard_may_key(TXG_SRC_MIC, MHZ(146.52), RADIO_FM, 0), TXG_TIME_OUT);
    fresh(1);                                   /* the automatic watchdog */
    tx_guard_set_auto_min(10);           /* the operator chose a limit: OFF by default */
    tx_guard_clock(10 * 60000u);
    CHECK_EQ(tx_guard_may_key(TXG_SRC_FT8, MHZ(14.074), RADIO_USB, 1), TXG_NO_OPERATOR);
    /* the latches' clear does not turn Transmit on, nor off */
    fresh(0);
    CHECK_EQ(tx_guard_clear(), 0);
    CHECK_EQ(tx_guard_enabled(), 0);
    fresh(1);
    CHECK_EQ(tx_guard_clear(), 0);
    CHECK_EQ(tx_guard_enabled(), 1);
}

static void switched_off_while_keyed(void)
{
    char t[64];

    fresh(1);
    CHECK_EQ(tx_guard_may_key(TXG_SRC_ASKED, MHZ(146.52), RADIO_FM, 0), TXG_OK);
    tx_guard_keyed(1);
    tx_guard_set_enabled(0);
    CHECK_EQ(tx_guard_enabled(), 0);            /* radio.c tx_poll cuts on this */
    CHECK(tx_guard_note(t, sizeof t));
    CHECK_STR(t, "TX off:\ntransmit is off (SET > Function)");
    tx_guard_keyed(0);
    CHECK_EQ(tx_guard_may_key(TXG_SRC_ASKED, MHZ(146.52), RADIO_FM, 0), TXG_TX_OFF);
    /* off while not keyed: no note */
    fresh(1);
    tx_guard_set_enabled(0);
    CHECK(!tx_guard_note(t, sizeof t));
}

static void switch_values(void)
{
    /* only exactly TXG_SAVED_ON from a byte (never 1, which older builds
     * wrote: Bruce, 2026-12-26), only exactly 1 from the call */
    CHECK_EQ(tx_guard_enabled_of(0), 0);
    CHECK_EQ(tx_guard_enabled_of(1), 0);
    CHECK_EQ(tx_guard_enabled_of(TXG_SAVED_ON), 1);
    for (int b = 2; b < 256; b++)
        if (b != TXG_SAVED_ON && tx_guard_enabled_of(b))
            CHECK(!"a byte other than TXG_SAVED_ON read as ON");
    CHECK_EQ(tx_guard_enabled_of(-1), 0);
    fresh(0);
    tx_guard_set_enabled(2);
    CHECK_EQ(tx_guard_enabled(), 0);
    tx_guard_set_enabled(-1);
    CHECK_EQ(tx_guard_enabled(), 0);
    tx_guard_set_enabled(1);
    CHECK_EQ(tx_guard_enabled(), 1);
    /* a fresh start (power-on, a reinstall): OFF and the default again,
       100 % (Bruce, 2026-12-24), from the operator's 1 % */
    tx_guard_set_max_power(1);
    tx_guard_init();
    CHECK_EQ(tx_guard_enabled(), 0);
    CHECK_EQ(tx_guard_max_power(), 100);
    CHECK_EQ(tx_guard_ceiling(), 100);
    /* the raw writes: USB and ON both */
    fresh(0);
    CHECK_EQ(tx_guard_raw_ok(1), 0);
    CHECK_EQ(tx_guard_raw_ok(0), 0);
    fresh(1);
    CHECK_EQ(tx_guard_raw_ok(1), 1);
    CHECK_EQ(tx_guard_raw_ok(0), 0);
    /* ... and a hand on the radio since the start */
    tx_guard_init();
    tx_guard_set_enabled(1);
    CHECK_EQ(tx_guard_raw_ok(1), 0);
    fresh(1);
    /* never while keyed: "dsp dac 1 0 FF" would hold the drive over the
       Max TX Power cap for the whole transmission (review 2026-12-19) */
    tx_guard_keyed(1);
    CHECK_EQ(tx_guard_raw_ok(1), 0);
    tx_guard_keyed(0);
    CHECK_EQ(tx_guard_raw_ok(1), 1);
}

static void ceiling_values(void)
{
    fresh(1);
    CHECK_EQ(tx_guard_max_power(), TX_GUARD_MAX_POWER_DEFAULT);
    /* the release's default and build cap: 100 % (Bruce, 2026-12-24; 1 %
       and 10 % before) */
    CHECK_EQ(TX_GUARD_MAX_POWER_DEFAULT, 100);
    CHECK_EQ(TX_GUARD_POWER_MAX_PCT, 100);
    CHECK_EQ(tx_guard_ceiling(), 100);
    /* 1..100 taken; anything else refused, nothing changed (from the
       operator's 1 %, so a refusal that fell back to the default shows) */
    CHECK_EQ(tx_guard_set_max_power(1), 0);
    CHECK_EQ(tx_guard_set_max_power(0), -1);
    CHECK_EQ(tx_guard_set_max_power(-5), -1);
    CHECK_EQ(tx_guard_set_max_power(101), -1);
    CHECK_EQ(tx_guard_set_max_power(255), -1);
    CHECK_EQ(tx_guard_max_power(), 1);
    CHECK_EQ(tx_guard_set_max_power(1), 0);
    CHECK_EQ(tx_guard_set_max_power(100), 0);
    CHECK_EQ(tx_guard_max_power(), 100);
    CHECK_EQ(tx_guard_set_max_power(5), 0);
    CHECK_EQ(tx_guard_max_power(), 5);
    /* the saved byte: 1..100 as it is (1 % kept as 1 %), 0 and the rest
       the default, 100 % (Bruce, 2026-12-24) */
    CHECK_EQ(tx_guard_max_power_of(0), TX_GUARD_MAX_POWER_DEFAULT);
    CHECK_EQ(tx_guard_max_power_of(0), 100);
    CHECK_EQ(tx_guard_max_power_of(1), 1);
    for (int b = 1; b <= 100; b++)
        CHECK_EQ(tx_guard_max_power_of(b), b);
    for (int b = 101; b < 256; b++)
        if (tx_guard_max_power_of(b) != TX_GUARD_MAX_POWER_DEFAULT)
            CHECK(!"a byte over 100 read as other than the default");
    for (int b = -300; b < 0; b++)
        if (tx_guard_max_power_of(b) != TX_GUARD_MAX_POWER_DEFAULT)
            CHECK(!"a negative byte read as other than the default");
    /* a bad word in RAM (never written by tx_guard_set_max_power) is never
       wider: the ceiling falls to 1 %, not to the default */
    for (int w = -5; w <= 300; w++) {
        if (w >= 1 && w <= 100)
            continue;
        max_pct = w;
        if (tx_guard_ceiling() != 1)
            CHECK(!"a bad Max TX Power word gave a ceiling over 1 %");
    }
    tx_guard_set_max_power(1);
    /* in force: the lower of it and the build's */
    for (int m = 1; m <= 100; m++) {
        tx_guard_set_max_power(m);
        CHECK_EQ(tx_guard_ceiling(), m < TX_GUARD_POWER_MAX_PCT ? m : TX_GUARD_POWER_MAX_PCT);
    }
}

/* two made-up power tables (MIN 1 5 10 25 50 100 TUNE), one rising, one not */
static const uint8_t table_up[8] = { 0x20, 0x30, 0x48, 0x58, 0x80, 0xA8, 0xE0, 0x60 };
static const uint8_t table_odd[8] = { 0x50, 0x40, 0x90, 0x30, 0xF0, 0x10, 0xFF, 0x60 };

static void power_never_above(void)
{
    const uint8_t *tables[2] = { table_up, table_odd };

    for (int m = 1; m <= 100; m++) {
        fresh(1);
        tx_guard_set_max_power(m);
        for (int pct = -10; pct <= 300; pct++) {
            if (tx_guard_power(pct) > tx_guard_ceiling() || tx_guard_power(pct) > m)
                CHECK(!"RF POWER above the ceiling");
        }
        for (int k = 0; k < 2; k++) {
            uint8_t cap = tx_guard_drive_of(tables[k], tx_guard_ceiling());

            for (int pct = -10; pct <= 300; pct++)
                if (tx_guard_drive_target(tables[k], pct, -1) > cap)
                    CHECK(!"the drive from RF POWER above the ceiling's");
            for (int hand = 0; hand <= 0x1FF; hand++)   /* "tx drive", expert */
                if (tx_guard_drive_target(tables[k], 50, hand) > cap)
                    CHECK(!"the drive by hand above the ceiling's");
        }
    }
    /* the default, 100 % (Bruce, 2026-12-24): RF POWER as asked, the
       table's own 100 % point at most */
    fresh(1);
    CHECK_EQ(tx_guard_power(100), 100);
    CHECK_EQ(tx_guard_drive_target(table_up, 100, -1), table_up[6]);
    CHECK_EQ(tx_guard_drive_target(table_up, 100, 0x1FF), table_up[6]);
    for (int pct = -10; pct <= 300; pct++)
        if (tx_guard_power(pct) > 100)
            CHECK(!"RF POWER above 100 % at the default");
    /* the operator's 1 % (SET > Function > Max TX Power 1 %): RF POWER
       100 % (stock's when none is saved) gives the 1 % point */
    fresh(1);
    CHECK_EQ(tx_guard_set_max_power(1), 0);
    CHECK_EQ(tx_guard_power(100), 1);
    CHECK_EQ(tx_guard_drive_target(table_up, 100, -1), table_up[1]);
    CHECK_EQ(tx_guard_drive_target(table_up, 100, 0xFF), table_up[1]);
    /* raised RF POWER, clamped: 1 % whatever is asked */
    for (int pct = 1; pct <= 100; pct++)
        CHECK_EQ(tx_guard_power(pct), 1);
    /* and the slew never climbs past it */
    {
        uint8_t d = table_up[0], to = tx_guard_drive_target(table_up, 100, -1);

        for (int k = 0; k < 300; k++)
            d = tx_guard_slew(d, to);
        CHECK_EQ(d, table_up[1]);
    }
    /* the ceiling lowered under a drive: the next step is down at once */
    fresh(1);
    tx_guard_set_max_power(10);
    {
        uint8_t hi = tx_guard_drive_target(table_up, 100, -1);

        tx_guard_set_max_power(1);
        CHECK_EQ(tx_guard_slew(hi, tx_guard_drive_target(table_up, 100, -1)), table_up[1]);
    }
    /* and from the default's 100 % drive to the operator's 1 % */
    fresh(1);
    {
        uint8_t hi = tx_guard_drive_target(table_up, 100, -1);

        CHECK_EQ(hi, table_up[6]);
        tx_guard_set_max_power(1);
        CHECK_EQ(tx_guard_slew(hi, tx_guard_drive_target(table_up, 100, -1)), table_up[1]);
    }
}

/* the settings' bytes, as tx_enable_load reads them */
static void load_bytes(void)
{
    struct settings s;

    memset(&s, 0, sizeof s);                    /* a reset: no file, the defaults */
    fresh(1);
    tx_guard_set_max_power(50);
    tx_enable_load(&s);
    CHECK_EQ(tx_guard_enabled(), 0);            /* Transmit OFF at every start */
    CHECK_EQ(tx_guard_max_power(), 100);        /* the default, 100 % (Bruce, 2026-12-24) */
    CHECK_EQ(tx_guard_ceiling(), 100);
    s.tx_max_pct = 1;                           /* the operator's 1 %, saved: kept */
    tx_guard_set_enabled(1);
    tx_enable_load(&s);
    CHECK_EQ(tx_guard_enabled(), 0);
    CHECK_EQ(tx_guard_max_power(), 1);
    CHECK_EQ(tx_guard_ceiling(), 1);
    CHECK_EQ(tx_guard_power(100), 1);
    s.tx_enable = TXG_SAVED_ON;                 /* left ON: OFF here, tx_enable_remember's to turn on */
    s.tx_max_pct = 25;
    tx_guard_set_enabled(1);                    /* ON before: a start puts it OFF */
    tx_enable_load(&s);
    CHECK_EQ(tx_guard_enabled(), 0);
    CHECK_EQ(tx_guard_max_power(), 25);
    tx_enable_remember(&s);                     /* ShackBox's start (Bruce, 2026-12-26): as left */
    CHECK_EQ(tx_guard_enabled(), 1);
    CHECK_EQ(tx_guard_max_power(), 25);
    s.tx_enable = 1;                            /* an older build's file: OFF */
    tx_enable_remember(&s);
    CHECK_EQ(tx_guard_enabled(), 0);
    s.tx_enable = 0xFF;                         /* damaged: OFF */
    s.tx_max_pct = 0xFF;                        /* damaged: the default, 100 % */
    tx_enable_load(&s);
    CHECK_EQ(tx_guard_enabled(), 0);
    CHECK_EQ(tx_guard_max_power(), TX_GUARD_MAX_POWER_DEFAULT);
    CHECK_EQ(tx_guard_max_power(), 100);
    CHECK_EQ((int)offsetof(struct settings, tx_enable), 344);
    CHECK_EQ((int)offsetof(struct settings, tx_max_pct), 345);
}

/* the menu rows: only the settings change, nothing keys */
static void menu_rows(void)
{
    struct settings s;
    char t[32];

    memset(&s, 0, sizeof s);
    fresh(0);
    tx_enable_text(t, sizeof t);
    CHECK_STR(t, "OFF");
    tx_enable_max_text(t, sizeof t);
    CHECK_STR(t, "100%");                       /* the default (Bruce, 2026-12-24) */
    tx_enable_toggle(&s);
    CHECK_EQ(s.tx_enable, TXG_SAVED_ON);
    CHECK_EQ(tx_guard_enabled(), 1);
    CHECK_EQ(tx_guard_keyed_now(), 0);          /* turned on: nothing keyed */
    CHECK_EQ(au.hour_n[TXG_SRC_ASKED] + au.hour_n[TXG_SRC_AUTO], 0);
    tx_enable_text(t, sizeof t);
    CHECK_STR(t, "ON");
    tx_enable_toggle(&s);
    CHECK_EQ(s.tx_enable, 0);
    CHECK_EQ(tx_guard_enabled(), 0);
    /* Max TX Power: 1 2 5 10 25 50 100, round; from the default 100 % the
       next is 1 % */
    {
        static const int want[] = { 1, 2, 5, 10, 25, 50, 100, 1, 2 };

        for (int i = 0; i < (int)(sizeof want / sizeof want[0]); i++) {
            tx_enable_next_max(&s);
            CHECK_EQ(s.tx_max_pct, want[i]);
            CHECK_EQ(tx_guard_max_power(), want[i]);
        }
    }
    tx_guard_set_max_power(50);
    tx_enable_max_text(t, sizeof t);
    if (TX_GUARD_POWER_MAX_PCT < 50) {
        char w[32];

        format(w, sizeof w, "50%% (%d%% max)", TX_GUARD_POWER_MAX_PCT);
        CHECK_STR(t, w);
    } else {
        CHECK_STR(t, "50%");
    }
    /* a ceiling under the setting is shown: the 4 m bench check's 1 % */
    CHECK_EQ(tx_guard_enabled(), 0);
    CHECK_EQ(tx_guard_bench4m(1, 1), 0);
    tx_enable_max_text(t, sizeof t);
    CHECK_STR(t, "50% (1% max)");
    tx_guard_bench4m(0, 1);
    tx_enable_max_text(t, sizeof t);
    CHECK_STR(t, "50%");
    CHECK_EQ(tx_guard_keyed_now(), 0);
}

/* The ALC's peak (upstream's alc_level, the SHARC's 6F word) under Max
 * TX Power: alc_peak() takes RF POWER through the ceiling. At the
 * operator's 1 % (the default until 2026-12-24, now 100 %, Bruce) no band
 * and no RF POWER gets a peak above 1 %'s on that band,
 * and RF POWER raised above the ceiling gives the ceiling's peak, never
 * more; at every ceiling the peak only rises with it (and the measured
 * gain table: the peak's RF, p31 (L / 1024)^2 mW, is at most ALC_INTO^2
 * over the ceiling's power, 100 mW a percent). */
/* Max TX Power (Batt): its byte, its row; the DC row shows the ceiling now */
static void menu_batt(void)
{
    static const uint8_t cal[4] = { 130, 118, 66, 59 }, want[] = { 1, 2, 5, 10, 25, 50, 1 };
    struct settings s;
    char t[32];

    if (TX_GUARD_POWER_MAX_PCT < 100)
        return;                         /* a TXCAP bench build: its cap is below */
    for (int b = 0; b < 256; b++) {
        fresh(0);
        memset(&s, 0, sizeof s);
        s.tx_max_batt_pct = (uint8_t)b;
        tx_guard_set_max_power_batt(7);
        tx_enable_load(&s);
        CHECK_EQ(tx_guard_max_power_batt(), b >= 1 && b <= 50 ? b : 50);
        CHECK_EQ(tx_guard_max_power(), 100);
        CHECK_EQ(tx_guard_enabled(), 0);
    }
    fresh(0);
    memset(&s, 0, sizeof s);
    tx_enable_load(&s);
    for (unsigned i = 0; i < sizeof want; i++) {
        tx_enable_next_batt(&s);
        CHECK_EQ(s.tx_max_batt_pct, want[i]);
        CHECK_EQ(tx_guard_max_power_batt(), want[i]);
        CHECK_EQ(s.tx_max_pct, 0);
        CHECK_EQ(s.tx_enable, 0);
    }
    /* on the battery the DC row says what is in force */
    fresh(0);
    CHECK_EQ(tx_guard_supply_cal(cal), 1);
    tx_guard_supply_feed(10, 1u << 16 | 700, 0, TXG_PWR_DC, 1, 0);
    tx_enable_max_text(t, sizeof t);
    CHECK_STR(t, "100%");
    tx_enable_batt_text(t, sizeof t);
    CHECK_STR(t, "50%");
    tx_guard_supply_feed(10, 2u << 16 | 420, 0, TXG_PWR_BATTERY, 2, 0);
    tx_enable_max_text(t, sizeof t);
    CHECK_STR(t, "100% (50% max)");
    tx_guard_set_max_power_batt(10);
    tx_enable_max_text(t, sizeof t);
    CHECK_STR(t, "100% (10% max)");
    tx_enable_batt_text(t, sizeof t);
    CHECK_STR(t, "10%");
    tx_guard_set_max_power(5);          /* an operator's low one is never loosened by the battery's */
    tx_enable_max_text(t, sizeof t);
    CHECK_STR(t, "5%");
    tx_enable_batt_text(t, sizeof t);
    CHECK_STR(t, "10% (5% max)");
    CHECK_EQ(tx_guard_ceiling(), 5);
    tx_guard_init();
}

/* TX Delay: every saved byte; each row changes its own band group only; Transmit untouched */
static void tx_delay(void)
{
    static const char *const text[] = { "OFF", "10 ms", "15 ms", "20 ms", "25 ms", "30 ms" };
    struct settings s, was;
    char t[16];

    for (int k = 0; k < 3; k++)
        for (int b = 0; b < 256; b++) {
            memset(&s, 0, sizeof s);
            s.tx_delay[k] = (uint8_t)b;
            for (int g = 0; g < TXG_DLY_N; g++)
                tx_guard_set_delay(g, 4);
            tx_enable_load(&s);
            for (int g = 0; g < TXG_DLY_N; g++) {
                int v = g / 2 != k ? 0 : g & 1 ? b >> 4 : b & 15;

                CHECK_EQ(tx_guard_delay_step(g), v <= 5 ? v : 0);
                CHECK_EQ(tx_enable_delay_of(&s, g), v <= 5 ? v : 0);
            }
            CHECK_EQ(tx_guard_enabled(), 0);
        }
    CHECK_EQ(tx_enable_delay_of(&s, -1), 0);
    CHECK_EQ(tx_enable_delay_of(&s, TXG_DLY_N), 0);
    for (int g = 0; g < TXG_DLY_N; g++) {
        memset(&s, 0, sizeof s);
        for (int o = 0; o < TXG_DLY_N; o++)
            s.tx_delay[o / 2] |= (uint8_t)(o == g ? 0 : (1 + o) << (o & 1 ? 4 : 0));
        tx_enable_load(&s);
        for (int n = 0; n <= 12; n++) {
            struct settings r = s;

            tx_enable_delay_text(g, t, sizeof t);
            CHECK_STR(t, text[n % 6]);
            for (int o = 0; o < TXG_DLY_N; o++) {
                CHECK_EQ(tx_guard_delay_step(o), o == g ? n % 6 : 1 + o);
                CHECK_EQ(tx_enable_delay_of(&s, o), o == g ? n % 6 : 1 + o);
            }
            was = s;
            tx_enable_next_delay(&s, g);
            memcpy(r.tx_delay, s.tx_delay, sizeof r.tx_delay);
            CHECK_EQ(memcmp(&r, &was, sizeof r) == 0, 0);   /* it did change */
            memcpy(r.tx_delay, was.tx_delay, sizeof r.tx_delay);
            CHECK_EQ(memcmp(&r, &was, sizeof r), 0);        /* and nothing else */
            CHECK_EQ(tx_guard_enabled(), 0);
        }
    }
    s.tx_delay[2] |= 0x30;              /* no group's: left as it is */
    was = s;
    tx_enable_next_delay(&s, -1);
    tx_enable_next_delay(&s, TXG_DLY_N);
    CHECK_EQ(memcmp(&s, &was, sizeof s), 0);
    /* a damaged nibble: OFF, and the next is 10 ms */
    memset(&s, 0xFF, sizeof s);
    tx_enable_load(&s);
    tx_enable_next_delay(&s, TXG_DLY_50);
    CHECK_EQ(s.tx_delay[0], 0x1F);
    CHECK_EQ(s.pad_j16, 0xFF);
    memset(&s, 0, sizeof s);
    tx_enable_load(&s);
    tx_guard_init();
}

static void alc_peak_capped(void)
{
    fresh(1);                           /* the default: 100 % */
    CHECK_EQ(tx_guard_ceiling(), 100);
    for (int band = 0; band < 29; band++)
        if (alc_peak(band, 300) != alc_level(band, 100))
            CHECK(!"RF POWER above 100 % not clamped to the 100 % peak");
    CHECK_EQ(tx_guard_set_max_power(1), 0);     /* the operator's 1 % */
    CHECK_EQ(tx_guard_ceiling(), 1);
    for (int band = -2; band <= 30; band++) {
        int one = alc_level(band, 1);

        for (int pct = -10; pct <= 300; pct++)
            if (alc_peak(band, pct) > one)
                CHECK(!"the ALC's peak above 1 %'s");
        CHECK_EQ(alc_peak(band, 100), one);     /* RF POWER 100 %, clamped to 1 % */
        CHECK_EQ(alc_peak(band, 1), one);
        if (band >= 0 && band < 29) {
            double mw = tx_p31[band] * (one / 1024.0) * (one / 1024.0);

            if (mw > 100.0 * 1.44 * 1.0001 && one > 256)  /* (ALC_INTO 1.2)^2 over 1 %'s 100 mW */
                CHECK(!"the 1 % peak's RF above 1 %'s, by the measured table");
        }
    }
    CHECK(alc_level(10, 100) > alc_peak(10, 100));      /* the cap did something */
    for (int m = 1; m <= 100; m++) {
        tx_guard_set_max_power(m);
        for (int band = 0; band < 29; band++) {
            int cap = alc_level(band, tx_guard_ceiling());

            for (int pct = -10; pct <= 300; pct += 7)
                if (alc_peak(band, pct) > cap)
                    CHECK(!"the ALC's peak above the ceiling's");
            if (alc_peak(band, 300) != cap)
                CHECK(!"RF POWER above the ceiling not clamped to it");
        }
    }
    fresh(1);
}

/* Upstream's keyer (va3bpf/Open705 9bd89ef): BK-IN keys from the paddle
 * (radio.c radio_key_poll -> tx_poll, TXG_SRC_KEY). tx_guard sees it and
 * can refuse it like every source: Transmit OFF first, PTT Lock, the
 * region hold, the test FPGA, the latches, the band plan; the operator's
 * own, so the automatic watchdog does not hold it, and the TOT does. */
static void bkin_key_guarded(void)
{
    fresh(0);
    CHECK_EQ(tx_guard_may_key(TXG_SRC_KEY, MHZ(7.03), RADIO_CW, 0), TXG_TX_OFF);
    fresh(1);
    CHECK_EQ(tx_guard_may_key(TXG_SRC_KEY, MHZ(7.03), RADIO_CW, 0), TXG_OK);
    CHECK_EQ(tx_guard_may_key(TXG_SRC_KEY, MHZ(7.5), RADIO_CW, 0), TXG_OUT_OF_BAND);
    tx_guard_set_ptt_lock(1);           /* on at every power-on: the paddle held as the PTTs */
    CHECK_EQ(tx_guard_may_key(TXG_SRC_KEY, MHZ(7.03), RADIO_CW, 0), TXG_PTT_LOCK);
    tx_guard_set_ptt_lock(0);
    tx_guard_hold(TXG_HOLD_WAIT);
    CHECK_EQ(tx_guard_may_key(TXG_SRC_KEY, MHZ(7.03), RADIO_CW, 0), TXG_REGION);
    tx_guard_hold(TXG_HOLD_NONE);
    tx_guard_test_fpga(1);
    CHECK_EQ(tx_guard_may_key(TXG_SRC_KEY, MHZ(7.03), RADIO_CW, 0), TXG_TEST_FPGA);
    tx_guard_test_fpga(0);
    CHECK(!TXG_SRC_AUTOMATIC(TXG_SRC_KEY));
    tx_guard_clock(3600000);            /* an hour with no touch: not the paddle's limit */
    CHECK_EQ(tx_guard_may_key(TXG_SRC_KEY, MHZ(7.03), RADIO_CW, 0), TXG_OK);
    tx_guard_keyed(1);
    CHECK_EQ(tx_guard_elapse(tx_guard_tot_min() * 60000u - 1), TXG_OK);
    CHECK_EQ(tx_guard_elapse(2), TXG_TIME_OUT);     /* the TOT holds it */
    tx_guard_keyed(0);
    fresh(1);
    tx_guard_set_enabled(0);            /* turned OFF: refused again at once */
    CHECK_EQ(tx_guard_may_key(TXG_SRC_KEY, MHZ(7.03), RADIO_CW, 0), TXG_TX_OFF);
}

/* VOX (#118): the microphone's speech keys (drivers/vox.c -> radio.c
 * tx_poll, TXG_SRC_VOX). tx_guard sees it like every source: Transmit
 * OFF first, PTT Lock (it is the microphone's), the region hold, the test
 * FPGA, the latches, the band plan; the operator's own (a person talking),
 * so the automatic watchdog does not hold it, and the TOT does. Voice
 * modes only: SSB (DSB too), AM, FM; never a data mode (@digital), CW,
 * RTTY, WFM, the DV modes or FreeDV (TXG_VOX_MODE). */
static void vox_guarded(void)
{
    static const int not_voice[] = { RADIO_CW, RADIO_CWR, RADIO_RTTY, RADIO_WFM, RADIO_DV, RADIO_DMR,
                                     RADIO_YSF, RADIO_P25, RADIO_M17, RADIO_NXDN48, RADIO_NXDN96, RADIO_FDV };

    fresh(0);
    CHECK_EQ(tx_guard_may_key(TXG_SRC_VOX, MHZ(146.52), RADIO_FM, 0), TXG_TX_OFF);
    fresh(1);
    CHECK_EQ(tx_guard_may_key(TXG_SRC_VOX, MHZ(146.52), RADIO_FM, 0), TXG_OK);
    CHECK_EQ(tx_guard_may_key(TXG_SRC_VOX, MHZ(14.2), RADIO_USB, 0), TXG_OK);
    CHECK_EQ(tx_guard_may_key(TXG_SRC_VOX, MHZ(7.2), RADIO_LSB, 0), TXG_OK);
    CHECK_EQ(tx_guard_may_key(TXG_SRC_VOX, MHZ(29.0), RADIO_AM, 0), TXG_OK);
    CHECK_EQ(tx_guard_may_key(TXG_SRC_VOX, MHZ(151.0), RADIO_FM, 0), TXG_OUT_OF_BAND);
    /* the data modes: refused, in every mode, before the band plan */
    CHECK_EQ(tx_guard_may_key(TXG_SRC_VOX, MHZ(14.074), RADIO_USB, 1), TXG_VOX_MODE);
    CHECK_EQ(tx_guard_may_key(TXG_SRC_VOX, MHZ(144.39), RADIO_FM, 1), TXG_VOX_MODE);
    CHECK_EQ(tx_guard_may_key(TXG_SRC_VOX, MHZ(151.0), RADIO_FM, 1), TXG_VOX_MODE);
    for (int i = 0; i < (int)(sizeof not_voice / sizeof not_voice[0]); i++) {
        CHECK_EQ(tx_guard_may_key(TXG_SRC_VOX, MHZ(14.2), not_voice[i], 0),
                 not_voice[i] == RADIO_FDV ? TXG_LOCKED : TXG_VOX_MODE);
        CHECK(!tx_guard_vox_mode(not_voice[i], 0));
    }
    CHECK(tx_guard_vox_mode(RADIO_LSB, 0) && tx_guard_vox_mode(RADIO_USB, 0));
    CHECK(tx_guard_vox_mode(RADIO_AM, 0) && tx_guard_vox_mode(RADIO_FM, 0));
    CHECK(!tx_guard_vox_mode(RADIO_USB, 1) && !tx_guard_vox_mode(RADIO_FM, 1));
    CHECK(!tx_guard_vox_mode(-1, 0) && !tx_guard_vox_mode(RADIO_MODES, 0));
    /* the mode rule is VOX's alone: the mic PTT keys CW and data as before */
    CHECK_EQ(tx_guard_may_key(TXG_SRC_MIC, MHZ(14.074), RADIO_USB, 1), TXG_OK);
    CHECK_EQ(tx_guard_may_key(TXG_SRC_MIC, MHZ(7.03), RADIO_CW, 0), TXG_OK);
    CHECK_STR(tx_guard_why_text(TXG_VOX_MODE), "VOX: voice modes only");
    tx_guard_set_ptt_lock(1);           /* the microphone's: held as the PTTs */
    CHECK_EQ(tx_guard_may_key(TXG_SRC_VOX, MHZ(146.52), RADIO_FM, 0), TXG_PTT_LOCK);
    tx_guard_set_ptt_lock(0);
    tx_guard_hold(TXG_HOLD_WAIT);
    CHECK_EQ(tx_guard_may_key(TXG_SRC_VOX, MHZ(146.52), RADIO_FM, 0), TXG_REGION);
    tx_guard_hold(TXG_HOLD_NONE);
    tx_guard_test_fpga(1);
    CHECK_EQ(tx_guard_may_key(TXG_SRC_VOX, MHZ(146.52), RADIO_FM, 0), TXG_TEST_FPGA);
    tx_guard_test_fpga(0);
    tx_guard_set_rx_page(1);
    CHECK_EQ(tx_guard_may_key(TXG_SRC_VOX, MHZ(146.52), RADIO_FM, 0), TXG_RX_PAGE);
    tx_guard_set_rx_page(0);
    tx_guard_set_rx_only(1);            /* ISB */
    CHECK_EQ(tx_guard_may_key(TXG_SRC_VOX, MHZ(14.2), RADIO_USB, 0), TXG_RX_ONLY);
    tx_guard_set_rx_only(0);
    CHECK(!TXG_SRC_AUTOMATIC(TXG_SRC_VOX));
    CHECK_EQ(tx_guard_rules[TXG_SRC_VOX].key_s, 0);     /* the TOT alone, as the mic PTT */
    tx_guard_clock(3600000);            /* an hour with no touch: speech, not the watchdog's */
    CHECK_EQ(tx_guard_may_key(TXG_SRC_VOX, MHZ(146.52), RADIO_FM, 0), TXG_OK);
    tx_guard_keyed(1);
    CHECK_EQ(tx_guard_keyed_src(), TXG_SRC_VOX);
    CHECK_EQ(tx_guard_elapse(tx_guard_tot_min() * 60000u - 1), TXG_OK);
    CHECK_EQ(tx_guard_elapse(2), TXG_TIME_OUT);     /* the TOT cuts it */
    tx_guard_keyed(0);
    fresh(1);
    tx_guard_set_enabled(0);            /* turned OFF: refused again at once */
    CHECK_EQ(tx_guard_may_key(TXG_SRC_VOX, MHZ(146.52), RADIO_FM, 0), TXG_TX_OFF);
}

/* SET > Function > Auto TX minutes (#109 A2, Bruce 2026-12-23): a touch
 * steps 1 2 3 5 10 15 20 30 45 60, round; the value is tx_guard's at once
 * and the byte saved; at the next start the byte is put back; files
 * without it (0) and bytes out of range start at the default, OFF */
static void auto_tx_minutes(void)
{
    static const int steps[] = { 1, 2, 3, 5, 10, 15, 20, 30, 45, 60, 0, 1 };
    struct settings s, saved;
    char t[32];

    memset(&s, 0, sizeof s);                    /* a new card / an older file: the byte reads 0 */
    fresh(1);
    tx_guard_set_auto_min(33);                  /* whatever was set before the start */
    tx_enable_load(&s);
    CHECK_EQ(tx_guard_auto_min(), TX_GUARD_AUTO_MIN_DEFAULT);
    CHECK_EQ(TX_GUARD_AUTO_MIN_DEFAULT, 0);
    tx_enable_auto_text(t, sizeof t);
    CHECK_STR(t, "OFF");
    tx_guard_set_enabled(1);
    for (int i = 0; i < (int)(sizeof steps / sizeof steps[0]); i++) {
        tx_enable_next_auto(&s);
        CHECK_EQ(tx_guard_auto_min(), steps[i]);
        CHECK_EQ(s.tx_auto_min, steps[i]);
    }
    CHECK_EQ(tx_guard_keyed_now(), 0);          /* a value only: nothing keyed */
    CHECK_EQ(tx_guard_enabled(), 1);            /* nor Transmit changed */
    /* stepped to 60, saved; the next start reads 60 back (and Transmit OFF) */
    for (int i = 0; i < 20 && tx_guard_auto_min() != 60; i++)
        tx_enable_next_auto(&s);
    CHECK_EQ(s.tx_auto_min, 60);
    saved = s;
    fresh(1);
    CHECK_EQ(tx_guard_auto_min(), TX_GUARD_AUTO_MIN_DEFAULT);
    tx_enable_load(&saved);
    CHECK_EQ(tx_guard_auto_min(), 60);
    CHECK_EQ(tx_guard_enabled(), 0);
    tx_enable_auto_text(t, sizeof t);
    CHECK_STR(t, "60 min");
    /* the watchdog itself follows it: 59 min with no touch still keys an
       automatic source, 60 does not */
    fresh(1);
    tx_enable_load(&saved);
    tx_guard_set_enabled(1);
    tx_guard_operator();
    tx_guard_clock(0);
    tx_guard_clock(59 * 60000u);
    CHECK_EQ(tx_guard_may_key(TXG_SRC_BEACON, MHZ(144.39), RADIO_FM, 0), TXG_OK);
    tx_guard_clock(60 * 60000u);
    CHECK_EQ(tx_guard_may_key(TXG_SRC_BEACON, MHZ(144.39), RADIO_FM, 0), TXG_NO_OPERATOR);
    /* damaged or out-of-range bytes: the default, never more than 60 */
    for (int b = 0; b < 256; b++) {
        s.tx_auto_min = (uint8_t)b;
        tx_enable_load(&s);
        CHECK_EQ(tx_guard_auto_min(), b >= 1 && b <= 60 ? b : 0);
        CHECK_EQ(tx_enable_auto_of(b), b >= 1 && b <= 60 ? b : 0);
    }
    CHECK_EQ((int)offsetof(struct settings, tx_auto_min), 346);
}

/* the hand-over to an app (#109 A1, Bruce 2026-12-23): Transmit ON and
 * TX on Test FPGA as ShackBox had them go with it, in RAM only, for that
 * one start; the app's kit start (apps/kit/app_kit.c card_ready, then its
 * test FPGA started: tx_guard_test_fpga(1)) played here. A power-on and a
 * hand-over without them: OFF and refused. */
static int app_start(struct handover *h, const struct settings *s)
{
    int carried;

    tx_guard_init();                    /* a new program: tx_guard's statics as at power-on */
    tx_guard_set_ptt_lock(0);
    carried = handover_tx_take(h);      /* card_ready's tx_carried */
    tx_enable_load_carried(s, carried);
    return carried;
}

static void app_fpga(int carried)
{
    tx_guard_test_fpga(1);              /* dsp_task: on our FPGA, refused again */
    tx_enable_fpga_carried(carried);
}

static void handover_carry(void)
{
    struct handover h, got;
    struct settings s;
    int carried;

    memset(&s, 0, sizeof s);
    s.tx_max_pct = 10;
    /* ShackBox: Transmit ON, on the test FPGA, allowed by the operator */
    fresh(1);
    tx_guard_test_fpga(1);
    CHECK_EQ(tx_guard_test_fpga_allow(1), 0);
    CHECK_EQ(tx_enable_carry(), TX_CARRY_ON | TX_CARRY_FPGA);
    CHECK_EQ(handover_put(&h, MHZ(14.074), RADIO_USB + 1, 0, "XARA.BIN", 0), 0);
    CHECK_EQ(handover_set_tx(&h, tx_enable_carry()), 0);
    /* the app: both, and transmit asked for keys as in ShackBox */
    carried = app_start(&h, &s);
    CHECK_EQ(tx_guard_enabled(), 1);
    CHECK_EQ(tx_guard_max_power(), 10);         /* the file's, as always */
    app_fpga(carried);
    CHECK_EQ(tx_guard_test_fpga_state(), TXG_FPGA_ALLOWED);
    CHECK_EQ(tx_guard_may_key(TXG_SRC_MIC, MHZ(146.52), RADIO_FM, 0), TXG_OK);
    CHECK_EQ(tx_guard_may_key(TXG_SRC_ASKED, MHZ(146.52), RADIO_FM, 0), TXG_NO_OPERATOR);    /* no hand in the app yet */
    tx_guard_operator();
    CHECK_EQ(tx_guard_may_key(TXG_SRC_ASKED, MHZ(146.52), RADIO_FM, 0), TXG_OK);
    /* taken once: the same block at a second start of the app: OFF, refused */
    CHECK_EQ(handover_peek(&h, &got), 1);       /* the rest kept for ShackBox's way back */
    CHECK_EQ(got.tx, 0);
    carried = app_start(&h, &s);
    CHECK_EQ(carried, 0);
    CHECK_EQ(tx_guard_enabled(), 0);
    app_fpga(carried);
    CHECK_EQ(tx_guard_test_fpga_state(), TXG_FPGA_REFUSED);
    CHECK_EQ(tx_guard_may_key(TXG_SRC_ASKED, MHZ(146.52), RADIO_FM, 0), TXG_TX_OFF);

    /* ShackBox with Transmit ON on stock's FPGA: ON only; the app's test
       FPGA (another choice) is refused */
    fresh(1);
    CHECK_EQ(tx_enable_carry(), TX_CARRY_ON);
    CHECK_EQ(handover_put(&h, MHZ(14.074), RADIO_USB + 1, 0, "XARA.BIN", 0), 0);
    CHECK_EQ(handover_set_tx(&h, tx_enable_carry()), 0);
    carried = app_start(&h, &s);
    CHECK_EQ(tx_guard_enabled(), 1);
    app_fpga(carried);
    CHECK_EQ(tx_guard_test_fpga_state(), TXG_FPGA_REFUSED);
    CHECK_EQ(tx_guard_may_key(TXG_SRC_ASKED, MHZ(146.52), RADIO_FM, 0), TXG_TEST_FPGA);

    /* ShackBox with Transmit OFF and the test FPGA refused: nothing carried */
    fresh(0);
    tx_guard_test_fpga(1);
    CHECK_EQ(tx_enable_carry(), 0);
    CHECK_EQ(handover_put(&h, MHZ(14.074), RADIO_USB + 1, 0, "XARA.BIN", 0), 0);
    CHECK_EQ(handover_set_tx(&h, tx_enable_carry()), 0);
    carried = app_start(&h, &s);
    CHECK_EQ(carried, 0);
    CHECK_EQ(tx_guard_enabled(), 0);
    app_fpga(carried);
    CHECK_EQ(tx_guard_test_fpga_state(), TXG_FPGA_REFUSED);

    /* a hand-over without the values (an older ShackBox: the byte 0) */
    fresh(1);
    CHECK_EQ(handover_put(&h, MHZ(14.074), RADIO_USB + 1, 0, "XARA.BIN", 0), 0);
    app_start(&h, &s);
    CHECK_EQ(tx_guard_enabled(), 0);

    /* a power-on: whatever RAM holds is no hand-over: OFF, refused */
    memset(&h, 0xFF, sizeof h);
    carried = app_start(&h, &s);
    CHECK_EQ(carried, 0);
    CHECK_EQ(tx_guard_enabled(), 0);
    app_fpga(carried);
    CHECK_EQ(tx_guard_test_fpga_state(), TXG_FPGA_REFUSED);
    /* ... nor one with a valid look but a damaged CRC */
    fresh(1);
    CHECK_EQ(handover_put(&h, MHZ(14.074), RADIO_USB + 1, 0, "XARA.BIN", 0), 0);
    h.tx = TX_CARRY_ON | TX_CARRY_FPGA;         /* written round handover_set_tx: the CRC is the old one */
    app_start(&h, &s);
    CHECK_EQ(tx_guard_enabled(), 0);
    /* the carried allowance needs the test FPGA running in the app */
    fresh(1);
    CHECK_EQ(tx_enable_fpga_carried(TX_CARRY_FPGA), 0);
    CHECK_EQ(tx_guard_test_fpga_state(), TXG_FPGA_STOCK);
    CHECK_EQ(TX_CARRY_ON, HANDOVER_TX_ON);
    CHECK_EQ(TX_CARRY_FPGA, HANDOVER_TX_FPGA);
    CHECK_EQ(TX_CARRY_CP, HANDOVER_TX_CP);

    /* on a code plug channel in ShackBox: Transmit is carried ON only into
       an app that has been told of the channel (app/cp_kit.c cp_kit_load,
       here tx_guard_cp_put; tests/test_cp_kit.c), and it is held to it */
    {
        struct tx_guard_cp_ch c = { .hz = MHZ(146.58), .mode = RADIO_FM, .rx_only = 1 };

        fresh(1);
        CHECK_EQ(tx_enable_carry() & TX_CARRY_CP, 0);
        tx_guard_cp_put(&c);
        CHECK_EQ(tx_enable_carry(), TX_CARRY_ON | TX_CARRY_CP);
        CHECK_EQ(handover_put(&h, MHZ(146.58), RADIO_FM + 1, 0, "XARA.BIN", 0), 0);
        CHECK_EQ(handover_set_tx(&h, tx_enable_carry()), 0);
        fresh(0);
        tx_guard_cp_put(&c);
        tx_guard_set_dial(MHZ(146.58));
        tx_enable_load_carried(&s, handover_tx_take(&h));
        CHECK_EQ(tx_guard_enabled(), 1);
        CHECK_EQ(tx_guard_may_key(TXG_SRC_ASKED, MHZ(146.58), RADIO_FM, 0), TXG_CP_RX_ONLY);
        tx_guard_set_dial(MHZ(146.52));         /* off it, his settings not back yet, then back */
        CHECK_EQ(tx_guard_may_key(TXG_SRC_ASKED, MHZ(146.52), RADIO_FM, 0), TXG_CP_WAIT);
        tx_guard_cp_left();
        CHECK_EQ(tx_guard_may_key(TXG_SRC_ASKED, MHZ(146.52), RADIO_FM, 0), TXG_OK);
        /* the app not told of it (the block lost): a plain frequency there,
           a receive-only one too: Transmit OFF */
        CHECK_EQ(handover_put(&h, MHZ(146.58), RADIO_FM + 1, 0, "XARA.BIN", 0), 0);
        CHECK_EQ(handover_set_tx(&h, TX_CARRY_ON | TX_CARRY_CP), 0);
        app_start(&h, &s);
        CHECK_EQ(tx_guard_enabled(), 0);
        CHECK_EQ(tx_guard_may_key(TXG_SRC_ASKED, MHZ(146.58), RADIO_FM, 0), TXG_TX_OFF);
        CHECK_EQ(handover_put(&h, MHZ(146.58), RADIO_FM + 1, 0, "XARA.BIN", 0), 0);
        CHECK_EQ(handover_set_tx(&h, TX_CARRY_ON), 0);  /* on the VFO: as ever */
        app_start(&h, &s);
        CHECK_EQ(tx_guard_enabled(), 1);
        tx_guard_operator();
        tx_guard_set_dial(MHZ(146.52));
        CHECK_EQ(tx_guard_may_key(TXG_SRC_ASKED, MHZ(146.52), RADIO_FM, 0), TXG_OK);
        /* ShackBox's own start, whatever was before: OFF */
        tx_enable_load(&s);
        CHECK_EQ(tx_guard_enabled(), 0);
    }
}

int main(void)
{
    menu_batt();
    power_on();
    refused_while_off();
    allowed_when_on();
    switched_off_while_keyed();
    switch_values();
    ceiling_values();
    power_never_above();
    alc_peak_capped();
    tx_delay();
    load_bytes();
    menu_rows();
    bkin_key_guarded();
    vox_guarded();
    handover_carry();
    auto_tx_minutes();
    return check_done("test_tx_enable");
}
