/* ShackBox's own senders, for the station page (stn_guard.h): those that
 * ask radio.h themselves, so gen_tx.h does not know of them. Only read. */
#include "cw_key.h"
#include "dv_send.h"
#include "hotspot.h"
#include "hs_air.h"
#include "stn_guard.h"
#include "tx_guard.h"
#include "web_ptt.h"

/* the hotspot, linked and free to key: it sends the next network call */
static struct hs_status hs;

int stn_own_sending(void)
{
    if (dv_reply_armed() || dv_send_busy() >= 0 || cw_key_busy() || hotspot_air_busy() || web_ptt_keyed())
        return 1;
    if (!hotspot_tx_unlocked() || !tx_guard_enabled())
        return 0;
    hotspot_status(&hs);
    return hs.link_on;
}
