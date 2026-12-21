/* The IC-705's transmit band tables, now from the board
 * (board/ic705/board_tx_bands_us.h and _jp.h, through include/), are
 * exactly what drivers/tx_guard.c held before they moved
 * (cloud/porting-layer, 2026-12-21): every entry's edges and name, the
 * counts, and the order. The expected values below are a frozen copy of
 * the old tables, typed from tx_guard.c as it was at master 2e501b60, not
 * read from the board's header. Built twice: as is (70 cm from 430 MHz)
 * and with -DTX_GUARD_70CM_FROM_420=1 (test_tx_bands_420). */
#include "host.h"
#include "lib.h"
#include "../drivers/tx_guard.h"

struct want {
    uint32_t lo, hi;
    const char *name;
};

static const struct want old_us[] = {
    {   1800000,   2000000, "160 m" },
    {   3500000,   4000000, "80 m" },
    {   7000000,   7300000, "40 m" },
    {  10100000,  10150000, "30 m" },
    {  14000000,  14350000, "20 m" },
    {  18068000,  18168000, "17 m" },
    {  21000000,  21450000, "15 m" },
    {  24890000,  24990000, "12 m" },
    {  28000000,  29700000, "10 m" },
    {  50000000,  54000000, "6 m" },
    { 144000000, 148000000, "2 m" },
#if TX_GUARD_70CM_FROM_420
    { 420000000, 450000000, "70 cm" },
#else
    { 430000000, 450000000, "70 cm" },
#endif
};

static const struct want old_jp[] = {
    {   1800000,   1875000, "1.9 MHz" },
    {   1907500,   1912500, "1.9 MHz" },
    {   3500000,   3580000, "3.5 MHz" },
    {   3599000,   3612000, "3.5 MHz" },
    {   3662000,   3687000, "3.5 MHz" },
    {   3702000,   3716000, "3.8 MHz" },
    {   3745000,   3770000, "3.8 MHz" },
    {   3791000,   3805000, "3.8 MHz" },
    {   7000000,   7200000, "7 MHz" },
    {  10100000,  10150000, "10 MHz" },
    {  14000000,  14350000, "14 MHz" },
    {  18068000,  18168000, "18 MHz" },
    {  21000000,  21450000, "21 MHz" },
    {  24890000,  24990000, "24 MHz" },
    {  28000000,  29700000, "28 MHz" },
    {  50000000,  54000000, "50 MHz" },
    { 144000000, 146000000, "144 MHz" },
    { 430000000, 440000000, "430 MHz" },
};

#define N(a) ((int)(sizeof a / sizeof a[0]))

static void same(const struct tx_guard_band *got, int n_got, const struct want *w, int n_w)
{
    CHECK_EQ(n_got, n_w);
    for (int i = 0; i < n_got && i < n_w; i++) {
        CHECK_EQ(got[i].lo, w[i].lo);
        CHECK_EQ(got[i].hi, w[i].hi);
        CHECK_STR(got[i].name, w[i].name);
    }
}

int main(void)
{
    same(tx_guard_bands, tx_guard_n_bands, old_us, N(old_us));
    same(tx_guard_bands_jp, tx_guard_n_bands_jp, old_jp, N(old_jp));

    /* and tx_guard's own lookup over them gives each old entry's index:
     * its edges in, one hertz past each edge out of that entry */
    tx_guard_init();
    CHECK_EQ(tx_guard_region(), TXG_REGION_US);     /* power-on: the US plan */
    for (int i = 0; i < N(old_us); i++) {
        CHECK_EQ(tx_guard_band_of(old_us[i].lo, old_us[i].hi), i);
        CHECK(tx_guard_band_of(old_us[i].lo - 1, old_us[i].hi) != i);
        CHECK(tx_guard_band_of(old_us[i].lo, old_us[i].hi + 1) != i);
    }
    CHECK_EQ(tx_guard_set_region(TXG_REGION_JP, 0), 0);
    for (int i = 0; i < N(old_jp); i++) {
        CHECK_EQ(tx_guard_band_of(old_jp[i].lo, old_jp[i].hi), i);
        CHECK(tx_guard_band_of(old_jp[i].lo - 1, old_jp[i].hi) != i);
        CHECK(tx_guard_band_of(old_jp[i].lo, old_jp[i].hi + 1) != i);
    }
    return check_done(TX_GUARD_70CM_FROM_420 ? "test_tx_bands_420" : "test_tx_bands");
}
