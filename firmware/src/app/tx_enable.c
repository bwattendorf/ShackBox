/* SET > Function > Transmit and Max TX Power: see tx_enable.h */
#include "lib.h"
#include "tx_enable.h"
#include "tx_guard.h"

/* Transmit is OFF at every start whatever the file says (Bruce,
 * 2026-12-22: OFF at every power-on, like PTT Lock); the operator turns it
 * on, on the radio, each time. The byte is still written by the menu, so
 * older builds read the same file as before. Max TX Power is kept. */
void tx_enable_load(const struct settings *s)
{
    tx_guard_set_max_power(tx_guard_max_power_of(s->tx_max_pct));
    tx_guard_set_auto_min(tx_enable_auto_of(s->tx_auto_min));
    tx_guard_set_enabled(0);
}

int tx_enable_auto_of(int saved)
{
    return saved >= 1 && saved <= TX_GUARD_AUTO_MIN_MAX ? saved : TX_GUARD_AUTO_MIN_DEFAULT;
}

void tx_enable_next_auto(struct settings *s)
{
    static const uint8_t steps[] = { 1, 2, 3, 5, 10, 15, 20, 30, 45, TX_GUARD_AUTO_MIN_MAX };
    int k = 0;

    while (k < (int)sizeof steps && steps[k] <= tx_guard_auto_min())
        k++;
    tx_guard_set_auto_min(k < (int)sizeof steps ? steps[k] : steps[0]);
    s->tx_auto_min = (uint8_t)tx_guard_auto_min();
}

void tx_enable_auto_text(char *t, int size)
{
    format(t, size, "%d min", tx_guard_auto_min());
}

void tx_enable_toggle(struct settings *s)
{
    tx_guard_set_enabled(!tx_guard_enabled());
    s->tx_enable = tx_guard_enabled() ? TXG_ENABLE_ON : 0;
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
           (tx_guard_cp_any() ? TX_CARRY_CP : 0);
}

void tx_enable_load_carried(const struct settings *s, int carried)
{
    tx_enable_load(s);                  /* OFF, as at every start */
    /* a code plug's receive-only locks and channels (their own shift),
       before any Transmit ON (tx_guard.h); ShackBox had some and the
       settings here have none (not read, damaged): every key-up refused */
    tx_guard_cp_restore(s->cp_lock, s->cp_ch);
    if ((carried & TX_CARRY_CP) && !tx_guard_cp_any())
        tx_guard_cp_hold();
    if (carried & TX_CARRY_ON)
        tx_guard_set_enabled(1);        /* the operator's ON in ShackBox, this hand-over only */
}

int tx_enable_fpga_carried(int carried)
{
    return (carried & TX_CARRY_FPGA) && tx_guard_test_fpga_state() == TXG_FPGA_REFUSED &&
           tx_guard_test_fpga_allow(1) == 0;
}
