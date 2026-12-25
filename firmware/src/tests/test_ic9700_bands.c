/* The IC-9700's transmit band tables (board/ic9700/tx_bands.h): each
 * against the values typed again here, 1 Hz either side of every edge, and
 * the rules between them. The tables are in no build for a radio
 * (tools/test_port_ic9700.py checks that). */
#include "host.h"
#include "lib.h"
#include "../board/ic9700/tx_bands.h"
#include "../board/radio_desc.h"

struct want { uint32_t lo, hi; };

#define MHZ 1000000u
#define N(a) ((int)(sizeof a / sizeof a[0]))

static const struct want us[] = { { 144 * MHZ, 148 * MHZ }, { 430 * MHZ, 450 * MHZ }, { 1240 * MHZ, 1300 * MHZ } };
static const struct want jp[] = { { 144 * MHZ, 146 * MHZ }, { 430 * MHZ, 440 * MHZ }, { 1270 * MHZ, 1300 * MHZ } };
static const struct want uk[] = { { 144 * MHZ, 146 * MHZ }, { 432 * MHZ, 440 * MHZ }, { 1240 * MHZ, 1300 * MHZ } };
static const struct want eu[] = { { 144 * MHZ, 146 * MHZ }, { 430 * MHZ, 434 * MHZ }, { 435 * MHZ, 438 * MHZ },
                                  { 1240 * MHZ, 1245 * MHZ }, { 1296 * MHZ, 1298 * MHZ } };
static const struct want narrow[] = { { 144 * MHZ, 146 * MHZ } };

static int ok(int region, uint32_t lo, uint32_t hi)
{
    int n;
    const struct tx_guard_band *b = ic9700_tx_plan(region, &n);

    return ic9700_tx_inside(b, n, lo, hi);
}

static void plan(int region, const struct want *w, int n_w)
{
    int n;
    const struct tx_guard_band *b = ic9700_tx_plan(region, &n);

    CHECK(b != 0);
    CHECK_EQ(n, n_w);
    for (int i = 0; i < n && i < n_w; i++) {
        CHECK_EQ(b[i].lo, w[i].lo);
        CHECK_EQ(b[i].hi, w[i].hi);
        CHECK(b[i].name && b[i].name[0]);
        CHECK(!i || b[i].lo > b[i - 1].hi);
        /* the edges are inside; 1 Hz past either is not, nor is a signal
         * that reaches past */
        CHECK(ok(region, w[i].lo, w[i].lo) && ok(region, w[i].hi, w[i].hi));
        CHECK(ok(region, w[i].lo, w[i].hi));
        CHECK(!ok(region, w[i].lo - 1, w[i].lo - 1) && !ok(region, w[i].hi + 1, w[i].hi + 1));
        CHECK(!ok(region, w[i].lo - 1, w[i].lo + 3000) && !ok(region, w[i].hi - 3000, w[i].hi + 1));
        /* and the radio can receive there at all */
        CHECK(radio_desc_receives(&radio_desc_ic9700, b[i].lo));
        CHECK(radio_desc_receives(&radio_desc_ic9700, b[i].hi));
    }
}

/* every entry of the region's table inside one entry of Icom's version */
static void within(int region, enum ic9700_version v)
{
    int n, m;
    const struct tx_guard_band *b = ic9700_tx_plan(region, &n), *s = ic9700_stock_plan(v, &m);

    CHECK(s && m > 0);
    for (int i = 0; i < n; i++)
        CHECK(ic9700_tx_inside(s, m, b[i].lo, b[i].hi));
}

int main(void)
{
    static const int regions[] = { TXG_REGION_US, TXG_REGION_JP, TXG_REGION_UK, TXG_REGION_EU, TXG_REGION_NARROW };
    int n = 7;

    plan(TXG_REGION_US, us, N(us));
    plan(TXG_REGION_JP, jp, N(jp));
    plan(TXG_REGION_UK, uk, N(uk));
    plan(TXG_REGION_EU, eu, N(eu));
    plan(TXG_REGION_NARROW, narrow, N(narrow));
    CHECK(!ic9700_tx_plan(99, &n) && n == 0);
    CHECK(!ic9700_stock_plan(IC9700_VERSIONS, &n) && n == 0);
    CHECK(!ic9700_tx_inside(0, 0, 144 * MHZ, 144 * MHZ));
    CHECK(!ok(TXG_REGION_US, 145 * MHZ, 144500000));    /* backwards */

    within(TXG_REGION_US, IC9700_USA);
    within(TXG_REGION_JP, IC9700_JPN);
    within(TXG_REGION_UK, IC9700_EUR);
    within(TXG_REGION_EU, IC9700_EUR);
    within(TXG_REGION_EU, IC9700_ITR);
    for (int v = 0; v < IC9700_VERSIONS; v++)
        within(TXG_REGION_NARROW, (enum ic9700_version)v);

    /* the narrow table is exactly what all the others share: in 25 kHz
     * pieces from below 2 m to above 23 cm */
    for (uint32_t hz = 140 * MHZ; hz < 1310 * MHZ; hz += 25000) {
        int all = 1;

        for (int r = 0; r < N(regions) - 1; r++)
            all &= ok(regions[r], hz, hz + 25000);
        for (int v = 0; v < IC9700_VERSIONS; v++) {
            int m;
            const struct tx_guard_band *s = ic9700_stock_plan((enum ic9700_version)v, &m);

            all &= ic9700_tx_inside(s, m, hz, hz + 25000);
        }
        CHECK_EQ(ok(TXG_REGION_NARROW, hz, hz + 25000), all);
    }

    /* the rules that are easy to lose */
    CHECK(!ok(TXG_REGION_UK, 430500000, 430500000));            /* 40 W ERP, and this makes 75 W */
    CHECK(!ok(TXG_REGION_UK, 431500000, 431500000));            /* Charing Cross */
    CHECK(!ok(TXG_REGION_JP, 1265 * MHZ, 1265 * MHZ));          /* satellites only */
    CHECK(!ok(TXG_REGION_EU, 1270 * MHZ, 1270 * MHZ));          /* Galileo: 20 mW EIRP */
    CHECK(!ok(TXG_REGION_EU, 434500000, 434500000));            /* not on an Italian radio */
    for (int r = 0; r < N(regions); r++) {                      /* nothing below 2 m, at any region */
        CHECK(!ok(regions[r], 14074000, 14074000));
        CHECK(!ok(regions[r], 50125000, 50125000));
        CHECK(!ok(regions[r], 440 * MHZ, 1240 * MHZ));
    }
    return check_done("test_ic9700_bands");
}
