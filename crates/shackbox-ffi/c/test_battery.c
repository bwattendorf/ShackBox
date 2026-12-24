/* Host test of the battery time-left C interface. */
#include "shackbox_battery.h"
#include <stdint.h>
#include <stdio.h>

static int fails;
#define CHECK(c) do { if (!(c)) { printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #c); fails++; } } while (0)

int main(void) {
    struct sbx_battery e;

    CHECK(sizeof(struct sbx_battery) == 76);

    /* NULL handling. */
    CHECK(sbx_batt_init(NULL, SBX_BATT_BP272_MAH, SBX_BATT_CUTOFF_MV) == -1);
    CHECK(sbx_batt_push(NULL, 0, 7600, 300, 0) == -1);
    CHECK(sbx_batt_minutes(NULL, 0) == INT32_MIN);
    CHECK(sbx_batt_soc_permille(NULL) == INT32_MIN);

    CHECK(sbx_batt_init(&e, SBX_BATT_BP272_MAH, SBX_BATT_CUTOFF_MV) == 0);

    /* A bad voltage is rejected and ignored. */
    CHECK(sbx_batt_push(&e, 0, 3000, 300, 0) == -2);
    CHECK(sbx_batt_push(&e, 0, 12000, 300, 0) == -2);

    /* Before enough data: sparse. */
    CHECK(sbx_batt_push(&e, 0, 7800, 300, 0) == 0);
    CHECK(sbx_batt_minutes(&e, 0) == -SBX_BATT_E_SPARSE);

    /* Steady 300 mA receive, ~7.8 V (around 70% on the curve). */
    for (uint32_t t = 1000; t <= 25000; t += 1000)
        CHECK(sbx_batt_push(&e, t, 7800, 300, 0) == 0);

    int m = sbx_batt_minutes(&e, 25000);
    CHECK(m >= 0);
    /* ~0.7 * 1880 mAh / 300 mA * 60 ~= 260 min, but the shown value is
     * rate-limited from 0, so just sanity-check it is a real number. */
    CHECK(m <= SBX_BATT_BP272_MAH); /* generous upper bound in minutes */

    int soc = sbx_batt_soc_permille(&e);
    CHECK(soc >= 0 && soc <= 1000);
    CHECK(sbx_batt_resting_mv(&e) > 7000 && sbx_batt_resting_mv(&e) < 8400);
    CHECK(sbx_batt_r_mohm(&e) > 0);

    /* A produced number gets a confidence of low/med/high. */
    int conf = sbx_batt_confidence(&e);
    CHECK(conf >= SBX_BATT_CONF_LOW && conf <= SBX_BATT_CONF_HIGH);
    CHECK(sbx_batt_confidence(NULL) == INT32_MIN);
    CHECK(sbx_batt_push_external(NULL, 0, 13800, 1500) == -1);

    /* The shown value cannot jump: drive it each second at a lighter draw
     * and watch the step stay small. */
    int prev = sbx_batt_minutes(&e, 26000);
    CHECK(prev >= 0);
    for (uint32_t t = 27000; t <= 60000; t += 1000) {
        sbx_batt_push(&e, t, 7850, 100, 0);
        int now = sbx_batt_minutes(&e, t);
        if (now >= 0) {
            int d = now - prev; if (d < 0) d = -d;
            CHECK(d <= 3);   /* <= 2 min/s + rounding */
            prev = now;
        }
    }

    /* Charging is refused. */
    CHECK(sbx_batt_init(&e, SBX_BATT_BP272_MAH, SBX_BATT_CUTOFF_MV) == 0);
    for (uint32_t t = 0; t <= 25000; t += 1000)
        sbx_batt_push(&e, t, 7900, -200, 0);
    CHECK(sbx_batt_minutes(&e, 25000) == -SBX_BATT_E_CHARGING);

    /* External DC: no pack runtime, no confidence. */
    CHECK(sbx_batt_init(&e, SBX_BATT_BP272_MAH, SBX_BATT_CUTOFF_MV) == 0);
    CHECK(sbx_batt_push_external(&e, 0, 3000, 500) == -2);   /* below the range */
    for (uint32_t t = 0; t <= 25000; t += 1000)
        CHECK(sbx_batt_push_external(&e, t, 13800, 1500) == 0);
    CHECK(sbx_batt_minutes(&e, 25000) == -SBX_BATT_E_EXTERNAL);
    CHECK(sbx_batt_confidence(&e) == SBX_BATT_CONF_NONE);

    /* Reset clears the history. */
    sbx_batt_reset(&e);
    CHECK(sbx_batt_minutes(&e, 25000) == -SBX_BATT_E_SPARSE);
    CHECK(sbx_batt_resting_mv(&e) == -1);

    if (fails) { printf("test_battery: %d failed\n", fails); return 1; }
    printf("test_battery: ok\n");
    return 0;
}
