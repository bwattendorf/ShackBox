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
    tx_guard_set_enabled(0);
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
