/* MENU > DV GW as it looks on a network, for pictures and tests: "hotlook
 * dmr" (linked, a station talking), "failed" (refused), "trying", "three"
 * (networks), "off" (the real one again); "ready" (LIVE's HOTSPOT with
 * nothing missing), "rfon" (RELAY and RF TX on), "rftwo" (a byte of 2 in
 * both: OFF), "auto" and "fixed" (RF MODE), "shift" (DUP- and a tone, by
 * hand), "tone" (another tone), "power" (SETUP's POWER changed), "band" (a FREQ
 * outside every band), "say". Nothing is linked. All calls and servers are made up (a suffix of four letters is nobody's there). */
#include <stdio.h>
#include <string.h>
#include "FreeRTOS.h"
#include "task.h"
#include "hotspot.h"
#include "hs_core.h"
#include "hs_net.h"
#include "nt.h"
#include "radio.h"
#include "lib.h"
#include "remote.h"
#include "duplex.h"
#include "hs_tune.h"
#include "settings.h"
#include "tx_guard.h"

int sim_hs_look(const char *what);
void sim_hs_status(struct hs_status *s);
void sim_hs_nets(struct hotspot_nets *n);
const struct hs_heard_list *sim_hs_heard(void);

enum { OFF, DMR, FAILED, TRYING, THREE };
static int look;
static uint32_t changes;
static struct hs_heard_list heard;

static void call(int i, const char *c, uint32_t tg, int on)
{
    struct hs_heard *h = &heard.h[i];

    memset(h, 0, sizeof *h);
    snprintf(h->call, sizeof h->call, "%s", c);
    h->dst = tg;
    h->group = 1;
    h->mode = HSM_DMR;
    h->side = HS_SIDE_NET;
    h->active = (uint8_t)on;
    heard.n = i + 1;
}

static void place(int i, const char *name, int src, int32_t lat_e6, int32_t lon_e6)
{
    struct hs_heard *h = &heard.h[i];
    uint32_t now = (uint32_t)xTaskGetTickCount() * portTICK_PERIOD_MS / 1000;

    snprintf(h->name, sizeof h->name, "%s", name);
    h->pos_src = (uint8_t)src;
    h->lat_e6 = lat_e6;
    h->lon_e6 = lon_e6;
    h->start_s = now;                   /* as just heard */
    h->last_s = now;
}

/* LIVE's HOTSPOT with nothing missing: made-up IDs, Transmit ON (the
 * simulator has no transmitter) */
static int ready(struct settings *s, void *arg)
{
    (void)arg;
    memcpy(s->ft8_call, "N0CALL", 7);
    s->dmr_id = 1234567;
    s->hsx_rx_hz = 433650000;
    s->hsx_net = HSN_DMR;
    s->hsx_tx_mode = HSM_DMR;
    s->hsx_rf_modes |= HSM_BIT(HSM_DMR);
    return 1;
}

/* RELAY and RF TX ON, as SETUP > RF leaves them */
static int rf_on(struct settings *s, void *arg)
{
    (void)arg;
    s->hsx_relay = s->hsx_rf_tx = 1;
    return 1;
}

static int rf_two(struct settings *s, void *arg)
{
    (void)arg;
    s->hsx_relay = s->hsx_rf_tx = 2;
    return 1;
}

static int rf_mode(struct settings *s, void *arg)
{
    s->hsx_rf_auto = arg ? HSX_RF_AUTO : 0;
    return 1;
}

/* the switches and the radio, a line for the tests; tuned: how many times it was asked to go somewhere */
static void say_it(void)
{
    struct hs_status s;
    uint8_t relay, rf_tx;

    hotspot_status(&s);
    SETTINGS_FIELD(hsx_relay, &relay);
    SETTINGS_FIELD(hsx_rf_tx, &rf_tx);
    say("hotlook: link=%d term=%d live=%d relay=%d rf_tx=%d hz=%lu mode=%s asked=%d keyed=%d dup=%d tone=%d/%d tuned=%u\n", s.link_on, nt_is_on(), hotspot_live_on(), relay, rf_tx,
        (unsigned long)radio.hz, radio.mode == RADIO_FM ? "FM" : hs_mode_name(hs_tune_hsm(radio.mode)), radio_want_tx, tx_guard_keyed_src(),
        duplex_get(), radio_tone.mode, radio_tone.ctcss, radio_want_seq);
}

