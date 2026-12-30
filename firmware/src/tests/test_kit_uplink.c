/* apps/kit/kit_uplink.c: a satellite's uplink for a card app, with the real
 * tx_guard, SPLIT and tones. Nothing goes out while the page has no uplink
 * on; locked, nothing at all; unlocked for the bench, 1 % and only near the
 * satellite's uplink; and when the page's task stops, held. */
#include <stdarg.h>
#include <stdio.h>
#include "host.h"
#include "radio.h"
#include "../apps/kit/kit_uplink.c"

struct radio_tx_state radio_tx;
volatile int radio_tx_away;
struct tone_cfg radio_tone = { TONE_TSQL, 5, TONE_DCS_DEFAULT, 0 };
static int local = 1;
int remote_local(void) { return local; }
void say(const char *f, ...) { (void)f; }
int same_text(const char *a, const char *b)
{
    while (*a && *a == *b)
        a++, b++;
    return *a == *b;
}

static struct kit_uplink so50 = { 436795000, 145850000, 145850000, 12350, KIT_FM, 670 };
static struct kit_uplink rs44 = { 435640000, 145965000, 145965000, 37350, KIT_LSB, 0 };

static int key(uint32_t hz, int mode)
{
    return tx_guard_may_key(TXG_SRC_MIC, hz, mode, 0);
}

static void command(const char *w)
{
    char a[12], *v[1] = { a };
    int k = 0;

    for (; w[k]; k++)
        a[k] = w[k];
    a[k] = 0;
    CHECK_EQ(kit_uplink_cmd(1, v), 0);
}

static void fresh(void)
{
    tx_guard_init();
    tx_guard_set_enabled(TXG_ENABLE_ON);
    tx_guard_set_max_power(100);
    txfreq_init();
    mode_now = tone_now = -1;
    radio_tx.on = 0;
    unlocked = 0;
    kit_uplink_hold();
}

static void held(void)
{
    fresh();
    CHECK(kit_uplink_locked());                 /* as shipped */
    CHECK_EQ(key(436795000, RADIO_FM), TXG_SAT);        /* the downlink on the dial: never keyed */
    CHECK_EQ(key(145850000, RADIO_FM), TXG_SAT);
    CHECK_EQ(kit_uplink_set(&so50), KIT_UP_LOCKED);
    CHECK_EQ(txfreq_split_hz(), 145850000u);    /* shown */
    CHECK_EQ(key(145850000, RADIO_FM), TXG_SAT);
    local = 0;
    command("unlock");                          /* over Wi-Fi: no */
    CHECK(kit_uplink_locked());
    local = 1;
}

static void fm(void)
{
    uint32_t tx;

    fresh();
    command("unlock");
    CHECK_EQ(tx_guard_sat_how(), TXG_SAT_HOLD);
    CHECK_EQ(kit_uplink_set(&so50), KIT_UP_ON);
    CHECK_EQ(txfreq_plan(TXG_SRC_MIC, RADIO_FM, so50.down_hz, so50.down_hz, 0, &tx), TXF_OK);
    CHECK_EQ(tx, 145850000u);
    CHECK_EQ(txfreq_tx_mode(RADIO_FM, so50.down_hz, tx), RADIO_FM);
    CHECK_EQ(radio_tone.mode, TONE_TONE);
    CHECK_EQ(tone_ctcss_dhz[radio_tone.ctcss], 670);
    CHECK_EQ(key(tx, RADIO_FM), TXG_OK);
    CHECK_EQ(tx_guard_ceiling(), 1);            /* the bench's */
    CHECK_EQ(key(so50.down_hz, RADIO_FM), TXG_SAT_OUT);
    CHECK_EQ(key(146520000, RADIO_FM), TXG_SAT_OUT);
    so50.tone_dhz = 744;                        /* the one that switches it on */
    CHECK_EQ(kit_uplink_set(&so50), KIT_UP_ON);
    CHECK_EQ(tone_ctcss_dhz[radio_tone.ctcss], 744);
    so50.tone_dhz = 675;
    CHECK_EQ(kit_uplink_set(&so50), KIT_UP_TONE);
    CHECK_EQ(key(tx, RADIO_FM), TXG_SAT);
    so50.tone_dhz = 670;
    CHECK_EQ(kit_uplink_set(&so50), KIT_UP_ON);
    command("lock");
    CHECK_EQ(key(tx, RADIO_FM), TXG_SAT);
}

static void inverting(void)
{
    uint32_t tx;

    fresh();
    command("unlock");
    CHECK_EQ(kit_uplink_set(&rs44), KIT_UP_ON);
    CHECK_EQ(txfreq_plan(TXG_SRC_MIC, RADIO_USB, rs44.down_hz, rs44.down_hz, 0, &tx), TXF_OK);
    CHECK_EQ(txfreq_tx_mode(RADIO_USB, rs44.down_hz, tx), RADIO_LSB);
    CHECK_EQ(radio_tone.mode, TONE_OFF);
    CHECK_EQ(key(tx, RADIO_LSB), TXG_OK);
}

