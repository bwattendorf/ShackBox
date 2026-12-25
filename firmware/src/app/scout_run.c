/* Scout on the radio: see scout_run.h. Receive only: nothing here keys. */
#include "FreeRTOS.h"
#include "task.h"
#include "ft8_rx.h"
#include "cp_tune.h"
#include "lang.h"
#include "gps.h"
#include "hotspot.h"
#include "maiden.h"
#include "radio.h"
#include "scout_run.h"
#include "settings.h"

static struct scout sc;
static struct cp_tune_way cp_from;      /* the code plug channel it started from (cp_tune.h) */
static int inited;
static uint32_t seen;                   /* the FT8 receiver's decodes given to Scout */

static uint32_t now_ms(void)
{
    return (uint32_t)xTaskGetTickCount() * portTICK_PERIOD_MS;
}

static void init(void)
{
    if (!inited) {
        scout_init(&sc);
        inited = 1;
    }
}

const struct scout *scout_run_get(void)
{
    init();
    return &sc;
}

int scout_run_running(void)
{
    return inited && sc.running;
}

int scout_run_tick_band(int i, int on)
{
    init();
    return scout_tick_band(&sc, i, on);
}

void scout_run_set_slots(int n)
{
    init();
    scout_set_slots(&sc, n);
}

const char *scout_run_refusal(int e)
{
    switch (e) {
    case SCOUT_E_RUNNING:  return tr(STR_SCOUTRUN_IS_RUNNING);
    case SCOUT_E_NO_BANDS: return tr(STR_SCOUTRUN_NO_BAND_TICKED);
    case SCOUT_E_HOTSPOT:  return tr(STR_SCOUTRUN_HOTSPOT_IS_LINKED);
    default:               return "";
    }
}

const char *scout_run_end_text(int end)
{
    switch (end) {
    case SCOUT_END_STOP:  return tr(STR_SCOUTRUN_STOPPED);
    case SCOUT_END_FT8:   return tr(STR_SCOUTRUN_STOPPED_FT8_WSPR);
    case SCOUT_END_TUNED: return tr(STR_SCOUTRUN_STOPPED_TUNED_AWAY);
    default:              return "";
    }
}

/* our place: the GPS's fix, else SET > My Station's grid */
static int my_place(int32_t *lat, int32_t *lon)
{
    struct settings s;
    char g[5];

    if (gps.on && gps.fix) {
        *lat = gps.lat_e6;
        *lon = gps.lon_e6;
        return 1;
    }
    settings_get(&s);
    for (int i = 0; i < 4; i++)
        g[i] = s.ft8_grid[i];
    g[4] = 0;
    return !maiden_pos(g, lat, lon);
}

int scout_run_start(void)
{
    struct hs_status hs;
    uint32_t hz;
    int r;

    init();
    hotspot_status(&hs);
    if (!scout_run_running())
        cp_tune_from(&cp_from);         /* where to go back to, in one step */
    r = scout_start(&sc, ft8_rx_utc_ms(), cp_from.hz, cp_from.mode, hs.link_on, now_ms(), &hz);
    if (r != SCOUT_OK)
        return r;
    seen = ft8_rx_seq();                /* what was decoded before is not the scan's */
    radio_request(hz, RADIO_USB);
    ft8_rx_scout(1);
    return SCOUT_OK;
}

void scout_run_stop(int why)
{
    uint32_t hz;
    int mode;

    if (!scout_run_running())
        return;
    ft8_rx_scout(0);
    if (scout_stop(&sc, why, ft8_rx_utc_ms(), now_ms(), &hz, &mode) && hz && !cp_tune_home(&cp_from, hz, mode))
        radio_request(hz, mode);        /* as before the start */
}

void scout_run_poll(void)
{
    uint32_t now = now_ms(), hz, seq;

    if (!inited)
        return;
    if (sc.running) {
        if (scout_moved(&sc, radio.hz, radio.mode == RADIO_USB, now))
            scout_run_stop(SCOUT_END_TUNED);
        else if (scout_poll(&sc, ft8_rx_utc_ms(), now, &hz))
            radio_request(hz, RADIO_USB);
    }
    seq = ft8_rx_seq();
    if (!scout_feeding(&sc, now)) {
        seen = seq;
        return;
    }
    if (seq - seen > FT8_LINES)
        seen = seq - FT8_LINES;
    if (seen != seq) {
        int32_t lat = 0, lon = 0;
        int me = my_place(&lat, &lon);

        for (; seen != seq; seen++) {
            struct ft8_line l;

            if (!ft8_rx_line(seen, &l))
                (void)scout_heard(&sc, &l, me, lat, lon);
        }
    }
}
