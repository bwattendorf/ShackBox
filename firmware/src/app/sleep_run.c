/* SET > Function's Power Save rows, run in the gui task: see sleep_run.h */
#define LOG_TAG "sleep"
#include <stddef.h>
#include <stdint.h>
#include "FreeRTOS.h"
#include "task.h"
#include "aprs_tx.h"
#include "bt.h"
#include "call_rx.h"
#include "charger.h"
#include "gps.h"
#include "log.h"
#include "radio.h"
#include "settings.h"
#include "sleep.h"
#include "sleep_run.h"
#include "tcp_stream.h"
#include "track_log.h"
#include "udp_bcast.h"
#include "udp_peer.h"
#include "remote.h"                     /* web.h: struct remote_link */
#include "web.h"
#include "wifi.h"

static struct sleep sl;
static struct sleep_cfg cfg;
static int started;
static unsigned tick_n;
static uint8_t bt_off_now, gps_off_now; /* the operator's switches, as saved */

static uint32_t now_ms(void)
{
    return (uint32_t)xTaskGetTickCount() * portTICK_PERIOD_MS;
}

static void start(void)
{
    if (!started) {
        sleep_init(&sl, now_ms());
        started = 1;
    }
}

/* the settings' five bytes, and the two modules' switches; once a second
 * (SET > Function, the console's settings copy or a reset may change them) */
static void read_cfg(void)
{
    uint8_t b[5];

    if (!settings_ready())
        return;                         /* the defaults (all OFF) until the card is read */
    settings_read(offsetof(struct settings, sleep_code), b, sizeof b);
    sleep_cfg_load(&cfg, b[0], b[1], b[2], b[3], b[4]);
    SETTINGS_FIELD(bt_off, &bt_off_now);
    SETTINGS_FIELD(gps_off, &gps_off_now);
}

/* the receiver hearing something: the squelch open, or a DV call */
static int heard(void)
{
    if (!radio.rx)
        return 0;
    return RADIO_MODE_DV(radio.mode) ? call_rx_active() : radio.squelch_open;
}

/* the modules the operator has on */
static unsigned modules_on(void)
{
    int wifi_on = 0;

    wifi_address(&wifi_on);
    return (wifi_on ? SLEEP_R_WIFI : 0u) | (!bt_off_now ? SLEEP_R_BT : 0u) | (!gps_off_now ? SLEEP_R_GPS : 0u);
}

/* the modules something uses now (sleep_run.h) */
static unsigned modules_busy(void)
{
    struct udp_peer_info p;
    struct udp_bcast_info b;
    enum tcp_stream_state ts = tcp_stream_state(0);
    unsigned busy = 0;
    uint8_t track = 0;

    udp_peer_info(&p);
    udp_bcast_info(&b);
    if (web_browsers() || wifi_clients() || p.state != UDPP_CLOSED || b.open || ts == TCPS_OPENING ||
        ts == TCPS_OPEN)
        busy |= SLEEP_R_WIFI;
    if (bt.connected || bt.audio || bt.scanning || bt.pairing || bt.ptt)
        busy |= SLEEP_R_BT;
    SETTINGS_FIELD(track_on, &track);
    if (track_on_of(track) || aprs_tx_timer_on() || p.state != UDPP_CLOSED)
        busy |= SLEEP_R_GPS;
    return busy;
}

/* on the battery alone, as far as the charger says (not known: no) */
static int on_battery(void)
{
    return charger.ok && charger.polls > 0 && charger_power() == CHARGER_ON_BATTERY;
}

static void switch_modules(unsigned bits, int on)
{
    if (!bits)
        return;
    if (bits & SLEEP_R_WIFI)
        wifi_nap(!on);                  /* the switch and WIFI.TXT kept */
    if (bits & SLEEP_R_BT) {
        if (on)
            bt_start();                 /* it reconnects */
        else
            bt_stop();
    }
    if (bits & SLEEP_R_GPS)
        gps_set_on(on);                 /* not saved: SET > GPS's switch is the settings' gps_off */
    LOGI("modules %x %s", bits, on ? "on" : "off");
}

int sleep_run_tick(void)
{
    uint32_t now = now_ms();
    unsigned off = 0, back;
    int st;

    start();
    if (tick_n++ % 10 == 0)
        read_cfg();
    st = sleep_tick(&sl, &cfg, radio_tx.on, heard(), now);
    if (st == SLEEP_ASLEEP || sl.napped) {      /* only then is anything to switch */
        int battery = on_battery();
        unsigned busy = st == SLEEP_ASLEEP && battery ? modules_busy() : 0;

        back = sleep_radios(&sl, &cfg, modules_on(), busy, battery, &off);
        switch_modules(off, 0);
        switch_modules(back, 1);
    }
    return st;
}

int sleep_run_input(const struct input_event *e)
{
    start();
    return sleep_input(&sl, e, now_ms());
}
