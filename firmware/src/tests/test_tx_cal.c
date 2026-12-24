/* tx_cal.c: the Po meter from the radio's Po table.
 *
 * The tables are this radio's (EEPROM backup 2026-12-16, CAL_PO: FORL at
 * 0, 0.1, 0.5, 1, 2.5, 5, 10 W). The bench figures are the 2026-12-23
 * tinySA readings through the measured 49.7 dB attenuator, FM carriers on
 * the fixed2 FPGA at the 1 % point (Max TX Power 1 %, the drive table's
 * MIN): FORL as `tx st` gave it, the power as the tinySA saw it plus the
 * loss. There the radio's Po read 0.30 W on 10 m (0.15 W true) and
 * 0.24-0.26 W on 2 m and 70 cm (0.12-0.16 W true): the HF table's 0.1 W
 * point is FORL 0 and VHF's and UHF's FORL 1, never calibrated, and the
 * old straight line from there to the 0.5 W point read up to twice the
 * power. */
#include "host.h"
#include "lib.h"
#include <math.h>
#include "../drivers/tx_cal.c"
#include "../drivers/tx_guard.c"

static const uint16_t hf[7]  = { 0, 0, 131, 223, 402, 600, 895 };
static const uint16_t vhf[7] = { 0, 1, 85, 157, 308, 482, 734 };
static const uint16_t uhf[7] = { 0, 1, 130, 205, 361, 531, 782 };
static const uint16_t m4[7]  = { 0, 71, 124, 209, 310, 511, 756 };   /* 70 MHz: stock's default */

/* the formula before the fix, for the points it got right */
static int old_po(const uint16_t *t, int forl)
{
    static const int mw[7] = { 0, 100, 500, 1000, 2500, 5000, 10000 };
    int i;

    if (forl <= 0)
        return 0;
    for (i = 0; i < 5 && forl > t[i + 1]; i++)
        ;
    if (t[i + 1] == t[i])
        return mw[i];
    return mw[i] + (mw[i + 1] - mw[i]) * (forl - t[i]) / (t[i + 1] - t[i]);
}

/* @mw within 1 dB of the bench's @true_mw (x 0.8 .. x 1.25) */
static int within_1db(int mw, int true_mw)
{
    return mw * 100 >= true_mw * 80 && mw * 100 <= true_mw * 125;
}

/* the 1 % point on the bench: the meter within 1 dB of the tinySA */
static void bench_1pct(void)
{
    CHECK(within_1db(tx_cal_po_mw(hf, 65), 149));      /* 10 m 29.600: the "reads double" */
    CHECK(within_1db(tx_cal_po_mw(hf, 62), 150));      /* 20 m 14.250 */
    CHECK(within_1db(tx_cal_po_mw(hf, 66), 154));      /* 80 m 3.900 */
    CHECK(within_1db(tx_cal_po_mw(hf, 64), 151));      /* 40 m 7.250 */
    CHECK(within_1db(tx_cal_po_mw(hf, 51), 118));      /* 12 m 24.950 */
    CHECK(within_1db(tx_cal_po_mw(vhf, 34), 144));     /* 2 m 146.520 */
    CHECK(within_1db(tx_cal_po_mw(uhf, 56), 120));     /* 70 cm 441.000 */
    /* not 160 m (FORL 66, 248 mW on the tinySA): the attenuator's loss
     * was measured from 10 MHz up only, so that reading waits for the
     * session's 2 MHz loss (docs/BENCH_TINYSA.md, step 11, C0) */
}

