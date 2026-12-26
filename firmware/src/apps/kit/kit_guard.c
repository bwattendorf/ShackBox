/* What an app that holds a secret looks at: see kit_guard.h. (The page's
 * clock itself is kit_page.c's: kit_date.) */
#include "kit_guard.h"
#include "radio.h"
#include "rx_clock.h"
#include "sd.h"

int kit_guard_mic(void)
{
    return radio_ptt_held();
}

int kit_guard_card_in(void)
{
    return sd_card_present();
}

enum kit_date_src kit_date_good(int src, uint32_t gps_age_ms)
{
    if (src == RX_T_GPS)
        return KIT_DATE_GPS;
    if (src == RX_T_HELD)
        return gps_age_ms <= KIT_DATE_HOLD_MS ? KIT_DATE_HELD : KIT_DATE_CHECK;
    return src == RX_T_SHACKBOX ? KIT_DATE_CHECK : KIT_DATE_NONE;
}
