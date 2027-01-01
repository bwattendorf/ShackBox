/* MENU > DV GW as it looks on a network, for pictures and tests: "hotlook
 * dmr" (linked, a station talking), "failed" (refused), "trying", "three"
 * (networks), "off" (the real one again). Nothing is linked. All calls and
 * servers are made up. */
#include <stdio.h>
#include <string.h>
#include "hotspot.h"
#include "hs_core.h"
#include "hs_net.h"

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

int sim_hs_look(const char *what)
{
    static const char *const names[] = { "off", "dmr", "failed", "trying", "three" };

    for (int i = 0; i < 5; i++)
        if (!strcmp(what, names[i])) {
            look = i;
            changes++;
            memset(&heard, 0, sizeof heard);
            if (i == DMR || i == THREE) {
                call(0, "N0CALL", 91, 1);
                call(1, "N0ABC", 91, 0);
                call(2, "N0XYZ", 3100, 0);
                call(3, "N0DEF", 91, 0);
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
    for (int i = 0; i < n->count; i++) {
        n->l[i].net = net[i];
        n->l[i].link = look == THREE ? link[i] : look == FAILED ? HS_WAITING : look == TRYING ? HS_LINKING : HS_LINKED;
        n->l[i].bad = 0;
        n->l[i].why = "";
    }
}

const struct hs_heard_list *sim_hs_heard(void)
{
    return look ? &heard : hs_net_heard_ui();
}
