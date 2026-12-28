/* The web page's controls: see panel_ctl.h. */
#include "lib.h"
#include "panel_ctl.h"
#include "radio.h"
#include "station_live.h"

int panel_json(char *out, int size)
{
    int m = radio.mode, bt = radio_af_is_bt();
    int n = format(out, size,
                   "{\"af\":%d,\"rf\":%d,\"sql\":%d,\"mode\":%d,\"fil\":%d,\"fils\":%d,"
                   "\"agc\":%d,\"agc_ok\":%d,\"pre\":%d,\"pre_ok\":%d,\"att_ok\":%d,"
                   "\"nb\":%d,\"nb_ok\":%d,\"nr\":%d,\"nr_ok\":%d,\"notch\":%d,\"notch_ok\":%d,"
                   "\"rit_on\":%d,\"rit\":%d,\"ovf\":%d,\"open\":%d}",
                   bt ? radio.bt_volume : radio.volume, radio.rf_gain, radio.sql, m, radio.filter,
                   radio.filter < 0 ? 0 : radio_filter_count(m),
                   radio.agc, radio_func_ok(RADIO_FUNC_AGC, m), radio.preamp, radio_func_ok(RADIO_FUNC_PREAMP, m),
                   radio_func_ok(RADIO_FUNC_ATT, m), radio.nb, radio_func_ok(RADIO_FUNC_NB, m),
                   radio.nr, radio_func_ok(RADIO_FUNC_NR, m), radio.notch, radio_func_ok(RADIO_FUNC_NOTCH, m),
                   radio.rit_on, radio.rit, radio.ovf != 0, radio.squelch_open);

    return n < size ? n : -1;
}

int panel_set(const char *key, int v)
{
    int m = radio.mode;

    if (!strcmp(key, "af")) {
        if (v < 0 || v > 255)
            return PANEL_BAD;
        if (radio_af_is_bt())
            radio_want_bt_volume = v;
        else
            radio_want_volume = v;
        return PANEL_OK;
    }
    if (station_on_air())
        return PANEL_ON_AIR;
    if (!strcmp(key, "rit")) {
        if (v < -RADIO_RIT_MAX || v > RADIO_RIT_MAX)
            return PANEL_BAD;
        radio_want_rit = v;
        return PANEL_OK;
    }
    if (v < 0 || v > 255)
        return PANEL_BAD;
    if (!strcmp(key, "rf"))
        radio_want_rf_gain = v;
    else if (!strcmp(key, "sql"))
        radio_sql(v);
    else if (!strcmp(key, "mode"))
        return v < RADIO_MODES && radio_mode_ok(v, radio.hz) && radio_request_mode(v, -1) ? PANEL_OK : PANEL_BAD;
    else if (!strcmp(key, "fil") && v < radio_filter_count(m) && radio_filter_ok(m, v))
        radio_want_filter = v;
    else if (!strcmp(key, "agc") && v <= RADIO_AGC_SLOW && radio_func_ok(RADIO_FUNC_AGC, m))
        radio_want_agc = v;
    else if (!strcmp(key, "pre") && v < RADIO_PREAMPS && radio_func_ok(RADIO_FUNC_PREAMP, m) &&
             (v == RADIO_PAMP1 || v == RADIO_PAMP_OFF || radio_func_ok(RADIO_FUNC_ATT, m)))
        radio_want_preamp = v;
    else if (!strcmp(key, "nb") && v <= 1 && radio_func_ok(RADIO_FUNC_NB, m))
        radio_want_nb = v;
    else if (!strcmp(key, "nr") && v <= 1 && radio_func_ok(RADIO_FUNC_NR, m))
        radio_want_nr = v;
    else if (!strcmp(key, "notch") && v <= 1 && radio_func_ok(RADIO_FUNC_NOTCH, m))
        radio_want_notch = v;
    else if (!strcmp(key, "rit_on") && v <= 1)
        radio_want_rit_on = v;
    else
        return PANEL_BAD;
    return PANEL_OK;
}