/* from the first calibrated point up, nothing changed */
static void upper_unchanged(void)
{
    for (int f = 131; f <= 1023; f++)
        CHECK_EQ(tx_cal_po_mw(hf, f), old_po(hf, f));
    for (int f = 85; f <= 1023; f++)
        CHECK_EQ(tx_cal_po_mw(vhf, f), old_po(vhf, f));
    for (int f = 130; f <= 1023; f++)
        CHECK_EQ(tx_cal_po_mw(uhf, f), old_po(uhf, f));
    for (int f = 71; f <= 1023; f++)                    /* 70 MHz's 0.1 W point is calibrated */
        CHECK_EQ(tx_cal_po_mw(m4, f), old_po(m4, f));
    CHECK_EQ(tx_cal_po_mw(hf, 131), 500);
    CHECK_EQ(tx_cal_po_mw(hf, 895), 10000);
    CHECK_EQ(tx_cal_po_mw(vhf, 85), 500);
    CHECK_EQ(tx_cal_po_mw(m4, 71), 100);
}

/* under the first calibrated point: rising, never over that point's
 * power, so radio.c's reflected-power fold-back (Po |G|^2 over 1 W, back
 * under 0.7 W) decides as it did: under 0.5 W forward it never could */
static void lower_part(void)
{
    const uint16_t *t[4] = { hf, vhf, uhf, m4 };

    for (int k = 0; k < 4; k++) {
        int last = 0;

        for (int f = 0; f <= 1023; f++) {
            int p = tx_cal_po_mw(t[k], f);

            CHECK(p >= last);
            last = p;
        }
    }
    for (int f = 1; f < 131; f++) {
        CHECK(tx_cal_po_mw(hf, f) <= 500);
        CHECK(tx_cal_po_mw(hf, f) <= old_po(hf, f));   /* the fix only lowers it */
    }
    for (int f = 1; f < 85; f++)
        CHECK(tx_cal_po_mw(vhf, f) <= 500);
    CHECK_EQ(tx_cal_po_mw(hf, 0), 0);
    CHECK_EQ(tx_cal_po_mw(hf, -5), 0);
    CHECK(tx_cal_po_mw(hf, 1) < 5);
}

/* no table, a broken one */
static void tables(void)
{
    static const uint16_t none[7] = { 0, 0, 131, 223, 402, 600, 0 };
    static const uint16_t flat[7] = { 0, 0, 131, 131, 402, 600, 895 };
    static const uint16_t one[7]  = { 0, 0, 0, 0, 0, 0, 895 };
    int last = 0;

    CHECK_EQ(tx_cal_po_mw(0, 100), -1);
    CHECK_EQ(tx_cal_po_mw(none, 100), -1);
    for (int f = 0; f <= 1023; f++) {                   /* the 1 W point skipped: no division by 0 */
        int p = tx_cal_po_mw(flat, f);

        CHECK(p >= last);
        last = p;
    }
    CHECK_EQ(tx_cal_po_mw(flat, 402), 2500);
    CHECK_EQ(tx_cal_po_mw(one, 895), 10000);            /* only the 10 W point */
    CHECK(tx_cal_po_mw(one, 448) < 10000 / 2);
    CHECK(tx_cal_po_mw(one, 1000) > 10000);
}

/* -- the drive table. This radio's factory tables (EEPROM CAL_POWER, as
 * `tx st` showed them on the bench: drive 28, 71, 95, cc on HF) */
static const uint8_t t_hf[8]  = { 0x28, 0x28, 0x3d, 0x4f, 0x71, 0x95, 0xcc, 0xcd };
static const uint8_t t_6m[8]  = { 0x27, 0x27, 0x3c, 0x4e, 0x6f, 0x95, 0xcc, 0xcc };
static const uint8_t t_vhf[8] = { 0x21, 0x21, 0x32, 0x40, 0x5d, 0x7e, 0xad, 0xd7 };
static const uint8_t t_uhf[8] = { 0x27, 0x27, 0x3b, 0x49, 0x67, 0x87, 0xb6, 0xd7 };

/* the bench's power (mW) at @d on a straight line in amplitude (sqrt of
 * the power) through two measured points */
static double chord_mw(double d0, double p0, double d1, double p1, double d)
{
    double a = sqrt(p0) + (sqrt(p1) - sqrt(p0)) * (d - d0) / (d1 - d0);

    return a * a;
}