int sim_hs_look(const char *what)
{
    if (!strcmp(what, "ready")) {
        settings_update(ready, 0);
        tx_guard_set_enabled(1);
        return 0;
    }
    if (!strcmp(what, "rfon")) {
        settings_update(rf_on, 0);
        return 0;
    }
    if (!strcmp(what, "rftwo")) {
        settings_update(rf_two, 0);
        return 0;
    }
    if (!strcmp(what, "auto") || !strcmp(what, "fixed")) {
        settings_update(rf_mode, what[0] == 'a' ? &look : 0);
        return 0;
    }
    if (!strcmp(what, "power") || !strcmp(what, "band")) {
        struct settings s;

        settings_get(&s);
        if (what[0] == 'p')
            s.hsx_tx_pct = s.hsx_tx_pct == 20 ? 10 : 20;
        else
            s.hsx_rx_hz = 455000000;
        settings_set(&s);
        return 0;
    }
    if (!strcmp(what, "shift")) {
        duplex_set(DUP_MINUS);
        radio_tone.mode = TONE_TONE;
        radio_tone.ctcss = 8;
        return 0;
    }
    if (!strcmp(what, "tone")) {
        radio_tone.ctcss = 20;
        return 0;
    }
    if (!strcmp(what, "say")) {
        say_it();
        return 0;
    }
    static const char *const names[] = { "off", "dmr", "failed", "trying", "three" };

    for (int i = 0; i < 5; i++)
        if (!strcmp(what, names[i])) {
            look = i;
            changes++;
            memset(&heard, 0, sizeof heard);
            if (i == DMR || i == THREE) {
                call(0, "N0CALL", 91, 1);
                call(1, "G0AAAA", 91, 0);
                call(2, "ZS0AAAA", 3100, 0);
                call(3, "JA0AAAA", 91, 0);
                place(0, "Pat", HSP_SENT, 39700000, -105000000);
                place(1, "Sam", HSP_SENT, 51500000, -120000);
                place(2, "", HSP_PREFIX, -29000000, 24000000);
                place(3, "Kim", HSP_PREFIX, 36000000, 138000000);
            }
            return 0;
        }
    return -1;
}

void sim_hs_status(struct hs_status *s)
{
    hotspot_status(s);
    if (!look)
        return;
    s->changes = 100000 + changes;
    s->started = s->link_on = s->wifi_on = 1;
    s->my_ip = 0xC0000205;              /* 192.0.2.5, for examples (RFC 5737) */
    s->web = 1;
    s->ip = 0xC633640A;
    snprintf(s->host, sizeof s->host, "3102.master.example.net");
    snprintf(s->ref, sizeof s->ref, "TS2");
    s->mod = ' ';
    s->link = look == FAILED ? HS_WAITING : look == TRYING ? HS_LINKING : HS_LINKED;
    s->linked_s = 754;
    s->why = look == FAILED ? "the server refused the login: check the password" : "";
    s->retry_s = look == FAILED ? 30 : 0;
}

void sim_hs_nets(struct hotspot_nets *n)
{
    static const uint8_t net[3] = { HSN_DMR, HSN_YSF, HSN_M17 }, link[3] = { HS_LINKED, HS_LINKING, HS_WAITING };

    hotspot_nets_get(n);
    if (!look)
        return;
    n->count = look == THREE ? 3 : 1;
    n->gaps = heard.n ? 2 : -1;
    for (int i = 0; i < n->count; i++) {
        n->l[i].net = net[i];
        n->l[i].link = look == THREE ? link[i] : look == FAILED ? HS_WAITING : look == TRYING ? HS_LINKING : HS_LINKED;
        n->l[i].bad = 0;
        n->l[i].talking = heard.n && !i;
        snprintf(n->l[i].ref, sizeof n->l[i].ref, "%s", i == 0 ? "TS2" : i == 1 ? "NET-B" : "M17-X");
        n->l[i].why = "";
    }
}

const struct hs_heard_list *sim_hs_heard(void)
{
    return look ? &heard : hs_net_heard_ui();
}
