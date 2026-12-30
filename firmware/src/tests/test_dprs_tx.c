/* dprs_tx: our own position in D-STAR's slow data (#170). The line
 * (modes/dprs.c dprs_make) against the reader (dprs_gpsa); the choice and
 * its lock (app/dprs_tx.c); then dv_dstar transmits (as the voc task runs
 * it) and our own receiver reads the place back from the air samples, with
 * and without a TX message. OFF, locked, no fix, a hotspot key-up: every
 * slow data byte as before. Places are made up. */
#include <stdio.h>
#include "host.h"
#include "lib.h"
#include "modes.h"
#include "dstar.h"
#include "dstar_core.h"
#include "dv_call.h"
#include "dv_feed.h"
#include "gps.h"
#include "settings.h"
#include "call_rx.h"
#include "../app/dprs_tx.h"
#include "../app/dv_set.h"

#define TAIL_N (LINK_AUDIO_RATE * 2)
#define MIC_MAX (LINK_AUDIO_RATE * 3)
#define AIR_N  ((MIC_MAX + TAIL_N) * LINK_TX_PER)

struct dv_rx_seen dv_rx_seen;
struct gps_state gps;

/* the receiver a minute on, with a good fix or none */
static void fix(int on)
{
    static uint32_t now;

    now += 60000;
    gps.fix = on;
    gps.fix_type = on ? 3 : 1;
    gps.sats = on ? 9 : 0;
    gps_place_step(&gps, now);
}

/* only a good fix is sent, the last one for up to 30 s, never a bad one's place */
static void good_fix(void)
{
    struct gps_state g;
    int32_t la, lo;

    memset(&g, 0, sizeof g);
    g.on = g.fix = 1;
    g.fix_type = 2;
    g.sats = 3;
    CHECK(!gps_good(&g));                       /* 3 satellites, 2D: 60 km off on the radio */
    g.sats = 10;
    CHECK(!gps_good(&g));
    g.fix_type = 3;
    g.sats = GPS_GOOD_SATS - 1;
    CHECK(!gps_good(&g));
    g.sats = GPS_GOOD_SATS;
    CHECK(gps_good(&g));
    g.fix = 0;
    CHECK(!gps_good(&g));

    fix(0);
    gps.place_ms = 0;
    gps.fix = 1, gps.fix_type = 3, gps.sats = 7;
    gps_place_step(&gps, 1000);
    CHECK(!gps_place(&la, &lo) && la == gps.lat_e6 && lo == gps.lon_e6);
    gps.fix_type = 2, gps.sats = 3;             /* the next second: a bad one, elsewhere */
    gps.lat_e6 += 500000;
    gps_place_step(&gps, 2000);
    CHECK(gps_place(&la, &lo));
    CHECK(!gps_place_held(&la, &lo) && la == gps.lat_e6 - 500000);
    gps_place_step(&gps, 31000);
    CHECK(!gps_place_held(&la, &lo));
    gps_place_step(&gps, 31001);
    CHECK(gps_place_held(&la, &lo));            /* 30 s: too old */
    gps.lat_e6 -= 500000;
    gps.fix_type = 3, gps.sats = 7;
    gps_place_step(&gps, 40000);
    gps_place_age(&gps, 42500);                 /* nothing more from it */
    CHECK(!gps_place(&la, &lo));
    gps_place_age(&gps, 42501);
    CHECK(gps_place(&la, &lo) && !gps_place_held(&la, &lo));
    gps_place_age(&gps, 70001);
    CHECK(gps_place_held(&la, &lo));
}
static struct settings saved;
static int16_t air[AIR_N], other[AIR_N];
static char heard[64];

void settings_get(struct settings *s) { *s = saved; }
void settings_set(const struct settings *s) { saved = *s; }
int call_rx_post(int type, const uint8_t *p, int n)
{
    if (type == 4 && n >= 2 && p[1] == DV_T_MSG && n - 2 < (int)sizeof heard) {
        memcpy(heard, &p[2], (unsigned)(n - 2));
        heard[n - 2] = 0;
    }
    return 0;
}
int dv_sql_open(int dsql, const char *ur, const char *my, int flag1)
{
    (void)dsql; (void)ur; (void)my; (void)flag1;
    return 1;
}
void dv_set_read(int *dsql, char my[16])
{
    *dsql = 0;
    memset(my, 0, 16);
}

static int near_e6(int32_t a, int32_t b, int32_t by)
{
    return a - b <= by && b - a <= by;
}

