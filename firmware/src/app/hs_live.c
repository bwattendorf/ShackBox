/* DV GW > LIVE, the pure part: see hs_live.h */
#include "lib.h"
#include "hotspot_tx.h"
#include "hs_live.h"
#include "hs_save.h"
#include "hs_set.h"
#include "hs_tune.h"
#include "prefix.h"
#include "radio.h"

int hsl_on(const struct settings *s, int live, int which)
{
    return (live & which) || (which == HS_LIVE_RELAY ? s->hsx_relay : s->hsx_rf_tx) == 1;
}

int hsl_mode_of(const struct settings *s, int live, int link_on, int term_on)
{
    int relay = hsl_on(s, live, HS_LIVE_RELAY), rf_tx = hsl_on(s, live, HS_LIVE_RF_TX);

    if (!link_on && !term_on)
        return HSL_RADIO;               /* RELAY and RF TX do nothing then */
    if (term_on && !relay && !rf_tx)
        return HSL_TERMINAL;
    return link_on && !term_on && relay && rf_tx ? HSL_HOTSPOT : HSL_OTHER;
}

int hsl_air_off(struct settings *s)
{
    if (!s->hsx_relay && !s->hsx_rf_tx)
        return 0;
    s->hsx_relay = s->hsx_rf_tx = 0;
    return 1;
}

int hsl_radio_mode(const struct settings *s, int n96)
{
    int m = hs_set_tx_mode(s);

    return m == HSM_FM ? RADIO_FM : hs_tune_radio(m, n96);
}

int hsl_need(const struct settings *s, const struct hsl_radio *r, int *sub)
{
    struct hs_cfg c;
    int why, m;

    *sub = 0;
    if (r->started != 1)
        return HSL_N_TASK;
    if (r->scout)
        return HSL_N_SCOUT;
    if (r->ptt_taken)
        return HSL_N_PTT;
    if (!r->call_ok)
        return HSL_N_CALL;
    hs_set_cfg(s, 1, r->unlocked, &c);
    c.relay = c.rf_tx = 1;              /* as START would leave them */
    c.fm_unlocked = r->fm_unlocked == 1;
    if ((why = hs_route_net(&c).why) != HSW_OK) {
        *sub = why;
        return HSL_N_ROUTE;
    }
    if (r->enabled != 1)
        return HSL_N_TX_OFF;
    if (!s->hsx_rx_hz)
        return HSL_N_FREQ;
    if ((why = r->shut(hsl_radio_mode(s, r->n96), s->hsx_rx_hz)) != 0) {
        *sub = why;
        return HSL_N_BAND;
    }
    m = hs_set_tx_mode(s);
    if (r->lacks & HSM_BIT(m)) {
        *sub = m;
        return HSL_N_ID;
    }
    return r->takes(hsl_radio_mode(s, r->n96), s->hsx_rx_hz) ? HSL_OK : HSL_N_TUNE;
}

void hsl_asked(const struct settings *s, char *out, int size)
{
    char more[20], f[12], m[8], p[8], t[8];
    struct hs_saved v;

    hs_saved_take(s, "-", &v);          /* (no server: "") */
    more[0] = 0;
    if (v.net == HSN_DEXTRA || v.net == HSN_M17)
        format(more, sizeof more, "  %c", v.mod);
    else if (v.tg)
        format(more, sizeof more, v.tg & HSX_TG_PRIVATE ? "  ID %u" : "  TG %u", (unsigned)(v.tg & ~HSX_TG_PRIVATE));
    hs_set_text(s, HSF_FREQ, f, sizeof f);
    hs_set_text(s, HSF_TXMODE, m, sizeof m);
    hs_set_text(s, HSF_POWER, p, sizeof p);
    hs_set_text(s, HSF_TOT, t, sizeof t);
    format(out, (unsigned)size, "%s%s  %s\n%s%s\n%s\n%s\n%s", hs_set_net_name(v.net), more, v.server, f,
           s->hsx_rx_hz ? " MHz" : "", m, p, t);
}

/* ------------------------------------------------------------ the calls */