/* 160 m (band record 1, 1.6-2.0 MHz): the one correction the bench
 * supports. At the factory's 100 % drive (cc) the tinySA saw 11.09 W on
 * 1.910 MHz (FORL 842), over the point's 10 W; at its 1 % drive (28)
 * 0.248 W. Lowered so that 10 W is not passed on either reading of the
 * curve between them: the straight line in amplitude through 160 m's
 * own two points, and 20 m's measured top (4.23 W at 95, 6.70 W at cc:
 * the amplitude's slope there a 0.374 % of the top's a step), scaled to
 * 160 m's 11.09 W. */
static void drive_160m(void)
{
    uint8_t o[8];
    const uint8_t *t = tx_cal_drive_table(1, t_hf, o);
    double flat, a_top = sqrt(11092.0);

    CHECK(t == o);
    CHECK_EQ(o[6], 0xbe);
    CHECK(chord_mw(0x28, 248, 0xcc, 11092, o[6]) <= 10000);
    CHECK(chord_mw(0x28, 248, 0xcc, 11092, o[6]) >= 9000);         /* landed on the point, not far under */
    flat = a_top * (1 - (sqrt(6703.0) - sqrt(4229.0)) / (0xcc - 0x95) / sqrt(6703.0) * (0xcc - o[6]));
    CHECK(flat * flat <= 10000);
    CHECK(flat * flat >= 9500);
    for (int k = 0; k < 6; k++)                         /* the points the bench did not reach on 160 m */
        CHECK_EQ(o[k], t_hf[k]);
    CHECK_EQ(o[7], t_hf[7]);                            /* TUNE: tx_guard never uses it */
    CHECK_EQ(tx_guard_drive_of(o, 100), 0xbe);
    CHECK_EQ(tx_guard_drive_of(o, 75), 0x95 + (0xbe - 0x95) * 25 / 50);
}

/* every band, every RF POWER: never more drive than the factory's, and
 * nothing at or under the build's cap (TX_GUARD_POWER_MAX_PCT, the
 * release's 10 %) changed at all */
static void drive_never_up(void)
{
    const uint8_t *tab[4] = { t_hf, t_6m, t_vhf, t_uhf };

    CHECK_EQ(tx_cal_drive_table(1, 0, 0), 0);
    for (int g = 0; g < 4; g++)
        for (int band = -1; band <= 28; band++) {
            uint8_t o[8];

            tx_cal_drive_table(band, tab[g], o);
            for (int pct = 0; pct <= 100; pct++) {
                CHECK(tx_guard_drive_of(o, pct) <= tx_guard_drive_of(tab[g], pct));
                if (pct <= TX_GUARD_POWER_MAX_PCT)
                    CHECK_EQ(tx_guard_drive_of(o, pct), tx_guard_drive_of(tab[g], pct));
            }
            for (int k = 1; k < 7; k++)
                CHECK(o[k] >= o[k - 1]);
            for (int k = 0; k < 8; k++)
                if (band != 1)                          /* only 160 m is corrected */
                    CHECK_EQ(o[k], tab[g][k]);
        }
}

/* a factory table whose 100 % point sits close over its 50 %: the cut
 * stops at the 50 % point, and never goes over the factory's own */
static void drive_order(void)
{
    static const uint8_t close[8] = { 0x28, 0x28, 0x3d, 0x4f, 0x71, 0x95, 0x98, 0x98 };
    static const uint8_t odd[8]   = { 0x28, 0x28, 0x3d, 0x4f, 0x71, 0x95, 0x10, 0x10 };
    uint8_t o[8];

    tx_cal_drive_table(1, close, o);
    CHECK_EQ(o[6], 0x95);
    tx_cal_drive_table(1, odd, o);
    CHECK_EQ(o[6], 0x10);                               /* out of order already: the factory's, never the 50 % point's */
}

int main(void)
{
    bench_1pct();
    upper_unchanged();
    lower_part();
    tables();
    drive_160m();
    drive_never_up();
    drive_order();
    return check_done("test_tx_cal");
}
