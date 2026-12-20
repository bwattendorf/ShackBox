/* meters.c: the bars' scales, the figures, the peak hold, the last
 * transmission's SWR */
#include "host.h"
#include "lib.h"
#include "../app/meters.c"

static void scales(void)
{
    /* S: S1 at the left, S9 at 550, +20 750, +40 900, +60 the end */
    CHECK_EQ(meters_s_pos(METERS_S_NONE), -1);
    CHECK_EQ(meters_s_pos(-54), 0);
    CHECK_EQ(meters_s_pos(-48), 0);
    CHECK_EQ(meters_s_pos(-24), 275);
    CHECK_EQ(meters_s_pos(0), 550);
    CHECK_EQ(meters_s_pos(20), 750);
    CHECK_EQ(meters_s_pos(40), 900);
    CHECK_EQ(meters_s_pos(60), 1000);
    CHECK_EQ(meters_s_pos(80), 1000);

    /* Po 0..10 W */
    CHECK_EQ(meters_po_pos(-1), -1);
    CHECK_EQ(meters_po_pos(0), 0);
    CHECK_EQ(meters_po_pos(2500), 250);
    CHECK_EQ(meters_po_pos(10000), 1000);
    CHECK_EQ(meters_po_pos(15000), 1000);

    /* SWR on stock's scale: 1 0, 1.5 200, 2 333 (|G| 1/3), 3 500, total the end */
    CHECK_EQ(meters_swr_pos(-1), -1);
    CHECK_EQ(meters_swr_pos(0), 0);
    CHECK_EQ(meters_swr_pos(204), 200);
    CHECK_EQ(meters_swr_pos(341), 333);
    CHECK_EQ(meters_swr_pos(511), 500);
    CHECK_EQ(meters_swr_pos(1023), 1000);
    CHECK_EQ(meters_swr_pos(2000), 1000);
    CHECK(meters_swr_pos(100) > 0 && meters_swr_pos(100) < 200);

    CHECK_EQ(meters_pct_pos(-1), -1);
    CHECK_EQ(meters_pct_pos(50), 500);
    CHECK_EQ(meters_pct_pos(120), 1000);

    /* VD 5..15 V; under 5 V the left end */
    CHECK_EQ(meters_vd_pos(-1), -1);
    CHECK_EQ(meters_vd_pos(3000), 0);
    CHECK_EQ(meters_vd_pos(7400), 240);
    CHECK_EQ(meters_vd_pos(13800), 880);
    CHECK_EQ(meters_vd_pos(20000), 1000);

    /* ID 0..4 A */
    CHECK_EQ(meters_amp_pos(-1), -1);
    CHECK_EQ(meters_amp_pos(600), 150);
    CHECK_EQ(meters_amp_pos(4000), 1000);
}

static void figures(void)
{
    char t[16];

    CHECK(host_same(meters_s_text(t, sizeof t, METERS_S_NONE), "--"));
    CHECK(host_same(meters_s_text(t, sizeof t, -54), "S0"));
    CHECK(host_same(meters_s_text(t, sizeof t, -60), "S0"));
    CHECK(host_same(meters_s_text(t, sizeof t, -12), "S7"));
    CHECK(host_same(meters_s_text(t, sizeof t, 0), "S9"));
    CHECK(host_same(meters_s_text(t, sizeof t, 20), "S9+20"));

    CHECK(host_same(meters_milli_text(t, sizeof t, -1, 2, "W"), "--"));
    CHECK(host_same(meters_milli_text(t, sizeof t, 1150, 2, "W"), "1.15 W"));
    CHECK(host_same(meters_milli_text(t, sizeof t, 0, 2, "A"), "0.00 A"));
    CHECK(host_same(meters_milli_text(t, sizeof t, 8149, 1, "V"), "8.1 V"));
    CHECK(host_same(meters_milli_text(t, sizeof t, 8150, 1, "V"), "8.2 V"));
    CHECK(host_same(meters_milli_text(t, sizeof t, 13800, 1, "V"), "13.8 V"));

    CHECK(host_same(meters_swr_text(t, sizeof t, -1), "--"));
    CHECK(host_same(meters_swr_text(t, sizeof t, 10), "1.0"));
    CHECK(host_same(meters_swr_text(t, sizeof t, 13), "1.3"));
    CHECK(host_same(meters_swr_text(t, sizeof t, 99), "9.9"));
    CHECK(host_same(meters_swr_text(t, sizeof t, 999), ">9.9"));

    CHECK(host_same(meters_pct_text(t, sizeof t, -1), "--"));
    CHECK(host_same(meters_pct_text(t, sizeof t, 40), "40%"));
}

