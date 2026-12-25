/* The screen simulator's battery estimator (docs/SIMULATOR.md): a stand-in
 * for crates/battery (shackbox_battery.h, sbx_batt_*), with a canned answer,
 * so the BATTERY page (app/battery_est.c, app/battery_ui.c) links and shows a
 * plausible time left when it is fed. The real estimator's maths are in
 * crates/battery and tested there; this only has to behave and look right:
 * a few pack readings give a number, external power gives none. */
#include <string.h>

#include "shackbox_battery.h"

static int clampi(int v, int lo, int hi)
{
    return v < lo ? lo : v > hi ? hi : v;
}

int sbx_batt_init(struct sbx_battery *o, int capacity_mah, int cutoff_mv)
{
    if (!o)
        return -1;
    memset(o, 0, sizeof *o);
    o->cap_mah = capacity_mah > 0 ? (uint32_t)capacity_mah : SBX_BATT_BP272_MAH;
    o->cutoff_mv = cutoff_mv > 0 ? (uint16_t)cutoff_mv : SBX_BATT_CUTOFF_MV;
    return 0;
}

void sbx_batt_reset(struct sbx_battery *e)
{
    if (e) {
        e->rx_seen = 0;
        e->last_src = 0;
        e->have_last = 0;
    }
}

int sbx_batt_push(struct sbx_battery *e, uint32_t t_ms, int mv, int ma, int tx)
{
    (void)ma;
    (void)tx;
    if (!e)
        return -1;
    if (mv < 5500 || mv > 9000)
        return -2;
    e->rx_mv_q = mv;            /* plain mV here, not the real fixed point */
    e->rx_seen++;
    e->last_src = 0;
    e->last_t_ms = t_ms;
    e->have_last = 1;
    return 0;
}

int sbx_batt_push_external(struct sbx_battery *e, uint32_t t_ms, int mv, int ma)
{
    (void)ma;
    if (!e)
        return -1;
    if (mv < SBX_BATT_EXT_MIN_MV || mv > SBX_BATT_EXT_MAX_MV)
        return -2;
    e->last_src = 1;
    e->last_t_ms = t_ms;
    e->have_last = 1;
    return 0;
}

int sbx_batt_soc_permille(const struct sbx_battery *e)
{
    if (!e)
        return -2147483647 - 1;
    if (e->rx_seen < 4)
        return -SBX_BATT_E_SPARSE;
    return clampi(((int)e->rx_mv_q - 6500) * 1000 / (8400 - 6500), 0, 1000);
}

int sbx_batt_minutes(struct sbx_battery *e, uint32_t now_ms)
{
    (void)now_ms;
    if (!e)
        return -2147483647 - 1;
    if (e->have_last && e->last_src == 1)
        return -SBX_BATT_E_EXTERNAL;
    if (e->rx_seen < 4)
        return -SBX_BATT_E_SPARSE;
    /* a plausible figure from the stored voltage: fuller reads longer */
    return clampi(((int)e->rx_mv_q - 6500) * 180 / (8400 - 6500) + 20, 1, 6000);
}

int sbx_batt_confidence(const struct sbx_battery *e)
{
    if (!e)
        return -2147483647 - 1;
    if (e->rx_seen < 4 || (e->have_last && e->last_src == 1))
        return SBX_BATT_CONF_NONE;
    return SBX_BATT_CONF_MED;
}

int sbx_batt_resting_mv(const struct sbx_battery *e)
{
    if (!e)
        return -2147483647 - 1;
    return e->rx_seen ? (int)e->rx_mv_q : -1;
}

int sbx_batt_r_mohm(const struct sbx_battery *e)
{
    if (!e)
        return -2147483647 - 1;
    return 150;
}
