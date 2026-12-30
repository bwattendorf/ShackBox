/* D-PRS: our own position in D-STAR's slow data. See dprs_tx.h. */
#include "dprs_tx.h"
#include "dig_cfg2.h"
#include "gps.h"
#include "../modes/dprs.h"

static volatile int unlocked;

int dprs_tx_locked(void)
{
    return !DPRS_TX_BENCHED && !unlocked;
}

void dprs_tx_unlock(int on)
{
    unlocked = !!on;
}

int dprs_tx_on(const struct settings *s)
{
    return s->dprs_tx == DPRS_SAVED_ON && !dprs_tx_locked();
}

int dprs_tx_toggle(struct settings *s)
{
    int on = s->dprs_tx == DPRS_SAVED_ON;

    s->dprs_tx = 0;
    if (on)
        return 0;
    if (dprs_tx_locked())
        return -1;
    s->dprs_tx = DPRS_SAVED_ON;
    return 0;
}

int dprs_tx_line(const struct settings *s, char *out)
{
    struct dig_cfg2 c;
    int32_t lat, lon;

    if (!dprs_tx_on(s) || gps_place_held(&lat, &lon))
        return 0;
    dig_cfg2_read(s, &c);
    return dprs_make(out, s->my_call, lat, lon, dig_cfg2_aprs_symbol(c.aprs.sym_i), c.aprs.comment);
}