static void put(struct hsl_row *out, int *n, int max, const struct hsl_row *r)
{
    int i = *n;

    while (i && (r->active > out[i - 1].active || (r->active == out[i - 1].active && r->last_s > out[i - 1].last_s)))
        i--;
    if (i >= max)
        return;
    if (*n < max)
        (*n)++;
    for (int j = *n - 1; j > i; j--)
        out[j] = out[j - 1];
    out[i] = *r;
}

static void dstar(const struct hs_call *c, struct hsl_row *r)
{
    memset(r, 0, sizeof *r);
    format(r->call, sizeof r->call, "%s", c->my);
    format(r->to, sizeof r->to, "%s", c->ur);
    r->mode = HSM_DSTAR;
    r->side = HS_SIDE_NET;
    r->active = c->active != 0;
    r->start_s = c->start_ms / 1000;
    r->last_s = (c->start_ms + c->dur_ms) / 1000;
    if (!prefix_pos(r->call, &r->lat_e6, &r->lon_e6))
        r->placed = HSL_P_PREFIX;
}

int hsl_rows(const struct hs_heard_list *l, const struct hs_status *s, struct hsl_row *out, int max)
{
    struct hsl_row r;
    int n = 0;

    for (int i = 0; i < l->n && i < HS_HEARD_N; i++) {
        const struct hs_heard *h = &l->h[i];

        memset(&r, 0, sizeof r);
        memcpy(r.call, h->call, sizeof r.call - 1);
        memcpy(r.name, h->name, sizeof r.name - 1);
        if (h->dst)
            format(r.to, sizeof r.to, h->group ? "TG %lu" : "ID %lu", (unsigned long)h->dst);
        else
            format(r.to, sizeof r.to, "%s", h->room);
        r.id = h->id;
        r.start_s = h->start_s;
        r.last_s = h->last_s;
        r.mode = h->mode;
        r.side = h->side;
        r.active = h->active != 0;
        if (h->pos_src != HSP_NONE) {
            r.lat_e6 = h->lat_e6;
            r.lon_e6 = h->lon_e6;
            r.placed = h->pos_src == HSP_PREFIX ? HSL_P_PREFIX : HSL_P_OWN;
        } else if (r.call[0] && !prefix_pos(r.call, &r.lat_e6, &r.lon_e6)) {
            r.placed = HSL_P_PREFIX;
        }
        put(out, &n, max, &r);
    }
    /* D-STAR's: the last one stays in @s->last when it is over, and is then
     * the first of the recent ones */
    if (s->have_last && (s->last.active || !s->recent_n) && s->last.my[0]) {
        dstar(&s->last, &r);
        put(out, &n, max, &r);
    }
    for (int i = 0; i < s->recent_n && i < HOTSPOT_RECENT; i++)
        if (s->recent[i].my[0]) {
            dstar(&s->recent[i], &r);
            r.active = 0;
            put(out, &n, max, &r);
        }
    return n;
}

int hsl_same(const struct hsl_row *r, const struct hsl_row *q)
{
    return r->mode == q->mode && r->id == q->id && r->start_s == q->start_s && (r->id || !strcmp(r->call, q->call));
}

void hsl_talk_text(const struct hsl_row *r, uint32_t now_s, char *out, int size)
{
    uint32_t s = (r->active ? now_s : r->last_s) - r->start_s;

    if ((int32_t)s < 0)
        s = 0;
    format(out, (unsigned)size, "%lu:%02lu", (unsigned long)(s / 60), (unsigned long)(s % 60));
}

void hsl_ago_text(const struct hsl_row *r, uint32_t now_s, char *out, int size)
{
    uint32_t s = now_s - r->last_s;

    if ((int32_t)s < 0)
        s = 0;
    format(out, (unsigned)size, s < 60 ? "%lu s" : s < 3600 ? "%lu m" : "%lu h",
           (unsigned long)(s < 60 ? s : s < 3600 ? s / 60 : s / 3600));
}

const char *hsl_line(const char *t, int i, char *out, int size)
{
    int n = 0;

    while (i > 0 && *t)
        if (*t++ == '\n')
            i--;
    while (t[n] && t[n] != '\n' && n < size - 1) {
        out[n] = t[n];
        n++;
    }
    out[n] = 0;
    return out;
}
