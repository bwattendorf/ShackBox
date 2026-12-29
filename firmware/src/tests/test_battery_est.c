/* battery_est.c: the firmware glue that feeds the runtime estimator
 * (crates/battery, sbx_batt_*) from the charger's readings and reads back a
 * time-left verdict for the BATTERY page. The estimator's own maths are
 * tested in crates/battery/tests/battery.rs; this checks the glue: a number
 * only when the data is good enough, none on external power, pack readings
 * used on battery, nothing fed without a charger reading or without a pack. */
#include <stdio.h>
#include "host.h"
#include "charger.h"            /* CHARGER_ON_* */
#include "shackbox_battery.h"   /* SBX_BATT_CONF_* */
#include "../app/battery_est.c"

/* feed @n seconds of a steady pack reading from @t0 (ms), stepping 1 s */
static uint32_t pack(uint32_t t0, int n, int vbat_mv, int idchg_ma, int tx)
{
    uint32_t t = t0;
    int i;

    for (i = 0; i < n; i++, t += 1000)
        battery_est_feed(t, 1, CHARGER_ON_BATTERY, 0, vbat_mv, 0, idchg_ma, 0, tx);
    return t;
}

static uint32_t external(uint32_t t0, int n, int vbus_mv)
{
    uint32_t t = t0;
    int i;

    for (i = 0; i < n; i++, t += 1000)
        battery_est_feed(t, 1, CHARGER_ON_DC, 0, 0, vbus_mv, 0, 1200, 0);
    return t;
}

/* a number appears only once the estimator has enough steady pack data */
static void sparse_then_number(void)
{
    struct battery_est r;
    uint32_t t;

    battery_est_init();
    /* a couple of readings: still too thin for a number */
    t = pack(1000, 3, 7600, 512, 0);
    battery_est_read(&r, t);
    CHECK(r.kind != BATTERY_EST_MINUTES);

    /* past the minimum readings and the minimum span: a figure */
    t = pack(t, 30, 7600, 512, 0);
    battery_est_read(&r, t);
    CHECK_EQ(r.kind, BATTERY_EST_MINUTES);
    CHECK(r.minutes > 0 && r.minutes < 6000);
    CHECK(r.confidence >= SBX_BATT_CONF_LOW && r.confidence <= SBX_BATT_CONF_HIGH);
    CHECK(r.percent >= 0 && r.percent <= 100);
}

/* on external power there is no pack runtime; a pack reading resumes it */
static void external_then_pack(void)
{
    struct battery_est r;
    uint32_t t;

    battery_est_init();
    t = pack(1000, 30, 7600, 512, 0);   /* build a good pack estimate */
    battery_est_read(&r, t);
    CHECK_EQ(r.kind, BATTERY_EST_MINUTES);

    /* plug in external DC: no number, whatever the pack estimate was */
    t = external(t, 5, 13800);
    battery_est_read(&r, t);
    CHECK_EQ(r.kind, BATTERY_EST_EXTERNAL);

    /* unplug: the pack estimate resumes (the smoothing was left alone) */
    t = pack(t, 5, 7600, 512, 0);
    battery_est_read(&r, t);
    CHECK_EQ(r.kind, BATTERY_EST_MINUTES);
    CHECK(r.minutes > 0);
}

/* a reading with no charger answer, or a source with no pack, feeds nothing */
static void nothing_fed(void)
{
    struct battery_est r;
    uint32_t t = 1000;
    int i;

    battery_est_init();
    for (i = 0; i < 40; i++, t += 1000)             /* charger silent */
        battery_est_feed(t, 0, CHARGER_ON_BATTERY, 0, 7600, 0, 512, 0, 0);
    battery_est_read(&r, t);
    CHECK_EQ(r.kind, BATTERY_EST_NONE);

    battery_est_init();
    for (i = 0; i < 40; i++, t += 1000)             /* a source, no pack seen */
        battery_est_feed(t, 1, CHARGER_ON_USB, 1, 0, 5000, 0, 900, 0);
    battery_est_read(&r, t);
    CHECK(r.kind == BATTERY_EST_NONE || r.kind == BATTERY_EST_EXTERNAL);
    CHECK(r.kind != BATTERY_EST_MINUTES);
}

/* a steady full pack under light load reads with higher confidence */
static void steep_end_confident(void)
{
    struct battery_est r;
    uint32_t t;

    battery_est_init();
    t = pack(1000, 90, 8150, 512, 0);               /* near full: the steep end */
    battery_est_read(&r, t);
    CHECK_EQ(r.kind, BATTERY_EST_MINUTES);
    CHECK(r.confidence >= SBX_BATT_CONF_MED);        /* not the flat middle, ample data */
    CHECK(r.percent >= 70);
}

/* reset drops the history: a number again needs fresh data */
static void reset_clears(void)
{
    struct battery_est r;
    uint32_t t;

    battery_est_init();
    t = pack(1000, 30, 7600, 512, 0);
    battery_est_read(&r, t);
    CHECK_EQ(r.kind, BATTERY_EST_MINUTES);
    battery_est_reset();
    t = pack(t, 2, 7600, 512, 0);
    battery_est_read(&r, t);
    CHECK(r.kind != BATTERY_EST_MINUTES);
}

/* the bigger pack: the same readings, longer by the packs' capacities; the
 * choice again changes nothing, another starts afresh; an unknown one is
 * the smaller */
static void bigger_pack(void)
{
    struct battery_est a, b;
    uint32_t t;

    battery_est_init();
    t = pack(1000, 90, 7600, 512, 0);
    battery_est_read(&a, t);
    battery_est_pack(BATTERY_PACK_BP272);
    battery_est_read(&b, t);
    CHECK_EQ(b.minutes, a.minutes);
    battery_est_pack(BATTERY_PACK_BP307);
    battery_est_read(&b, t);
    CHECK(b.kind != BATTERY_EST_MINUTES);
    t = pack(t, 90, 7600, 512, 0);
    battery_est_read(&b, t);
    CHECK_EQ(b.kind, BATTERY_EST_MINUTES);
    CHECK(b.minutes * 1880 > a.minutes * 3050 * 9 / 10 && b.minutes * 1880 < a.minutes * 3050 * 11 / 10);
    battery_est_pack(77);
    t = pack(t, 90, 7600, 512, 0);
    battery_est_read(&b, t);
    CHECK_EQ(b.minutes, a.minutes);
}

/* the pack's resistance: not known until the voltage was seen to fall under
 * a transmitter's load, then about what it was made to be */
static void resistance(void)
{
    uint32_t t;

    battery_est_init();
    t = pack(1000, 60, 7800, 400, 0);
    CHECK_EQ(battery_est_r_mohm(), -1);
    for (int i = 0; i < 6; i++) {
        t = pack(t, 20, 7800 - 1600 * 250 / 1000, 2000, 1);     /* 1.6 A more, 250 mOhm */
        t = pack(t, 20, 7800, 400, 0);
    }
    CHECK(battery_est_r_mohm() > 180 && battery_est_r_mohm() < 320);
}

int main(void)
{
    bigger_pack();
    resistance();
    sparse_then_number();
    external_then_pack();
    nothing_fed();
    steep_end_confident();
    reset_clears();
    return check_done("test_battery_est");
}