static void peaks(void)
{
    struct meters_peak p;

    meters_peak_reset(&p);
    CHECK_EQ(meters_peak_feed(&p, -1, 0), -1);          /* nothing known: nothing held */
    CHECK_EQ(meters_peak_feed(&p, 300, 100), 300);
    CHECK_EQ(meters_peak_feed(&p, 500, 200), 500);      /* up at once */
    CHECK_EQ(meters_peak_feed(&p, 100, 700), 500);      /* held ... */
    CHECK_EQ(meters_peak_feed(&p, 100, 200 + METERS_HOLD_MS), 500);
    /* ... then falls a position a ms */
    CHECK_EQ(meters_peak_feed(&p, 100, 200 + METERS_HOLD_MS + 150), 350);
    /* a higher reading meanwhile is the new peak */
    CHECK_EQ(meters_peak_feed(&p, 400, 200 + METERS_HOLD_MS + 160), 400);
    /* down to the reading, it follows it */
    CHECK_EQ(meters_peak_feed(&p, 100, 5000), 100);
    CHECK_EQ(meters_peak_feed(&p, 90, 5010), 100);
    /* the reading gone (the transmission ended): it falls to nothing */
    meters_peak_reset(&p);
    CHECK_EQ(meters_peak_feed(&p, 200, 0), 200);
    CHECK_EQ(meters_peak_feed(&p, -1, 500), 200);
    CHECK_EQ(meters_peak_feed(&p, -1, METERS_HOLD_MS + 300), -1);
    CHECK_EQ(meters_peak_feed(&p, -1, METERS_HOLD_MS + 400), -1);
    /* the clock wrapping round */
    meters_peak_reset(&p);
    CHECK_EQ(meters_peak_feed(&p, 600, 0xFFFFFF00u), 600);
    CHECK_EQ(meters_peak_feed(&p, 0, 0x00000010u), 600);
}

static void last(void)
{
    CHECK_EQ(meters_last(1, 0, 0, -1), METERS_LAST_LIVE);
    CHECK_EQ(meters_last(1, 145000000, 300, 50), METERS_LAST_LIVE);
    CHECK_EQ(meters_last(0, 0, 0, 0), METERS_LAST_NONE);
    CHECK_EQ(meters_last(0, 145000000, 300, -1), METERS_LAST_NOCAL);
    CHECK_EQ(meters_last(0, 145000000, METERS_FORL_MIN, 0), METERS_LAST_LOW);
    CHECK_EQ(meters_last(0, 145000000, METERS_FORL_MIN + 1, 0), METERS_LAST_OK);
    CHECK_EQ(meters_last(0, 7100000, 174, 341), METERS_LAST_OK);
}

static void graph(void)
{
    CHECK_EQ(meters_graph_x(144000000, 144000000, 148000000, 400), 0);
    CHECK_EQ(meters_graph_x(146000000, 144000000, 148000000, 400), 200);
    CHECK_EQ(meters_graph_x(148000000, 144000000, 148000000, 400), 400);
    CHECK_EQ(meters_graph_x(143999999, 144000000, 148000000, 400), -1);
    CHECK_EQ(meters_graph_x(148000001, 144000000, 148000000, 400), -1);
    CHECK_EQ(meters_graph_x(7100000, 7000000, 7300000, 300), 100);
    CHECK_EQ(meters_graph_x(470000000, 430000000, 450000000, 300), -1);
    CHECK_EQ(meters_graph_x(1, 5, 5, 300), -1);         /* no range */
    CHECK_EQ(meters_graph_x(5, 5, 5, 300), -1);
    CHECK_EQ(meters_graph_x(440000000, 430000000, 450000000, 0), -1);
}

/* the console's "smeter S": the field's least, most and average */
static void stat(void)
{
    struct meters_stat s;

    meters_stat_reset(&s);
    CHECK_EQ(s.n, 0);
    CHECK_EQ(meters_stat_avg(&s), -1);
    CHECK_EQ(s.min, -1);
    CHECK_EQ(s.max, -1);
    meters_stat_feed(&s, -1);           /* no status word yet: left out */
    CHECK_EQ(s.n, 0);
    meters_stat_feed(&s, 0x102);
    CHECK_EQ(s.n, 1);
    CHECK_EQ(s.min, 0x102);
    CHECK_EQ(s.max, 0x102);
    CHECK_EQ(meters_stat_avg(&s), 0x102);
    meters_stat_feed(&s, 0x116);
    meters_stat_feed(&s, 0);            /* 0 is a reading (the floor) */
    CHECK_EQ(s.n, 3);
    CHECK_EQ(s.min, 0);
    CHECK_EQ(s.max, 0x116);
    CHECK_EQ(meters_stat_avg(&s), (0x102 + 0x116 + 1) / 3);
    meters_stat_reset(&s);
    meters_stat_feed(&s, 1);
    meters_stat_feed(&s, 2);
    CHECK_EQ(meters_stat_avg(&s), 2);   /* 1.5 rounded */
    meters_stat_reset(&s);
    for (int i = 0; i < 60 * 100; i++)  /* a minute at 100 a second, full scale */
        meters_stat_feed(&s, 0x3FF);
    CHECK_EQ(meters_stat_avg(&s), 0x3FF);
}

int main(void)
{
    scales();
    figures();
    peaks();
    last();
    graph();
    stat();
    return check_done("test_meters");
}
