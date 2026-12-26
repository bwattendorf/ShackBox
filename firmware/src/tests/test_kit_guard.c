/* What an app that holds a secret looks at (apps/kit/kit_guard.c): above all
 * the date rule (docs/LOGGING_DESIGN.md C1.5): the GPS's, or its own held 12
 * hours at most; never the clock chip's, never ShackBox's hand-over. */
#include "host.h"
#include "../apps/kit/kit_guard.c"

static int held, in = 1;
int radio_ptt_held(void) { return held; }
int sd_card_present(void) { return in; }

int main(void)
{
    CHECK_EQ(kit_date_good(RX_T_GPS, 0), KIT_DATE_GPS);
    CHECK_EQ(kit_date_good(RX_T_HELD, 1000), KIT_DATE_HELD);
    CHECK_EQ(kit_date_good(RX_T_HELD, KIT_DATE_HOLD_MS), KIT_DATE_HELD);
    CHECK_EQ(kit_date_good(RX_T_HELD, KIT_DATE_HOLD_MS + 1), KIT_DATE_CHECK);
    CHECK_EQ(kit_date_good(RX_T_HELD, UINT32_MAX), KIT_DATE_CHECK);
    CHECK_EQ(kit_date_good(RX_T_SHACKBOX, 0), KIT_DATE_CHECK);  /* it may be the clock chip's */
    CHECK_EQ(kit_date_good(RX_T_NONE, 0), KIT_DATE_NONE);
    /* only from HELD on is it good enough to refuse a certificate by */
    CHECK(KIT_DATE_CHECK < KIT_DATE_HELD && KIT_DATE_HELD < KIT_DATE_GPS && KIT_DATE_NONE < KIT_DATE_CHECK);
    CHECK_EQ(kit_guard_mic(), 0);
    held = 1;
    CHECK_EQ(kit_guard_mic(), 1);
    CHECK_EQ(kit_guard_card_in(), 1);
    in = 0;
    CHECK_EQ(kit_guard_card_in(), 0);
    return check_done("test_kit_guard");
}