static void line(void)
{
    static const int32_t at[][2] = {
        { 48117300, 11516700 }, { -33856800, 151215300 }, { 0, 0 }, { 1, -1 }, { 90000000, 180000000 },
        { -90000000, -180000000 }, { 59999999, -59999999 }, { 9999999, 99999999 }, { 34000049, -96000051 },
    };
    char out[DPRS_TX_MAX + 1], call[DPRS_CALL], sym[2];
    int32_t la, lo;
    int n;

    for (unsigned i = 0; i < sizeof at / sizeof at[0]; i++) {
        n = dprs_make(out, "N0CALL", at[i][0], at[i][1], "/[", "ShackBox");
        CHECK(n > 40);
        CHECK_EQ(n, (int)strlen(out));
        CHECK_EQ(out[n - 1], '\r');
        CHECK_EQ(dprs_gpsa(out, n - 1, call, &la, &lo, sym), 0);
        CHECK_STR(call, "N0CALL");
        CHECK(near_e6(la, at[i][0], 90) && near_e6(lo, at[i][1], 90));  /* half of 0.01 minute: 83e-6 degree */
        CHECK(sym[0] == '/' && sym[1] == '[');
    }
    for (int32_t v = -89999000; v < 90000000; v += 1234567) {   /* no 60.00 minutes anywhere */
        n = dprs_make(out, "N0CALL", v, 2 * v, "/[", "");
        CHECK(n > 0 && dprs_gpsa(out, n - 1, call, &la, &lo, sym) == 0);
        CHECK(near_e6(la, v, 90) && near_e6(lo, 2 * v, 90));
    }
    n = dprs_make(out, "N0CALL", 48117300, 11516700, "/[", "");
    CHECK_STR(&out[9], ",N0CALL>APZ705,DSTAR*:!4807.04N/01131.00E[\r");
    CHECK(dprs_make(out, "K1ABC  P", 1, 1, "/[", "") > 0);      /* a suffix */
    CHECK(!strncmp(&out[10], "K1ABC-P>", 8));
    CHECK(dprs_make(out, "K1ABC   ", 1, 1, "/[", "") > 0);
    CHECK(!strncmp(&out[10], "K1ABC>", 6));
    CHECK(dprs_make(out, "N0CALL", 1, 1, "/[", "A\x01\xFF\rB") > 0);
    CHECK_STR(&out[50], "[A   B\r");
    /* the longest there is fits */
    n = dprs_make(out, "AB1CDEFG", -1, -1, "/[", "123456789012345678901234567890123456");
    CHECK(n > 0 && n <= DPRS_TX_MAX);
    CHECK_EQ(dprs_make(out, "", 1, 1, "/[", ""), 0);
    CHECK_EQ(dprs_make(out, "AB", 1, 1, "/[", ""), 0);
    CHECK_EQ(dprs_make(out, "K1/ABC", 1, 1, "/[", ""), 0);
    CHECK_EQ(dprs_make(out, "k1abc", 1, 1, "/[", ""), 0);
    CHECK_EQ(dprs_make(out, "N0CALL", 90000001, 1, "/[", ""), 0);
    CHECK_EQ(dprs_make(out, "N0CALL", 1, -180000001, "/[", ""), 0);
    CHECK_EQ(dprs_make(out, "N0CALL", 1, 1, "/[",
                       "12345678901234567890123456789012345678901234567890123456789012345678901234567890"), 0);
    CHECK_EQ(out[0], 0);
}

static void choice(void)
{
    struct settings s;
    char out[DPRS_TX_MAX + 1];

    memset(&s, 0, sizeof s);
    memcpy(s.my_call, "N0CALL", 7);
    CHECK(dprs_tx_locked());                    /* as it ships until the bench check */
    CHECK_EQ(dprs_tx_toggle(&s), -1);
    CHECK_EQ(s.dprs_tx, 0);
    s.dprs_tx = DPRS_SAVED_ON;                  /* saved ON, locked: nothing */
    CHECK_EQ(dprs_tx_line(&s, out), 0);
    dprs_tx_unlock(1);
    CHECK(dprs_tx_line(&s, out) > 0);
    for (int v = 0; v < 256; v++) {             /* a damaged byte: OFF */
        s.dprs_tx = (uint8_t)v;
        CHECK_EQ(dprs_tx_line(&s, out) > 0, v == DPRS_SAVED_ON);
    }
    s.dprs_tx = 0;
    CHECK_EQ(dprs_tx_toggle(&s), 0);
    CHECK_EQ(s.dprs_tx, DPRS_SAVED_ON);
    fix(0);
    CHECK_EQ(dprs_tx_line(&s, out), 0);
    fix(1);
    gps.on = 0;
    CHECK_EQ(dprs_tx_line(&s, out), 0);
    gps.on = 1;
    CHECK_EQ(dprs_tx_toggle(&s), 0);
    CHECK_EQ(s.dprs_tx, 0);
    s.dprs_tx = DPRS_SAVED_ON;
    dprs_tx_unlock(0);
    CHECK_EQ(dprs_tx_toggle(&s), 0);            /* OFF is always possible */
    CHECK_EQ(s.dprs_tx, 0);
}

