/* The station page's figures from the radio (station_live.h), as the METER
 * page reads them. Here and not in wifi/web.c, which names nothing of the
 * transmitter's (tools/test_tx_paths.py). READ ONLY: nothing here keys,
 * tunes or sets. Any task. */
#include "charger.h"
#include "lib.h"
#include "radio.h"
#include "station_live.h"
#include "tx_guard.h"

int station_on_air(void)
{
    return radio_tx.on || radio_want_tx > 0 || radio_tx_hold;
}

void station_now(struct station_now *n, uint32_t sweeps)
{
    int s = radio.smeter;
    struct tx_guard_thermal h;

    memset(n, 0, sizeof *n);
    n->hz = radio.hz;
    n->centre = radio.scope_centre;
    n->span_khz = radio.scope_khz;
    n->sweeps = sweeps;
    n->mode = radio.mode;
    n->tx = radio_tx.on;
    n->smeter_ok = radio.rx && s >= 0;
    n->smeter = n->smeter_ok ? radio_smeter_db(s) : 0;
    n->battery = charger_percent();
    n->power = charger.source;
    n->charging = charger.charging;
    n->vd_mv = radio_vd_mv;
    n->batt_ma = charger.ok ? charger.idchg_ma : 0;
    n->rf_pct = radio_tx_power;
    n->max_pct = tx_guard_ceiling_now();
    n->tx_on = tx_guard_enabled();
    tx_guard_thermal(&h);
    n->temp = h.counts < 0 || h.late == 2 ? 0 : h.stop ? 3 : h.down ? 2 : 1;
    if (n->tx) {
        int band = radio.band, forl = radio_tx.now[0];

        n->po_mw = radio_tx_po_mw(band, forl);
        n->swr_x10 = radio_tx_swr_x10(radio_tx_gamma(band, forl, radio_tx.now[1]));
        n->id_ma = radio_tx_id_ma(radio_tx.now[2]);
        n->alc_pct = radio_tx_alc_pct(band, radio_tx.alcl);
    }
}
