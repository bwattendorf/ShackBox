/* apps/kit/kit_batt.c: a card app's low battery warning and switch-off (#296),
 * ShackBox's own thresholds (app/batt_low.c, #included) */
#include <string.h>
#include "host.h"
#include "../app/batt_low.c"
#include "../apps/kit/kit_batt.c"

static int said, off;
static const char *last;

/* @n seconds at @mv, transmitting or not */
static void seconds(int n, int mv, int tx)
{
    said = off = 0;
    for (int i = 0; i < n; i++) {
        const char *say = 0;

        off += kit_batt_second(mv, tx, &say);
        if (say) {
            said++;
            last = say;
        }
    }
}

int main(void)
{
    /* no reading, a good battery, a transmission's sag: nothing */
    seconds(600, -1, 0);
    CHECK_EQ(said + off, 0);
    seconds(600, 7400, 0);
    CHECK_EQ(said + off, 0);
    for (int over = 0; over < 50; over++) {     /* FT8, Winlink: sagging over after over */
        seconds(15, 6300, 1);
        CHECK_EQ(said + off, 0);
        seconds(1, 6500, 0);                    /* the last reading comes late */
        CHECK_EQ(said + off, 0);
        seconds(14, 7300, 0);
        CHECK_EQ(said + off, 0);
    }
    /* low: said once, after BATT_SECONDS; again once it was charged */
    seconds(BATT_SECONDS - 1, BATT_LOW_MV, 0);
    CHECK_EQ(said + off, 0);
    seconds(1, BATT_LOW_MV, 0);
    CHECK_EQ(said, 1);
    CHECK_EQ(off, 0);
    CHECK_STR(last, STR_LOWBATT_WARN_EN);
    seconds(600, 6700, 0);
    CHECK_EQ(said + off, 0);
    seconds(5, 7800, 0);
    seconds(BATT_SECONDS, 6800, 0);
    CHECK_EQ(said, 1);
    /* nearly empty: never in the middle of a transmission, then once */
    seconds(600, BATT_OFF_MV, 1);
    CHECK_EQ(said + off, 0);
    seconds(BATT_SECONDS - 1, BATT_OFF_MV, 0);
    CHECK_EQ(said + off, 0);
    seconds(600, BATT_OFF_MV, 0);
    CHECK_EQ(off, 1);
    CHECK_EQ(said, 1);
    CHECK_STR(last, STR_LOWBATT_OFF_EN);
    return check_done("test_kit_batt");
}
