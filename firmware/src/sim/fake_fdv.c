/* The screen simulator's FreeDV (docs/SIMULATOR.md): modes/fdv.c runs
 * codec2 (third_party/codec2, LGPL-2.1, fetched and built for the radio
 * only), so the simulator has this stand-in instead: never in sync, no
 * speech, nothing sent. The FreeDV mode itself (FIL's 700D / 700E / 1600)
 * is kept in the settings as radio.c keeps it. */
#include <stdint.h>
#include "modes.h"
#include "fdv.h"
#include "radio.h"
#include "settings.h"

volatile struct fdv_status fdv_status = { -1, 0, 0, "", 0, 0 };
struct fdv_stats fdv_stats;
void (*dv_pcm)(const int16_t *pcm, int n);

static void rx_start(void)
{
}

static void rx_samples(const int16_t *x, int n)
{
}

static void tx_start(void)
{
}

static int tx_sample(int16_t mic, int16_t out[1])
{
    out[0] = 0;
    return 0;
}

static void tx_stop(void)
{
}

const struct dv_mode dv_fdv = { "FreeDV", rx_start, rx_samples, tx_start, tx_sample, tx_stop, 1, 6 };

/* as radio.c's */
const char *radio_fdv_name(int m)
{
    static const char *const names[RADIO_FDV_MODES] = { "700D", "700E", "1600" };

    return m >= 0 && m < RADIO_FDV_MODES ? names[m] : "?";
}

int radio_fdv_mode(void)
{
    struct settings s;

    settings_get(&s);
    return s.fdv_mode < RADIO_FDV_MODES ? s.fdv_mode : RADIO_FDV_700D;
}

void radio_set_fdv_mode(int m)
{
    struct settings s;

    if (m < 0 || m >= RADIO_FDV_MODES)
        return;
    settings_get(&s);
    s.fdv_mode = (uint8_t)m;
    settings_set(&s);
}
