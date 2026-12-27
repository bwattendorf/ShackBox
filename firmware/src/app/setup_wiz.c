/* The first-run setup wizard's rules: see setup_wiz.h */
#include "lib.h"
#include "menu_nav.h"
#include "radio_region.h"
#include "setup_wiz.h"
#include "station.h"
#include "tx_guard.h"

int setup_wiz_at_start(uint8_t done, int ready, int from_app)
{
    return ready && !from_app && done != SETUP_DONE_SAVED;
}

unsigned setup_wiz_steps(const struct setup_have *h)
{
    char call[STATION_CALL_MAX + 1], grid[STATION_GRID_LEN + 1];
    unsigned steps = SW_ALWAYS;

    if (h->lang_avail)
        steps |= SW_BIT(SW_LANG);
    if (station_call(h->call, call, sizeof call) || station_grid(h->grid, grid))
        steps |= SW_BIT(SW_STATION);
    if (h->clock_manual)
        steps |= SW_BIT(SW_CLOCK);
    if (!h->wifi_net)
        steps |= SW_BIT(SW_WIFI);
    if (!h->dmr_id || !h->nxdn_id || !h->p25_id)
        steps |= SW_BIT(SW_IDS);
    if (!h->lookup)
        steps |= SW_BIT(SW_KEYS);
    return steps;
}

int setup_wiz_next(int at, unsigned steps)
{
    for (int s = at + 1; s < SW_N; s++)
        if (steps & SW_BIT(s))
            return s;
    return SW_DONE;
}

int setup_wiz_prev(int at, unsigned steps)
{
    for (int s = at - 1; s >= 0; s--)
        if (steps & SW_BIT(s))
            return s;
    return SW_WELCOME;
}

int setup_wiz_place(int at, unsigned steps, int *n)
{
    int place = 0;

    *n = 0;
    for (int s = 0; s < SW_N; s++)
        if (steps & SW_BIT(s)) {
            ++*n;
            if (s <= at)
                place = *n;
        }
    return place;
}

int setup_wiz_call_offer(const struct setup_have *h, char *out, int size)
{
    char saved[STATION_CALL_MAX + 1];

    if (size < STATION_CALL_MAX + 1)
        return -1;
    out[0] = 0;
    if (!station_call(h->call, saved, sizeof saved))
        return -1;                      /* a call saved: nothing to offer */
    return station_call(h->dv_call, out, size);
}

int setup_wiz_grid_offer(const struct setup_have *h, char *out)
{
    char saved[STATION_GRID_LEN + 1];

    out[0] = 0;
    if (!h->gps[0] || station_grid(h->gps, out))
        return -1;                      /* no fix */
    if (!station_grid(h->grid, saved) && !strcmp(saved, out))
        return out[0] = 0, -1;          /* the one saved already */
    return 0;
}

int setup_wiz_plan_why(int state, int verdict, int radio_plan, int cur, int j_radio)
{
    if (!state)
        return SWP_CHECKING;
    if (verdict & RADIO_REGION_HOLD)
        return SWP_HELD;
    if (j_radio)
        return SWP_JAPAN;
    if (cur != radio_plan)
        return SWP_CHOSEN;
    return radio_plan == TXG_REGION_NARROW ? SWP_UNKNOWN : SWP_CODE;
}

int setup_wiz_narrow(const char **note)
{
    const char *value;
    unsigned may = 0;
    int to;

    for (int r = 0; r < TXG_REGION_N; r++)
        if (!tx_guard_region_may(r, 0))
            may |= MENU_REGION_MAY(r);
    menu_nav_region(tx_guard_region(), tx_guard_radio_jp(), may, &value, &to, note);
    if (to < 0)
        return -1;                      /* *note: locked, or wider is the USB console's */
    *note = 0;
    if (tx_guard_set_region(to, 0))     /* the screen's: never wider (tx_guard decides) */
        return -1;
    return to;
}
