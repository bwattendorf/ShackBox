/* Wi-Fi in a card app: see kit_wifi.h */
#include "kit_wifi.h"
#include "kit_random.h"
#include "kit_status.h"
#include "netcon.h"
#include "remote.h"
#include "status_bar.h"
#include "tci_server.h"
#include "tcp_client.h"
#include "tcp_stream.h"
#include "udp_bcast.h"
#include "udp_peer.h"
#include "udp_psk.h"
#include "web.h"
#include "wifi.h"
#include "wifi_roots.h"
#include "../../app/heard_run.h"

void kit_wifi_start(void)
{
    wifi_init();
}

void kit_wifi_card(void)
{
    wifi_file_load();
}

void kit_wifi_leave(void)
{
    wifi_leave_wait(3000);
}

void kit_wifi_off(void)
{
    wifi_off_wait(3000);
}

/* kit_random.h's one source on the radio */
int kit_random_source(uint8_t *out, int n, uint32_t ms)
{
    switch (wifi_random(out, n, ms)) {
    case WIFI_RANDOM_OK:        return KIT_RANDOM_OK;
    case WIFI_RANDOM_NO_MODULE: return KIT_RANDOM_NO_MODULE;
    case WIFI_RANDOM_LATE:      return KIT_RANDOM_LATE;
    default:                    return KIT_RANDOM_NO_ANSWER;
    }
}

void kit_roots_get(struct kit_roots *out)
{
    struct wifi_roots_status r;

    wifi_roots_status(&r);
    out->on = r.result != WIFI_ROOTS_DISABLED;
    out->there = r.result == WIFI_ROOTS_OK;
    out->err = r.err;
}

void kit_net_get(struct kit_net *out)
{
    struct wifi_status w;

    wifi_status(&w);
    out->on = w.on;
    out->joined = w.on && w.state == WIFI_CONNECTED;
}

/* the strong kit_status_net (kit_status.h): the module's state for the
 * status bar, as app/radio_ui.c's icon_states(). Only a Wi-Fi app links
 * this file; the others keep kit_status.c's weak OFF. */
void kit_status_net(struct ui_status *s)
{
    struct wifi_status w;

    wifi_status(&w);
    switch (w.state) {
    case WIFI_OFF:       s->wifi = UI_WIFI_OFF; break;
    case WIFI_CONNECTED: s->wifi = UI_WIFI_CONNECTED; break;
    case WIFI_FAILED:    s->wifi = UI_WIFI_FAILED; break;
    default:             s->wifi = UI_WIFI_JOINING; break;
    }
    s->wifi_bars = w.rssi >= -60 ? 3 : w.rssi >= -75 ? 2 : 1;
}

int kit_wifi_cmd(int argc, char **argv)
{
    (void)argv;
    if (argc)
        return CMD_USAGE;
    wifi_say_status();
    return CMD_OK;
}

/* What wifi.c drives in ShackBox and an app has not: the servers never, a
 * connection only when its own file is linked. */
#define ABSENT __attribute__((weak))

ABSENT void netcon_config(int on, const char *pass) { (void)on; (void)pass; }
ABSENT int netcon_poll(int have_ip) { (void)have_ip; return 0; }
ABSENT void netcon_stop(void) { }
ABSENT void netcon_lost(void) { }
ABSENT int netcon_listening(void) { return 0; }
ABSENT uint32_t netcon_client(void) { return 0; }
ABSENT int web_browsers(void) { return 0; }
ABSENT void tci_server_config(int on, int have_pass) { (void)on; (void)have_pass; }
ABSENT int tci_server_listening(void) { return 0; }
ABSENT int tci_server_clients(void) { return 0; }
ABSENT int udp_peer_poll(int have_ip) { (void)have_ip; return 0; }
ABSENT void udp_peer_lost(void) { }
ABSENT int udp_bcast_poll(int have_ip) { (void)have_ip; return 0; }
ABSENT void udp_bcast_lost(void) { }
ABSENT int udp_psk_poll(int have_ip) { (void)have_ip; return 0; }
ABSENT void udp_psk_lost(void) { }
ABSENT int tcp_client_poll(int have_ip) { (void)have_ip; return 0; }
ABSENT void tcp_client_lost(void) { }
ABSENT int tcp_stream_poll(int have_ip) { (void)have_ip; return 0; }
ABSENT void tcp_stream_lost(void) { }
ABSENT void heard_run_settings(struct heard_run_set *out) { (void)out; }
ABSENT void heard_run_poll(uint32_t now_ms, const struct heard_run_set *s) { (void)now_ms; (void)s; }
