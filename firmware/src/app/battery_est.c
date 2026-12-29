/* Battery time-left on the base radio (battery_est.h). The estimator state
 * lives here; it is fed from the charger's ADC once a second and read by the
 * BATTERY page. Receive/measure only: it never keys the radio and holds no
 * setting. */
#include "battery_est.h"

#include "charger.h"            /* CHARGER_ON_BATTERY and the enum (declaration only) */
#include "shackbox_battery.h"  /* the estimator: sbx_batt_* (crates/battery) */

static struct sbx_battery est;
static int pack_now;                    /* BATTERY_PACK_* */

void battery_est_pack(int pack)
{
    pack = pack == BATTERY_PACK_BP307 ? BATTERY_PACK_BP307 : BATTERY_PACK_BP272;
    if (pack == pack_now)
        return;
    pack_now = pack;
    sbx_batt_init(&est, pack == BATTERY_PACK_BP307 ? BATTERY_BP307_MAH : SBX_BATT_BP272_MAH, SBX_BATT_CUTOFF_MV);
}

void battery_est_init(void)
{
    pack_now = BATTERY_PACK_BP272;
    /* The BP-272 at its published minimum capacity: the conservative figure
     * for "time left", so the number never promises more than the pack has.
     * A BP-307 (the larger pack) lasts longer: battery_est_pack. */
    sbx_batt_init(&est, SBX_BATT_BP272_MAH, SBX_BATT_CUTOFF_MV);
}

void battery_est_reset(void)
{
    sbx_batt_reset(&est);
}

void battery_est_feed(uint32_t t_ms, int ok, int power, int no_battery,
                      int vbat_mv, int vbus_mv, int idchg_ma, int iin_ma, int tx)
{
    if (!ok)
        return;                 /* no reading this second: leave the estimate as it is */
    if (power == CHARGER_ON_BATTERY) {
        if (no_battery)
            return;             /* a source is on and no pack is seen: nothing to feed */
        /* On the pack: its voltage, the current out of it as the draw. */
        sbx_batt_push(&est, t_ms, vbat_mv, idchg_ma, tx);
    } else {
        /* On external DC or USB: feed it as external so no pack runtime is
         * reported; the pack smoothing is left untouched and resumes when
         * the source is unplugged. */
        sbx_batt_push_external(&est, t_ms, vbus_mv, iin_ma);
    }
}

void battery_est_read(struct battery_est *out, uint32_t now_ms)
{
    int m = sbx_batt_minutes(&est, now_ms);
    int soc = sbx_batt_soc_permille(&est);

    out->confidence = sbx_batt_confidence(&est);   /* SBX_BATT_CONF_* or -1 */
    out->percent = soc >= 0 ? (soc + 5) / 10 : -1; /* per-mille -> 0..100 % */
    out->minutes = 0;
    if (m >= 0) {
        out->kind = BATTERY_EST_MINUTES;
        out->minutes = m;
        return;
    }
    switch (-m) {
    case SBX_BATT_E_EXTERNAL:
        out->kind = BATTERY_EST_EXTERNAL;
        break;
    case SBX_BATT_E_CHARGING:
        out->kind = BATTERY_EST_CHARGING;
        break;
    case SBX_BATT_E_NOLOAD:
        out->kind = BATTERY_EST_NOLOAD;
        break;
    case SBX_BATT_E_UNSETTLED:
        out->kind = BATTERY_EST_UNSETTLED;
        break;
    default:                    /* SPARSE, IMPLAUSIBLE, or INT32_MIN */
        out->kind = BATTERY_EST_NONE;
        break;
    }
}

int battery_est_r_mohm(void)
{
    int r = sbx_batt_r_mohm(&est);

    return r > 0 && r != 150 ? r : -1;  /* 150: crates/battery's R_DEFAULT_MOHM, nothing learned */
}