static void refused(void)
{
    struct kit_uplink u = so50;

    fresh();
    command("unlock");
    u.hz = u.centre_hz = 144490000;             /* 2 m, not a satellite's segment */
    CHECK_EQ(kit_uplink_set(&u), KIT_UP_SEGMENT);
    CHECK_EQ(key(144490000, RADIO_FM), TXG_SAT);
    u = so50;
    u.hz += 20000;                              /* farther from it than any Doppler */
    CHECK_EQ(kit_uplink_set(&u), KIT_UP_SEGMENT);
    u = so50;
    u.half_hz = 5000000;
    CHECK_EQ(kit_uplink_set(&u), KIT_UP_SEGMENT);
    u = so50;
    u.down_hz = 29400000;                       /* AO-7's 10 m downlink */
    CHECK_EQ(kit_uplink_set(&u), KIT_UP_PAIR);
    CHECK_EQ(key(145850000, RADIO_FM), TXG_SAT);
    u = so50;
    u.hz = u.centre_hz = 145990000;             /* the ISS repeater's, at a US radio */
    CHECK_EQ(kit_uplink_set(&u), KIT_UP_ON);
    CHECK_EQ(key(145990000, RADIO_FM), TXG_OK);
    CHECK_EQ(tx_guard_sat_segment(145799999), 0);
    CHECK_EQ(tx_guard_sat_segment(145800000), 1);
    CHECK_EQ(tx_guard_sat_segment(438000000), 1);
    CHECK_EQ(tx_guard_sat_segment(438000001), 0);
    CHECK_EQ(tx_guard_sat_segment(434999999), 0);
}

static void on_the_air(void)
{
    struct kit_uplink u = so50;
    uint32_t was;

    fresh();
    command("unlock");
    CHECK_EQ(kit_uplink_set(&u), KIT_UP_ON);
    was = txfreq_split_hz();
    radio_tx.on = 1;
    u.hz -= 300;                                /* Doppler goes on; this over does not move */
    for (int i = 0; i < 40; i++) {              /* 10 s of it */
        tx_guard_clock(250);
        CHECK_EQ(tx_guard_freq(was, RADIO_FM, 0), TXG_OK);
        CHECK_EQ(kit_uplink_set(&u), KIT_UP_ON);
        CHECK_EQ(txfreq_split_hz(), was);
    }
    tx_guard_clock(TX_GUARD_SAT_MS - 1);        /* the page's task has stopped */
    CHECK_EQ(tx_guard_freq(was, RADIO_FM, 0), TXG_OK);
    tx_guard_clock(1);
    CHECK_EQ(tx_guard_freq(was, RADIO_FM, 0), TXG_SAT);         /* radio.c cuts it */
    CHECK_EQ(kit_uplink_set(&u), KIT_UP_ON);    /* and it does not come back in this over */
    CHECK_EQ(tx_guard_freq(was, RADIO_FM, 0), TXG_SAT);
    radio_tx.on = 0;
    CHECK_EQ(kit_uplink_set(&u), KIT_UP_ON);
    CHECK_EQ(txfreq_split_hz(), was - 300);
    CHECK_EQ(key(was - 300, RADIO_FM), TXG_OK);
    tx_guard_set_enabled(0);                    /* Transmit OFF is over all of it */
    CHECK_EQ(key(was - 300, RADIO_FM), TXG_TX_OFF);
}

/* the key-up's first moments, the radio on its way to the uplink and
 * radio_tx.on still 0: the page's turn moves nothing and holds nothing */
static void on_the_way(void)
{
    struct kit_uplink u = rs44;

    fresh();
    command("unlock");
    CHECK_EQ(kit_uplink_set(&u), KIT_UP_ON);
    radio_tx_away = 1;
    CHECK(kit_uplink_sending());
    u.mode = KIT_USB;
    u.hz += 500;
    CHECK_EQ(kit_uplink_set(&u), KIT_UP_ON);
    CHECK_EQ(txfreq_split_hz(), rs44.hz);
    CHECK_EQ(txfreq_tx_mode(RADIO_USB, rs44.down_hz, rs44.hz), RADIO_LSB);
    CHECK_EQ(key(rs44.hz, RADIO_LSB), TXG_OK);
    radio_tx_away = 0;
    CHECK(!kit_uplink_sending());
}

static void guard(void)
{
    fresh();
    tx_guard_sat(TXG_SAT_ON, 146000000, 145000000, 10);
    CHECK_EQ(tx_guard_sat_how(), TXG_SAT_HOLD);
    tx_guard_sat(TXG_SAT_ON, 145000000, 146000000, 0);
    CHECK_EQ(tx_guard_sat_how(), TXG_SAT_HOLD);
    tx_guard_sat(TXG_SAT_ON, 145000000, 146000000, 10);
    CHECK_EQ(tx_guard_ceiling(), 10);
    CHECK_EQ(tx_guard_sweep_ceiling() <= 10, 1);
    tx_guard_sat(TXG_SAT_NONE, 0, 0, 0);
    CHECK_EQ(key(146520000, RADIO_FM), TXG_OK); /* no page: as ever */
    CHECK(tx_guard_ceiling() > 10 || tx_guard_ceiling() == TX_GUARD_BATT_MAX_PCT);
}

int main(void)
{
    held();
    fm();
    inverting();
    refused();
    on_the_air();
    on_the_way();
    guard();
    return check_done("test_kit_uplink");
}