static int transmit(int16_t *to, int mic_n)
{
    int n = 0, i;

    dv_dstar.tx_start();
    for (i = 0; i < mic_n + TAIL_N; i++) {
        if (i == mic_n)
            dv_dstar.tx_stop();
        if (!dv_dstar.tx_sample(0, &to[n]))
            break;
        n += LINK_TX_PER;
    }
    CHECK(i < mic_n + TAIL_N);
    return n;
}

/* sent and heard: how many positions came (1 at most is new), the message in heard[] */
static int run(int mic_n, struct dprs_pos *p)
{
    int n = transmit(air, mic_n);

    for (int i = 0; i < n; i++)
        air[i] = (int16_t)((float)air[i] * (LINK_DEV_FULL / 32767.0f * LINK_DISC_PER_HZ));
    dstar_pos_clear();
    heard[0] = 0;
    dv_dstar.rx_start();
    uint32_t was = dstar_pos_seq();
    for (int i = 0; i < n; i += 256)
        dv_dstar.rx_samples(&air[i], n - i < 256 ? n - i : 256);
    uint32_t k = dstar_pos_seq() - was;
    if (k)
        CHECK_EQ(dstar_pos_get(dstar_pos_seq() - 1, p), 0);
    return (int)k;
}

static int silence(int codec, uint8_t *f)
{
    (void)codec; (void)f;
    return 0;
}

static void on_air(void)
{
    static const struct dv_feed feed = { silence, "K1ABC", "", "", "", "", 0, 0, 0, 0 };
    struct dprs_pos p;
    int n;

    memset(&saved, 0, sizeof saved);
    memcpy(saved.my_call, "N0CALL", 7);
    dstar_tx_pos = 0;
    n = transmit(other, MIC_MAX);               /* as before there was a hook */
    dstar_tx_pos = dprs_tx_line;
    CHECK(transmit(air, MIC_MAX) == n && !memcmp(air, other, (unsigned)n * sizeof air[0]));     /* OFF */
    saved.dprs_tx = DPRS_SAVED_ON;
    CHECK(transmit(air, MIC_MAX) == n && !memcmp(air, other, (unsigned)n * sizeof air[0]));     /* locked */
    dprs_tx_unlock(1);
    fix(0);
    CHECK(transmit(air, MIC_MAX) == n && !memcmp(air, other, (unsigned)n * sizeof air[0]));     /* no fix */
    fix(1);
    CHECK(transmit(air, MIC_MAX) == n && memcmp(air, other, (unsigned)n * sizeof air[0]));      /* ON */

    CHECK_EQ(run(MIC_MAX, &p), 1);
    CHECK_STR(p.call, "N0CALL");
    CHECK_EQ(p.kind, DPRS_GPSA);
    CHECK(near_e6(p.lat_e6, gps.lat_e6, 90) && near_e6(p.lon_e6, gps.lon_e6, 90));
    CHECK_STR(heard, "");
    memcpy(saved.dstar_tx_msg, "SHACKBOX TEST 73", 16);         /* with the message: both */
    CHECK_EQ(run(MIC_MAX, &p), 1);
    CHECK(!strncmp(heard, "SHACKBOX TEST 73", 16));
    CHECK_EQ(run(LINK_AUDIO_RATE, &p), 0);      /* over before the line is out: nothing half read */
    dv_feed = &feed;                            /* the hotspot: never ours */
    CHECK_EQ(run(MIC_MAX, &p), 0);
    dv_feed = 0;
    CHECK_EQ(run(MIC_MAX, &p), 1);
    dprs_tx_unlock(0);
}

/* which frames carry it: superframes 2, 3 of 24, never the data sync */
static void frames(void)
{
    char t[DPRS_TX_MAX];
    uint8_t o[3];

    memset(t, 'x', sizeof t);
    for (uint32_t n = 0; n < 21 * 24 * 3; n++) {
        uint32_t sf = n / 21 % 24;

        CHECK_EQ(dstar_tx_slow_text(t, 100, n, o), n % 21 && (sf == 2 || sf == 3));
        CHECK_EQ(dstar_tx_slow_text(t, 51, n, o), n % 21 && (sf == 2 || (sf == 3 && n % 21 <= 2)));
    }
}

int main(void)
{
    gps.on = 1;
    gps.lat_e6 = 48117300;
    gps.lon_e6 = 11516700;
    good_fix();
    fix(1);
    line();
    choice();
    frames();
    on_air();
    return check_done("test_dprs_tx");
}
