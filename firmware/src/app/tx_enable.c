/* SET > Function > Transmit and Max TX Power: see tx_enable.h */
#include "lib.h"
#include "tx_enable.h"
#include "tx_guard.h"

/* Transmit OFF first, whatever the file says; ShackBox's own start then
 * turns it on again if the operator left it ON (tx_enable_remember, Bruce
 * 2026-12-26; OFF at every start from 2026-12-22 until then), once the rest
 * that holds a key-up is in place. Max TX Power is kept. */
void tx_enable_load(const struct settings *s)
{
    tx_guard_set_max_power(tx_guard_max_power_of(s->tx_max_pct));
    tx_guard_set_max_power_batt(tx_guard_max_power_batt_of(s->tx_max_batt_pct));
    tx_guard_set_hotspot_power(tx_guard_hotspot_power_of(s->hsx_tx_pct));
    tx_guard_set_auto_min(tx_enable_auto_of(s->tx_auto_min));
    for (int g = 0; g < TXG_DLY_N; g++)
        tx_guard_set_delay(g, tx_enable_delay_of(s, g));
    tx_guard_set_enabled(0);
}

int tx_enable_delay_of(const struct settings *s, int group)
{
    int v = group >= 0 && group < TXG_DLY_N ? s->tx_delay[group / 2] >> group % 2 * 4 & 0xF : 0;

    return tx_guard_delay_ms_of(v) ? v : 0;
}

void tx_enable_next_delay(struct settings *s, int group)
{
    int sh = group % 2 * 4;

    if (group < 0 || group >= TXG_DLY_N)
        return;
    tx_guard_set_delay(group, tx_guard_delay_step(group) + 1);  /* past 30 ms: OFF */
    s->tx_delay[group / 2] = (uint8_t)((s->tx_delay[group / 2] & ~(0xF << sh)) | tx_guard_delay_step(group) << sh);
}

void tx_enable_delay_text(int group, char *t, int size)
{
    int ms = tx_guard_delay_ms_of(tx_guard_delay_step(group));

    if (ms)
        format(t, size, "%d ms", ms);
    else
        format(t, size, "OFF");
}

void tx_enable_remember(const struct settings *s)
{
    tx_guard_set_enabled(tx_guard_enabled_of(s->tx_enable));
}

int tx_enable_auto_of(int saved)
{
    return saved >= 1 && saved <= TX_GUARD_AUTO_MIN_MAX ? saved : TX_GUARD_AUTO_MIN_DEFAULT;
}

void tx_enable_next_auto(struct settings *s)
{
    static const uint8_t steps[] = { 0, 1, 2, 3, 5, 10, 15, 20, 30, 45, TX_GUARD_AUTO_MIN_MAX };
    int k = 0;

    while (k < (int)sizeof steps && steps[k] <= tx_guard_auto_min())
        k++;
    tx_guard_set_auto_min(k < (int)sizeof steps ? steps[k] : steps[0]);
    s->tx_auto_min = (uint8_t)tx_guard_auto_min();
}

void tx_enable_auto_text(char *t, int size)
{
    if (tx_guard_auto_min())
        format(t, size, "%d min", tx_guard_auto_min());
    else
        format(t, size, "OFF");
}

void tx_enable_toggle(struct settings *s)
{
    tx_guard_set_enabled(!tx_guard_enabled());
    /* remembered only if a hand on the radio turned it on: the console's
       "ui touch" turns it on for this start alone. Never 1: tx_guard.h */
    s->tx_enable = tx_guard_enabled() && tx_guard_touched_within(TX_ENABLE_HAND_MS) ? TXG_SAVED_ON : 0;
}

void tx_enable_next_max(struct settings *s)
{
    static const uint8_t steps[] = { 1, 2, 5, 10, 25, 50, 100 };
    int k = 0;

    while (k < (int)sizeof steps && steps[k] <= tx_guard_max_power())
        k++;
    tx_guard_set_max_power(k < (int)sizeof steps ? steps[k] : steps[0]);
    s->tx_max_pct = (uint8_t)tx_guard_max_power();
}

void tx_enable_next_batt(struct settings *s)
{
    static const uint8_t steps[] = { 1, 2, 5, 10, 25, TX_GUARD_BATT_MAX_PCT };
    int k = 0;

    while (k < (int)sizeof steps && steps[k] <= tx_guard_max_power_batt())
        k++;
    tx_guard_set_max_power_batt(k < (int)sizeof steps ? steps[k] : steps[0]);
    s->tx_max_batt_pct = (uint8_t)tx_guard_max_power_batt();
}

void tx_enable_batt_text(char *t, int size)
{
    int b = tx_guard_max_power_batt(), c = tx_guard_ceiling();

    if (tx_guard_max_power() < b)       /* the DC row's holds here too: never above it */
        b = tx_guard_max_power();
    if (c < b)
        format(t, size, "%d%% (%d%% max)", tx_guard_max_power_batt(), c);
    else if (b < tx_guard_max_power_batt())
        format(t, size, "%d%% (%d%% max)", tx_guard_max_power_batt(), b);
    else
        format(t, size, "%d%%", b);
}

void tx_enable_text(char *t, int size)
{
    format(t, size, "%s", tx_guard_enabled() ? "ON" : "OFF");
}

void tx_enable_max_text(char *t, int size)
{
    if (tx_guard_ceiling() < tx_guard_max_power())
        format(t, size, "%d%% (%d%% max)", tx_guard_max_power(), tx_guard_ceiling());
    else
        format(t, size, "%d%%", tx_guard_max_power());
}

int tx_enable_carry(void)
{
    return (tx_guard_enabled() ? TX_CARRY_ON : 0) |
           (tx_guard_test_fpga_state() == TXG_FPGA_ALLOWED ? TX_CARRY_FPGA : 0) |
           (tx_guard_cp_vfo() ? 0 : TX_CARRY_CP);
}

void tx_enable_load_carried(const struct settings *s, int carried)
{
    tx_enable_load(s);                  /* OFF: an app takes the hand-over's, never the file's */
    /* the operator's ON in ShackBox, this hand-over only. On a code plug
       channel there: only if the app has been told of it (app/cp_kit.c),
       else it would be a plain frequency here, a receive-only one too */
    if ((carried & TX_CARRY_ON) && (!(carried & TX_CARRY_CP) || !tx_guard_cp_vfo()))
        tx_guard_set_enabled(1);
}

int tx_enable_fpga_carried(int carried)
{
    return (carried & TX_CARRY_FPGA) && tx_guard_test_fpga_state() == TXG_FPGA_REFUSED &&
           tx_guard_test_fpga_allow(1) == 0;
}
